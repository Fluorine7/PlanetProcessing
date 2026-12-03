#include "original_jobs.h"
#include "core.h"
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>
#include <windows.h>
#include <commctrl.h>
#include <stdexcept>
#include <cmath>

namespace {
QString quoted(const QString& value){
    QString escaped=value;escaped.replace('\\',"\\\\").replace('"',"\\\"").replace('\n',"\\n").replace('\r',"\\r");
    return '"'+escaped+'"';
}
QString markerLiteral(const QString& path){
    // Lua's io.open on Windows uses the ANSI C runtime. The ImPPG image API uses UTF-8.
    const auto native=QDir::toNativeSeparators(path).toStdWString();
    BOOL lost=FALSE;UINT page=GetACP();auto flag=page==CP_UTF8?0:WC_NO_BEST_FIT_CHARS;
    auto fallback=page==CP_UTF8?nullptr:&lost;
    int n=WideCharToMultiByte(page,flag,native.c_str(),int(native.size()),nullptr,0,nullptr,fallback);
    QByteArray bytes(n,'\0');WideCharToMultiByte(page,flag,native.c_str(),int(native.size()),bytes.data(),n,nullptr,fallback);
    if(lost||!n)throw std::runtime_error("本机临时目录名称无法由原版 Lua 文件接口表示");
    QString literal="\"";for(unsigned char c:bytes)literal+=QString("\\%1").arg(c,3,10,QChar('0'));return literal+'"';
}
QString caption(HWND w){wchar_t value[260]{};GetWindowTextW(w,value,260);return QString::fromWCharArray(value);}
QString className(HWND w){wchar_t value[96]{};GetClassNameW(w,value,96);return QString::fromWCharArray(value);}
QList<HWND> windows(DWORD pid,HWND parent=nullptr){
    struct Scan{DWORD pid;QList<HWND> found;};Scan scan{pid,{}};
    auto callback=[](HWND w,LPARAM l)->BOOL{auto& s=*reinterpret_cast<Scan*>(l);DWORD owner=0;GetWindowThreadProcessId(w,&owner);if(s.pid==owner)s.found<<w;return TRUE;};
    if(parent)EnumChildWindows(parent,callback,reinterpret_cast<LPARAM>(&scan));else EnumWindows(callback,reinterpret_cast<LPARAM>(&scan));return scan.found;
}
template<class F> HWND waitWindow(QProcess& proc,F find,const char* error){
    QElapsedTimer clock;clock.start();
    while(clock.elapsed()<23000){
        if(auto w=find())return w;
        if(proc.waitForFinished(70))throw std::runtime_error("原版 ImPPG 在启动脚本前退出");
    }
    throw std::runtime_error(error);
}
QString payload(const QString& id,const QString& input,const QDir& out,const OriginalOptions& p){
    const QString target=out.filePath("result.tif");
    QString body="PP_INPUT="+quoted(input)+"\nPP_OUTPUT="+quoted(target)+"\nPP_OUTPUT_DIR="+quoted(out.absolutePath())+"\n";
    if(id=="imppg-limb"||id=="imppg-phase"){
        sms::SerReader seq(input.toStdWString());if(seq.info.frames<2)throw std::runtime_error("原版日缘稳像至少需要两幅图像");
        body+="local files={\n";for(uint32_t i=0;i<seq.info.frames;++i){
            const auto path=seq.imagePath(i);if(path.empty())throw std::runtime_error("原版日缘稳像需要图像目录");
            body+=quoted(QString::fromStdWString(path.wstring()))+",\n";
        }
        const auto crop=p.value("canvas")=="保留全部"?"imppg.PAD":"imppg.CROP";
        const auto sub=p.value("subpixel")=="关闭"?"false":"true";
        const QString mode=id=="imppg-phase"?"imppg.STANDARD":"imppg.SOLAR_LIMB";
        return body+"}\nimppg.align_images(files,"+mode+","+crop+","+sub+",PP_OUTPUT_DIR,'_aligned',nil)\n";
    }
    if(id!="imppg-original"){
        const auto val=[&](const char* key,double fallback,double lo,double hi){
            bool ok=false;double v=p.value(key,QString::number(fallback)).toDouble(&ok);
            if(!ok||!std::isfinite(v)||v<lo||v>hi)throw std::runtime_error(("无效的 ImPPG 参数："+QString(key)).toStdString());
            return QString::number(v,'g',14);
        };
        if(id=="imppg-channel"||id=="imppg-channel-settings"){
            if(sms::inspectRaster(input.toStdWString()).channels!=3)throw std::runtime_error("请使用 RGB 图像");
            body+="local r,g,b=imppg.load_image_split_rgb(PP_INPUT)\n";
            if(id=="imppg-channel"){
                const auto ch=p.value("channel","R").toLower();
                if(!QStringList{"r","g","b"}.contains(ch))throw std::runtime_error("请选择 R、G 或 B 通道");
                return body+ch+":save(PP_OUTPUT,imppg.TIFF_32F)\n";
            }
            bool selected=false;
            for(const QString ch:{"r","g","b"}){
                const auto file=p.value(ch);
                if(file.isEmpty())continue;
                if(!QFileInfo(file).isFile())throw std::runtime_error(("找不到通道预设 "+file).toStdString());
                selected=true;
                body+=ch+"=imppg.process_image("+ch+",imppg.load_settings("+quoted(QFileInfo(file).absoluteFilePath())+"))\n";
            }
            if(!selected)throw std::runtime_error("请至少选择一个通道的 XML 预设");
            return body+"imppg.combine_rgb(r,g,b):save(PP_OUTPUT,imppg.TIFF_32F)\n";
        }
        body+="local image=imppg.load_image(PP_INPUT)\n";
        if(id=="imppg-exposure"){
            body+="image:multiply("+val("factor",1.25,0,64)+")\n";
        }else if(id=="imppg-awb"||id=="imppg-align-rgb"){
            if(sms::inspectRaster(input.toStdWString()).channels!=3)throw std::runtime_error("原版颜色操作需要 RGB 图像");
            body+=id=="imppg-awb"?"image:awb()\n":"image:align_rgb()\n";
        }else{
            body+="local s=imppg.new_settings()\ns:lr_deconv_num_iters(0)\ns:unsh_mask_amount(0,1)\ns:normalization_enabled(false)\n";
            if(id=="imppg-normal"){
                auto low=val("low",0,0,1),high=val("high",1,0,1);
                if(low.toDouble()>=high.toDouble())throw std::runtime_error("目标白点必须高于黑点");
                body+="s:normalization_enabled(true)\ns:normalization_min("+low+")\ns:normalization_max("+high+")\n";
            }else if(id=="imppg-rl"){
                auto iter=val("iterations",5,0,100);if(iter.toDouble()!=std::floor(iter.toDouble()))throw std::runtime_error("迭代数必须是整数");
                body+="s:lr_deconv_sigma("+val("sigma",1.3,.2,8)+")\ns:lr_deconv_num_iters("+iter+")\ns:lr_deconv_deringing("+
                    (p.value("deringing","启用")=="启用"?"true":"false")+")\n";
            }else if(id=="imppg-fixed-usm"){
                body+="s:unsh_mask_adaptive(0,false)\ns:unsh_mask_sigma(0,"+val("sigma",1.5,.2,8)+")\ns:unsh_mask_amount(0,"+val("amount",1.5,0,5)+")\n";
            }else if(id=="imppg-usm"){
                body+="s:unsh_mask_adaptive(0,true)\ns:unsh_mask_sigma(0,"+val("sigma",1.5,.2,8)+")\ns:unsh_mask_amount_min(0,"+
                    val("min",1,0,5)+")\ns:unsh_mask_amount_max(0,"+val("max",1.5,0,5)+")\ns:unsh_mask_threshold(0,"+
                    val("threshold",.25,0,1)+")\ns:unsh_mask_twidth(0,"+val("width",.1,.001,1)+")\n";
            }else if(id=="imppg-points"){
                const auto points=QJsonDocument::fromJson(p.value("curve-points","[[0,0],[0.5,0.55],[1,1]]").toUtf8()).array();
                if(points.size()<2)throw std::runtime_error("曲线至少需要首尾两个点");
                double previous=-1;
                for(qsizetype i=0;i<points.size();++i){
                    const auto row=points[i].toArray();if(row.size()!=2)throw std::runtime_error("曲线控制点需要两个坐标");
                    const double x=row[0].toDouble(-1),y=row[1].toDouble(-1);
                    if(row.size()!=2||!(x>previous&&x<=1&&y>=0&&y<=1)||(i==0&&x!=0)||(i==points.size()-1&&x!=1))
                        throw std::runtime_error("横坐标必须从 0 严格递增到 1，纵坐标应在 0 到 1 之间");
                    const QString coords=QString::number(x,'g',15)+","+QString::number(y,'g',15);
                    if(i==0)body+="s:tc_set_point(0,"+coords+")\n";
                    else if(i+1==points.size())body+="s:tc_set_point("+QString::number(i)+","+coords+")\n";
                    else body+="s:tc_add_point("+coords+")\n";
                    previous=x;
                }
            }else if(id=="imppg-curve")body+="s:tc_add_point("+val("x",.5,.001,.999)+","+val("y",.55,0,1)+")\n";
            else throw std::runtime_error("未知的 ImPPG 操作");
            body+="image=imppg.process_image(image,s)\n";
        }
        return body+"image:save(PP_OUTPUT,imppg.TIFF_32F)\n";
    }
    auto preset=p.value("preset");const auto suffix=QFileInfo(preset).suffix().toLower();
    if(suffix=="xml")return body+"imppg.process_image_file(PP_INPUT,"+quoted(preset)+",PP_OUTPUT,imppg.TIFF_32F)\n";
    if(suffix!="lua")throw std::runtime_error("请选择 ImPPG 的 .lua 或 .xml 文件");
    QFile source(preset);if(!source.open(QIODevice::ReadOnly)||source.size()>16*1024*1024)throw std::runtime_error("无法读取 Lua 脚本");
    auto content=source.readAll();if(content.startsWith(QByteArray::fromHex("efbbbf")))content.remove(0,3);
    return body+"PP_SCRIPT_DIR="+quoted(QFileInfo(preset).absolutePath())+"\nlocal function user_script(...)\n"+QString::fromUtf8(content)+
        "\nend\nlocal result=user_script(PP_INPUT, PP_OUTPUT)\nif result~=nil then result:save(PP_OUTPUT,imppg.TIFF_32F) end\n";
}
}
QStringList runImppg(const QString& id,const QString& input,const QDir& job,const OriginalOptions& p,const QString& exe){
    QDir out(job.filePath("products"));if(!QDir().mkdir(out.path()))throw std::runtime_error("无法建立 ImPPG 输出目录");
    QTemporaryDir temp;if(!temp.isValid())throw std::runtime_error("无法创建脚本完成标志目录");
    const QString marker=temp.filePath("completed.txt"),script=job.filePath("process.lua");
    QString code="local function work()\n"+payload(id,input,out,p)+"\nend\nlocal ok,err=xpcall(work,debug.traceback)\n"+
        "local f=assert(io.open("+markerLiteral(marker)+",'wb')); f:write(ok and 'OK' or tostring(err)); f:close()\n";
    QFile f(script);auto data=code.toUtf8();if(!f.open(QIODevice::WriteOnly)||f.write(data)!=data.size()||!f.flush())throw std::runtime_error("无法写入任务脚本");f.close();
    QProcess proc;proc.setWorkingDirectory(QFileInfo(exe).absolutePath());proc.start(exe,QStringList{});if(!proc.waitForStarted())throw std::runtime_error(proc.errorString().toStdString());
    const DWORD pid=DWORD(proc.processId());
    auto main=waitWindow(proc,[&]()->HWND{for(auto w:windows(pid))if(GetMenu(w)&&caption(w).startsWith("ImPPG")&&GetMenuState(GetMenu(w),6013,MF_BYCOMMAND)!=UINT(-1))return w;return nullptr;},"无法找到 ImPPG 2.1 原版脚本菜单");
    ShowWindow(main,SW_SHOWNOACTIVATE);
    PostMessageW(main,WM_COMMAND,6013,0);
    HWND dialog=nullptr;
    auto browse=waitWindow(proc,[&]()->HWND{
        for(auto w:windows(pid))if(className(w)=="#32770")for(auto child:windows(pid,w))if(caption(child)=="filepicker"){
            for(auto b:windows(pid,child))if(className(b)=="Button"){dialog=w;return b;}
        }return nullptr;
    },"未能打开原版脚本面板，请检查 ImPPG 后端设置");
    PostMessageW(browse,BM_CLICK,0,0);
    HWND chooser=nullptr;
    auto edit=waitWindow(proc,[&]()->HWND{
        for(auto w:windows(pid))if(w!=dialog&&className(w)=="#32770"&&GetDlgItem(w,IDOK)){
            for(auto c:windows(pid,w))if(className(c)=="Edit"&&IsWindowVisible(c)){chooser=w;return c;}
        }return nullptr;
    },"原版脚本文件选择器没有打开");
    const auto native=QDir::toNativeSeparators(script).toStdWString();DWORD_PTR sent=0;
    if(!SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(native.c_str()),SMTO_ABORTIFHUNG,3000,&sent))throw std::runtime_error("无法填写原版脚本路径");
    PostMessageW(chooser,WM_COMMAND,IDOK,reinterpret_cast<LPARAM>(GetDlgItem(chooser,IDOK)));
    auto start=waitWindow(proc,[&]()->HWND{
        if(IsWindow(chooser)&&IsWindowVisible(chooser))return nullptr;
        const auto controls=windows(pid,dialog);
        const bool loaded=std::any_of(controls.begin(),controls.end(),[&](HWND w){return className(w)=="Static"&&QDir::fromNativeSeparators(caption(w))==script;});
        if(!loaded)return nullptr;
        // wxWidgets creates the Run button immediately after the selected filename label.
        for(auto w:controls)if(className(w)=="Button"&&GetDlgCtrlID(w)==GetDlgCtrlID(browse)+2&&IsWindowEnabled(w))return w;
        return nullptr;
    },"原版未装入指定的脚本");
    std::cerr<<"ImPPG: running the selected Lua script\n";
    PostMessageW(GetParent(start),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(start),BN_CLICKED),reinterpret_cast<LPARAM>(start));
    // A large sequence can take hours. The explicit completion marker is written after all saves.
    QElapsedTimer running;running.start();HWND progress=nullptr;
    for(auto w:windows(pid,dialog))if(className(w)=="msctls_progress32")progress=w;
    while(QFileInfo(marker).size()<=0){
        if(proc.waitForFinished(200)||!IsWindow(dialog))throw std::runtime_error("原版脚本窗口已关闭，任务未完成");
        if(IsWindowEnabled(start)&&running.elapsed()>5000){
            const auto complete=progress&&SendMessageW(progress,PBM_GETPOS,0,0)==100;
            if(complete||running.elapsed()>15000)throw std::runtime_error("原版 Lua 没有返回完成标志，请检查脚本语法和原版处理后端");
        }
        for(auto w:windows(pid))if(w!=dialog&&IsWindowVisible(w)&&className(w)=="#32770"&&GetDlgItem(w,IDOK))
            throw std::runtime_error(("ImPPG 报告错误："+caption(w)).toStdString());
    }
    QFile done(marker);if(!done.open(QIODevice::ReadOnly))throw std::runtime_error("读取原版脚本状态失败");
    const auto status=done.readAll();if(status!="OK")throw std::runtime_error(("ImPPG Lua："+QString::fromUtf8(status)).toStdString());
    proc.kill();proc.waitForFinished();
    auto files=originalImages(out);
    if(files.isEmpty())throw std::runtime_error("脚本未返回图像或写入 PP_OUTPUT_DIR");
    if(id=="imppg-limb"||id=="imppg-phase")return {out.absolutePath()};
    return files;
}
