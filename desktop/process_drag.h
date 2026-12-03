#pragma once
#include "catalog.h"
#include <QMimeData>
#include <QToolButton>
#include <QPointer>
#include <functional>
class QMdiSubWindow;
QVariantList storeSteps(const QVector<ProcessStep>&);
QVector<ProcessStep> restoreSteps(const QVariantList&);

// A live application request is valid only inside the originating workspace.
class ProcessDrop final : public QMimeData {
public:
    ProcessDrop(const Tool& tool,QWidget* handle,const QVariantMap& values,bool copy);
    ProcessDrop(QVector<ProcessStep> steps,QWidget* handle,bool copy);
    static const ProcessDrop* from(const QMimeData* mime);
    const Tool& tool;
    QPointer<QWidget> handle;
    QVariantMap values;
    bool copy;
    QVector<ProcessStep> steps;
    std::function<void(QMdiSubWindow*,const QVariantMap&,bool)> run;
};

class ProcessHandle final : public QToolButton {
public:
    explicit ProcessHandle(QWidget* parent);
    std::function<ProcessDrop*()> snapshot;
protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
private:
    QPoint press;
};
