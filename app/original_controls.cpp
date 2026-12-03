#include "original_controls.h"
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QTimer>
#include <windows.h>

namespace {
struct Entry {HWND w;QString type,text;};
QList<Entry> controls(DWORD pid,HWND parent=nullptr){
    struct List{DWORD pid;QList<Entry> entries;};List list{pid,{}};
    auto visit=[](HWND w,LPARAM ptr)->BOOL{
        auto& list=*reinterpret_cast<List*>(ptr);DWORD owner=0;GetWindowThreadProcessId(w,&owner);
        if(owner==list.pid){
            wchar_t type[128]{},text[1024]{};GetClassNameW(w,type,128);GetWindowTextW(w,text,1024);
            list.entries.append({w,QString::fromWCharArray(type),QString::fromWCharArray(text)});
        }
        return TRUE;
    };
    if(parent)EnumChildWindows(parent,visit,reinterpret_cast<LPARAM>(&list));else EnumWindows(visit,reinterpret_cast<LPARAM>(&list));
    return list.entries;
}
void click(HWND button){
    RECT r{};GetClientRect(button,&r);const auto point=MAKELPARAM(r.right/2,r.bottom/2);
    PostMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,point);PostMessageW(button,WM_LBUTTONUP,0,point);
}
bool setOutputFolder(const QList<Entry>& fields,const QString& path){
    for(const auto& button:fields)if(button.type=="TButton"&&button.text=="..."&&IsWindowVisible(button.w)){
        RECT rect{};GetWindowRect(button.w,&rect);
        for(const auto& e:fields)if(e.type=="TEdit"&&IsWindowVisible(e.w)&&GetParent(e.w)==GetParent(button.w)){
            RECT box{};GetWindowRect(e.w,&box);
            if(std::abs(rect.top-box.top)>4||box.right>rect.left+2)continue;
            const auto folder=QDir::toNativeSeparators(path+"/").toStdWString();DWORD_PTR reply=0;
            return SendMessageTimeoutW(e.w,WM_SETTEXT,0,reinterpret_cast<LPARAM>(folder.c_str()),SMTO_ABORTIFHUNG,2000,&reply)!=0;
        }
    }
    return false;
}
}
void openOriginalControls(QWidget* owner,QLabel* status,qint64 pid,const QString& id,
                          const QString& module,const QString& source,const QString& preset,const QString& outputDirectory,
                          std::function<bool(const QString&)> acceptImage){
    const bool filter=id=="registax-filter",wj=id=="wj-original",autoWave=id=="registax-wavelets"||filter,reg=id=="registax-original"||autoWave;
    if(!wj&&!reg)return;
    const QMap<QString,QPair<UINT,QString>> menus{
        {"图像测量",{39,"TDialogImageMeasurements"}},{"图像去自转",{123,"TDialogDeRotationOfImages"}},
        {"RGB 去自转",{124,"TDialogDeRotationOfRGBFrames"}},{"视频去自转",{125,"TDialogDeRotationOfVideoStreams"}},
        {"执行宏",{105,"TDialogExecuteMacroNew"}}};
    auto* timer=new QTimer(owner);timer->setInterval(200);
    QObject::connect(timer,&QTimer::timeout,owner,[=,stage=0,attempts=0,main=HWND(nullptr)]()mutable{
        if(++attempts>=(autoWave&&stage>=5?1500:130)){timer->stop();status->setText("可在原版窗口继续使用上方的素材和参数文件。");return;}
        auto top=controls(DWORD(pid));
        if(!main){
            for(const auto& e:top)if((wj&&e.type=="TDialogHauptfenster")||(reg&&e.type=="TMainForm"))main=e.w;
            if(!main)return;
        }
        if(filter&&(stage==9||stage==10||stage==12)){
            for(const auto& e:top)if(e.type=="#32770"&&IsWindowVisible(e.w))return;
            QList<Entry> tree;
            for(const auto& e:top)if(IsWindowVisible(e.w)){tree.append(e);tree.append(controls(DWORD(pid),e.w));}
            for(const auto& panel:tree)if(panel.text=="WaveletFilter_Panel"&&IsWindowVisible(panel.w)){
                const QString command=stage==12?"Set":"Load";
                for(const auto& e:controls(DWORD(pid),panel.w))if(e.text==command&&IsWindowVisible(e.w)&&IsWindowEnabled(e.w)){
                    click(e.w);stage=stage==12?5:11;attempts=0;return;
                }
            }
            if(stage==9)for(const auto& e:tree)if(e.text.simplified()=="Wavelet Filter"&&e.type.contains("Button")&&IsWindowEnabled(e.w)&&IsWindowVisible(e.w)){
                click(e.w);stage=10;attempts=0;return;
            }
            return;
        }
        if(autoWave&&(stage==5||stage==6)){
            for(const auto& e:top)if(e.type=="#32770"&&IsWindowVisible(e.w))return;
            const auto fields=controls(DWORD(pid),main);
            HWND panel=nullptr,whole=nullptr;
            for(const auto& e:fields)if(e.text=="Do All"&&IsWindowVisible(e.w)){panel=GetParent(e.w);whole=e.w;break;}
            if(!panel||!IsWindowEnabled(main))return;
            if(stage==5){
                if(IsWindowEnabled(whole))click(whole);
                status->setText("已载入六层参数，正在计算整幅小波图像。");stage=6;attempts=0;return;
            }
            if(attempts<4)return;
            // The Stack and Wavelet pages both have a "Save image" button.
            // Only the sibling of Do All exports the wavelet result.
            for(const auto& e:fields)if(e.text.compare("Save image",Qt::CaseInsensitive)==0&&GetParent(e.w)==panel&&IsWindowVisible(e.w)&&IsWindowEnabled(e.w)){
                click(e.w);stage=7;attempts=0;return;
            }
            return;
        }
        if(autoWave&&stage==8){
            for(const auto& e:top)if(e.type=="#32770"&&IsWindowVisible(e.w))return;
            for(const auto& f:QDir(outputDirectory).entryInfoList({"wavelet-result.*"},QDir::Files))
                if(f.size()&&acceptImage&&acceptImage(f.absoluteFilePath())){timer->stop();return;}
            return;
        }
        if(stage==3){
            for(const auto& dialog:top)if(dialog.type=="#32770"&&IsWindowVisible(dialog.w))return;
            if(setOutputFolder(controls(DWORD(pid),main),outputDirectory))status->setText("原版图像去自转的输出目录已设置为本任务目录。");
            timer->stop();return;
        }
        if(wj&&stage==0){
            wchar_t title[180]{};GetWindowTextW(main,title,180);const auto menu=menus.value(module);
            // Delphi initializes its nested, owner-drawn menus after creating the main window.
            if(!GetMenu(main)||!IsWindowVisible(main)||!QString::fromWCharArray(title).contains("12.5.1")||attempts<8)return;
            if(menu.second.isEmpty()){timer->stop();return;}
            PostMessageW(main,WM_COMMAND,menu.first,0);stage=1;return;
        }
        QString path=preset;
        if(filter&&stage==11)path=QFileInfo(preset).dir().filePath("applied.rsf");
        if(autoWave&&stage==7)path=QDir(outputDirectory).filePath("wavelet-result.png");
        if(wj&&path.isEmpty()&&module=="图像测量")path=source;
        if(reg&&stage==0){
            for(const auto& w:top)if(w.type=="TSplashForm"&&IsWindowVisible(w.w))return;
            wchar_t title[260]{};GetWindowTextW(main,title,260);
            if(QString::fromWCharArray(title).contains("processing",Qt::CaseInsensitive)){stage=1;return;}
            if(!QString::fromWCharArray(title).startsWith("RegiStax V6",Qt::CaseInsensitive)||attempts<8)return;
            for(const auto& e:controls(DWORD(pid),main))if(e.type=="TSpTBXToolbar.UnicodeClass"&&e.text=="ButtonBar"&&IsWindowVisible(e.w)){
                // Select is the first item of RegiStax 6's owner-drawn button bar.
                RECT bar{};GetClientRect(e.w,&bar);if(bar.bottom<=0||bar.right<2*bar.bottom)return;
                const auto point=MAKELPARAM(bar.bottom,bar.bottom/2);
                PostMessageW(e.w,WM_LBUTTONDOWN,MK_LBUTTON,point);PostMessageW(e.w,WM_LBUTTONUP,0,point);
                stage=4;return;
            }
            return;
        }
        if(reg&&stage==4)path=source;
        if(reg&&stage==1&&!path.endsWith(".rwv",Qt::CaseInsensitive)){timer->stop();return;}
        if(stage<=1){
            auto fields=controls(DWORD(pid),main);
            if(wj){
                auto forms=top;forms.append(fields);HWND form=nullptr;
                for(const auto& e:forms)if(e.type==menus.value(module).second){form=e.w;break;}
                if(!form){if(attempts%25==0)stage=0;return;}
                status->setText("已打开原版模块："+module);
                if(path.isEmpty()||module=="执行宏"){
                    if(module=="图像去自转"){stage=3;return;}
                    timer->stop();return;
                }
                fields=controls(DWORD(pid),form);
                const auto suffix=QFileInfo(path).suffix().toLower();
                if(module=="图像去自转"&&suffix=="ims"){
                    for(const auto& e:fields)if(e.type=="TStringGrid"&&IsWindowVisible(e.w)){
                        PostMessageW(e.w,WM_KEYDOWN,VK_INSERT,0);PostMessageW(e.w,WM_KEYUP,VK_INSERT,0);stage=2;return;
                    }
                    return;
                }
                const QMap<QString,QString> expected{{"图像测量","ims"},{"图像去自转","icm"},{"RGB 去自转","ics"},{"视频去自转","drs"}};
                if(!preset.isEmpty()&&suffix!=expected.value(module)){timer->stop();return;}
            }
            for(const auto& e:fields){
                if(!IsWindowVisible(e.w)||!IsWindowEnabled(e.w))continue;
                const bool fileButton=wj?(preset.isEmpty()?e.text.contains("(F7)"):e.text.contains("(F3)")):
                                         e.text.compare("Load Scheme",Qt::CaseInsensitive)==0;
                if(fileButton){click(e.w);stage=2;return;}
            }return;
        }
        for(const auto& dialog:top)if(dialog.type=="#32770"&&IsWindowVisible(dialog.w)&&GetDlgItem(dialog.w,IDOK)){
            for(const auto& edit:controls(DWORD(pid),dialog.w))if(edit.type=="Edit"&&IsWindowVisible(edit.w)){
                const auto native=QDir::toNativeSeparators(path).toStdWString();DWORD_PTR reply=0;
                if(!SendMessageTimeoutW(edit.w,WM_SETTEXT,0,reinterpret_cast<LPARAM>(native.c_str()),SMTO_ABORTIFHUNG,2000,&reply))return;
                PostMessageW(dialog.w,WM_COMMAND,IDOK,reinterpret_cast<LPARAM>(GetDlgItem(dialog.w,IDOK)));
                if(autoWave&&stage==7){stage=8;attempts=0;}
                else if(filter&&stage==11){stage=12;attempts=0;}
                else if(autoWave&&stage==2){stage=filter?9:5;attempts=0;}
                else if(reg&&stage==4)stage=1;
                else if(wj&&module=="图像去自转")stage=3;
                else timer->stop();
                status->setText("已将文件提交给原版窗口："+QFileInfo(path).fileName());return;
            }
        }
    });
    timer->start();
}
