#pragma once
#include <atomic>
#include <span>
#include <string_view>

namespace sms {
struct Shift;
enum class DrizzleKernel { Legacy, AutoGaussian, AutoSquare, Gaussian, Square };
DrizzleKernel parseDrizzleKernel(std::string_view name);
std::string_view drizzleKernelName(DrizzleKernel kernel);
bool gaussianDrizzle(DrizzleKernel kernel);

struct DrizzleProfile {
    bool gaussian;
    double parameter; // sigma or square drop width, in input pixels
    double weightCv;
    double minimumRelativeWeight;
};

DrizzleProfile drizzleProfile(DrizzleKernel kernel, double sigma, double pixfrac,
                              double scale, bool bayer, std::span<const Shift> shifts,
                              const std::atomic<bool>* cancelled, bool rotated = false);
}
