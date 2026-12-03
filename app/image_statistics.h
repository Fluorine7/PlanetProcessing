#pragma once
#include "core.h"
#include <QJsonObject>

QJsonObject imageStatistics(const sms::Image& image,sms::Rect region={});
sms::Image differenceImage(sms::Image input,const sms::Image& reference,const QString& mode,double gain,QJsonObject* record);
