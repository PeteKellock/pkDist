#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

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
    bool normalizeTC = false;
    bool normalizeEveryStage = false;
};

struct CurveAffineNormalization
{
    double scale = 1.0;
    double offset = 0.0;
};

struct PreparedTransferCurve
{
    TransferCurveParameters parameters;
    std::array<CurveAffineNormalization, 5> stages {};
    CurveAffineNormalization finalCurve;
    double rmsGain = 1.0;
    uint64_t generation = 0;
    bool normalizationDiagnostic = false;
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

inline double evaluateLinearStage (double x, const TransferCurveParameters& p)
{
    return evaluateLinearCurve (x, p);
}

inline double evaluateExponentialLogStage (double x, const TransferCurveParameters& p)
{
    if (x >= -1.0 && x <= 1.0)
    {
        const auto crossfade = std::abs (p.singleCurve) + std::abs (p.splitCurve);
        if (crossfade > 0.0)
            return (std::abs (p.singleCurve) * singleExponentialLogCurve (x, p)
                  + std::abs (p.splitCurve) * splitExponentialLogCurve (x, p)) / crossfade;
    }
    return x;
}

inline double evaluatePolynomialStage (double x, const TransferCurveParameters& p)
{
    const auto x2 = x * x;
    const auto x4 = x2 * x2;
    return p.a1 * x + p.a2 * x2 + p.a3 * x2 * x + p.a4 * x4 + p.a5 * x4 * x;
}

inline double evaluateSinusoidStage (double x, const TransferCurveParameters& p)
{
    const auto phase = p.phaseDegrees * (transferCurvePi / 180.0);
    return x + p.depth * std::sin (transferCurvePi * p.frequency * x + phase);
}

inline double evaluateClippingStage (double x, const TransferCurveParameters& p)
{
    const auto clipBlend = std::sqrt (std::clamp (p.clippingAmount, 0.0, 1.0));
    const auto clipThreshold = 1.0 - 0.95 * std::clamp (p.threshold, 0.0, 1.0);
    const auto clipped = std::clamp (x, -clipThreshold, clipThreshold);
    return (1.0 - clipBlend) * x + clipBlend * clipped;
}

inline double evaluateTransferCurve (double x, const TransferCurveParameters& p)
{
    auto value = evaluateLinearStage (x, p);
    value = evaluateExponentialLogStage (value, p);
    value = evaluatePolynomialStage (value, p);
    value = evaluateSinusoidStage (value, p);
    return evaluateClippingStage (value, p);
}

inline double applyCurveNormalization (double value, const CurveAffineNormalization& coefficients)
{
    return coefficients.scale * value + coefficients.offset;
}

inline double evaluatePreparedTransferCurve (double x, const PreparedTransferCurve& prepared)
{
    const auto& p = prepared.parameters;
    auto value = evaluateLinearStage (x, p);
    if (p.normalizeEveryStage)
        value = applyCurveNormalization (value, prepared.stages[0]);
    value = evaluateExponentialLogStage (value, p);
    if (p.normalizeEveryStage)
        value = applyCurveNormalization (value, prepared.stages[1]);
    value = evaluatePolynomialStage (value, p);
    if (p.normalizeEveryStage)
        value = applyCurveNormalization (value, prepared.stages[2]);
    value = evaluateSinusoidStage (value, p);
    if (p.normalizeEveryStage)
        value = applyCurveNormalization (value, prepared.stages[3]);
    value = evaluateClippingStage (value, p);
    if (p.normalizeEveryStage)
        value = applyCurveNormalization (value, prepared.stages[4]);
    if (p.normalizeTC)
        value = applyCurveNormalization (value, prepared.finalCurve);
    return std::isfinite (value) ? value : x;
}

template <typename Function>
inline std::pair<double, double> estimateTransferCurveRange (Function&& function,
                                                              const std::array<double, 10>& boundaries = {},
                                                              size_t boundaryCount = 0,
                                                              bool* allFinite = nullptr)
{
    constexpr int sampleIntervals = 1024;
    constexpr int refinementSteps = 12;
    std::array<double, sampleIntervals + 1> values {};
    auto minimum = std::numeric_limits<double>::infinity();
    auto maximum = -std::numeric_limits<double>::infinity();
    auto finite = true;
    auto include = [&] (double value)
    {
        if (! std::isfinite (value))
        {
            finite = false;
            return;
        }
        minimum = std::min (minimum, value);
        maximum = std::max (maximum, value);
    };

    for (int i = 0; i <= sampleIntervals; ++i)
    {
        const auto x = -1.0 + 2.0 * static_cast<double> (i) / sampleIntervals;
        values[static_cast<size_t> (i)] = function (x);
        include (values[static_cast<size_t> (i)]);
    }
    for (size_t i = 0; i < boundaryCount; ++i)
        if (boundaries[i] >= -1.0 && boundaries[i] <= 1.0)
            include (function (boundaries[i]));

    constexpr auto goldenRatio = 0.6180339887498948482;
    for (int i = 1; i < sampleIntervals; ++i)
    {
        const auto index = static_cast<size_t> (i);
        const auto isMinimum = values[index] <= values[index - 1]
                            && values[index] <= values[index + 1];
        const auto isMaximum = values[index] >= values[index - 1]
                            && values[index] >= values[index + 1];
        if (! isMinimum && ! isMaximum)
            continue;

        auto left = -1.0 + 2.0 * static_cast<double> (i - 1) / sampleIntervals;
        auto right = -1.0 + 2.0 * static_cast<double> (i + 1) / sampleIntervals;
        auto x1 = right - goldenRatio * (right - left);
        auto x2 = left + goldenRatio * (right - left);
        auto y1 = function (x1);
        auto y2 = function (x2);
        for (int step = 0; step < refinementSteps; ++step)
        {
            const auto moveLeft = isMinimum ? y1 < y2 : y1 > y2;
            if (moveLeft)
            {
                right = x2;
                x2 = x1;
                y2 = y1;
                x1 = right - goldenRatio * (right - left);
                y1 = function (x1);
            }
            else
            {
                left = x1;
                x1 = x2;
                y1 = y2;
                x2 = left + goldenRatio * (right - left);
                y2 = function (x2);
            }
        }
        include (isMinimum ? std::min (y1, y2) : std::max (y1, y2));
    }

    if (! std::isfinite (minimum) || ! std::isfinite (maximum))
    {
        if (allFinite != nullptr)
            *allFinite = false;
        return { 0.0, 0.0 };
    }
    if (allFinite != nullptr)
        *allFinite = finite;
    return { minimum, maximum };
}

inline CurveAffineNormalization makeCurveAffineNormalization (double minimum, double maximum)
{
    const auto span = maximum - minimum;
    const auto tolerance = 1.0e-12 * std::max ({ 1.0, std::abs (minimum), std::abs (maximum) });
    if (! std::isfinite (span) || span <= tolerance)
        return {};
    const auto scale = 2.0 / span;
    const auto offset = -1.0 - scale * minimum;
    if (! std::isfinite (scale) || ! std::isfinite (offset))
        return {};
    return { scale, offset };
}

inline PreparedTransferCurve prepareTransferCurve (const TransferCurveParameters& p,
                                                    uint64_t generation = 0)
{
    PreparedTransferCurve prepared;
    prepared.parameters = p;
    prepared.generation = generation;

    std::array<double, 10> boundaries {};
    size_t boundaryCount = 0;
    if (p.linearMode == LinearCurveMode::twoSegment)
    {
        if (p.linearPosition > -1.0 && p.linearPosition < 1.0)
            boundaries[boundaryCount++] = p.linearPosition;
    }
    else
    {
        const auto segments = std::clamp (p.linearSegments, 3, 8);
        for (int i = 1; i < segments; ++i)
            boundaries[boundaryCount++] = -1.0 + 2.0 * i / segments;
    }

    auto allFinite = true;
    const auto linearRange = estimateTransferCurveRange (
        [&] (double x) { return evaluateLinearStage (x, p); }, boundaries, boundaryCount,
        &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.stages[0] = makeCurveAffineNormalization (linearRange.first, linearRange.second);

    std::array<double, 10> zeroBoundary {};
    zeroBoundary[0] = 0.0;
    const auto expRange = estimateTransferCurveRange (
        [&] (double x) { return evaluateExponentialLogStage (x, p); }, zeroBoundary, 1,
        &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.stages[1] = makeCurveAffineNormalization (expRange.first, expRange.second);

    const auto polynomialRange = estimateTransferCurveRange (
        [&] (double x) { return evaluatePolynomialStage (x, p); }, {}, 0, &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.stages[2] = makeCurveAffineNormalization (polynomialRange.first,
                                                        polynomialRange.second);
    const auto sinusoidRange = estimateTransferCurveRange (
        [&] (double x) { return evaluateSinusoidStage (x, p); }, {}, 0, &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.stages[3] = makeCurveAffineNormalization (sinusoidRange.first,
                                                        sinusoidRange.second);
    std::array<double, 10> clipBoundaries {};
    const auto clipThreshold = 1.0 - 0.95 * std::clamp (p.threshold, 0.0, 1.0);
    clipBoundaries[0] = -clipThreshold;
    clipBoundaries[1] = clipThreshold;
    const auto clipRange = estimateTransferCurveRange (
        [&] (double x) { return evaluateClippingStage (x, p); }, clipBoundaries, 2,
        &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.stages[4] = makeCurveAffineNormalization (clipRange.first, clipRange.second);

    const auto combinedRange = estimateTransferCurveRange (
        [&] (double x)
        {
            auto value = evaluateLinearStage (x, p);
            if (p.normalizeEveryStage) value = applyCurveNormalization (value, prepared.stages[0]);
            value = evaluateExponentialLogStage (value, p);
            if (p.normalizeEveryStage) value = applyCurveNormalization (value, prepared.stages[1]);
            value = evaluatePolynomialStage (value, p);
            if (p.normalizeEveryStage) value = applyCurveNormalization (value, prepared.stages[2]);
            value = evaluateSinusoidStage (value, p);
            if (p.normalizeEveryStage) value = applyCurveNormalization (value, prepared.stages[3]);
            value = evaluateClippingStage (value, p);
            if (p.normalizeEveryStage) value = applyCurveNormalization (value, prepared.stages[4]);
            return value;
        }, boundaries, boundaryCount, &allFinite);
    prepared.normalizationDiagnostic |= ! allFinite;
    prepared.finalCurve = makeCurveAffineNormalization (combinedRange.first,
                                                        combinedRange.second);
    if (! std::isfinite (prepared.finalCurve.scale) || ! std::isfinite (prepared.finalCurve.offset))
    {
        prepared.finalCurve = {};
        prepared.normalizationDiagnostic = true;
    }
    return prepared;
}

template <typename Function>
inline double calculateTransferCurveGainUsing (const TransferCurveParameters& p,
                                                Function&& evaluate)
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
            const auto wet = evaluate (dry);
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

inline double calculateTransferCurveGain (const TransferCurveParameters& p)
{
    return calculateTransferCurveGainUsing (p, [&] (double x) { return evaluateTransferCurve (x, p); });
}

inline double calculateTransferCurveGain (const PreparedTransferCurve& prepared)
{
    return calculateTransferCurveGainUsing (prepared.parameters,
        [&] (double x) { return evaluatePreparedTransferCurve (x, prepared); });
}
