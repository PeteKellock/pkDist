#include "../TransferCurve.h"

#include <chrono>
#include <cmath>
#include <iostream>

// ======================================================================================================
// Unit tests for the memoryless transfer-curve functions and their parameter mappings. These pure-function
// checks complement the block-level tests that exercise PkDistDspKernel and the processor.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Independent expected-value helpers let the tests compare production curve functions with the formulas.
    // ======================================================================================================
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
} // namespace

// ======================================================================================================
// Runs the transfer-curve identity, shaping, stage-order, range, and normalization-related assertions.
// ======================================================================================================
int main()
{
    // --- Verify default identity and static normalization maps. ---
    // A prepared final map should span the normalized output range, while
    // per-stage mode should normalize only the configured nonlinear stages.
    // Start from the default identity, then exercise range estimation and the
    // affine maps used by final-curve and per-stage normalization.
    TransferCurveParameters identity;
    for (const auto x : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        if (! near (evaluateTransferCurve (x, identity), x, 1.0e-12))
            return 1;

    auto normalizedCase = identity;
    normalizedCase.linearPosition = 0.31;
    normalizedCase.linearDeviation = -0.42;
    normalizedCase.singleCurve = 6.5;
    normalizedCase.expLogMix = 0.38;
    normalizedCase.a1 = 0.8;
    normalizedCase.a3 = 0.27;
    normalizedCase.depth = 0.64;
    normalizedCase.frequency = 7.3;
    normalizedCase.phaseDegrees = 37.0;
    normalizedCase.clippingAmount = 0.42;
    normalizedCase.threshold = 0.61;
    auto tcOnly = normalizedCase;
    tcOnly.normalizeTC = true;
    const auto tcPrepared = prepareTransferCurve (tcOnly, 1);
    auto minimum = std::numeric_limits<double>::infinity();
    auto maximum = -std::numeric_limits<double>::infinity();
    for (int i = 0; i <= 8192; ++i)
    {
        const auto x = -1.0 + 2.0 * i / 8192.0;
        const auto y = evaluatePreparedTransferCurve (x, tcPrepared);
        minimum = std::min (minimum, y);
        maximum = std::max (maximum, y);
    }
    if (! near (minimum, -1.0, 0.015) || ! near (maximum, 1.0, 0.015))
        return 50;

    auto stagesOnly = normalizedCase;
    stagesOnly.normalizeEveryStage = true;
    const auto stagesPrepared = prepareTransferCurve (stagesOnly, 2);
    const auto polynomialRange = estimateTransferCurveRange (
        [&] (double x)
        {
            const auto afterLinear = evaluateLinearStage (x, stagesOnly);
            return evaluatePolynomialStage (evaluateExponentialLogStage (afterLinear, stagesOnly),
                                            stagesOnly);
        });
    if (stagesPrepared.stages[0].scale != 1.0 || stagesPrepared.stages[0].offset != 0.0
        || stagesPrepared.stages[1].scale != 1.0 || stagesPrepared.stages[1].offset != 0.0
        || ! near (applyCurveNormalization (polynomialRange.first, stagesPrepared.stages[2]),
                   -1.0, 1.0e-10)
        || ! near (applyCurveNormalization (polynomialRange.second, stagesPrepared.stages[2]),
                   1.0, 1.0e-10)
        || stagesPrepared.parameters.normalizeTC)
        return 51;

    auto bothEnabled = normalizedCase;
    bothEnabled.normalizeTC = true;
    bothEnabled.normalizeEveryStage = true;
    const auto bothPrepared = prepareTransferCurve (bothEnabled, 3);
    minimum = std::numeric_limits<double>::infinity();
    maximum = -std::numeric_limits<double>::infinity();
    for (int i = 0; i <= 8192; ++i)
    {
        const auto x = -1.0 + 2.0 * i / 8192.0;
        const auto y = evaluatePreparedTransferCurve (x, bothPrepared);
        minimum = std::min (minimum, y);
        maximum = std::max (maximum, y);
    }
    if (! near (minimum, -1.0, 0.015) || ! near (maximum, 1.0, 0.015))
        return 52;

    // Degenerate or non-finite curves must keep finite output and choose safe
    // affine coefficients rather than amplifying an undefined range.
    auto constantCurve = identity;
    constantCurve.linearPosition = -1.0;
    constantCurve.linearDeviation = 1.0;
    constantCurve.normalizeEveryStage = true;
    constantCurve.normalizeTC = true;
    const auto constantPrepared = prepareTransferCurve (constantCurve, 4);
    if (constantPrepared.stages[0].scale != 1.0
        || constantPrepared.stages[0].offset != 0.0
        || ! near (evaluatePreparedTransferCurve (0.2, constantPrepared), 1.0, 1.0e-12))
        return 53;

    auto flatCurve = identity;
    flatCurve.a1 = flatCurve.a2 = flatCurve.a3 = flatCurve.a4 = flatCurve.a5 = 0.0;
    flatCurve.depth = 0.0;
    flatCurve.normalizeTC = true;
    const auto flatPrepared = prepareTransferCurve (flatCurve, 5);
    if (flatPrepared.finalCurve.scale != 1.0 || flatPrepared.finalCurve.offset != 0.0
        || ! near (evaluatePreparedTransferCurve (0.37, flatPrepared), 0.0, 1.0e-12))
        return 54;

    auto unusableCurve = identity;
    unusableCurve.a2 = std::numeric_limits<double>::quiet_NaN();
    unusableCurve.normalizeTC = true;
    const auto fallbackCurve = prepareTransferCurve (unusableCurve, 9);
    if (! fallbackCurve.normalizationDiagnostic
        || ! std::isfinite (evaluatePreparedTransferCurve (0.43, fallbackCurve))
        || fallbackCurve.parameters.a2 == 0.0)
        return 57;

    auto sharpCurve = normalizedCase;
    sharpCurve.linearMode = LinearCurveMode::random;
    sharpCurve.linearSegments = 8;
    sharpCurve.linearMaxDeviation = 0.93;
    sharpCurve.linearRandomFractions = { -0.96, 0.91, -0.88, 0.97, -0.93, 0.89, -0.95 };
    sharpCurve.frequency = 100.0;
    sharpCurve.a1 = 1.0;
    sharpCurve.a2 = -0.91;
    sharpCurve.a3 = 0.83;
    sharpCurve.a4 = -0.74;
    sharpCurve.a5 = 0.62;
    sharpCurve.clippingAmount = 1.0;
    sharpCurve.threshold = 0.97;
    sharpCurve.normalizeEveryStage = true;
    sharpCurve.normalizeTC = true;
    const auto representativeStart = std::chrono::steady_clock::now();
    const auto representativePrepared = prepareTransferCurve (normalizedCase, 5);
    const auto representativeMicros = std::chrono::duration_cast<std::chrono::microseconds> (
        std::chrono::steady_clock::now() - representativeStart).count();
    if (representativePrepared.normalizationDiagnostic)
        return 58;
    const auto preparationStart = std::chrono::steady_clock::now();
    const auto sharpPrepared = prepareTransferCurve (sharpCurve, 7);
    const auto preparationMicros = std::chrono::duration_cast<std::chrono::microseconds> (
        std::chrono::steady_clock::now() - preparationStart).count();
    for (int i = 0; i <= 8192; ++i)
    {
        const auto x = -1.0 + 2.0 * i / 8192.0;
        if (! std::isfinite (evaluatePreparedTransferCurve (x, sharpPrepared)))
            return 55;
    }
    std::cout << "Representative coefficient preparation: " << representativeMicros << " us; "
              << "high-frequency/sharp preparation: " << preparationMicros << " us\n";

    // RMS compensation is runtime level state, not part of the static transfer
    // curve evaluator used by these pure-function tests.
    auto rmsIndependent = tcOnly;
    rmsIndependent.rmsNormalize = false;
    const auto rmsOffPrepared = prepareTransferCurve (rmsIndependent, 7);
    rmsIndependent.rmsNormalize = true;
    const auto rmsOnPrepared = prepareTransferCurve (rmsIndependent, 8);
    if (! near (evaluatePreparedTransferCurve (0.29, rmsOffPrepared),
                evaluatePreparedTransferCurve (0.29, rmsOnPrepared), 0.0))
        return 56;

    // Independently evaluate polynomial -> sinusoid -> clipping so stage order
    // and each stage's input are checked against the formulas.
    // Compute a serial expected value independently so an accidental change in
    // stage input (for example sinusoid before polynomial) is detected.
    auto polySinu = identity;
    polySinu.a1 = 0.65;
    polySinu.a2 = -0.2;
    polySinu.depth = 0.72;
    polySinu.frequency = 1.3;
    const auto phaseRadians = 0.37;
    polySinu.phaseDegrees = phaseRadians * 180.0 / transferCurvePi;
    polySinu.clippingAmount = 0.36;
    polySinu.threshold = 0.2;
    const auto q = 0.43;
    const auto polynomial = polySinu.a1 * q + polySinu.a2 * q * q;
    const auto serialW = polynomial + polySinu.depth * std::sin (
        transferCurvePi * polySinu.frequency * polynomial + phaseRadians);
    const auto clipBlend = std::sqrt (polySinu.clippingAmount);
    const auto clipThreshold = 1.0 - 0.95 * polySinu.threshold;
    const auto expectedSerial = (1.0 - clipBlend) * serialW
                              + clipBlend * std::clamp (serialW, -clipThreshold, clipThreshold);
    if (! near (evaluateTransferCurve (q, polySinu), expectedSerial, 1.0e-12))
        return 44;

    auto inactivePolynomial = identity;
    inactivePolynomial.a1 = 0.0;
    inactivePolynomial.normalizeEveryStage = true;
    inactivePolynomial.activeStages[static_cast<size_t> (TransferCurveStage::polynomial)] = false;
    const auto inactivePolynomialPrepared = prepareTransferCurve (inactivePolynomial, 11);
    if (inactivePolynomialPrepared.stages[static_cast<size_t> (TransferCurveStage::polynomial)].scale != 1.0
        || inactivePolynomialPrepared.stages[static_cast<size_t> (TransferCurveStage::polynomial)].offset != 0.0
        || ! near (evaluateTransferCurve (0.37, inactivePolynomial), 0.37, 1.0e-12)
        || ! near (evaluatePreparedTransferCurve (0.37, inactivePolynomialPrepared),
                   0.37, 1.0e-12))
        return 65;
    auto allInactive = identity;
    allInactive.activeStages.fill (false);
    const auto allInactivePrepared = prepareTransferCurve (allInactive, 12);
    if (! near (evaluateTransferCurve (-0.42, allInactive), -0.42, 1.0e-12)
        || ! near (evaluatePreparedTransferCurve (-0.42, allInactivePrepared),
                   -0.42, 1.0e-12))
        return 66;

    // Frequency means complete cycles across x=-1..1; quarter-cycle probes
    // check both the count and phase locations without relying on a plot.
    auto cycles = identity;
    cycles.depth = 1.0;
    cycles.phaseDegrees = 0.0;
    for (int cycleCount = 1; cycleCount <= 5; ++cycleCount)
    {
        cycles.frequency = static_cast<double> (cycleCount);
        for (int cycle = 0; cycle < cycleCount; ++cycle)
            for (int quarter = 0; quarter <= 4; ++quarter)
            {
                const auto x = -1.0 + 2.0 * (cycle + quarter / 4.0) / cycleCount;
                const auto expectedContribution = std::sin (
                    transferCurvePi * cycleCount * x);
                if (! near (evaluateTransferCurve (x, cycles) - x,
                            expectedContribution, 1.0e-12))
                    return 47;
            }
    }

    // Scaling zero must be bit-for-bit legacy behavior. Nonzero scaling then
    // checks depth direction, cycle redistribution, and continuity at ±1.
    auto scaledSinusoid = identity;
    scaledSinusoid.depth = 0.73;
    scaledSinusoid.frequency = 3.0;
    scaledSinusoid.phaseDegrees = 23.0;
    for (const auto x : { -1.2, -1.0, -0.37, 0.0, 0.42, 1.0, 1.2 })
    {
        const auto legacy = x + scaledSinusoid.depth * std::sin (
            transferCurvePi * scaledSinusoid.frequency * x
            + scaledSinusoid.phaseDegrees * transferCurvePi / 180.0);
        if (evaluateSinusoidStage (x, scaledSinusoid) != legacy)
            return 68;
    }

    scaledSinusoid.sinusoidDepthScaling = -1.0;
    if (sinusoidDepthMultiplier (-1.0, -1.0) != 0.0
        || sinusoidDepthMultiplier (1.0, -1.0) != 1.0)
        return 69;
    scaledSinusoid.sinusoidDepthScaling = 1.0;
    if (sinusoidDepthMultiplier (-1.0, 1.0) != 1.0
        || sinusoidDepthMultiplier (1.0, 1.0) != 0.0
        || sinusoidDepthMultiplier (-1.2, 1.0) != 1.0
        || sinusoidDepthMultiplier (1.2, 1.0) != 0.0)
        return 70;

    scaledSinusoid.sinusoidDepthScaling = 0.0;
    scaledSinusoid.sinusoidFrequencyScaling = -1.0;
    const auto phaseAtZero = sinusoidPhase (0.0, scaledSinusoid);
    if (! near (sinusoidPhase (-1.0, scaledSinusoid) - phaseAtZero,
                -transferCurvePi * scaledSinusoid.frequency * 0.5, 1.0e-12)
        || ! near (sinusoidPhase (1.0, scaledSinusoid) - phaseAtZero,
                   transferCurvePi * scaledSinusoid.frequency * 1.5, 1.0e-12)
        || ! near (sinusoidPhase (1.0, scaledSinusoid)
                       - sinusoidPhase (-1.0, scaledSinusoid),
                   transferCurvePi * scaledSinusoid.frequency * 2.0, 1.0e-12))
        return 71;
    scaledSinusoid.sinusoidFrequencyScaling = 1.0;
    if (! near (sinusoidPhase (-1.0, scaledSinusoid)
                       - sinusoidPhase (0.0, scaledSinusoid),
                   -transferCurvePi * scaledSinusoid.frequency * 1.5, 1.0e-12)
        || ! near (sinusoidPhase (1.0, scaledSinusoid)
                       - sinusoidPhase (0.0, scaledSinusoid),
                   transferCurvePi * scaledSinusoid.frequency * 0.5, 1.0e-12)
        || ! near (sinusoidPhase (1.0, scaledSinusoid)
                       - sinusoidPhase (-1.0, scaledSinusoid),
                   transferCurvePi * scaledSinusoid.frequency * 2.0, 1.0e-12))
        return 72;
    for (const auto scaling : { -1.0, 1.0 })
    {
        scaledSinusoid.sinusoidFrequencyScaling = scaling;
        for (const auto edge : { -1.0, 1.0 })
        {
            const auto epsilon = 1.0e-8;
            const auto left = sinusoidPhase (edge - epsilon, scaledSinusoid);
            const auto at = sinusoidPhase (edge, scaledSinusoid);
            const auto right = sinusoidPhase (edge + epsilon, scaledSinusoid);
            if (std::abs (left - at) > 1.0e-6 || std::abs (right - at) > 1.0e-6
                || std::abs ((at - left) - (right - at)) > 1.0e-6)
                return 73;
        }
    }

    auto scaledForNormalization = normalizedCase;
    scaledForNormalization.sinusoidDepthScaling = -0.55;
    scaledForNormalization.sinusoidFrequencyScaling = 0.7;
    for (const auto normalize : { false, true })
    {
        scaledForNormalization.normalizeTC = normalize;
        scaledForNormalization.normalizeEveryStage = normalize;
        const auto prepared = prepareTransferCurve (scaledForNormalization, 100 + normalize);
        for (int i = 0; i <= 1024; ++i)
        {
            const auto x = -1.0 + 2.0 * i / 1024.0;
            if (! std::isfinite (evaluatePreparedTransferCurve (x, prepared)))
                return 74;
        }
    }

    polySinu.depth = 0.0;
    const auto expectedZeroDepth = (1.0 - clipBlend) * polynomial
                                 + clipBlend * std::clamp (polynomial, -clipThreshold,
                                                           clipThreshold);
    if (! near (evaluateTransferCurve (q, polySinu), expectedZeroDepth, 1.0e-12))
        return 46;

    // Linear knee tests cover positive/negative displacement, both endpoint
    // positions, zero deviation, and the identity extension outside the range.
    auto linearTwo = identity;
    linearTwo.linearPosition = 0.625;
    linearTwo.linearDeviation = 0.6;
    const auto positiveKnee = linearKneeHeight (0.25, 0.6);
    if (! near (evaluateLinearCurve (-1.0, linearTwo), -1.0, 0.0)
        || ! near (evaluateLinearCurve (0.25, linearTwo), positiveKnee, 1.0e-12)
        || ! near (evaluateLinearCurve (0.625, linearTwo),
                   positiveKnee + (0.625 - 0.25) * (1.0 - positiveKnee) / 0.75, 1.0e-12)
        || ! near (evaluateLinearCurve (1.0, linearTwo), 1.0, 0.0))
        return 30;

    linearTwo.linearDeviation = -0.6;
    const auto negativeKnee = linearKneeHeight (0.25, -0.6);
    if (! near (evaluateLinearCurve (-0.5, linearTwo),
                -1.0 + 0.5 * (negativeKnee + 1.0) / 1.25, 1.0e-12)
        || ! near (evaluateLinearCurve (0.25, linearTwo), negativeKnee, 1.0e-12))
        return 31;

    linearTwo.linearPosition = -1.0;
    linearTwo.linearDeviation = 0.5;
    const auto leftEndpointKnee = linearKneeHeight (-1.0, 0.5);
    if (! near (evaluateLinearCurve (-1.0, linearTwo), leftEndpointKnee, 0.0)
        || ! near (evaluateLinearCurve (0.0, linearTwo), (leftEndpointKnee + 1.0) * 0.5, 1.0e-12)
        || ! near (evaluateLinearCurve (-1.001, linearTwo), -1.001, 0.0))
        return 32;

    linearTwo.linearPosition = 1.0;
    linearTwo.linearDeviation = -0.5;
    const auto rightEndpointKnee = linearKneeHeight (1.0, -0.5);
    if (! near (evaluateLinearCurve (1.0, linearTwo), rightEndpointKnee, 0.0)
        || ! near (evaluateLinearCurve (0.0, linearTwo),
                   -1.0 + (rightEndpointKnee + 1.0) * 0.5, 1.0e-12)
        || ! near (evaluateLinearCurve (1.001, linearTwo), 1.001, 0.0))
        return 33;

    linearTwo.linearDeviation = 0.0;
    for (const auto x : { -1.0, -0.37, 0.0, 0.82, 1.0 })
        if (evaluateLinearCurve (x, linearTwo) != x)
            return 34;

    auto centeredPosition = identity;
    centeredPosition.linearDeviation = 0.5;
    if (! near (evaluateLinearCurve (0.0, centeredPosition), 0.5, 1.0e-12))
        return 59;

    // Random mode uses seven stored fractions for interior breakpoints; varying
    // segment count changes which prefix of that array participates.
    auto linearRandom = identity;
    linearRandom.linearMode = LinearCurveMode::random;
    linearRandom.linearSegments = 4;
    linearRandom.linearMaxDeviation = 0.4;
    linearRandom.linearRandomFractions = { 0.5, -1.0, 0.25, 0.8, -0.6, 1.0, -0.9 };
    const auto randomX1 = -0.5;
    const auto randomY1 = linearKneeHeight (randomX1, 0.2);
    const auto randomX2 = 0.0;
    const auto randomY2 = linearKneeHeight (randomX2, -0.4);
    const auto randomAtQuarter = interpolateLinearSegment (0.25, randomX2, randomY2,
                                                            0.5, linearKneeHeight (0.5, 0.1));
    if (! near (evaluateLinearCurve (-0.5, linearRandom), randomY1, 1.0e-12)
        || ! near (evaluateLinearCurve (0.0, linearRandom), randomY2, 1.0e-12)
        || ! near (evaluateLinearCurve (0.25, linearRandom), randomAtQuarter, 1.0e-12))
        return 35;

    const auto quarterWithLargerMax = [&linearRandom]
    {
        auto p = linearRandom;
        p.linearMaxDeviation = 0.8;
        return evaluateLinearCurve (0.25, p);
    }();
    if (near (quarterWithLargerMax, randomAtQuarter, 1.0e-8))
        return 36;

    linearRandom.linearSegments = 8;
    const auto eightSegmentsAtZero = evaluateLinearCurve (0.0, linearRandom);
    const auto expectedAtZero = linearKneeHeight (0.0, 0.8 * 0.4);
    if (! near (eightSegmentsAtZero, expectedAtZero, 1.0e-12))
        return 37;
    linearRandom.linearMaxDeviation = 0.0;
    for (const auto x : { -1.0, -0.37, 0.0, 0.82, 1.0 })
        if (evaluateLinearCurve (x, linearRandom) != x)
            return 38;

    // Isolate each polynomial term at x=.5 to check its power independently.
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

    // Compare exponential/log helpers against independent formulas at both
    // halves, the center, and the endpoints before testing serial composition.
    auto exponentialLog = identity;
    exponentialLog.singleCurve = 7.35;
    exponentialLog.expLogMix = 0.37;
    for (const auto x : { -1.0, -0.73, 0.0, 0.28, 1.0 })
    {
        const auto expected = expectedSingle (x, exponentialLog.singleCurve, exponentialLog.expLogMix);
        if (! near (evaluateTransferCurve (x, exponentialLog), expected, 2.0e-14))
            return 20;
    }

    auto linearThenExpLog = exponentialLog;
    linearThenExpLog.linearPosition = 0.2;
    linearThenExpLog.linearDeviation = 0.5;
    const auto serialInput = 0.5;
    const auto linearOutput = evaluateLinearCurve (serialInput, linearThenExpLog);
    auto linearOnly = identity;
    linearOnly.linearPosition = linearThenExpLog.linearPosition;
    linearOnly.linearDeviation = linearThenExpLog.linearDeviation;
    if (! near (evaluateTransferCurve (serialInput, linearOnly), linearOutput, 1.0e-12))
        return 39;
    const auto expectedLinearThenSingle = expectedSingle (
        linearOutput, linearThenExpLog.singleCurve, linearThenExpLog.expLogMix);
    if (! near (evaluateTransferCurve (serialInput, linearThenExpLog),
                expectedLinearThenSingle, 2.0e-14)
        || near (expectedLinearThenSingle,
                 expectedSingle (serialInput, linearThenExpLog.singleCurve,
                                 linearThenExpLog.expLogMix), 1.0e-6))
        return 40;

    auto linearThenSplit = identity;
    linearThenSplit.linearPosition = 0.2;
    linearThenSplit.linearDeviation = 0.5;
    linearThenSplit.splitCurve = -9.25;
    linearThenSplit.upperHalfReversal = 0.23;
    linearThenSplit.lowerHalfReversal = 0.78;
    linearThenSplit.expLogMix = 0.64;
    const auto expectedLinearThenSplit = expectedSplit (
        linearOutput, linearThenSplit.splitCurve, linearThenSplit.upperHalfReversal,
        linearThenSplit.lowerHalfReversal, linearThenSplit.expLogMix);
    if (! near (evaluateTransferCurve (serialInput, linearThenSplit),
                expectedLinearThenSplit, 2.0e-14)
        || near (expectedLinearThenSplit,
                 expectedSplit (serialInput, linearThenSplit.splitCurve,
                                linearThenSplit.upperHalfReversal,
                                linearThenSplit.lowerHalfReversal,
                                linearThenSplit.expLogMix), 1.0e-6))
        return 41;

    auto identityThenSingle = exponentialLog;
    identityThenSingle.linearDeviation = 0.0;
    auto identityThenSplit = linearThenSplit;
    identityThenSplit.linearDeviation = 0.0;
    if (! near (evaluateTransferCurve (serialInput, identityThenSingle),
                expectedSingle (serialInput, identityThenSingle.singleCurve,
                                identityThenSingle.expLogMix), 2.0e-14)
        || ! near (evaluateTransferCurve (serialInput, identityThenSplit),
                   expectedSplit (serialInput, identityThenSplit.splitCurve,
                                  identityThenSplit.upperHalfReversal,
                                  identityThenSplit.lowerHalfReversal,
                                  identityThenSplit.expLogMix), 2.0e-14))
        return 42;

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

    // Parsing accepts supported letters case-insensitively but must reject
    // incomplete or duplicate permutations without replacing the prior order.
    auto parsedOrder = defaultTransferCurveStageOrder;
    if (! parseTransferCurveStageOrder ("c-sPeLf!", parsedOrder)
        || formatTransferCurveStageOrder (parsedOrder) != "CSPELF"
        || parseTransferCurveStageOrder ("LEP", parsedOrder)
        || formatTransferCurveStageOrder (parsedOrder) != "CSPELF"
        || parseTransferCurveStageOrder ("LEPPSCF", parsedOrder)
        || formatTransferCurveStageOrder (parsedOrder) != "CSPELF")
        return 60;
    if (! parseLegacyTransferCurveStageOrder ("e-cPsL", parsedOrder)
        || formatTransferCurveStageOrder (parsedOrder) != "ECPSLF")
        return 65;

    // Visit every permutation and verify preparation stays finite and maps the
    // output range even when the static curve includes the live filter stage.
    // Exhaust all 6! orders: preparation must remain finite and filter's static
    // response must remain unity regardless of where the live filter is placed.
    auto permutation = defaultTransferCurveStageOrder;
    auto permutationCount = 0;
    auto permutationCurve = normalizedCase;
    permutationCurve.normalizeEveryStage = true;
    permutationCurve.normalizeTC = true;
    permutationCurve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
    do
    {
        permutationCurve.stageOrder = permutation;
        const auto prepared = prepareTransferCurve (permutationCurve,
                                                     static_cast<uint64_t> (permutationCount));
        if (prepared.normalizationDiagnostic)
            return 61;
        const auto filterIndex = static_cast<size_t> (TransferCurveStage::filterLowPass);
        if (prepared.stages[filterIndex].scale != 1.0
            || prepared.stages[filterIndex].offset != 0.0)
            return 66;
        auto permutationMinimum = std::numeric_limits<double>::infinity();
        auto permutationMaximum = -std::numeric_limits<double>::infinity();
        for (int sample = 0; sample <= 4096; ++sample)
        {
            const auto x = -1.0 + 2.0 * sample / 4096.0;
            const auto y = evaluatePreparedTransferCurve (x, prepared);
            if (! std::isfinite (y)
                || ! std::isfinite (evaluateTransferCurve (x, permutationCurve)))
                return 62;
            permutationMinimum = std::min (permutationMinimum, y);
            permutationMaximum = std::max (permutationMaximum, y);
        }
        if (permutationMaximum < 0.95 || permutationMinimum > -0.95)
        {
            std::cerr << "Permutation normalization range failed for "
                      << formatTransferCurveStageOrder (permutation) << ": "
                      << permutationMinimum << ".." << permutationMaximum << '\n';
            return 64;
        }
        ++permutationCount;
    }
    while (std::next_permutation (permutation.begin(), permutation.end(),
        [] (TransferCurveStage left, TransferCurveStage right)
        {
            return static_cast<uint8_t> (left) < static_cast<uint8_t> (right);
        }));
    if (permutationCount != 720)
        return 63;

    std::cout << "Transfer curves and static RMS normalization checks passed.\n";
    return 0;
}
