#pragma once
#include "native_filters.h"
#include <QJsonObject>
#include <optional>

struct SaturnOutline { double x,y,radius,northRadians; };
std::optional<SaturnOutline> fitSaturnOutline(const sms::Image& image,double ratio,double northRadians,bool useRingAxis);

sms::Image observingOverlay(const sms::Image&,const Params&,const sms::Observation&,QJsonObject&,bool render=true);
