#include "original_program.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <stdexcept>
#include <windows.h>

QString originalProgram(const QString& id,const QString& specified){
    if(!specified.isEmpty()){
        QFileInfo file(specified);
        if(id=="pipp"&&file.fileName().compare("PIPP.exe",Qt::CaseInsensitive)==0)
            file.setFile(file.absoluteDir(),"pipp_core.exe");
        return file.isFile()&&file.isExecutable()?file.absoluteFilePath():QString{};
    }
    if(id=="wj"){
        QFileInfo configured(qEnvironmentVariable("WINJUPOS_EXE"));
        if(configured.isFile()&&configured.isExecutable())return configured.absoluteFilePath();
    }
    const auto app=QCoreApplication::applicationDirPath();
    const QStringList roots{QDir(app).filePath("local-tools"),QDir(app).filePath("../../local-tools"),
        qEnvironmentVariable("ProgramFiles"),qEnvironmentVariable("ProgramFiles(x86)"),"D:/"};
    QStringList names,patterns;
    if(id=="pipp"){names={"pipp_core.exe"};patterns={"PIPP*"};}
    else if(id=="pipp-ui"){names={"PIPP.exe"};patterns={"PIPP*"};}
    else if(id=="as4"){names={"AutoStakkert.exe"};patterns={"AutoStakkert*"};}
    else if(id=="registax"){names={"RegiStax6.exe"};patterns={"RegiStax*"};}
    else if(id=="imppg"){names={"imppg.exe","imppg-win64/imppg.exe"};patterns={"ImPPG*"};}
    else if(id=="astro"){names={"AstroSurface.exe","AstroSurface X3/AstroSurface.exe"};patterns={"AstroSurface*"};}
    else if(id=="wj"){names={"WinJUPOS.x64.exe","WinJUPOS.win32.exe","WinJUPOS.exe"};patterns={"WinJUPOS*"};}
    for(const auto& root:roots)if(!root.isEmpty()){
        QDir base(root);
        for(const auto& dir:base.entryList(patterns,QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name|QDir::Reversed)){
            for(const auto& name:names){
                QFileInfo info(base.filePath(dir+"/"+name));if(info.isFile())return info.canonicalFilePath();
            }
        }
    }
    for(const auto& name:names){auto path=QStandardPaths::findExecutable(name);if(!path.isEmpty())return path;}
    return {};
}
void ownChildProcesses(){
    // The desktop cancels a helper with TerminateProcess. Its children must stop too.
    static HANDLE job=[]{
        HANDLE h=CreateJobObjectW(nullptr,nullptr);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(h&&SetInformationJobObject(h,JobObjectExtendedLimitInformation,&limits,sizeof(limits))&&AssignProcessToJobObject(h,GetCurrentProcess()))return h;
        if(h)CloseHandle(h);return HANDLE(nullptr);
    }();
    if(!job)throw std::runtime_error("无法建立可取消的原版处理任务");
}
