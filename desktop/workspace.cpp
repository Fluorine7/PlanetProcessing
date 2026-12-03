#include "workspace.h"
#include "workspace_state.h"
#include "process_drag.h"
#include "image_view.h"
#include "preview_window.h"
#include "process_job.h"
#include "parameter_control.h"
#include <QtWidgets>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QProcess>
#include <QStandardPaths>
#include <QSaveFile>
#include <iostream>

static const QString imageFilter="图像 (*.tif *.tiff *.fit *.fits *.fts *.png *.bmp *.jpg *.jpeg)";
static const QString sequenceFilter="录像与序列 (*.ser *.avi *.smslist *.mp4 *.mov *.mkv *.m4v *.mpg *.mpeg *.wmv *.webm)";
static const QString allMedia="天文素材 (*.ser *.avi *.smslist *.tif *.tiff *.fit *.fits *.fts *.png *.bmp *.jpg *.jpeg *.mp4 *.mov *.mkv *.m4v *.mpg *.mpeg *.wmv *.webm)";
static const QString mimePin="application/x-planetprocessing-shortcut";
static QString executable(const QString& name) { return QDir(QCoreApplication::applicationDirPath()).filePath(name+".exe"); }
static QString colorFor(const Tool& t) {
    if(t.group=="素材与标定") return "#73c7b8";
    if(t.group=="分析与叠加") return "#8baded";
    if(t.group=="时间序列") return "#d3ad78";
    return "#c19ede";
}
static QIcon glyph(const Tool& t) {
    QPixmap px(48,48); px.fill(Qt::transparent);
    QPainter p(&px); p.setRenderHint(QPainter::Antialiasing);
    QColor accent(colorFor(t)); p.setPen(QPen(accent,1.5));
    p.setBrush(QColor("#243043")); p.drawRoundedRect(QRectF(2,2,44,44),10,10);
    p.setFont(QFont("Segoe UI",t.mark.size()>2?10:17,QFont::DemiBold));
    p.drawText(px.rect(),Qt::AlignCenter,t.mark);
    return QIcon(px);
}
class Desk final : public QMdiArea {
public:
    std::function<void(QPoint,QString)> movePin;
    std::function<void(QString)> open;
    Desk() { setAcceptDrops(true); setBackground(QColor("#18212d")); }
protected:
    void dragEnterEvent(QDragEnterEvent* e) override {
        if(e->mimeData()->hasFormat(mimePin)||e->mimeData()->hasUrls()) e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* e) override { e->acceptProposedAction(); }
    void dropEvent(QDropEvent* e) override {
        if(e->mimeData()->hasFormat(mimePin)) movePin(e->position().toPoint(),QString::fromUtf8(e->mimeData()->data(mimePin)));
        else for(const auto& url:e->mimeData()->urls()) if(url.isLocalFile()) open(url.toLocalFile());
        e->acceptProposedAction();
    }
};
class Shortcut final : public QToolButton {
    QPoint start;
public:
    Workspace& host;
    const Tool& tool;
    QVariantMap preset;
    QString title,uid=QUuid::createUuid().toString();
    Shortcut(Workspace& host,const Tool& tool,QVariantMap preset,QString title)
      : QToolButton(host.area->viewport()),host(host),tool(tool),preset(std::move(preset)),title(std::move(title)) {
        setText(this->title); setIcon(glyph(tool)); setIconSize({40,40}); setFixedSize(132,74);
        setToolButtonStyle(Qt::ToolButtonTextUnderIcon); setAutoRaise(true); setToolTip(this->title);
        setStyleSheet("QToolButton{background:transparent;color:#e2eaf4;border:1px solid transparent;border-radius:6px;} QToolButton:hover{background:#263447;border-color:#50627b;}");
        setContextMenuPolicy(Qt::CustomContextMenu);
        connect(this,&QWidget::customContextMenuRequested,this,[this](QPoint pt){
            QMenu menu; auto* remove=menu.addAction("从桌面移除");
            if(menu.exec(mapToGlobal(pt))==remove) {this->host.shortcuts.removeOne(this);hide();deleteLater();this->host.savePins();}
        });
    }
protected:
    void mousePressEvent(QMouseEvent* e) override {start=e->position().toPoint();QToolButton::mousePressEvent(e);}
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if(e->button()==Qt::LeftButton) host.openTool(tool,preset);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(!(e->buttons() & Qt::LeftButton) || (e->position().toPoint()-start).manhattanLength()<QApplication::startDragDistance()) return;
        QDrag drag(this); auto* mime=new QMimeData;mime->setData(mimePin,uid.toUtf8());drag.setMimeData(mime);
        drag.setPixmap(grab());drag.setHotSpot(start);drag.exec(Qt::MoveAction);setDown(false);
    }
};
class AssetLabel final : public QLabel {
    QPoint press;
public:
    using QLabel::QLabel;
    std::function<QString()> path;
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if(event->button()==Qt::LeftButton){press=event->position().toPoint();event->accept();return;}
        QLabel::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if(!(event->buttons()&Qt::LeftButton)||(event->position().toPoint()-press).manhattanLength()<QApplication::startDragDistance()||!path)return;
        auto source=path();if(!isImage(source))return;
        auto* mime=new QMimeData;mime->setUrls({QUrl::fromLocalFile(source)});
        QDrag drag(this);drag.setMimeData(mime);drag.exec(Qt::CopyAction);
    }
};
static QString targetProblem(const Tool& tool,const QString& path,QMdiSubWindow* window) {
    if(path.isEmpty() || !accepts(tool,path)) {
        if(tool.input==Input::Image)return "此处理需要一幅静态图像";
        if(tool.input==Input::Folder)return "此处理需要图像序列目录";
        return "此处理需要录像或图像序列";
    }
    const int channels=window?window->property("channels").toInt():0;
    if(channels==1&&(tool.id=="rgbalign"||tool.id=="chroma"||tool.id=="rgb-shift"||tool.id=="lrgb"))return tool.name+"需要 RGB 彩色图像";
    if(channels==3&&(tool.id=="hotpixels"||tool.id=="debayer"||tool.id=="rgb-combine"))return tool.name+"需要单通道图像";
    return {};
}
class Picture final : public ImageView {
    bool dropHighlight=false;
public:
    std::function<void(QString)> applyPin;
    std::function<bool(const ProcessDrop&,bool)> processDrop;
    Picture() {setAcceptDrops(true);}
protected:
    void paintEvent(QPaintEvent* e) override {
        ImageView::paintEvent(e);
        if(dropHighlight){
            QPainter p(this);
            p.setPen(QPen(QColor("#7bcafa"),3));
            p.setBrush(Qt::NoBrush);p.drawRect(rect().adjusted(2,2,-2,-2));
        }
    }
    void dragEnterEvent(QDragEnterEvent* e) override {
        if(auto* request=ProcessDrop::from(e->mimeData())){
            dropHighlight=processDrop(*request,false);
            if(dropHighlight)e->acceptProposedAction();
            update();
        }else if(e->mimeData()->hasFormat(mimePin))e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent* e) override {dropHighlight=false;update();e->accept();}
    void dropEvent(QDropEvent* e) override {
        dropHighlight=false;update();
        if(auto* request=ProcessDrop::from(e->mimeData())){
            if(processDrop(*request,true))e->acceptProposedAction();
        }else if(e->mimeData()->hasFormat(mimePin)){
            applyPin(QString::fromUtf8(e->mimeData()->data(mimePin)));e->acceptProposedAction();
        }
    }
};
static QMdiSubWindow* sub(QMdiArea* area,QWidget* view,const QString& title,QSize size) {
    auto* window=area->addSubWindow(view);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(title);window->resize(size);window->show();return window;
}
static QProcess* worker(QWidget* owner) {
    auto* p=new QProcess(owner);
    QObject::connect(owner,&QObject::destroyed,p,[p]{
        if(p->state()!=QProcess::NotRunning){p->blockSignals(true);p->kill();p->waitForFinished(3000);}
    });
    return p;
}

