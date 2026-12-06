#pragma once
#include "native_filters.h"
#include <QJsonObject>
#include <optional>

struct SaturnOutline { double x,y,radius,northRadians; };
std::optional<SaturnOutline> fitSaturnOutline(const sms::Image& image,double ratio,double northRadians,bool useRingAxis,
                                             double fixedRadius=0);

struct SharedDiskCalibration { double celestialNorth,arcsecPerPixel; };
sms::Image observingOverlay(const sms::Image&,const Params&,const sms::Observation&,QJsonObject&,bool render=true,
                            const SharedDiskCalibration* shared=nullptr);
