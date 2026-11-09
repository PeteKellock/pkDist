#pragma once

#include "TransferCurve.h"
#include "Compansion.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>

struct PkDistDspTargets
{
    TransferCurveParameters curve;
    PreparedTransferCurve preparedCurve;
    CompansionParameters compansion;
    float amount = 0.0f;
    float normalizationGain = 1.0f;
    float dcMix = 0.0f;
    bool oversamplingEnabled = false;
};

class PkDistDspKernel final
{
public:
    void prepare (double sampleRate, int maximumBlockSize, int maximumChannels,
                  const PkDistDspTargets& initialTargets);

    void process (juce::AudioBuffer<float>& buffer, int inputChannels,
                  const PkDistDspTargets& targets) noexcept;

    int getLatencySamples() const noexcept { return fixedLatencySamples; }
    float getNormalizationGainTarget() const noexcept
    {
        return smoothedNormalizationGain.getTargetValue();
    }

private:
    static std::array<float, 15> getCurveValues (const TransferCurveParameters& parameters);
    void updatePreparedTarget (const PreparedTransferCurve& snapshot) noexcept;
    void beginPreparedTransition (const PreparedTransferCurve& snapshot) noexcept;

    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 15> smoothedCurveParameters;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 15> oversampledCurveSmoothers;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedNormalizationGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDcMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> oversamplingMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> curveTransitionMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> oversampledCurveTransitionMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevelIndependence;
    PreparedTransferCurve currentPreparedCurve;
    PreparedTransferCurve transitionFromCurve;
    PreparedTransferCurve transitionToCurve;
    PreparedTransferCurve pendingPreparedCurve;
    bool hasPreparedCurve = false;
    bool transitioningCurve = false;
    bool hasPendingPreparedCurve = false;

    juce::dsp::Oversampling<float> oversampler { 2, 2,
        juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true };
    juce::AudioBuffer<float> oversampledWetBuffer;
    std::array<juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>, 4> alignmentDelays;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> gainAlignmentDelay;
    juce::AudioBuffer<float> preCompandedBuffer;
    juce::AudioBuffer<float> compansionGainBuffers;
    CompansionEnvelope compansionEnvelope;
    std::array<float, 2> previousDcInput {};
    std::array<float, 2> previousDcOutput {};
    float dcFilterCoefficient = 0.0f;
    double processingSampleRate = 44100.0;
    int fixedLatencySamples = 0;
    int preparedBlockSize = 1;
    int preparedChannels = 2;
};

// Deterministic off-thread reference render used by static RMS compensation.
// The reference itself runs with unity compensation to avoid recursive gain.
double calculateCompleteWetRmsGain (const PreparedTransferCurve& preparedCurve,
                                    const CompansionParameters& compansion,
                                    double sampleRate, bool oversamplingEnabled,
                                    float dcMix);
