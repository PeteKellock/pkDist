#pragma once

#include <algorithm>
#include <cmath>

struct CompansionParameters
{
    double levelIndependence = 0.0;
    double attackMilliseconds = 5.0;
    double releaseMilliseconds = 150.0;
};

constexpr double compansionMaximumBoostDb = 60.0;
constexpr double compansionMaximumGain = 1000.0;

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

        if (value <= 0.0 || value >= 1.0)
            return 1.0f;

        const auto inputDb = 20.0 * std::log10 (value);
        const auto slope = 1.0 - 0.99 * independence;
        const auto requestedBoostDb = inputDb * (slope - 1.0);
        const auto boostDb = std::clamp (requestedBoostDb, 0.0,
                                         compansionMaximumBoostDb);
        return static_cast<float> (std::pow (10.0, boostDb / 20.0));
    }
};
