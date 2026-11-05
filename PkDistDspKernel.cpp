#include "PkDistDspKernel.h"

std::array<float, 15> PkDistDspKernel::getCurveValues (const TransferCurveParameters& p)
{
    return { static_cast<float> (p.a1), static_cast<float> (p.a2),
             static_cast<float> (p.a3),
             static_cast<float> (p.a4), static_cast<float> (p.a5),
             static_cast<float> (p.depth), static_cast<float> (p.frequency),
             static_cast<float> (p.phaseDegrees), static_cast<float> (p.clippingAmount),
             static_cast<float> (p.threshold), static_cast<float> (p.singleCurve),
             static_cast<float> (p.splitCurve), static_cast<float> (p.upperHalfReversal),
             static_cast<float> (p.lowerHalfReversal), static_cast<float> (p.expLogMix) };
}

void PkDistDspKernel::prepare (double sampleRate, int maximumBlockSize, int maximumChannels,
                               const PkDistDspTargets& initialTargets)
{
    constexpr auto curveSmoothingSeconds = 0.02;
    const auto initialCurveValues = getCurveValues (initialTargets.curve);
    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        smoothedCurveParameters[i].reset (sampleRate, curveSmoothingSeconds);
        smoothedCurveParameters[i].setCurrentAndTargetValue (initialCurveValues[i]);
        oversampledCurveSmoothers[i].reset (sampleRate * 4.0, curveSmoothingSeconds);
        oversampledCurveSmoothers[i].setCurrentAndTargetValue (initialCurveValues[i]);
    }

    smoothedAmount.reset (sampleRate, curveSmoothingSeconds);
    smoothedAmount.setCurrentAndTargetValue (initialTargets.amount);
    smoothedNormalizationGain.reset (sampleRate, curveSmoothingSeconds);
    smoothedNormalizationGain.setCurrentAndTargetValue (1.0f);
    smoothedDcMix.reset (sampleRate, curveSmoothingSeconds);
    smoothedDcMix.setCurrentAndTargetValue (initialTargets.dcMix);
    oversamplingMix.reset (sampleRate, 0.015);
    oversamplingMix.setCurrentAndTargetValue (initialTargets.oversamplingEnabled ? 1.0f : 0.0f);

    preparedBlockSize = juce::jmax (1, maximumBlockSize);
    preparedChannels = juce::jlimit (1, 2, maximumChannels);
    oversampler.initProcessing (static_cast<size_t> (preparedBlockSize));
    fixedLatencySamples = juce::roundToInt (oversampler.getLatencyInSamples());
    oversampledWetBuffer.setSize (2, preparedBlockSize, false, false, true);

    const juce::dsp::ProcessSpec delaySpec {
        sampleRate, static_cast<uint32_t> (preparedBlockSize), 1u
    };
    for (auto& delay : alignmentDelays)
    {
        delay.setMaximumDelayInSamples (juce::jmax (1, fixedLatencySamples));
        delay.prepare (delaySpec);
        delay.setDelay (static_cast<float> (fixedLatencySamples));
        delay.reset();
    }

    oversampler.reset();
    previousDcInput.fill (0.0f);
    previousDcOutput.fill (0.0f);
    const auto safeSampleRate = juce::jmax (1.0, sampleRate);
    dcFilterCoefficient = static_cast<float> (
        std::exp (-2.0 * std::acos (-1.0) * 5.0 / safeSampleRate));
}

