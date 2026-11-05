#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

enum class LinearCurveMode : uint8_t
{
    twoSegment,
    random
};

constexpr double transferCurvePi = 3.14159265358979323846264338327950288;
constexpr size_t rmsReferenceSamplesPerAmplitude = 4096;
constexpr std::array<double, 4> rmsReferenceAmplitudes { 0.25, 0.5, 0.75, 1.0 };

struct TransferCurveParameters
{
    LinearCurveMode linearMode = LinearCurveMode::twoSegment;
    double linearPosition = 0.0;
    double linearDeviation = 0.0;
    int linearSegments = 3;
    double linearMaxDeviation = 0.0;
    std::array<double, 7> linearRandomFractions {};
    double a1 = 1.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double a4 = 0.0;
    double a5 = 0.0;
    double singleCurve = 0.0;
    double splitCurve = 0.0;
    double upperHalfReversal = 0.0;
    double lowerHalfReversal = 0.0;
    double expLogMix = 0.0;
    double depth = 0.0;
    double frequency = 0.0;
    double phaseDegrees = 0.0;
    double clippingAmount = 0.0;
    double threshold = 0.0;
    bool rmsNormalize = false;
};

inline double exponentialCurve (double u, double bend)
{
    if (std::abs (bend) < 1.0e-7)
        return u;

    return std::expm1 (bend * u) / std::expm1 (bend);
}

inline double logarithmicCurve (double u, double bend)
{
    if (std::abs (bend) < 1.0e-7)
        return u;

    return std::log1p (u * std::expm1 (bend)) / bend;
}

inline double exponentialLogBlend (double u, double bend, double mix)
{
    return (1.0 - mix) * exponentialCurve (u, -bend)
         + mix * logarithmicCurve (u, bend);
}

inline double singleExponentialLogCurve (double x, const TransferCurveParameters& p)
{
    const auto u = (x + 1.0) * 0.5;
    return 2.0 * exponentialLogBlend (u, p.singleCurve, p.expLogMix) - 1.0;
}

inline double splitExponentialLogCurve (double x, const TransferCurveParameters& p)
{
    const auto upperBend = p.splitCurve * (2.0 * p.upperHalfReversal - 1.0);
    const auto lowerBend = p.splitCurve * (1.0 - 2.0 * p.lowerHalfReversal);
    return x >= 0.0
        ? exponentialLogBlend (x, upperBend, p.expLogMix)
        : -exponentialLogBlend (-x, lowerBend, p.expLogMix);
}

inline double linearKneeHeight (double x, double deviation)
{
    return deviation >= 0.0 ? x + deviation * (1.0 - x)
                            : x + deviation * (1.0 + x);
}

inline double interpolateLinearSegment (double x, double xa, double ya, double xb, double yb)
{
    return ya + (x - xa) * (yb - ya) / (xb - xa);
}

inline double evaluateLinearCurve (double x, const TransferCurveParameters& p)
{
    if (x < -1.0 || x > 1.0)
        return x;

    if (p.linearMode == LinearCurveMode::twoSegment)
    {
        const auto deviation = std::clamp (p.linearDeviation, -1.0, 1.0);
        if (std::abs (deviation) < 0.0005)
            return x;

        const auto position = std::clamp (p.linearPosition, -1.0, 1.0);
        const auto knee = linearKneeHeight (position, deviation);
        if (position <= -1.0)
        {
            if (x <= -1.0)
                return knee;
            return interpolateLinearSegment (x, -1.0, knee, 1.0, 1.0);
        }
        if (position >= 1.0)
        {
            if (x >= 1.0)
                return knee;
            return interpolateLinearSegment (x, -1.0, -1.0, 1.0, knee);
        }

        if (x <= position)
            return interpolateLinearSegment (x, -1.0, -1.0, position, knee);
        return interpolateLinearSegment (x, position, knee, 1.0, 1.0);
    }

    const auto maxDeviation = std::clamp (p.linearMaxDeviation, 0.0, 1.0);
    if (maxDeviation < 0.0005)
        return x;

    const auto segmentCount = std::clamp (p.linearSegments, 3, 8);
    auto xa = -1.0;
    auto ya = -1.0;
    for (int i = 1; i < segmentCount; ++i)
    {
        const auto xb = -1.0 + 2.0 * static_cast<double> (i) / segmentCount;
        const auto deviation = maxDeviation * std::clamp (
            p.linearRandomFractions[static_cast<size_t> (i - 1)], -1.0, 1.0);
        const auto yb = linearKneeHeight (xb, deviation);
        if (x <= xb)
            return interpolateLinearSegment (x, xa, ya, xb, yb);
        xa = xb;
        ya = yb;
    }
    return interpolateLinearSegment (x, xa, ya, 1.0, 1.0);
}

