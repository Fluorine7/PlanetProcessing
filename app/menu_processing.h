#pragma once
#include "compat_processing.h"
sms::Image menuImage(sms::Image image,const QString& command,const Params& parameters);
void importMeasurementTime(const QString& input,const QString& xml,sms::Observation& observation,QJsonObject* record);
Params measurementGeometry(const QString& input,const Params& settings);
