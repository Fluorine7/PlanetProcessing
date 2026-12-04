#include "workspace.h"
#include "workspace_state.h"
#include "process_drag.h"
#include "process_job.h"
#include "preview_window.h"
#include "asset_input.h"
#include <QtWidgets>

namespace {
enum RowRole { Path=Qt::UserRole, Step, RowId };
class DropList final : public QListWidget {
    bool dropReady=false;
public:
    std::function<bool(const QMimeData*,bool)> externalDrop;
    DropList(){
        setObjectName("containerList");setAcceptDrops(true);setAlternatingRowColors(true);
    }
protected:
    void dragEnterEvent(QDragEnterEvent* e) override {
        if(e->source()==this){QListWidget::dragEnterEvent(e);return;}
        dropReady=externalDrop(e->mimeData(),false);viewport()->update();
        if(dropReady){e->setDropAction(Qt::CopyAction);e->accept();}else e->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* e) override {
        if(e->source()==this){QListWidget::dragMoveEvent(e);return;}
        dropReady=externalDrop(e->mimeData(),false);viewport()->update();
        if(dropReady){e->setDropAction(Qt::CopyAction);e->accept();}else e->ignore();
    }
    void dropEvent(QDropEvent* e) override {
        dropReady=false;viewport()->update();
        if(e->source()==this){QListWidget::dropEvent(e);return;}
        if(externalDrop(e->mimeData(),true)){e->setDropAction(Qt::CopyAction);e->accept();}else e->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent* e) override {dropReady=false;viewport()->update();QListWidget::dragLeaveEvent(e);}
    void paintEvent(QPaintEvent* e) override {
        QListWidget::paintEvent(e);
        if(dropReady){QPainter p(viewport());p.setPen(QPen(QColor("#267cb4"),3));p.drawRect(viewport()->rect().adjusted(1,1,-2,-2));}
    }
};
QPushButton* button(QHBoxLayout* row,const QString& name,const QString& text){
    auto* b=new QPushButton(text);b->setObjectName(name);row->addWidget(b);return b;
}
}

class ContainerPanel : public QWidget {
protected:
    Workspace& host;
    const Tool& type;
    DropList* list=new DropList;
    QLabel* state=new QLabel("就绪");
    QVBoxLayout* layout=new QVBoxLayout(this);
    QHBoxLayout* tools=new QHBoxLayout;
    QHBoxLayout* actions=new QHBoxLayout;
    ContainerRun* runner=new ContainerRun(this);
    QPushButton* stop;
    virtual QVariantMap preset() const=0;
    virtual void updateButtons()=0;
    void start(QVector<JobTarget> targets,QVector<ProcessStep> steps,bool copy){
        if(runner->busy() || targets.isEmpty() || steps.isEmpty())return;
        setProperty("completed",false);stop->setEnabled(true);
        runner->start(std::move(targets),std::move(steps),copy,host.resultsDir);
        updateButtons();
    }
public:
    QVariantMap currentPreset() const{return preset();}
    ContainerPanel(Workspace& host,const Tool& type,const QString& hint):host(host),type(type){
        auto* help=new QLabel(hint);help->setWordWrap(true);
        layout->addWidget(help);layout->addLayout(tools);layout->addWidget(list,1);
        state->setObjectName("containerState");state->setTextFormat(Qt::PlainText);state->setWordWrap(true);
        layout->addWidget(state);layout->addLayout(actions);
        auto* save=button(actions,"pinContainer","保存为桌面图标…");actions->addStretch();
        stop=button(actions,"stop","停止");stop->setEnabled(false);
        connect(stop,&QPushButton::clicked,runner,&ContainerRun::cancel);
        connect(save,&QPushButton::clicked,this,[this]{
            bool ok=false;auto name=QInputDialog::getText(this,"保存容器","图标名称",QLineEdit::Normal,this->type.name,&ok);
            if(ok&&!name.trimmed().isEmpty())this->host.pin(this->type,preset(),name.trimmed());
        });
        runner->progress=[this](const QString& message){state->setText(message);this->host.note(message);};
        runner->finished=[this](int ok,int failed,bool stopped){
            auto summary=QString("%1 · 成功 %2，失败 %3").arg(stopped?"已停止":"完成").arg(ok).arg(failed);
            if(failed)summary+="（详见处理记录）";
            state->setText(summary);this->host.note(summary);stop->setEnabled(false);setProperty("completed",!stopped&&!failed);
            updateButtons();
        };
    }
};

