#include "workspace.h"
#include "workspace_state.h"
#include "parameter_control.h"
#include <QtWidgets>
#include "astronomy.h"
#include <cmath>

namespace {
struct EphemerisRow {
    QDateTime utc;
    QString body,raw;
    QMap<QString,double> cm;
    double altitude=0,longitude=0,latitude=0;
};
class EphemerisRun final : public QObject {
public:
    explicit EphemerisRun(QObject* owner):QObject(owner){
        timer.setSingleShot(true);connect(&timer,&QTimer::timeout,this,[this]{next();});
    }
    void start(const QString& target,QDateTime first,double longitude,double latitude,int count,int seconds){
        body=target;now=first.toUTC();lon=longitude;lat=latitude;remaining=count;step=seconds;timer.start(0);
    }
    void cancel(){timer.stop();finished("已停止");}
    std::function<void(const EphemerisRow&)> received;
    std::function<void(QString)> finished;
private:
    QTimer timer;QString body;QDateTime now;double lon=0,lat=0;int remaining=0,step=1;
    void next(){
        const auto date=now.date();const auto clock=now.time();
        auto at=Astronomy_MakeTime(date.year(),date.month(),date.day(),clock.hour(),clock.minute(),clock.second());
        const auto target=Astronomy_BodyCode(body.toLatin1().constData());
        const auto observer=Astronomy_MakeObserver(lat,lon,0);
        const auto position=Astronomy_Equator(target,&at,observer,EQUATOR_J2000,ABERRATION);
        const auto apparent=Astronomy_Equator(target,&at,observer,EQUATOR_OF_DATE,ABERRATION);
        auto emission=Astronomy_AddDays(at,-position.dist/C_AUDAY);
        const auto axis=Astronomy_RotationAxis(target,&emission);
        if(position.status!=ASTRO_SUCCESS||apparent.status!=ASTRO_SUCCESS||axis.status!=ASTRO_SUCCESS){
            finished("此时刻的天体位置计算失败");return;
        }
        const auto sky=Astronomy_Horizon(&at,observer,apparent.ra,apparent.dec,REFRACTION_NONE);
        const double ra=axis.ra*HOUR2RAD,dec=axis.dec*DEG2RAD;
        const auto& v=position.vec;
        const double u=std::sin(ra)*v.x-std::cos(ra)*v.y;
        const double t=std::sin(dec)*(std::cos(ra)*v.x+std::sin(ra)*v.y)-std::cos(dec)*v.z;
        const double bearing=std::atan2(t,u)*RAD2DEG;
        auto west=[bearing](double spin){return std::fmod(std::fmod(spin-bearing,360.)+360.,360.);};
        EphemerisRow row{now,body,{}, {},sky.altitude,lon,lat};
        if(target==BODY_JUPITER){
            row.cm["CM I"]=west(67.1+877.90003539*emission.tt);
            row.cm["CM II"]=west(43.3+870.27003539*emission.tt);
            row.cm["CM III"]=west(axis.spin);
        }else if(target==BODY_SATURN){row.cm["CM III"]=west(axis.spin);row.cm["CM I"]=west(227.2037+844.3*emission.tt);}
        else row.cm["CM"]=west(axis.spin);
        QStringList fields;for(auto i=row.cm.cbegin();i!=row.cm.cend();++i)fields<<i.key()+" = "+QString::number(i.value(),'f',2)+"°";
        fields<<"Alt. = "+QString::number(sky.altitude,'f',2)+"°";row.raw=fields.join("   ");received(row);
        if(--remaining==0)finished({});
        else{now=now.addSecs(step);timer.start(0);}
    }
};
}
QMdiSubWindow* Workspace::openEphemeris(const QVariantMap& preset,bool timeline){
    const auto& tool=timeline?ephemerisTableTool():ephemerisTool();
    auto* pane=new QWidget;auto* box=new QVBoxLayout(pane);auto* form=new QFormLayout;box->addLayout(form);
    auto* body=new QComboBox;body->setObjectName("wjBody");
    const QStringList names{"木星","土星","火星","天王星","海王星","金星","水星","月球","太阳"};
    const QStringList ids{"Jupiter","Saturn","Mars","Uranus","Neptune","Venus","Mercury","Moon","Sun"};
    for(int i=0;i<ids.size();++i)body->addItem(names[i],ids[i]);
    body->setCurrentIndex(qMax(0,body->findData(preset.value("body","Jupiter"))));form->addRow("天体",body);
    auto* utc=new QDateTimeEdit;utc->setTimeZone(QTimeZone::utc());utc->setObjectName("wjUtc");
    const auto stamp=preset.value("utc").toString();
    const auto time=QDateTime::fromString(stamp.left(19)+"Z",Qt::ISODate);
    utc->setDateTime(time.isValid()?time.toUTC():QDateTime::currentDateTimeUtc());
    utc->setDisplayFormat("yyyy-MM-dd HH:mm:ss");utc->setCalendarPopup(true);form->addRow("观测时刻 UTC",utc);
    Field longitude{"longitude","地理经度（东经为正）",0.,-180,180,3},latitude{"latitude","地理纬度（北纬为正）",0.,-90,90,3};
    auto* lon=new ParameterControl(longitude,preset.value("longitude",0),pane);
    auto* lat=new ParameterControl(latitude,preset.value("latitude",0),pane);
    form->addRow(longitude.label,lon);form->addRow(latitude.label,lat);
    ParameterControl *count=nullptr,*seconds=nullptr;
    if(timeline){
        count=new ParameterControl({"rows","时刻数量",12.,1,1440},preset.value("rows",12),pane);
        seconds=new ParameterControl({"cadence","相邻时刻间隔（秒）",60.,1,86400},preset.value("cadence",60),pane);
        form->addRow("时刻数量",count);form->addRow("相邻时刻间隔（秒）",seconds);
    }
    auto* table=new QTableWidget(0,6,pane);table->setObjectName("wjTable");
    table->setHorizontalHeaderLabels({"UTC","CM (°)","CM I (°)","CM II (°)","CM III (°)","高度 (°)"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    if(timeline)box->addWidget(table,1);else table->hide();
    auto* result=new QPlainTextEdit;result->setReadOnly(true);result->setObjectName("wjResult");box->addWidget(result,timeline?0:1);
    if(timeline)result->setMaximumHeight(62);
    auto* projection=new QHBoxLayout;box->addLayout(projection);
    auto* system=new QComboBox;system->setObjectName("wjSystem");projection->addWidget(system);
    auto* map=new QPushButton("将中央经线带入投影…");map->setObjectName("wjMap");map->setEnabled(false);projection->addWidget(map);
    auto* csv=new QPushButton("导出时间表 CSV…",pane);csv->setObjectName("wjCsv");csv->setEnabled(false);if(timeline)projection->addWidget(csv);else csv->hide();
    projection->addStretch();
    auto* row=new QHBoxLayout;box->addLayout(row);auto* pinButton=new QPushButton("保存为桌面图标…");row->addWidget(pinButton);row->addStretch();
    auto* stop=new QPushButton("停止");stop->setObjectName("wjStop");stop->setEnabled(false);
    if(timeline)row->addWidget(stop);else{stop->setParent(pane);stop->hide();}
    auto* run=new QPushButton(timeline?"计算时间表":"计算星历");run->setObjectName("wjRun");row->addWidget(run);
    auto* w=area->addSubWindow(pane);w->setAttribute(Qt::WA_DeleteOnClose);w->setWindowTitle(tool.name);w->resize(timeline?670:545,timeline?545:380);w->show();
    auto capture=[=]{QVariantMap p{{"body",body->currentData()},{"utc",utc->dateTime().toUTC().toString(Qt::ISODate)},{"longitude",lon->value()},{"latitude",lat->value()}};
        if(timeline){p["rows"]=count->value();p["cadence"]=seconds->value();}return p;};
    new FormState(w,tool.id,capture);
    connect(pinButton,&QPushButton::clicked,pane,[=,this,&tool]{bool ok=false;auto name=QInputDialog::getText(pane,"保存星历设置","图标名称",QLineEdit::Normal,tool.name,&ok);
        if(ok&&!name.trimmed().isEmpty()){auto params=capture();params.remove("utc");pin(tool,params,name.trimmed());}});
    auto rows=std::make_shared<QVector<EphemerisRow>>();
    auto refresh=[=]{
        const int i=table->currentRow();if(i<0||i>=rows->size()){map->setEnabled(false);return;}
        const auto previous=system->currentText();const auto& r=rows->at(i);
        system->clear();system->addItems(r.cm.keys());int choice=system->findText(previous);
        if(choice<0)choice=system->findText("CM III");system->setCurrentIndex(std::max(0,choice));map->setEnabled(!r.cm.isEmpty());
    };
    connect(table,&QTableWidget::itemSelectionChanged,pane,refresh);
    connect(map,&QPushButton::clicked,pane,[=,this]{
        const int i=table->currentRow();if(i<0||i>=rows->size())return;
        const auto key=system->currentText();const auto angle=rows->at(i).cm.value(key);
        openTool(*findTool("diskmap"),{{"meridian",std::fmod(std::fmod(angle,360.)+360.,360.)},{"cm-system",key}},selectedAsset());
    });
    if(timeline)connect(csv,&QPushButton::clicked,pane,[=]{
        auto path=QFileDialog::getSaveFileName(pane,"导出星历时间表",{},"CSV (*.csv)");if(path.isEmpty())return;
        QByteArray bytes="utc,body,observer_longitude_east_deg,observer_latitude_north_deg,cm_deg,cm_i_deg,cm_ii_deg,cm_iii_deg,altitude_deg\r\n";
        for(const auto& r:*rows){
            QStringList cells{r.utc.toString(Qt::ISODate),r.body,QString::number(r.longitude,'g',12),QString::number(r.latitude,'g',12)};
            for(const auto* key:{"CM","CM I","CM II","CM III"})cells<<(r.cm.contains(key)?QString::number(r.cm.value(key),'g',12):QString());
            cells<<QString::number(r.altitude,'g',12);bytes+=cells.join(',').toUtf8()+"\r\n";
        }
        QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())result->setPlainText(file.errorString());
        else result->setPlainText("已保存  "+path);
    });
    auto* worker=new EphemerisRun(pane);
    worker->received=[=](const EphemerisRow& data){
        const int index=int(rows->size());rows->push_back(data);
        table->insertRow(index);table->setItem(index,0,new QTableWidgetItem(data.utc.toString("yyyy-MM-dd HH:mm:ss")));
        int col=1;for(const auto* key:{"CM","CM I","CM II","CM III"}){
            if(data.cm.contains(key))table->setItem(index,col,new QTableWidgetItem(QString::number(data.cm.value(key),'g',10)));++col;
        }
        table->setItem(index,5,new QTableWidgetItem(QString::number(data.altitude,'g',10)));
        if(index==0)table->selectRow(index);refresh();
        result->setPlainText(data.body+"   "+data.utc.toString("yyyy-MM-dd HH:mm:ss 'UTC'")+"\n"+data.raw);
    };
    worker->finished=[=](QString error){
        run->setEnabled(true);stop->setEnabled(false);
        if(timeline)csv->setEnabled(!rows->isEmpty());
        if(!error.isEmpty())result->setPlainText(error);w->setProperty("completed",error.isEmpty());
    };
    connect(stop,&QPushButton::clicked,pane,[=]{worker->cancel();});
    connect(run,&QPushButton::clicked,pane,[=]{
        rows->clear();table->setRowCount(0);system->clear();map->setEnabled(false);if(timeline)csv->setEnabled(false);
        run->setEnabled(false);stop->setEnabled(true);w->setProperty("completed",false);result->setPlainText("正在计算…");
        worker->start(body->currentData().toString(),utc->dateTime(),lon->value().toDouble(),lat->value().toDouble(),
            timeline?count->value().toInt():1,timeline?seconds->value().toInt():1);
    });
    return w;
}
