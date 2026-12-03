#pragma once
#include "planet_disk.h"
sms::Image registerImage(sms::Image moving,const sms::Image& reference,const Params&,QJsonObject* record);
sms::Image combineRgb(sms::Image red,const Params&,sms::Observation&,QJsonObject* record);
