#include "workspace.h"
#include "workspace_support.h"
#include "workspace_icons.h"
#include "catalog_consolidation.h"
#include <QtWidgets>

QDockWidget* Workspace::setupProgramLibrary(){
    auto* dock=new QDockWidget("处理工具",this);
    dock->setObjectName("programDock");
    dock->setFeatures(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
    library=new QTreeWidget;
    library->setObjectName("processLibrary");
    library->setHeaderHidden(true);
    library->setTextElideMode(Qt::ElideRight);
    QMap<QString,QTreeWidgetItem*> groups;
    QTreeWidgetItem* individualStacking=nullptr;
    for(const auto& tool:containerTools()+scriptTools()+catalog()+observingTools()+QVector<Tool>{ephemerisTool(),ephemerisTableTool()}){
        if(isCompatibilityTool(tool.id))continue;
        const auto* family=modesFor(tool.id);
        if(family&&family->ids.first()!=tool.id)continue;
        auto category=tool.group;
        if(tool.id=="script-preprocess")category="素材与标定";
        if(tool.id=="script-derotation")category="行星测量与自转";
        if(!groups.contains(category)){
            auto* group=new QTreeWidgetItem(QStringList{category});
            group->setFlags(group->flags()&~Qt::ItemIsSelectable);
            groups[category]=group;
        }
        auto* parent=groups[category];
        if(tool.group=="分析与叠加"&&tool.id!="script-as4"){
            if(!individualStacking){
                individualStacking=new QTreeWidgetItem(parent,{"独立工具"});
                individualStacking->setFlags(individualStacking->flags()&~Qt::ItemIsSelectable);
            }
            parent=individualStacking;
        }
        const auto name=family?family->title:tool.name;
        auto* item=new QTreeWidgetItem(parent,{name});item->setData(0,Qt::UserRole,tool.id);item->setData(0,Qt::UserRole+1,tool.id);item->setIcon(0,glyph(tool));item->setToolTip(0,name);
    }
    auto addSection=[this,&groups](const QString& title,const QStringList& categories){
        auto* section=new QTreeWidgetItem(library,{title});
        section->setFlags(section->flags()&~Qt::ItemIsSelectable);
        for(const auto& name:categories)if(auto* group=groups.take(name))section->addChild(group);
        return section;
    };
    addSection("素材准备",{"素材与标定","图像几何"});
    if(auto* stack=groups.take("分析与叠加")){
        library->addTopLevelItem(stack);
        stack->setExpanded(true);
    }
    auto* finishingSection=addSection("图像精修",{"锐化与降噪","亮度与背景","颜色与通道"});
    auto* finishingEntry=new QTreeWidgetItem(QStringList{"图像精修工作台"});
    finishingSection->insertChild(0,finishingEntry);
    finishingEntry->setIcon(0,workspaceSymbol(WorkspaceIcon::Tool));
    auto updateFinishingEntry=[this,finishingEntry]{
        finishingEntry->setDisabled(!finishingAction->isEnabled());
        finishingEntry->setToolTip(0,finishingAction->toolTip());
    };
    connect(finishingAction,&QAction::changed,library,updateFinishingEntry);
    updateFinishingEntry();
    addSection("测量与观测",{"图像分析与测量","行星测量与自转","时间序列","观测与天体图鉴"});
    addSection("批处理",{"脚本","容器"});
    library->addTopLevelItems(groups.values());
    auto* palette=new QWidget;
    palette->setObjectName("programPanel");
    auto* column=new QVBoxLayout(palette);
    column->setContentsMargins(10,10,10,7);
    column->setSpacing(7);
    const QKeySequence searchKey(Qt::CTRL|Qt::Key_K);
    auto* search=new QLineEdit;search->setObjectName("processSearch");search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索工具或模式  "+searchKey.toString(QKeySequence::NativeText));
    search->setAccessibleName("搜索工具或模式");
    search->addAction(workspaceSymbol(WorkspaceIcon::Search,QPalette::PlaceholderText),QLineEdit::LeadingPosition);
    auto* searchHint=new QLabel;searchHint->setObjectName("processSearchHint");searchHint->setTextFormat(Qt::PlainText);searchHint->setWordWrap(true);searchHint->hide();
    auto* tabs=new QTabWidget;
    tabs->setObjectName("libraryTabs");
    tabs->setDocumentMode(true);
    tabs->tabBar()->setExpanding(true);
    tabs->addTab(library,"全部");
    auto* favorites=new QListWidget;favorites->setObjectName("favoritePrograms");
    auto* recent=new QListWidget;recent->setObjectName("recentPrograms");
    auto addListTab=[tabs](QListWidget* list,const QString& title,const QString& empty){
        auto* page=new QStackedWidget;
        auto* hint=new QLabel(empty);
        hint->setObjectName("toolListEmpty");
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        page->addWidget(hint);
        page->addWidget(list);
        tabs->addTab(page,title);
        return page;
    };
    auto* favoritePage=addListTab(favorites,"收藏","右键点击工具以加入收藏。");
    favoritePage->setObjectName("favoriteToolsPage");
    auto* recentPage=addListTab(recent,"最近","打开过的工具会显示在这里。");
    recentPage->setObjectName("recentToolsPage");
    auto resizeLibrary=[this,dock,favorites,recent]{
        const auto scale=interfaceScale();
        dock->setMinimumWidth(210+qMax(0,interfaceFontPixels-13)*10);
        library->setIndentation(qRound(15*scale));
        const auto iconSize=QSize(19,19)*scale;
        library->setIconSize(iconSize);
        favorites->setIconSize(iconSize);
        recent->setIconSize(iconSize);
        auto heading=library->font();
        heading.setWeight(QFont::DemiBold);
        const int groupHeight=qMax(29,QFontMetrics(heading).height()+9);
        for(int i=0;i<library->topLevelItemCount();++i){
            auto* group=library->topLevelItem(i);
            group->setFont(0,heading);
            group->setSizeHint(0,QSize(0,groupHeight));
        }
    };
    connect(this,&Workspace::interfaceSizeChanged,dock,resizeLibrary);
    resizeLibrary();
    column->addWidget(search);
    column->addWidget(searchHint);
    column->addWidget(tabs,1);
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
        favoritePage->setCurrentIndex(favorites->count()>0?1:0);
        recentPage->setCurrentIndex(recent->count()>0?1:0);
    };
    connect(this,&Workspace::programHistoryChanged,palette,refreshQuick);
    refreshQuick();
    dock->setWidget(palette);
    addDockWidget(Qt::LeftDockWidgetArea,dock);
    resizeDocks({dock},{244},Qt::Horizontal);
    auto* focusSearch=new QShortcut(searchKey,this);
    connect(focusSearch,&QShortcut::activated,this,[dock,search,tabs]{
        dock->show();tabs->setCurrentIndex(0);search->setFocus();search->selectAll();
    });
    connect(tabs,&QTabWidget::currentChanged,search,[search](int index){if(index!=0)search->clear();});
    connect(search,&QLineEdit::textChanged,this,[this,searchHint,tabs,finishingEntry,expanded=QSet<QTreeWidgetItem*>(),filtering=false]
            (const QString& value) mutable {
        const auto query=value.simplified();
        const auto words=query.split(' ',Qt::SkipEmptyParts);QTreeWidgetItem* first=nullptr;
        if(!words.isEmpty()){
            tabs->setCurrentWidget(library);
            if(!filtering){
                expanded.clear();
                for(QTreeWidgetItemIterator it(library);*it;++it)
                    if((*it)->isExpanded())expanded.insert(*it);
                filtering=true;
            }
        }
        QSet<QTreeWidgetItem*> visibleGroups;
        QList<QTreeWidgetItem*> headings;
        int bestOverall=0;
        const auto finishName=finishingEntry->text(0);
        const bool matchesFinish=std::all_of(words.cbegin(),words.cend(),[&](const auto& word){return finishName.contains(word);});
        finishingEntry->setHidden(!matchesFinish);
        if(matchesFinish){
            visibleGroups.insert(finishingEntry->parent());
            first=finishingEntry;
            bestOverall=query==finishName||query=="图像精修"||query=="精修"?3:1;
        }
        for(QTreeWidgetItemIterator it(library);*it;++it){
            auto* item=*it;const auto id=item->data(0,Qt::UserRole+1).toString();
            if(item==finishingEntry)continue;
            if(id.isEmpty()){headings.append(item);continue;}
            const auto* family=modesFor(id);int bestMode=0;
            const auto entryName=item->text(0);
            QStringList sections;
            for(auto* group=item->parent();group;group=group->parent())sections<<group->text(0);
            const auto categoryNames=sections.join(' ');
            const bool entryMatch=query==entryName||query==programBaseName(entryName);
            for(const auto& mode:family?family->ids:QStringList{id}){
                const auto* t=findTool(mode);if(!t)continue;
                auto names=entryName+" "+t->name+" "+t->id+" "+t->command+" "+t->group+" "+categoryNames;
                if(t->id=="analyze")names+=" 帧质量分析 按已有质量排名导出 导出优质帧";
                if(t->id=="disk-calibration")names+=" 盘面自动测量 自动定标 轮廓拟合 盘面定标与特征叠印 盘面轮廓与经纬网测量 盘面经纬度 diskgrid";
                if(t->id=="derotate-windows")names+=" 木星滑窗自转叠加 赤道仪";
                if(t->id=="script-as4")names+=" 序列分析与叠加 配准叠加 AS4";
                if(std::all_of(words.begin(),words.end(),[&](const auto& word){return names.contains(word,Qt::CaseInsensitive);})){
                    const bool exact=query.compare(programBaseName(t->name),Qt::CaseInsensitive)==0||
                        query.compare(t->name,Qt::CaseInsensitive)==0||query.compare(t->id,Qt::CaseInsensitive)==0;
                    const int score=exact?3:(entryMatch?2:1);
                    if(score>bestMode){item->setData(0,Qt::UserRole,mode);bestMode=score;}
                }
            }
            item->setHidden(!bestMode);
            if(bestMode>bestOverall){first=item;bestOverall=bestMode;}
            if(bestMode)for(auto* parent=item->parent();parent;parent=parent->parent())visibleGroups.insert(parent);
        }
        for(auto* group:headings){
            const bool visible=visibleGroups.contains(group);
            group->setHidden(!visible);
            if(visible&&!words.isEmpty())group->setExpanded(true);
            if(words.isEmpty()&&filtering)group->setExpanded(expanded.contains(group));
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
            if(filtering)library->setCurrentItem(nullptr);
            filtering=false;
            searchHint->hide();
        }
    });
    auto launch=[this](const QString& id){
        if(const auto* tool=findTool(id)){
            if(tool->id=="script-as4")openStackingWorkspace();
            else openLibraryTool(*tool);
        }
    };
    auto openEntry=[this,launch,finishingEntry](QTreeWidgetItem* item){
        if(!item||item->isHidden()||item->isDisabled())return;
        if(item==finishingEntry)finishingAction->trigger();
        else launch(item->data(0,Qt::UserRole).toString());
    };
    auto openSelection=[this,openEntry]{openEntry(library->currentItem());};
    connect(search,&QLineEdit::returnPressed,this,openSelection);
    connect(library,&QTreeWidget::itemDoubleClicked,this,openEntry);
    auto* openWithKeyboard=new QShortcut(library);
    openWithKeyboard->setKeys({QKeySequence(Qt::Key_Return),QKeySequence(Qt::Key_Enter)});
    openWithKeyboard->setContext(Qt::WidgetShortcut);
    connect(openWithKeyboard,&QShortcut::activated,this,openSelection);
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
        connect(list,&QListWidget::itemActivated,this,[launch](QListWidgetItem* row){
            launch(row->data(Qt::UserRole).toString());
        });
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(list,&QListWidget::customContextMenuRequested,this,[list,toolMenu](QPoint p){
            if(auto* row=list->itemAt(p))
                toolMenu(findTool(row->data(Qt::UserRole).toString()),list->viewport()->mapToGlobal(p));
        });
    }
    return dock;
}
