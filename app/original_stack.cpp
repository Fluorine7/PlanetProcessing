#include "original_jobs.h"
#include "original_recording.h"
#include "core.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <iostream>
#include <cmath>
#include <stdexcept>
#include <windows.h>

QStringList originalImages(const QDir& dir,bool recursive){
    QDirIterator it(dir.absolutePath(),{"*.tif","*.tiff","*.fit","*.fits","*.fts","*.png","*.bmp","*.ser","*.avi"},
                    QDir::Files,recursive?QDirIterator::Subdirectories:QDirIterator::NoIteratorFlags);
    QStringList files;while(it.hasNext())files<<it.next();files.sort(Qt::CaseInsensitive);return files;
}
namespace {
bool run(const QString& exe,const QStringList& args,const QString& working,bool watch=false){
    QProcess proc;proc.setWorkingDirectory(working);
    proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* p){
        p->startupInfo->dwFlags|=STARTF_USESHOWWINDOW;p->startupInfo->wShowWindow=SW_HIDE;
    });
    proc.start(exe,args);if(!proc.waitForStarted())throw std::runtime_error(proc.errorString().toStdString());
    QElapsedTimer idle,sample;idle.start();sample.start();
    quint64 previousTime=0,previousBytes=0;
    while(!proc.waitForFinished(400)){
        if(proc.state()==QProcess::NotRunning)break;
        if(watch){
            struct Context{DWORD pid;bool modal=false;} ctx{DWORD(proc.processId())};
            EnumWindows([](HWND w,LPARAM cookie)->BOOL{
                auto& ctx=*reinterpret_cast<Context*>(cookie);DWORD pid=0;GetWindowThreadProcessId(w,&pid);
                wchar_t name[64]{};GetClassNameW(w,name,64);
                if(pid==ctx.pid&&IsWindowVisible(w)&&QString::fromWCharArray(name)=="#32770"){ctx.modal=true;return FALSE;}return TRUE;
            },reinterpret_cast<LPARAM>(&ctx));
            if(ctx.modal){proc.kill();proc.waitForFinished();throw std::runtime_error("AS!4 原版弹出交互或错误对话框，请在原版核对输入与会话设置");}
            if(sample.elapsed()>=5000){
                sample.restart();
                HANDLE handle=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,ctx.pid);
                if(!handle){idle.restart();continue;}
                FILETIME start,end,kernel,user;IO_COUNTERS io{};
                const bool known=GetProcessTimes(handle,&start,&end,&kernel,&user)&&GetProcessIoCounters(handle,&io);
                CloseHandle(handle);
                if(!known){idle.restart();continue;}
                const auto ticks=[](FILETIME t){return (quint64(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
                const quint64 cpu=ticks(kernel)+ticks(user),bytes=io.ReadTransferCount+io.WriteTransferCount;
                // Keep the full runtime available to long captures. Detect a sleeping
                // engine using cumulative work, independent of its total elapsed time.
                if(cpu-previousTime>=2500000||bytes!=previousBytes){previousTime=cpu;previousBytes=bytes;idle.restart();}
                if(idle.elapsed()>=120000){proc.kill();proc.waitForFinished();return false;}
            }
        }
    }
    if(proc.exitCode()!=0||proc.exitStatus()!=QProcess::NormalExit)
        throw std::runtime_error(("原程序退出失败："+QString::fromUtf8(proc.readAllStandardError()).right(500)).toStdString());
    return true;
}
QString readSession(const QString& path){
    QFile file(path);if(!file.open(QIODevice::ReadOnly)||file.size()>64*1024*1024)throw std::runtime_error("无法读取 AS!4 会话");
    const auto bytes=file.readAll();QStringDecoder utf8(QStringDecoder::Utf8);QString result=utf8.decode(bytes);
    if(utf8.hasError())result=QString::fromLocal8Bit(bytes);
    if(!result.startsWith("<AutoStakkert>")||!result.contains("</AutoStakkert>"))throw std::runtime_error("无效的 .as3 会话");
    return result;
}
}
QStringList runOriginalStack(const QString& input,const QDir& job,const OriginalOptions& p,const QString& exe){
    QTemporaryDir install(job.filePath(".as4-XXXXXX"));if(!install.isValid())throw std::runtime_error("无法建立原版 AS!4 任务目录");
    const QDir source=QFileInfo(exe).absoluteDir();
    const auto isolated=install.filePath("AutoStakkert.exe");
    if(!QFile::copy(exe,isolated))throw std::runtime_error("无法复制任务专用 AS!4 程序");
    for(const auto& file:source.entryList({"*.dll","*.acf","AutoStakkert.ini"},QDir::Files)){
        if(!QFile::copy(source.filePath(file),install.filePath(file)))throw std::runtime_error("无法准备 AS!4 运行文件");
    }
    const auto recording=originalRecording(input,job.filePath("sequence.ser"));
    if(p.value("experimental")=="as4-sigma"&&p.value("passes","一次")!="关闭"){
        sms::SerReader reader(recording.toStdWString());
        if(reader.info.color!=0)throw std::runtime_error("AS!4 的 Sigma 剔除只支持单色录像。可先使用 PIPP 原版序列转单色选择所需通道。");
    }
    auto preset=p.value("session");
    if(preset.isEmpty()){
        preset=job.filePath("generated.as3");
        bool ok=false;const auto size=p.value("ap-size","48").toInt(&ok);
        if(!ok||size<16||size>256)throw std::runtime_error("新会话的对齐点尺寸须为 16–256 px");
        QStringList args{"save-as3",recording,"--output",preset,"--ap-size",QString::number(size),
            "--target",p.value("ap-target")=="月面或日面"?"surface":"planet"};
        if(!p.value("aps").isEmpty())args<<"--aps"<<p.value("aps");
        run(QDir(QCoreApplication::applicationDirPath()).filePath("sms_cli.exe"),args,job.absolutePath());
    }
    QMap<QString,QString> overrides;
    auto setting=[&](const QString& key,double def,double low,double high){
        bool ok=false;double v=p.value(key,QString::number(def)).toDouble(&ok);
        if(!ok||!std::isfinite(v)||v<low||v>high)throw std::runtime_error(("无效的 AS!4 参数 "+key).toStdString());
        return QString::number(v,'f',5);
    };
    if(p.value("experimental")=="as4-field"){
        const QString prefix="_experimental_rotation_";
        overrides[prefix+"enabled"]="True";
        overrides[prefix+"observer_latitude"]=setting("lat",0,-90,90);
        overrides[prefix+"object_altitude"]=setting("alt",45,0,90);
        overrides[prefix+"object_azimuth"]=setting("az",0,0,360);
        overrides[prefix+"recording_duration"]=setting("duration",60,.001,3600);
        const QString mode=p.value("angle-mode",p.contains("first-angle")||p.contains("last-angle")?"手动指定首末角":"从首帧观测方位计算");
        if(mode=="手动指定首末角"){
            overrides[prefix+"first_frame"]=setting("first-angle",0,-3600,3600);
            overrides[prefix+"last_frame"]=setting("last-angle",0,-3600,3600);
        }else{
            sms::ObserverRotation observer{overrides[prefix+"observer_latitude"].toFloat(),overrides[prefix+"object_altitude"].toFloat(),
                overrides[prefix+"object_azimuth"].toFloat(),overrides[prefix+"recording_duration"].toFloat()};
            const double initial=sms::observerFieldAngle(observer,0);
            double correction=std::remainder(initial-sms::observerFieldAngle(observer,observer.durationSeconds),360.);
            if(mode=="从观测方位计算并反号")correction=-correction;
            overrides[prefix+"first_frame"]="0";overrides[prefix+"last_frame"]=QString::number(correction,'f',6);
        }
    }else if(p.value("experimental")=="as4-drizzle"){
        const QString mode=p.value("mode","Drizzle 1.5x");
        if(!QStringList{"None","Drizzle 1.5x","Drizzle 3.0x","Resample 2.0x"}.contains(mode))
            throw std::runtime_error("无效的 AS!4 输出倍率");
        if(mode.startsWith("Resample")&&sms::SerReader(recording.toStdWString()).info.color!=0)
            throw std::runtime_error("AS!4 的 Resample 模式需要单色录像");
        overrides["_advanced_drizzle_resample"]=mode;
    }else if(p.value("experimental")=="as4-reference"){
        const bool fixed=p.value("ref-mode","自动")=="手动";
        auto count=setting("frames",20,10,1000).toDouble();
        if(count!=std::floor(count)||(fixed&&count>sms::SerReader(recording.toStdWString()).info.frames))
            throw std::runtime_error("手动参考帧数必须为整数，且不能超过录像帧数");
        overrides["_reference_size_auto"]=fixed?"False":"True";
        overrides["_reference_size_manual"]=fixed?"True":"False";
        overrides["_reference_size_percentage"]="False";
        overrides["_reference_num_frames"]=QString::number(int(count));
        overrides["_reference_midpoint_percentage"]=setting("midpoint",100,5,100);
        overrides["_reference_last_stack"]=p.value("double")=="启用"?"True":"False";
    }else if(p.value("experimental")=="as4-quality"){
        const double robust=setting("noise",4,2,8).toDouble();
        if(robust!=std::floor(robust))throw std::runtime_error("估质抗噪等级必须是整数");
        overrides["_quality_auto"]=p.value("auto")=="自动"?"True":"False";
        overrides["_quality_gradient_noise_robust"]=QString::number(int(robust));
        overrides["_quality_gradient_local"]=p.value("local","局部")=="局部"?"True":"False";
    }else if(p.value("experimental")=="as4-sigma"){
        const auto mode=p.value("passes","一次");const int passes=QStringList{"关闭","一次","两次"}.indexOf(mode);
        if(passes<0)throw std::runtime_error("无效的 Sigma 剔除次数");
        overrides["_experimental_sigma_clipping"]=QString::number(passes);
        if(passes){overrides["_advanced_drizzle_resample"]="None";overrides["_menu_color"]="Grayscale";}
    }else if(p.value("experimental")=="as4-banding"){
        overrides["_menu_image_calibration_row_noise"]=p.value("rows","启用")=="启用"?"True":"False";
        overrides["_menu_image_calibration_column_noise"]=p.value("columns")=="启用"?"True":"False";
        overrides["_menu_image_calibration_new_background"]=p.value("fixed")=="启用"?"True":"False";
        overrides["_experimental_row_column_calibration_fixed_background_value"]=setting("background",10,0,100);
        overrides["_experimental_row_column_calibration_offset_percentile_sampling"]=setting("percentile",6,2,50);
    }else if(p.value("experimental")=="as4-prefilter"){
        const QString prefix="_experimental_pre_processing_";
        for(const QString axis:{"vertical","horizontal"}){
            const auto width=setting(axis,15,5,100);
            const bool on=p.contains(axis+"-on")?p.value(axis+"-on")=="启用":p.contains(axis);
            overrides[prefix+axis+"_blur_enabled"]=on?"True":"False";
            overrides[prefix+axis+"_blur"]=width;
        }
        overrides[prefix+"brightness_modifier"]=setting("brightness",10,10,50);
        overrides[prefix+"only_horizontal"]=p.value("horizontal-only")=="启用"?"True":"False";
    }
    if(p.value("custom")=="1"){
        auto whole=[&](QString key,int initial,int lo,int hi){
            bool ok=false;int v=p.value(key,QString::number(initial)).toInt(&ok);
            if(!ok||v<lo||v>hi)throw std::runtime_error(("AS!4 参数越界："+key).toStdString());
            return v;
        };
        auto flag=[&](QString key,bool enabled=false){return p.value(key,enabled?"启用":"关闭")=="启用"?"True":"False";};
        bool active=false;
        for(int k=1;k<=4;++k){
            auto i=QString::number(k);int pct=whole("pct"+i,k==1?20:0,0,100),frames=whole("frames"+i,0,0,1000000);
            active|=pct||frames;
            overrides["_stack_frames_percentage_"+i]=QString::number(pct);overrides["_stack_frames_num_"+i]=QString::number(frames);
        }
        if(!active)throw std::runtime_error("至少选一档叠加比例或帧数");
        overrides["_stack_normalize_stack"]=flag("normalize",true);overrides["_stack_normalize_stack_percentage"]=QString::number(whole("level",70,1,100));
        overrides["_stack_normalize_stack_independant_rgb"]=flag("independent");overrides["_stack_rgb_align"]=flag("align-rgb");
        overrides["_stack_sharpened"]=flag("sharpen");overrides["_stack_sharpened_raw_blend"]=QString::number(whole("raw",0,0,100));
    }
    auto lines=readSession(preset).split('\n');QStringList rewritten;
    bool inFiles=false,sawFiles=false,reuseTracking=false,skipTracking=false;
    int numberOfRecordings=0;
    for(auto line:lines){
        if(line.endsWith('\r'))line.chop(1);
        const auto stripped=line.trimmed();
        if(stripped=="Files"){
            if(sawFiles)throw std::runtime_error("AS!4 会话含重复 Files 区段");
            inFiles=sawFiles=true;rewritten<<"Files"<<"  file         "+QDir::toNativeSeparators(recording);continue;
        }
        if(inFiles){
            if(stripped.startsWith("file ")){
                const QFileInfo listed(QFileInfo(preset).dir(),stripped.mid(4).trimmed());
                reuseTracking=++numberOfRecordings==1&&listed==QFileInfo(input);continue;
            }
            if(stripped.isEmpty()||line.startsWith(' ')||line.startsWith('\t'))continue;
            inFiles=false;rewritten<<"";
        }
        if(!reuseTracking&&stripped=="Planet Stabilization"){skipTracking=true;continue;}
        if(skipTracking){
            if(stripped.isEmpty()||line.startsWith(' ')||line.startsWith('\t'))continue;
            skipTracking=false;
        }
        if(stripped.startsWith("_working_directory " ))line="  _working_directory   "+QDir::toNativeSeparators(job.absolutePath())+"\\";
        if(stripped.startsWith("_file_id "))line="  _file_id             0";
        const auto setting=stripped.section(' ',0,0);
        if(overrides.contains(setting))line="  "+setting.leftJustified(65,' ')+overrides.take(setting);
        // Output is consumed by the workbench. Suppress original after-save launch actions.
        if(stripped.startsWith("_stack_send_to_")&&stripped.endsWith("True"))line.replace(QRegularExpression("True\\s*$"),"False");
        rewritten<<line;
    }
    if(!sawFiles)throw std::runtime_error("AS!4 会话缺少 Files 区段");
    if(!overrides.isEmpty()){
        const int settings=rewritten.indexOf("Settings");
        if(settings<0)throw std::runtime_error("AS!4 会话缺少 Settings 区段");
        for(auto it=overrides.cbegin();it!=overrides.cend();++it)rewritten.insert(settings+1,"  "+it.key().leftJustified(65,' ')+it.value());
    }
    const auto replay=job.filePath("applied.as3"),log=install.filePath("debug_data/log.txt");
    QString products;
    auto execute=[&](const QString& subdir,const QString& logName){
        products=job.filePath(subdir);if(!QDir().mkdir(products))throw std::runtime_error("无法建立叠加结果目录");
        QSaveFile file(replay);const auto bytes=QByteArray::fromHex("efbbbf")+rewritten.join("\r\n").toUtf8();
        if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())throw std::runtime_error("无法保存实际应用的 AS!4 会话");
        const bool finished=run(isolated,{QDir::toNativeSeparators(replay),"/outputdirectory",QDir::toNativeSeparators(products),"/process","/exit","/hide"},install.path(),true);
        if(QFileInfo::exists(log))QFile::copy(log,job.filePath(logName));
        return finished;
    };
    if(!execute("stacks","as4.log")){
        if(!QFile::copy(replay,job.filePath("initial.as3")))throw std::runtime_error("无法保存首次叠加会话");
        const QString key="_status_num_cores";const QString value="  "+key.leftJustified(65,' ')+"1";
        auto pos=std::find_if(rewritten.begin(),rewritten.end(),[&](const QString& s){return s.simplified().section(' ',0,0)==key;});
        if(pos!=rewritten.end())*pos=value;
        else {const int section=rewritten.indexOf("Settings");if(section<0)throw std::runtime_error("会话缺少 Settings");rewritten.insert(section+1,value);}
        if(!execute("stacks-retry","as4-retry.log"))throw std::runtime_error("AS!4 停止计算和读写，单线程重试仍无进展。请查看任务目录中的两份 AS!4 日志");
    }
    auto files=originalImages(products,true);
    if(p.value("variants")!="含原版锐化副本"&&p.value("sharpen")!="启用"){
        auto raw=files;raw.removeIf([](const QString& f){return QFileInfo(f).completeBaseName().endsWith("_conv",Qt::CaseInsensitive);});
        if(!raw.isEmpty())files=raw;
    }
    if(files.isEmpty())throw std::runtime_error("AS!4 未在任务目录生成叠加图，请检查会话的输出格式与所选录像");
    return files;
}
