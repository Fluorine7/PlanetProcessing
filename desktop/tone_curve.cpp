#include "tone_curve.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionFocusRect>
#include <algorithm>
#include <cmath>

ToneCurve::ToneCurve(QWidget* parent):QWidget(parent){
    setObjectName("toneCurveCanvas");
    setAccessibleName("色调曲线");
    setToolTip("单击添加控制点，拖动调整，右击删除。键盘用 Page Up / Down 选点，方向键微调，Shift 加大步长，+ 添加，Delete 删除，R 恢复线性。");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    select(0);
}

QString ToneCurve::points() const{
    QJsonArray array;
    for(auto [x,y]:data)array.append(QJsonArray{x,y});
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

void ToneCurve::setPoints(const QString& json){
    Knots parsed;
    for(const auto& point:QJsonDocument::fromJson(json.toUtf8()).array()){
        const auto row=point.toArray();
        if(row.size()!=2||!row[0].isDouble()||!row[1].isDouble())return;
        parsed.append({row[0].toDouble(),row[1].toDouble()});
    }
    setKnots(parsed);
}

void ToneCurve::setKnots(const Knots& points){
    if(points.size()<2||points.front().first!=0.||points.back().first!=1.||points==data)return;
    double previous=-1.;
    for(auto [x,y]:points){
        if(!(x>previous&&x<=1.&&y>=0.&&y<=1.))return;
        previous=x;
    }
    dragging=false;
    data=points;
    select(std::min(active,int(data.size())-1));
    emit pointsChanged();
}

QSize ToneCurve::minimumSizeHint() const{
    return {fontMetrics().horizontalAdvance("输入 0.0000 → 输出 0.0000")+24,fontMetrics().height()*7+16};
}
QSize ToneCurve::sizeHint() const{
    return minimumSizeHint().expandedTo({260,174});
}
QRectF ToneCurve::plotRect() const{
    const auto fm=fontMetrics();
    return QRectF(rect()).adjusted(fm.horizontalAdvance("1")+10.,fm.height()+9.,-10.,-fm.height()-8.);
}
QPointF ToneCurve::toScreen(const QPair<double,double>& point) const{
    const auto r=plotRect();
    return {r.left()+point.first*r.width(),r.bottom()-point.second*r.height()};
}
QPair<double,double> ToneCurve::fromScreen(QPointF pos) const{
    const auto r=plotRect();
    auto unit=[](double value){return std::round(std::clamp(value,0.,1.)*10000.)/10000.;};
    return {unit((pos.x()-r.left())/std::max(1.,r.width())),unit((r.bottom()-pos.y())/std::max(1.,r.height()))};
}
int ToneCurve::hitPoint(QPointF pos) const{
    int hit=-1;
    double nearest=std::max(8.,fontMetrics().height()*.55);
    for(int i=0;i<data.size();++i){
        const double distance=QLineF(pos,toScreen(data[i])).length();
        if(distance<=nearest){nearest=distance;hit=i;}
    }
    return hit;
}
void ToneCurve::select(int i){
    active=i;
    const auto [x,y]=data[i];
    setAccessibleDescription(QString("第 %1 个控制点，共 %2 个。输入 %3，输出 %4。%5")
        .arg(i+1).arg(data.size()).arg(x,0,'f',4).arg(y,0,'f',4).arg(toolTip()));
    update();
}
void ToneCurve::paintEvent(QPaintEvent*){
    const auto colors=palette();
    const auto r=plotRect();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),colors.brush(QPalette::Base));
    if(!histogram.isEmpty()){
        const double peak=*std::max_element(histogram.cbegin(),histogram.cend());
        p.setPen(Qt::NoPen);p.setBrush(colors.brush(QPalette::Mid));
        if(peak>0)for(int i=0;i<histogram.size();++i){
            const double h=r.height()*std::sqrt(histogram[i]/peak);
            p.drawRect(QRectF(r.x()+r.width()*i/histogram.size(),r.bottom()-h,r.width()/histogram.size()+.5,h));
        }
    }
    p.setPen(QPen(colors.color(QPalette::Midlight),1.));
    for(int i=0;i<=4;++i){
        const double x=r.left()+r.width()*i/4.,y=r.top()+r.height()*i/4.;
        p.drawLine(QPointF(x,r.top()),QPointF(x,r.bottom()));
        p.drawLine(QPointF(r.left(),y),QPointF(r.right(),y));
    }
    p.setPen(QPen(colors.color(QPalette::Mid),1.,Qt::DashLine));
    p.drawLine(r.bottomLeft(),r.topRight());
    QPolygonF line;
    for(const auto& point:data)line.append(toScreen(point));
    p.setPen(QPen(colors.color(QPalette::Highlight),2.));
    p.drawPolyline(line);
    for(int i=0;i<line.size();++i){
        const bool selected=i==active;
        p.setPen(QPen(colors.color(selected?QPalette::Text:QPalette::Highlight),1.5));
        p.setBrush(colors.brush(selected?QPalette::Highlight:QPalette::Base));
        const auto radius=selected?4.8:3.8;
        p.drawEllipse(line[i],radius,radius);
    }
    const auto fm=fontMetrics();
    p.setPen(colors.color(QPalette::Text));
    const auto [x,y]=data[active];
    p.drawText(QRectF(4.,1.,width()-8.,fm.height()+2),Qt::AlignLeft|Qt::AlignVCenter,
               QString("输入 %1 → 输出 %2").arg(x,0,'f',4).arg(y,0,'f',4));
    for(int i=0;i<2;++i){
        const QString label=QString::number(i);
        const double axisY=i?r.top():r.bottom();
        p.drawText(QRectF(0.,axisY-fm.height()/2.,r.left()-7.,fm.height()),Qt::AlignRight|Qt::AlignVCenter,label);
        p.drawText(QRectF(r.left(),r.bottom()+4.,r.width(),fm.height()),(i?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter,label);
    }
    if(hasFocus()){
        QStyleOptionFocusRect focus;
        focus.initFrom(this);focus.rect=rect().adjusted(1,1,-1,-1);
        style()->drawPrimitive(QStyle::PE_FrameFocusRect,&focus,&p,this);
    }
}

