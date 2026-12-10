#include "workspace.h"
#include "asset_input.h"
#include "image_view.h"
#include "preview_window.h"
#include "preview_pixels.h"
#include "process_job.h"
#include "tone_curve.h"
#include "workspace_state.h"
#include "core.h"
#include <QtWidgets>
#include <QtTest/QTest>
#include <iostream>

namespace {
void verify(bool ok,const QString& message){if(!ok)throw std::runtime_error(message.toStdString());}
template<class T>T* child(QObject* parent,const char* name){
    auto* item=parent->findChild<T*>(name);verify(item,QString("Missing control ")+name);return item;
}
void waitFor(auto f,const QString& message){verify(QTest::qWaitFor(f,30000),message);}
QImage linearImage(const QString& path){
    const auto pixels=sms::readImage(path.toStdWString());
    return previewPixels(pixels,{pixels.w,pixels.h}).convertToFormat(QImage::Format_RGB32);
}
void chooseRecipe(QAction* action,const QString& file){
    QTimer choose;int attempts=0;
    QObject::connect(&choose,&QTimer::timeout,&choose,[&]{
        auto* dlg=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if(!dlg)return;
        if(++attempts==30){dlg->reject();return;}
        if(!dlg->property("testDirectorySet").toBool()){
            dlg->setDirectory(QFileInfo(file).absolutePath());dlg->setProperty("testDirectorySet",true);return;
        }
        dlg->selectFile(QFileInfo(file).fileName());
        auto* edit=dlg->findChild<QLineEdit*>("fileNameEdit");if(edit)edit->setText(QFileInfo(file).fileName());
        QMetaObject::invokeMethod(dlg,"accept",Qt::QueuedConnection);
    });
    choose.start(120);action->trigger();choose.stop();verify(attempts>0&&attempts<30,"Recipe dialog did not accept selected path");
}
QVariantMap saved(QMdiSubWindow* w){
    for(auto* c:w->children())if(auto* state=dynamic_cast<FormState*>(c))return state->capture();
    return {};
}
}
void checkLinkedWorkbench(Workspace& host,const QDir& dir,const QString& first,const QString& second){
    const QDir shots(qEnvironmentVariable("PP_UI_SHOTS"));
    const bool capture=qEnvironmentVariableIsSet("PP_UI_SHOTS");
    if(capture)verify(shots.mkpath("."),"Cannot create screenshots directory");
    auto photograph=[&](const QString& name){
        if(capture){QApplication::processEvents();verify(host.grab().save(shots.filePath(name+".png")),"Could not capture "+name);}
    };
    host.resize(1420,900);host.show();host.openAsset(first);
    auto* area=host.findChild<QMdiArea*>();auto* search=child<QLineEdit>(&host,"processSearch");
    auto* tree=child<QTreeWidget>(&host,"processLibrary");
    auto fromTree=[&](QString id){
        search->setText(id);auto* item=tree->currentItem();verify(item&&item->data(0,Qt::UserRole)==id,"Tree selection "+id);
        tree->scrollToItem(item);emit tree->itemDoubleClicked(item,0);search->clear();return area->activeSubWindow();
    };
    auto* editor=fromTree("panel-psf");verify(editor->property("finishingWorkspace").toBool(),"PSF tree entry");
    auto* preview=dynamic_cast<PreviewWindow*>(child<QMdiSubWindow>(editor,"finishingPreview"));
    auto* picture=dynamic_cast<ImageView*>(child<QWidget>(preview,"previewPicture"));
    auto* list=child<QListWidget>(editor,"recipeSteps");auto* input=child<AssetInput>(editor,"input");
    auto loaded=[&]{waitFor([&]{return preview->property("loaded").toBool();},"Canvas did not finish");};
    auto frame=[&]{loaded();return picture->currentFrame().convertToFormat(QImage::Format_RGB32);};
    auto spin=[&](const char* name,double value){child<QDoubleSpinBox>(editor,name)->setValue(value);};
    auto* kernel=child<QWidget>(editor,"kernelPreview");
    spin("value_radius",5);spin("value_aperture",125);
    waitFor([&]{return kernel->property("rasterSize").toSize()==QSize(11,11);},"PSF raster");
    const auto raw=linearImage(first);
    verify(frame()==raw&&list->count()==1&&list->item(0)->checkState()==Qt::Unchecked,"Kernel changed main image");
    auto* tile=child<QLabel>(editor,"kernelRaster");const auto kernel125=tile->pixmap().toImage();
    spin("value_aperture",400);waitFor([&]{return tile->pixmap().toImage()!=kernel125;},"Kernel did not change");
    photograph("01-jupiter-psf");
    child<QPushButton>(editor,"useKernelForRl")->click();spin("value_iterations",2);const auto out400=frame();
    spin("value_aperture",125);const auto out125=frame();
    verify(out125!=out400&&out125!=raw&&out125.size()==raw.size(),"RL kernel comparison");
    verify(fromTree("wavelet")==editor,"Wavelet opened separate context");spin("value_hfGain",110);
    auto wave=frame();verify(wave!=out125,"Wavelet did not consume RL");
    verify(fromTree("stretch")==editor,"Stretch opened separate context");spin("value_mid",.31);auto total=frame();
    list->item(1)->setCheckState(Qt::Unchecked);auto without=frame();verify(without!=total,"Bypassed wavelet unchanged");
    list->setCurrentRow(0);spin("value_aperture",230);spin("value_aperture",360);spin("value_aperture",400);
    auto revised=frame();verify(revised!=without,"Upstream edits did not refresh downstream");
    child<QCheckBox>(preview,"compareOriginal")->setChecked(true);loaded();photograph("02-jupiter-chain");
    if(auto file=qEnvironmentVariable("PP_PACKAGE_WORKSPACE");!file.isEmpty()){
        QString error;verify(host.saveWorkspace(file,error),error);
    }
    auto* apply=child<QPushButton>(editor,"applyFinishing");verify(apply->isEnabled(),"Apply disabled");apply->click();
    waitFor([&]{return !editor->property("exportPath").toString().isEmpty();},"Formal chain");
    verify(linearImage(editor->property("exportPath").toString())==revised,"Full output differs from preview");
    verify(linearImage(first)==raw&&input->path()==first,"Preview or copy modified source");
    const auto snapshot=saved(editor);verify(snapshot["steps"].toList().size()==3,"Recipe missing steps");
    host.openAsset(second);input->setPath(second,true);auto secondFrame=frame();
    verify(secondFrame!=revised&&list->count()==3,"Material switch");
    input->setPath(first,true);verify(frame()==revised,"Switch back to first");
    child<QCheckBox>(preview,"compareOriginal")->setChecked(false);
    auto* mode=child<QComboBox>(editor,"processMode");
    if(mode->count()>1){const int was=mode->currentIndex(),to=was==0?1:0;
        mode->setCurrentIndex(to);emit mode->activated(to);
        auto* next=child<QComboBox>(editor,"processMode");next->setCurrentIndex(was);emit next->activated(was);
        verify(frame()==revised,"Mode switch lost parameters");
    }
    const auto transferred=saved(editor);auto* toContainer=child<QAction>(editor,"sendRecipe");toContainer->trigger();
    auto* container=area->activeSubWindow();auto data=saved(container);
    verify(data["source"]==first&&data["steps"].toList()==transferred["steps"].toList(),"Container lost recipe or source");
    child<QPushButton>(container,"editAsRecipe")->click();verify(area->activeSubWindow()==editor,"Returning recipe opened duplicate");
    verify(fromTree("color-calibrate")==editor,"White balance lost image context");
    child<QPushButton>(editor,"select-white-region")->click();loaded();
    const auto disk=picture->imageRect();const auto center=disk.center().toPoint();
    QTest::mousePress(picture,Qt::LeftButton,Qt::ShiftModifier,center-QPoint(12,12));
    QTest::mouseRelease(picture,Qt::LeftButton,Qt::ShiftModifier,center+QPoint(12,12));
    const auto balanced=frame();verify(balanced!=revised,"White sample did not change color");
    auto* order=editor->findChild<QWidget*>("recipePanel");
    for(auto* b:order->findChildren<QToolButton*>())if(b->accessibleName()=="上移步骤"){b->click();break;}
    verify(list->currentRow()==2&&frame()!=balanced,"Reordered white balance did not update downstream stretch");
    host.openAsset(second);
    auto* waveWindow=host.openTool(*findTool("wavelet"),{{"hfGain",115}},second);
    child<QPushButton>(waveWindow,"previewButton")->click();
    auto* stretchWindow=host.openTool(*findTool("stretch"),{{"mid",.36}},second);
    child<QPushButton>(stretchWindow,"previewButton")->click();
    PreviewWindow* joint=nullptr;
    for(auto* w:area->subWindowList())if(auto* v=dynamic_cast<PreviewWindow*>(w);v&&v->isVisible()&&v->editJoint->isVisibleTo(v))joint=v;
    verify(joint,"Missing cross-window preview");
    waitFor([&]{return joint->property("loaded").toBool();},"Combined independent windows");
    const auto jointPixels=dynamic_cast<ImageView*>(child<QWidget>(joint,"previewPicture"))->currentFrame().convertToFormat(QImage::Format_RGB32);
    child<QPushButton>(joint,"editJointRecipe")->click();auto* combined=area->activeSubWindow();
    verify(combined->property("finishingWorkspace").toBool()&&child<QListWidget>(combined,"recipeSteps")->count()==2,"Joint application lost steps");
    auto* commit=child<QPushButton>(combined,"applyFinishing");waitFor([&]{return commit->isEnabled();},"Joint formal action");commit->click();
    waitFor([&]{return !combined->property("exportPath").toString().isEmpty();},"Joint formal output");
    verify(linearImage(combined->property("exportPath").toString())==jointPixels,"Joint preview vs. official output");
    const auto moon=qEnvironmentVariable("PP_UI_MOON");
    if(!moon.isEmpty()){
        // Same source through both entrances; the science image for this optional native acceptance is NASA PIA00094.
        host.openAsset(moon);editor=fromTree("panel-psf");
        preview=dynamic_cast<PreviewWindow*>(child<QMdiSubWindow>(editor,"finishingPreview"));
        picture=dynamic_cast<ImageView*>(child<QWidget>(preview,"previewPicture"));list=child<QListWidget>(editor,"recipeSteps");
        input=child<AssetInput>(editor,"input");spin("value_radius",4);
        child<QPushButton>(editor,"useKernelForRl")->click();spin("value_iterations",2);loaded();
        const auto r=picture->imageRect();auto pos=[&](double x,double y){return QPointF(r.x()+x*r.width(),r.y()+y*r.height()).toPoint();};
        auto roi=[&](QPoint a,QPoint b){QTest::mousePress(picture,Qt::LeftButton,Qt::ShiftModifier,a);QTest::mouseMove(picture,b);QTest::mouseRelease(picture,Qt::LeftButton,Qt::ShiftModifier,b);};
        roi(pos(.26,.30),pos(.53,.60));child<QCheckBox>(preview,"previewRoi")->setChecked(true);loaded();
        fromTree("wavelet-layers");spin("value_layer-1",68);spin("value_layer-2",32);
        auto* inspect=child<QComboBox>(editor,"inspectStage");inspect->setCurrentIndex(inspect->findData("layer1"));const auto oneLayer=frame();
        inspect->setCurrentIndex(0);verify(frame()!=oneLayer,"Single layer check");
        auto* waveMode=child<QButtonGroup>(editor,"value_wavelet-mode");
        waveMode->button(1)->click();spin("value_gain-1",1.2);spin("value_gain-2",.45);
        spin("value_sharp-1",.6);spin("value_denoise-1",.42);const auto layered=frame();
        inspect->setCurrentIndex(inspect->findData("layer1"));verify(frame()!=layered,"RWV single-layer isolation");
        inspect->setCurrentIndex(0);
        fromTree("menu-median");loaded();
        roi(pos(.55,.51),pos(.83,.82));loaded();
        child<QCheckBox>(preview,"previewRoi")->setChecked(false);
        child<QCheckBox>(preview,"compareOriginal")->setChecked(true);loaded();
        fromTree("rl");loaded();child<QToolButton>(editor,"jointDetailControls")->click();
        const auto countBefore=list->count();spin("quick_hfGain",1.4);spin("quick_noise",.5);loaded();verify(list->count()==countBefore,"Joint controls added a duplicate wavelet");
        verify(saved(editor)["steps"].toList()[1].toMap()["values"].toMap()["gain-1"].toDouble()==1.4,"Joint RWV gain");
        photograph("03-copernicus-rl");
        picture->actualSize();loaded();const auto nativeView=preview->viewportState();verify(qFuzzyCompare(picture->zoom(),1.),"1:1 zoom");
        auto* loupe=child<QCheckBox>(preview,"detailLoupe");loupe->setChecked(true);QTest::mouseMove(picture,pos(.46,.5));
        child<QCheckBox>(preview,"compareOriginal")->setChecked(false);loaded();
        verify(preview->viewportState()==nativeView,"Compare changed native viewport");loupe->setChecked(false);picture->fit();
        fromTree("local-enhance");spin("value_iterations",1);child<QCheckBox>(editor,"linkUpstreamPsf")->click();loaded();
        list->item(0)->setCheckState(Qt::Unchecked);
        waitFor([&]{for(auto* msg:preview->findChildren<QLabel*>())if(msg->text().contains("上游反卷积已旁路"))return true;return false;},"Missing PSF silently replaced");
        verify(!child<QPushButton>(editor,"applyFinishing")->isEnabled(),"Invalid kernel chain accepted");
        list->item(0)->setCheckState(Qt::Checked);spin("value_iterations",0);spin("value_gain",90);loaded();
        child<QPushButton>(editor,"placeControlPoint")->click();loaded();
        QTest::mousePress(picture,Qt::LeftButton,Qt::NoModifier,pos(.56,.50));QTest::mouseMove(picture,pos(.69,.50));
        QTest::mouseRelease(picture,Qt::LeftButton,Qt::NoModifier,pos(.69,.50));loaded();
        verify(child<QDoubleSpinBox>(editor,"value_point-radius")->value()>15,"Point radius drag");
        inspect=child<QComboBox>(editor,"inspectStage");inspect->setCurrentIndex(inspect->findData("mask"));loaded();photograph("04-copernicus-mask");
        inspect->setCurrentIndex(0);child<QCheckBox>(preview,"compareOriginal")->setChecked(false);const auto result=frame();
        child<QPushButton>(editor,"applyFinishing")->click();waitFor([&]{return !editor->property("exportPath").toString().isEmpty();},"Moon apply");
        verify(result==linearImage(editor->property("exportPath").toString()),"Moon formal image");
        const auto file=dir.filePath("月面.pprecipe");const auto recipe=saved(editor)["steps"];
        chooseRecipe(child<QAction>(editor,"saveImageRecipe"),file);verify(QFileInfo::exists(file),"Recipe file not saved");
        list->item(0)->setCheckState(Qt::Unchecked);verify(frame()!=result,"Disabling saved upstream RL had no effect");
        chooseRecipe(child<QAction>(editor,"loadImageRecipe"),file);
        verify(saved(editor)["steps"]==recipe&&frame()==result,"Reloaded recipe diverged");
        const auto sibling=dir.filePath("月面第二幅.fits");
        auto other=sms::readImage(moon.toStdWString());for(auto& v:other.p)v*=.92f;sms::writeFits(sibling.toStdWString(),other);
        host.openAsset(sibling);auto* queue=child<QAction>(editor,"queueRecipe");queue->trigger();
        auto* batch=area->activeSubWindow();auto* queueList=child<QListWidget>(batch,"containerList");
        const auto count=queueList->count();verify(count==1,"Batch initial target");
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(sibling)});
        const QPoint at(3,3);QDragEnterEvent enter(at,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(queueList->viewport(),&enter);QDropEvent drop(at,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(queueList->viewport(),&drop);
        verify(queueList->count()==2,"Batch second image");child<QPushButton>(batch,"runBatchRecipe")->click();
        waitFor([&]{return child<QListWidget>(batch,"containerResults")->count()==2;},"Two-image batch");
        verify(linearImage(child<QListWidget>(batch,"containerResults")->item(0)->data(Qt::UserRole).toString())==result,"Batch/full mismatch");
        const auto secondOutput=child<QListWidget>(batch,"containerResults")->item(1)->data(Qt::UserRole).toString();
        input->setPath(sibling,true);verify(linearImage(secondOutput)==frame(),"Second queued image differs from its preview");
        area->setActiveSubWindow(editor);fromTree("imppg-points");loaded();
        waitFor([&]{auto* curve=editor->findChild<ToneCurve*>();return curve&&curve->toolTip().contains("上游");},"Curve input histogram");
        const auto previous=list->count();child<QAction>(editor,"suggestDetail")->trigger();
        waitFor([&]{return list->count()>previous;},"No suggestions on lunar relief");
        verify(list->item(previous)->text().contains("自动建议"),"Unmarked suggestions");
        loaded();child<QPushButton>(editor,"limitStepRegion")->click();loaded();roi(pos(.3,.3),pos(.6,.6));loaded();
        verify(saved(editor)["steps"].toList().last().toMap()["values"].toMap()["scope-width"].toInt()>0,"Suggestion scope ignored");
        const auto oldSize=editor->size();editor->resize(500,620);QApplication::processEvents();
        verify(qobject_cast<QSplitter*>(editor->widget())->orientation()==Qt::Vertical&&picture->isVisible(),"Narrow editor layout");
        editor->resize(oldSize);
    }
    std::cout<<"Native editor: kernel, tree, cumulative/copy, switching, bypass, container and image comparisons passed\n";
}