Workspace::Workspace(const QString& settingsPath) : settings(settingsPath,QSettings::IniFormat) {
    setWindowTitle("PlanetProcessing "+QCoreApplication::applicationVersion()+" · 行星后期工作台");resize(1280,820);
    auto* desk=new Desk;area=desk;setCentralWidget(area);
    resultsDir=settings.value("results",QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath("PlanetProcessing")).toString();
    desk->movePin=[this](QPoint pos,QString id){
        for(auto* s:shortcuts) if(s->uid==id){
            s->move(qBound(0,pos.x()-s->width()/2,qMax(0,area->viewport()->width()-s->width())),
                    qBound(0,pos.y()-s->height()/2,qMax(0,area->viewport()->height()-s->height())));
            s->lower();savePins();break;
        }
    };
    desk->open=[this](const QString& path){openAsset(path);};
    auto* fileMenu=menuBar()->addMenu("文件");
    auto* open=fileMenu->addAction("打开图像或录像…",this,&Workspace::pickFiles,QKeySequence::Open);
    auto* folder=fileMenu->addAction("打开图像序列目录…",this,&Workspace::pickFolder);
    fileMenu->addAction("打开工作区…",this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,"打开工作区",settings.value("sessionDirectory").toString(),"行星工作区 (*.ppworkspace)");
        if(!path.isEmpty())openAsset(path);
    });
    const auto example=QDir(QCoreApplication::applicationDirPath()).filePath("examples/木星实拍/木星处理.ppworkspace");
    if(QFileInfo::exists(example))fileMenu->addAction("打开木星实拍示例",this,[this,example]{openAsset(example);});
    fileMenu->addAction("保存工作区…",this,[this]{
        auto path=QFileDialog::getSaveFileName(this,"保存工作区",settings.value("sessionDirectory").toString(),"行星工作区 (*.ppworkspace)");
        if(path.isEmpty())return;
        if(QFileInfo(path).suffix().isEmpty())path+=".ppworkspace";
        QString error;
        if(saveWorkspace(path,error)){settings.setValue("sessionDirectory",QFileInfo(path).absolutePath());note("工作区已保存  "+path);}
        else QMessageBox::warning(this,"保存工作区失败",error);
    },QKeySequence::Save);
    fileMenu->addSeparator();
    fileMenu->addAction("打开帧质量分析记录…",this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,"打开帧质量分析",resultsDir,"质量排名 (*.pprank *.json)");
        if(!path.isEmpty())analysisPlot(path);
    });
    fileMenu->addAction("打开录像分段表…",this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,"打开录像分段表",resultsDir,"录像分段表 (*.ppsegments)");
        if(!path.isEmpty())segmentTable(path);
    });
    fileMenu->addAction("图像另存为…",this,&Workspace::exportImage,QKeySequence::SaveAs);
    fileMenu->addSeparator();
    fileMenu->addAction("选择结果目录…",this,[this]{auto path=QFileDialog::getExistingDirectory(this,"选择结果目录",resultsDir);
        if(!path.isEmpty()){resultsDir=path;settings.setValue("results",path);note("结果目录  "+path);}});
    auto* location=fileMenu->addAction("查看结果目录",this,[this]{if(QDir().mkpath(resultsDir)) QDesktopServices::openUrl(QUrl::fromLocalFile(resultsDir));});
    auto* edit=menuBar()->addMenu("编辑");
    undoImage=edit->addAction("撤销图像处理",this,[this]{
        if(auto* w=dynamic_cast<AssetWindow*>(lastAsset.data()))showRevision(w,w->revision-1);
    },QKeySequence::Undo);
    redoImage=edit->addAction("重做图像处理",this,[this]{
        if(auto* w=dynamic_cast<AssetWindow*>(lastAsset.data()))showRevision(w,w->revision+1);
    });
    redoImage->setShortcuts({QKeySequence(Qt::CTRL|Qt::Key_Y),QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_Z)});
    undoImage->setObjectName("undoImage");redoImage->setObjectName("redoImage");
    historyMenu=edit->addMenu("图像处理历史");historyMenu->setObjectName("imageHistory");
    connect(edit,&QMenu::aboutToShow,this,&Workspace::updateHistoryActions);
    connect(historyMenu,&QMenu::aboutToShow,this,[this]{
        historyMenu->clear();auto* doc=dynamic_cast<AssetWindow*>(lastAsset.data());if(!doc)return;
        for(int i=0;i<doc->history.size();++i){
            auto* entry=historyMenu->addAction(doc->history[i].title);
            entry->setCheckable(true);entry->setChecked(i==doc->revision);entry->setToolTip(doc->history[i].path);
            connect(entry,&QAction::triggered,doc,[this,doc,i]{showRevision(doc,i);});
        }
    });
    updateHistoryActions();
    auto* windows=menuBar()->addMenu("窗口");
    windows->addAction("平铺窗口",area,&QMdiArea::tileSubWindows);windows->addAction("层叠窗口",area,&QMdiArea::cascadeSubWindows);
    auto* switcher=windows->addMenu("切换到已打开窗口");
    connect(switcher,&QMenu::aboutToShow,this,[this,switcher]{
        switcher->clear();
        for(auto* w:area->subWindowList(QMdiArea::ActivationHistoryOrder)){
            if(!w->isVisible())continue;
            auto* entry=switcher->addAction(w->windowTitle());entry->setCheckable(true);entry->setChecked(w==area->activeSubWindow());
            connect(entry,&QAction::triggered,w,[this,w]{if(w->isMinimized())w->showNormal();area->setActiveSubWindow(w);w->raise();});
        }
    });
    auto* help=menuBar()->addMenu("帮助");
    help->addAction("六套软件菜单与参数对照…",this,[this]{
        const auto path=QDir(QCoreApplication::applicationDirPath()).filePath("docs/menu-audit-0.15.0.html");
        if(!QFileInfo::exists(path)||!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QMessageBox::information(this,"菜单与参数对照","无法打开发布目录中的 docs/menu-audit-0.15.0.html。");
    });
    auto* toolbar=addToolBar("工作区");toolbar->setMovable(false);
    toolbar->addAction(open);toolbar->addAction(folder);toolbar->addSeparator();toolbar->addAction(location);
    auto* dock=new QDockWidget("处理程序库",this);dock->setMinimumWidth(218);dock->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
    library=new QTreeWidget;library->setHeaderHidden(true);library->setIndentation(14);library->setIconSize({22,22});
    QMap<QString,QTreeWidgetItem*> groups;
    for(const auto& tool:containerTools()+catalog()+QVector<Tool>{ephemerisTool(),ephemerisTableTool()}){
        if(QStringList{"wj-original","wj-measure","wj-image-derotation","wj-rgb-derotation","wj-video-derotation"}.contains(tool.id))continue;
        const auto* family=modesFor(tool.id);
        if(family&&family->ids.first()!=tool.id)continue;
        if(!groups.contains(tool.group)) groups[tool.group]=new QTreeWidgetItem(library,{tool.group});
        auto* item=new QTreeWidgetItem(groups[tool.group],{family?family->title:tool.name});item->setData(0,Qt::UserRole,tool.id);item->setData(0,Qt::UserRole+1,tool.id);item->setIcon(0,glyph(tool));
    }
    auto* palette=new QWidget;auto* column=new QVBoxLayout(palette);column->setContentsMargins(3,3,3,3);column->setSpacing(4);
    auto* search=new QLineEdit;search->setObjectName("processSearch");search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索处理程序（Ctrl+K）");search->setAccessibleName("搜索处理程序");
    column->addWidget(search);column->addWidget(library,1);
    library->expandAll();dock->setWidget(palette);addDockWidget(Qt::LeftDockWidgetArea,dock);
    auto* focusSearch=new QShortcut(QKeySequence("Ctrl+K"),this);
    connect(focusSearch,&QShortcut::activated,this,[dock,search]{dock->show();search->setFocus();search->selectAll();});
    connect(search,&QLineEdit::textChanged,this,[this](const QString& value){
        const auto words=value.simplified().split(' ',Qt::SkipEmptyParts);QTreeWidgetItem* first=nullptr;
        for(int i=0;i<library->topLevelItemCount();++i){
            auto* group=library->topLevelItem(i);bool any=false;
            for(int j=0;j<group->childCount();++j){
                auto* item=group->child(j);const auto id=item->data(0,Qt::UserRole+1).toString();
                const auto* family=modesFor(id);bool match=false;
                for(const auto& mode:family?family->ids:QStringList{id}){
                    const auto* t=findTool(mode);if(!t)continue;
                    const auto names=item->text(0)+" "+t->name+" "+t->id+" "+t->command+" "+t->group;
                    if(std::all_of(words.begin(),words.end(),[&](const auto& word){return names.contains(word,Qt::CaseInsensitive);})){
                        item->setData(0,Qt::UserRole,mode);match=true;break;
                    }
                }
                item->setHidden(!match);if(match&&!first)first=item;any|=match;
            }
            group->setHidden(!any);if(any&&!words.isEmpty())group->setExpanded(true);
        }
        if(!words.isEmpty())library->setCurrentItem(first);
    });
    connect(search,&QLineEdit::returnPressed,this,[this]{
        auto* item=library->currentItem();if(item&&!item->isHidden())if(auto* t=findTool(item->data(0,Qt::UserRole).toString()))openTool(*t);
    });
    connect(library,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* i,int){if(auto* t=findTool(i->data(0,Qt::UserRole).toString())) openTool(*t);});
    library->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(library,&QTreeWidget::customContextMenuRequested,this,[this](QPoint p){
        auto* i=library->itemAt(p);if(!i)return;auto* t=findTool(i->data(0,Qt::UserRole).toString());if(!t)return;
        QMenu menu;auto* add=menu.addAction("固定到桌面");if(menu.exec(library->viewport()->mapToGlobal(p))==add) pin(*t,{},t->name);
    });
    auto* logDock=new QDockWidget("处理记录",this);log=new QPlainTextEdit;log->setReadOnly(true);log->setMaximumBlockCount(400);
    logDock->setWidget(log);addDockWidget(Qt::BottomDockWidgetArea,logDock);logDock->hide();windows->addAction(logDock->toggleViewAction());
    connect(area,&QMdiArea::subWindowActivated,this,[this](QMdiSubWindow* w){
        if(dynamic_cast<AssetWindow*>(w)&&!w->property("asset").toString().isEmpty()){
            lastAsset=w;
            syncAssets();
        }
        updateHistoryActions();
    });
    statusBar()->showMessage("双击桌面图标或处理程序库中的功能；将图标拖到图像上可载入该参数实例。");
    loadPins();
}
void Workspace::note(const QString& message){log->appendPlainText(QTime::currentTime().toString("HH:mm:ss")+"  "+message);statusBar()->showMessage(message);}
void Workspace::pickFiles(){for(const auto& p:QFileDialog::getOpenFileNames(this,"打开素材",{},allMedia)) openAsset(p);}
void Workspace::pickFolder(){const auto p=QFileDialog::getExistingDirectory(this,"打开图像序列");if(!p.isEmpty())openAsset(p);}
QString Workspace::selectedAsset() const {return lastAsset?lastAsset->property("asset").toString():QString();}
void Workspace::syncAssets(){
    if(!lastAsset){
        const auto windows=area->subWindowList(QMdiArea::ActivationHistoryOrder);
        for(auto i=windows.crbegin();i!=windows.crend();++i){
            if(dynamic_cast<AssetWindow*>(*i)&&(*i)->isVisible()){lastAsset=*i;break;}
        }
    }
    emit assetSelectionChanged(assets(),selectedAsset());
    if(!previewSteps.isEmpty()&&preview&&preview->property("source")!=selectedAsset())refreshJointPreview();
    if(preview&&preview->standaloneView()){
        const auto path=selectedAsset();
        auto* frame=lastAsset?lastAsset->findChild<QSpinBox*>("frameNumber"):nullptr;
        const int index=frame&&!isImage(path)?frame->value()-1:-1;
        if(lastAsset&&(preview->property("source")!=path||preview->property("sequenceFrame")!=index))
            preview->request(path,nullptr,{},lastAsset->widget(),true,index);
        else if(!lastAsset)preview->close();
    }
    updateHistoryActions();
}
QMdiSubWindow* Workspace::assetWindow(const QString& path) const{
    if(lastAsset&&!path.isEmpty()&&lastAsset->property("asset").toString()==path)return lastAsset;
    if(!path.isEmpty())for(auto* w:area->subWindowList())if(w->property("asset").toString()==path)return w;
    return nullptr;
}
QVector<ProcessStep> Workspace::droppedSteps(const QMimeData* mime,bool& copy) const{
    if(auto* drop=ProcessDrop::from(mime)){
        if(drop->handle && drop->handle->isEnabled() && isAncestorOf(drop->handle)){copy=drop->copy;return drop->steps;}
    }else if(mime->hasFormat(mimePin)){
        for(auto* icon:shortcuts)if(icon->uid==QString::fromUtf8(mime->data(mimePin))){
            copy=icon->preset.value("createCopy",true).toBool();
            if(icon->tool.id=="process-container")return restoreSteps(icon->preset["steps"].toList());
            if(!icon->tool.command.isEmpty()){
                auto values=icon->preset;values.remove("createCopy");return {{&icon->tool,values,copy}};
            }
        }
    }
    return {};
}
void Workspace::showPreview(const QString& path,const Tool* tool,const QVariantMap& params,QWidget* source,bool debounce,int sequenceFrame){
    if(debounce && (!preview || !preview->follows(source)))return;
    if(source!=this&&!debounce)leaveJointPreview();
    if(!preview){
        preview=new PreviewWindow;
        preview->dismissed=[this]{leaveJointPreview();};
        preview->moveStep=[this](int row,int delta){
            const int dest=row+delta;
            if(row<0||row>=previewSteps.size()||dest<0||dest>=previewSteps.size())return;
            previewSteps.move(row,dest);refreshJointPreview(false,dest);
        };
        preview->removeStep=[this](int row){
            if(row>=0&&row<previewSteps.size()&&previewSteps[row].toggle)previewSteps[row].toggle->setChecked(false);
        };
        preview->cropRequested=[this](const QString& path,QRect region,QWidget* owner){
            const QVariantMap values{{"crop-x",region.x()},{"crop-y",region.y()},{"crop-width",region.width()},{"crop-height",region.height()}};
            if(owner&&owner->property("cropForm").toBool()&&owner->findChild<QComboBox*>("input")->currentText()==path){
                for(auto i=values.begin();i!=values.end();++i)owner->findChild<QDoubleSpinBox*>("value_"+i.key())->setValue(i.value().toDouble());
            }else openTool(*findTool("crop"),values,path);
        };
        area->addSubWindow(preview,Qt::SubWindow|Qt::WindowStaysOnTopHint);
        preview->move(qMax(0,area->viewport()->width()-preview->width()-12),12);
    }
    if(!debounce){
        if(preview->isMinimized())preview->showNormal();else preview->show();
        preview->raise();
    }
    preview->request(path,tool,params,source,debounce,sequenceFrame);
}
void Workspace::bindPreviewButton(QPushButton* button,const Tool& tool,QComboBox* input,std::function<QVariantMap()> values){
    button->setCheckable(true);
    button->setToolTip("按下将此步骤加入预览，再点一次撤去此步骤。多个步骤按加入顺序执行。");
    connect(button,&QPushButton::toggled,this,[this,button,&tool,input,values](bool on){
        if(on){previewSteps.push_back({button,input,&tool,values()});refreshJointPreview(true,int(previewSteps.size())-1);}
        else{previewSteps.removeIf([button](const PreviewStep& step){return step.toggle==button;});refreshJointPreview();}
    });
    connect(button,&QObject::destroyed,this,[this]{
        if(std::any_of(previewSteps.begin(),previewSteps.end(),[](const PreviewStep& s){return s.toggle.isNull();}))refreshJointPreview();
    },Qt::QueuedConnection);
}
void Workspace::updatePreviewStep(QPushButton* button,const QVariantMap& params){
    for(auto& step:previewSteps)if(step.toggle==button){
        if(step.params!=params){step.params=params;refreshJointPreview();}
        return;
    }
}
void Workspace::leaveJointPreview(){
    for(const auto& step:previewSteps)if(step.toggle){
        const QSignalBlocker block(step.toggle);step.toggle->setChecked(false);
    }
    previewSteps.clear();if(preview)preview->setJointSteps({},-1);
}
void Workspace::refreshJointPreview(bool open,int row){
    previewSteps.removeIf([](const PreviewStep& step){return step.toggle.isNull();});
    if(previewSteps.isEmpty()){
        if(preview&&preview->follows(this)){
            preview->setJointSteps({},-1);
            if(lastAsset){
                const auto path=selectedAsset();auto* frame=lastAsset->findChild<QSpinBox*>("frameNumber");
                preview->request(path,nullptr,{},lastAsset->widget(),true,!isImage(path)&&frame?frame->value()-1:-1);
            }else preview->close();
        }
        return;
    }
    QVariantList effects;QStringList names;
    for(const auto& step:previewSteps){
        names<<step.tool->name;
        if(step.tool->id=="process-container"){effects.append(step.params.value("steps").toList());continue;}
        effects<<QVariantMap{{"id",step.tool->command},{"name",step.tool->name},{"values",step.params}};
    }
    const auto& first=previewSteps.first();
    const auto path=first.input&&(previewSteps.size()==1||selectedAsset().isEmpty())?first.input->currentText().trimmed():selectedAsset();
    if(previewSteps.size()==1)showPreview(path,first.tool,first.params,this,!open);
    else showPreview(path,findTool("process-container"),{{"steps",effects}},this,!open);
    if(preview)preview->setJointSteps(names,row);
}
QStringList Workspace::assets() const {
    QStringList list;
    for(auto* w:area->subWindowList()){auto p=w->property("asset").toString();if(!p.isEmpty()&&!list.contains(p))list<<p;}
    return list;
}
void Workspace::pin(const Tool& tool,const QVariantMap& preset,const QString& label,QPoint pos){
    if(pos.isNull()){
        int slot=0;const int rows=qMax(2,area->viewport()->height()/86);
        do {pos=QPoint(16+(slot/rows)*138,16+(slot%rows)*82);++slot;}
        while(std::any_of(shortcuts.begin(),shortcuts.end(),[pos](auto* s){return s->geometry().contains(pos+QPoint(40,24));}));
    }
    auto* icon=new Shortcut(*this,tool,preset,label);shortcuts<<icon;icon->move(pos);icon->show();icon->lower();savePins();
}
void Workspace::savePins(){
    settings.setValue("pins",pinStates());settings.sync();
}
QVariantList Workspace::pinStates() const{
    QVariantList list;
    for(auto* s:shortcuts)list<<QVariantMap{{"id",s->tool.id},{"label",s->title},{"params",s->preset},{"x",s->x()},{"y",s->y()}};
    return list;
}
void Workspace::importPins(const QVariantList& pins){
    const auto view=area->viewport()->size();
    for(const auto& entry:pins){
        const auto row=entry.toMap();auto params=row.value("params").toMap();
        const auto label=row.value("label").toString();const auto* tool=restoreTool(row.value("id").toString(),params);
        if(!tool||label.isEmpty())continue;
        const QPoint pos(std::clamp(row.value("x").toInt(),0,qMax(0,view.width()-132)),std::clamp(row.value("y").toInt(),0,qMax(0,view.height()-74)));
        auto found=std::find_if(shortcuts.begin(),shortcuts.end(),[&](auto* icon){return icon->tool.id==tool->id&&icon->title==label&&icon->preset==params;});
        if(found==shortcuts.end())pin(*tool,params,label,pos);else (*found)->move(pos);
    }
    savePins();
}
void Workspace::loadPins(){
    if(settings.contains("pins")){
        const auto list=settings.value("pins").toList();
        for(const auto& value:list){auto map=value.toMap();if(auto* t=findTool(map.value("id").toString())){
            QPoint pos(map["x"].toInt(),map["y"].toInt());pin(*t,map["params"].toMap(),map["label"].toString(),pos);
        }}
    }else{
        int k=0;for(QString id:{"analyze","stack","wavelet","wiener","rgbalign","stretch"}){
            const auto* t=findTool(id);pin(*t,{},t->name,{18+(k/3)*145,18+(k%3)*84});++k;
        }
    }
}