void ToneCurve::insertPoint(QPair<double,double> point){
    auto it=std::lower_bound(data.cbegin(),data.cend(),point.first,
                             [](const auto& knot,double x){return knot.first<x;});
    int index=int(it-data.cbegin());
    if(it!=data.cend()&&it->first==point.first){select(index);return;}
    if(index==0||index==data.size())return;
    data.insert(index,point);
    select(index);
    emit pointsChanged();
}
void ToneCurve::movePoint(QPair<double,double> point){
    if(active==0)point.first=0.;
    else if(active+1==data.size())point.first=1.;
    else{
        // Preserve valid, densely spaced points from existing recipes as well as points edited on screen.
        const double low=data[active-1].first,high=data[active+1].first;
        const double gap=std::min({.0001,data[active].first-low,high-data[active].first});
        point.first=std::clamp(point.first,low+gap,high-gap);
    }
    point.second=std::clamp(point.second,0.,1.);
    if(data[active]==point)return;
    data[active]=point;
    select(active);
    emit pointsChanged();
}
void ToneCurve::removePoint(int i){
    if(i<=0||i+1>=data.size())return;
    data.removeAt(i);select(i);
    emit pointsChanged();
}
void ToneCurve::mousePressEvent(QMouseEvent* e){
    const int hit=hitPoint(e->position());
    if(e->button()==Qt::RightButton){removePoint(hit);return;}
    if(e->button()!=Qt::LeftButton){QWidget::mousePressEvent(e);return;}
    if(hit>=0)select(hit);
    else if(plotRect().contains(e->position()))insertPoint(fromScreen(e->position()));
    else return;
    dragging=true;
}
void ToneCurve::mouseMoveEvent(QMouseEvent* e){
    if(dragging&&(e->buttons()&Qt::LeftButton))movePoint(fromScreen(e->position()));
    else setCursor(hitPoint(e->position())>=0?Qt::PointingHandCursor:Qt::CrossCursor);
}
void ToneCurve::mouseReleaseEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton)dragging=false;
}
void ToneCurve::keyPressEvent(QKeyEvent* e){
    auto point=data[active];
    const double step=(e->modifiers()&Qt::ShiftModifier)?.01:.001;
    switch(e->key()){
    case Qt::Key_PageUp: select(std::max(0,active-1));break;
    case Qt::Key_PageDown: select(std::min(int(data.size())-1,active+1));break;
    case Qt::Key_Home: select(0);break;
    case Qt::Key_End: select(int(data.size())-1);break;
    case Qt::Key_Up: point.second+=step;movePoint(point);break;
    case Qt::Key_Down: point.second-=step;movePoint(point);break;
    case Qt::Key_Left: point.first-=step;movePoint(point);break;
    case Qt::Key_Right: point.first+=step;movePoint(point);break;
    case Qt::Key_Backspace: case Qt::Key_Delete: removePoint(active);break;
    case Qt::Key_R: setKnots({{0,0},{1,1}});break;
    case Qt::Key_Plus: case Qt::Key_Insert:{
        const int left=std::min(active,int(data.size())-2);
        const auto a=data[left],b=data[left+1];
        insertPoint({(a.first+b.first)*.5,(a.second+b.second)*.5});
        break;
    }
    default: QWidget::keyPressEvent(e);
    }
}
