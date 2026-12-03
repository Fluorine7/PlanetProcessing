#pragma once
#include "catalog.h"
#include <QMdiSubWindow>
#include <QImage>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>
class ImageView;
class QLabel;
class QStackedWidget;
class QCheckBox;
class QSlider;
class QPushButton;
class StatisticsPanel;
class QComboBox;

class PreviewWindow final : public QMdiSubWindow {
public:
    PreviewWindow();
    ~PreviewWindow() override;
    void request(const QString& path,const Tool* tool,const QVariantMap& params,QWidget* source,bool debounce,int sequenceFrame=-1);
    bool follows(QWidget* source) const {return isVisible() && owner==source;}
    bool followsDocument() const {return isVisible() && documentPreview;}
    bool standaloneView() const {return isVisible() && (rawStatic||documentPreview||pointOwner);}
    void showStatistics();
    void setJointSteps(const QStringList& names,int selected);
    std::function<void(int,int)> moveStep;
    std::function<void(int)> removeStep;
    std::function<void()> dismissed;
    std::function<void(const QString&,QRect,QWidget*)> cropRequested;
    void editPoints(QWidget* source,const QVector<QRect>& boxes,std::function<void(QPoint,Qt::MouseButton)> picked);
    QSize imageSize() const;
    void setPointMarkers(QWidget* source,const QVector<QRect>& boxes);
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    void startPending();
    void updateComparison();
    void rerender();
    QTemporaryDir directory;
    QProcess process;
    QTimer delay;
    QPointer<QWidget> owner;
    QStringList arguments;
    QByteArray pipeline;
    quint64 requested=0,running=0;
    bool pending=false;
    ImageView* view;
    QLabel* message;
    QLabel* caption;
    QStackedWidget* pages;
    QWidget* jointControls;
    QComboBox* jointSteps;
    QCheckBox* compare;
    QSlider* divider;
    QImage original;
    QString originalKey;
    bool comparable=false;
    bool rawStatic=false;
    bool documentPreview=false;
    QPushButton* cropSelection;
    QCheckBox* stats;
    StatisticsPanel* statistics;
    QRect statsRegion;
    QString regionContext;
    QMetaObject::Connection pointOwner;
    void clearPoints();
};
