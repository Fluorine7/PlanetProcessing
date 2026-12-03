#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wrl/client.h>
#include <UIAutomation.h>
#include "original_jobs.h"
#include "core.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QThread>
#include <cmath>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
namespace {
struct Apartment{
    HRESULT result=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
};
QString text(IUIAutomationElement* element){
    BSTR s=nullptr;QString value;
    if(SUCCEEDED(element->get_CurrentName(&s))&&s)value=QString::fromWCharArray(s,SysStringLen(s)).simplified();
    SysFreeString(s);return value;
}
QString classOf(HWND w){wchar_t name[128]{};GetClassNameW(w,name,128);return QString::fromWCharArray(name);}
struct Session{
    DWORD pid;
    ComPtr<IUIAutomation> ui;
    QProcess& process;
    explicit Session(QProcess& child):pid(DWORD(child.processId())),process(child){
        if(FAILED(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&ui))))
            throw std::runtime_error("无法连接 Windows UI Automation");
    }
    QList<HWND> windows()const{
        QList<HWND> list;std::pair<DWORD,QList<HWND>*> ctx{pid,&list};
        EnumWindows([](HWND w,LPARAM arg)->BOOL{
            auto& p=*reinterpret_cast<std::pair<DWORD,QList<HWND>*>*>(arg);DWORD id=0;GetWindowThreadProcessId(w,&id);
            if(id==p.first&&IsWindowVisible(w))p.second->append(w);return TRUE;
        },reinterpret_cast<LPARAM>(&ctx));return list;
    }
    template<class F> void until(F ready,const char* failure,int ms=20000){
        QElapsedTimer timer;timer.start();
        while(timer.elapsed()<ms){
            if(ready())return;
            if(process.waitForFinished(100))throw std::runtime_error("AstroSurface 在处理完成前退出");
        }
        throw std::runtime_error(failure);
    }
    ComPtr<IUIAutomationElement> find(HWND w,CONTROLTYPEID type,QString prefix)const{
        ComPtr<IUIAutomationElement> root;
        if(FAILED(ui->ElementFromHandle(w,&root))||!root)return {};
        VARIANT v{};v.vt=VT_I4;v.lVal=type;ComPtr<IUIAutomationCondition> match;
        if(FAILED(ui->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&match)))return {};
        ComPtr<IUIAutomationElementArray> items;if(FAILED(root->FindAll(TreeScope_Descendants,match.Get(),&items))||!items)return {};
        int count=0;items->get_Length(&count);
        for(int i=0;i<count;++i){
            ComPtr<IUIAutomationElement> e;BOOL hidden=TRUE,enabled=FALSE;
            if(FAILED(items->GetElement(i,&e))||!e)continue;
            e->get_CurrentIsOffscreen(&hidden);e->get_CurrentIsEnabled(&enabled);
            if(!hidden&&enabled&&text(e.Get()).startsWith(prefix,Qt::CaseInsensitive))return e;
        }
        return {};
    }
    bool click(HWND window,IUIAutomationElement* element)const{
        RECT r{};if(!element||FAILED(element->get_CurrentBoundingRectangle(&r))||r.right<=r.left||r.bottom<=r.top)return false;
        POINT p{(r.left+r.right)/2,(r.top+r.bottom)/2};if(!ScreenToClient(window,&p))return false;
        auto pos=MAKELPARAM(p.x,p.y);PostMessageW(window,WM_MOUSEMOVE,0,pos);PostMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,pos);
        return PostMessageW(window,WM_LBUTTONUP,0,pos);
    }
    void menu(HWND main,const QString& category,const QString& name){
        QElapsedTimer retry;retry.start();bool first=true;
        until([&]{
            for(auto w:windows())if(w!=main&&classOf(w).startsWith("Qt5")){
                auto item=find(w,UIA_MenuItemControlTypeId,name);
                if(item&&click(w,item.Get()))return true;
            }
            if(first||retry.elapsed()>650){
                auto heading=find(main,UIA_MenuItemControlTypeId,category);
                if(heading){click(main,heading.Get());retry.restart();first=false;}
            }
            return false;
        },"在 AstroSurface X3 中找不到指定菜单");
    }
    void file(const QString& path){
        HWND dialog=nullptr;
        until([&]{
            for(auto w:windows())if(classOf(w)=="#32770"&&GetDlgItem(w,IDOK)){
                HWND edit=nullptr;
                EnumChildWindows(w,[](HWND c,LPARAM arg)->BOOL{
                    if(classOf(c)=="Edit"&&IsWindowVisible(c)){*reinterpret_cast<HWND*>(arg)=c;return FALSE;}return TRUE;
                },reinterpret_cast<LPARAM>(&edit));
                if(!edit)continue;
                auto native=QDir::toNativeSeparators(path).toStdWString();DWORD_PTR reply=0;
                if(!SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(native.c_str()),SMTO_ABORTIFHUNG,2500,&reply))return false;
                PostMessageW(w,WM_COMMAND,IDOK,reinterpret_cast<LPARAM>(GetDlgItem(w,IDOK)));dialog=w;return true;
            }return false;
        },"原版文件选择器未就绪");
        until([&]{return !IsWindowVisible(dialog);},"原版未接受选定文件");
    }
};
struct Field{const char* key;const char* label;double initial,low,high;};
struct Action{QString category,title;QList<Field> fields;};
const QMap<QString,Action> actions{
 {"astro-equalize",{"IMAGE TOOLS","Contrast : Equalize Histogram",{{"strength","Strength",10,0,20}}}},
 {"astro-hsl",{"IMAGE TOOLS","Hue and Saturation",{{"hue","Hue",0,-180,180},{"sat","Saturation",0,-50,50},{"light","Lightness",0,-50,50}}}},
 {"astro-local",{"IMAGE TOOLS","Contrast : Local Contrast",{{"strength","Strength",4,0,20}}}},
 {"astro-hdr",{"IMAGE TOOLS","Contrast : HDR",{{"reveal","Intensity Reveal",15,10,40},{"range","Adjust Range",0,0,40000},{"sat","Color Saturation",0,-20,140}}}},
 {"astro-noise",{"Filters","Color Noise",{{"radius","Clean Color Noise",1,0,8},{"sat","Saturation",0,-20,120},{"gain","Gain %",100,50,200}}}},
 {"astro-motion",{"Filters","Motion Blur Reducer",{{"distance","Distance",2,2,20},{"angle","Direction / Angle",0,-90,90},{"noise","Noise factor",100,1,500}}}}
};
}
QStringList runAstro(const QString& id,const QString& input,const QDir& job,const OriginalOptions& opts,const QString& exe){
    const auto action=actions.value(id);if(action.fields.isEmpty())throw std::runtime_error("未知的 AstroSurface 操作");
    if(id=="astro-hsl"&&sms::inspectRaster(input.toStdWString()).channels!=3)
        throw std::runtime_error("色相、饱和度与明度需要 RGB 图像");
    // Validate before launching the original application. Never send arbitrary menu names or commands.
    QList<double> values;
    for(const auto& field:action.fields){bool ok=false;double n=opts.value(field.key,QString::number(field.initial)).toDouble(&ok);
        if(!ok||!std::isfinite(n)||n<field.low||n>field.high)throw std::runtime_error("AstroSurface 参数越界");values<<n;}
    const auto out=job.filePath("products");if(!QDir().mkdir(out))throw std::runtime_error("无法建立原版输出目录");
    const auto target=QDir(out).filePath("result.tif");Apartment apartment;
    QProcess process;process.setWorkingDirectory(QFileInfo(exe).absolutePath());process.start(exe,QStringList{});
    if(!process.waitForStarted())throw std::runtime_error("无法启动 AstroSurface X3");
    Session s(process);HWND main=nullptr;
    s.until([&]{for(auto w:s.windows())if(classOf(w)=="Qt5QWindowIcon"&&s.find(w,UIA_MenuItemControlTypeId,"Files")){main=w;return true;}return false;},"原版主菜单未就绪");
    s.menu(main,"Files","Open File or Video");s.file(input);
    s.menu(main,action.category,action.title);
    HWND dialog=nullptr;
    s.until([&]{for(auto w:s.windows())if(w!=main&&classOf(w).startsWith("Qt5")&&s.find(w,UIA_SpinnerControlTypeId,action.fields.front().label)){dialog=w;return true;}return false;},"原版参数面板未就绪");
    for(int i=0;i<action.fields.size();++i){
        auto e=s.find(dialog,UIA_SpinnerControlTypeId,action.fields[i].label);
        ComPtr<IUIAutomationRangeValuePattern> spin;
        if(!e||FAILED(e->GetCurrentPatternAs(UIA_RangeValuePatternId,IID_PPV_ARGS(&spin)))||!spin||FAILED(spin->SetValue(values[i])))
            throw std::runtime_error(("无法设置原版参数 "+QString(action.fields[i].label)).toStdString());
        double applied=0;if(FAILED(spin->get_CurrentValue(&applied))||std::abs(applied-values[i])>.00001)throw std::runtime_error("原版参数读回值不一致");
    }
    const bool neutral=((id=="astro-local"||id=="astro-equalize")&&values==QList<double>{0})||
        (id=="astro-hsl"&&values==QList<double>{0,0,0})||
        (id=="astro-hdr"&&values==QList<double>{10,0,0})||
        (id=="astro-noise"&&values==QList<double>{0,0,100});
    QElapsedTimer settled;settled.start();
    s.until([&]{
        auto ok=s.find(dialog,UIA_ButtonControlTypeId,"OK");
        if(ok)return s.click(dialog,ok.Get());
        if(neutral&&settled.elapsed()>700){
            auto cancel=s.find(dialog,UIA_ButtonControlTypeId,"Cancel");
            return cancel&&s.click(dialog,cancel.Get());
        }
        return false;
    },
        "原版处理确认按钮未就绪",180000);
    s.until([&]{return !IsWindowVisible(dialog);},"原版处理未完成",180000);
    s.menu(main,"Files","Save As");s.file(target);
    s.until([&]{return QFileInfo(target).size()>0;},"原版未输出 TIFF");
    s.until([&]{try{sms::readImage(target.toStdWString());return true;}catch(...){return false;}},"原版 TIFF 未写完");
    process.terminate();if(!process.waitForFinished(1200)){process.kill();process.waitForFinished();}
    return {target};
}
