#include "preview_window.h"
#include "image_view.h"
#include "statistics_panel.h"
#include <QtWidgets>

PreviewWindow::PreviewWindow(){
    setObjectName("sharedPreview");
    auto* pane=new QWidget;auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(5,5,5,5);
    pages=new QStackedWidget;view=new ImageView;view->setObjectName("previewPicture");
    message=new QLabel;message->setAlignment(Qt::AlignCenter);message->setTextFormat(Qt::PlainText);message->setWordWrap(true);
    pages->addWidget(view);pages->addWidget(message);layout->addWidget(pages,1);
    caption=new QLabel;caption->setTextFormat(Qt::PlainText);caption->setWordWrap(true);layout->addWidget(caption);
    jointControls=new QWidget;auto* stepsRow=new QHBoxLayout(jointControls);stepsRow->setContentsMargins(0,0,0,0);
    stepsRow->addWidget(new QLabel("预览顺序"));jointSteps=new QComboBox;jointSteps->setObjectName("jointSteps");
    stepsRow->addWidget(jointSteps,1);
    auto* earlier=new QPushButton("上移");auto* later=new QPushButton("下移");auto* remove=new QPushButton("移除");
    earlier->setObjectName("jointEarlier");later->setObjectName("jointLater");remove->setObjectName("jointRemove");
    for(auto* action:{earlier,later,remove})stepsRow->addWidget(action);
    connect(earlier,&QPushButton::clicked,this,[this]{if(moveStep)moveStep(jointSteps->currentIndex(),-1);});
    connect(later,&QPushButton::clicked,this,[this]{if(moveStep)moveStep(jointSteps->currentIndex(),1);});
    connect(remove,&QPushButton::clicked,this,[this]{if(removeStep)removeStep(jointSteps->currentIndex());});
    connect(jointSteps,&QComboBox::currentIndexChanged,this,[=,this](int i){
        earlier->setEnabled(i>0);later->setEnabled(i>=0&&i+1<jointSteps->count());
    });
    layout->addWidget(jointControls);jointControls->hide();
    auto* compareRow=new QHBoxLayout;layout->addLayout(compareRow);
    compare=new QCheckBox("原图对照");compare->setObjectName("compareOriginal");compareRow->addWidget(compare);
    compare->setToolTip("拖动分界线对照前后。点击画面后，按住空格临时查看整幅原图，松开回到当前对照。");
    divider=new QSlider(Qt::Horizontal);divider->setRange(0,100);divider->setValue(50);divider->setObjectName("compareDivider");
    divider->setAccessibleName("左侧原图所占比例");divider->setToolTip("移动分界线，左侧是原图，右侧是处理结果");compareRow->addWidget(divider,1);
    stats=new QCheckBox("像素统计");stats->setObjectName("showStatistics");compareRow->addWidget(stats);compareRow->addStretch();
    cropSelection=new QPushButton("用选区裁切…");cropSelection->setObjectName("cropSelection");compareRow->addWidget(cropSelection);cropSelection->hide();
    connect(cropSelection,&QPushButton::clicked,this,[this]{
        if(cropRequested&&rawStatic&&!statsRegion.isEmpty()&&property("loaded").toBool())cropRequested(property("source").toString(),statsRegion,owner);
    });
    statistics=new StatisticsPanel;statistics->hide();layout->addWidget(statistics);
    statistics->resetRegion=[this]{if(!statsRegion.isEmpty()){statsRegion={};view->setInspectionRegion({});rerender();}};
    connect(stats,&QCheckBox::toggled,this,[this](bool on){
        statistics->setVisible(on);
        if(on){
            view->setInspectionRegion(statsRegion);
            view->regionSelected=[this](QRect r){statsRegion=r;rerender();};
            rerender();
        }else{view->regionSelected={};view->setInspectionRegion({});}
        updateComparison();
    });
    connect(divider,&QSlider::valueChanged,this,[this]{updateComparison();});
    connect(compare,&QCheckBox::toggled,this,[this](bool on){
        updateComparison();
        if(on && comparable && original.isNull() && !pending)rerender();
    });
    setWidget(pane);resize(500,370);setAttribute(Qt::WA_DeleteOnClose,false);
    delay.setSingleShot(true);
    connect(&delay,&QTimer::timeout,this,&PreviewWindow::startPending);
    connect(&process,&QProcess::started,this,[this]{if(running!=requested)process.kill();});
    connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error!=QProcess::FailedToStart)return;
        if(running==requested)message->setText("无法启动预览："+process.errorString());
        startPending();
    });
    connect(&process,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){
        auto errors=QString::fromUtf8(process.readAllStandardError()).trimmed();
        const auto metadata=QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        if(running==requested && isVisible()){
            QImage raster;
            if(!code && status==QProcess::NormalExit)raster.load(directory.filePath("frame.bmp"));
            if(raster.isNull()){message->setText("预览失败："+(errors.isEmpty()?QString("无法读取图像"):errors));pages->setCurrentWidget(message);}
            else{
                const auto before=directory.filePath("original.bmp");
                if(QFileInfo::exists(before))original.load(before);
                if(!original.isNull()&&original.size()!=raster.size()){original={};comparable=false;}
                const auto size=raster.size();setProperty("rasterSize",size);view->setFrame(std::move(raster),size);pages->setCurrentWidget(view);
                if(stats->isChecked()){statistics->setRecord(metadata["statistics"].toObject());statistics->setEnabled(true);}
                setProperty("loaded",true);updateComparison();
            }
        }
        QFile::remove(directory.filePath("frame.bmp"));
        QFile::remove(directory.filePath("original.bmp"));
        startPending();
    });
}
PreviewWindow::~PreviewWindow(){
    process.blockSignals(true);
    if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished();}
}
void PreviewWindow::request(const QString& path,const Tool* tool,const QVariantMap& params,QWidget* source,bool debounce,int sequenceFrame){
    clearPoints();
    owner=source;++requested;pending=false;delay.stop();
    documentPreview=!tool&&source&&source->property("documentPreview").toBool();
    const QFileInfo file(path);
    const auto key=file.absoluteFilePath()+'|'+QString::number(file.size())+'|'+QString::number(file.lastModified().toMSecsSinceEpoch());
    if(key!=originalKey){original={};originalKey=key;view->setComparison({},.5);}
    QString context=key+"|"+(tool?tool->id:QString())+"|"+params.value("map-width").toString();
    auto cropKey=[](const QVariantMap& v){return QString("|crop/%1/%2/%3/%4").arg(v.value("crop-x").toInt()).arg(v.value("crop-y").toInt()).arg(v.value("crop-width").toInt()).arg(v.value("crop-height").toInt());};
    rawStatic=!tool&&sequenceFrame<0;
    auto sameCoordinates=[](const QString& id){return id!="diskmap"&&id!="crop"&&id!="panel-spectrum"&&id!="panel-psf"&&id!="panel-perspective"&&id!="panel-resample"&&id!="panel-dimensions"&&id!="panel-canvas"&&id!="drift-chart"&&id!="drift-track";};
    pipeline.clear();comparable=tool&&sameCoordinates(tool->id);
    if(tool&&tool->id=="crop")context+=cropKey(params);
    if(tool&&tool->id=="process-container"){
        const auto steps=params.value("steps").toList();
        pipeline=QJsonDocument::fromVariant(steps).toJson(QJsonDocument::Compact);
        for(const auto& item:steps){const auto step=item.toMap();
            if(!sameCoordinates(step["id"].toString()))comparable=false;
            if(step["id"]=="diskmap"){comparable=false;context+="|map"+step["values"].toMap().value("map-width",720).toString();}
            if(step["id"]=="crop"){comparable=false;context+=cropKey(step["values"].toMap());}
        }
    }
    const bool same=context==regionContext;
    if(!same){regionContext=context;statsRegion={};view->setInspectionRegion({});}
    setProperty("loaded",false);setProperty("source",path);setWindowTitle("预览 · "+(tool?tool->name:QString("原图")));
    caption->setText(QFileInfo(path).fileName());caption->setToolTip(path);
    if(!same||sequenceFrame>=0)pages->setCurrentWidget(message);
    statistics->setEnabled(false);
    arguments.clear();
    if(process.state()==QProcess::Running)process.kill();
    if(sequenceFrame<0 && !isImage(path)){message->setText("请选择一幅静态图像");return;}
    if(!directory.isValid()){message->setText("无法创建预览临时目录");return;}
    arguments={"preview",path,directory.filePath("frame.bmp"),"native","1"};
    if(sequenceFrame>=0){
        arguments<<"frame"<<QString::number(sequenceFrame);
        const auto stamp=params.value("source-stamp").toULongLong();
        if(stamp)arguments<<"source-stamp"<<QString::number(stamp);
        caption->setText(QFileInfo(path).fileName()+QString("   ·   第 %1 帧").arg(sequenceFrame+1));
    }
    setProperty("sequenceFrame",sequenceFrame);
    updateComparison();
    if(!pipeline.isEmpty())arguments<<"pipeline"<<directory.filePath("steps.json");
    else if(tool){
        arguments<<"effect"<<tool->command;
        for(const auto& field:tool->fields)arguments<<field.key<<params.value(field.key,field.initial).toString();
    }
    message->setText("正在计算预览…");caption->setText(caption->text()+"   ·   正在更新…");pending=true;
    if(debounce)delay.start(200);else startPending();
}
void PreviewWindow::showStatistics(){stats->setChecked(true);}
void PreviewWindow::setJointSteps(const QStringList& names,int selected){
    jointControls->setVisible(!names.isEmpty());
    if(names.isEmpty()){jointSteps->clear();return;}
    QStringList labels;for(int i=0;i<names.size();++i)labels<<QString("%1. %2").arg(i+1).arg(names[i]);
    QStringList previous;for(int i=0;i<jointSteps->count();++i)previous<<jointSteps->itemText(i);
    if(previous!=labels){
        const int row=jointSteps->currentIndex();jointSteps->clear();jointSteps->addItems(labels);
        jointSteps->setCurrentIndex(-1);jointSteps->setCurrentIndex(qBound(0,selected<0?row:selected,int(labels.size())-1));
    }else if(selected>=0)jointSteps->setCurrentIndex(selected);
    setWindowTitle(names.size()==1?"预览 · "+names.first():QString("联合预览"));
}
void PreviewWindow::rerender(){
    if(arguments.isEmpty())return;
    ++requested;pending=true;delay.stop();setProperty("loaded",false);statistics->setEnabled(false);
    caption->setText(QFileInfo(property("source").toString()).fileName()+"   ·   正在更新…");
    if(process.state()==QProcess::Running)process.kill();
    startPending();
}
void PreviewWindow::updateComparison(){
    cropSelection->setVisible(rawStatic&&stats->isChecked()&&!statsRegion.isEmpty());
    compare->setVisible(comparable);
    const bool on=comparable&&compare->isChecked();
    divider->setVisible(on);view->setComparison(on?original:QImage{},divider->value()*.01);
    const auto file=QFileInfo(property("source").toString()).fileName();
    const int frame=property("sequenceFrame").toInt();
    caption->setText(file+(frame>=0?QString("   ·   第 %1 帧").arg(frame+1):QString())+
        (on&&!original.isNull()?QString("   ·   左：原图    右：处理结果"):QString()));
}
void PreviewWindow::startPending(){
    if(!pending || delay.isActive() || process.state()!=QProcess::NotRunning)return;
    pending=false;running=requested;QFile::remove(directory.filePath("frame.bmp"));
    auto job=arguments;
    if(!pipeline.isEmpty()){
        QSaveFile file(directory.filePath("steps.json"));
        if(!file.open(QIODevice::WriteOnly)||file.write(pipeline)!=pipeline.size()||!file.commit()){
            message->setText("无法保存临时流程预览参数");pages->setCurrentWidget(message);return;
        }
    }
    if(comparable&&compare->isChecked()&&original.isNull())job<<"before"<<directory.filePath("original.bmp");
    if(stats->isChecked()){
        job<<"stats"<<"1";
        if(!statsRegion.isEmpty())job<<"stats-x"<<QString::number(statsRegion.x())<<"stats-y"<<QString::number(statsRegion.y())
            <<"stats-width"<<QString::number(statsRegion.width())<<"stats-height"<<QString::number(statsRegion.height());
    }
    process.start(QDir(QCoreApplication::applicationDirPath()).filePath("pp_image.exe"),job);
}
void PreviewWindow::closeEvent(QCloseEvent* event){
    clearPoints();
    ++requested;pending=false;delay.stop();owner.clear();original={};originalKey.clear();view->setComparison({},.5);
    if(process.state()==QProcess::Running)process.kill();
    QMdiSubWindow::closeEvent(event);
    if(event->isAccepted()&&dismissed)dismissed();
}
void PreviewWindow::clearPoints(){
    disconnect(pointOwner);view->pointPicked={};view->setLandmarks({});
}
QSize PreviewWindow::imageSize() const{return property("loaded").toBool()?property("rasterSize").toSize():QSize{};}
void PreviewWindow::setPointMarkers(QWidget* source,const QVector<QRect>& boxes){if(owner==source)view->setLandmarks(boxes);}
void PreviewWindow::editPoints(QWidget* source,const QVector<QRect>& boxes,std::function<void(QPoint,Qt::MouseButton)> picked){
    if(owner!=source)return;
    disconnect(pointOwner);view->setLandmarks(boxes);
    view->pointPicked=[this,picked=std::move(picked)](QPoint pt,Qt::MouseButton button){
        if(property("loaded").toBool()&&picked)picked(pt,button);
    };
    pointOwner=connect(source,&QObject::destroyed,this,[this]{clearPoints();});
}
