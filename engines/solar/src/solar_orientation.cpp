// Solar anchor registration ported from this user's PlanetCapture project.
// The matching geometry and rejection thresholds are shared; image storage is native float.
#include "solar.hpp"
#include <numbers>
#include <ranges>
namespace solar {
namespace {
constexpr double kCalibrationSolarMargin=1.12;
struct CalibrationMap {
    int size=0;std::vector<float> values,signedContrast,gray;
    std::vector<uint8_t> valid;double validFraction=0;
};
struct CalibrationAnchor {Point normalizedPosition;double strength=0;int kind=0;};
CalibrationMap calibrationFeatureMap(
    const Image& image)
{
    constexpr int size = 176;
    const auto rgba = resize(image,size,size);
    CalibrationMap result;
    result.size = size;
    result.values.assign(static_cast<std::size_t>(size * size), 0.0F);
    result.signedContrast.assign(static_cast<std::size_t>(size * size), 0.0F);
    result.gray.assign(static_cast<std::size_t>(size * size), 0.0F);
    result.valid.assign(static_cast<std::size_t>(size * size), 0U);

    // Use an edge/high-pass representation rather than absolute intensity.
    // Ground H-alpha images frequently differ from survey products in gamma,
    // limb darkening, tuning and even contrast polarity; gradients retain the
    // asymmetric active-region structure needed for orientation.
    std::vector<double> integral(
        static_cast<std::size_t>((size + 1) * (size + 1)), 0.0);
    std::vector<int> countIntegral(
        static_cast<std::size_t>((size + 1) * (size + 1)), 0);
    int validCount = 0;
    for (int y = 0; y < size; ++y) {
        double rowSum = 0.0;
        int rowCount = 0;

        for (int x = 0; x < size; ++x) {
            const auto index = static_cast<std::size_t>(y * size + x);
            const bool valid = std::isfinite(rgba.at(x,y));
            const double value = valid ? std::clamp(double(rgba.at(x,y))*255,0.,255.) : 0.;
            result.valid[index] = valid ? 1U : 0U;
            result.gray[index] = static_cast<float>(value / 255.0);
            if (valid) {
                rowSum += value;
                ++rowCount;
                ++validCount;
            }
            integral[static_cast<std::size_t>((y + 1) * (size + 1) + x + 1)] =
                integral[static_cast<std::size_t>(y * (size + 1) + x + 1)] + rowSum;
            countIntegral[static_cast<std::size_t>((y + 1) * (size + 1) + x + 1)] =
                countIntegral[static_cast<std::size_t>(y * (size + 1) + x + 1)] +
                rowCount;
        }
    }
    result.validFraction = validCount / static_cast<double>(size * size);
    const auto localMean = [&](int x, int y) -> std::optional<double> {
        constexpr int radius = 5;
        const int left = std::max(0, x - radius);
        const int right = std::min(size - 1, x + radius);
        const int top = std::max(0, y - radius);
        const int bottom = std::min(size - 1, y + radius);
        const int stride = size + 1;
        const double sum =
            integral[static_cast<std::size_t>((bottom + 1) * stride + right + 1)] -
            integral[static_cast<std::size_t>(top * stride + right + 1)] -
            integral[static_cast<std::size_t>((bottom + 1) * stride + left)] +
            integral[static_cast<std::size_t>(top * stride + left)];
        const int count =
            countIntegral[static_cast<std::size_t>((bottom + 1) * stride + right + 1)] -
            countIntegral[static_cast<std::size_t>(top * stride + right + 1)] -
            countIntegral[static_cast<std::size_t>((bottom + 1) * stride + left)] +
            countIntegral[static_cast<std::size_t>(top * stride + left)];
        const int area = (right - left + 1) * (bottom - top + 1);
        if (count < area * 0.55) return std::nullopt;
        return sum / static_cast<double>(count);
    };
    for (int y = 1; y + 1 < size; ++y) {
        for (int x = 1; x + 1 < size; ++x) {
            const auto index = static_cast<std::size_t>(y * size + x);
            const auto leftIndex = static_cast<std::size_t>(y * size + x - 1);
            const auto rightIndex = static_cast<std::size_t>(y * size + x + 1);
            const auto upIndex = static_cast<std::size_t>((y - 1) * size + x);
            const auto downIndex = static_cast<std::size_t>((y + 1) * size + x);
            if (!result.valid[index] || !result.valid[leftIndex] ||
                !result.valid[rightIndex] || !result.valid[upIndex] ||
                !result.valid[downIndex]) continue;
            const auto mean = localMean(x, y);
            if (!mean) continue;
            const double center = result.gray[index] * 255.0;
            const double gx = (result.gray[rightIndex] - result.gray[leftIndex]) * 255.0;
            const double gy = (result.gray[downIndex] - result.gray[upIndex]) * 255.0;
            const double laplacian = 4.0 * center -
                (result.gray[leftIndex] + result.gray[rightIndex] +
                 result.gray[upIndex] + result.gray[downIndex]) * 255.0;
            const double highPass = std::abs(center - *mean);
            const double feature = std::log1p(
                std::hypot(gx, gy) + 0.45 * std::abs(laplacian) + 0.30 * highPass);
            result.values[index] = static_cast<float>(feature);
            result.signedContrast[index] =
                static_cast<float>((center - *mean) / 255.0);
        }
    }
    return result;
}

std::vector<CalibrationAnchor>
calibrationAnchors(const CalibrationMap& map)
{
    std::vector<CalibrationAnchor> anchors;
    if (map.size < 32 || map.values.size() != map.signedContrast.size() ||
        map.values.size() != map.gray.size() ||
        map.values.size() != map.valid.size()) {
        return anchors;
    }
    const int size = map.size;
    const double center = size * 0.5 - 0.5;
    const double diskRadius = size / (2.0 * kCalibrationSolarMargin);
    const auto indexOf = [size](int x, int y) {
        return static_cast<std::size_t>(y * size + x);
    };
    struct Candidate {
        int x{};
        int y{};
        double response{};
        int kind{};
    };
    std::vector<double> responseDistribution;
    responseDistribution.reserve(static_cast<std::size_t>(size * size / 2));
    for (int y = 3; y + 3 < size; ++y) {
        for (int x = 3; x + 3 < size; ++x) {
            const double nx = (x - center) / diskRadius;
            const double ny = (y - center) / diskRadius;
            const double radiusSquared = nx * nx + ny * ny;
            if (radiusSquared >= 0.88 * 0.88 || radiusSquared <= 0.10 * 0.10) continue;
            if (!map.valid[indexOf(x, y)]) continue;
            responseDistribution.push_back(map.values[indexOf(x, y)]);
        }
    }
    if (!responseDistribution.empty()) {
        std::ranges::sort(responseDistribution);
        const auto thresholdIndex = static_cast<std::size_t>(std::floor(
            0.88 * static_cast<double>(responseDistribution.size() - 1)));
        const double threshold = std::max(0.12, responseDistribution[thresholdIndex]);
        std::vector<Candidate> candidates;
        for (int y = 4; y + 4 < size; ++y) {
            for (int x = 4; x + 4 < size; ++x) {
                const double nx = (x - center) / diskRadius;
                const double ny = (y - center) / diskRadius;
                const double radiusSquared = nx * nx + ny * ny;
                if (radiusSquared >= 0.88 * 0.88 || radiusSquared <= 0.10 * 0.10) continue;
                const auto index = indexOf(x, y);
                if (!map.valid[index]) continue;
                const double response = map.values[index];
                const double contrast = map.signedContrast[index];
                if (response < threshold || std::abs(contrast) < 0.006) continue;
                bool localMaximum = true;
                for (int oy = -3; oy <= 3 && localMaximum; ++oy) {
                    for (int ox = -3; ox <= 3; ++ox) {
                        if ((ox != 0 || oy != 0) &&
                            map.values[indexOf(x + ox, y + oy)] > response) {
                            localMaximum = false;
                            break;
                        }
                    }
                }
                if (localMaximum) {
                    candidates.push_back({x, y, response, contrast >= 0.0 ? 1 : -1});
                }
            }
        }
        std::ranges::sort(candidates, std::greater{}, &Candidate::response);
        const double maximumResponse = candidates.empty() ? 1.0 : candidates.front().response;
        int brightCount = 0;
        int darkCount = 0;
        for (const auto& candidate : candidates) {
            if ((candidate.kind > 0 && brightCount >= 18) ||
                (candidate.kind < 0 && darkCount >= 18)) {
                continue;
            }
            const Point point((candidate.x - center) / diskRadius,
                                (candidate.y - center) / diskRadius);
            const bool separated = std::ranges::all_of(anchors, [&](const auto& anchor) {
                const auto delta = anchor.normalizedPosition - point;
                return delta.x() * delta.x() + delta.y() * delta.y() >= 0.085 * 0.085;
            });
            if (!separated) continue;
            anchors.push_back({point,
                std::clamp(candidate.response / maximumResponse, 0.05, 1.0),
                candidate.kind});
            if (candidate.kind > 0) ++brightCount;
            else ++darkCount;
            if (anchors.size() >= 30) break;
        }
    }

    // Prominences are detected as angular peaks just outside the fitted limb.
    // Subtracting the median annulus response prevents the normal chromospheric
    // ring or a small radius error from becoming a false landmark everywhere.
    constexpr int angularBins = 180;
    std::vector<double> limbProfile(angularBins, 0.0);
    for (int bin = 0; bin < angularBins; ++bin) {
        const double angle = 2.0 * std::numbers::pi * bin / angularBins;
        double maximum = 0.0;
        for (double radius = 1.015; radius <= 1.105; radius += 0.012) {
            const int x = static_cast<int>(std::lround(center +
                std::cos(angle) * radius * diskRadius));
            const int y = static_cast<int>(std::lround(center +
                std::sin(angle) * radius * diskRadius));
            if (x >= 0 && x < size && y >= 0 && y < size) {
                if (!map.valid[indexOf(x, y)]) continue;
                maximum = std::max(maximum, static_cast<double>(map.gray[indexOf(x, y)]));
            }
        }
        limbProfile[bin] = maximum;
    }
    std::vector<double> smoothed(angularBins, 0.0);
    for (int bin = 0; bin < angularBins; ++bin) {
        for (int offset = -2; offset <= 2; ++offset) {
            smoothed[bin] += limbProfile[(bin + offset + angularBins) % angularBins];
        }
        smoothed[bin] /= 5.0;
    }
    auto sortedProfile = smoothed;
    std::ranges::sort(sortedProfile);
    const double baseline = sortedProfile[sortedProfile.size() / 2];
    std::vector<double> deviations;
    deviations.reserve(sortedProfile.size());
    for (const double value : smoothed) deviations.push_back(std::abs(value - baseline));
    std::ranges::sort(deviations);
    const double mad = deviations[deviations.size() / 2];
    const double prominenceThreshold = baseline + std::max(0.025, mad * 3.5);
    struct LimbCandidate {
        int bin{};
        double response{};
    };
    std::vector<LimbCandidate> limbCandidates;
    for (int bin = 0; bin < angularBins; ++bin) {
        if (smoothed[bin] < prominenceThreshold) continue;
        bool localMaximum = true;
        for (int offset = -4; offset <= 4; ++offset) {
            if (offset != 0 &&
                smoothed[(bin + offset + angularBins) % angularBins] > smoothed[bin]) {
                localMaximum = false;
                break;
            }
        }
        if (localMaximum) limbCandidates.push_back({bin, smoothed[bin] - baseline});
    }
    std::ranges::sort(limbCandidates, std::greater{}, &LimbCandidate::response);
    const double maximumLimbResponse = limbCandidates.empty()
        ? 1.0 : limbCandidates.front().response;
    int prominenceCount = 0;
    for (const auto& candidate : limbCandidates) {
        const double angle = 2.0 * std::numbers::pi * candidate.bin / angularBins;
        const Point point(std::cos(angle) * 1.035, std::sin(angle) * 1.035);
        const bool separated = std::ranges::all_of(anchors, [&](const auto& anchor) {
            if (anchor.kind != 2) return true;
            const auto delta = anchor.normalizedPosition - point;
            return delta.x() * delta.x() + delta.y() * delta.y() >= 0.14 * 0.14;
        });
        if (!separated) continue;
        anchors.push_back({point,
            std::clamp(candidate.response / maximumLimbResponse, 0.05, 1.0), 2});
        if (++prominenceCount >= 8) break;
    }
    return anchors;
}

double rotationCorrelation(
    const CalibrationMap& local, const CalibrationMap& reference,
    double degreesValue, bool mirrored)
{
    if (local.size < 16 || reference.size != local.size ||
        local.values.size() != reference.values.size() ||
        local.valid.size() != local.values.size() ||
        reference.valid.size() != reference.values.size()) {
        return -1.0;
    }
    const int size = local.size;
    const double diskRadius = size / (2.0 * kCalibrationSolarMargin);
    const double angle = degreesValue * std::numbers::pi / 180.0;
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    double sumLocal = 0.0;
    double sumReference = 0.0;
    double sumLocalSquared = 0.0;
    double sumReferenceSquared = 0.0;
    double sumProduct = 0.0;
    int count = 0;
    const auto sampleReference = [&](double x, double y) -> std::optional<double> {
        if (x < 0.0 || y < 0.0 || x >= size - 1.0 || y >= size - 1.0) {
            return std::nullopt;
        }
        const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, size - 2);
        const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, size - 2);
        const double fx = std::clamp(x - x0, 0.0, 1.0);
        const double fy = std::clamp(y - y0, 0.0, 1.0);
        const auto at = [&](int px, int py) {
            return static_cast<double>(reference.values[
                static_cast<std::size_t>(py * size + px)]);
        };
        const auto validAt = [&](int px, int py) {
            return reference.valid[static_cast<std::size_t>(py * size + px)] != 0U;
        };
        if (!validAt(x0, y0) || !validAt(x0 + 1, y0) ||
            !validAt(x0, y0 + 1) || !validAt(x0 + 1, y0 + 1)) {
            return std::nullopt;
        }
        return (1.0 - fy) * ((1.0 - fx) * at(x0, y0) + fx * at(x0 + 1, y0)) +
            fy * ((1.0 - fx) * at(x0, y0 + 1) + fx * at(x0 + 1, y0 + 1));
    };
    for (int y = 3; y < size - 3; ++y) {
        for (int x = 3; x < size - 3; ++x) {
            const double normalizedX = (x + 0.5 - size * 0.5) / diskRadius;
            const double normalizedY = (y + 0.5 - size * 0.5) / diskRadius;
            const double radiusSquared = normalizedX * normalizedX +
                                         normalizedY * normalizedY;
            // Exclude the symmetric limb and the mostly featureless center.
            if (radiusSquared > 0.86 * 0.86 || radiusSquared < 0.07 * 0.07) continue;
            const auto localIndex = static_cast<std::size_t>(y * size + x);
            if (!local.valid[localIndex]) continue;
            double referenceX = cosine * normalizedX + sine * normalizedY;
            const double referenceY = -sine * normalizedX + cosine * normalizedY;
            if (mirrored) referenceX = -referenceX;
            const double rx = referenceX * diskRadius + size * 0.5 - 0.5;
            const double ry = referenceY * diskRadius + size * 0.5 - 0.5;
            const auto b = sampleReference(rx, ry);
            if (!b) continue;
            const double a = local.values[localIndex];
            sumLocal += a;
            sumReference += *b;
            sumLocalSquared += a * a;
            sumReferenceSquared += *b * *b;
            sumProduct += a * *b;
            ++count;
        }
    }
    const int requiredSamples = local.validFraction < 0.70 ? 45 : 100;
    if (count < requiredSamples) return -1.0;
    const double covariance = sumProduct - sumLocal * sumReference / count;
    const double varianceLocal = sumLocalSquared - sumLocal * sumLocal / count;
    const double varianceReference = sumReferenceSquared -
                                     sumReference * sumReference / count;
    const double denominator = std::sqrt(std::max(0.0,
        varianceLocal * varianceReference));
    return denominator > 1.0e-9 ? covariance / denominator : -1.0;
}

