#pragma once

// ======================================================================================================
// Compansion.h defines the shared level-independent envelope math used by the
// live DSP kernel and its RMS reference renderer. Values stay in linear gain,
// dB, milliseconds, and normalized slider units as named below.
// ======================================================================================================

#include <algorithm>
#include <cmath>

// ======================================================================================================
// CompansionParameters is the native-unit input shared by PkDistDspKernel and
// calculateCompleteWetRmsGain(). Attack and Release are milliseconds.
// ======================================================================================================
struct CompansionParameters
{
    double levelIndependence = 0.0;
    double attackMilliseconds = 5.0;
    double releaseMilliseconds = 150.0;
};

constexpr double compansionMaximumBoostDb = 60.0;
constexpr double compansionMaximumGain = 1000.0;
constexpr double compansionMaximumRatio = 32.0;
constexpr double compansionMinimumTimeMilliseconds = 1.0;
constexpr double compansionMaximumTimeMilliseconds = 1000.0;

// ======================================================================================================
// Slider/ratio conversions and coefficient helpers: the GUI stores a normalized
// 0..1 independence control, while the envelope uses a 1:1..32:1 ratio and a
// per-sample one-pole coefficient derived from milliseconds and sample rate.
// ======================================================================================================
inline double compansionRatioExponentFromSlider (double levelIndependence) noexcept
{
    // The cubic polynomial gives zero slope at the 1:1 endpoint and a smooth
    // increasing control feel; its result is log2(ratio), not the ratio itself.
    const auto sliderValue = std::isfinite (levelIndependence)
        ? std::clamp (levelIndependence, 0.0, 1.0) : 0.0;
    return 2.0 * sliderValue * sliderValue * sliderValue
         + 3.0 * sliderValue * sliderValue;
}

inline double compansionRatioFromSlider (double levelIndependence) noexcept
{
    return std::pow (2.0, compansionRatioExponentFromSlider (levelIndependence));
}

inline double compansionSliderFromRatio (double ratio) noexcept
{
    // Invert the monotonic slider mapping with bounded binary search. The fixed
    // iteration count is enough for double precision and avoids a solver dependency.
    if (! std::isfinite (ratio))
        ratio = 1.0;
    ratio = std::clamp (ratio, 1.0, compansionMaximumRatio);
    if (ratio <= 1.0)
        return 0.0;
    if (ratio >= compansionMaximumRatio)
        return 1.0;

    const auto targetExponent = std::log2 (ratio);
    auto lower = 0.0;
    auto upper = 1.0;
    for (int iteration = 0; iteration < 48; ++iteration)
    {
        const auto midpoint = 0.5 * (lower + upper);
        if (compansionRatioExponentFromSlider (midpoint) < targetExponent)
            lower = midpoint;
        else
            upper = midpoint;
    }
    return 0.5 * (lower + upper);
}

inline double compansionEnvelopeCoefficient (double milliseconds, double sampleRate) noexcept
{
    // Convert milliseconds to seconds and derive the discrete one-pole alpha
    // for y[n] = alpha*y[n-1] + (1-alpha)*x[n].
    const auto safeMilliseconds = std::isfinite (milliseconds)
        ? std::clamp (milliseconds, compansionMinimumTimeMilliseconds,
                      compansionMaximumTimeMilliseconds)
        : compansionMinimumTimeMilliseconds;
    const auto safeSampleRate = std::max (sampleRate, 1.0);
    return std::exp (-1.0 / (0.001 * safeMilliseconds * safeSampleRate));
}

inline double stereoLinkedPeak (float left, float right) noexcept
{
    // Absolute peak linking gives one envelope for the stereo pair; polarity
    // therefore has no effect on the amount of compensation.
    return std::max (std::abs (static_cast<double> (left)),
                     std::abs (static_cast<double> (right)));
}

// ======================================================================================================
// CompansionEnvelope is the stateful sample-by-sample detector/gain stage used
// by the kernel. A single linked peak drives both channels; attack/release choose
// the smoothing coefficient, and positive gain is capped in dB above.
// ======================================================================================================
struct CompansionEnvelope
{
    double value = 0.0;

    void reset() noexcept { value = 0.0; }

    float nextGain (double peak, double levelIndependence,
                    double attackCoefficient, double releaseCoefficient) noexcept
    {
        // A bad detector input should not inject NaNs into the envelope; retain
        // the prior state and select attack when level rises, release when it falls.
        if (! std::isfinite (peak) || peak < 0.0)
            peak = value;

        const auto alpha = peak > value ? attackCoefficient : releaseCoefficient;
        // Rising levels use Attack; falling levels use Release, in both cases
        // moving the detector toward the measured linear peak.
        value = alpha * value + (1.0 - alpha) * peak;
        if (! std::isfinite (value) || value < 0.0)
            value = 0.0;

        const auto independence = std::isfinite (levelIndependence)
            ? std::clamp (levelIndependence, 0.0, 1.0) : 0.0;
        if (independence == 0.0)
            return 1.0f;

        if (value <= 0.0 || value >= 1.0)
            return 1.0f;

        // For an input below full scale, ratio > 1 means the requested slope is
        // less than unity, producing positive gain that offsets level changes.
        const auto inputDb = 20.0 * std::log10 (value);
        const auto slope = 1.0 / compansionRatioFromSlider (independence);
        const auto requestedBoostDb = inputDb * (slope - 1.0);
        // Because inputDb is negative below full scale and slope <= 1, this
        // difference is positive. Full-scale and above never receive boost.
        const auto boostDb = std::clamp (requestedBoostDb, 0.0,
                                         compansionMaximumBoostDb);
        return static_cast<float> (std::pow (10.0, boostDb / 20.0));
    }
};
