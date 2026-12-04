#include "stack_script_panel.h"

StackScriptPanel::StackScriptPanel(QWidget* parent):QWidget(parent){
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    auto* row=new QHBoxLayout;layout->addLayout(row);
    auto* presets=new QToolButton;presets->setText("载入预设");presets->setPopupMode(QToolButton::InstantPopup);
    auto* menu=new QMenu(presets);presets->setMenu(menu);row->addWidget(presets);row->addStretch();
    analyze=new QPushButton("仅分析帧质量");analyze->setObjectName("scriptAnalyze");row->addWidget(analyze);
    auto preset=[this,menu](QString title,QString target,QString selection,int percent,int ap,QString scale){
        menu->addAction(title,this,[=,this]{
            loadPreset({{"target",target},{"selection",selection},{"percent",percent},{"ap-size",ap},{"scale",scale},
                        {"edge-aps","启用"},{"expand","关闭"},
                        {"quality","gradient"},{"noise",4},{"top",0},{"ranking",QString()},{"aps",QString()}});
        });
    };
    preset("行星 · 全局择优","planet","全局排名选帧",30,48,"1");
    preset("月面／日面 · 局部择优","surface","对齐点局部择优",40,64,"1");
    preset("行星 · 1.5× Drizzle","planet","全局排名选帧",25,48,"1.5");
    auto* tabs=new QTabWidget;tabs->setObjectName("scriptStages");layout->addWidget(tabs);
    auto tab=[tabs](const QString& title){
        auto* page=new QWidget;auto* form=new QFormLayout(page);tabs->addTab(page,title);return form;
    };
    source=tab("素材与帧范围");quality=tab("帧质量与择优");stack=tab("对齐与叠加");
}
QFormLayout* StackScriptPanel::section(const QString& key) const{
    if(QStringList{"target","first","last","step"}.contains(key))return source;
    if(QStringList{"selection","quality","noise","ranking","percent","top"}.contains(key))return quality;
    return stack;
}
