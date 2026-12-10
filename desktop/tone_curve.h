#pragma once
#include <QWidget>
#include <QList>
#include <QPair>

class ToneCurve final : public QWidget {
    Q_OBJECT
public:
    explicit ToneCurve(QWidget* parent=nullptr);
    using Knots=QList<QPair<double,double>>;
    void setHistogram(QVector<double> bins){histogram=std::move(bins);update();}
    QString points() const;
    void setPoints(const QString& json);
    const Knots& knots() const {return data;}
    void setKnots(const Knots&);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
signals:
    void pointsChanged();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
private:
    QRectF plotRect() const;
    QPointF toScreen(const QPair<double,double>&) const;
    QPair<double,double> fromScreen(QPointF) const;
    int hitPoint(QPointF) const;
    void insertPoint(QPair<double,double>);
    void movePoint(QPair<double,double>);
    void removePoint(int);
    void select(int);
    Knots data{{0,0},{1,1}};
    QVector<double> histogram;
    int active=0;
    bool dragging=false;
};
