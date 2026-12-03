#pragma once
#include <QDir>
#include <QMap>
#include <QStringList>

using OriginalOptions=QMap<QString,QString>;
QStringList runOriginalStack(const QString& input,const QDir& job,const OriginalOptions&,const QString& exe);
QStringList runImppg(const QString& id,const QString& input,const QDir& job,const OriginalOptions&,const QString& exe);
QStringList originalImages(const QDir&,bool recursive=false);
QStringList runAstro(const QString& id,const QString& input,const QDir& job,const OriginalOptions&,const QString& exe);
