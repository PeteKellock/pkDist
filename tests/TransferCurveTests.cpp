#include "../TransferCurve.h"

#include <cmath>
#include <iostream>

namespace
{
bool near (double actual, double expected, double tolerance)
{
    return std::abs (actual - expected) <= tolerance;
}
}

int main()
{
    TransferCurveParameters identity;
    for (const auto x : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        if (! near (evaluateTransferCurve (x, identity), x, 1.0e-12))
            return 1;

    for (const auto order : { 6, 7, 8 })
    {
        auto singleTerm = identity;
        const auto coefficient = order == 6 ? &TransferCurveParameters::a6
                               : order == 7 ? &TransferCurveParameters::a7
                                            : &TransferCurveParameters::a8;
        singleTerm.*coefficient = 1.0;
        const auto expected = 0.5 + std::pow (0.5, order);
        if (! near (evaluateTransferCurve (0.5, singleTerm), expected, 1.0e-12))
            return 10 + order;
    }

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

    std::cout << "Static RMS normalization checks passed (identity, deterministic gain, "
              << "disabled mode, zero and near-zero curves, and 10x cap).\n";
    return 0;
}
