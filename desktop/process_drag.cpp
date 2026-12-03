#include "process_drag.h"
#include <QApplication>
#include <QDrag>
#include <QMouseEvent>
#include <QUuid>

static constexpr auto processFormat="application/x-planetprocessing-live-process";
static QPointer<ProcessDrop> activeDrop;
QVariantList storeSteps(const QVector<ProcessStep>& steps){
    QVariantList items;
    for(const auto& s:steps)items<<QVariantMap{{"id",s.tool->id},{"values",s.values},{"copy",s.copy}};
    return items;
}
QVector<ProcessStep> restoreSteps(const QVariantList& items){
    QVector<ProcessStep> steps;
    for(const auto& item:items){
        const auto data=item.toMap();auto params=data["values"].toMap();const auto* tool=restoreTool(data["id"].toString(),params);
        if(!tool || tool->command.isEmpty())return {};
        steps<<ProcessStep{tool,params,data.value("copy",true).toBool()};
    }
    return steps;
}

ProcessDrop::ProcessDrop(const Tool& tool,QWidget* handle,const QVariantMap& values,bool copy)
    : ProcessDrop({ProcessStep{&tool,values,copy}},handle,copy) {}
ProcessDrop::ProcessDrop(QVector<ProcessStep> list,QWidget* handle,bool copy)
    : tool(*list.front().tool),handle(handle),values(list.front().values),copy(copy),steps(std::move(list)) {
    setData(processFormat,QUuid::createUuid().toRfc4122());
}

const ProcessDrop* ProcessDrop::from(const QMimeData* mime) {
    if(auto* local=dynamic_cast<const ProcessDrop*>(mime))return local;
    // A platform drag backend may wrap QMimeData. Resolve only this live drag.
    if(activeDrop && mime->data(processFormat)==activeDrop->data(processFormat))return activeDrop;
    return nullptr;
}

ProcessHandle::ProcessHandle(QWidget* parent) : QToolButton(parent) {
    setObjectName("processDrag");
    setText("拖到图像上应用");
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setCursor(Qt::OpenHandCursor);
    setToolTip("拖到图像或序列可应用当前参数，拖到图像容器可批量应用，拖到程序容器可添加步骤");
}

void ProcessHandle::mousePressEvent(QMouseEvent* e) {
    press=e->position().toPoint();
    QToolButton::mousePressEvent(e);
}

void ProcessHandle::mouseMoveEvent(QMouseEvent* e) {
    if(!isDown() || !(e->buttons()&Qt::LeftButton) ||
       (e->position().toPoint()-press).manhattanLength()<QApplication::startDragDistance()) return;
    auto* payload=snapshot();
    if(!payload){setDown(false);return;}
    QPointer<QDrag> drag=new QDrag(this);
    drag->setMimeData(payload);
    drag->setPixmap(icon().pixmap(34,34));
    drag->setHotSpot({12,12});
    setDown(false);
    activeDrop=payload;
    drag->exec(Qt::CopyAction);
    activeDrop.clear();
    if(drag)drag->deleteLater();
}
