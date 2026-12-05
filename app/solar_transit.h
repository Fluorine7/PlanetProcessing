#pragma once
#include "native_filters.h"
#include <QJsonObject>

QJsonObject searchSolarTransits(const QString& input,const QString& output,const Params&);
QJsonObject exportSolarTransit(const QString& input,const QString& output,const Params&);
