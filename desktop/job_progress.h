#pragma once
#include <QElapsedTimer>
#include <QWidget>
#include <functional>

class QLabel;
class QProcess;
class QProgressBar;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

struct JobProgress {
    QString stage;
    quint64 done=0, total=0;
};

class ProgressStream {
public:
    static void enable(QProcess& process);
    void clear();
    void append(const QByteArray& bytes,const std::function<void(const JobProgress&)>& event,bool end=false);
    QString lastMessage() const { return diagnostic; }
private:
    QByteArray pending;
    QString diagnostic;
};

class ProgressPanel final : public QWidget {
public:
    explicit ProgressPanel(QWidget* parent);
    void start();
    void nextStep(const QString& label);
    void updateProgress(const JobProgress& event);
    void finishStep(){closeStage("完成");}
    void failStep(){closeStage("失败");}
    void finish(bool success,bool stopped=false);
    void reset();
private:
    void beginStage(const JobProgress& event);
    void refresh();
    void closeStage(const QString& status);
    QString step;
    JobProgress current;
    unsigned samples=0;
    bool running=false;
    QElapsedTimer elapsed,stageElapsed;
    QTimer* timer;
    QProgressBar* bar;
    QLabel *stageLabel,*timeLabel;
    QTreeWidget* details;
    QTreeWidgetItem* row=nullptr;
};
