#include "workspace.h"
#include "workspace_support.h"
#include "catalog_consolidation.h"
#include <QtWidgets>

void Workspace::setupProgramLibrary(){
    auto* dock=new QDockWidget("处理程序库",this);dock->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
    library=new QTreeWidget;library->setObjectName("processLibrary");library->setHeaderHidden(true);
    QMap<QString,QTreeWidgetItem*> groups;
    for(const auto& tool:containerTools()+scriptTools()+catalog()+observingTools()+QVector<Tool>{ephemerisTool(),ephemerisTableTool()}){
        if(isCompatibilityTool(tool.id))continue;
        const auto* family=modesFor(tool.id);
        if(family&&family->ids.first()!=tool.id)continue;
        if(!groups.contains(tool.group))groups[tool.group]=new QTreeWidgetItem(QStringList{tool.group});
        const auto name=family?family->title:tool.name;
        auto* item=new QTreeWidgetItem(groups[tool.group],{name});item->setData(0,Qt::UserRole,tool.id);item->setData(0,Qt::UserRole+1,tool.id);item->setIcon(0,glyph(tool));item->setToolTip(0,name);
    }
    const QStringList order{"素材与标定","图像几何","分析与叠加","锐化与降噪","亮度与背景","颜色与通道",
                            "图像分析与测量","行星测量与自转","时间序列","观测与天体图鉴","脚本","容器"};
    for(const auto& name:order)if(auto* group=groups.take(name))library->addTopLevelItem(group);
    library->addTopLevelItems(groups.values());
    auto* palette=new QWidget;auto* column=new QVBoxLayout(palette);column->setContentsMargins(4,4,4,4);column->setSpacing(4);
    auto* search=new QLineEdit;search->setObjectName("processSearch");search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索处理程序或模式（Ctrl+K）");search->setAccessibleName("搜索处理程序");
    auto* searchHint=new QLabel;searchHint->setObjectName("processSearchHint");searchHint->setTextFormat(Qt::PlainText);searchHint->setWordWrap(true);searchHint->hide();
    auto* quick=new QToolButton;quick->setObjectName("quickPrograms");quick->setText("常用与最近");
    quick->setCheckable(true);quick->setArrowType(Qt::RightArrow);quick->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto* quickTabs=new QTabWidget;quickTabs->hide();
    auto* favorites=new QListWidget;favorites->setObjectName("favoritePrograms");
    auto* recent=new QListWidget;recent->setObjectName("recentPrograms");
    quickTabs->addTab(favorites,"收藏");quickTabs->addTab(recent,"最近使用");
    auto resizeLibrary=[this,dock,quickTabs,favorites,recent]{
        const auto scale=interfaceScale();
        dock->setMinimumWidth(qRound(226*scale));
        library->setIndentation(qRound(14*scale));
        const auto iconSize=QSize(22,22)*scale;
        library->setIconSize(iconSize);
        favorites->setIconSize(iconSize);
        recent->setIconSize(iconSize);
        quickTabs->setMaximumHeight(qRound(160*scale));
    };
    connect(this,&Workspace::interfaceSizeChanged,dock,resizeLibrary);
    resizeLibrary();
    column->addWidget(quick);column->addWidget(quickTabs);
    column->addWidget(search);column->addWidget(searchHint);column->addWidget(library,1);
    auto populate=[](QListWidget* list,const QStringList& ids){
        list->clear();
        for(const auto& id:ids){
            const auto* tool=findTool(id);
            if(!tool)continue;
            auto* row=new QListWidgetItem(glyph(*tool),tool->name,list);
            row->setData(Qt::UserRole,id);row->setToolTip(tool->name);
        }
    };
    auto refreshQuick=[=,this]{
        populate(favorites,settings.value("favoriteTools").toStringList());
        populate(recent,recentItems("recentTools"));
    };
    connect(this,&Workspace::programHistoryChanged,palette,refreshQuick);
    connect(quick,&QToolButton::toggled,quickTabs,[=](bool open){
        quick->setArrowType(open?Qt::DownArrow:Qt::RightArrow);quickTabs->setVisible(open);
    });
    refreshQuick();
    library->expandAll();dock->setWidget(palette);addDockWidget(Qt::LeftDockWidgetArea,dock);
    auto* focusSearch=new QShortcut(QKeySequence("Ctrl+K"),this);
    connect(focusSearch,&QShortcut::activated,this,[dock,search]{dock->show();search->setFocus();search->selectAll();});
    connect(search,&QLineEdit::textChanged,this,[this,searchHint](const QString& value){
        const auto query=value.simplified();
        const auto words=query.split(' ',Qt::SkipEmptyParts);QTreeWidgetItem* first=nullptr;
        int bestOverall=0;
        for(int i=0;i<library->topLevelItemCount();++i){
            auto* group=library->topLevelItem(i);bool any=false;
            for(int j=0;j<group->childCount();++j){
                auto* item=group->child(j);const auto id=item->data(0,Qt::UserRole+1).toString();
                const auto* family=modesFor(id);int bestMode=0;
                const auto entryName=item->text(0);
                const bool entryMatch=query==entryName||query==programBaseName(entryName);
                for(const auto& mode:family?family->ids:QStringList{id}){
                    const auto* t=findTool(mode);if(!t)continue;
                    auto names=entryName+" "+t->name+" "+t->id+" "+t->command+" "+t->group;
                    if(t->id=="analyze")names+=" 帧质量分析 按已有质量排名导出 导出优质帧";
                    if(t->id=="disk-calibration")names+=" 盘面自动测量 自动定标 轮廓拟合 盘面定标与特征叠印 盘面轮廓与经纬网测量 盘面经纬度 diskgrid";
                    if(t->id=="derotate-windows")names+=" 木星滑窗自转叠加 赤道仪";
                    if(std::all_of(words.begin(),words.end(),[&](const auto& word){return names.contains(word,Qt::CaseInsensitive);})){
                        const bool exact=query.compare(programBaseName(t->name),Qt::CaseInsensitive)==0||
                            query.compare(t->name,Qt::CaseInsensitive)==0||query.compare(t->id,Qt::CaseInsensitive)==0;
                        const int score=exact?3:(entryMatch?2:1);
                        if(score>bestMode){item->setData(0,Qt::UserRole,mode);bestMode=score;}
                    }
                }
                item->setHidden(!bestMode);
                if(bestMode>bestOverall){first=item;bestOverall=bestMode;}
                if(bestMode)any=true;
            }
            group->setHidden(!any);if(any&&!words.isEmpty())group->setExpanded(true);
        }
        if(!words.isEmpty()){
            library->setCurrentItem(first);
            if(first){
                const auto* matched=findTool(first->data(0,Qt::UserRole).toString());
                searchHint->setText(matched&&matched->name!=first->text(0)?"回车打开："+first->text(0)+" → "+matched->name:QString());
                searchHint->setVisible(!searchHint->text().isEmpty());
            }else{
                searchHint->setText("没有匹配的处理程序");searchHint->show();
            }
        }else{
            searchHint->hide();
        }
    });
    connect(search,&QLineEdit::returnPressed,this,[this]{
        auto* item=library->currentItem();if(item&&!item->isHidden())if(auto* t=findTool(item->data(0,Qt::UserRole).toString()))openTool(*t);
    });
    connect(library,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* i,int){if(auto* t=findTool(i->data(0,Qt::UserRole).toString())) openTool(*t);});
    auto toolMenu=[this](const Tool* tool,QPoint position){
        if(!tool)return;
        const bool hasFavorite=settings.value("favoriteTools").toStringList().contains(tool->id);
        QMenu menu;menu.setObjectName("programLibraryMenu");
        auto* favorite=menu.addAction(hasFavorite?"取消收藏":"加入收藏",this,[this,id=tool->id,hasFavorite]{
            auto ids=settings.value("favoriteTools").toStringList();
            if(hasFavorite)ids.removeAll(id);else if(!ids.contains(id))ids.prepend(id);
            settings.setValue("favoriteTools",ids);
            emit programHistoryChanged();
        });
        favorite->setObjectName("toggleProgramFavorite");
        menu.addAction("固定到桌面",this,[this,tool]{pin(*tool,{},tool->name);});
        menu.exec(position);
    };
    library->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(library,&QTreeWidget::customContextMenuRequested,this,[this,toolMenu](QPoint p){
        if(auto* row=library->itemAt(p))
            toolMenu(findTool(row->data(0,Qt::UserRole).toString()),library->viewport()->mapToGlobal(p));
    });
    for(auto* list:{favorites,recent}){
        connect(list,&QListWidget::itemActivated,this,[this](QListWidgetItem* row){
            if(const auto* tool=findTool(row->data(Qt::UserRole).toString()))openTool(*tool);
        });
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(list,&QListWidget::customContextMenuRequested,this,[list,toolMenu](QPoint p){
            if(auto* row=list->itemAt(p))
                toolMenu(findTool(row->data(Qt::UserRole).toString()),list->viewport()->mapToGlobal(p));
        });
    }
}
