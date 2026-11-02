#pragma once

#include <algorithm>
#include <array>
#include <cmath>

constexpr double transferCurvePi = 3.14159265358979323846264338327950288;
constexpr double minimumNormalizationPeak = 0.1;

struct TransferCurveParameters
{
    double a1 = 1.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double a4 = 0.0;
    double a5 = 0.0;
    double depth = 0.0;
    double frequency = 0.0;
    double phaseDegrees = 0.0;
    double clippingAmount = 0.0;
    double threshold = 0.0;
    bool normalize = false;
};

inline double evaluateTransferCurve (double x, const TransferCurveParameters& p)
{
    const auto x2 = x * x;
    const auto polynomial = p.a1 * x + p.a2 * x2 + p.a3 * x2 * x
                          + p.a4 * x2 * x2 + p.a5 * x2 * x2 * x;
    const auto phase = p.phaseDegrees * (transferCurvePi / 180.0);
    const auto shaped = polynomial + p.depth * std::sin (2.0 * transferCurvePi * p.frequency * x + phase);
    const auto clipBlend = std::sqrt (std::clamp (p.clippingAmount, 0.0, 1.0));
    const auto clipThreshold = 1.0 - 0.95 * std::clamp (p.threshold, 0.0, 1.0);
    const auto clipped = std::clamp (shaped, -clipThreshold, clipThreshold);
    return (1.0 - clipBlend) * shaped + clipBlend * clipped;
}

inline double findTransferCurvePeak (const TransferCurveParameters& p)
{
    constexpr int gridIntervals = 32768;
    constexpr int refinementIterations = 48;
    constexpr double goldenRatio = 0.6180339887498948482;
    const auto step = 2.0 / static_cast<double> (gridIntervals);

    std::array<double, gridIntervals + 1> values;
    auto peak = 0.0;

    for (int i = 0; i <= gridIntervals; ++i)
    {
        const auto x = -1.0 + step * static_cast<double> (i);
        values[static_cast<size_t> (i)] = std::abs (evaluateTransferCurve (x, p));
        peak = std::max (peak, values[static_cast<size_t> (i)]);
    }

    for (int i = 1; i < gridIntervals; ++i)
    {
        const auto index = static_cast<size_t> (i);
        if (values[index] < values[index - 1] || values[index] < values[index + 1]
            || (values[index] <= values[index - 1] && values[index] <= values[index + 1]))
            continue;

        auto left = -1.0 + step * static_cast<double> (i - 1);
        auto right = -1.0 + step * static_cast<double> (i + 1);
        auto x1 = right - goldenRatio * (right - left);
        auto x2 = left + goldenRatio * (right - left);
        auto f1 = std::abs (evaluateTransferCurve (x1, p));
        auto f2 = std::abs (evaluateTransferCurve (x2, p));

        for (int iteration = 0; iteration < refinementIterations; ++iteration)
        {
            if (f1 < f2)
            {
                left = x1;
                x1 = x2;
                f1 = f2;
                x2 = left + goldenRatio * (right - left);
                f2 = std::abs (evaluateTransferCurve (x2, p));
            }
            else
            {
                right = x2;
                x2 = x1;
                f2 = f1;
                x1 = right - goldenRatio * (right - left);
                f1 = std::abs (evaluateTransferCurve (x1, p));
            }
        }

        peak = std::max ({ peak, f1, f2,
                           std::abs (evaluateTransferCurve (left, p)),
                           std::abs (evaluateTransferCurve (right, p)) });
    }

    return peak;
}

inline double calculateTransferCurveGain (const TransferCurveParameters& p)
{
    if (! p.normalize)
        return 1.0;

    const auto peak = findTransferCurvePeak (p);
    const auto safePeak = std::isfinite (peak) ? std::max (peak, minimumNormalizationPeak)
                                               : minimumNormalizationPeak;
    return 1.0 / safePeak;
}