void checkLinkedHandoffs(Workspace& host,const QDir& dir,const QString& capture){
    host.resize(1360,860);host.show();auto* area=host.findChild<QMdiArea*>();
    auto json=[](const QString& path,QJsonObject record){QFile file(path);verify(file.open(QIODevice::WriteOnly),"Write record");file.write(QJsonDocument(record).toJson());};
    auto photo=[&](const QString& name){if(qEnvironmentVariableIsSet("PP_UI_SHOTS"))verify(host.grab().save(QDir(qEnvironmentVariable("PP_UI_SHOTS")).filePath(name+".png")),"Capture "+name);};
    auto runForm=[&](QString id,QString source,QVariantMap p={}){
        auto* w=host.openTool(*findTool(id),p,source);child<AssetInput>(w,"input")->setPath(source,true);
        child<QPushButton>(w,"run")->click();return w;
    };
    auto product=[&](QString id,QString origin){
        auto find=[&]()->QString{
            for(auto& path:host.assets()){
                const auto job=imageProducingJob(path);
                if(job["tool"]==id&&job["input"]==origin)return path;
            }
            return {};
        };
        waitFor([&]{return !find().isEmpty();},id+" did not publish");return find();
    };
    auto doc=[&](const QString& path){host.openAsset(path);auto* w=area->activeSubWindow();waitFor([&]{return w->property("loaded").toBool();},"Asset load "+path);return w;};
    const auto real=sms::readImage(capture.toStdWString());
    const auto cut=sms::crop(real,{83,80,80,80});
    const auto src=dir.filePath("木星裁区.fits");sms::writeFits(src.toStdWString(),cut);
    QJsonObject record{{"format","planetprocessing-disk-calibration/1"},{"source",src},{"width",80},{"height",80},{"cx",40},{"cy",40},
        {"arcsec_per_px",.28},{"north_clockwise_deg",17},{"pole_angle_deg",8},{"mirrored",true},{"equatorial_radius_px",35},{"apparent_polar_radius_px",30}};
    json(src+".geometry.json",record);
    auto* w=doc(src);child<QPushButton>(w,"openMeasurements")->click();auto* table=area->activeSubWindow();
    for(auto* b:table->findChildren<QPushButton*>())if(b->text()=="用于卫星测量"){b->click();break;}
    auto* sat=area->activeSubWindow();verify(saved(sat)["scale"].toDouble()==.28&&saved(sat)["north"].toDouble()==9&&saved(sat)["east"]=="顺时针 90°","Verified sky frame");
    auto* psf=host.openLibraryTool(*findTool("panel-psf"),src);child<QPushButton>(psf,"adoptDiskScale")->click();
    verify(child<QDoubleSpinBox>(psf,"value_sampling")->value()==.28,"PSF original scale");
    runForm("resize",src,{{"scale",200}});const auto twice=product("resize",src);
    auto* derived=host.openTool(*findTool("satellite-offset"),{},twice);child<QPushButton>(derived,"adoptDiskScale")->click();
    verify(saved(derived)["scale"].toDouble()==.14&&saved(derived)["north"].toDouble()==9,"Derived satellite scale");
    auto* grain=host.openLibraryTool(*findTool("panel-psf"),twice);child<QPushButton>(grain,"adoptDiskScale")->click();
    verify(child<QDoubleSpinBox>(grain,"value_sampling")->value()==.14,"Derived PSF scale");
    auto* unknown=host.openTool(*findTool("satellite-offset"),{},capture);verify(!child<QPushButton>(unknown,"adoptDiskScale")->isEnabled(),"Unrelated geometry");
    auto measure=[&](QString system,QString target,bool missing){
        const auto path=dir.filePath("纬带-"+system+".fits");sms::writeFits(path.toStdWString(),cut);
        QJsonArray rows{QJsonObject{{"latitude",12},{"degrees_per_day",2.75}},QJsonObject{{"latitude",-32},{"degrees_per_day",-4.25}}};
        json(path+".drift.json",{{"format","planetprocessing-drift-1"},{"kind",system=="II"?"average":"pair"},{"system",system},{"target",target},{"rows",rows}});
        child<QPushButton>(doc(path),"openMeasurements")->click();auto* measurement=area->activeSubWindow();
        auto* rowsTable=child<QTableWidget>(measurement,"measurementTable");
        for(int i=0;i<2;++i){
            rowsTable->selectRow(i);child<QPushButton>(measurement,"convertDriftRow")->click();
            auto* form=area->activeSubWindow();const auto args=saved(form);
            verify(args["system"]==system&&args["target"]==target&&args["latitude"].toDouble()==(i?-32:12)&&args["value"].toDouble()==(i?-4.25:2.75),"Drift row identity");
            if(missing)verify(args["direction"]=="待确认"&&args["reference-hours"].toDouble()==0&&args["equator-km"].toDouble()==0,"Invented constants");
            else{
                const double hours=8640./(system=="II"?870.27003539:877.90003539);
                verify(std::abs(args["reference-hours"].toDouble()-hours)<1.e-6,"Longitude system reference");
                if(!i){child<QPushButton>(form,"run")->click();product("longitude-rate",path);}
            }
            area->setActiveSubWindow(measurement);
        }
    };
    measure("I","木星",false);measure("II","木星",false);measure("自定义","其他",true);
    auto sequence=[&](QString name,const sms::Image& frame){
        const auto folder=dir.filePath(name);QDir().mkpath(folder);
        for(int i=0;i<4;++i){auto im=frame;if(name=="科学序列")for(auto& v:im.p)v*=float(1-.02*i);
            const auto framePath=QDir(folder).filePath(QString::number(i)+".fits");
            sms::writeFits(framePath.toStdWString(),im);
            if(name=="科学序列"){
                auto m=record;m["source"]=framePath;m["width"]=im.w;m["height"]=im.h;json(framePath+".geometry.json",m);
            }}
        return folder;
    };
    const auto science=sequence("科学序列",real),bad=sequence("不同尺寸",cut);
    const auto darks=sequence("暗场序列",sms::Image(real.w,real.h,1,.008f)),flats=sequence("平场序列",sms::Image(real.w,real.h,1,.8f));
    doc(science);doc(bad);
    runForm("dark",darks);const auto dark=product("dark",darks);
    runForm("flat",flats);const auto flat=product("flat",flats);
    runForm("hotpixels",dark);const auto defect=product("hotpixels",dark);
    QMdiSubWindow* calibrate=nullptr;
    for(const auto& pair:{qMakePair(QString("dark"),dark),qMakePair(QString("flat"),flat),qMakePair(QString("defect-map"),defect)}){
        auto* asset=doc(pair.second);auto* use=child<QPushButton>(asset,"useCalibrationProduct");verify(use->isVisibleTo(asset),"Auxiliary action");use->click();
        auto* dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());verify(dlg,"Scientific sequence chooser");
        auto* choices=child<QComboBox>(dlg,"scienceSequence");auto* attach=child<QPushButton>(dlg,"attachCalibration");
        verify(choices->currentData().toString().isEmpty()&&!attach->isEnabled(),"Multiple candidates preselected");
        choices->setCurrentIndex(choices->findData(bad));verify(!attach->isEnabled(),"Mismatched raster allowed");
        choices->setCurrentIndex(choices->findData(science));verify(attach->isEnabled(),"Accepted raster rejected");attach->click();calibrate=area->activeSubWindow();
        verify(child<AssetInput>(calibrate,"input")->path()==science&&child<FileParameter>(calibrate,("file_"+pair.first).toLatin1())->path()==pair.second,"Auxiliary role");
    }
    child<QPushButton>(calibrate,"run")->click();const auto calibrated=product("calibrate",science);
    const auto params=imageProducingJob(calibrated)["parameters"].toObject();
    verify(params["dark"]==dark&&params["flat"]==flat&&params["defect-map"]==defect,"Wrong official calibration inputs");
    runForm("drizzle",science,{{"drizzle","2"},{"bayer-mode","单色 / RGB"},{"ap-size",32},{"percent",100},{"stack-output","浮点 FITS（含可用 UTC）"}});
    const auto drizzled=product("drizzle",science);auto* sampled=host.openLibraryTool(*findTool("panel-psf"),drizzled);
    auto* useScale=child<QPushButton>(sampled,"adoptDiskScale");verify(useScale->isEnabled(),"Missing Drizzle sampling record");useScale->click();
    verify(child<QDoubleSpinBox>(sampled,"value_sampling")->value()==.14,"Unexpected 2x Drizzle scale");
    runForm("stack",science,{{"percent",100},{"ap-size",32},{"stack-output","浮点 FITS（含可用 UTC）"}});
    const auto stacked=product("stack",science);auto* fin=host.openLibraryTool(*findTool("stretch"),stacked);
    child<QDoubleSpinBox>(fin,"value_mid")->setValue(.38);
    auto* revisit=child<QAction>(fin,"revisitAlignment");verify(revisit->isEnabled(),"Stack provenance unavailable");revisit->trigger();
    auto* view=dynamic_cast<PreviewWindow*>(area->activeSubWindow());verify(view,"AP overlay did not open");
    auto* edit=host.findChild<QWidget*>("previewPicture");
    auto* canvas=dynamic_cast<ImageView*>(child<QWidget>(view,"previewPicture"));
    waitFor([&]{return view->property("apCount").toInt()>1&&view->property("loaded").toBool();},"AP markers");
    const auto n=view->property("apCount").toInt();
    const QFileInfo file(stacked);QFile report(file.dir().filePath(file.completeBaseName()+".json"));verify(report.open(QIODevice::ReadOnly),"Stack report");
    const auto points=QJsonDocument::fromJson(report.readAll()).object()["ap_boxes"].toArray();
    verify(n==points.size(),"Actual APs differ from saved stack");
    auto point=points.first().toArray();canvas->pointPicked({point[0].toInt(),point[1].toInt()},Qt::RightButton);
    verify(view->property("apCount").toInt()<n,"Could not remove AP");photo("05-stack-revisit");
    auto* raw=static_cast<QMdiSubWindow*>(nullptr);
    for(auto* item:area->subWindowList())if(item->widget()->property("returnRecipe").isValid())raw=item;
    verify(raw,"Source stacking form");view->close();area->setActiveSubWindow(raw);
    child<QPushButton>(raw,"run")->click();
    waitFor([&]{auto* w=area->activeSubWindow();return w&&w!=fin&&w->property("finishingWorkspace").toBool()&&child<AssetInput>(w,"input")->path()!=stacked
                &&w->findChild<QDoubleSpinBox*>("value_mid")&&w->findChild<QDoubleSpinBox*>("value_mid")->value()==.38;},"Revised stack did not return to recipe");
    auto* revised=area->activeSubWindow();auto* pair=child<QAction>(revised,"compareRestacked");verify(pair->isVisible(),"No restack comparison");pair->trigger();
    auto* comparison=area->activeSubWindow();
    auto* left=dynamic_cast<ImageView*>(child<QWidget>(comparison,"stackCompareLeft"));
    auto* right=dynamic_cast<ImageView*>(child<QWidget>(comparison,"stackCompareRight"));
    waitFor([&]{return left->property("loaded").toBool()&&right->property("loaded").toBool();},"Refined stack pair");
    auto compareFrame=[&](ImageView* shown,QMdiSubWindow* w,QString message){
        auto* preview=child<QMdiSubWindow>(w,"finishingPreview");
        waitFor([&]{return preview->property("loaded").toBool();},"Finishing preview for "+message);
        auto* image=dynamic_cast<ImageView*>(child<QWidget>(preview,"previewPicture"));
        auto a=shown->currentFrame().convertToFormat(QImage::Format_RGB32),b=image->currentFrame().convertToFormat(QImage::Format_RGB32);
        verify(a==b,message+QString(" · %1×%2 / %3×%4").arg(a.width()).arg(a.height()).arg(b.width()).arg(b.height()));
    };
    compareFrame(left,fin,"Previous stack differs from its live recipe");compareFrame(right,revised,"New stack differs from its live recipe");
    photo("06-restack-comparison");
    std::cout<<"Handoffs: native and 2x disk scales, sky orientation, row-specific drift, science calibration with dark/flat/defects, AP removal and restack passed\n";
}
