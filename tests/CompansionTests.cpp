#include "../PkDistDspKernel.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

// ======================================================================================================
// Tests the level-independence compansion path in the DSP kernel, including steady-state gain and smooth
// transitions when its controls or oversampling mode change.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Rendering and measurement helpers create repeatable signals for the envelope and transition checks.
    // ======================================================================================================
    bool close (double a, double b, double tolerance)
    {
        return std::abs (a - b) <= tolerance;
    }

    std::vector<float> renderIdentity (double independence, bool oversampling,
                                       double attackMilliseconds = 5.0,
                                       double releaseMilliseconds = 150.0)
    {
        // Identity shaping makes output changes attributable to compansion and
        // latency alignment rather than nonlinear curve stages.
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 64;
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.compansion.levelIndependence = independence;
        targets.compansion.attackMilliseconds = attackMilliseconds;
        targets.compansion.releaseMilliseconds = releaseMilliseconds;
        targets.oversamplingEnabled = oversampling;
        targets.preparedCurve = prepareTransferCurve (targets.curve);

        PkDistDspKernel kernel;
        kernel.prepare (sampleRate, blockSize, 2, targets);
        std::vector<float> output;
        output.reserve (static_cast<size_t> (sampleRate));
        for (int block = 0; block < static_cast<int> (sampleRate) / blockSize; ++block)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int i = 0; i < blockSize; ++i)
            {
                buffer.setSample (0, i, 0.2f);
                buffer.setSample (1, i, -0.1f);
            }
            kernel.process (buffer, 2, targets);
            for (int i = 0; i < blockSize; ++i)
                output.push_back (buffer.getSample (0, i));
        }
        return output;
    }

    bool offsetSilenceRemainsFinite()
    {
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.compansion.levelIndependence = 1.0;
        targets.curve.linearDeviation = 0.5;
        targets.preparedCurve = prepareTransferCurve (targets.curve);
        PkDistDspKernel kernel;
        kernel.prepare (48000.0, 64, 2, targets);
        auto sawOffset = false;
        for (int block = 0; block < 4; ++block)
        {
            juce::AudioBuffer<float> buffer (2, 64);
            kernel.process (buffer, 2, targets);
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            {
                const auto value = buffer.getSample (0, sample);
                if (! std::isfinite (value))
                    return false;
                sawOffset |= std::abs (value) > 1.0e-5f;
            }
        }
        return sawOffset;
    }

    bool sequenceTransitionIsSmooth (bool normalizeCurve)
    {
        // Warm the old order to steady state, then change the prepared snapshot
        // and check that the first block moves toward the new output smoothly.
        constexpr int blockSize = 64;
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.curve.a1 = 0.65;
        targets.curve.a2 = 0.48;
        targets.curve.a3 = -0.21;
        targets.curve.depth = 0.62;
        targets.curve.frequency = 0.8;
        targets.curve.clippingAmount = 0.3;
        targets.curve.threshold = 0.4;
        targets.curve.normalizeTC = normalizeCurve;
        targets.curve.normalizeEveryStage = normalizeCurve;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 1);
        const auto input = 0.57;
        const auto oldOutput = evaluatePreparedTransferCurve (input, targets.preparedCurve);

        PkDistDspKernel kernel;
        kernel.prepare (48000.0, blockSize, 2, targets);
        for (int block = 0; block < 100; ++block)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
                buffer.setSample (0, sample, static_cast<float> (input));
            kernel.process (buffer, 1, targets);
        }

        auto changedOrder = defaultTransferCurveStageOrder;
        if (! parseTransferCurveStageOrder ("CSPELF", changedOrder))
            return false;
        targets.curve.stageOrder = changedOrder;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 2);
        const auto newOutput = evaluatePreparedTransferCurve (input, targets.preparedCurve);
        if (std::abs (newOutput - oldOutput) < 0.001)
        {
            std::cerr << "Sequence output difference too small: old=" << oldOutput
                      << " new=" << newOutput << " normalized=" << normalizeCurve << '\n';
            return false;
        }

        juce::AudioBuffer<float> transition (2, blockSize);
        for (int sample = 0; sample < blockSize; ++sample)
            transition.setSample (0, sample, static_cast<float> (input));
        kernel.process (transition, 1, targets);
        const auto first = transition.getSample (0, 0);
        const auto last = transition.getSample (0, blockSize - 1);
        const auto smooth = std::abs (first - oldOutput) < std::abs (newOutput - oldOutput) * 0.2
            && std::abs (last - newOutput) < std::abs (first - newOutput);
        if (! smooth)
            std::cerr << "Transition values: old=" << oldOutput << " new=" << newOutput
                      << " first=" << first << " last=" << last << " normalized="
                      << normalizeCurve << '\n';
        return smooth;
    }

    bool activationTransitionIsSmooth (bool normalizeCurve, bool oversampling)
    {
        // This repeats the order transition check for an Active-flag change,
        // including a 4x path where both oversampled kernels must track state.
        constexpr int blockSize = 64;
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.oversamplingEnabled = oversampling;
        targets.curve.a1 = 0.65;
        targets.curve.a2 = 0.48;
        targets.curve.a3 = -0.21;
        targets.curve.depth = 0.62;
        targets.curve.frequency = 0.8;
        targets.curve.clippingAmount = 0.3;
        targets.curve.threshold = 0.4;
        targets.curve.normalizeTC = normalizeCurve;
        targets.curve.normalizeEveryStage = normalizeCurve;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 1);
        const auto input = 0.57;
        const auto oldOutput = evaluatePreparedTransferCurve (input, targets.preparedCurve);

        PkDistDspKernel kernel;
        kernel.prepare (48000.0, blockSize, 2, targets);
        for (int block = 0; block < 100; ++block)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
                buffer.setSample (0, sample, static_cast<float> (input));
            kernel.process (buffer, 1, targets);
        }

        targets.curve.activeStages[static_cast<size_t> (TransferCurveStage::polynomial)] = false;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 2);
        const auto newOutput = evaluatePreparedTransferCurve (input, targets.preparedCurve);
        if (std::abs (newOutput - oldOutput) < 0.001)
            return false;

        juce::AudioBuffer<float> transition (2, blockSize);
        for (int sample = 0; sample < blockSize; ++sample)
            transition.setSample (0, sample, static_cast<float> (input));
        kernel.process (transition, 1, targets);
        const auto first = transition.getSample (0, 0);
        const auto last = transition.getSample (0, blockSize - 1);
        return std::abs (first - oldOutput) < std::abs (newOutput - oldOutput) * 0.2
            && std::abs (last - newOutput) < std::abs (first - newOutput);
    }

    float renderWithRmsGain (bool normalizeTC, bool normalizeEveryStage)
    {
        constexpr int blockSize = 64;
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.normalizationGain = 1.5f;
        targets.curve.normalizeTC = normalizeTC;
        targets.curve.normalizeEveryStage = normalizeEveryStage;
        targets.preparedCurve = prepareTransferCurve (targets.curve);
        targets.preparedCurve.rmsGain = 1.5;

        PkDistDspKernel kernel;
        kernel.prepare (48000.0, blockSize, 2, targets);
        auto last = 0.0f;
        for (int block = 0; block < 16; ++block)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
            {
                buffer.setSample (0, sample, 0.1f);
                buffer.setSample (1, sample, -0.1f);
            }
            kernel.process (buffer, 2, targets);
            last = buffer.getSample (0, blockSize - 1);
        }
        return last;
    }

    bool rmsCurveTransitionKeepsMatchedLevel (bool oversampling)
    {
        // Change both curve and RMS gain together. During the fade, each curve
        // must use its own matching gain instead of mixing mismatched levels.
        constexpr int blockSize = 64;
        PkDistDspTargets targets;
        targets.amount = 1.0f;
        targets.oversamplingEnabled = oversampling;
        targets.curve.a1 = 0.5;
        targets.curve.rmsNormalize = true;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 1);
        targets.normalizationGain = 1.0f;

        PkDistDspKernel kernel;
        kernel.prepare (48000.0, blockSize, 1, targets);
        for (int block = 0; block < 64; ++block)
        {
            juce::AudioBuffer<float> buffer (1, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
                buffer.setSample (0, sample, 0.2f);
            kernel.process (buffer, 1, targets);
        }

        targets.curve.a1 = 1.0;
        targets.preparedCurve = prepareTransferCurve (targets.curve, 2);
        targets.preparedCurve.rmsGain = 0.5;
        targets.normalizationGain = 0.5f;
        const auto expectedSteadyOutput = evaluatePreparedTransferCurve (
            0.2, targets.preparedCurve) * targets.normalizationGain;
        auto maximumValue = -10.0;
        auto finalValue = 0.0;
        for (int block = 0; block < 30; ++block)
        {
            juce::AudioBuffer<float> buffer (1, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
                buffer.setSample (0, sample, 0.2f);
            kernel.process (buffer, 1, targets);
            for (int sample = 0; sample < blockSize; ++sample)
            {
                maximumValue = std::max (maximumValue,
                    static_cast<double> (buffer.getSample (0, sample)));
                if (! std::isfinite (buffer.getSample (0, sample)))
                    return false;
            }
            finalValue = buffer.getSample (0, blockSize - 1);
        }
        return maximumValue <= expectedSteadyOutput * 1.01 + 1.0e-4
            && std::abs (finalValue - expectedSteadyOutput) < 1.0e-3;
    }

    bool finalOutputFadeWaitsForReadyState()
    {
        const auto fail = [] (const char* reason)
        {
            std::cerr << "Final-output transition check: " << reason << '\n';
            return false;
        };
        constexpr int blockSize = 64;
        constexpr double sampleRate = 48000.0;
        PkDistDspTargets oldTargets;
        oldTargets.amount = 1.0f;
        oldTargets.curve.activeStages.fill (false);
        oldTargets.curve.activeStages[static_cast<size_t> (TransferCurveStage::polynomial)] = true;
        oldTargets.curve.a2 = 0.42;
        oldTargets.preparedCurve = prepareTransferCurve (oldTargets.curve, 1);

        auto newTargets = oldTargets;
        newTargets.curve.a2 = 1.15;
        newTargets.preparedCurve = prepareTransferCurve (newTargets.curve, 2);
        newTargets.finalOutputTransitionSequence = 1;
        newTargets.finalOutputTransitionReady = false;

        PkDistDspKernel transitioningKernel, oldReferenceKernel, newReferenceKernel;
        transitioningKernel.prepare (sampleRate, blockSize, 1, oldTargets);
        oldReferenceKernel.prepare (sampleRate, blockSize, 1, oldTargets);
        newReferenceKernel.prepare (sampleRate, blockSize, 1, newTargets);
        auto sampleIndex = 0;
        const auto makeSineBlock = [&]
        {
            juce::AudioBuffer<float> buffer (1, blockSize);
            for (int sample = 0; sample < blockSize; ++sample, ++sampleIndex)
                buffer.setSample (0, sample, static_cast<float> (0.4 * std::sin (
                    2.0 * std::acos (-1.0) * 440.0 * sampleIndex / sampleRate)));
            return buffer;
        };
        const auto processBlock = [] (PkDistDspKernel& kernel,
                                      const PkDistDspTargets& targets,
                                      const juce::AudioBuffer<float>& input)
        {
            auto buffer = input;
            kernel.process (buffer, 1, targets);
            return buffer;
        };

        // Warm all three kernels with identical history and continuous input.
        for (int block = 0; block < 32; ++block)
        {
            const auto input = makeSineBlock();
            auto transitionBlock = processBlock (transitioningKernel, oldTargets, input);
            auto oldBlock = processBlock (oldReferenceKernel, oldTargets, input);
            auto newBlock = processBlock (newReferenceKernel, newTargets, input);
            juce::ignoreUnused (transitionBlock, oldBlock, newBlock);
        }

        auto previousGain = 1.0f;
        for (int block = 0; block < 15; ++block)
        {
            const auto input = makeSineBlock();
            const auto transitionBlock = processBlock (transitioningKernel, newTargets, input);
            const auto oldBlock = processBlock (oldReferenceKernel, oldTargets, input);
            processBlock (newReferenceKernel, newTargets, input);
            const auto gain = transitioningKernel.getFinalOutputTransitionGain();
            const auto priorGain = previousGain;
            if (gain > previousGain + 1.0e-6f)
                return fail ("gain rose during fade-down");
            previousGain = gain;

            double transitionedRms = 0.0, oldRms = 0.0;
            for (int sample = 0; sample < blockSize; ++sample)
            {
                const auto output = transitionBlock.getSample (0, sample);
                const auto oldOutput = oldBlock.getSample (0, sample);
                transitionedRms += output * output;
                oldRms += oldOutput * oldOutput;
            }
            const auto ratio = oldRms > 1.0e-12
                ? std::sqrt (transitionedRms / oldRms) : 0.0;
            const auto expectedBlockGain = (priorGain + gain) * 0.5;
            if (std::abs (ratio - expectedBlockGain) > 0.06)
            {
                std::cerr << "Fade-down did not follow the old processed sound: measured="
                          << ratio << " expected~=" << expectedBlockGain << '\n';
                return fail ("fade-down did not track the old processed output");
            }
        }
        if (transitioningKernel.getFinalOutputTransitionGain() > 1.0e-5f)
            return fail ("20 ms fade-down did not reach silence");

        // A worker result is deliberately withheld: silence must persist and the
        // transition must not install or reveal the changed polynomial early.
        for (int block = 0; block < 3; ++block)
        {
            const auto input = makeSineBlock();
            const auto output = processBlock (transitioningKernel, newTargets, input);
            processBlock (oldReferenceKernel, oldTargets, input);
            processBlock (newReferenceKernel, newTargets, input);
            for (int sample = 0; sample < blockSize; ++sample)
                if (std::abs (output.getSample (0, sample)) > 1.0e-7f)
                    return fail ("output was audible while preparation was withheld");
        }

        newTargets.finalOutputTransitionReady = true;
        auto gainStartedRising = false;
        auto returnedAtFullGain = false;
        previousGain = 0.0f;
        for (int block = 0; block < 60; ++block)
        {
            const auto input = makeSineBlock();
            const auto output = processBlock (transitioningKernel, newTargets, input);
            processBlock (oldReferenceKernel, oldTargets, input);
            processBlock (newReferenceKernel, newTargets, input);
            const auto gain = transitioningKernel.getFinalOutputTransitionGain();
            if (gain > previousGain + 1.0e-6f)
                gainStartedRising = true;
            if (gainStartedRising && gain + 1.0e-6f < previousGain)
                return fail ("gain fell after fade-up began");
            previousGain = gain;
            if (gain <= 1.0e-6f)
                for (int sample = 0; sample < blockSize; ++sample)
                    if (std::abs (output.getSample (0, sample)) > 1.0e-7f)
                        return fail ("new state became audible before fade-up");
            if (gain >= 0.99999f)
            {
                returnedAtFullGain = true;
                break;
            }
        }
        if (! gainStartedRising || ! returnedAtFullGain)
            return fail ("output did not complete its return fade");

        // The block that first reaches unity contains the end of the ramp.
        // Compare the following whole block against a continuously running
        // kernel already in the new state.
        const auto input = makeSineBlock();
        const auto output = processBlock (transitioningKernel, newTargets, input);
        const auto expected = processBlock (newReferenceKernel, newTargets, input);
        auto maximumDifference = 0.0f;
        for (int sample = 0; sample < blockSize; ++sample)
            maximumDifference = std::max (maximumDifference,
                std::abs (output.getSample (0, sample) - expected.getSample (0, sample)));
        if (maximumDifference > 2.0e-4f)
        {
            std::cerr << "Final-output transition maximum steady-state difference="
                      << maximumDifference << '\n';
            return fail ("final output did not match the prepared new state");
        }
        return true;
    }
} // namespace