class ImageContainer final : public ContainerPanel {
    ProcessHandle* handle=new ProcessHandle(this);
    QPushButton *files,*opened,*remove,*asSequence,*previewSelected;
    QListWidgetItem* findPath(const QString& path) const{
        for(int i=0;i<list->count();++i)if(list->item(i)->data(Path).toString().compare(path,Qt::CaseInsensitive)==0)return list->item(i);
        return nullptr;
    }
    void setMedia(QListWidgetItem* row,const QString& path,const QString& label){
        row->setData(Path,path);row->setText(label.isEmpty()?host.assetName(path):label);row->setToolTip(path);
        row->setSizeHint({1,list->fontMetrics().height()+10});
    }
    void append(const QString& file,const QString& label={}){
        const auto path=QFileInfo(file).absoluteFilePath();
        if((isImage(path)||isSequence(path))&&!findPath(path))insertMedia(path,label);
    }
    void insertMedia(const QString& path,const QString& label={}){
        auto* row=new QListWidgetItem;
        setMedia(row,path,label);list->addItem(row);
    }
    void previewMedia(QListWidgetItem* row){
        if(!row)return;
        const auto path=row->data(Path).toString();
        host.showPreview(path,nullptr,{},list,false,host.frameForPreview(path));
    }
    QStringList stillPaths() const{
        QStringList stills;
        for(int i=0;i<list->count();++i){
            const auto path=list->item(i)->data(Path).toString();if(isImage(path))stills<<path;
        }
        return stills;
    }
    void addList(const QString& path){
        QFile f(path);if(!f.open(QIODevice::ReadOnly)){state->setText(f.errorString());return;}
        const auto base=QFileInfo(path).absoluteDir();QStringList paths;bool first=true;
        while(!f.atEnd()){
            auto line=f.readLine();if(first&&line.startsWith("\xEF\xBB\xBF"))line.remove(0,3);first=false;
            if(line.endsWith('\n'))line.chop(1);if(line.endsWith('\r'))line.chop(1);
            if(line.isEmpty()||line.startsWith('#'))continue;
            const auto file=base.absoluteFilePath(QString::fromUtf8(line));if(!isImage(file)){state->setText("列表中有无法打开的图像  "+file);return;}
            paths<<file;
        }
        QSet<QString> known;for(int i=0;i<list->count();++i)known.insert(list->item(i)->data(Path).toString().toCaseFolded());
        for(const auto& file:paths){
            const auto key=file.toCaseFolded();if(known.contains(key))continue;
            known.insert(key);insertMedia(file);
        }
        updateButtons();
    }
    void openSequence(){
        const auto stills=stillPaths();if(stills.isEmpty())return;
        const auto folder=QDir(QDir(host.resultsDir).filePath("image-lists"));if(!folder.mkpath(".")){state->setText("无法创建图像列表目录");return;}
        const auto base=QFileInfo(stills.front()).completeBaseName().left(50);
        const auto path=folder.filePath(base+QString("-%1幅-").arg(stills.size())+QUuid::createUuid().toString(QUuid::Id128).left(8)+".smslist");
        QSaveFile f(path);if(!f.open(QIODevice::WriteOnly)){state->setText(f.errorString());return;}
        for(const auto& p:stills){
            const auto line=p.toUtf8()+'\n';if(f.write(line)!=line.size()){state->setText(f.errorString());return;}
        }
        if(!f.commit()){state->setText(f.errorString());return;}
        host.openAsset(path);state->setText(QString("已按列表顺序打开 %1 幅静态图像").arg(stills.size()));
    }
    QVariantMap preset() const override{
        QVariantList images;for(int i=0;i<list->count();++i){
            auto* row=list->item(i);images<<QVariantMap{{"path",row->data(Path)},{"label",row->text()}};
        }
        return {{"images",images}};
    }
    bool applyRecipe(const QVector<ProcessStep>& steps,bool copy,bool submit){
        if(runner->busy()||steps.isEmpty()||!list->count())return false;
        for(const auto& step:steps)if(!parameterProblem(*step.tool,step.values).isEmpty())return false;
        QVector<JobTarget> inputs;
        bool compatible=false;
        for(int i=0;i<list->count();++i){
            const auto path=list->item(i)->data(Path).toString();
            auto* window=host.assetWindow(path);
            if(!compatible&&host.targetProblem(*steps.front().tool,path,window).isEmpty()){
                compatible=true;if(!submit)return true;
            }
            if(submit)inputs<<JobTarget{path,window};
        }
        if(compatible&&submit)start(std::move(inputs),steps,copy);
        return compatible;
    }
    void updateButtons() override{
        const bool idle=!runner->busy();
        files->setEnabled(idle);opened->setEnabled(idle);remove->setEnabled(idle&&list->currentRow()>=0);
        bool hasStill=false;
        for(int i=0;idle&&!hasStill&&i<list->count();++i)hasStill=isImage(list->item(i)->data(Path).toString());
        asSequence->setEnabled(hasStill);list->setDragEnabled(idle);
        handle->setEnabled(idle&&list->count()>0);
        previewSelected->setEnabled(list->currentItem()!=nullptr);
    }
public:
    ImageContainer(Workspace& host,const Tool& type,const QVariantMap& saved):ContainerPanel(host,type,
        "可拖入图像、录像和序列。点击列表项预览，拖入处理程序可批量应用。"){
        list->setProperty("containerPreview",true);
        files=button(tools,"addFiles","添加素材…");opened=button(tools,"addOpen","加入已打开素材");tools->addStretch();
        previewSelected=button(tools,"previewSelected","预览");remove=button(tools,"remove","移除");
        asSequence=button(actions,"openSequence","按列表打开图像序列");
        actions->insertWidget(0,handle);
        handle->setToolTip("拖到处理窗口或程序容器列表，按其中的参数处理本容器内的素材");
        handle->snapshot=[this]{
            auto* batch=new ImageBatchDrop(handle);
            batch->apply=[this](const QVector<ProcessStep>& steps,bool copy,bool submit){return applyRecipe(steps,copy,submit);};
            return batch;
        };
        asSequence->setToolTip("按顺序将静态图像组成 .smslist，录像和已有序列保留为独立条目");
        connect(asSequence,&QPushButton::clicked,this,[this]{openSequence();});
        list->setDragDropMode(QAbstractItemView::InternalMove);list->setDefaultDropAction(Qt::MoveAction);
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        connect(files,&QPushButton::clicked,this,[this]{
            for(const auto& f:QFileDialog::getOpenFileNames(this,"添加图像、录像或序列",{},mediaFileFilter()))
                if(f.endsWith(".smslist",Qt::CaseInsensitive))addList(f);else append(f);
        });
        connect(list->model(),&QAbstractItemModel::rowsInserted,this,[this]{updateButtons();});
        connect(list->model(),&QAbstractItemModel::rowsRemoved,this,[this]{updateButtons();});
        connect(opened,&QPushButton::clicked,this,[this]{for(const auto& path:this->host.assets())append(path);});
        connect(remove,&QPushButton::clicked,this,[this]{for(auto* row:list->selectedItems())delete row;updateButtons();});
        connect(list,&QListWidget::itemSelectionChanged,this,[this]{updateButtons();});
        connect(list,&QListWidget::itemClicked,this,[this](QListWidgetItem* row){previewMedia(row);});
        connect(previewSelected,&QPushButton::clicked,this,[this]{previewMedia(list->currentItem());});
        list->externalDrop=[this](const QMimeData* mime,bool submit){
            if(runner->busy())return false;
            if(mime->hasUrls()){
                bool accepted=false;
                for(const auto& url:mime->urls())if(url.isLocalFile()){
                    const auto f=url.toLocalFile();
                    if(!isImage(f)&&!isSequence(f))continue;
                    const bool manifest=!mime->hasFormat(assetDragMime)&&QFileInfo(f).isFile()&&f.endsWith(".smslist",Qt::CaseInsensitive);
                    accepted=true;if(submit){if(manifest)addList(f);else append(f);}
                }
                return accepted;
            }
            bool copy=true;auto steps=this->host.droppedSteps(mime,copy);
            return applyRecipe(steps,copy,submit);
        };
        runner->publish=[this](const JobTarget& source,const Tool& tool,const QString& output,const QByteArray& reply,bool copy){
            auto* row=findPath(source.path);if(!row&&!copy)return;
            const auto paths=productPaths(tool,output,reply);
            const auto title=(row?row->text():QFileInfo(source.path).fileName())+" · "+tool.name;
            if(paths.isEmpty()){this->host.addResult(tool,output,reply,source.window,source.path,copy);return;}
            if(!copy&&source.window)this->host.addResult(tool,output,reply,source.window,source.path,false);
            for(int i=0;i<paths.size();++i){
                const auto& path=paths[i];
                if(copy||i>0)append(path,paths.size()>1?QFileInfo(path).fileName():title);
                else{
                    setMedia(row,path,title);
                    if(list->currentItem()==row && this->host.preview && this->host.preview->follows(list))
                        previewMedia(row);
                }
            }
        };
        QSet<QString> restored;
        for(const auto& image:saved.value("images").toList()){
            const auto entry=image.toMap();const auto path=entry["path"].toString();
            const auto key=path.toCaseFolded();if(path.isEmpty()||restored.contains(key))continue;restored.insert(key);
            insertMedia(path,entry["label"].toString());
        }
        updateButtons();
    }
};

