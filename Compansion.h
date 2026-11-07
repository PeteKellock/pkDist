#pragma once

#include <algorithm>
#include <cmath>

struct CompansionParameters
{
    double levelIndependence = 0.0;
    double attackMilliseconds = 5.0;
    double releaseMilliseconds = 150.0;
};

constexpr double compansionTargetPeak = 0.5;
constexpr double compansionDetectorFloor = 1.0e-4;
constexpr double compansionMinimumGain = 0.06309573444801933; // -24 dB
constexpr double compansionMaximumGain = 15.848931924611133;  // +24 dB

inline double compansionEnvelopeCoefficient (double milliseconds, double sampleRate) noexcept
{
    const auto safeMilliseconds = std::max (milliseconds, 0.001);
    const auto safeSampleRate = std::max (sampleRate, 1.0);
    return std::exp (-1.0 / (0.001 * safeMilliseconds * safeSampleRate));
}

inline double stereoLinkedPeak (float left, float right) noexcept
{
    return std::max (std::abs (static_cast<double> (left)),
                     std::abs (static_cast<double> (right)));
}

struct CompansionEnvelope
{
    double value = 0.0;

    void reset() noexcept { value = 0.0; }

    float nextGain (double peak, double levelIndependence,
                    double attackCoefficient, double releaseCoefficient) noexcept
    {
        if (! std::isfinite (peak) || peak < 0.0)
            peak = value;

        const auto alpha = peak > value ? attackCoefficient : releaseCoefficient;
        value = alpha * value + (1.0 - alpha) * peak;
        if (! std::isfinite (value) || value < 0.0)
            value = 0.0;

        const auto independence = std::isfinite (levelIndependence)
            ? std::clamp (levelIndependence, 0.0, 1.0) : 0.0;
        if (independence == 0.0)
            return 1.0f;

        const auto desired = std::pow (compansionTargetPeak / std::max (
            value, compansionDetectorFloor), independence);
        return static_cast<float> (std::clamp (desired, compansionMinimumGain,
                                               compansionMaximumGain));
    }
};
