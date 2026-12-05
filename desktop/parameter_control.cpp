#include "parameter_control.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QtWidgets>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <algorithm>
#include <cmath>

namespace {
class ParameterSlider final : public QSlider {
public:
    using QSlider::QSlider;
    std::function<void()> reset;
protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if(event->button()==Qt::LeftButton){reset();event->accept();}
        else QSlider::mouseDoubleClickEvent(event);
    }
};

// Long sequence ranges need useful slider travel for the first few hundred
// frames. Keep every integer available in the edit box, including end-frame -1.
QVector<qint64> coarseStops(qint64 lo,qint64 hi) {
    QVector<qint64> stops{lo,hi};
    if(hi-lo>1)stops<<lo+1<<hi-1;
    auto append=[&](qint64 limit,int sign){
        qint64 step=1;
        for(qint64 magnitude=0;magnitude<limit;magnitude+=step){
            const auto v=sign*magnitude;if(v>lo&&v<hi)stops<<v;
            if(magnitude>=100*step)step*=10;
        }
    };
    if(lo<0)append(-lo,-1);
    if(hi>0)append(hi,1);
    std::sort(stops.begin(),stops.end());stops.erase(std::unique(stops.begin(),stops.end()),stops.end());
    return stops;
}
}

ParameterControl::ParameterControl(const Field& field,const QVariant& initial,QWidget* parent):QWidget(parent) {
    auto* layout=new QHBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);
    if(field.key=="more-records"){
        auto* stored=new QLineEdit(initial.toString(),this);stored->hide();stored->setObjectName("value_"+field.key);auto* pick=new QPushButton;layout->addWidget(pick);
        connect(stored,&QLineEdit::textChanged,this,&ParameterControl::valueChanged);
        auto* clear=new QPushButton("清空");layout->addWidget(clear);
        auto caption=[=]{pick->setText(QString("选择漂移记录…（已选 %1）").arg(QJsonDocument::fromJson(stored->text().toUtf8()).array().size()));};
        caption();connect(stored,&QLineEdit::textChanged,this,caption);connect(clear,&QPushButton::clicked,this,[stored]{stored->setText("[]");});
        connect(pick,&QPushButton::clicked,this,[stored,this]{
            const auto files=QFileDialog::getOpenFileNames(this,"选择其他图像对的漂移记录",{},"漂移记录 (*.drift.json)");
            if(!files.isEmpty())stored->setText(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(files)).toJson(QJsonDocument::Compact)));
        });read=[stored]{return stored->text();};write=[stored](const QVariant& v){stored->setText(v.toString());};return;
    }
    if(field.key=="curve-points"||field.key=="track-points"){
        const bool track=field.key=="track-points";
        auto* stored=new QLineEdit(initial.toString(),this);stored->hide();stored->setObjectName("value_"+field.key);
        connect(stored,&QLineEdit::textChanged,this,&ParameterControl::valueChanged);
        auto* edit=new QPushButton(this);layout->addWidget(edit);
        auto caption=[=]{edit->setText((track?QString("编辑观测 · %1 个测量点…"):QString("编辑曲线 · %1 个控制点…")).arg(QJsonDocument::fromJson(stored->text().toUtf8()).array().size()));};
        caption();connect(stored,&QLineEdit::textChanged,this,caption);
        connect(edit,&QPushButton::clicked,this,[=,this]{
            QDialog dialog(this);dialog.setWindowTitle(track?"同一特征的时间与经度":"色调曲线");dialog.resize(620,380);
            auto* column=new QVBoxLayout(&dialog);auto* grid=new QTableWidget(0,2);column->addWidget(grid);
            grid->setHorizontalHeaderLabels(track?QStringList{"距参考时刻（小时）","经度（°）"}:QStringList{"输入","输出"});grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            auto addRow=[&](double x,double y){
                int row=grid->rowCount();grid->insertRow(row);
                for(int i=0;i<2;++i)grid->setCellWidget(row,i,new ParameterControl({i?"y":"x",grid->horizontalHeaderItem(i)->text(),i?y:x,track&&i?-36000.:0.,track?(i?36000.:876000.):1.,4},i?y:x,grid));
            };
            for(auto p:QJsonDocument::fromJson(stored->text().toUtf8()).array()){
                const auto pair=p.toArray();if(pair.size()==2)addRow(pair[0].toDouble(),pair[1].toDouble());
            }
            auto* row=new QHBoxLayout;column->addLayout(row);
            auto* add=new QPushButton("添加点");auto* remove=new QPushButton("移除所选点");row->addWidget(add);row->addWidget(remove);
            auto points=[&]{QList<QPair<double,double>> data;
                for(int i=0;i<grid->rowCount();++i)data.append({static_cast<ParameterControl*>(grid->cellWidget(i,0))->value().toDouble(),static_cast<ParameterControl*>(grid->cellWidget(i,1))->value().toDouble()});
                std::sort(data.begin(),data.end());return data;
            };
            connect(add,&QPushButton::clicked,&dialog,[&]{
                auto data=points();double x=.5,y=.5,gap=0;
                for(int i=1;i<data.size();++i)if(data[i].first-data[i-1].first>gap){
                    gap=data[i].first-data[i-1].first;x=data[i-1].first+gap/2;y=(data[i].second+data[i-1].second)/2;
                }
                if(track){x=data.isEmpty()?0:data.last().first+1;y=data.isEmpty()?0:data.last().second;}
                addRow(x,y);grid->selectRow(grid->rowCount()-1);
            });
            connect(remove,&QPushButton::clicked,&dialog,[&]{if(grid->currentRow()>=0)grid->removeRow(grid->currentRow());});
            auto* error=new QLabel;column->addWidget(error);auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);column->addWidget(buttons);
            connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
                auto data=points();if(data.size()<2||(!track&&(data.front().first!=0||data.back().first!=1))){error->setText(track?"请至少输入两个不同时刻的测量。":"请保留横坐标 0 和 1 两个端点。");return;}
                QJsonArray result;double previous=-1;
                for(auto [x,y]:data){if(x==previous){error->setText("两个控制点不能使用相同的输入值。");return;}result.append(QJsonArray{x,y});previous=x;}
                stored->setText(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));dialog.accept();
            });
            dialog.exec();
        });
        read=[stored]{return stored->text();};write=[stored](const QVariant& v){stored->setText(v.toString());};return;
    }
    if(field.multiple){
        auto* group=new QWidget(this);group->setObjectName("value_"+field.key);
        auto* options=new QHBoxLayout(group);options->setContentsMargins(0,0,0,0);options->setSpacing(8);
        const auto choices=field.choices;
        const auto separator=field.selectionSeparator;
        QList<QCheckBox*> boxes;
        for(int i=0;i<choices.size();++i){
            auto* box=new QCheckBox(field.choiceLabels.value(i,choices[i]),group);
            box->setAccessibleName(field.label+" · "+box->text());boxes.append(box);options->addWidget(box);
            connect(box,&QCheckBox::toggled,this,&ParameterControl::valueChanged);
        }
        options->addStretch();layout->addWidget(group,1);setFocusProxy(boxes.front());
        read=[boxes,choices,separator]{
            QStringList selected;
            for(int i=0;i<boxes.size();++i)if(boxes[i]->isChecked())selected<<choices[i];
            return selected.join(separator);
        };
        write=[this,boxes,choices,separator](const QVariant& value){
            const auto selected=value.toString().split(separator,Qt::SkipEmptyParts);
            bool changed=false;
            for(int i=0;i<boxes.size();++i){
                const bool checked=selected.contains(choices[i]);
                changed|=checked!=boxes[i]->isChecked();
                const QSignalBlocker block(boxes[i]);boxes[i]->setChecked(checked);
            }
            if(changed)emit valueChanged();
        };
        write(initial);return;
    }
    if(!field.choices.isEmpty()){
        const auto choices=field.choices;
        const int savedIndex=int(choices.indexOf(initial.toString()));
        const int defaultIndex=qMax(0,int(choices.indexOf(field.initial.toString())));
        const int currentIndex=savedIndex>=0?savedIndex:defaultIndex;
        if(choices.size()<=4){
            auto* group=new QButtonGroup(this);
            group->setObjectName("value_"+field.key);
            for(int row=0;row<choices.size();++row){
                const auto label=field.choiceLabels.value(row,choices[row]);
                auto* radio=new QRadioButton(label,this);
                radio->setAccessibleName(field.label+" · "+label);
                if(label!=choices[row])radio->setToolTip(choices[row]);
                group->addButton(radio,row);layout->addWidget(radio);
            }
            layout->addStretch();
            group->button(currentIndex)->setChecked(true);
            setFocusProxy(group->checkedButton());
            connect(group,&QButtonGroup::idToggled,this,[this,group](int id,bool checked){
                if(checked){setFocusProxy(group->button(id));emit valueChanged();}
            });
            read=[group,choices]{return choices.value(group->checkedId());};
            write=[group,choices](const QVariant& value){
                if(auto* option=group->button(int(choices.indexOf(value.toString()))))option->setChecked(true);
            };
            return;
        }
        auto* box=new QComboBox(this);
        box->setObjectName("value_"+field.key);box->setAccessibleName(field.label);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(8);
        for(qsizetype row=0;row<field.choices.size();++row){
            const auto& value=field.choices[row];
            box->addItem(field.choiceLabels.value(row,value),value);
        }
        box->setCurrentIndex(currentIndex);
        box->setToolTip(box->currentText());
        connect(box,&QComboBox::currentTextChanged,box,&QComboBox::setToolTip);
        connect(box,&QComboBox::currentIndexChanged,this,&ParameterControl::valueChanged);
        layout->addWidget(box);setFocusProxy(box);
        read=[box]{return box->currentData();};
        write=[box](const QVariant& value){
            const int row=box->findData(value.toString());
            if(row>=0)box->setCurrentIndex(row);
        };
        return;
    }
    if(field.initial.metaType().id()==QMetaType::QString){
        auto* edit=new QLineEdit(initial.toString(),this);
        edit->setObjectName("value_"+field.key);edit->setAccessibleName(field.label);
        if(field.key=="utc")edit->setPlaceholderText("YYYY-MM-DDThh:mm:ssZ");
        layout->addWidget(edit);setFocusProxy(edit);
        connect(edit,&QLineEdit::textChanged,this,&ParameterControl::valueChanged);
        read=[edit]{return edit->text();};
        write=[edit](const QVariant& value){edit->setText(value.toString());};
        return;
    }
    auto* slider=new ParameterSlider(Qt::Horizontal,this);
    slider->setObjectName("slider_"+field.key);slider->setAccessibleName(field.label);
    slider->setMinimumWidth(80);slider->setToolTip("双击滑条恢复默认值");layout->addWidget(slider,1);
    auto* box=new QDoubleSpinBox;
    box->setObjectName("value_"+field.key);box->setAccessibleName(field.label);
    box->setDecimals(field.decimals);box->setRange(field.minimum,field.maximum);
    const int units=int(std::pow(10,field.decimals));
    box->setSingleStep(1./units);box->setKeyboardTracking(false);box->setMinimumWidth(92);
    box->setValue(initial.toDouble());
    const qint64 lo=qRound64(field.minimum*units),hi=qRound64(field.maximum*units);
    const bool coarse=hi-lo>INT_MAX||(field.decimals==0&&hi-lo>10000);
    const auto stops=coarse?coarseStops(lo,hi):QVector<qint64>{};
    slider->setRange(0,stops.isEmpty()?int(hi-lo):int(stops.size())-1);
    auto sync=[slider,units,lo,stops](double v){
        const auto tick=qRound64(v*units);
        int index;
        if(stops.isEmpty())index=int(tick-lo);
        else{
            auto next=std::lower_bound(stops.begin(),stops.end(),tick);
            if(next!=stops.begin() && (next==stops.end() || tick-*(next-1)<=*next-tick))--next;
            index=int(next-stops.begin());
        }
        const QSignalBlocker guard(slider);slider->setValue(index);
    };
    connect(slider,&QSlider::valueChanged,box,[box,lo,units,stops](int index){
        box->setValue(double(stops.isEmpty()?lo+index:stops[index])/units);
    });
    connect(box,&QDoubleSpinBox::valueChanged,slider,sync);sync(box->value());
    connect(box,&QDoubleSpinBox::valueChanged,this,&ParameterControl::valueChanged);
    slider->reset=[box,def=field.initial.toDouble()]{box->setValue(def);};
    layout->addWidget(box);setFocusProxy(box);
    read=[box]{box->interpretText();return box->value();};
    write=[box](const QVariant& v){box->setValue(v.toDouble());};
}
