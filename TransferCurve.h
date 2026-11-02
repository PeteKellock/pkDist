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
    double a6 = 0.0;
    double a7 = 0.0;
    double a8 = 0.0;
    double depth = 0.0;
    double frequency = 0.0;
    double phaseDegrees = 0.0;
    double clippingAmount = 0.0;
    double threshold = 0.0;
    bool rmsNormalize = false;
};

inline double evaluateTransferCurve (double x, const TransferCurveParameters& p)
{
    const auto x2 = x * x;
    const auto x4 = x2 * x2;
    const auto x6 = x4 * x2;
    const auto polynomial = p.a1 * x + p.a2 * x2 + p.a3 * x2 * x
                          + p.a4 * x4 + p.a5 * x4 * x
                          + p.a6 * x6 + p.a7 * x6 * x + p.a8 * x4 * x4;
    const auto phase = p.phaseDegrees * (transferCurvePi / 180.0);
    const auto shaped = polynomial + p.depth * std::sin (2.0 * transferCurvePi * p.frequency * x + phase);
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
