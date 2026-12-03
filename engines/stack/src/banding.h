#pragma once
namespace sms {
struct Image;
void subtractBanding(Image& image,bool rows,float percentile,float target=-1);
}
