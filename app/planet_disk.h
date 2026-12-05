#pragma once
#include "core.h"
#include <QJsonObject>
#include <QMap>

using Params=QMap<QString,QString>;
double number(const Params&,const QString& name,double initial,double low,double high);
sms::Image planetImage(sms::Image image,const QString& op,const Params&,sms::Observation&,QJsonObject* measurement);
sms::Image derotateStack(const QString& source,const Params&,QJsonObject& measurement);
QJsonObject derotateWindows(const QString& source,const QString& output,const Params&);
QJsonObject planetAtlas(const QString& source,const QString& directory,const Params&);
