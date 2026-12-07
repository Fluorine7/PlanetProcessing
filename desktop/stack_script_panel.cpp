#include "stack_script_panel.h"

StackScriptPanel::StackScriptPanel(QWidget* parent):QWidget(parent){
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    auto* row=new QHBoxLayout;layout->addLayout(row);
    auto* presets=new QToolButton;presets->setText("载入预设");presets->setPopupMode(QToolButton::InstantPopup);
    auto* menu=new QMenu(presets);presets->setMenu(menu);
    auto* quick=new QPushButton("快速彩色叠加");quick->setObjectName("quickColorStack");
    quick->setToolTip("用原始 Bayer／彩色录像直接叠加，无需拆 LRGB。按对齐点保留 20%，输出浮点 FITS。");
    row->addWidget(quick);row->addWidget(presets);row->addStretch();
    connect(quick,&QPushButton::clicked,this,[this]{
        loadPreset({{"target","planet"},{"selection","对齐点局部择优"},{"percent",20},{"ap-size",48},{"scale","1"},
                    {"stack-output","浮点 FITS（含可用 UTC）"},{"top",0},{"aps",QString()},{"ranking",QString()},
                    {"edge-aps","启用"},{"expand","关闭"},{"quality","gradient"},{"noise",4},{"preview-range","自动抽样"}});
    });
    analyze=new QPushButton("仅分析帧质量");analyze->setObjectName("scriptAnalyze");row->addWidget(analyze);
    auto preset=[this,menu](QString title,QString target,QString selection,int percent,int ap,QString scale){
        menu->addAction(title,this,[=,this]{
            loadPreset({{"target",target},{"selection",selection},{"percent",percent},{"ap-size",ap},{"scale",scale},
                        {"edge-aps","启用"},{"expand","关闭"},
                        {"quality","gradient"},{"noise",4},{"top",0},{"ranking",QString()},{"aps",QString()},
                        {"drizzle-kernel","auto-gaussian"}});
        });
    };
    preset("行星 · 全局择优","planet","全局排名选帧",30,48,"1");
    preset("月面／日面 · 局部择优","surface","对齐点局部择优",40,64,"1");
    preset("行星 · 1.5× Drizzle","planet","全局排名选帧",25,48,"1.5");
    auto* tabs=new QTabWidget;tabs->setObjectName("scriptStages");layout->addWidget(tabs);
    auto tab=[tabs](const QString& title){
        auto* page=new QWidget;auto* form=new QFormLayout(page);
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(page);tabs->addTab(scroll,title);return form;
    };
    source=tab("素材与标定");quality=tab("质量与参考帧");stack=tab("对齐与叠加");corrections=tab("高级与校正");
}
QFormLayout* StackScriptPanel::section(const QString& key) const{
    if(QStringList{"target","first","last","step","preview-range","dark","flat","defect-map"}.contains(key))return source;
    if(QStringList{"selection","quality","noise","ranking","percent","top","reference","reference-auto","reference-center",
                   "double-reference","blur-x","blur-y","pre-gain"}.contains(key))return quality;
    if(QStringList{"field-rotation","rotation-endpoints","reverse-field-rotation","sigma-clip","sigma-passes",
                   "row-noise","column-noise","background-percentile","background-adu","extra-percentages","also-count",
                   "sharpen","sharp-raw-blend","normalize","normalize-rgb","rgb-align","transparency-recovery"}.contains(key))return corrections;
    return stack;
}
