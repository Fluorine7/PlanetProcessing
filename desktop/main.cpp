#include "workspace.h"
#include "appearance.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QTimer>

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    app.setOrganizationName("PlanetProcessing");
    app.setApplicationName("PlanetProcessing");
    app.setApplicationVersion(PP_VERSION);
    applyWorkspaceTheme(app);
    if(app.platformName()=="offscreen"){
        QDir fonts(qEnvironmentVariable("WINDIR")+"/Fonts");
        for(const auto* file:{"msyh.ttc","msyhbd.ttc","segoeui.ttf","seguisym.ttf"})
            QFontDatabase::addApplicationFont(fonts.filePath(file));
    }
    app.setFont(QFont("Microsoft YaHei UI",9));
    const bool test = app.arguments().value(1)=="--smoke";
    QTemporaryDir temporary;
    if(test && !temporary.isValid()) return 2;
    const QString config = test ? temporary.path() : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(config);
    Workspace window(QDir(config).filePath("workspace.ini"));
    if(test) {
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.show();
        QTimer::singleShot(0,&window,[&]{window.smoke(temporary.path());});
    } else {
        window.showMaximized();
        for(const auto& path : app.arguments().mid(1)) if(QFileInfo::exists(path)) window.openAsset(path);
    }
    return app.exec();
}
