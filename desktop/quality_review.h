#pragma once
#include <QWidget>
#include <QVariantMap>
#include <functional>
#include <memory>

struct QualityRanking;
class QualityPlot;
class QComboBox;
class QLabel;
class QSlider;
class QSpinBox;
class QTimer;
class ParameterControl;

class QualityReview final : public QWidget {
public:
    explicit QualityReview(const QVariantMap& preset,QWidget* parent=nullptr);
    void load(const QString& path);
    QString source() const;
    bool matchesSource(const QString& path) const;
    QVariantMap exportParameters() const;
    void setExportParameters(const QVariantMap& params);
    std::function<void(const QualityRanking&,int)> preview;
    std::function<void(const QString&,const QualityRanking&)> ready;
private:
    void clear();
    void redraw();
    void previewFrame();
    std::shared_ptr<const QualityRanking> ranking;
    QString requestedPath;
    int loadVersion=0;
    QLabel* state;
    QualityPlot* plot;
    QWidget* controls;
    QComboBox* order;
    QSlider* slider;
    QSpinBox* number;
    ParameterControl *percent,*count;
    QTimer* delay;
};
