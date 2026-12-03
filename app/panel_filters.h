#pragma once
#include "planet_disk.h"
sms::Image panelFilter(sms::Image image,const QString& op,const Params& params);
sms::Image driftMeasurement(sms::Image image,const QString& op,const Params& params,const sms::Observation& observation,QJsonObject* record);
