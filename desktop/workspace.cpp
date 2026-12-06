#include "workspace.h"
#include "workspace_state.h"
#include "asset_input.h"
#include "channel_names.h"
#include "process_drag.h"
#include "image_view.h"
#include "preview_window.h"
#include "process_job.h"
#include "stack_script_panel.h"
#include "quality_review.h"
#include "quality_ranking.h"
#include "parameter_control.h"
#include "core.h"
#include "observation.h"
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
static const QString mimePin="application/x-planetprocessing-shortcut";
static QString executable(const QString& name) { return QDir(QCoreApplication::applicationDirPath()).filePath(name+".exe"); }
static QStringView programBaseName(QStringView name) {
    return name.endsWith(experimentalProgramSuffix) ? name.chopped(experimentalProgramSuffix.size()) : name;
}
namespace {
QString drizzleSummary(const QString& result);
QString stackFramesSummary(const QString& result,bool globallyRanked=false);
}

AssetWindow::AssetWindow(){
    renameDelay.setSingleShot(true);
    renameDelay.setTimerType(Qt::PreciseTimer);
    connect(&renameDelay,&QTimer::timeout,this,[this]{
        if(isVisible()&&mdiArea()&&mdiArea()->activeSubWindow()==this&&!QApplication::activeModalWidget()&&renameRequested)
            renameRequested();
    });
}
bool AssetWindow::onTitle(QPoint position) const{
    if(!widget()||isMinimized()||!windowFlags().testFlag(Qt::WindowTitleHint))return false;
    const auto content=widget()->geometry();
    QStyleOptionTitleBar option;
    option.initFrom(this);option.titleBarFlags=windowFlags();option.titleBarState=windowState();
    option.text=windowTitle();
    option.rect={content.left(),0,content.width(),content.top()};
    const auto title=style()->subControlRect(QStyle::CC_TitleBar,&option,QStyle::SC_TitleBarLabel,this);
    return title.contains(position)&&position.y()>=style()->pixelMetric(QStyle::PM_MdiSubWindowFrameWidth,nullptr,this);
}
void AssetWindow::mousePressEvent(QMouseEvent* event){
    renameDelay.stop();
    titlePressed=event->button()==Qt::LeftButton&&onTitle(event->position().toPoint());
    titlePress=event->globalPosition().toPoint();
    QMdiSubWindow::mousePressEvent(event);
}
void AssetWindow::mouseMoveEvent(QMouseEvent* event){
    if((event->globalPosition().toPoint()-titlePress).manhattanLength()>=QApplication::startDragDistance())titlePressed=false;
    QMdiSubWindow::mouseMoveEvent(event);
}
void AssetWindow::mouseReleaseEvent(QMouseEvent* event){
    const bool click=event->button()==Qt::LeftButton&&titlePressed&&onTitle(event->position().toPoint())&&
                     (event->globalPosition().toPoint()-titlePress).manhattanLength()<QApplication::startDragDistance();
    titlePressed=false;
    QMdiSubWindow::mouseReleaseEvent(event);
    if(click)renameDelay.start(QApplication::doubleClickInterval());
}
void AssetWindow::mouseDoubleClickEvent(QMouseEvent* event){
    renameDelay.stop();titlePressed=false;
    QMdiSubWindow::mouseDoubleClickEvent(event);
}
void AssetWindow::contextMenuEvent(QContextMenuEvent* event){
    renameDelay.stop();
    if(auto* menu=systemMenu()){
        menu->popup(event->globalPos());event->accept();
    }else QMdiSubWindow::contextMenuEvent(event);
}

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
    bool eventFilter(QObject* watched,QEvent* event) override {
        if (event->type() != QEvent::WindowStateChange) return QMdiArea::eventFilter(watched,event);
        auto* window = qobject_cast<QMdiSubWindow*>(watched);
        if (!window) return QMdiArea::eventFilter(watched,event);

        const auto previous = static_cast<QWindowStateChangeEvent*>(event)->oldState();
        const auto current = window->windowState();
        const auto compactOrMaximized = Qt::WindowMinimized | Qt::WindowMaximized;
        // Shading changes the state before shrinking the frame.
        if (!(previous & compactOrMaximized) && (current & compactOrMaximized)) {
            window->setProperty("expandedGeometry",window->geometry());
        }
        if (previous.testFlag(Qt::WindowMinimized) && !current.testFlag(Qt::WindowMinimized)) {
            // Qt can leave the embedded pane hidden after restoring the frame.
            QTimer::singleShot(0,window,[window]{
                if (window->isVisible() && !window->isMinimized() && !window->isShaded() && window->widget()) {
                    window->widget()->show();
                }
            });
        }
        return QMdiArea::eventFilter(watched,event);
    }
    void checkDrag(QDragMoveEvent* e) {
        if(!e->mimeData()->hasFormat(assetDragMime)&&(e->mimeData()->hasFormat(mimePin)||e->mimeData()->hasUrls()))
            e->acceptProposedAction();else e->ignore();
    }
    void dragEnterEvent(QDragEnterEvent* e) override {checkDrag(e);}
    void dragMoveEvent(QDragMoveEvent* e) override {checkDrag(e);}
    void dropEvent(QDropEvent* e) override {
        if(e->mimeData()->hasFormat(assetDragMime)){e->ignore();return;}
        if(e->mimeData()->hasFormat(mimePin)) movePin(e->position().toPoint(),QString::fromUtf8(e->mimeData()->data(mimePin)));
        else if(e->mimeData()->hasUrls()){for(const auto& url:e->mimeData()->urls()) if(url.isLocalFile()) open(url.toLocalFile());}
        else {e->ignore();return;}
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
        setIcon(glyph(tool)); setIconSize({40,40}); setFixedSize(132,74);
        auto label=this->title;
        if(label.endsWith(experimentalProgramSuffix)){
            const auto metrics=fontMetrics();
            const int nameWidth=width()-8-metrics.horizontalAdvance(experimentalProgramSuffix.toString());
            label=metrics.elidedText(programBaseName(this->title).toString(),Qt::ElideRight,nameWidth).append(experimentalProgramSuffix);
        }
        setText(label);
        setToolButtonStyle(Qt::ToolButtonTextUnderIcon); setAutoRaise(true); setToolTip(this->title);setAccessibleName(this->title);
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
static void dragAsset(QWidget* source,const QString& path){
    if(!isImage(path)&&!isSequence(path))return;
    auto* mime=new QMimeData;mime->setUrls({QUrl::fromLocalFile(path)});
    mime->setData(assetDragMime,"1");
    QDrag drag(source);drag.setMimeData(mime);drag.exec(Qt::CopyAction);
}
class AssetDragButton final : public QToolButton {
    QPoint press;
public:
    std::function<QString()> path;
    explicit AssetDragButton(QWidget* parent):QToolButton(parent){
        setObjectName("assetDrag");setText("拖拽素材");setCursor(Qt::OpenHandCursor);
        setToolTip("按住拖到处理程序的输入框或兼容的文件参数");
    }
protected:
    void mousePressEvent(QMouseEvent* event) override{
        press=event->position().toPoint();QToolButton::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override{
        if(!isDown()||!(event->buttons()&Qt::LeftButton)||(event->position().toPoint()-press).manhattanLength()<QApplication::startDragDistance())return;
        setDown(false);if(path)dragAsset(this,path());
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
        dragAsset(this,path());
    }
};
QString Workspace::targetProblem(const Tool& tool,const QString& path,QMdiSubWindow* window) {
    if(path.isEmpty() || !accepts(tool,path)) {
        if(acceptsStillAndSequence(tool))return "请选择图像、录像或图像序列";
        if(tool.input==Input::Image)return "此处理需要一幅静态图像";
        if(tool.input==Input::Folder)return "此处理需要图像序列目录";
        return "此处理需要录像或图像序列";
    }
    const int channels=window?window->property("channels").toInt():0;
    if(channels==1&&(tool.id=="rgbalign"||tool.id=="chroma"||tool.id=="rgb-shift"||tool.id=="lrgb"))return tool.name+"需要 RGB 彩色图像";
    const int sourceChannels=window?window->property("sourceChannels").toInt():0;
    if((tool.id=="debayer"?sourceChannels:channels)==3&&
       (tool.id=="hotpixels"||tool.id=="debayer"||tool.id=="rgb-combine"))return tool.name+"需要单通道素材";
    return {};
}
QString Workspace::recordProblem(const ProcessStep& step,const QString& path) const{
    if(step.tool->engine==Engine::Script&&step.values.value("selection")=="对齐点局部择优")return {};
    if(step.tool->id=="extract-channel"){
        const auto selected=step.values.value("channel","亮度").toString();
        if(!selected.isEmpty()&&selected!="亮度")if(auto* target=assetWindow(path);target&&target->property("channels").toInt()==1)
            return "单色素材只能提取亮度。红、绿、蓝通道需要 RGB 素材";
    }
    const auto file=step.values.value("ranking",step.values.value("plan")).toString();
    if(file.isEmpty())return {};
    const auto source=recordSources.value(QFileInfo(file).absoluteFilePath());
    if(!source.isEmpty()&&QFileInfo(source)!=QFileInfo(path))return "此记录属于另一份录像或序列";
    return {};
}
class Picture final : public ImageView {
    bool dropHighlight=false;
public:
    std::function<void(QString)> applyPin;
    std::function<bool(const ApplyDrop&,bool)> processDrop;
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
    void checkDrag(QDragMoveEvent* e) {
        if(auto* request=ApplyDrop::from(e->mimeData())){
            dropHighlight=processDrop(*request,false);
            if(dropHighlight)e->acceptProposedAction();
            else e->ignore();
            update();
        }else if(e->mimeData()->hasFormat(mimePin))e->acceptProposedAction();else e->ignore();
    }
    void dragEnterEvent(QDragEnterEvent* e) override {checkDrag(e);}
    void dragMoveEvent(QDragMoveEvent* e) override {checkDrag(e);}
    void dragLeaveEvent(QDragLeaveEvent* e) override {dropHighlight=false;update();e->accept();}
    void dropEvent(QDropEvent* e) override {
        dropHighlight=false;update();
        if(auto* request=ApplyDrop::from(e->mimeData())){
            if(processDrop(*request,true))e->acceptProposedAction();
        }else if(e->mimeData()->hasFormat(mimePin)){
            applyPin(QString::fromUtf8(e->mimeData()->data(mimePin)));e->acceptProposedAction();
        }
    }
};
QMdiSubWindow* Workspace::addWorkspaceWindow(QWidget* view,Qt::WindowFlags extraFlags) {
    const auto controls = Qt::SubWindow | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
        Qt::WindowShadeButtonHint | Qt::WindowMaximizeButtonHint | Qt::WindowCloseButtonHint;
    return area->addSubWindow(view, controls | extraFlags);
}
void Workspace::revealWindow(QMdiSubWindow* window) {
    if (window->isMinimized() || window->isShaded()) window->showNormal();
    else window->show();
    if (window->widget() && window->widget()->isHidden()) window->widget()->show();
}
QMdiSubWindow* Workspace::openSubWindow(QWidget* view,const QString& title,QSize size) {
    auto* window=addWorkspaceWindow(view);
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
    fileMenu->addAction("打开太阳凌日记录…",this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,"打开太阳凌日记录",resultsDir,"凌日候选 (*.pptransits)");
        if(!path.isEmpty())solarTransitReview(path);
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
    auto* windows=menuBar()->addMenu("窗口");
    renameImage=windows->addAction("重命名素材…",this,[this]{renameAsset(lastAsset);},QKeySequence(Qt::Key_F2));
    renameImage->setObjectName("renameImage");updateHistoryActions();
    windows->addAction("平铺窗口",area,&QMdiArea::tileSubWindows);windows->addAction("层叠窗口",area,&QMdiArea::cascadeSubWindows);
    auto* switcher=windows->addMenu("切换到已打开窗口");
    connect(switcher,&QMenu::aboutToShow,this,[this,switcher]{
        switcher->clear();
        for(auto* w:area->subWindowList(QMdiArea::ActivationHistoryOrder)){
            if(!w->isVisible())continue;
            auto* entry=switcher->addAction(w->windowTitle());entry->setCheckable(true);entry->setChecked(w==area->activeSubWindow());
            connect(entry,&QAction::triggered,w,[this,w]{revealWindow(w);area->setActiveSubWindow(w);w->raise();});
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
    library=new QTreeWidget;library->setObjectName("processLibrary");library->setHeaderHidden(true);library->setIndentation(14);library->setIconSize({22,22});
    QMap<QString,QTreeWidgetItem*> groups;
    for(const auto& tool:containerTools()+scriptTools()+catalog()+observingTools()+QVector<Tool>{ephemerisTool(),ephemerisTableTool()}){
        if(QStringList{"wj-original","wj-measure","wj-image-derotation","wj-rgb-derotation","wj-video-derotation",
                       "best","ranked-export","astro-original","imppg-channel","diskgrid"}.contains(tool.id))continue;
        const auto* family=modesFor(tool.id);
        if(family&&family->ids.first()!=tool.id)continue;
        if(!groups.contains(tool.group))groups[tool.group]=new QTreeWidgetItem(QStringList{tool.group});
        const auto name=family?QString(family->title).append(experimentalProgramSuffix):tool.name;
        auto* item=new QTreeWidgetItem(groups[tool.group],{name});item->setData(0,Qt::UserRole,tool.id);item->setData(0,Qt::UserRole+1,tool.id);item->setIcon(0,glyph(tool));item->setToolTip(0,name);
    }
    const QStringList order{"素材与标定","图像几何","分析与叠加","锐化与降噪","亮度与背景","颜色与通道",
                            "图像分析与测量","行星测量与自转","时间序列","观测与天体图鉴","脚本","容器"};
    for(const auto& name:order)if(auto* group=groups.take(name))library->addTopLevelItem(group);
    library->addTopLevelItems(groups.values());
    auto* palette=new QWidget;auto* column=new QVBoxLayout(palette);column->setContentsMargins(3,3,3,3);column->setSpacing(4);
    auto* search=new QLineEdit;search->setObjectName("processSearch");search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索处理程序（Ctrl+K）");search->setAccessibleName("搜索处理程序");
    column->addWidget(search);column->addWidget(library,1);
    library->expandAll();dock->setWidget(palette);addDockWidget(Qt::LeftDockWidgetArea,dock);
    auto* focusSearch=new QShortcut(QKeySequence("Ctrl+K"),this);
    connect(focusSearch,&QShortcut::activated,this,[dock,search]{dock->show();search->setFocus();search->selectAll();});
    connect(search,&QLineEdit::textChanged,this,[this](const QString& value){
        const auto query=value.simplified();
        const auto words=query.split(' ',Qt::SkipEmptyParts);QTreeWidgetItem* first=nullptr;
        int bestOverall=0;
        for(int i=0;i<library->topLevelItemCount();++i){
            auto* group=library->topLevelItem(i);bool any=false;
            for(int j=0;j<group->childCount();++j){
                auto* item=group->child(j);const auto id=item->data(0,Qt::UserRole+1).toString();
                const auto* family=modesFor(id);int bestMode=0;
                const auto entryName=item->text(0);
                const bool entryMatch=query==entryName||query==programBaseName(entryName);
                for(const auto& mode:family?family->ids:QStringList{id}){
                    const auto* t=findTool(mode);if(!t)continue;
                    auto names=entryName+" "+t->name+" "+t->id+" "+t->command+" "+t->group;
                    if(t->id=="analyze")names+=" 帧质量分析 按已有质量排名导出 导出优质帧";
                    if(t->id=="disk-calibration")names+=" 盘面自动测量 自动定标 轮廓拟合 盘面定标与特征叠印 盘面轮廓与经纬网测量 盘面经纬度 diskgrid";
                    if(t->id=="derotate-windows")names+=" 木星滑窗自转叠加 赤道仪";
                    if(std::all_of(words.begin(),words.end(),[&](const auto& word){return names.contains(word,Qt::CaseInsensitive);})){
                        const bool exact=query.compare(programBaseName(t->name),Qt::CaseInsensitive)==0||
                            query.compare(t->name,Qt::CaseInsensitive)==0||query.compare(t->id,Qt::CaseInsensitive)==0;
                        const int score=exact?3:(entryMatch?2:1);
                        if(score>bestMode){item->setData(0,Qt::UserRole,mode);bestMode=score;}
                    }
                }
                item->setHidden(!bestMode);
                if(bestMode>bestOverall){first=item;bestOverall=bestMode;}
                if(bestMode)any=true;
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
void Workspace::pickFiles(){for(const auto& p:QFileDialog::getOpenFileNames(this,"打开素材",{},mediaFileFilter())) openAsset(p);}
void Workspace::pickFolder(){const auto p=QFileDialog::getExistingDirectory(this,"打开图像序列");if(!p.isEmpty())openAsset(p);}
QString Workspace::selectedAsset() const {return lastAsset?lastAsset->property("asset").toString():QString();}
QString Workspace::assetName(const QString& path) const{
    if(path.isEmpty())return {};
    if(auto* document=assetWindow(path))return document->windowTitle();
    return QFileInfo(QDir::cleanPath(path)).fileName();
}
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
int Workspace::frameForPreview(const QString& path) const{
    if(!isSequence(path))return -1;
    if(auto* doc=assetWindow(path))return doc->findChild<QSpinBox*>("frameNumber")->value()-1;
    return 0;
}
QVector<ProcessStep> Workspace::droppedSteps(const QMimeData* mime,bool& copy) const{
    if(auto* drop=ProcessDrop::from(mime)){
        if(drop->availableIn(this)){copy=drop->copy;return drop->steps;}
    }else if(auto* drop=dynamic_cast<const ParameterDrop*>(ApplyDrop::from(mime))){
        if(drop->availableIn(this)&&!drop->steps.isEmpty()){copy=drop->steps.front().copy;return drop->steps;}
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
void Workspace::showPreview(const QString& path,const Tool* tool,const QVariantMap& params,QWidget* source,bool debounce,int sequenceFrame,
                            const QVector<ProcessStep>& recipe){
    if(!preparePreview(source,debounce))return;
    if(recipe.isEmpty())preview->request(path,tool,params,source,debounce,sequenceFrame);
    else preview->requestJob(path,recipe,source,debounce);
}
bool Workspace::preparePreview(QWidget* source,bool debounce){
    if(debounce && (!preview || !preview->follows(source)))return false;
    if(source!=this&&!debounce)leaveJointPreview();
    if(!preview){
        preview=new PreviewWindow;
        preview->assetName=[this](const QString& path){return assetName(path);};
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
            if(owner&&owner->property("cropForm").toBool()&&owner->findChild<AssetInput*>("input")->path()==path){
                for(auto i=values.begin();i!=values.end();++i)owner->findChild<QDoubleSpinBox*>("value_"+i.key())->setValue(i.value().toDouble());
            }else openTool(*findTool("crop"),values,path);
        };
        addWorkspaceWindow(preview,Qt::WindowStaysOnTopHint);
        preview->move(qMax(0,area->viewport()->width()-preview->width()-12),12);
    }
    if(!debounce){
        revealWindow(preview);
        preview->raise();
    }
    return true;
}
void Workspace::bindPreviewButton(QPushButton* button,const Tool& tool,AssetInput* input,std::function<QVariantMap()> values){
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
    QVector<ProcessStep> recipe;
    QStringList names;
    for(const auto& step:previewSteps){
        names<<step.tool->name;
        if(step.tool->id=="process-container")recipe.append(restoreSteps(step.params.value("recipe").toList()));
        else recipe.push_back({step.tool,step.params});
    }
    const bool fast=!recipe.isEmpty()&&std::all_of(recipe.cbegin(),recipe.cend(),[](const ProcessStep& step){
        const auto& tool=*step.tool;
        return tool.engine==Engine::Image&&tool.input==Input::Image&&
               !hasMultipleChannelOutputs(tool,step.values)&&
               !QStringList{"latitude-convert","surface-distance","longitude-rate","wj-measurement-time"}.contains(tool.id);
    });
    const auto& first=previewSteps.first();
    const auto active = selectedAsset();
    auto path = first.input && (!fast || previewSteps.size() == 1 || active.isEmpty()) ? first.input->path() : active;
    if (fast) {
        // In a direct image pipeline, RGB assembly receives R from the primary
        // input. Use the explicit R selection even when the assembly is a later step.
        for (const auto& step : previewSteps) {
            if (step.tool->id == "rgb-combine" && step.input && step.input->hasHeldPath() && !step.input->path().isEmpty()) {
                path = step.input->path();
                break;
            }
        }
    }
    if((!fast||!isImage(path))&&!recipe.isEmpty()){
        showPreview(path,nullptr,{},this,!open,-1,recipe);
    }else if(previewSteps.size()==1&&first.tool->id!="process-container"){
        showPreview(path,first.tool,first.params,this,!open);
    }else{
        QVariantList effects;
        for(const auto& step:recipe){
            QVariantMap params;
            for(const auto& field:step.tool->fields)params[field.key]=step.values.value(field.key,field.initial);
            effects<<QVariantMap{{"id",step.tool->command},{"name",step.tool->name},{"values",params}};
        }
        showPreview(path,findTool("process-container"),{{"steps",effects}},this,!open);
    }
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
static QString pinLabel(const Tool& tool,const QString& saved){
    static const QHash<QString,QStringList> previous{
        {"script-as4",{"AutoStakkert! 4 风格叠加"}},{"analyze",{"帧质量分析"}},
        {"as3",{"导出 AS4 会话"}},{"as3-stack",{"按 AS4 会话叠加"}},
        {"as4-original",{"AS!4 会话叠加"}},{"as4-drizzle",{"AS!4 Drizzle 与重采样"}},
        {"as4-sigma",{"AS!4 Sigma 剔除叠加"}},{"rwv-wavelets",{"联动小波 · 读取 RegiStax RWV"}},
        {"registax-wavelets",{"RegiStax 六层小波参数"}},{"registax-original",{"RegiStax 6 小波与宏"}},
        {"astro-original",{"AstroSurface 局部处理与滤镜"}},{"wj-measurement-time",{"从 WinJUPOS 测量写入 FITS 时间"}}
    };
    const auto normalized=saved.simplified();
    const auto baseName=programBaseName(tool.name).toString().simplified();
    if(normalized==baseName||previous.value(tool.id).contains(normalized))return tool.name;
    for(const QString prefix:{"AS!4 ","AstroSurface ","PIPP ","ImPPG ","RegiStax ","WinJUPOS "}){
        if(normalized==prefix+baseName||normalized==prefix+tool.name)return tool.name;
    }
    return saved;
}
void Workspace::importPins(const QVariantList& pins){
    const auto view=area->viewport()->size();
    for(const auto& entry:pins){
        const auto row=entry.toMap();auto params=row.value("params").toMap();
        const auto* tool=restoreTool(row.value("id").toString(),params);
        if(!tool)continue;
        const auto label=pinLabel(*tool,row.value("label").toString());if(label.isEmpty())continue;
        const QPoint pos(std::clamp(row.value("x").toInt(),0,qMax(0,view.width()-132)),std::clamp(row.value("y").toInt(),0,qMax(0,view.height()-74)));
        auto found=std::find_if(shortcuts.begin(),shortcuts.end(),[&](auto* icon){return icon->tool.id==tool->id&&icon->title==label&&icon->preset==params;});
        if(found==shortcuts.end())pin(*tool,params,label,pos);else (*found)->move(pos);
    }
    savePins();
}
void Workspace::loadPins(){
    if(settings.contains("pins")){
        const auto list=settings.value("pins").toList();
        for(const auto& value:list){auto map=value.toMap();auto params=map["params"].toMap();if(auto* t=restoreTool(map.value("id").toString(),params)){
            QPoint pos(map["x"].toInt(),map["y"].toInt());pin(*t,params,pinLabel(*t,map["label"].toString()),pos);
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
    if(path.endsWith(".pptransits",Qt::CaseInsensitive)){solarTransitReview(path);return;}
    if(path.endsWith(".pprank",Qt::CaseInsensitive)||QFileInfo(path).fileName().compare("analysis.json",Qt::CaseInsensitive)==0){
        analysisPlot(path);return;
    }
    const QString source=QFileInfo(path).absoluteFilePath();
    for(auto* child:area->subWindowList())if(child->property("asset")==source){revealWindow(child);area->setActiveSubWindow(child);return;}
    auto* pane=new QWidget;auto* box=new QVBoxLayout(pane);box->setContentsMargins(4,4,4,4);
    pane->setProperty("documentPreview",true);
    auto* picture=new Picture;box->addWidget(picture,1);pane->setFocusProxy(picture);
    picture->setToolTip("滚轮缩放，按住左键平移，双击适应窗口");
    auto* frameNav=new QWidget;auto* nav=new QHBoxLayout(frameNav);nav->setContentsMargins(0,0,0,0);
    auto* slider=new QSlider(Qt::Horizontal);slider->setObjectName("frameSlider");slider->setAccessibleName("浏览帧");
    slider->setTracking(true);slider->setRange(1,1);nav->addWidget(slider,1);
    auto* frameNumber=new QSpinBox;frameNumber->setObjectName("frameNumber");frameNumber->setRange(1,1);
    frameNumber->setPrefix("帧 ");frameNumber->setKeyboardTracking(false);nav->addWidget(frameNumber);
    auto* playRecording=new QPushButton("播放…");playRecording->setObjectName("openRecordingPreview");nav->addWidget(playRecording);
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
    auto* drag=new AssetDragButton(pane);foot->addWidget(drag);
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
    drag->path=[window]{return window->property("asset").toString();};
    window->renameRequested=[this,window]{renameAsset(window);};
    connect(playRecording,&QPushButton::clicked,pane,[=,this]{
        const auto path=window->property("asset").toString();
        if(!path.isEmpty())showPreview(path,nullptr,{},pane,false,frameNumber->value()-1);
    });
    zoomButton("inspectStatistics","统计","查看当前图像或录像帧的线性像素统计",[=,this]{
        const auto path=window->property("asset").toString();
        if(path.isEmpty())return;
        showPreview(path,nullptr,{},pane,false,isImage(path)?-1:frameNumber->value()-1);
        if(preview)preview->showStatistics();
    });
    info->path=[window]{return window->property("asset").toString();};
    info->setObjectName("assetLabel");
    info->setToolTip("拖入兼容的素材参数或图像容器");
    window->setAttribute(Qt::WA_DeleteOnClose);window->setWidget(pane);addWorkspaceWindow(window);
    if(auto* menu=window->systemMenu()){
        auto* rename=new QAction("重命名素材…",menu);rename->setObjectName("renameAssetMenu");
        connect(rename,&QAction::triggered,window,[window]{window->renameRequested();});
        if(!menu->actions().isEmpty()){
            auto* first=menu->actions().front();menu->insertAction(first,rename);menu->insertSeparator(first);
        }else menu->addAction(rename);
    }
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
    picture->processDrop=[this,window](const ApplyDrop& request,bool submit){
        if(!request.availableIn(this))return false;
        const auto* process=dynamic_cast<const ProcessDrop*>(&request);
        const auto* parameters=dynamic_cast<const ParameterDrop*>(&request);
        if(!process&&(!parameters||!parameters->runOnAsset))return false;
        const auto& steps=process?process->steps:parameters->steps;
        const auto path=window->property("asset").toString();
        auto reason=targetProblem(*steps.front().tool,path,window);
        if(reason.isEmpty())reason=recordProblem(steps.front(),path);
        for(const auto& step:steps){
            if(!reason.isEmpty())break;
            reason=parameterProblem(*step.tool,step.values);
        }
        if(!reason.isEmpty()){statusBar()->showMessage(reason,4000);return false;}
        if(submit){
            if(process)process->run(window,process->values,process->copy);
            else parameters->runOnAsset(window);
        }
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
        const bool currentFrame=proc->property("previewFrame").toInt()==slider->value();
        if(proc->property("previewSource")!=window->property("asset") || (!currentFrame&&!slider->isSliderDown())){
            loadFrame(slider->value());return;
        }
        if(code||state!=QProcess::NormalExit){
            if(!currentFrame){loadFrame(slider->value());return;}
            info->setText("读取失败  "+QString::fromUtf8(errors).trimmed());note(info->text());return;
        }
        auto meta=QJsonDocument::fromJson(output).object();
        QImage frame(previewPath);QFile::remove(previewPath);
        if(frame.isNull()||meta.isEmpty()){info->setText("预览文件无效");return;}
        int count=meta["frames"].toInt();
        const QSize sourceSize(meta["width"].toInt(),meta["height"].toInt());
        if(!proc->property("previewNative").toBool()){
            window->setProperty("previewScale",qMin(double(frame.width())/sourceSize.width(),double(frame.height())/sourceSize.height()));
        }
        window->setProperty("loaded",currentFrame);
        window->setProperty("rasterSize",sourceSize);
        window->setProperty("channels",meta["channels"].toInt());
        window->setProperty("sourceChannels",meta["source_channels"].toInt(meta["channels"].toInt()));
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
        slider->setVisible(sequence);frameNumber->setVisible(sequence);playRecording->setVisible(sequence);
        extract->setVisible(sequence);extract->setEnabled(sequence&&currentFrame);
        ephemeris->setText(sequence?"此帧星历":"图像星历");
        ephemeris->setEnabled(currentFrame&&!utc.isEmpty());
        ephemeris->setToolTip(utc.isEmpty()?"素材没有此帧的 UTC 时间戳":"以此帧 UTC 打开星历");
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
        if(!currentFrame){loadFrame(slider->value());return;}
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
        info->setCursor(Qt::OpenHandCursor);
        window->setProperty("previewScale",0.);window->setToolTip(path);info->setText("正在读取素材…");load(requestedFrame,false);
    };
    window->history.push_back({source,window->windowTitle()});
    window->display(source,1);window->show();area->setActiveSubWindow(window);picture->setFocus();
    if(lastAsset!=window){lastAsset=window;syncAssets();}
}
static QWidget* fileField(FileParameter*& edit,const Field& field,Workspace* host){
    auto* row=new QWidget;auto* box=new QHBoxLayout(row);box->setContentsMargins(0,0,0,0);
    edit=new FileParameter(field,[host](const QString& path){return host->assetName(path);});
    QObject::connect(host,&Workspace::assetSelectionChanged,edit,&FileParameter::refreshName);
    box->addWidget(edit);auto* browse=new QPushButton("…");browse->setFixedWidth(32);box->addWidget(browse);
    browse->setToolTip("浏览文件");browse->setAccessibleName(field.label+" · 浏览文件");
    QObject::connect(browse,&QPushButton::clicked,row,[edit,row,field]{auto p=QFileDialog::getOpenFileName(row,field.label,edit->path(),field.fileFilter.isEmpty()?(field.sequenceFile?mediaFileFilter():imageFilter):field.fileFilter);if(!p.isEmpty())edit->setPath(p);});
    if(field.fileFilter.isEmpty()){
        auto* opened=new QToolButton;opened->setText("已打开");opened->setObjectName("open_"+field.key);
        opened->setAccessibleName(field.label+" · 从已打开的图像中选择");opened->setPopupMode(QToolButton::InstantPopup);
        auto* menu=new QMenu(opened);menu->setToolTipsVisible(true);opened->setMenu(menu);box->addWidget(opened);
        QObject::connect(menu,&QMenu::aboutToShow,row,[host,edit,menu,field]{
            menu->clear();
            for(const auto& path:host->assets())if(acceptsFile(field,path)){
                auto* action=menu->addAction(host->assetName(path));action->setToolTip(path);
                action->setCheckable(true);action->setChecked(edit->path()==path);
                QObject::connect(action,&QAction::triggered,edit,[edit,path]{edit->setPath(path);});
            }
            if(menu->isEmpty())menu->addAction("没有兼容的已打开素材")->setEnabled(false);
        });
    }
    return row;
}
class ProcessPane final : public QWidget {
public:
    std::function<bool(const ApplyDrop&,bool)> receive;
    ProcessPane(){setAcceptDrops(true);}
protected:
    void handleDrop(QDropEvent* event,bool submit){
        const auto* drop=ApplyDrop::from(event->mimeData());
        if(drop&&receive&&receive(*drop,submit))event->acceptProposedAction();
        else event->ignore();
    }
    void dragEnterEvent(QDragEnterEvent* e) override {handleDrop(e,false);}
    void dragMoveEvent(QDragMoveEvent* e) override {handleDrop(e,false);}
    void dropEvent(QDropEvent* e) override {handleDrop(e,true);}
    void closeEvent(QCloseEvent* e) override{
        QWidget::closeEvent(e);
        if(e->isAccepted())if(auto* toggle=findChild<QPushButton*>("previewButton"))toggle->setChecked(false);
    }
};
QMdiSubWindow* Workspace::openTool(const Tool& tool,const QVariantMap& preset,const QString& target,
                                   std::function<void(QVariantMap)> edited){
    if(tool.id=="wj-original"||tool.id=="diskgrid"||tool.id=="wj-measure"){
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
    if(tool.id=="observation-planner"||tool.id=="surface-atlas"||tool.id=="satellite-view")return openObserving(tool,preset,target);
    if(tool.command.isEmpty())return openContainer(tool,preset,target);
    auto* pane=new ProcessPane;auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(15,12,15,12);
    auto* form=new QFormLayout;
    QFormLayout* analysisForm=nullptr;
    StackScriptPanel* scriptPanel=nullptr;
    QualityReview* qualityReview=nullptr;
    QPushButton* openRanking=nullptr;
    QToolButton* analysisParameters=nullptr;
    if(tool.id=="analyze"){
        layout->addLayout(form);
        auto* options=new QHBoxLayout;layout->addLayout(options);
        analysisParameters=new QToolButton;analysisParameters->setObjectName("qualityAnalysisParameters");
        analysisParameters->setText("分析参数");
        analysisParameters->setCheckable(true);analysisParameters->setChecked(true);
        analysisParameters->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);analysisParameters->setArrowType(Qt::DownArrow);
        options->addWidget(analysisParameters);options->addStretch();
        openRanking=new QPushButton("打开已有质量记录…");options->addWidget(openRanking);

        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        auto* content=new QWidget;auto* sections=new QVBoxLayout(content);sections->setContentsMargins(0,0,0,0);
        auto* parameters=new QWidget;analysisForm=new QFormLayout(parameters);sections->addWidget(parameters);
        qualityReview=new QualityReview(preset,content);sections->addWidget(qualityReview,1);qualityReview->hide();
        scroll->setWidget(content);layout->addWidget(scroll,1);
        connect(analysisParameters,&QToolButton::toggled,parameters,[=](bool expanded){
            parameters->setVisible(expanded);analysisParameters->setArrowType(expanded?Qt::DownArrow:Qt::RightArrow);
        });
    }else if(tool.engine==Engine::Script){
        layout->addLayout(form);scriptPanel=new StackScriptPanel(pane);layout->addWidget(scriptPanel,1);
    }else if(tool.fields.size()>7){
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        auto* fields=new QWidget;fields->setLayout(form);scroll->setWidget(fields);layout->addWidget(scroll,1);
    }else layout->addLayout(form);
    auto* input=new AssetInput(tool,[this](const QString& path){return assetName(path);});
    const auto current=target.isEmpty()?selectedAsset():target;
    input->updateAssets(assets(),selectedAsset());
    if(accepts(tool,current))input->setPath(current);
    connect(this,&Workspace::assetSelectionChanged,input,&AssetInput::updateAssets);
    form->addRow(tool.id=="rgb-combine"?"R · 红色":tool.id=="lrgb"?"RGB · 彩色底图":"输入素材",input);
    auto* choose=new QHBoxLayout;
    if(tool.input!=Input::Folder){
        auto* browse=new QPushButton("选择文件…");choose->addWidget(browse);
        connect(browse,&QPushButton::clicked,pane,[=]{const auto filter=acceptsStillAndSequence(tool)?mediaFileFilter():tool.input==Input::Image?imageFilter:sequenceFilter;
            auto p=QFileDialog::getOpenFileName(pane,"选择输入",{},filter);if(!p.isEmpty())input->setPath(p,true);});
    }
    if(tool.input!=Input::Image||acceptsStillAndSequence(tool)){auto* folder=new QPushButton("选择序列目录…");choose->addWidget(folder);
        connect(folder,&QPushButton::clicked,pane,[=]{auto p=QFileDialog::getExistingDirectory(pane,"选择图像序列");if(!p.isEmpty())input->setPath(p,true);});}
    form->addRow("",choose);
    QVector<std::function<QVariant()>> getters;
    QMap<QString,std::function<void(const QVariant&)>> setters;
    QMap<QString,ParameterControl*> fieldControls;
    QList<FileParameter*> fileControls;
    for(const auto& f:tool.fields){
        QVariant val=preset.value(f.key,f.initial);
        if(f.key=="drizzle-kernel"&&preset.contains("pixfrac")&&!preset.contains(f.key))val=QString("square");
        auto* section=scriptPanel?scriptPanel->section(f.key):(analysisForm?analysisForm:form);
        if(f.file){FileParameter* edit=nullptr;auto* row=fileField(edit,f,this);edit->setPath(val.toString());section->addRow(f.label,row);getters<<[edit]{return edit->path();};
            fileControls.append(edit);
            setters.insert(f.key,[edit](const QVariant& v){edit->setPath(v.toString());});}
        else{
            auto* control=new ParameterControl(f,val,pane);section->addRow(f.label,control);
            fieldControls.insert(f.key,control);
            getters<<[control]{return control->value();};
            setters.insert(f.key,[control](const QVariant& v){control->setValue(v);});
        }
    }
    if(auto* format=fieldControls.value("sequence-output")){
        auto updateFormat=[=](const QString& path){form->setRowVisible(format,isSequence(path.trimmed()));};
        updateFormat(input->path());connect(input,&AssetInput::pathChanged,pane,updateFormat);
    }
    if(auto* mode=fieldControls.value("geometry-mode")){
        auto* view=fieldControls.value("view");
        auto* targetControl=fieldControls.value("target");
        auto update=[=]{
            const bool manual=mode->value()=="manual",features=view->value()=="叠印表面特征";
            auto body=targetControl->value().toString();
            if(body=="auto")body=observationBody(input->path());
            for(const auto* key:{"ratio","pa","latitude"})form->setRowVisible(fieldControls.value(key),manual);
            form->setRowVisible(fieldControls.value("celestial-north"),!manual);
            form->setRowVisible(fieldControls.value("fit-ring-axis"),!manual&&(body.isEmpty()||body=="Saturn"));
            form->setRowVisible(fieldControls.value("fit-jupiter-axis"),!manual&&(body.isEmpty()||body=="Jupiter"));
            for(const auto* key:{"labels","feature"})form->setRowVisible(fieldControls.value(key),features);
            for(auto* field:fileControls)if(field->objectName()=="file_solar-regions")form->setRowVisible(field->parentWidget(),features);
        };
        connect(mode,&ParameterControl::valueChanged,pane,update);
        connect(targetControl,&ParameterControl::valueChanged,pane,update);
        connect(input,&AssetInput::pathChanged,pane,update);
        connect(view,&ParameterControl::valueChanged,pane,update);update();
    }
    if(auto* automatic=fieldControls.value("reference-auto")){
        auto* fixed=fieldControls.value("reference");
        auto* section=scriptPanel?scriptPanel->section("reference"):form;
        auto updateReference=[=]{section->setRowVisible(fixed,automatic->value()!="启用");};
        connect(automatic,&ParameterControl::valueChanged,pane,updateReference);
        updateReference();
    }
    if(auto* kernel=fieldControls.value("drizzle-kernel")){
        auto* section=scriptPanel?scriptPanel->section("drizzle-kernel"):form;
        auto* scale=fieldControls.value("scale");
        kernel->setToolTip("根据入选帧的亚像素位移自动估计核宽，或手动设定。原始 Bayer 优先按感光像素分别投影 R、G、B。");
        auto updateKernel=[=]{
            const bool drizzle=!scale||scale->value()!="1";
            for(const auto* key:{"drizzle-kernel","drizzle-quality-weights","drizzle-flux-normalize"})
                section->setRowVisible(fieldControls.value(key),drizzle);
            section->setRowVisible(fieldControls.value("pixfrac"),drizzle&&kernel->value()=="square");
            section->setRowVisible(fieldControls.value("drizzle-sigma"),drizzle&&kernel->value()=="gaussian");
        };
        connect(kernel,&ParameterControl::valueChanged,pane,updateKernel);
        if(scale)connect(scale,&ParameterControl::valueChanged,pane,updateKernel);
        updateKernel();
    }
    auto values=[&tool,getters]{QVariantMap data;for(int i=0;i<getters.size();++i)data[tool.fields[i].key]=getters[i]();return data;};
    if (auto* control = fieldControls.value("edge-aps")) {
        control->setToolTip("为靠近画面边缘且有足够纹理的区域补点。也可手工放置跨边方框。");
    }
    if (auto* control = fieldControls.value("ap-brightness"))
        control->setToolTip("参考图中 AP 方框的平均线性亮度下限。0–1 对应从黑到满刻度。");
    if (auto* control = fieldControls.value("ap-contrast"))
        control->setToolTip("参考图中 AP 方框内亮度的标准差下限。调高可减少缺少纹理的对齐点。");
    if (auto* control = fieldControls.value("ap-center-brightness"))
        control->setToolTip("参考图中 AP 中心 3×3 邻域的平均线性亮度下限。调低可保留暗环或卫星，设为 0 可关闭。手工对齐点始终按列表使用。");
    if (auto* control = fieldControls.value("expand")) {
        control->setToolTip("保留稳像后各帧在原画幅外的有效像素。多通道分开叠加再合成时，使用原尺寸可统一画幅。");
    }
    auto setParameters=[setters](const QVariantMap& params){
        for(auto it=params.cbegin();it!=params.cend();++it){
            const auto setter=setters.constFind(it.key());if(setter!=setters.cend())setter.value()(it.value());
        }
    };
    if(auto* outputFormat=fieldControls.value("stack-output")){
        auto* useUtc=new QPushButton(pane);
        useUtc->setObjectName("stackUtcHint");
        useUtc->setToolTip("使用浮点 FITS 保留有效的拍摄中点，方便随后自转校正。没有 UTC 的素材不会被补写时间。");
        form->addRow("",useUtc);
        auto timed=std::make_shared<bool>(false);
        auto updateHint=[=]{
            const bool fits=outputFormat->value()=="浮点 FITS（含可用 UTC）";
            form->setRowVisible(useUtc,*timed);
            useUtc->setText(fits?"检测到 UTC · FITS 将保存拍摄中点":"检测到 UTC · 改用 FITS 保留拍摄中点");
            useUtc->setEnabled(!fits);
        };
        auto inspectTime=[=](const QString& path){
            *timed=false;
            const auto info=QFileInfo(path);const auto suffix=info.suffix().toLower();
            if(isSequence(path)&&(suffix=="ser"||suffix=="smslist"||info.isDir()))try{
                const sms::SerReader reader(path.toStdWString(),nullptr,sms::SequenceMetadata::Preview);
                if(reader.info.frames){
                    if(reader.info.hasTimestamps)*timed=reader.timestamp(reader.info.frames/2)>0;
                    else *timed=sms::readObservation(reader.imagePath(0)).ticks>0;
                }
            }catch(const std::exception&){}
            updateHint();
        };
        connect(input,&AssetInput::pathChanged,pane,inspectTime);
        connect(outputFormat,&ParameterControl::valueChanged,pane,updateHint);
        connect(useUtc,&QPushButton::clicked,pane,[=]{outputFormat->setValue("浮点 FITS（含可用 UTC）");});
        inspectTime(input->path());
    }
    if(scriptPanel){
        scriptPanel->loadPreset=setParameters;
        auto* selection=fieldControls.value("selection");
        auto* ranking=pane->findChild<FileParameter*>("file_ranking");
        auto* top=fieldControls.value("top");
        auto* percent=fieldControls.value("percent");
        auto* selectionHint=new QLabel;
        selectionHint->setObjectName("stackSelectionHint");
        selectionHint->setWordWrap(true);
        scriptPanel->section("percent")->addRow(selectionHint);
        auto updateStages=[=]{
            const bool global=selection->value()=="全局排名选帧";
            auto* rankingRow=ranking->parentWidget();rankingRow->setEnabled(global);
            const bool fixedCount=global&&top->value().toInt()>0;
            top->setEnabled(global);
            percent->setEnabled(!fixedCount);
            selectionHint->setText(!global?
                "比例应用于每个 AP 点。全图处理帧数是各点入选帧与全局兜底帧去重后的合计。":
                fixedCount?"正按指定帧数全局筛选。将指定帧数设为 0 后，才会使用保留比例。":
                "先按全局质量排名保留指定比例的有效帧。后面的配准与叠加只用已入选的录像片段。");
            const bool useRange=!global||ranking->path().isEmpty();
            for(const auto* key:{"first","last","step"}){
                fieldControls.value(QString::fromLatin1(key))->setEnabled(useRange);
            }
            rankingRow->setToolTip("使用已有记录时，选帧范围取自该记录");
        };
        connect(selection,&ParameterControl::valueChanged,pane,updateStages);
        connect(top,&ParameterControl::valueChanged,pane,updateStages);
        connect(ranking,&FileParameter::pathChanged,pane,updateStages);updateStages();
        connect(scriptPanel->analyze,&QPushButton::clicked,pane,[=,this]{
            auto* analysis=openTool(*findTool("analyze"),scriptAnalysisParameters(values()),input->path());
            analysis->findChild<QPushButton*>("run")->click();
        });
    }
    auto* state=new QLabel("就绪");state->setTextFormat(Qt::PlainText);state->setWordWrap(true);state->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if(tool.id=="extract-channel"){
        auto* channels=fieldControls.value("channel");auto* shortcuts=new QHBoxLayout;
        for(const auto& [label,selection]:{std::pair{QString("仅 RGB"),QString("红,绿,蓝")},
                                           std::pair{QString("全选 LRGB"),QString("红,绿,蓝,亮度")}}){
            auto* button=new QPushButton(label);shortcuts->addWidget(button);
            connect(button,&QPushButton::clicked,pane,[channels,selection]{channels->setValue(selection);});
        }
        shortcuts->addStretch();form->addRow("",shortcuts);
    }
    if(tool.id=="rgb-combine"||tool.id=="lrgb"){
        const bool split=tool.id=="rgb-combine";
        auto* loadGroup=new QPushButton(split?"载入同组 LRGB":"载入同组 L");loadGroup->setObjectName("loadChannelGroup");
        loadGroup->setToolTip("按拍摄组与处理版本匹配同目录和已打开的素材；如有多个候选会列出供选择。");
        choose->addWidget(loadGroup);
        connect(loadGroup,&QPushButton::clicked,pane,[=,this]{
            const auto selected=input->path().isEmpty()?selectedAsset():input->path();
            const QFileInfo origin(selected);
            auto anchor=channelIdentity(selected);
            if(!split&&anchor.group.isEmpty()&&origin.isFile())
                anchor.group=origin.dir().absoluteFilePath(origin.completeBaseName()).toCaseFolded();
            if(anchor.group.isEmpty()){state->setText("请先选择一个带 L/R/G/B 后缀或含通道来源记录的素材");return;}
            auto candidates=assets();
            for(const auto& name:origin.dir().entryList(QDir::Files)){
                const auto path=origin.dir().absoluteFilePath(name);
                if(isImage(path)||isSequence(path))candidates<<path;
            }
            candidates.removeDuplicates();
            QMap<QString,QStringList> matches;
            const auto* anchorWindow=assetWindow(selected);
            const auto size=anchorWindow?anchorWindow->property("rasterSize").toSize():QSize();
            for(const auto& path:candidates){
                if(!(isSequence(selected)?isSequence(path):isImage(path)))continue;
                const auto id=channelIdentity(path);
                if(id.letter.size()!=1||id.group!=anchor.group||id.version!=anchor.version)continue;
                const auto* other=assetWindow(path);
                const auto otherSize=other?other->property("rasterSize").toSize():QSize();
                if(size.isValid()&&otherSize.isValid()&&otherSize!=size)continue;
                matches[id.letter]<<path;
            }
            bool cancelled=false;
            auto match=[&](const QString& letter)->QString {
                if(anchor.letter==letter)return selected;
                const auto choices=matches.value(letter);
                if(choices.size()<2)return choices.value(0);
                QStringList readable;
                for(const auto& choice:choices)readable<<assetName(choice)+" · "+QDir::toNativeSeparators(QFileInfo(choice).absolutePath());
                bool ok=false;
                const auto choice=QInputDialog::getItem(pane,"选择同组 "+letter+" 通道",
                    "有多个同组、同参数的候选。请选择要使用的结果：",readable,0,false,&ok);
                if(!ok){cancelled=true;return {};}
                return choices.value(readable.indexOf(choice));
            };
            if(split){
                if((anchor.letter!="R"&&matches.value("R").isEmpty())||
                   (anchor.letter!="G"&&matches.value("G").isEmpty())||
                   (anchor.letter!="B"&&matches.value("B").isEmpty())){
                    state->setText("同组同版本 R/G/B 不齐，或画幅不一致。可打开其余通道，或手动拖入对应输入框");return;
                }
                const auto red=match("R"),green=match("G"),blue=match("B"),luma=match("L");
                if(cancelled)return;
                input->setPath(red,true);setParameters({{"green",green},{"blue",blue},{"luma",luma}});
                state->setText((luma.isEmpty()?"已载入 R、G、B · ":"已载入 R、G、B、L · ")+anchor.label);
            }else{
                const auto luma=match("L");if(cancelled)return;
                if(luma.isEmpty()){state->setText("找不到同组同版本 L，可将亮度素材拖入 L 输入框");return;}
                setParameters({{"luma",luma}});state->setText("已载入同组 L");
            }
        });
        if(split){
            auto* luma=pane->findChild<FileParameter*>("file_luma");
            auto showLumaOptions=[=]{
                for(const auto* key:{"blend","luma-gain","luma-registration"})form->setRowVisible(fieldControls.value(key),!luma->path().isEmpty());
            };
            connect(luma,&FileParameter::pathChanged,pane,showLumaOptions);showLumaOptions();
        }
    }
    if(tool.id=="satellite-offset"||tool.id=="panel-clone"||tool.id=="intensity-profile"){
        const bool clone=tool.id=="panel-clone",profile=tool.id=="intensity-profile";
        auto* pick=new QPushButton("在预览上取两点…");pick->setObjectName("pickTwoPoints");choose->addWidget(pick);
        connect(pick,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->path();if(!accepts(tool,source)){state->setText("请选择待处理素材");return;}
            showPreview(source,nullptr,{},pick,false,frameForPreview(source));auto points=std::make_shared<QVector<QPoint>>();
            state->setText(clone?"依次点击取样中心和修补目标。":profile?"依次点击剖面的起点和终点。":"依次点击参考点和卫星中心。");
            preview->editPoints(pick,{},[=,this](QPoint pt,Qt::MouseButton button){
                if(input->path()!=source){state->setText("输入已改变，请重新取点。");return;}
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
            const auto source=input->path();if(!accepts(tool,source)){state->setText("请先选择图像或录像");return;}
            showPreview(source,findTool("panel-spectrum"),{},pick,false,frameForPreview(source));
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
            const auto source=input->path();if(!accepts(tool,source)){state->setText("请先选择需要裁切的素材");return;}
            showPreview(source,nullptr,{},pane,false,frameForPreview(source));preview->showStatistics();state->setText("在原图预览中按住 Shift 拖选，再将选区坐标带入此窗口。");
        });
    }
    if(auto* points=pane->findChild<FileParameter*>("file_aps")){
        auto* edit=new QPushButton("在预览上选对齐点…");edit->setObjectName("editAlignmentPoints");choose->addWidget(edit);
        connect(edit,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->path();if(!accepts(*findTool("stack"),source)){state->setText("请选择录像或图像序列");return;}
            editSamplePoints(source,values()["ap-size"].toInt(),points,false,fieldControls.value("edge-aps"));
        });
    }
    if(auto* threshold=fieldControls.value("ap-center-brightness");
       threshold&&(tool.command=="stack"||tool.engine==Engine::Script)){
        auto* points=pane->findChild<FileParameter*>("file_aps");
        Q_ASSERT(points);
        auto* section=scriptPanel?scriptPanel->section("ap-size"):form;
        auto* button=new QPushButton("预览与编辑 AP");
        button->setObjectName("previewAutomaticAp");
        int row=0;QFormLayout::ItemRole role;
        section->getWidgetPosition(threshold,&row,&role);
        section->insertRow(row+1,QString(),button);
        auto update=[=,this,&tool](bool open){
            if(!open&&(!preview||!preview->followsAlignment(pane)))return;
            if(!button->isEnabled()){
                if(preview&&preview->followsAlignment(pane))preview->close();
                return;
            }
            if(preparePreview(pane,!open))preview->requestAlignmentPoints(input->path(),{&tool,values()},pane,
                [this,points](const QVector<QRect>* boxes){return storeAlignmentPoints(points,boxes);});
        };
        connect(button,&QPushButton::clicked,pane,[update]{update(true);});
        auto refresh=[update]{update(false);};
        connect(input,&AssetInput::pathChanged,pane,refresh);
        for(auto* control:fieldControls)connect(control,&ParameterControl::valueChanged,pane,refresh);
        for(auto* control:fileControls)connect(control,&FileParameter::pathChanged,pane,refresh);
        if(auto* session=pane->findChild<FileParameter*>("file_session")){
            auto availability=[=]{
                const bool automatic=session->path().isEmpty();
                button->setEnabled(automatic);
                button->setToolTip(automatic?QString():QString("清空已有会话后可预览自动打点。"));
                refresh();
            };
            connect(session,&FileParameter::pathChanged,pane,availability);availability();
        }
    }
    if(auto* samples=pane->findChild<FileParameter*>("file_samples")){
        auto* edit=new QPushButton("在预览上选背景…");edit->setObjectName("editBackgroundSamples");choose->addWidget(edit);
        connect(edit,&QPushButton::clicked,pane,[=,this]{
            const auto source=input->path();
            if(!accepts(tool,source)){state->setText("请先选择需要校正背景的素材");return;}
            editSamplePoints(source,16,samples,true);
        });
    }
    if(tool.id=="drift-pair"){
        for(int i=1;i<=2;++i){
            auto* button=new QPushButton(i==1?"预览测量早图盘面":"预览测量晚图盘面");form->addRow("",button);
            connect(button,&QPushButton::clicked,pane,[=,this]{
                fieldControls.value("projection")->setValue("原始盘面");
                measureDisk(pane,input,state,QString("d%1-").arg(i));
            });
        }
    }
    if(pane->findChild<QDoubleSpinBox*>("value_cx")&&
       pane->findChild<QDoubleSpinBox*>("value_ratio")){
        if(tool.id=="disk-atlas"){
            auto* ephem=new QPushButton("生成星历时间表…");form->addRow("",ephem);
            connect(ephem,&QPushButton::clicked,pane,[=,this]{openTool(ephemerisTableTool(),{},input->path());});
        }
        auto* measure=new QPushButton("预览三点测量");measure->setObjectName("measureDisk");form->addRow("",measure);
        connect(measure,&QPushButton::clicked,pane,[=,this]{measureDisk(pane,input,state);});
        auto* load=new QPushButton("载入盘面测量…");load->setObjectName("loadDiskMeasurement");choose->addWidget(load);
        connect(load,&QPushButton::clicked,pane,[pane,state,mode=fieldControls.value("geometry-mode")]{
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
            if(mode)mode->setValue("manual");
            for(auto i=values.begin();i!=values.end();++i)pane->findChild<QDoubleSpinBox*>("value_"+i.key())->setValue(i.value());
            state->setText("已载入盘面测量  "+QFileInfo(path).fileName());
        });
    }
    state->setObjectName("processState");
    layout->addWidget(state);if(tool.fields.size()<=7&&!qualityReview)layout->addStretch();
    auto* applyRow=new QHBoxLayout;layout->addLayout(applyRow);
    auto* handle=new ProcessHandle(pane);handle->setIcon(glyph(tool));applyRow->addWidget(handle);
    auto* copy=new QCheckBox("生成副本");copy->setObjectName("createCopy");
    copy->setChecked(preset.value("createCopy",true).toBool());
    const bool fileOnly=tool.id=="animate"||tool.id=="as3"||tool.id=="segment-plan";
    copy->setToolTip(fileOnly?"勾选时另开导出结果窗口；取消时在本处理窗口查看输出目录":
                             "勾选时打开新的结果窗口；取消时在目标窗口继续处理，磁盘原图保留");
    if(qualityReview)copy->setToolTip("用于择优帧导出。质量分析会单独显示参考图，录像窗口继续保留原素材。");
    applyRow->addStretch();applyRow->addWidget(copy);
    auto* actions=new QHBoxLayout;layout->addLayout(actions);auto* save=new QPushButton("保存为桌面图标…");auto* run=new QPushButton("运行");auto* stop=new QPushButton("停止");
    run->setObjectName("run");stop->setEnabled(false);actions->addWidget(save);actions->addStretch();actions->addWidget(stop);actions->addWidget(run);
    if(scriptPanel)run->setText("开始叠加");
    if(qualityReview)run->setText("分析帧质量");
    QPushButton* join=nullptr;
    join=new QPushButton("预览");join->setObjectName("previewButton");actions->insertWidget(2,join);
    bindPreviewButton(join,tool,input,values);
    QPushButton* qualityExport=nullptr;
    if(qualityReview){
        qualityExport=new QPushButton("导出择优帧");qualityExport->setObjectName("qualityExport");
        actions->addWidget(qualityExport);
    }
    auto updateQualityActions=[=]{
        if(!qualityReview)return;
        const bool hasRanking=qualityReview->matchesSource(input->path());
        const bool canExport=hasRanking&&run->isEnabled();
        qualityExport->setEnabled(canExport);copy->setEnabled(canExport);
        run->setText(hasRanking?"重新分析":"分析帧质量");
        handle->setToolTip(hasRanking?"拖到原录像可导出择优帧，拖到叠加脚本或程序容器可复用排名":
                                     "拖到录像或序列可分析帧质量，拖到程序容器可加入分析步骤");
        if(!qualityReview->source().isEmpty()){
            qualityReview->setVisible(hasRanking);
            if(!hasRanking)analysisParameters->setChecked(true);
        }
    };
    if(qualityReview){
        connect(input,&AssetInput::pathChanged,pane,updateQualityActions);
        updateQualityActions();
    }
    auto changed=[=,this,&tool]{
        if(edited){auto p=values();p["createCopy"]=copy->isChecked();edited(p);}
        if(join&&join->isChecked())updatePreviewStep(join,values());
    };
    for(auto* control:fieldControls)connect(control,&ParameterControl::valueChanged,pane,changed);
    for(auto* edit:fileControls)connect(edit,&FileParameter::pathChanged,pane,changed);
    connect(copy,&QCheckBox::toggled,pane,changed);
    connect(input,&AssetInput::pathChanged,pane,[=,this,&tool]{
        if (!join->isChecked() || previewSteps.isEmpty() || !preview) return;
        if ((previewSteps.front().input == input || tool.id == "rgb-combine") &&
            preview->property("source") != input->path()) {
            refreshJointPreview();
        }
    });
    auto* window=openSubWindow(pane,tool.name,qualityReview?QSize(635,490):
        QSize(tool.fields.size()>7?540:480,qBound(276,234+int(tool.fields.size())*36,600)));
    auto loadRanking=[=](const QString& path){
        window->setProperty("loaded",false);window->setProperty("rankingReport",QFileInfo(path).absoluteFilePath());
        window->setProperty("rankingFile",QVariant());
        qualityReview->load(path);updateQualityActions();
    };
    if(qualityReview){
        qualityReview->preview=[this,qualityReview](const QualityRanking& ranking,int frame){
            showPreview(ranking.source,nullptr,{{"source-stamp",QString::number(ranking.stamp)}},qualityReview,false,frame);
        };
        qualityReview->ready=[=,this](const QString& path,const QualityRanking& ranking){
            recordSources.insert(path,ranking.source);recordSources.insert(ranking.path,ranking.source);
            window->setProperty("rankingReport",path);window->setProperty("rankingFile",ranking.path);window->setProperty("loaded",true);
            if(accepts(tool,ranking.source))input->setPath(ranking.source);
            analysisParameters->setChecked(false);updateQualityActions();
        };
        const auto path=preset.value("ranking").toString();
        if(!path.isEmpty())loadRanking(path);
        connect(openRanking,&QPushButton::clicked,pane,[=]{
            const auto path=QFileDialog::getOpenFileName(pane,"打开质量分析记录",{},"质量排名 (*.pprank *.json)");
            if(!path.isEmpty())loadRanking(path);
        });
    }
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
            const bool follow=preview&&preview->follows(pane);
            const bool followAlignment=follow&&preview->followsAlignment(pane);
            const auto geometry=window->geometry();
            auto* replacement=openTool(*next,params,input->path());replacement->setProperty("modeParameters",saved);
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
                if(auto* button=replacement->findChild<QPushButton*>(followAlignment?"previewAutomaticAp":"previewButton");button&&button->isEnabled())button->click();
                else preview->close();
            }
        });
    }
    if(!edited)new FormState(window,tool.id,[values,copy,qualityReview]{
        auto p=values();p["createCopy"]=copy->isChecked();
        if(qualityReview)p.insert(qualityReview->exportParameters());
        return p;
    });
    connect(save,&QPushButton::clicked,pane,[this,&tool,pane,values,copy]{bool ok=false;auto title=QInputDialog::getText(pane,"保存处理实例","图标名称",QLineEdit::Normal,tool.name,&ok);
        if(ok&&!title.trimmed().isEmpty()){
            auto preset=values();preset["createCopy"]=copy->isChecked();pin(tool,preset,title.trimmed());
        }});
    auto* proc=worker(pane);
    auto* jobProgress=new ProgressPanel(pane);
    layout->insertWidget(layout->indexOf(state)+1,jobProgress);
    auto progressStream=std::make_shared<ProgressStream>();
    ProgressStream::enable(*proc);
    auto* scriptRunner=scriptPanel?new ContainerRun(pane):nullptr;
    if(scriptRunner){
        scriptRunner->setProgressPanel(jobProgress);
        scriptRunner->progress=[=,this](const QString& text){state->setText(text);note(text);};
        scriptRunner->publish=[this,window](const JobTarget& target,const Tool& step,const QString& output,const QByteArray& bytes,bool makeCopy){
            addResult(step,output,bytes,target.window,target.path,makeCopy);
            const auto result=productPaths(step,output,bytes).value(0);
            window->setProperty("stackSummary",stackFramesSummary(result,window->property("globallyRanked").toBool())+drizzleSummary(result));
        };
        scriptRunner->finished=[=](int,int errors,bool cancelled){
            window->setProperty("completed",!errors&&!cancelled);stop->setEnabled(false);
            run->setEnabled(true);handle->setEnabled(true);scriptPanel->setEnabled(true);
            if(cancelled)state->setText("已停止。");
            else if(!errors)state->setText("叠加完成。"+window->property("stackSummary").toString());
        };
        connect(stop,&QPushButton::clicked,scriptRunner,&ContainerRun::cancel);
    }
    if(modes)connect(proc,&QProcess::stateChanged,modes,[modes](QProcess::ProcessState state){modes->setEnabled(state==QProcess::NotRunning);});
    auto* folderResult=fileOnly?new QPushButton("打开输出目录",pane):nullptr;
    if(folderResult){
        layout->insertWidget(layout->indexOf(state)+1,folderResult);folderResult->hide();
        connect(folderResult,&QPushButton::clicked,pane,[proc]{QDesktopServices::openUrl(QUrl::fromLocalFile(proc->property("job").toString()));});
    }
    struct RunDestination { const Tool* tool=nullptr; QPointer<QMdiSubWindow> window; QString input; bool copy=true; };
    auto destination=std::make_shared<RunDestination>();
    connect(stop,&QPushButton::clicked,pane,[proc]{proc->setProperty("cancelled",true);proc->kill();});
    connect(proc,&QProcess::started,pane,[proc]{if(proc->property("cancelled").toBool())proc->kill();});
    auto readProgress=[=](bool end){progressStream->append(proc->readAllStandardError(),
        [=](const JobProgress& event){jobProgress->updateProgress(event);},end);};
    connect(proc,&QProcess::readyReadStandardError,pane,[=]{readProgress(false);});
    auto execute=[=,this](const Tool& jobTool,QMdiSubWindow* targetWindow,const QVariantMap& params,bool createCopy,QString source={}){
        if(!run->isEnabled()||proc->state()!=QProcess::NotRunning)return;
        const QString selected=targetWindow?targetWindow->property("asset").toString():
            (source.isEmpty()?input->path():source);
        const QString path=selected.isEmpty()?QString():QFileInfo(selected).absoluteFilePath();
        if(!targetWindow)for(auto* w:area->subWindowList()){
            if(!path.isEmpty()&&QFileInfo(w->property("asset").toString())==QFileInfo(path)){targetWindow=w;break;}
        }
        auto reason=targetProblem(jobTool,path,targetWindow);
        if(reason.isEmpty())reason=recordProblem({&jobTool,params},path);
        if(!reason.isEmpty()){state->setText(reason);return;}
        if(input->path()!=path)input->setPath(path,input->hasHeldPath());
        if(scriptRunner){
            const auto error=parameterProblem(jobTool,params);if(!error.isEmpty()){state->setText(error);return;}
            window->setProperty("globallyRanked",params.value("selection")=="全局排名选帧");
            window->setProperty("stackSummary",QVariant());
            window->setProperty("completed",false);run->setEnabled(false);handle->setEnabled(false);
            stop->setEnabled(true);scriptPanel->setEnabled(false);
            scriptRunner->start({{path,targetWindow}},{{&jobTool,params,createCopy}},createCopy,resultsDir);return;
        }
        QString job,output;const auto error=prepareJob(jobTool,path,params,createCopy,resultsDir,job,output);
        if(!error.isEmpty()){state->setText(error);return;}
        auto args=argumentsFor(jobTool,path,output,params);
        proc->setProperty("output",output);proc->setProperty("job",job);proc->setProperty("cancelled",false);
        *destination={&jobTool,targetWindow,path,createCopy};
        if(folderResult)folderResult->hide();
        run->setEnabled(false);handle->setEnabled(false);stop->setEnabled(true);window->setProperty("completed",false);state->setText("正在处理…");
        progressStream->clear();
        jobProgress->start();
        if(qualityReview){openRanking->setEnabled(false);updateQualityActions();}
        proc->setWorkingDirectory(job);proc->start(executable(engineName(jobTool.engine)),args);note(jobTool.name+"  ·  "+QFileInfo(path).fileName());
    };
    connect(run,&QPushButton::clicked,pane,[=,&tool]{execute(tool,nullptr,values(),qualityReview||copy->isChecked());});
    if(qualityReview)connect(qualityExport,&QPushButton::clicked,pane,[=]{
        if(qualityReview->matchesSource(input->path()))
            execute(*findTool("ranked-export"),nullptr,qualityReview->exportParameters(),copy->isChecked(),qualityReview->source());
    });
    handle->snapshot=[=,&tool]()->ApplyDrop*{
        if(qualityReview&&qualityReview->matchesSource(input->path())){
            const auto params=qualityReview->exportParameters();
            auto* result=new ParameterDrop(handle,{"analyze","ranked-export","script-as4"},params,qualityReview->source());
            const auto* exporter=findTool("ranked-export");
            const bool makeCopy=copy->isChecked();
            result->steps.push_back({exporter,params,makeCopy});
            result->runOnAsset=[execute,exporter,params,makeCopy](QMdiSubWindow* target){execute(*exporter,target,params,makeCopy);};
            return result;
        }
        auto* request=new ProcessDrop(tool,handle,values(),qualityReview||copy->isChecked());
        request->run=[execute,&tool](QMdiSubWindow* target,const QVariantMap& params,bool copy){execute(tool,target,params,copy);};
        return request;
    };
    pane->receive=[=,this,&tool](const ApplyDrop& drop,bool submit){
        if(!run->isEnabled()||!drop.availableIn(this))return false;
        if(const auto* batch=dynamic_cast<const ImageBatchDrop*>(&drop)){
            return batch->apply({{&tool,values(),copy->isChecked()}},copy->isChecked(),submit);
        }
        const auto* result=dynamic_cast<const ParameterDrop*>(&drop);
        if(!result||result->handle==handle||!result->tools.contains(tool.id))return false;
        if(!result->input.isEmpty()&&!accepts(tool,result->input))return false;
        for(const auto& field:tool.fields){
            if(field.file&&result->values.contains(field.key)&&!QFileInfo(result->values[field.key].toString()).isFile())return false;
        }
        if(submit){
            if(!result->input.isEmpty())input->setPath(result->input);
            if(scriptPanel&&result->values.contains("ranking"))setParameters({{"selection","全局排名选帧"}});
            setParameters(result->values);
            if(qualityReview&&result->values.contains("ranking")){
                loadRanking(result->values.value("ranking").toString());
                qualityReview->setExportParameters(result->values);
            }
            state->setText("已载入拖入的参数，可以运行。");
        }
        return true;
    };
    connect(proc,&QProcess::errorOccurred,pane,[=,this](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart){state->setText(proc->errorString());run->setEnabled(true);handle->setEnabled(true);stop->setEnabled(false);
            jobProgress->finish(false);
            if(qualityReview){openRanking->setEnabled(true);updateQualityActions();}
            note(state->text());}
    });
    connect(proc,&QProcess::finished,pane,[=,this](int code,QProcess::ExitStatus result){
        readProgress(true);
        const bool stopped=proc->property("cancelled").toBool();
        jobProgress->finish(!stopped&&!code&&result==QProcess::NormalExit,stopped);
        const auto& jobTool=*destination->tool;
        run->setEnabled(true);handle->setEnabled(true);stop->setEnabled(false);const auto bytes=proc->readAllStandardOutput();
        if(qualityReview){openRanking->setEnabled(true);updateQualityActions();}
        const QString job=proc->property("job").toString();
        if(proc->property("cancelled").toBool()){state->setText("已停止。");state->setToolTip(job);note(jobTool.name+" 已停止");return;}
        if(code||result!=QProcess::NormalExit){
            const auto detail=progressStream->lastMessage();
            state->setText(detail.isEmpty()?QString("处理引擎异常退出"):"处理失败  "+detail);note(state->text());return;
        }
        const auto output=proc->property("output").toString();
        addResult(jobTool,output,bytes,destination->window,destination->input,destination->copy,!qualityReview);
        if(qualityReview&&jobTool.id=="analyze"){
            loadRanking(QDir(output).filePath("analysis.json"));
            area->setActiveSubWindow(window);
        }
        if(qualityReview&&jobTool.id=="ranked-export")input->setPath(destination->input);
        if(folderResult&&!destination->copy)folderResult->show();
        QStringList names;for(const auto& path:productPaths(jobTool,output,bytes))if(!path.isEmpty())names<<QFileInfo(path).fileName();
        QString message="完成";if(!names.isEmpty())message+=" · "+names.join("、");
        if(jobTool.command=="stack"){
            const auto products=productPaths(jobTool,output,bytes);
            if(products.size()==1)message+=stackFramesSummary(products.front())+drizzleSummary(products.front());
        }
        if(jobTool.id=="derotate-windows"){
            const auto report=QJsonDocument::fromJson(bytes).object();
            message+=QString(" · %1 张定标，%2 张叠加").arg(report["source_frames"].toInt()).arg(report["frames"].toInt());
        }
        if((jobTool.id=="diskgrid"||jobTool.id=="disk-calibration")&&!isSequence(output)){
            const auto m=QJsonDocument::fromJson(bytes).object()["geometry"].toObject();
            message+=QString("\n圆心 (%1, %2)  ·  赤道半径 %3 px").arg(m["cx"].toDouble(),0,'f',1).arg(m["cy"].toDouble(),0,'f',1).arg(m["equatorial_radius_px"].toDouble(),0,'f',1);
        }
        state->setText(message);state->setToolTip(job);note(jobTool.name+" · "+message);window->setProperty("completed",true);
    });
    return window;
}

void Workspace::updateHistoryActions(){
    auto* doc=dynamic_cast<AssetWindow*>(lastAsset.data());
    renameImage->setEnabled(doc);
    undoImage->setEnabled(doc && doc->revision>0);
    redoImage->setEnabled(doc && doc->revision+1<doc->history.size());
    historyMenu->setEnabled(doc && !doc->history.isEmpty());
}
void Workspace::renameAsset(QMdiSubWindow* target){
    auto* doc=dynamic_cast<AssetWindow*>(target);if(!doc)return;
    QPointer<AssetWindow> safe(doc);bool accepted=false;
    const auto name=QInputDialog::getText(this,"重命名素材窗口","窗口名称",QLineEdit::Normal,doc->windowTitle(),&accepted).trimmed();
    if(!safe||!accepted||name.isEmpty())return;
    safe->setProperty("assetAlias",name);safe->setWindowTitle(name);syncAssets();
}
void Workspace::showRevision(QMdiSubWindow* target,int index){
    auto* doc=dynamic_cast<AssetWindow*>(target);
    if(!doc||index<0||index>=doc->history.size()||index==doc->revision)return;
    const auto next=doc->history.at(index);
    if(!QFileInfo::exists(next.path)){note("历史版本文件已移动或删除  "+next.path);return;}
    if(auto* frame=doc->findChild<QSpinBox*>("frameNumber"))doc->history[doc->revision].frame=frame->value();
    doc->revision=index;doc->display(next.path,next.frame);doc->setWindowTitle(doc->property("assetAlias").isValid()?doc->property("assetAlias").toString():next.title);
    area->setActiveSubWindow(doc);lastAsset=doc;syncAssets();
}
void Workspace::addResult(const Tool& tool,const QString& output,const QByteArray& bytes,
                          QMdiSubWindow* target,const QString& input,bool copy,bool openAnalysis){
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
    const auto paths=productPaths(tool,output,bytes);
    for(const auto& path:paths)present(path);
    if(tool.engine==Engine::Stack&&tool.command=="stack"&&paths.size()>1)showStackResults(paths);
    if(tool.id=="analyze"&&openAnalysis)analysisPlot(QDir(output).filePath("analysis.json"));
    if(tool.id=="segment-plan"&&copy)segmentTable(output);
    if(tool.id=="solar-transit-search")solarTransitReview(output);
    if(tool.id=="disk-calibration"&&QFileInfo::exists(output+".geometry.json"))showMeasurementTable(output+".geometry.json");
    auto data=QJsonDocument::fromJson(bytes).object();
    if(tool.id=="disk-atlas")note(QString("地图覆盖 %1% · 覆盖图  %2").arg(100*data["covered_fraction"].toDouble(),0,'f',1).arg(data["coverage"].toString()));
    if(tool.id=="animate"||tool.id=="as3"||(tool.id=="segment-export"&&data["segments"].toInt()>1)){
        if(!copy)return;
        const QString path=tool.id=="as3"?QFileInfo(output).absolutePath():(tool.id=="segment-export"?data["directory"]:data["output"]).toString();
        auto* pane=new QWidget;auto* box=new QVBoxLayout(pane);auto* label=new QLabel(path);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);box->addWidget(label);
        auto* go=new QPushButton("打开输出目录");box->addWidget(go);connect(go,&QPushButton::clicked,pane,[path]{QDesktopServices::openUrl(QUrl::fromLocalFile(path));});
        if(tool.id=="segment-export"){
            auto* batch=new QPushButton("将分段加入图像容器");batch->setObjectName("segmentsToContainer");box->addWidget(batch);
            const auto files=exportedSegments(output,bytes);batch->setEnabled(!files.isEmpty());
            connect(batch,&QPushButton::clicked,pane,[this,files]{openSegmentContainer(files);});
        }
        openSubWindow(pane,tool.name+" · 结果",{400,145});
    }
}
void Workspace::openSegmentContainer(const QStringList& files){
    if(files.isEmpty())return;
    QVariantList items;for(const auto& file:files)items<<QVariantMap{{"path",file},{"label",QFileInfo(file).fileName()}};
    openTool(*findTool("image-container"),{{"images",items}});
}
namespace {
QJsonObject stackReport(const QString& path){
    const QFileInfo file(path);
    QFile report(file.dir().filePath(file.completeBaseName()+".json"));
    return report.open(QIODevice::ReadOnly)&&report.size()<1024*1024?QJsonDocument::fromJson(report.readAll()).object():QJsonObject{};
}
QString stackFramesSummary(const QString& result,bool globallyRanked){
    if(result.isEmpty())return {};
    const auto report=stackReport(result);
    const int count=report["frames"].toInt(),input=report["evaluated_frames"].toInt();
    if(count<=0||input<=0)return {};
    const auto inputLabel=globallyRanked?"全局择优后进入叠加 %1 帧":"候选帧 %1 帧";
    const auto pickedLabel=report["alignment_points"].toInt()>0?"每点选 %1 帧":"入选 %1 帧";
    return "\n"+QString(inputLabel).arg(input)+" · "+QString(pickedLabel).arg(count)+
        QString(" · 全图处理 %1 帧").arg(report["contributing_frames"].toInt());
}
QString drizzleSummary(const QString& result){
    if(result.isEmpty())return {};
    const auto drizzle=stackReport(result)["drizzle"].toObject();
    if(drizzle.isEmpty())return {};
    return QString("\n%1 = %2%3 · 相位权重 CV %4")
        .arg(drizzle["kernel"]=="gaussian"?"高斯 σ":"方形 pixfrac")
        .arg(drizzle["parameter"].toDouble(),0,'f',2)
        .arg(drizzle["raw_bayer"].toBool()?" · 原始 Bayer":"")
        .arg(drizzle["phase_weight_cv"].toDouble(),0,'f',2);
}
QString resultTime(const QString& path,const QJsonObject& report){
    const auto utc=report["utc_midpoint"].toString();
    if(utc.isEmpty())return "无逐帧 UTC";
    auto basis=report["time_basis"].toString();
    if(basis=="midpoint of contributing frame timestamps")basis="实际贡献帧的时间中点";
    return utc+" UTC"+(basis.isEmpty()?QString():" · "+basis)+
        (sms::isFitsPath(path.toStdWString())?QString():" · 仅记录，未写入图像");
}
}
void Workspace::showStackResults(const QStringList& paths){
    auto* pane=new QWidget;pane->setObjectName("stackResults");auto* box=new QVBoxLayout(pane);
    auto* tip=new QLabel("选择两档进行同步缩放对照。双击一行可打开对应图像。");box->addWidget(tip);
    auto* table=new QTableWidget(paths.size(),5,pane);table->setObjectName("stackResultTable");box->addWidget(table,1);
    table->setHorizontalHeaderLabels({"档位","每点选帧数","全图贡献帧数","拍摄中点与来源","覆盖图"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
    QStringList coverage;
    for(int row=0;row<paths.size();++row){
        const auto& path=paths[row];const QFileInfo info(path);
        const auto report=stackReport(path);const auto percent=report["requested_percent"].toDouble();
        const auto cover=info.dir().filePath(info.completeBaseName()+"_coverage.tif");
        coverage<<(QFileInfo::exists(cover)?cover:QString());
        const QStringList columns{percent>0?QString::number(percent,'g',6)+"%":QString("指定帧数"),
            QString::number(report["frames"].toInt()),QString::number(report["contributing_frames"].toInt()),
            resultTime(path,report),coverage.back().isEmpty()?"无":"可查看"};
        for(int col=0;col<columns.size();++col){
            auto* cell=new QTableWidgetItem(columns[col]);cell->setToolTip(col==3?columns[col]:info.fileName());table->setItem(row,col,cell);
        }
    }
    auto* actions=new QHBoxLayout;box->addLayout(actions);
    auto* compare=new QPushButton("对照所选两档");compare->setObjectName("compareStackResults");actions->addWidget(compare);
    auto* cover=new QPushButton("查看所选覆盖图");actions->addWidget(cover);actions->addStretch();
    auto selection=[=]{auto rows=table->selectionModel()->selectedRows();std::sort(rows.begin(),rows.end(),[](auto a,auto b){return a.row()<b.row();});return rows;};
    connect(table,&QTableWidget::itemSelectionChanged,pane,[=]{
        auto rows=selection();compare->setEnabled(rows.size()==2);
        cover->setEnabled(rows.size()==1&&!coverage[rows.first().row()].isEmpty());
    });
    connect(compare,&QPushButton::clicked,pane,[=,this]{auto rows=selection();if(rows.size()==2)compareStackResults(paths[rows[0].row()],paths[rows[1].row()]);});
    connect(cover,&QPushButton::clicked,pane,[=,this]{auto rows=selection();if(rows.size()==1&&!coverage[rows.first().row()].isEmpty())openAsset(coverage[rows.first().row()]);});
    connect(table,&QTableWidget::cellDoubleClicked,pane,[=,this](int row,int){openAsset(paths[row]);});
    table->selectRow(0);
    openSubWindow(pane,"多档叠加结果",{760,265});
}
void Workspace::compareStackResults(const QString& left,const QString& right){
    auto* pane=new QWidget;pane->setObjectName("stackComparison");
    auto* box=new QVBoxLayout(pane);auto* columns=new QHBoxLayout;box->addLayout(columns,1);
    auto* controls=new QHBoxLayout;box->addLayout(controls);
    auto* fit=new QPushButton("适应");auto* actual=new QPushButton("1:1");
    controls->addWidget(fit);controls->addWidget(actual);controls->addWidget(new QLabel("滚轮缩放、左键平移，两档同步"));controls->addStretch();
    const auto files=std::make_shared<QTemporaryDir>(previews.filePath("stack-compare-XXXXXX"));
    ImageView* views[2];
    const QStringList paths{left,right};
    for(int i=0;i<2;++i){
        auto* column=new QVBoxLayout;columns->addLayout(column,1);
        const auto path=paths[i];const auto report=stackReport(path);
        const auto percent=report["requested_percent"].toDouble();
        auto* label=new QLabel((percent>0?QString::number(percent,'g',6)+"%":QFileInfo(path).fileName())+" · "+resultTime(path,report));
        label->setTextFormat(Qt::PlainText);label->setWordWrap(true);column->addWidget(label);
        auto* view=views[i]=new ImageView;view->setObjectName(i?"stackCompareRight":"stackCompareLeft");column->addWidget(view,1);
        const auto target=files->filePath(QString::number(i)+".bmp");
        auto* status=new QLabel("读取中…");column->addWidget(status);
        if(!files->isValid()){status->setText("无法创建对照临时目录");continue;}
        auto* job=worker(pane);
        connect(job,&QProcess::finished,pane,[=,lease=files](int code,QProcess::ExitStatus exit){
            const QImage frame(target);const auto meta=QJsonDocument::fromJson(job->readAllStandardOutput()).object();
            if(code||exit!=QProcess::NormalExit||frame.isNull()||meta.isEmpty()){
                status->setText("无法读取此结果");
                status->setToolTip(QString::fromUtf8(job->readAllStandardError()).trimmed());
            }
            else{view->setFrame(frame,{meta["width"].toInt(),meta["height"].toInt()});view->setProperty("loaded",true);status->hide();}
            job->deleteLater();
        });
        connect(job,&QProcess::errorOccurred,pane,[job,status](QProcess::ProcessError error){if(error==QProcess::FailedToStart){status->setText(job->errorString());job->deleteLater();}});
        job->start(executable("pp_image"),{"preview",path,target,"native","1"});
    }
    auto syncing=std::make_shared<bool>(false);
    for(int i=0;i<2;++i){
        auto* view=views[i];auto* other=views[1-i];
        view->viewChanged=[=]{
            if(*syncing||!view->property("loaded").toBool()||!other->property("loaded").toBool())return;
            *syncing=true;other->restoreView(view->viewState());*syncing=false;
        };
    }
    connect(fit,&QPushButton::clicked,pane,[view=views[0]]{view->fit();});
    connect(actual,&QPushButton::clicked,pane,[view=views[0]]{view->actualSize();});
    openSubWindow(pane,"叠加档位对照",{850,480});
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
