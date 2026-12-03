#include "workspace.h"
#include "quality_ranking.h"
#include "parameter_control.h"
#include <QtWidgets>
#include <QtConcurrent/QtConcurrentRun>
#include <cmath>

namespace {
class QualityPlot final : public QWidget {
public:
    std::shared_ptr<const QualityRanking> data;
    std::function<void(int)> selected;
    int position=0,keep=0;
    bool chronological=false;
    QualityPlot(){setMinimumSize(320,145);setObjectName("qualityPlot");}
    int rankAt(int i) const {return chronological?data->chronological[i]:i;}
    void setData(std::shared_ptr<const QualityRanking> value){
        data=std::move(value);
        const auto n=data->ranked.size();
        lo=hi=data->ranked.front().value;
        const int buckets=std::min<int>(int(n),1024);envelope.resize(buckets);
        for(int j=0;j<buckets;++j){
            const auto start=qsizetype(j)*n/buckets,end=qsizetype(j+1)*n/buckets;
            float low=data->ranked[data->chronological[start]].value,high=low;
            for(auto i=start;i<end;++i){
                const auto v=data->ranked[data->chronological[i]].value;low=std::min(low,v);high=std::max(high,v);
            }
            envelope[j]={low,high};lo=std::min(lo,low);hi=std::max(hi,high);
        }
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.fillRect(rect(),QColor("#18212d"));
        if(!data)return;
        const QRect g=graph();if(g.width()<2||g.height()<2)return;
        const auto n=data->ranked.size();
        auto heightAt=[&](float v){return g.bottom()-g.height()*(v-lo)/std::max(1e-20f,hi-lo);};
        p.setPen(QColor("#526272"));p.drawLine(g.bottomLeft(),g.bottomRight());p.drawLine(g.bottomLeft(),g.topLeft());
        p.setPen(QColor("#e1e7f1"));p.drawText(4,g.top()+10,QString::number(hi,'g',3));p.drawText(4,g.bottom(),QString::number(lo,'g',3));
        p.drawText(QRect(g.left(),g.bottom()+4,g.width(),24),Qt::AlignCenter,chronological?"有效帧拍摄顺序":"质量排名");
        if(!chronological){
            p.fillRect(QRectF(g.left(),g.top(),g.width()*double(keep)/n,g.height()),QColor(61,138,103,60));
            QPolygonF line;
            for(int x=0;x<=g.width();++x)line<<QPointF(g.left()+x,heightAt(data->ranked[qsizetype(x)*(n-1)/g.width()].value));
            p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(QColor("#83d3be"),1.5));p.drawPolyline(line);
        }else{
            p.setPen(QPen(QColor("#83d3be"),1));QPolygonF line;
            for(int i=0;i<envelope.size();++i){
                const auto x=g.left()+double(i)*g.width()/std::max<qsizetype>(1,envelope.size()-1);
                auto [low,high]=envelope[i];p.drawLine(QPointF(x,heightAt(low)),QPointF(x,heightAt(high)));
                line<<QPointF(x,heightAt((low+high)*.5f));
            }
            p.drawPolyline(line);
        }
        const auto x=g.left()+double(position)*g.width()/std::max<qsizetype>(1,n-1);
        p.setPen(QPen(QColor("#ffca77"),1));p.drawLine(QPointF(x,g.top()),QPointF(x,g.bottom()));
    }
    void mousePressEvent(QMouseEvent* e) override {if(e->button()==Qt::LeftButton)pick(e->position().x());}
    void mouseMoveEvent(QMouseEvent* e) override {if(e->buttons()&Qt::LeftButton)pick(e->position().x());}
private:
    QRect graph() const{return rect().adjusted(62,14,-14,-32);}
    void pick(double x){
        if(!data||!selected)return;
        const auto g=graph();selected(int(std::lround(std::clamp((x-g.left())/g.width(),0.,1.)*(data->ranked.size()-1))));
    }
    QVector<QPair<float,float>> envelope;
    float lo=0,hi=0;
};
}
void Workspace::analysisPlot(const QString& path){
    const auto absolute=QFileInfo(path).absoluteFilePath();
    for(auto* w:area->subWindowList())if(w->property("rankingReport")==absolute){area->setActiveSubWindow(w);return;}
    auto* pane=new QWidget;auto* layout=new QVBoxLayout(pane);
    auto* state=new QLabel("正在读取质量分析…");state->setTextFormat(Qt::PlainText);state->setWordWrap(true);layout->addWidget(state);
    auto* plot=new QualityPlot;layout->addWidget(plot,1);
    auto* controls=new QWidget;auto* form=new QVBoxLayout(controls);form->setContentsMargins(0,0,0,0);layout->addWidget(controls);
    auto* posRow=new QHBoxLayout;form->addLayout(posRow);
    auto* mode=new QComboBox;mode->setObjectName("qualityOrder");mode->addItems({"质量排名","拍摄顺序"});posRow->addWidget(mode);
    auto* slider=new QSlider(Qt::Horizontal);slider->setObjectName("qualityPosition");slider->setAccessibleName("选中位置");posRow->addWidget(slider,1);
    auto* number=new QSpinBox;number->setKeyboardTracking(false);posRow->addWidget(number);
    auto* keepRow=new QHBoxLayout;form->addLayout(keepRow);keepRow->addWidget(new QLabel("保留前（%）"));
    Field percent{"percent","保留百分比",30.,.01,100.,2};auto* value=new ParameterControl(percent,30.,pane);keepRow->addWidget(value,1);
    auto* previewButton=new QPushButton("预览此帧");previewButton->setObjectName("qualityPreview");keepRow->addWidget(previewButton);
    auto* exportButton=new QPushButton("导出选中比例…");exportButton->setObjectName("qualityExport");keepRow->addWidget(exportButton);
    controls->setEnabled(false);
    auto* window=area->addSubWindow(pane);window->setAttribute(Qt::WA_DeleteOnClose);window->setProperty("rankingReport",absolute);
    window->setWindowTitle("帧质量分析 · "+QFileInfo(absolute).dir().dirName());window->resize(610,370);window->show();
    auto* watcher=new QFutureWatcher<std::shared_ptr<QualityRanking>>(pane);
    connect(watcher,&QFutureWatcherBase::finished,pane,[=,this]{
        const auto data=watcher->result();watcher->deleteLater();
        if(!data->error.isEmpty()){state->setText(data->error);return;}
        plot->setData(data);const int n=int(data->ranked.size());
        slider->setRange(1,n);number->setRange(1,n);controls->setEnabled(true);
        auto show=[=,this]{
            const auto& pt=data->ranked[plot->rankAt(plot->position)];
            showPreview(data->source,nullptr,{{"source-stamp",QString::number(data->stamp)}},pane,false,pt.frame);
        };
        auto redraw=[=]{
            const int rank=plot->rankAt(plot->position);const auto pt=data->ranked[rank];
            plot->keep=std::max(1,int(std::lround(n*value->value().toDouble()*.01)));
            state->setText(QString("%1   ·   原片第 %2 帧   ·   排名 %3 / %4   ·   质量 %5   ·   导出 %6 帧")
                .arg(QFileInfo(data->source).fileName()).arg(pt.frame+1).arg(rank+1).arg(n).arg(pt.value,0,'g',5).arg(plot->keep));
            plot->update();
        };
        auto* delay=new QTimer(pane);delay->setSingleShot(true);delay->setInterval(90);
        connect(delay,&QTimer::timeout,pane,show);
        connect(mode,&QComboBox::currentIndexChanged,pane,[=](int index){
            const int rank=plot->rankAt(plot->position);plot->chronological=index==1;
            plot->position=plot->chronological?int(data->chronological.indexOf(rank)):rank;
            const QSignalBlocker b(slider),bn(number);slider->setValue(plot->position+1);number->setValue(plot->position+1);redraw();
        });
        connect(number,&QSpinBox::valueChanged,slider,&QSlider::setValue);
        connect(slider,&QSlider::valueChanged,pane,[=](int pos){
            number->setValue(pos);plot->position=pos-1;redraw();delay->start();
        });
        plot->selected=[=](int pos){if(slider->value()==pos+1)show();else slider->setValue(pos+1);};
        connect(value->findChild<QDoubleSpinBox*>("value_percent"),&QDoubleSpinBox::valueChanged,pane,redraw);
        connect(previewButton,&QPushButton::clicked,pane,show);
        connect(exportButton,&QPushButton::clicked,pane,[=,this]{
            openTool(*findTool("ranked-export"),{{"ranking",data->path},{"percent",value->value()}},data->source);
        });
        window->setProperty("loaded",true);redraw();
    });
    watcher->setFuture(QtConcurrent::run([absolute]{return std::make_shared<QualityRanking>(readQualityRanking(absolute));}));
}