inline double evaluateTransferCurve (double x, const TransferCurveParameters& p)
{
    auto shapedInput = evaluateLinearCurve (x, p);
    if (shapedInput >= -1.0 && shapedInput <= 1.0)
    {
        const auto crossfade = std::abs (p.singleCurve) + std::abs (p.splitCurve);
        if (crossfade > 0.0)
            shapedInput = (std::abs (p.singleCurve) * singleExponentialLogCurve (shapedInput, p)
                         + std::abs (p.splitCurve) * splitExponentialLogCurve (shapedInput, p))
                        / crossfade;
    }

    const auto x2 = shapedInput * shapedInput;
    const auto x4 = x2 * x2;
    const auto polynomial = p.a1 * shapedInput + p.a2 * x2 + p.a3 * x2 * shapedInput
                          + p.a4 * x4 + p.a5 * x4 * shapedInput;
    const auto phase = p.phaseDegrees * (transferCurvePi / 180.0);
    const auto shaped = polynomial + p.depth * std::sin (
        2.0 * transferCurvePi * p.frequency * shapedInput + phase);
    const auto clipBlend = std::sqrt (std::clamp (p.clippingAmount, 0.0, 1.0));
    const auto clipThreshold = 1.0 - 0.95 * std::clamp (p.threshold, 0.0, 1.0);
    const auto clipped = std::clamp (shaped, -clipThreshold, clipThreshold);
    return (1.0 - clipBlend) * shaped + clipBlend * clipped;
}

inline double calculateTransferCurveGain (const TransferCurveParameters& p)
{
    if (! p.rmsNormalize)
        return 1.0;

    constexpr double maximumGain = 10.0;
    constexpr double inverseUInt24Max = 1.0 / 16777215.0;
    uint32_t randomState = 0x6d2b79f5u;
    auto dryEnergy = 0.0;
    auto wetEnergy = 0.0;
    auto sampleCount = size_t { 0 };

    for (const auto amplitude : rmsReferenceAmplitudes)
    {
        for (size_t i = 0; i < rmsReferenceSamplesPerAmplitude; ++i)
        {
            randomState ^= randomState << 13;
            randomState ^= randomState >> 17;
            randomState ^= randomState << 5;
            const auto unit = static_cast<double> (randomState >> 8) * inverseUInt24Max;
            const auto dry = amplitude * (2.0 * unit - 1.0);
            const auto wet = evaluateTransferCurve (dry, p);
            dryEnergy += dry * dry;
            wetEnergy += wet * wet;
            ++sampleCount;
        }
    }

    const auto dryRms = std::sqrt (dryEnergy / static_cast<double> (sampleCount));
    const auto wetRms = std::sqrt (wetEnergy / static_cast<double> (sampleCount));
    if (! std::isfinite (dryRms) || ! std::isfinite (wetRms) || dryRms <= 0.0)
        return 1.0;

    const auto minimumWetRms = dryRms / maximumGain;
    const auto safeWetRms = std::max (wetRms, minimumWetRms);
    const auto gain = dryRms / safeWetRms;
    return std::isfinite (gain) ? std::clamp (gain, 0.0, maximumGain) : 1.0;
}
