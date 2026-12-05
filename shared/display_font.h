#pragma once
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>

inline QFont displayFont(int points){
    // The Windows offscreen plugin does not enumerate system CJK fonts.
    static const QString family=[]{
        if(QGuiApplication::platformName()=="offscreen"){
            QDir fonts(qEnvironmentVariable("WINDIR")+"/Fonts");
            for(const auto* file:{"msyh.ttc","msyhbd.ttc","segoeui.ttf","seguisym.ttf"})
                QFontDatabase::addApplicationFont(fonts.filePath(file));
        }
        return QStringLiteral("Microsoft YaHei UI");
    }();
    return QFont(family,points);
}