void Workspace::openAsset(const QString& path){
    if(path.endsWith(".ppworkspace",Qt::CaseInsensitive)){
        QString message;if(loadWorkspace(path,message))settings.setValue("sessionDirectory",QFileInfo(path).absolutePath());
        note(message);return;
    }
    if(path.endsWith(".ppsegments",Qt::CaseInsensitive)){segmentTable(path);return;}
    if(path.endsWith(".pprank",Qt::CaseInsensitive)||QFileInfo(path).fileName().compare("analysis.json",Qt::CaseInsensitive)==0){
        analysisPlot(path);return;
    }
    const QString source=QFileInfo(path).absoluteFilePath();
    for(auto* child:area->subWindowList())if(child->property("asset")==source){area->setActiveSubWindow(child);return;}
    auto* pane=new QWidget;auto* box=new QVBoxLayout(pane);box->setContentsMargins(4,4,4,4);
    pane->setProperty("documentPreview",true);
    auto* picture=new Picture;box->addWidget(picture,1);pane->setFocusProxy(picture);
    picture->setToolTip("滚轮缩放，按住左键平移，双击适应窗口");
    auto* frameNav=new QWidget;auto* nav=new QHBoxLayout(frameNav);nav->setContentsMargins(0,0,0,0);
    auto* slider=new QSlider(Qt::Horizontal);slider->setObjectName("frameSlider");slider->setAccessibleName("浏览帧");
    slider->setTracking(false);slider->setRange(1,1);nav->addWidget(slider,1);
    auto* frameNumber=new QSpinBox;frameNumber->setObjectName("frameNumber");frameNumber->setRange(1,1);
    frameNumber->setPrefix("帧 ");frameNumber->setKeyboardTracking(false);nav->addWidget(frameNumber);
    auto* extract=new QPushButton("提取此帧");extract->setObjectName("extractCurrentFrame");nav->addWidget(extract);
    auto* ephemeris=new QPushButton("此帧星历");ephemeris->setObjectName("currentFrameEphemeris");nav->addWidget(ephemeris);
    auto* coverage=new QPushButton("查看覆盖图");coverage->setObjectName("openCoverage");nav->addWidget(coverage);
    auto* measurement=new QPushButton("查看测量表");measurement->setObjectName("openMeasurements");nav->addWidget(measurement);
    connect(measurement,&QPushButton::clicked,pane,[this,measurement]{showMeasurementTable(measurement->property("path").toString());});
    connect(coverage,&QPushButton::clicked,pane,[this,coverage]{const auto path=coverage->property("path").toString();if(QFileInfo::exists(path))openAsset(path);});
    box->addWidget(frameNav);frameNav->hide();
    auto* frameTime=new QLabel;frameTime->setTextFormat(Qt::PlainText);frameTime->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* timeBar=new QWidget;auto* timeLayout=new QHBoxLayout(timeBar);timeLayout->setContentsMargins(0,0,0,0);
    timeLayout->addWidget(frameTime,1);
    auto* locate=new QPushButton("按 UTC 跳帧…");locate->setObjectName("locateUtc");timeLayout->addWidget(locate);
    box->addWidget(timeBar);timeBar->hide();
    auto* foot=new QHBoxLayout;box->addLayout(foot);auto* info=new AssetLabel("正在读取素材…");info->setTextFormat(Qt::PlainText);
    info->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);foot->addWidget(info,1);
    auto zoomButton=[foot,picture](QString name,QString caption,QString tip,auto action){
        auto* button=new QToolButton;button->setObjectName(name);button->setText(caption);button->setToolTip(tip);
        button->setAccessibleName(tip);foot->addWidget(button);
        QObject::connect(button,&QToolButton::clicked,picture,[picture,action]{action();picture->setFocus();});
        return button;
    };
    zoomButton("zoomOut","−","缩小（−）",[picture]{picture->zoomBy(.8,picture->rect().toRectF().center());});
    auto* zoomLabel=new QLabel("—");zoomLabel->setObjectName("zoomPercent");zoomLabel->setAlignment(Qt::AlignCenter);
    zoomLabel->setMinimumWidth(zoomLabel->fontMetrics().horizontalAdvance("6400%"));foot->addWidget(zoomLabel);
    zoomButton("zoomIn","+","放大（+）",[picture]{picture->zoomBy(1.25,picture->rect().toRectF().center());});
    zoomButton("zoomActual","1:1","查看原始像素（1）",[picture]{picture->actualSize();});
    zoomButton("zoomFit","适应","适应窗口（0）",[picture]{picture->fit();});
    auto* window=new AssetWindow;
    zoomButton("inspectStatistics","统计","查看当前图像或录像帧的线性像素统计",[=,this]{
        const auto path=window->property("asset").toString();
        if(path.isEmpty())return;
        showPreview(path,nullptr,{},pane,false,isImage(path)?-1:frameNumber->value()-1);
        if(preview)preview->showStatistics();
    });
    info->path=[window]{return window->property("asset").toString();};
    info->setObjectName("assetLabel");
    info->setToolTip("将图像信息拖到图像容器即可加入列表");
    window->setAttribute(Qt::WA_DeleteOnClose);window->setWidget(pane);area->addSubWindow(window);
    window->setProperty("originalName",QFileInfo(source).fileName());
    window->setWindowTitle(QFileInfo(source).fileName());window->resize(520,410);
    connect(window,&QObject::destroyed,this,[this]{QTimer::singleShot(0,this,&Workspace::syncAssets);});
    connect(extract,&QPushButton::clicked,pane,[=,this]{
        auto* tool=openTool(*findTool("extract-frame"),{{"number",slider->value()}},window->property("asset").toString());
        tool->findChild<QPushButton*>("run")->click();
    });
    connect(ephemeris,&QPushButton::clicked,pane,[=,this]{
        QVariantMap values{{"utc",window->property("frameUtc")}};
        const auto path=window->property("observedObject").toString()+" "+window->property("asset").toString();
        const auto known=observationBody(path);if(!known.isEmpty())values["body"]=known;
        openEphemeris(values);
    });
    connect(locate,&QPushButton::clicked,pane,[this,window]{locateByUtc(window);});
    picture->setObjectName("picture");
    picture->applyPin=[this,window](QString uid){
        for(auto* icon:shortcuts)if(icon->uid==uid){
            auto* toolWindow=openTool(icon->tool,icon->preset,window->property("asset").toString());
            if(icon->tool.id=="process-container")toolWindow->findChild<QPushButton*>("run")->click();
            break;
        }
    };
    picture->processDrop=[this,window](const ProcessDrop& request,bool submit){
        if(!request.handle||!request.handle->isEnabled()||!isAncestorOf(request.handle))return false;
        const auto reason=targetProblem(request.tool,window->property("asset").toString(),window);
        if(!reason.isEmpty()){statusBar()->showMessage(reason,4000);return false;}
        if(submit)request.run(window,request.values,request.copy);
        return true;
    };
    auto* proc=worker(pane);
    const QString previewPath=QDir(previews.path()).filePath(QUuid::createUuid().toString(QUuid::Id128)+".bmp");
    auto load=[=](int number,bool full){
        if(proc->state()!=QProcess::NotRunning)return;
        const auto path=window->property("asset").toString();
        QFile::remove(previewPath);
        proc->setProperty("previewSource",path);proc->setProperty("previewFrame",number);proc->setProperty("previewNative",full);
        proc->start(executable("pp_image"),{"preview",path,previewPath,"frame",QString::number(number-1),"native",full?"1":"0"});
    };
    auto loadFrame=[=](int number){
        const double previewScale=window->property("previewScale").toDouble();
        load(number,previewScale>0 && previewScale<1 && picture->zoom()>previewScale+1e-6);
    };
    picture->viewChanged=[=]{
        if(!window->property("loaded").toBool())return;
        double percent=picture->zoom()*100;
        zoomLabel->setText(QString::number(percent,'f',percent<10?1:0)+"%");
        if(picture->needsDetail()&&!proc->property("previewNative").toBool())load(slider->value(),true);
    };
    connect(proc,&QProcess::errorOccurred,pane,[this,info,proc](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart){info->setText(proc->errorString());note("预览进程启动失败  "+proc->errorString());}
    });
    connect(proc,&QProcess::finished,pane,[=,this](int code,QProcess::ExitStatus state){
        auto output=proc->readAllStandardOutput();auto errors=proc->readAllStandardError();
        if(proc->property("previewSource")!=window->property("asset") || proc->property("previewFrame").toInt()!=slider->value()){
            loadFrame(slider->value());return;
        }
        if(code||state!=QProcess::NormalExit){info->setText("读取失败  "+QString::fromUtf8(errors).trimmed());note(info->text());return;}
        auto meta=QJsonDocument::fromJson(output).object();
        QImage frame(previewPath);QFile::remove(previewPath);
        if(frame.isNull()||meta.isEmpty()){info->setText("预览文件无效");return;}
        int count=meta["frames"].toInt();
        const QSize sourceSize(meta["width"].toInt(),meta["height"].toInt());
        if(!proc->property("previewNative").toBool()){
            window->setProperty("previewScale",qMin(double(frame.width())/sourceSize.width(),double(frame.height())/sourceSize.height()));
        }
        window->setProperty("loaded",true);
        window->setProperty("channels",meta["channels"].toInt());
        slider->setRange(1,count);frameNumber->setRange(1,count);
        const bool sequence=accepts(*findTool("extract-frame"),window->property("asset").toString());
        const QString utc=meta["utc"].toString();window->setProperty("frameUtc",utc);
        window->setProperty("observedObject",meta["object"].toString());
        const QFileInfo file(window->property("asset").toString());
        QString weights=file.dir().filePath(file.completeBaseName()+"_coverage.tif");
        if(file.fileName()=="atlas.fits"&&file.dir().exists("atlas.json"))weights=file.dir().filePath("coverage.fits");
        const bool hasCoverage=!sequence&&QFileInfo::exists(weights);coverage->setProperty("path",hasCoverage?weights:QString());coverage->setVisible(hasCoverage);
        ephemeris->setVisible(sequence||!utc.isEmpty());
        QString measurements;
        if(!sequence)for(const auto* suffix:{".difference.json",".background.json",".drift.json",".astrometry.json",".coordinates.json",".profile.json"}){
            const auto path=file.absoluteFilePath()+suffix;
            if(QFileInfo::exists(path)){measurements=path;break;}
        }
        measurement->setProperty("path",measurements);measurement->setVisible(!measurements.isEmpty());
        frameNav->setVisible(sequence||!utc.isEmpty()||hasCoverage||!measurements.isEmpty());
        slider->setVisible(sequence);frameNumber->setVisible(sequence);extract->setVisible(sequence);extract->setEnabled(sequence);
        ephemeris->setText(sequence?"此帧星历":"图像星历");
        ephemeris->setEnabled(!utc.isEmpty());
        ephemeris->setToolTip(utc.isEmpty()?"素材没有此帧的 UTC 时间戳":"以此帧 UTC 打开 WinJUPOS 星历");
        QString details=QString("%1 × %2   ·   %3").arg(meta["width"].toInt()).arg(meta["height"].toInt())
            .arg(meta["channels"].toInt()==3?"RGB":"单色");
        if(count>1)details+=QString("   ·   共 %1 帧").arg(count);
        const bool canLocate=file.suffix().compare("ser",Qt::CaseInsensitive)==0&&meta["has_frame_utc"].toBool();
        frameTime->setText(utc.isEmpty()?QString():"拍摄 UTC   "+QString(utc).replace('T',' '));
        frameTime->setVisible(!utc.isEmpty());locate->setVisible(canLocate);timeBar->setVisible(canLocate||!utc.isEmpty());
        frameTime->setToolTip(meta["time_basis"].toString());
        info->setText(details);
        box->activate();
        picture->setFrame(std::move(frame),sourceSize);
        if(const auto saved=window->property("pendingView");saved.isValid()){
            window->setProperty("pendingView",{});picture->restoreView(saved.toMap());
        }
    });
    connect(frameNumber,&QSpinBox::valueChanged,slider,&QSlider::setValue);
    connect(slider,&QSlider::valueChanged,pane,[=,this](int number){
        frameNumber->setValue(number);window->setProperty("loaded",false);
        ephemeris->setEnabled(false);extract->setEnabled(false);
        info->setText(QString("正在读取第 %1 帧…").arg(number));loadFrame(number);
        if(preview&&preview->followsDocument()&&lastAsset==window)
            preview->request(window->property("asset").toString(),nullptr,{},pane,true,number-1);
    });
    window->display=[=](const QString& path,int requestedFrame){
        const QSignalBlocker block(slider),blockNumber(frameNumber);
        slider->setRange(1,requestedFrame);frameNumber->setRange(1,requestedFrame);
        slider->setValue(requestedFrame);frameNumber->setValue(requestedFrame);frameNav->hide();timeBar->hide();
        window->setProperty("asset",path);window->setProperty("loaded",false);window->setProperty("channels",0);
        info->setCursor(isImage(path)?Qt::OpenHandCursor:Qt::ArrowCursor);
        window->setProperty("previewScale",0.);window->setToolTip(path);info->setText("正在读取素材…");load(requestedFrame,false);
    };
    window->history.push_back({source,window->windowTitle()});
    window->display(source,1);window->show();area->setActiveSubWindow(window);picture->setFocus();
    if(lastAsset!=window){lastAsset=window;syncAssets();}
}
class FileParameter final : public QLineEdit {
    Field field;
    QString droppedPath(const QMimeData* mime) const{
        const auto urls=mime->urls();if(urls.size()!=1||!urls.front().isLocalFile())return {};
        const QString path=QFileInfo(urls.front().toLocalFile()).absoluteFilePath();
        if(!QFileInfo(path).isFile())return {};
        if(field.fileFilter.isEmpty())return isImage(path)?path:QString();
        const auto patterns=field.fileFilter.section('(',1).section(')',0,0).split(' ',Qt::SkipEmptyParts);
        return QDir::match(patterns,QFileInfo(path).fileName())?path:QString();
    }
public:
    explicit FileParameter(const Field& spec):field(spec){
        setAcceptDrops(true);setClearButtonEnabled(true);setObjectName("file_"+field.key);
        setPlaceholderText(field.fileFilter.isEmpty()?"拖入图像或选择文件":"拖入记录或选择文件");
    }
protected:
    void dragEnterEvent(QDragEnterEvent* e) override{
        if(!e->mimeData()->hasUrls()){QLineEdit::dragEnterEvent(e);return;}
        if(!droppedPath(e->mimeData()).isEmpty())e->acceptProposedAction();else e->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* e) override{
        if(!e->mimeData()->hasUrls()){QLineEdit::dragMoveEvent(e);return;}
        if(!droppedPath(e->mimeData()).isEmpty())e->acceptProposedAction();else e->ignore();
    }
    void dropEvent(QDropEvent* e) override{
        if(!e->mimeData()->hasUrls()){QLineEdit::dropEvent(e);return;}
        const auto path=droppedPath(e->mimeData());
        if(path.isEmpty()){e->ignore();return;}setText(path);e->acceptProposedAction();
    }
};
static QWidget* fileField(QLineEdit*& edit,const Field& field){
    auto* row=new QWidget;auto* box=new QHBoxLayout(row);box->setContentsMargins(0,0,0,0);
    edit=new FileParameter(field);box->addWidget(edit);auto* browse=new QPushButton("…");browse->setFixedWidth(32);box->addWidget(browse);
    QObject::connect(browse,&QPushButton::clicked,row,[edit,row,field]{auto p=QFileDialog::getOpenFileName(row,field.label,edit->text(),field.fileFilter.isEmpty()?imageFilter:field.fileFilter);if(!p.isEmpty())edit->setText(p);});
    return row;
}
class ProcessPane final : public QWidget {
protected:
    void closeEvent(QCloseEvent* e) override{
        QWidget::closeEvent(e);
        if(e->isAccepted())if(auto* toggle=findChild<QPushButton*>("previewButton"))toggle->setChecked(false);
    }
};
QMdiSubWindow* Workspace::openTool(const Tool& tool,const QVariantMap& preset,const QString& target,
                                   std::function<void(QVariantMap)> edited){
    if(tool.id=="wj-original"){
        auto params=preset;return openTool(*restoreTool(tool.id,params,target),params,target,std::move(edited));
    }
    if(tool.id==ephemerisTool().id||tool.id==ephemerisTableTool().id){
        auto p=preset;const auto src=target.isEmpty()?selectedAsset():target;
        if(auto* doc=assetWindow(src)){
            if(!p.contains("utc"))p["utc"]=doc->property("frameUtc");
            const auto body=observationBody(doc->property("observedObject").toString()+" "+src);
            if(!p.contains("body")&&!body.isEmpty())p["body"]=body;
        }
        return openEphemeris(p,tool.id==ephemerisTableTool().id);
    }
    if(tool.command.isEmpty())return openContainer(tool,preset,target);
    auto* pane=new ProcessPane;auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(15,12,15,12);
    auto* form=new QFormLayout;
    if(tool.fields.size()>7){
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        auto* fields=new QWidget;fields->setLayout(form);scroll->setWidget(fields);layout->addWidget(scroll,1);
    }else layout->addLayout(form);
    auto* input=new QComboBox;input->setObjectName("input");input->setEditable(true);input->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    input->setProperty("tool",tool.id);
    const auto current=target.isEmpty()?selectedAsset():target;
    auto updateInput=[input,&tool](const QStringList& paths,const QString& selected){
        QStringList allowed;
        for(const auto& path:paths)if(accepts(tool,path))allowed<<path;
        const auto desired=accepts(tool,selected)?selected:QString();
        // Rebuild the choices silently so a preview never renders an intermediate row.
        const auto before=input->currentText();
        {
            const QSignalBlocker block(input);
            input->clear();input->addItems(allowed);input->setCurrentIndex(input->findText(desired));
            if(input->currentText()!=desired)input->setEditText(desired);
        }
        if(before!=desired)emit input->currentTextChanged(desired);
    };
    updateInput(assets(),current);
    connect(this,&Workspace::assetSelectionChanged,input,updateInput);
    form->addRow("输入素材",input);
    auto* choose=new QHBoxLayout;
    if(tool.input!=Input::Folder){
        auto* browse=new QPushButton("选择文件…");choose->addWidget(browse);
        connect(browse,&QPushButton::clicked,pane,[=]{const auto filter=acceptsStillAndSequence(tool)?"图像或序列 (*.ser *.avi *.smslist *.fit *.fits *.fts *.tif *.tiff *.png *.bmp *.jpg *.jpeg)":tool.input==Input::Image?imageFilter:sequenceFilter;
            auto p=QFileDialog::getOpenFileName(pane,"选择输入",{},filter);if(!p.isEmpty())input->setCurrentText(p);});
    }
    if(tool.input!=Input::Image){auto* folder=new QPushButton("选择序列目录…");choose->addWidget(folder);
        connect(folder,&QPushButton::clicked,pane,[=]{auto p=QFileDialog::getExistingDirectory(pane,"选择图像序列");if(!p.isEmpty())input->setCurrentText(p);});}
    form->addRow("",choose);
    QVector<std::function<QVariant()>> getters;
    for(const auto& f:tool.fields){
        QVariant val=preset.value(f.key,f.initial);
        if(f.file){QLineEdit* edit=nullptr;auto* row=fileField(edit,f);edit->setText(val.toString());form->addRow(f.label,row);getters<<[edit]{return edit->text().trimmed();};}
        else{
            auto* control=new ParameterControl(f,val,pane);form->addRow(f.label,control);
            getters<<[control]{return control->value();};
        }
    }
    auto values=[&tool,getters]{QVariantMap data;for(int i=0;i<getters.size();++i)data[tool.fields[i].key]=getters[i]();return data;};
    auto* state=new QLabel("就绪");state->setTextFormat(Qt::PlainText);state->setWordWrap(true);state->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if(tool.id=="satellite-offset"||tool.id=="panel-clone"||tool.id=="intensity-profile"){
        const bool clone=tool.id=="panel-clone",profile=tool.id=="intensity-profile";
        auto* pick=new QPushButton("在预览上取两点…");pick->setObjectName("pickTwoPoints");choose->addWidget(pick);
        connect(pick,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->currentText().trimmed();if(!isImage(source)){state->setText("请选择待测图像");return;}
            showPreview(source,nullptr,{},pick);auto points=std::make_shared<QVector<QPoint>>();
            state->setText(clone?"依次点击取样中心和修补目标。":profile?"依次点击剖面的起点和终点。":"依次点击参考点和卫星中心。");
            preview->editPoints(pick,{},[=,this](QPoint pt,Qt::MouseButton button){
                if(input->currentText().trimmed()!=source){state->setText("输入已改变，请重新取点。");return;}
                if(button!=Qt::LeftButton)return;
                if(points->size()==2)points->clear();points->append(pt);const auto n=QString::number(points->size());
                pane->findChild<QDoubleSpinBox*>("value_x"+n)->setValue(pt.x());pane->findChild<QDoubleSpinBox*>("value_y"+n)->setValue(pt.y());
                QVector<QRect> marks;for(auto pos:*points)marks<<QRect(pos-QPoint(3,3),QSize(7,7));preview->setPointMarkers(pick,marks);
                if(points->size()==1)state->setText(clone?"请点击修补目标。":profile?"请点击剖面终点。":"请点击卫星中心。");
                else state->setText(clone?"取样位置已设置，可预览笔刷效果。":profile?"剖面已设置，应用后可打开曲线和测量表。":"两点已设置。核对像元尺度和天球北方向，再拖到图像上生成测量表。");
            });
        });
    }
    if(tool.id=="panel-notch"){
        auto* pick=new QPushButton("在频谱上选噪声峰…");pick->setObjectName("selectNoisePeak");choose->addWidget(pick);
        connect(pick,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->currentText().trimmed();if(!isImage(source)){state->setText("请先选择图像");return;}
            showPreview(source,findTool("panel-spectrum"),{},pick);
            state->setText("在频谱上点击一个噪声峰。对称峰会一并处理。");
            preview->editPoints(pick,{},[=,this](QPoint pt,Qt::MouseButton button){
                const auto size=preview->imageSize();if(button!=Qt::LeftButton||size.isEmpty())return;
                const double fx=double(pt.x()-size.width()/2)/size.width(),fy=double(pt.y()-size.height()/2)/size.height();
                if(fx==0&&fy==0){state->setText("中心点是直流分量，请选择其他位置。");return;}
                pane->findChild<QDoubleSpinBox*>("value_fx")->setValue(fx);pane->findChild<QDoubleSpinBox*>("value_fy")->setValue(fy);
                preview->setPointMarkers(pick,{QRect(pt-QPoint(4,4),QSize(9,9))});
                state->setText("已设置频率。点击预览查看当前陷波结果，或拖到目标图像应用。");
            });
        });
    }
    if(tool.id=="crop"||tool.id=="local-enhance"){
        pane->setProperty("cropForm",true);auto* select=new QPushButton("在原图上框选…");choose->addWidget(select);
        connect(select,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->currentText().trimmed();if(!isImage(source)){state->setText("请先选择需要裁切的图像");return;}
            showPreview(source,nullptr,{},pane);preview->showStatistics();state->setText("在原图预览中按住 Shift 拖选，再将选区坐标带入此窗口。");
        });
    }
    if(auto* points=pane->findChild<QLineEdit*>("file_aps")){
        auto* edit=new QPushButton("在预览上选对齐点…");edit->setObjectName("editAlignmentPoints");choose->addWidget(edit);
        connect(edit,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->currentText().trimmed();if(!accepts(*findTool("stack"),source)){state->setText("请选择录像或图像序列");return;}
            editSamplePoints(source,values()["ap-size"].toInt(),points,false);
        });
    }
    if(auto* samples=pane->findChild<QLineEdit*>("file_samples")){
        auto* edit=new QPushButton("在预览上选背景…");edit->setObjectName("editBackgroundSamples");choose->addWidget(edit);
        connect(edit,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->currentText().trimmed();
            if(!isImage(source)){state->setText("请先选择需要校正背景的图像");return;}
            editSamplePoints(source,16,samples,true);
        });
    }
    if(tool.id=="drift-pair"){
        for(int i=1;i<=2;++i){
            auto* button=new QPushButton(i==1?"预览测量早图盘面":"预览测量晚图盘面");form->addRow("",button);
            connect(button,&QPushButton::clicked,pane,[=,this]{
                pane->findChild<QSpinBox*>("value_projection")->setValue(1);
                measureDisk(pane,input,state,QString("d%1-").arg(i));
            });
        }
    }
    if(tool.group==ephemerisTool().group&&pane->findChild<QDoubleSpinBox*>("value_cx")){
        if(tool.id=="disk-atlas"){
            auto* ephem=new QPushButton("生成星历时间表…");form->addRow("",ephem);
            connect(ephem,&QPushButton::clicked,pane,[=,this]{openTool(ephemerisTableTool(),{},input->currentText().trimmed());});
        }
        auto* measure=new QPushButton("预览三点测量");measure->setObjectName("measureDisk");form->addRow("",measure);
        connect(measure,&QPushButton::clicked,pane,[=,this]{measureDisk(pane,input,state);});
        auto* load=new QPushButton("载入盘面测量…");load->setObjectName("loadDiskMeasurement");choose->addWidget(load);
        connect(load,&QPushButton::clicked,pane,[pane,state]{
            auto path=QFileDialog::getOpenFileName(pane,"载入盘面测量",{},"盘面测量 (*.geometry.json)");
            if(path.isEmpty())return;
            QFile file(path);if(!file.open(QIODevice::ReadOnly)){state->setText(file.errorString());return;}
            const auto m=QJsonDocument::fromJson(file.readAll()).object();
            for(const auto* key:{"cx","cy","equatorial_radius_px","apparent_polar_radius_px","north_clockwise_deg","disk_center_latitude_deg"})
                if(!m[key].isDouble()){state->setText("测量文件缺少有效的盘面参数");return;}
            const double r=m["equatorial_radius_px"].toDouble();
            if(r<=0){state->setText("测量半径无效");return;}
            const QMap<QString,double> values{{"cx",m["cx"].toDouble()},{"cy",m["cy"].toDouble()},{"radius",r},
                {"ratio",m["apparent_polar_radius_px"].toDouble()/r},{"pa",m["north_clockwise_deg"].toDouble()},{"latitude",m["disk_center_latitude_deg"].toDouble()}};
            for(auto i=values.begin();i!=values.end();++i){
                auto* field=pane->findChild<QDoubleSpinBox*>("value_"+i.key());
                if(!field||i.value()<field->minimum()||i.value()>field->maximum()){state->setText("盘面参数超出支持范围");return;}
            }
            for(auto i=values.begin();i!=values.end();++i)pane->findChild<QDoubleSpinBox*>("value_"+i.key())->setValue(i.value());
            state->setText("已载入盘面测量  "+QFileInfo(path).fileName());
        });
    }
    state->setObjectName("processState");
    layout->addWidget(state);if(tool.fields.size()<=7)layout->addStretch();
    auto* applyRow=new QHBoxLayout;layout->addLayout(applyRow);
    auto* handle=new ProcessHandle(pane);handle->setIcon(glyph(tool));applyRow->addWidget(handle);
    auto* copy=new QCheckBox("生成副本");copy->setObjectName("createCopy");
    copy->setChecked(preset.value("createCopy",true).toBool());
    const bool fileOnly=tool.id=="animate"||tool.id=="as3"||tool.id=="segment-plan";
    copy->setToolTip(fileOnly?"勾选时另开导出结果窗口；取消时在本处理窗口查看输出目录":
                             "勾选时打开新的结果窗口；取消时在目标窗口继续处理，磁盘原图保留");
    applyRow->addStretch();applyRow->addWidget(copy);
    auto* actions=new QHBoxLayout;layout->addLayout(actions);auto* save=new QPushButton("保存为桌面图标…");auto* run=new QPushButton("运行");auto* stop=new QPushButton("停止");
    run->setObjectName("run");stop->setEnabled(false);actions->addWidget(save);actions->addStretch();actions->addWidget(stop);actions->addWidget(run);
    QPushButton* join=nullptr;
    if(tool.input==Input::Image&&tool.engine==Engine::Image){
        join=new QPushButton("预览");join->setObjectName("previewButton");actions->insertWidget(2,join);
        bindPreviewButton(join,tool,input,values);
    }
    auto changed=[=,this,&tool]{
        if(edited){auto p=values();p["createCopy"]=copy->isChecked();edited(p);}
        if(join&&join->isChecked())updatePreviewStep(join,values());
    };
    for(auto* box:pane->findChildren<QDoubleSpinBox*>())connect(box,&QDoubleSpinBox::valueChanged,pane,changed);
    for(auto* box:pane->findChildren<QSpinBox*>())connect(box,&QSpinBox::valueChanged,pane,changed);
    for(auto* edit:pane->findChildren<QLineEdit*>())
        if(!qobject_cast<QAbstractSpinBox*>(edit->parentWidget()) && edit!=input->lineEdit())connect(edit,&QLineEdit::textChanged,pane,changed);
    connect(copy,&QCheckBox::toggled,pane,changed);
    connect(input,&QComboBox::currentTextChanged,pane,[=,this,&tool]{
        if(join&&join->isChecked()&&previewSteps.size()==1&&preview&&preview->property("source")!=input->currentText().trimmed())refreshJointPreview();
    });
    auto* window=sub(area,pane,tool.name,{tool.fields.size()>7?540:480,qBound(276,234+int(tool.fields.size())*36,600)});
    QComboBox* modes=nullptr;
    if(const auto* family=modesFor(tool.id);family&&!edited){
        modes=new QComboBox;modes->setObjectName("processMode");
        for(const auto& id:family->ids)if(const auto* mode=findTool(id))modes->addItem(mode->name,id);
        modes->setCurrentIndex(modes->findData(tool.id));form->insertRow(0,"处理模式",modes);
        window->setWindowTitle(family->title+" · "+tool.name);
        connect(modes,&QComboBox::activated,pane,[=,this,&tool](int row){
            const auto* next=findTool(modes->itemData(row).toString());if(!next||next->id==tool.id)return;
            auto saved=window->property("modeParameters").toMap();saved[tool.id]=values();
            auto params=saved.value(next->id).toMap();params["createCopy"]=copy->isChecked();
            const bool follow=preview&&preview->follows(pane);const auto geometry=window->geometry();
            auto* replacement=openTool(*next,params,input->currentText());replacement->setProperty("modeParameters",saved);
            if(join&&join->isChecked()){
                const auto it=std::find_if(previewSteps.begin(),previewSteps.end(),[join](const PreviewStep& step){return step.toggle==join;});
                const int index=int(it-previewSteps.begin());
                join->setChecked(false);
                if(auto* toggle=replacement->findChild<QPushButton*>("previewButton")){
                    toggle->setChecked(true);
                    previewSteps.move(previewSteps.size()-1,qMin(index,int(previewSteps.size())-1));refreshJointPreview(false,index);
                }
            }
            replacement->setGeometry(geometry);window->close();
            if(follow){
                if(auto* button=replacement->findChild<QPushButton*>("previewButton"))button->click();
                else preview->close();
            }
        });
    }
    if(!edited)new FormState(window,tool.id,[values,copy]{auto p=values();p["createCopy"]=copy->isChecked();return p;});
    connect(save,&QPushButton::clicked,pane,[this,&tool,pane,values,copy]{bool ok=false;auto title=QInputDialog::getText(pane,"保存处理实例","图标名称",QLineEdit::Normal,tool.name,&ok);
        if(ok&&!title.trimmed().isEmpty()){
            auto preset=values();preset["createCopy"]=copy->isChecked();pin(tool,preset,title.trimmed());
        }});
    auto* proc=worker(pane);
    if(modes)connect(proc,&QProcess::stateChanged,modes,[modes](QProcess::ProcessState state){modes->setEnabled(state==QProcess::NotRunning);});
    auto* folderResult=fileOnly?new QPushButton("打开输出目录",pane):nullptr;
    if(folderResult){
        layout->insertWidget(layout->indexOf(state)+1,folderResult);folderResult->hide();
        connect(folderResult,&QPushButton::clicked,pane,[proc]{QDesktopServices::openUrl(QUrl::fromLocalFile(proc->property("job").toString()));});
    }
    struct RunDestination { QPointer<QMdiSubWindow> window; QString input; bool copy=true; };
    auto destination=std::make_shared<RunDestination>();
    connect(stop,&QPushButton::clicked,pane,[proc]{proc->setProperty("cancelled",true);proc->kill();});
    connect(proc,&QProcess::readyReadStandardError,pane,[proc,state]{
        auto text=QString::fromUtf8(proc->readAllStandardError()).trimmed();
        if(text.isEmpty())return;
        const auto line=text.section('\n',-1).trimmed();proc->setProperty("lastLine",line);state->setText(line);
    });
    auto execute=[=,this,&tool](QMdiSubWindow* targetWindow,const QVariantMap& params,bool createCopy){
        if(!run->isEnabled()||proc->state()!=QProcess::NotRunning)return;
        const QString selected=targetWindow?targetWindow->property("asset").toString():input->currentText().trimmed();
        const QString path=selected.isEmpty()?QString():QFileInfo(selected).absoluteFilePath();
        if(!targetWindow)for(auto* w:area->subWindowList()){
            if(!path.isEmpty()&&QFileInfo(w->property("asset").toString())==QFileInfo(path)){targetWindow=w;break;}
        }
        const auto reason=targetProblem(tool,path,targetWindow);
        if(!reason.isEmpty()){state->setText(reason);return;}
        input->setCurrentText(path);
        QString job,output;const auto error=prepareJob(tool,path,params,createCopy,resultsDir,job,output);
        if(!error.isEmpty()){state->setText(error);return;}
        auto args=argumentsFor(tool,path,output,params);
        proc->setProperty("output",output);proc->setProperty("job",job);proc->setProperty("cancelled",false);proc->setProperty("lastLine","");
        *destination={targetWindow,path,createCopy};
        if(folderResult)folderResult->hide();
        run->setEnabled(false);handle->setEnabled(false);stop->setEnabled(true);window->setProperty("completed",false);state->setText("正在处理…");
        proc->setWorkingDirectory(job);proc->start(executable(engineName(tool.engine)),args);note(tool.name+"  ·  "+QFileInfo(path).fileName());
    };
    connect(run,&QPushButton::clicked,pane,[=]{execute(nullptr,values(),copy->isChecked());});
    handle->snapshot=[=,&tool]{
        auto* request=new ProcessDrop(tool,handle,values(),copy->isChecked());
        request->run=execute;return request;
    };
    connect(proc,&QProcess::errorOccurred,pane,[=,this](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart){state->setText(proc->errorString());run->setEnabled(true);handle->setEnabled(true);stop->setEnabled(false);note(state->text());}
    });
    connect(proc,&QProcess::finished,pane,[=,this,&tool](int code,QProcess::ExitStatus result){
        run->setEnabled(true);handle->setEnabled(true);stop->setEnabled(false);const auto bytes=proc->readAllStandardOutput();
        const QString job=proc->property("job").toString();
        if(proc->property("cancelled").toBool()){state->setText("已停止。此次运行的文件位于 "+job);note(tool.name+" 已停止");return;}
        if(code||result!=QProcess::NormalExit){state->setText("处理失败  "+proc->property("lastLine").toString());note(state->text());return;}
        const auto output=proc->property("output").toString();
        addResult(tool,output,bytes,destination->window,destination->input,destination->copy);
        if(folderResult&&!destination->copy)folderResult->show();
        auto message="完成  "+QDir::toNativeSeparators(job);
        if(tool.id=="diskgrid"){
            const auto m=QJsonDocument::fromJson(bytes).object()["geometry"].toObject();
            message+=QString("\n圆心 (%1, %2)  ·  赤道半径 %3 px").arg(m["cx"].toDouble(),0,'f',1).arg(m["cy"].toDouble(),0,'f',1).arg(m["equatorial_radius_px"].toDouble(),0,'f',1);
        }
        state->setText(message);note(tool.name+" 完成  "+job);window->setProperty("completed",true);
    });
    return window;
}