OrientationResult estimateRotation(
    const Image& local, const Image& reference,const std::atomic_bool* cancel)
{
    const auto localFeatures = calibrationFeatureMap(local);
    const auto referenceFeatures = calibrationFeatureMap(reference);
    const auto localAnchors = calibrationAnchors(localFeatures);
    const auto referenceAnchors = calibrationAnchors(referenceFeatures);
    OrientationResult result;
    result.partialFrame = localFeatures.validFraction < 0.78;
    result.localAnchorCount = static_cast<int>(localAnchors.size());
    result.referenceAnchorCount = static_cast<int>(referenceAnchors.size());

    struct Pairing {
        std::size_t localIndex{};
        std::size_t referenceIndex{};
        double distance{};
        Point predicted;
    };
    struct Registration {
        double angle{};
        double score{-std::numeric_limits<double>::infinity()};
        double residual{std::numeric_limits<double>::infinity()};
        double coverage{};
        bool mirrored{};
        std::vector<Pairing> pairs;
    };
    const auto transform = [](const Point& point, double degreesValue, bool mirrored) {
        const double angle = degreesValue * std::numbers::pi / 180.0;
        const double cosine = std::cos(angle);
        const double sine = std::sin(angle);
        const double x = mirrored ? -point.x() : point.x();
        return Point(cosine * x - sine * point.y(),
                       sine * x + cosine * point.y());
    };
    const auto pairAt = [&](double angle, bool mirrored) {
        Registration registration;
        registration.angle = signedDegrees(angle);
        registration.mirrored = mirrored;
        struct PossiblePair {
            std::size_t localIndex{};
            std::size_t referenceIndex{};
            double distance{};
            Point predicted;
        };
        std::vector<PossiblePair> possible;
        for (std::size_t referenceIndex = 0;
             referenceIndex < referenceAnchors.size(); ++referenceIndex) {
            const auto& referenceAnchor = referenceAnchors[referenceIndex];
            const auto predicted = transform(referenceAnchor.normalizedPosition,
                                             registration.angle, mirrored);
            for (std::size_t localIndex = 0;
                 localIndex < localAnchors.size(); ++localIndex) {
                const auto& localAnchor = localAnchors[localIndex];
                if (localAnchor.kind != referenceAnchor.kind) continue;
                const auto delta = localAnchor.normalizedPosition - predicted;
                const double distance = std::hypot(delta.x(), delta.y());
                const double tolerance = localAnchor.kind == 2 ? 0.12 : 0.10;
                if (distance <= tolerance) {
                    possible.push_back({localIndex, referenceIndex, distance, predicted});
                }
            }
        }
        std::ranges::sort(possible, std::less{}, &PossiblePair::distance);
        std::vector<bool> usedLocal(localAnchors.size(), false);
        std::vector<bool> usedReference(referenceAnchors.size(), false);
        double weightedSquaredError = 0.0;
        double totalWeight = 0.0;
        double support = 0.0;
        for (const auto& candidate : possible) {
            if (usedLocal[candidate.localIndex] ||
                usedReference[candidate.referenceIndex]) {
                continue;
            }
            usedLocal[candidate.localIndex] = true;
            usedReference[candidate.referenceIndex] = true;
            registration.pairs.push_back({candidate.localIndex,
                candidate.referenceIndex, candidate.distance, candidate.predicted});
            const auto& localAnchor = localAnchors[candidate.localIndex];
            const auto& referenceAnchor = referenceAnchors[candidate.referenceIndex];
            const double weight = 0.35 + std::min(localAnchor.strength,
                                                  referenceAnchor.strength);
            weightedSquaredError += candidate.distance * candidate.distance * weight;
            totalWeight += weight;
            support += weight + (localAnchor.kind == 2 ? 0.20 : 0.0);
        }
        if (!registration.pairs.empty()) {
            registration.residual = std::sqrt(weightedSquaredError /
                                              std::max(1.0e-9, totalWeight));
        }
        for (std::size_t first = 0; first < registration.pairs.size(); ++first) {
            const auto& a = localAnchors[registration.pairs[first].localIndex].
                normalizedPosition;
            for (std::size_t second = first + 1;
                 second < registration.pairs.size(); ++second) {
                const auto& b = localAnchors[registration.pairs[second].localIndex].
                    normalizedPosition;
                registration.coverage = std::max(registration.coverage,
                                                  std::hypot(a.x() - b.x(),
                                                             a.y() - b.y()));
            }
        }
        registration.score = registration.pairs.size() * 1.8 + support +
            registration.coverage * 0.8 - registration.residual * 12.0;
        return registration;
    };

    std::vector<Registration> registrations;
    for (const bool mirrored : {false, true}) {
        checkCancel(cancel);
        for (const auto& localAnchor : localAnchors) {
            const double localRadius = std::hypot(localAnchor.normalizedPosition.x(),
                                                  localAnchor.normalizedPosition.y());
            for (const auto& referenceAnchor : referenceAnchors) {
                if (localAnchor.kind != referenceAnchor.kind) continue;
                const double referenceRadius = std::hypot(
                    referenceAnchor.normalizedPosition.x(),
                    referenceAnchor.normalizedPosition.y());
                const double radialTolerance = localAnchor.kind == 2 ? 0.10 : 0.14;
                if (std::abs(localRadius - referenceRadius) > radialTolerance) continue;
                const Point reflected(
                    mirrored ? -referenceAnchor.normalizedPosition.x()
                             : referenceAnchor.normalizedPosition.x(),
                    referenceAnchor.normalizedPosition.y());
                const double angle = signedDegrees(
                    (std::atan2(localAnchor.normalizedPosition.y(),
                                localAnchor.normalizedPosition.x()) -
                     std::atan2(reflected.y(), reflected.x())) *
                    180.0 / std::numbers::pi);
                registrations.push_back(pairAt(angle, mirrored));
            }
        }
    }
    std::ranges::sort(registrations, [](const Registration& left,
                                        const Registration& right) {
        if (left.score != right.score) return left.score > right.score;
        return left.residual < right.residual;
    });

    Registration bestRegistration;
    Registration runnerRegistration;
    if (!registrations.empty()) {
        bestRegistration = registrations.front();
        // Refine the rotation from all of the provisional one-to-one matches.
        double sumSine = 0.0;
        double sumCosine = 0.0;
        for (const auto& pairing : bestRegistration.pairs) {
            const auto& localAnchor = localAnchors[pairing.localIndex];
            auto referencePoint = referenceAnchors[pairing.referenceIndex].normalizedPosition;
            if (bestRegistration.mirrored) referencePoint.setX(-referencePoint.x());
            const double delta = std::atan2(localAnchor.normalizedPosition.y(),
                                            localAnchor.normalizedPosition.x()) -
                                 std::atan2(referencePoint.y(), referencePoint.x());
            const double weight = 0.35 + std::min(
                localAnchor.strength,
                referenceAnchors[pairing.referenceIndex].strength);
            sumSine += std::sin(delta) * weight;
            sumCosine += std::cos(delta) * weight;
        }
        if (std::abs(sumSine) + std::abs(sumCosine) > 1.0e-9) {
            bestRegistration = pairAt(
                std::atan2(sumSine, sumCosine) * 180.0 / std::numbers::pi,
                bestRegistration.mirrored);
        }
        runnerRegistration.score = -std::numeric_limits<double>::infinity();
        for (const auto& candidate : registrations) {
            const double separation = std::abs(signedDegrees(
                candidate.angle - bestRegistration.angle));
            if ((candidate.mirrored != bestRegistration.mirrored ||
                 separation >= 12.0) && candidate.score > runnerRegistration.score) {
                runnerRegistration = candidate;
            }
        }
    }
    const int matchedProminences = static_cast<int>(std::ranges::count_if(
        bestRegistration.pairs, [&](const Pairing& pairing) {
            return localAnchors[pairing.localIndex].kind == 2;
        }));
    const int matchedInterior = static_cast<int>(bestRegistration.pairs.size()) -
                                matchedProminences;
    result.matchedAnchorCount = static_cast<int>(bestRegistration.pairs.size());
    result.matchedProminenceCount = matchedProminences;
    result.anchorResidual = std::isfinite(bestRegistration.residual)
        ? bestRegistration.residual : 1.0;
    result.anchorUniqueness = std::isfinite(runnerRegistration.score)
        ? bestRegistration.score - runnerRegistration.score
        : bestRegistration.score;
    const double requiredCoverage = result.partialFrame ? 0.16 : 0.35;
    const double requiredResidual = result.partialFrame ? 0.070 : 0.085;
    const double requiredUniqueness = result.partialFrame ? 0.42 : 0.30;
    const bool anchorRegistrationReliable =
        result.matchedAnchorCount >= 3 &&
        (matchedInterior >= 3 ||
         (matchedInterior >= 2 && matchedProminences >= 1)) &&
        bestRegistration.coverage >= requiredCoverage &&
        result.anchorResidual <= requiredResidual &&
        result.anchorUniqueness >= requiredUniqueness;
    result.usedAnchors = anchorRegistrationReliable;

    if (anchorRegistrationReliable) {
        result.angleDegrees = bestRegistration.angle;
        result.mirrored = bestRegistration.mirrored;
        result.score = rotationCorrelation(localFeatures, referenceFeatures,
                                           result.angleDegrees, result.mirrored);
        // Landmark centroids can move by a few pixels after a mirrored frame is
        // resampled.  On a small or partially visible disc that translates to
        // slightly more than three degrees, so keep the refinement local but
        // do not let a good solution stick to the old +/-3 degree boundary.
        for (int step = -30; step <= 30; ++step) {
            const double candidate = bestRegistration.angle + step * 0.20;
            const double score = rotationCorrelation(localFeatures, referenceFeatures,
                                                     candidate, result.mirrored);
            if (score > result.score) {
                result.score = score;
                result.angleDegrees = candidate;
            }
        }
        auto finalPairing = pairAt(result.angleDegrees, result.mirrored);
        std::ranges::sort(finalPairing.pairs, std::less{}, &Pairing::distance);
        int brightNumber = 0;
        int darkNumber = 0;
        int prominenceNumber = 0;
        for (const auto& pairing : finalPairing.pairs) {
            const auto& localAnchor = localAnchors[pairing.localIndex];
            const std::wstring label = localAnchor.kind == 2 ? L"P"+std::to_wstring(++prominenceNumber) : localAnchor.kind > 0 ? L"B"+std::to_wstring(++brightNumber) : L"D"+std::to_wstring(++darkNumber);
            result.matches.push_back({localAnchor.normalizedPosition,
                transform(referenceAnchors[pairing.referenceIndex].normalizedPosition,
                          result.angleDegrees, result.mirrored),
                label, localAnchor.kind == 2});
            if (result.matches.size() >= 12) break;
        }
    }

    struct CorrelationCandidate {
        double angle{};
        double score{-1.0};
        bool mirrored{};
    };
    std::vector<CorrelationCandidate> coarse;
    CorrelationCandidate globalBest;
    for (const bool mirrored : {false, true}) {
        checkCancel(cancel);
        for (int angle = -180; angle < 180; angle += 3) {
            checkCancel(cancel);
            const double score = rotationCorrelation(
                localFeatures, referenceFeatures, angle, mirrored);
            coarse.push_back({static_cast<double>(angle), score, mirrored});
            if (score > globalBest.score) {
                globalBest = {static_cast<double>(angle), score, mirrored};
            }
        }
    }
    if (!anchorRegistrationReliable) {
        result.angleDegrees = globalBest.angle;
        result.score = globalBest.score;
        result.mirrored = globalBest.mirrored;
        for (int step = -15; step <= 15; ++step) {
            const double candidate = globalBest.angle + step * 0.20;
            const double score = rotationCorrelation(
                localFeatures, referenceFeatures, candidate, result.mirrored);
            if (score > result.score) {
                result.score = score;
                result.angleDegrees = candidate;
            }
        }
    }
    result.runnerUpScore = -1.0;
    for (const auto& candidate : coarse) {
        const double separation = std::abs(signedDegrees(
            candidate.angle - result.angleDegrees));
        if (candidate.mirrored != result.mirrored || separation >= 15.0) {
            result.runnerUpScore = std::max(result.runnerUpScore, candidate.score);
        }
    }
    result.ambiguityMargin = result.score - result.runnerUpScore;
    // Whole-disc correlation is retained only as a local sub-degree refinement.
    // It may prefer a false large-area texture peak, so automatic application
    // requires geometrically consistent, spatially distributed anchors.
    result.accepted = anchorRegistrationReliable && result.score >= 0.05;
    result.angleDegrees = signedDegrees(result.angleDegrees);
    return result;
}

}
OrientationResult estimateSolarOrientation(const Image& local,Disk ld,const Image& reference,Disk rd,const std::atomic_bool* cancel){
    if(!ld.valid||!rd.valid||ld.r<16||rd.r<16)throw std::runtime_error("Calibration needs a reliably detected complete solar disk");
    auto normalize=[](const Image& image,Disk disk){
        constexpr int n=224;Image result(n,n);double extent=disk.r*kCalibrationSolarMargin;
        for(int y=0;y<n;++y)for(int x=0;x<n;++x){
            double sx=disk.x+((x+.5)/n*2-1)*extent,sy=disk.y+((y+.5)/n*2-1)*extent;
            result.at(x,y)=sx<0||sy<0||sx>image.w-1||sy>image.h-1?std::numeric_limits<float>::quiet_NaN():sample(image,sx,sy);
        }return result;
    };
    return estimateRotation(normalize(local,ld),normalize(reference,rd),cancel);
}
}