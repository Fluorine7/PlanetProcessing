#pragma once
#include <QObject>
#include <QMdiSubWindow>
#include <QVariantMap>
#include <functional>

class AssetWindow final : public QMdiSubWindow {
public:
    struct Revision {QString path,title;int frame=1;};
    QVector<Revision> history;
    int revision=0;
    std::function<void(const QString&,int)> display;
};

// Capture the controls when the workspace is saved, including a pending edit.
class FormState final : public QObject {
public:
    FormState(QObject* window,QString id,std::function<QVariantMap()> capture)
        :QObject(window),id(std::move(id)),capture(std::move(capture)){}
    const QString id;
    const std::function<QVariantMap()> capture;
};
