#include "original_jobs.h"
#include "original_program.h"
#include "original_controls.h"
#include "original_recording.h"
#include "core.h"
#include <QtWidgets>
#include <QJsonArray>
#include <QJsonDocument>
#include <iostream>
#include <cmath>

namespace {
void writeRegistaxFilter(const QDir& job,const OriginalOptions& params){
    const QString input=params.value("rsf");std::unique_ptr<QSettings> source;
    if(!input.isEmpty()){
        if(!QFileInfo(input).isFile())throw std::runtime_error("找不到所选的 RSF 核文件");
        source=std::make_unique<QSettings>(input,QSettings::IniFormat);
    }
    QSettings out(job.filePath("applied.rsf"),QSettings::IniFormat);out.setValue("TMainForm/FormVersion",0);
    int sum=0;
    for(int y=0;y<5;++y)for(int x=0;x<5;++x){
        // RegiStax numbers its matrix by column first, then row.
        const QString key=QString("TMainForm/Filter%1%2_Value").arg(x).arg(y);
        const int def=x==2&&y==2?50:(x>0&&x<4&&y>0&&y<4?6:0);
        bool ok=false;const double v=source?source->value(key).toString().toDouble(&ok):params.value(QString("k%1%2").arg(y).arg(x),QString::number(def)).toDouble(&ok);
        if(!ok||!std::isfinite(v)||v!=std::floor(v)||std::abs(v)>999)throw std::runtime_error("RSF 需要 25 个有效整数系数");
        sum+=int(v);out.setValue(key,int(v));
    }
    if(sum<=0)throw std::runtime_error("原版小波平滑核的系数总和必须为正");
    out.sync();if(out.status()!=QSettings::NoError)throw std::runtime_error("无法写出本次 RSF");
}
QString writeRegistaxScheme(const QDir& job,const OriginalOptions& p){
    const auto path=job.filePath("applied.rwv");QSettings ini(path,QSettings::IniFormat);
    auto integer=[&](QString key,double initial,double low,double high,int scale=1){
        bool ok=false;const double v=p.value(key,QString::number(initial)).toDouble(&ok);
        if(!ok||!std::isfinite(v)||v<low||v>high||std::abs(v*scale-std::round(v*scale))>.000001)
            throw std::runtime_error(("无效的 RegiStax 参数："+key).toStdString());
        return int(std::lround(v*scale));
    };
    ini.setValue("scheme/Linked",int(p.value("link","联动")=="联动"));
    ini.setValue("scheme/itemindex",int(p.value("scheme","线性")=="线性"));
    ini.setValue("method/itemindex",int(p.value("method","高斯")=="高斯"));
    ini.setValue("scheme/initial",integer("initial",1,1,16));ini.setValue("scheme/step",integer("step",0,0,16));
    for(int i=1;i<=6;++i){
        const auto n=QString::number(i),layer="/layer"+n;
        ini.setValue("checkbox"+layer,int(p.value("enabled-"+n,"启用")=="启用"));
        ini.setValue("slider"+layer,integer("gain-"+n,i==1?1:0,-.5,10,100));
        ini.setValue("Gauss"+layer,integer("sharp-"+n,.1,0,10,100));
        ini.setValue("Blur"+layer,integer("denoise-"+n,0,0,10,100));
    }
    ini.sync();if(ini.status()!=QSettings::NoError)throw std::runtime_error("无法保存本次原版 RWV");
    return path;
}
QStringList interactive(const QString& id,const QString& input,const QDir& job,const OriginalOptions& p,const QString& exe){
    const bool wj=id=="wj-original",reg=id.startsWith("registax-"),as=id=="as4-original";
    const QString title=wj?"WinJUPOS":reg?"RegiStax 6":as?"AutoStakkert! 4":"AstroSurface";
    const QStringList settingsTypes{"ims","ics","icm","drs","wjm"};
    const auto isSettings=[&](const QString& f){return settingsTypes.contains(QFileInfo(f).suffix().toLower());};
    QString recipe=p.value("preset");if(wj&&isSettings(input)&&recipe.isEmpty())recipe=input;
    const QMap<QString,QString> modules{{"ims","图像测量"},{"icm","图像去自转"},{"ics","RGB 去自转"},{"drs","视频去自转"},{"wjm","执行宏"}};
    const auto kind=QFileInfo(recipe).suffix().toLower();
    const auto sourceType=QFileInfo(input).suffix().toLower();
    const auto requested=p.value("module","根据输入自动选择");
    const QString module=requested=="根据输入自动选择"
        ? modules.value(kind,QStringList{"avi","ser"}.contains(sourceType)?"视频去自转":"图像测量")
        : requested;
    const QMap<QString,QString> operation{{"图像测量","Recording → Image measurement"},{"图像去自转","Tools → De-rotation of images"},
        {"RGB 去自转","Tools → De-rotation of R/G/B frames"},{"视频去自转","Tools → De-rotation of video streams"},{"执行宏","Administration → Macro execution"}};
    QDir products(job.filePath("products"));if(!QDir().mkdir(products.path()))throw std::runtime_error("无法创建原版输出目录");
    QDialog panel;panel.setWindowTitle(title+" · 原版处理任务");auto* box=new QVBoxLayout(&panel);
    auto* info=new QLabel(wj?operation.value(module)+"。在此模块载入素材或原版文件，完成后将结果另存到下方目录。":
        id=="registax-wavelets"?"正在载入六层参数、计算全幅并导回结果。如需手工保存，请用 Wavelet 页 Do All 同一栏的 Save image。":
        reg?"若仍在 Align 页，点 Select 选择下方素材。在 Wavelet 页可用 Load Scheme 载入 RWV，也可在宏面板加载已有宏。处理后将结果另存到本任务目录。":
        as?"已为原版设置本任务的输出目录。在 AS!4 中分析、布点并 Stack，再选择需要传回工作台的叠加图。":
        "在 AstroSurface 中打开下列图像，应用 Local Processing 或组合滤镜，再将结果另存到本任务目录。");
    info->setWordWrap(true);box->addWidget(info);
    auto pathRow=[&](const QString& label,const QString& value){
        if(value.isEmpty())return;
        auto* row=new QHBoxLayout;row->addWidget(new QLabel(label));auto* field=new QLineEdit(QDir::toNativeSeparators(value));
        field->setReadOnly(true);row->addWidget(field,1);auto* copy=new QPushButton("复制");row->addWidget(copy);
        QObject::connect(copy,&QPushButton::clicked,&panel,[field]{QApplication::clipboard()->setText(field->text());});box->addLayout(row);
    };
    pathRow("素材",input);if(recipe!=input)pathRow("原版文件",recipe);pathRow("结果目录",products.path());
    auto* message=new QLabel;message->setWordWrap(true);box->addWidget(message);
    auto* actions=new QHBoxLayout;box->addLayout(actions);
    auto* folder=new QPushButton("打开结果目录");actions->addWidget(folder);
    QObject::connect(folder,&QPushButton::clicked,&panel,[&]{QDesktopServices::openUrl(QUrl::fromLocalFile(products.path()));});
    auto* finish=new QPushButton("选择已保存结果并继续… (F6)");actions->addWidget(finish);
    finish->setShortcut(QKeySequence(Qt::Key_F6));finish->setDefault(true);
    auto* stop=new QPushButton("取消任务");actions->addWidget(stop);
    QObject::connect(stop,&QPushButton::clicked,&panel,&QDialog::reject);
    QStringList selected;
    QObject::connect(finish,&QPushButton::clicked,&panel,[&]{
        const auto files=QFileDialog::getOpenFileNames(&panel,"选择本次原版处理结果",products.path(),
            wj?"图像、录像或原版文件 (*.fit *.fits *.fts *.tif *.tiff *.png *.bmp *.ser *.avi *.ims *.icm *.ics *.drs *.wjm)":"处理图像 (*.fit *.fits *.fts *.tif *.tiff *.png *.bmp)");
        if(files.isEmpty())return;
        const auto base=products.canonicalPath()+"/";QStringList verified;
        try{
            for(const auto& file:files){
                QFileInfo f(file);auto path=f.canonicalFilePath();
                if(!path.startsWith(base,Qt::CaseInsensitive)||!f.size())throw std::runtime_error("请选择此次新建任务结果目录中的有效文件");
                if(wj&&(f.suffix().compare("ims",Qt::CaseInsensitive)==0||f.suffix().compare("icm",Qt::CaseInsensitive)==0)){
                    QFile doc(path);const auto signature=QByteArray(1,char(7))+"**"+f.suffix().toUpper().toLatin1()+"**";
                    if(!doc.open(QIODevice::ReadOnly)||doc.read(signature.size())!=signature)throw std::runtime_error("文件缺少 WinJUPOS 原版测量或配方标记");
                }else if(!isSettings(file)){
                    if(QStringList{"avi","ser"}.contains(f.suffix().toLower())){sms::SerReader reader(path.toStdWString());reader.frame(0);}
                    else sms::readImage(path.toStdWString());
                }
                verified<<path;
            }
        }catch(const std::exception& e){message->setText(QString::fromUtf8(e.what()));return;}
        selected=verified;panel.accept();
    });
    QStringList args;if(wj)args<<p.value("body","Jupiter");else args<<QDir::toNativeSeparators(input);
    if(as)args<<"/outputdirectory"<<QDir::toNativeSeparators(products.path());
    QProcess original;original.setWorkingDirectory(QFileInfo(exe).absolutePath());original.start(exe,args);
    if(!original.waitForStarted())throw std::runtime_error(original.errorString().toStdString());
    openOriginalControls(&panel,message,original.processId(),id,module,input,recipe,products.absolutePath(),[&](const QString& path){
        try{sms::readImage(path.toStdWString());}catch(const std::exception&){return false;}
        selected={path};panel.accept();return true;
    });
    panel.resize(615,260);
    const auto action=panel.exec();
    if(original.state()!=QProcess::NotRunning){
        original.terminate();
        if(!original.waitForFinished(800)){original.kill();original.waitForFinished();}
    }
    if(action!=QDialog::Accepted)throw std::runtime_error("原版处理已取消");
    return selected;
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    // Original applications have their own Qt versions and platform plugins.
    qunsetenv("QT_PLUGIN_PATH");qunsetenv("QT_QPA_PLATFORM_PLUGIN_PATH");qunsetenv("QT_QPA_PLATFORM");
    try{
        const auto args=app.arguments();if(args.size()<4||args.size()%2)throw std::runtime_error("用法：pp_original 工具 输入 新任务目录 [参数 值]");
        const auto id=args[1],input=QFileInfo(args[2]).absoluteFilePath();QDir job(QFileInfo(args[3]).absoluteFilePath());OriginalOptions options;
        for(int i=4;i<args.size();i+=2)options[args[i]]=args[i+1];
        const QMap<QString,QString> programs{{"as4-original","as4"},{"as4-options","as4"},{"as4-field","as4"},{"as4-prefilter","as4"},{"imppg-points","imppg"},{"registax-original","registax"},{"registax-wavelets","registax"},{"registax-filter","registax"},{"astro-original","astro"},
              {"astro-local","astro"},{"astro-hdr","astro"},{"astro-noise","astro"},{"astro-motion","astro"},
              {"astro-equalize","astro"},{"astro-hsl","astro"},{"as4-drizzle","as4"},{"as4-quality","as4"},{"as4-reference","as4"},
              {"imppg-exposure","imppg"},{"imppg-channel","imppg"},{"imppg-channel-settings","imppg"},
              {"as4-sigma","as4"},{"as4-banding","as4"},{"imppg-fixed-usm","imppg"},
              {"imppg-original","imppg"},{"imppg-limb","imppg"},{"imppg-phase","imppg"},{"imppg-awb","imppg"},
              {"imppg-align-rgb","imppg"},{"imppg-normal","imppg"},{"imppg-rl","imppg"},{"imppg-usm","imppg"},{"imppg-curve","imppg"},{"wj-original","wj"}};
        if(!programs.contains(id)||!QFileInfo::exists(input))throw std::runtime_error("工具或输入素材无效");
        const auto exe=originalProgram(programs[id],options.value("exe"));if(exe.isEmpty())throw std::runtime_error("请在处理窗口中选择本机原版程序路径");
        if(!options.value("preset").isEmpty()&&!QFileInfo(options.value("preset")).isFile())throw std::runtime_error("找不到指定的原版预设或脚本");
        if(job.exists()||!QDir().mkdir(job.absolutePath()))throw std::runtime_error("请使用新的原版任务结果目录");
        ownChildProcesses();
        QStringList paths;
        if(id=="as4-options"){options["custom"]="1";paths=runOriginalStack(input,job,options,exe);}
        else if(id.startsWith("as4-")&&id!="as4-original"){options["experimental"]=id;paths=runOriginalStack(input,job,options,exe);}
        else if(id=="registax-wavelets"||id=="registax-filter"){
            if(id=="registax-filter"){writeRegistaxFilter(job,options);options["method"]="默认";options["link"]="独立";if(!options.contains("gain-1"))options["gain-1"]="5";}
            options["preset"]=writeRegistaxScheme(job,options);paths=interactive(id,input,job,options,exe);
        }
        else if(id=="as4-original"&&!options.value("session").isEmpty())paths=runOriginalStack(input,job,options,exe);
        else if(id.startsWith("imppg-"))paths=runImppg(id,input,job,options,exe);
        else if(id.startsWith("astro-")&&id!="astro-original")paths=runAstro(id,input,job,options,exe);
        else paths=interactive(id,id=="as4-original"?originalRecording(input,job.filePath("sequence.ser")):input,job,options,exe);
        if(paths.isEmpty())throw std::runtime_error("原程序没有生成处理结果");
        QJsonObject record{{"engine",exe},{"tool",id},{"input",input},{"products",QJsonArray::fromStringList(paths)}};
        const auto bytes=QJsonDocument(record).toJson(QJsonDocument::Compact);QSaveFile receipt(job.filePath("original-result.json"));
        if(!receipt.open(QIODevice::WriteOnly)||receipt.write(bytes)!=bytes.size()||!receipt.commit())throw std::runtime_error("无法保存原版处理记录");
        std::cout<<bytes.constData()<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