void PkDistDspKernel::process (juce::AudioBuffer<float>& buffer, int inputChannels,
                               const PkDistDspTargets& targets) noexcept
{
    jassert (inputChannels >= 0 && inputChannels <= preparedChannels);
    jassert (buffer.getNumSamples() >= 0);

    const auto curveTargets = getCurveValues (targets.curve);
    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        smoothedCurveParameters[i].setTargetValue (curveTargets[i]);
        oversampledCurveSmoothers[i].setTargetValue (curveTargets[i]);
    }

    smoothedAmount.setTargetValue (targets.amount);
    smoothedDcMix.setTargetValue (targets.dcMix);
    oversamplingMix.setTargetValue (targets.oversamplingEnabled ? 1.0f : 0.0f);
    smoothedNormalizationGain.setTargetValue (targets.normalizationGain);

    const auto numSamples = buffer.getNumSamples();
    const auto oversamplingActive = targets.oversamplingEnabled
                                 || oversamplingMix.getCurrentValue() > 0.0f;
    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += preparedBlockSize)
    {
        const auto chunkSize = juce::jmin (preparedBlockSize, numSamples - chunkStart);
        auto oversampledBlock = juce::dsp::AudioBlock<float> (oversampledWetBuffer)
                                    .getSubBlock (0, static_cast<size_t> (chunkSize));
        if (oversamplingActive)
        {
            auto inputBlock = juce::dsp::AudioBlock<const float> (buffer)
                                  .getSubBlock (static_cast<size_t> (chunkStart),
                                                static_cast<size_t> (chunkSize));
            auto highRateBlock = oversampler.processSamplesUp (inputBlock);
            for (size_t sample = 0; sample < highRateBlock.getNumSamples(); ++sample)
            {
                TransferCurveParameters highRateParameters;
                highRateParameters.a1 = oversampledCurveSmoothers[0].getNextValue();
                highRateParameters.a2 = oversampledCurveSmoothers[1].getNextValue();
                highRateParameters.a3 = oversampledCurveSmoothers[2].getNextValue();
                highRateParameters.a4 = oversampledCurveSmoothers[3].getNextValue();
                highRateParameters.a5 = oversampledCurveSmoothers[4].getNextValue();
                highRateParameters.depth = oversampledCurveSmoothers[5].getNextValue();
                highRateParameters.frequency = oversampledCurveSmoothers[6].getNextValue();
                highRateParameters.phaseDegrees = oversampledCurveSmoothers[7].getNextValue();
                highRateParameters.clippingAmount = oversampledCurveSmoothers[8].getNextValue();
                highRateParameters.threshold = oversampledCurveSmoothers[9].getNextValue();
                highRateParameters.singleCurve = oversampledCurveSmoothers[10].getNextValue();
                highRateParameters.splitCurve = oversampledCurveSmoothers[11].getNextValue();
                highRateParameters.upperHalfReversal = oversampledCurveSmoothers[12].getNextValue();
                highRateParameters.lowerHalfReversal = oversampledCurveSmoothers[13].getNextValue();
                highRateParameters.expLogMix = oversampledCurveSmoothers[14].getNextValue();
                highRateParameters.linearMode = targets.curve.linearMode;
                highRateParameters.linearPosition = targets.curve.linearPosition;
                highRateParameters.linearDeviation = targets.curve.linearDeviation;
                highRateParameters.linearSegments = targets.curve.linearSegments;
                highRateParameters.linearMaxDeviation = targets.curve.linearMaxDeviation;
                highRateParameters.linearRandomFractions = targets.curve.linearRandomFractions;
                for (size_t channel = 0; channel < highRateBlock.getNumChannels(); ++channel)
                {
                    auto* samples = highRateBlock.getChannelPointer (channel);
                    samples[sample] = static_cast<float> (
                        evaluateTransferCurve (samples[sample], highRateParameters));
                }
            }
            oversampler.processSamplesDown (oversampledBlock);
        }
        else
        {
            for (int sample = 0; sample < chunkSize * 4; ++sample)
                for (auto& smoother : oversampledCurveSmoothers)
                    smoother.getNextValue();
        }

        std::array<float*, 2> channelData {};
        for (auto channel = 0; channel < inputChannels; ++channel)
            channelData[static_cast<size_t> (channel)] = buffer.getWritePointer (channel) + chunkStart;

        for (auto sample = 0; sample < chunkSize; ++sample)
        {
            TransferCurveParameters current;
            current.a1 = smoothedCurveParameters[0].getNextValue();
            current.a2 = smoothedCurveParameters[1].getNextValue();
            current.a3 = smoothedCurveParameters[2].getNextValue();
            current.a4 = smoothedCurveParameters[3].getNextValue();
            current.a5 = smoothedCurveParameters[4].getNextValue();
            current.depth = smoothedCurveParameters[5].getNextValue();
            current.frequency = smoothedCurveParameters[6].getNextValue();
            current.phaseDegrees = smoothedCurveParameters[7].getNextValue();
            current.clippingAmount = smoothedCurveParameters[8].getNextValue();
            current.threshold = smoothedCurveParameters[9].getNextValue();
            current.singleCurve = smoothedCurveParameters[10].getNextValue();
            current.splitCurve = smoothedCurveParameters[11].getNextValue();
            current.upperHalfReversal = smoothedCurveParameters[12].getNextValue();
            current.lowerHalfReversal = smoothedCurveParameters[13].getNextValue();
            current.expLogMix = smoothedCurveParameters[14].getNextValue();
            current.linearMode = targets.curve.linearMode;
            current.linearPosition = targets.curve.linearPosition;
            current.linearDeviation = targets.curve.linearDeviation;
            current.linearSegments = targets.curve.linearSegments;
            current.linearMaxDeviation = targets.curve.linearMaxDeviation;
            current.linearRandomFractions = targets.curve.linearRandomFractions;
            const auto amount = smoothedAmount.getNextValue();
            const auto normalizationGain = smoothedNormalizationGain.getNextValue();
            const auto dcMix = smoothedDcMix.getNextValue();
            const auto modeMix = oversamplingMix.getNextValue();

            for (auto channel = 0; channel < inputChannels; ++channel)
            {
                const auto channelIndex = static_cast<size_t> (channel);
                auto& input = channelData[channelIndex][sample];
                const auto dry = input;
                const auto normalWet = static_cast<float> (evaluateTransferCurve (dry, current));
                auto& dryAlignment = alignmentDelays[channelIndex * 2];
                auto& wetAlignment = alignmentDelays[channelIndex * 2 + 1];
                dryAlignment.pushSample (0, dry);
                const auto alignedDry = dryAlignment.popSample (0);
                wetAlignment.pushSample (0, normalWet);
                const auto alignedNormalWet = wetAlignment.popSample (0);
                const auto oversampledWet = oversamplingActive
                    ? oversampledBlock.getChannelPointer (static_cast<size_t> (channel))[sample]
                    : 0.0f;
                const auto curveOutput = alignedNormalWet + modeMix * (oversampledWet - alignedNormalWet);
                const auto normalized = curveOutput * normalizationGain;
                const auto blocked = normalized - previousDcInput[channelIndex]
                                   + dcFilterCoefficient * previousDcOutput[channelIndex];
                previousDcInput[channelIndex] = normalized;
                previousDcOutput[channelIndex] = blocked;
                const auto processed = normalized + dcMix * (blocked - normalized);
                input = alignedDry + amount * (processed - alignedDry);
            }
        }
    }

    if (! targets.oversamplingEnabled && oversamplingMix.getCurrentValue() <= 0.0f
        && oversamplingActive)
        oversampler.reset();
}
