#pragma once
#include "catalog.h"
#include <QProcess>
#include <QPointer>
#include <QMdiSubWindow>
#include <functional>

QString prepareJob(const Tool& tool,const QString& input,const QVariantMap& params,bool copy,
                   const QString& root,QString& job,QString& output);
QStringList productPaths(const Tool& tool,const QString& output,const QByteArray& reply);

struct JobTarget {
    QString path;
    QPointer<QMdiSubWindow> window;
};

// A container publishes each target only after its last step succeeds.
class ContainerRun final : public QObject {
public:
    explicit ContainerRun(QWidget* parent);
    ~ContainerRun() override;
    bool busy() const {return !targets.isEmpty();}
    void start(QVector<JobTarget> inputs,QVector<ProcessStep> recipe,bool makeCopy,const QString& root);
    void cancel();
    std::function<void(const QString&)> progress;
    std::function<void(const JobTarget&,const Tool&,const QString&,const QByteArray&,bool)> publish;
    std::function<void(int,int,bool)> finished;
private:
    void nextStep();
    void continueBranches();
    void nextTarget(const QString& failure);
    void finish(bool stopped);
    QVector<JobTarget> targets;
    QVector<ProcessStep> steps;
    struct Branch {QString path;int step;};
    struct Product {QString output;QByteArray reply;};
    QList<Branch> pending;
    QVector<Product> products;
    QString directory,input,output;
    int targetIndex=0,stepIndex=0,errors=0;
    bool copy=true,cancelled=false;
    QProcess process;
};