class ProgramContainer final : public ContainerPanel {
    QCheckBox* copy=new QCheckBox("生成副本");
    ProcessHandle* handle=new ProcessHandle(this);
    QPushButton *up,*down,*remove,*apply,*previewChain,*exportSteps;
    QTimer refreshPreview;
    QMap<QString,QPointer<QMdiSubWindow>> editors;
    QVariantList stored() const{
        QVariantList items;for(int i=0;i<list->count();++i)items<<list->item(i)->data(Step);
        return items;
    }
    QVariantMap preset() const override{return {{"steps",stored()},{"createCopy",copy->isChecked()}};}
    bool canExportSteps(const QVector<ProcessStep>& steps) const{
        return !steps.isEmpty()&&std::all_of(steps.begin(),steps.end(),[](const auto& step){
            return step.tool->engine==Engine::Image&&step.tool->input==Input::Image;
        });
    }
    QVariantMap previewParameters() const{
        return {{"recipe",stored()}};
    }
    QVariantList singleImageEffects() const{
        const auto steps=restoreSteps(stored());
        QVariantList effects;
        if(canExportSteps(steps)){
            for(const auto& step:steps){
                QVariantMap params;
                for(const auto& field:step.tool->fields)params[field.key]=step.values.value(field.key,field.initial);
                effects<<QVariantMap{{"id",step.tool->command},{"name",step.tool->name},{"values",params}};
            }
        }
        return effects;
    }
    void updateButtons() override{
        const int row=list->currentRow();const bool idle=!runner->busy();
        up->setEnabled(idle&&row>0);down->setEnabled(idle&&row>=0&&row+1<list->count());
        remove->setEnabled(idle&&row>=0);handle->setEnabled(idle&&list->count());apply->setEnabled(handle->isEnabled());
        const auto steps=restoreSteps(stored());
        const bool available=!steps.isEmpty();
        if(!available)previewChain->setChecked(false);
        previewChain->setEnabled(available);
        exportSteps->setEnabled(canExportSteps(steps));
        list->setDragEnabled(idle);
    }
    void append(const ProcessStep& step){
        auto* row=new QListWidgetItem(step.tool->name,list);
        row->setSizeHint({1,list->fontMetrics().height()+10});
        updateStep(row,step);row->setData(RowId,QUuid::createUuid().toString());
    }
    static void updateStep(QListWidgetItem* row,const ProcessStep& step){
        QStringList fields;
        for(const auto& f:step.tool->fields){
            const auto value=step.values.value(f.key,f.initial).toString();
            if(!value.isEmpty())fields<<f.label+" "+(f.file?QFileInfo(value).fileName():value);
        }
        row->setData(Step,storeSteps({step}).front());
        row->setToolTip(fields.join('\n'));
        row->setText(fields.isEmpty()?step.tool->name:step.tool->name+"    "+fields.first());
    }
    void edit(QListWidgetItem* row){
        const auto id=row->data(RowId).toString();
        if(auto editor=editors.value(id)){editor->showNormal();this->host.area->setActiveSubWindow(editor);return;}
        const auto step=restoreSteps({row->data(Step)}).front();
        auto params=step.values;params["createCopy"]=step.copy;
        auto writeBack=[rows=QPointer<QListWidget>(list),id,tool=step.tool](QVariantMap values){
            if(!rows)return;
            for(int i=0;i<rows->count();++i){
                auto* item=rows->item(i);if(item->data(RowId).toString()!=id)continue;
                const bool copy=values.take("createCopy").toBool();updateStep(item,{tool,values,copy});return;
            }
        };
        auto* editor=this->host.openTool(*step.tool,params,{},writeBack);
        editor->setWindowTitle("程序容器 · "+step.tool->name);editors.insert(id,editor);
    }
    void moveRow(int offset){
        const int row=list->currentRow(),to=row+offset;
        if(row<0||to<0||to>=list->count())return;
        auto* item=list->takeItem(row);list->insertItem(to,item);list->setCurrentItem(item);
    }
    void applyTo(QMdiSubWindow* target,QVector<ProcessStep> steps,bool makeCopy){
        if(!target){state->setText("请先选择目标图像或序列");return;}
        start({{target->property("asset").toString(),target}},std::move(steps),makeCopy);
    }
public:
    ProgramContainer(Workspace& host,const Tool& type,const QVariantMap& saved):ContainerPanel(host,type,
        "将已设好参数的处理按钮拖入列表。点击步骤可编辑参数，拖动列表项可调整执行顺序。"){
        list->setDragDropMode(QAbstractItemView::InternalMove);list->setDefaultDropAction(Qt::MoveAction);
        up=button(tools,"up","上移");down=button(tools,"down","下移");tools->addStretch();remove=button(tools,"remove","移除");
        auto* runRow=new QHBoxLayout;layout->insertLayout(layout->indexOf(actions),runRow);runRow->addWidget(handle);runRow->addStretch();runRow->addWidget(copy);
        handle->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));handle->setToolTip("拖到图像、序列或图像容器，依次执行所有步骤");
        copy->setObjectName("createCopy");copy->setChecked(saved.value("createCopy",true).toBool());
        copy->setToolTip("勾选时生成最终结果的副本；取消时更新目标图像");
        apply=button(actions,"run","应用到当前图像");
        previewChain=button(actions,"previewChain","预览整条流程");
        exportSteps=button(tools,"exportSteps","导出流程…");
        connect(exportSteps,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getSaveFileName(this,"导出单图处理流程",{},"处理流程 (*.json)");
            if(path.isEmpty())return;
            const auto bytes=QJsonDocument::fromVariant(singleImageEffects()).toJson();
            QSaveFile file(path);
            if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())state->setText(file.errorString());
            else state->setText("已导出流程  "+path);
        });
        previewChain->setToolTip("在当前图像或序列上预览整条流程");
        host.bindPreviewButton(previewChain,type,nullptr,[this]{return previewParameters();});
        refreshPreview.setSingleShot(true);refreshPreview.setInterval(0);
        connect(&refreshPreview,&QTimer::timeout,this,[this]{updateButtons();if(previewChain->isChecked())this->host.updatePreviewStep(previewChain,previewParameters());});
        auto changed=[this]{refreshPreview.start();};
        connect(list->model(),&QAbstractItemModel::rowsInserted,this,changed);
        connect(list->model(),&QAbstractItemModel::rowsRemoved,this,changed);
        connect(list->model(),&QAbstractItemModel::rowsMoved,this,changed);
        connect(list->model(),&QAbstractItemModel::dataChanged,this,changed);
        connect(apply,&QPushButton::clicked,this,[this]{
            auto* w=this->host.assetWindow(this->host.selectedAsset());
            applyTo(w,restoreSteps(stored()),copy->isChecked());
        });
        connect(up,&QPushButton::clicked,this,[this]{moveRow(-1);});connect(down,&QPushButton::clicked,this,[this]{moveRow(1);});
        connect(remove,&QPushButton::clicked,this,[this]{
            if(auto* item=list->currentItem()){auto editor=editors.take(item->data(RowId).toString());if(editor)editor->close();delete item;}
            updateButtons();
        });
        connect(list,&QListWidget::currentRowChanged,this,[this]{updateButtons();});
        connect(list->model(),&QAbstractItemModel::rowsMoved,this,[this]{updateButtons();});
        connect(list,&QListWidget::itemClicked,this,[this](QListWidgetItem* row){edit(row);});
        list->externalDrop=[this](const QMimeData* mime,bool submit){
            if(runner->busy())return false;
            if(auto* batch=dynamic_cast<const ImageBatchDrop*>(ApplyDrop::from(mime))){
                if(!batch->availableIn(&this->host)||!handle->isEnabled())return false;
                const auto steps=restoreSteps(stored());if(steps.isEmpty())return false;
                return batch->apply(steps,copy->isChecked(),submit);
            }
            if(auto* drop=ProcessDrop::from(mime);drop&&drop->handle==handle)return false;
            bool makeCopy=true;auto steps=this->host.droppedSteps(mime,makeCopy);
            if(steps.isEmpty())return false;
            if(submit){for(const auto& step:steps)append(step);updateButtons();}
            return true;
        };
        handle->snapshot=[this]()->ProcessDrop*{
            auto steps=restoreSteps(stored());if(steps.isEmpty())return nullptr;
            auto* payload=new ProcessDrop(steps,handle,copy->isChecked());
            payload->run=[this,steps](QMdiSubWindow* target,const QVariantMap&,bool copy){applyTo(target,steps,copy);};
            return payload;
        };
        runner->publish=[this](const JobTarget& input,const Tool& tool,const QString& output,const QByteArray& reply,bool copy){
            this->host.addResult(tool,output,reply,input.window,input.path,copy);
        };
        for(const auto& step:restoreSteps(saved.value("steps").toList()))append(step);
        updateButtons();
    }
};

QMdiSubWindow* Workspace::openContainer(const Tool& tool,const QVariantMap& preset,const QString& target){
    ContainerPanel* pane;
    if(tool.id=="image-container")pane=new ImageContainer(*this,tool,preset);
    else{
        if(auto* doc=assetWindow(target))area->setActiveSubWindow(doc);
        pane=new ProgramContainer(*this,tool,preset);
    }
    pane->setObjectName(tool.id);auto* w=area->addSubWindow(pane);w->setAttribute(Qt::WA_DeleteOnClose);
    new FormState(w,tool.id,[pane]{return pane->currentPreset();});
    w->setWindowTitle(tool.name);w->resize(485,370);w->show();return w;
}
