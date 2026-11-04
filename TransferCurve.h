#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

constexpr double transferCurvePi = 3.14159265358979323846264338327950288;
constexpr size_t rmsReferenceSamplesPerAmplitude = 4096;
constexpr std::array<double, 4> rmsReferenceAmplitudes { 0.25, 0.5, 0.75, 1.0 };

struct TransferCurveParameters
{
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

inline double evaluateTransferCurve (double x, const TransferCurveParameters& p)
{
    auto shapedInput = x;
    if (x >= -1.0 && x <= 1.0)
    {
        const auto crossfade = std::abs (p.singleCurve) + std::abs (p.splitCurve);
        if (crossfade > 0.0)
            shapedInput = (std::abs (p.singleCurve) * singleExponentialLogCurve (x, p)
                         + std::abs (p.splitCurve) * splitExponentialLogCurve (x, p))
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