void Workspace::updateHistoryActions(){
    auto* doc=dynamic_cast<AssetWindow*>(lastAsset.data());
    undoImage->setEnabled(doc && doc->revision>0);
    redoImage->setEnabled(doc && doc->revision+1<doc->history.size());
    historyMenu->setEnabled(doc && !doc->history.isEmpty());
}
void Workspace::showRevision(QMdiSubWindow* target,int index){
    auto* doc=dynamic_cast<AssetWindow*>(target);
    if(!doc||index<0||index>=doc->history.size()||index==doc->revision)return;
    const auto next=doc->history.at(index);
    if(!QFileInfo::exists(next.path)){note("历史版本文件已移动或删除  "+next.path);return;}
    if(auto* frame=doc->findChild<QSpinBox*>("frameNumber"))doc->history[doc->revision].frame=frame->value();
    doc->revision=index;doc->display(next.path,next.frame);doc->setWindowTitle(next.title);
    area->setActiveSubWindow(doc);lastAsset=doc;syncAssets();
}
void Workspace::addResult(const Tool& tool,const QString& output,const QByteArray& bytes,
                          QMdiSubWindow* target,const QString& input,bool copy){
    auto* replace=copy?nullptr:dynamic_cast<AssetWindow*>(target);
    // Another process may have advanced or closed the target during this job.
    // Publish that branch separately instead of replacing the newer revision.
    if(replace && QFileInfo(replace->property("asset").toString())!=QFileInfo(input))replace=nullptr;
    auto present=[&](const QString& file){
        if(file.isEmpty()||!QFileInfo::exists(file))return;
        const auto path=QFileInfo(file).absoluteFilePath();
        if(!replace){openAsset(path);return;}
        const auto name=replace->property("originalName").toString();
        replace->history.resize(replace->revision+1);
        replace->history.push_back({path,name+" · "+tool.name});
        showRevision(replace,int(replace->history.size())-1);
        replace=nullptr;
    };
    for(const auto& path:productPaths(tool,output,bytes))present(path);
    if(tool.id=="analyze")analysisPlot(QDir(output).filePath("analysis.json"));
    if(tool.id=="segment-plan"&&copy)segmentTable(output);
    auto data=QJsonDocument::fromJson(bytes).object();
    if(tool.id=="disk-atlas")note(QString("地图覆盖 %1% · 覆盖图  %2").arg(100*data["covered_fraction"].toDouble(),0,'f',1).arg(data["coverage"].toString()));
    if(tool.id=="animate"||tool.id=="as3"||(tool.id=="segment-export"&&data["segments"].toInt()>1)){
        if(!copy)return;
        const QString path=tool.id=="as3"?QFileInfo(output).absolutePath():(tool.id=="segment-export"?data["directory"]:data["output"]).toString();
        auto* pane=new QWidget;auto* box=new QVBoxLayout(pane);auto* label=new QLabel(path);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);box->addWidget(label);
        auto* go=new QPushButton("打开输出目录");box->addWidget(go);connect(go,&QPushButton::clicked,pane,[path]{QDesktopServices::openUrl(QUrl::fromLocalFile(path));});
        sub(area,pane,tool.name+" · 结果",{400,145});
    }
}
void Workspace::exportImage(){
    const auto source=selectedAsset();if(!isImage(source)){note("请先激活一幅静态图像");return;}
    auto name=QFileDialog::getSaveFileName(this,"图像另存为",QDir(resultsDir).filePath(QFileInfo(source).completeBaseName()+".tif"),"16 位 TIFF (*.tif);;浮点 FITS (*.fits);;16 位 PNG (*.png)");
    if(name.isEmpty())return;
    if(QFileInfo::exists(name)){note("文件已存在，请使用新名称保存");return;}
    auto* proc=worker(this);
    connect(proc,&QProcess::finished,this,[this,proc,name](int code,QProcess::ExitStatus){
        note(code?"导出失败  "+QString::fromUtf8(proc->readAllStandardError()):"已保存  "+name);proc->deleteLater();});
    connect(proc,&QProcess::errorOccurred,this,[this,proc](QProcess::ProcessError e){if(e==QProcess::FailedToStart){note(proc->errorString());proc->deleteLater();}});
    proc->start(executable("pp_image"),{"convert",source,name});
}
void Workspace::smoke(const QString& directory){
    resultsDir=QDir(directory).filePath("results");
    const auto options=QCoreApplication::arguments().mid(2);
    const auto sequence=options.isEmpty()?QDir(directory).filePath("输入 序列"):QFileInfo(options.front()).absoluteFilePath();
    if(options.isEmpty())QDir().mkpath(sequence);
    for(int k=0;options.isEmpty()&&k<8;++k){
        QImage img(96,96,QImage::Format_RGB32);
        for(int y=0;y<96;++y)for(int x=0;x<96;++x){
            double radius=std::hypot(x-47-(k%3),y-48);
            int v=radius<28?int(114+55*std::sin(.6*y)+22*std::cos(.42*x)):5;
            img.setPixel(x,y,qRgb(v,v/2+5,v/3));
        }
        if(!img.save(QDir(sequence).filePath(QString("%1.png").arg(k)))){QCoreApplication::exit(3);return;}
    }
    openAsset(sequence);
    auto* timer=new QTimer(this);timer->setInterval(100);
    auto stage=std::make_shared<int>(0);auto seconds=std::make_shared<QElapsedTimer>();seconds->start();
    auto running=std::make_shared<QPointer<QMdiSubWindow>>();
    auto trigger=[this,running](QString id,QString path){
        auto* t=findTool(id);*running=openTool(*t,{},path);
        (*running)->findChild<QPushButton*>("run")->click();
    };
    connect(timer,&QTimer::timeout,this,[=,this]{
        if(seconds->elapsed()>95000){std::cerr<<"UI smoke stage "<<*stage<<" timed out\n"<<log->toPlainText().toStdString();QCoreApplication::exit(4);return;}
        if(*stage==0&&lastAsset&&lastAsset->property("loaded").toBool()){
            if(shortcuts.size()!=6){QCoreApplication::exit(5);return;}
            auto* t=findTool("wavelet");pin(*t,{{"hfGain",97}},"测试预设",{380,220});
            if(settings.value("pins").toList().size()!=7){QCoreApplication::exit(6);return;}
            trigger("stack",sequence);++*stage;
        }else if(*stage==1&&*running&&(*running)->property("completed").toBool()&&isImage(selectedAsset())&&lastAsset->property("loaded").toBool()){
            trigger("wavelet",selectedAsset());++*stage;
        }else if(*stage==2&&*running&&(*running)->property("completed").toBool()&&selectedAsset().endsWith("wavelet.fits")&&lastAsset->property("loaded").toBool()){
            trigger("wiener",selectedAsset());++*stage;
        }else if(*stage==3&&*running&&(*running)->property("completed").toBool()&&selectedAsset().endsWith("wiener.fits")&&lastAsset->property("loaded").toBool()){
            if(options.size()>1){
                const auto docs=area->subWindowList();
                for(auto* w:docs)w->hide();
                for(auto* w:docs){
                    if(w->property("asset").toString()==sequence){w->setGeometry(330,15,560,275);w->show();}
                    if(w->property("asset").toString().endsWith("wavelet.fits")){w->setGeometry(503,308,480,315);w->show();}
                }
                auto* params=openTool(*findTool("wavelet"),{},selectedAsset());params->setGeometry(14,288,480,415);
                area->setActiveSubWindow(params);
                QApplication::processEvents();
                if(!grab().save(options[1])){QCoreApplication::exit(7);return;}
                if(options.size()>2){
                    for(auto* w:area->subWindowList())w->hide();
                    auto* collection=openTool(*findTool("image-container"));
                    collection->setGeometry(12,12,460,276);
                    collection->findChild<QPushButton*>("addOpen")->click();
                    auto recipe=storeSteps({{findTool("wavelet"),{{"hfGain",97}}},{findTool("wiener"),{}}});
                    auto* chain=openTool(*findTool("process-container"),{{"steps",recipe}});
                    chain->setGeometry(12,302,460,382);
                    auto* steps=chain->findChild<QListWidget*>();steps->setCurrentRow(0);steps->itemClicked(steps->item(0));
                    auto* editor=area->activeSubWindow();editor->setGeometry(482,302,490,390);
                    editor->findChild<QPushButton*>("previewButton")->click();preview->setGeometry(482,12,490,276);
                    ++*stage;return;
                }
            }
            timer->stop();std::cout<<"Passed desktop sequence, stack, wavelet, Wiener, result windows and preset checks.\n";QCoreApplication::exit(0);
        }else if(*stage==4&&preview&&preview->property("loaded").toBool()){
            timer->stop();QApplication::processEvents();
            QCoreApplication::exit(grab().save(options[2])?0:7);
        }
    });timer->start();
}
