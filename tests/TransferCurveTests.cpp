#include "../TransferCurve.h"

#include <cmath>
#include <iostream>

namespace
{
bool near (double actual, double expected, double tolerance)
{
    return std::abs (actual - expected) <= tolerance;
}

double expectedBlend (double u, double bend, double mix)
{
    const auto e = std::expm1 (-bend * u) / std::expm1 (-bend);
    const auto l = std::log1p (u * std::expm1 (bend)) / bend;
    return (1.0 - mix) * e + mix * l;
}

double expectedSingle (double x, double bend, double mix)
{
    return 2.0 * expectedBlend ((x + 1.0) * 0.5, bend, mix) - 1.0;
}

double expectedSplit (double x, double bend, double upperReversal,
                      double lowerReversal, double mix)
{
    const auto upperBend = bend * (2.0 * upperReversal - 1.0);
    const auto lowerBend = bend * (1.0 - 2.0 * lowerReversal);
    return x >= 0.0 ? expectedBlend (x, upperBend, mix)
                    : -expectedBlend (-x, lowerBend, mix);
}
}

int main()
{
    TransferCurveParameters identity;
    for (const auto x : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        if (! near (evaluateTransferCurve (x, identity), x, 1.0e-12))
            return 1;

    for (const auto order : { 1, 2, 3, 4, 5 })
    {
        auto singleTerm = identity;
        singleTerm.a1 = 0.0;
        if (order == 1) singleTerm.a1 = 1.0;
        if (order == 2) singleTerm.a2 = 1.0;
        if (order == 3) singleTerm.a3 = 1.0;
        if (order == 4) singleTerm.a4 = 1.0;
        if (order == 5) singleTerm.a5 = 1.0;
        const auto expected = std::pow (0.5, order);
        if (! near (evaluateTransferCurve (0.5, singleTerm), expected, 1.0e-12))
            return 10 + order;
    }

    auto exponentialLog = identity;
    exponentialLog.singleCurve = 7.35;
    exponentialLog.expLogMix = 0.37;
    for (const auto x : { -1.0, -0.73, 0.0, 0.28, 1.0 })
    {
        const auto expected = expectedSingle (x, exponentialLog.singleCurve, exponentialLog.expLogMix);
        if (! near (evaluateTransferCurve (x, exponentialLog), expected, 2.0e-14))
            return 20;
    }

    auto split = identity;
    split.splitCurve = -9.25;
    split.upperHalfReversal = 0.23;
    split.lowerHalfReversal = 0.78;
    split.expLogMix = 0.64;
    for (const auto x : { -1.0, -0.61, -1.0e-5, 0.0, 0.42, 1.0 })
    {
        const auto expected = expectedSplit (x, split.splitCurve, split.upperHalfReversal,
                                             split.lowerHalfReversal, split.expLogMix);
        if (! near (evaluateTransferCurve (x, split), expected, 2.0e-14))
            return 21;
    }

    auto crossfaded = identity;
    crossfaded.singleCurve = -5.0;
    crossfaded.splitCurve = 10.0;
    crossfaded.upperHalfReversal = 0.17;
    crossfaded.lowerHalfReversal = 0.83;
    crossfaded.expLogMix = 0.41;
    const auto testInput = 0.36;
    const auto expectedCrossfade = (5.0 * expectedSingle (testInput, -5.0, 0.41)
        + 10.0 * expectedSplit (testInput, 10.0, 0.17, 0.83, 0.41)) / 15.0;
    if (! near (evaluateTransferCurve (testInput, crossfaded), expectedCrossfade, 2.0e-14))
        return 22;

    auto overRange = identity;
    overRange.singleCurve = 20.0;
    overRange.splitCurve = -20.0;
    if (! near (evaluateTransferCurve (1.1, overRange), 1.1, 1.0e-12)
        || ! near (evaluateTransferCurve (-1.1, overRange), -1.1, 1.0e-12))
        return 23;

    auto zeroInputOffset = identity;
    zeroInputOffset.singleCurve = 20.0;
    if (near (evaluateTransferCurve (0.0, zeroInputOffset), 0.0, 1.0e-4))
        return 24;

    if (! near (calculateTransferCurveGain (identity), 1.0, 1.0e-12))
        return 2;

    auto rmsIdentity = identity;
    rmsIdentity.rmsNormalize = true;
    if (! near (calculateTransferCurveGain (rmsIdentity), 1.0, 1.0e-12))
        return 3;

    auto halfLevel = rmsIdentity;
    halfLevel.a1 = 0.5;
    const auto halfLevelGain = calculateTransferCurveGain (halfLevel);
    if (! near (halfLevelGain, 2.0, 1.0e-12)
        || ! near (halfLevelGain, calculateTransferCurveGain (halfLevel), 0.0))
        return 4;

    halfLevel.rmsNormalize = false;
    if (! near (calculateTransferCurveGain (halfLevel), 1.0, 1.0e-12))
        return 9;
    halfLevel.rmsNormalize = true;

    auto zeroCurve = rmsIdentity;
    zeroCurve.a1 = 0.0;
    const auto zeroGain = calculateTransferCurveGain (zeroCurve);
    if (! near (zeroGain, 10.0, 1.0e-12) || ! std::isfinite (zeroGain)
        || ! std::isfinite (zeroGain * evaluateTransferCurve (0.75, zeroCurve)))
        return 5;

    for (const auto coefficient : { -1.0e-9, -1.0e-6, 1.0e-9, 1.0e-6 })
    {
        auto nearZeroCurve = rmsIdentity;
        nearZeroCurve.a1 = coefficient;
        const auto gain = calculateTransferCurveGain (nearZeroCurve);
        const auto output = gain * evaluateTransferCurve (1.0, nearZeroCurve);
        if (! std::isfinite (gain) || gain < 0.0 || gain > 10.0
            || ! std::isfinite (output) || ! near (gain, 10.0, 1.0e-12))
            return 6;
    }

    auto nonlinear = rmsIdentity;
    nonlinear.a1 = 0.0;
    nonlinear.a2 = 0.5;
    const auto nonlinearGain = calculateTransferCurveGain (nonlinear);
    if (! std::isfinite (nonlinearGain) || nonlinearGain < 0.0 || nonlinearGain > 10.0)
        return 7;

    rmsIdentity.rmsNormalize = false;
    if (! near (calculateTransferCurveGain (rmsIdentity), 1.0, 1.0e-12))
        return 8;

    std::cout << "Transfer curves and static RMS normalization checks passed.\n";
    return 0;
}
