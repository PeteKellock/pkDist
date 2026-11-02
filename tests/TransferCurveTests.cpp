#include "../TransferCurve.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>

namespace
{
double denseReferencePeak (const TransferCurveParameters& parameters)
{
    constexpr int intervals = 262144;
    auto peak = 0.0;

    for (int i = 0; i <= intervals; ++i)
    {
        const auto x = -1.0 + 2.0 * static_cast<double> (i) / static_cast<double> (intervals);
        peak = std::max (peak, std::abs (evaluateTransferCurve (x, parameters)));
    }

    return peak;
}

bool near (double actual, double expected, double tolerance)
{
    return std::abs (actual - expected) <= tolerance;
}
}

int main()
{
    constexpr double tolerance = 2.0e-6;

    TransferCurveParameters linear;
    if (! near (findTransferCurvePeak (linear), 1.0, 1.0e-12))
        return 1;

    for (const auto x : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        if (! near (evaluateTransferCurve (x, linear), x, 1.0e-12))
            return 10;

    auto directFirstOrder = linear;
    directFirstOrder.a1 = 0.5;
    if (! near (evaluateTransferCurve (1.0, directFirstOrder), 0.5, 1.0e-12))
        return 11;

    TransferCurveParameters zeroCurve;
    zeroCurve.a1 = 0.0;
    zeroCurve.normalize = true;
    const auto zeroGain = calculateTransferCurveGain (zeroCurve);
    if (! near (findTransferCurvePeak (zeroCurve), 0.0, 1.0e-12)
        || ! near (zeroGain, 10.0, 1.0e-12)
        || ! std::isfinite (zeroGain)
        || ! std::isfinite (zeroGain * evaluateTransferCurve (0.75, zeroCurve)))
        return 7;

    for (const auto coefficient : { -1.0e-6, 1.0e-6 })
    {
        auto nearZero = zeroCurve;
        nearZero.a1 = coefficient;
        const auto gain = calculateTransferCurveGain (nearZero);
        const auto output = gain * evaluateTransferCurve (1.0, nearZero);
        if (! near (gain, 10.0, 1.0e-12) || ! std::isfinite (gain)
            || ! std::isfinite (output) || ! near (output, coefficient * 10.0, 1.0e-12))
            return 8;
    }

    TransferCurveParameters otherCurveTerms;
    otherCurveTerms.a1 = 0.0;
    otherCurveTerms.a2 = 0.5;
    otherCurveTerms.normalize = true;
    if (! near (findTransferCurvePeak (otherCurveTerms), 0.5, 1.0e-12)
        || ! near (calculateTransferCurveGain (otherCurveTerms), 2.0, 1.0e-12))
        return 9;

    TransferCurveParameters interior;
    interior.a3 = -1.0;
    const auto knownInteriorPeak = 2.0 / (3.0 * std::sqrt (3.0));
    if (! near (findTransferCurvePeak (interior), knownInteriorPeak, 1.0e-12))
        return 2;

    TransferCurveParameters clipping;
    clipping.clippingAmount = 1.0;
    clipping.threshold = 0.5;
    if (! near (findTransferCurvePeak (clipping), 0.525, 1.0e-12))
        return 3;

    interior.normalize = true;
    if (! near (calculateTransferCurveGain (interior), 1.0 / knownInteriorPeak, 1.0e-11))
        return 4;

    TransferCurveParameters sinusoid;
    sinusoid.depth = 0.8;
    sinusoid.frequency = 3.25;
    sinusoid.phaseDegrees = 117.0;
    sinusoid.a2 = 0.7;
    sinusoid.a3 = -0.4;

    const auto expectedInterior = denseReferencePeak (sinusoid);
    const auto measuredInterior = findTransferCurvePeak (sinusoid);
    if (std::abs (measuredInterior - expectedInterior) > tolerance)
        return 5;

    std::mt19937 random (0x504b4449u);
    std::uniform_real_distribution<double> polynomial (-2.0, 2.0);
    std::uniform_real_distribution<double> unit (0.0, 1.0);
    std::uniform_real_distribution<double> frequency (0.0, 10.0);
    std::uniform_real_distribution<double> phase (0.0, 180.0);
    auto maximumError = 0.0;

    for (int test = 0; test < 24; ++test)
    {
        TransferCurveParameters parameters;
        parameters.a2 = polynomial (random);
        parameters.a3 = polynomial (random);
        parameters.a4 = polynomial (random);
        parameters.a5 = polynomial (random);
        parameters.depth = unit (random);
        parameters.frequency = frequency (random);
        parameters.phaseDegrees = phase (random);
        parameters.clippingAmount = unit (random);
        parameters.threshold = unit (random);

        const auto refined = findTransferCurvePeak (parameters);
        const auto dense = denseReferencePeak (parameters);
        const auto error = std::abs (refined - dense);
        maximumError = std::max (maximumError, error);
        if (error > tolerance)
            return 6;
    }

    std::cout << "Peak-search accuracy checks passed; maximum absolute error against "
              << "24 independent 262145-point scans: " << maximumError << '\n';
    return 0;
}