// ======================================================================================================
// Runs compansion mapping, envelope response, and transition assertions using prepared DSP kernels.
// ======================================================================================================
int main()
{
    // --- Check curve/order transitions before testing envelope arithmetic. ---
    // These renders exercise the same two-bank handoff used by live DSP when a
    // prepared curve, Active flag, or normalization gain changes.
    const auto normalSequenceSmooth = sequenceTransitionIsSmooth (false);
    const auto normalizedSequenceSmooth = sequenceTransitionIsSmooth (true);
    const auto normalActivationSmooth = activationTransitionIsSmooth (false, false);
    const auto oversampledActivationSmooth = activationTransitionIsSmooth (true, true);
    const auto normalRmsTransitionSmooth = rmsCurveTransitionKeepsMatchedLevel (false);
    const auto oversampledRmsTransitionSmooth = rmsCurveTransitionKeepsMatchedLevel (true);
    const auto finalOutputFadeSafe = finalOutputFadeWaitsForReadyState();
    if (! normalSequenceSmooth)
        std::cerr << "Normal-rate stage-order transition failed.\n";
    if (! normalizedSequenceSmooth)
        std::cerr << "Normalized stage-order transition failed.\n";
    if (! normalActivationSmooth)
        std::cerr << "Normal-rate activation transition failed.\n";
    if (! oversampledActivationSmooth)
        std::cerr << "Oversampled activation transition failed.\n";
    if (! normalRmsTransitionSmooth)
        std::cerr << "Normal-rate RMS-matched curve transition failed.\n";
    if (! oversampledRmsTransitionSmooth)
        std::cerr << "Oversampled RMS-matched curve transition failed.\n";
    if (! finalOutputFadeSafe)
        std::cerr << "Preset/randomize final-output fade or prepared-state gate failed.\n";
    if (! normalSequenceSmooth || ! normalizedSequenceSmooth || ! normalActivationSmooth
        || ! oversampledActivationSmooth || ! normalRmsTransitionSmooth
        || ! oversampledRmsTransitionSmooth || ! finalOutputFadeSafe)
    {
        std::cerr << "Stage sequence or activation changes were not smoothly crossfaded.\n";
        return 90;
    }
    // --- Verify native milliseconds map to the expected per-sample coefficients. ---
    // At 48 kHz, 5 ms spans 240 samples and 150 ms spans 7200 samples.
    const auto attack = compansionEnvelopeCoefficient (5.0, 48000.0);
    const auto release = compansionEnvelopeCoefficient (150.0, 48000.0);
    const auto minimumRelease = compansionEnvelopeCoefficient (1.0, 48000.0);
    const auto maximumRelease = compansionEnvelopeCoefficient (1000.0, 48000.0);
    if (! close (attack, std::exp (-1.0 / 240.0), 1.0e-14)
        || ! close (release, std::exp (-1.0 / 7200.0), 1.0e-14)
        || ! close (minimumRelease, std::exp (-1.0 / 48.0), 1.0e-14)
        || ! close (compansionEnvelopeCoefficient (0.1, 48000.0), minimumRelease, 1.0e-14)
        || ! close (maximumRelease, std::exp (-1.0 / 48000.0), 1.0e-14)
        || ! close (compansionEnvelopeCoefficient (2000.0, 48000.0), maximumRelease, 1.0e-14)
        || ! close (stereoLinkedPeak (0.1f, -0.7f), 0.7, 1.0e-7))
    {
        std::cerr << "Detector coefficients or stereo link are incorrect.\n";
        return 1;
    }

    // --- Check the ratio control and the envelope's bounded gain law. ---
    // Endpoints are explicit (1:1 and 32:1); interior points test monotonicity
    // and the inverse mapping used when a user types a ratio into the GUI.
    CompansionEnvelope envelope;
    const auto unity = envelope.nextGain (0.4, 0.0, attack, release);
    if (unity != 1.0f || ! std::isfinite (unity))
        return 2;
    constexpr std::array<double, 3> sliderPoints { 0.0, 0.5, 1.0 };
    constexpr std::array<double, 3> expectedRatios { 1.0, 2.0, 32.0 };
    for (size_t point = 0; point < sliderPoints.size(); ++point)
    {
        if (! close (compansionRatioFromSlider (sliderPoints[point]),
                     expectedRatios[point], 1.0e-12)
            || ! close (compansionSliderFromRatio (expectedRatios[point]),
                        sliderPoints[point], 1.0e-12))
            return 18;
    }
    auto previousRatio = compansionRatioFromSlider (0.0);
    for (int step = 1; step <= 1000; ++step)
    {
        const auto sliderValue = static_cast<double> (step) / 1000.0;
        const auto ratio = compansionRatioFromSlider (sliderValue);
        if (ratio <= previousRatio)
            return 19;
        previousRatio = ratio;
    }
    envelope.reset();
    auto gain = envelope.nextGain (0.0, 1.0, attack, release);
    if (gain != 1.0f)
        return 3;
    for (int n = 0; n < 48000; ++n)
        gain = envelope.nextGain (0.0, 1.0, attack, release);
    if (! std::isfinite (gain) || gain != 1.0f || envelope.value != 0.0)
        return 4;
    envelope.reset();
    for (int n = 0; n < 48000; ++n)
        gain = envelope.nextGain (1000000.0, 1.0, 0.0, release);
    if (gain != 1.0f)
        return 10;
    envelope.reset();
    gain = envelope.nextGain (0.1, 1.0, 0.0, release);
    if (! close (20.0 * std::log10 (gain), 19.375, 1.0e-5))
        return 12;
    envelope.reset();
    gain = envelope.nextGain (0.001, 1.0, 0.0, release);
    if (! close (20.0 * std::log10 (gain), 58.125, 1.0e-4))
        return 13;
    envelope.reset();
    gain = envelope.nextGain (0.0001, 1.0, 0.0, release);
    if (! close (20.0 * std::log10 (gain), compansionMaximumBoostDb, 1.0e-5)
        || gain > compansionMaximumGain)
        return 14;
    envelope.reset();
    const auto gainAtMinus40 = envelope.nextGain (0.01, 1.0, 0.0, release);
    envelope.reset();
    const auto gainAtMinus20 = envelope.nextGain (0.1, 1.0, 0.0, release);
    const auto outputDeltaDb = (20.0 * std::log10 (0.1) + 20.0 * std::log10 (gainAtMinus20))
                             - (20.0 * std::log10 (0.01) + 20.0 * std::log10 (gainAtMinus40));
    if (! close (20.0 / outputDeltaDb, compansionMaximumRatio, 1.0e-3))
        return 17;
    envelope.reset();
    gain = envelope.nextGain (0.5, 1.0, 0.0, release);
    if (! close (20.0 * std::log10 (gain), 5.832456, 1.0e-4))
        return 15;
    envelope.reset();
    gain = envelope.nextGain (1.0, 1.0, 0.0, release);
    if (gain != 1.0f)
        return 16;
    envelope.reset();
    for (int n = 0; n < 240; ++n)
        gain = envelope.nextGain (0.5, 1.0, attack, release);
    if (! close (envelope.value, 0.5 * (1.0 - std::exp (-1.0)), 2.0e-6))
    {
        std::cerr << "Attack time constant does not follow the specified envelope.\n";
        return 5;
    }

    auto fastEnvelope = CompansionEnvelope {};
    for (int n = 0; n < 240; ++n)
        fastEnvelope.nextGain (0.5, 1.0, attack, release);
    for (int n = 0; n < 7200; ++n)
        fastEnvelope.nextGain (0.0, 1.0, attack, release);
    if (! close (fastEnvelope.value,
                 0.5 * (1.0 - std::exp (-1.0)) * std::exp (-1.0), 2.0e-6))
    {
        std::cerr << "Release time constant does not follow the specified envelope.\n";
        return 6;
    }

    // --- Confirm gain compensation cancels on an identity transfer curve. ---
    // Compare after the kernel's alignment startup so only steady behavior is
    // measured, then repeat with oversampling and optional RMS gain enabled.
    const auto plain = renderIdentity (0.0, false);
    const auto compensated = renderIdentity (1.0, false);
    auto maxIdentityError = 0.0;
    for (size_t i = 32; i < plain.size(); ++i)
        maxIdentityError = std::max (maxIdentityError,
            std::abs (static_cast<double> (plain[i] - compensated[i])));
    if (maxIdentityError > 2.0e-6)
    {
        std::cerr << "Compansion reciprocal did not cancel through the latency-free identity chain: "
                  << maxIdentityError << '\n';
        return 7;
    }

    const auto clampedRelease = renderIdentity (1.0, false, 100.0, 50.0);
    const auto attackMatchedRelease = renderIdentity (1.0, false, 100.0, 100.0);
    auto maxReleaseConstraintError = 0.0f;
    for (size_t sample = 0; sample < clampedRelease.size(); ++sample)
        maxReleaseConstraintError = std::max (maxReleaseConstraintError,
            std::abs (clampedRelease[sample] - attackMatchedRelease[sample]));
    if (maxReleaseConstraintError > 1.0e-7f)
    {
        std::cerr << "DSP did not clamp Release to Attack when the requested Release was shorter.\n";
        return 20;
    }

    const auto oversampledPlain = renderIdentity (0.0, true);
    const auto oversampledCompensated = renderIdentity (1.0, true);
    auto averagePlain = 0.0;
    auto averageCompensated = 0.0;
    for (size_t i = oversampledPlain.size() - 1024; i < oversampledPlain.size(); ++i)
    {
        averagePlain += oversampledPlain[i];
        averageCompensated += oversampledCompensated[i];
    }
    averagePlain /= 1024.0;
    averageCompensated /= 1024.0;
    if (! std::isfinite (averageCompensated)
        || ! close (averagePlain, averageCompensated, 2.0e-3))
    {
        std::cerr << "Oversampled gain reciprocal was not aligned: "
                  << averagePlain << " versus " << averageCompensated << '\n';
        return 8;
    }
    if (! offsetSilenceRemainsFinite())
    {
        std::cerr << "A nonzero transfer-curve offset became non-finite at silence.\n";
        return 11;
    }

    const auto expectedRmsOutput = 0.15;
    for (const auto mode : { std::pair { false, false }, std::pair { true, false },
                             std::pair { false, true }, std::pair { true, true } })
    {
        const auto output = renderWithRmsGain (mode.first, mode.second);
        if (! close (output, expectedRmsOutput, 2.0e-5))
        {
            std::cerr << "RMS level compensation was not applied once with TC mode "
                      << mode.first << ", " << mode.second << ": " << output << '\n';
            return 18;
        }
    }

    const auto lowGain = CompansionEnvelope {}.nextGain (
        std::numeric_limits<double>::quiet_NaN(), 1.0, attack, release);
    if (! std::isfinite (lowGain))
        return 9;

    std::cout << "32:1 compansion mapping, +60 dB limit, time constants, and reciprocal alignment passed.\n";
    return 0;
}
