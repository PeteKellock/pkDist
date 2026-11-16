#pragma once

// ======================================================================================================
// PkDistDspKernel.h defines the sample-processing engine called by
// PkDistAudioProcessor::processBlock(). The processor supplies current
// parameters; this class owns smoothing, filters, oversampling, transitions, and
// channel/sample-rate-dependent state.
// ======================================================================================================

#include "TransferCurve.h"
#include "Compansion.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <cstdint>

// ======================================================================================================
// PkDistDspTargets is one block's control snapshot from the processor. Curve
// fields use native DSP units; Amount/DC are 0..1, and compansion times are ms.
// ======================================================================================================
struct PkDistDspTargets
{
    TransferCurveParameters curve;
    PreparedTransferCurve preparedCurve;
    CompansionParameters compansion;
    float amount = 0.0f;
    float normalizationGain = 1.0f;
    float dcMix = 0.0f;
    bool oversamplingEnabled = false;
    // Nonzero request IDs identify user actions that must mute at the final
    // output before installing a complete, worker-prepared state.
    uint64_t finalOutputTransitionSequence = 0;
    bool finalOutputTransitionReady = false;
};

// ======================================================================================================
// PkDistDspKernel prepares resources outside audio and processes each host block
// without allocation or locks. Private filter/smoothing state persists across
// blocks so transitions remain continuous.
// ======================================================================================================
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
    // Audio-thread/test diagnostic for the post-blend transition gate.
    float getFinalOutputTransitionGain() const noexcept
    {
        return smoothedFinalOutputGain.getCurrentValue();
    }

private:
    // ======================================================================================================
    // FilterBank stores up to four second-order sections per channel. configure()
    // designs them for the requested cutoff, slope, and processing sample rate.
    // ======================================================================================================
    struct BiquadCoefficients
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    };
    struct FilterBank
    {
        std::array<BiquadCoefficients, 4> coefficients {};
        std::array<std::array<float, 2>, 4> state1 {};
        std::array<std::array<float, 2>, 4> state2 {};
        int sectionCount = 0;
        double cutoffHz = 0.0;
        int slopeDbPerOctave = 0;
        double sampleRate = 0.0;
        void configure (double cutoff, int slope, double rate) noexcept;
        void reset() noexcept;
        float process (float input, size_t channel) noexcept;
    };

    static std::array<float, 17> getCurveValues (const TransferCurveParameters& parameters);
    static float evaluateChainSample (float input, const PreparedTransferCurve& prepared,
                                      FilterBank& filter, size_t channel,
                                      bool useSmoothedCurve, const TransferCurveParameters* smoothed,
                                      double sampleRate) noexcept;
    void updatePreparedTarget (const PreparedTransferCurve& snapshot,
                               float normalizationGain) noexcept;
    void beginPreparedTransition (const PreparedTransferCurve& snapshot,
                                 float normalizationGain) noexcept;

    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 17> smoothedCurveParameters;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 17> oversampledCurveSmoothers;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedNormalizationGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDcMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> oversamplingMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> curveTransitionMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevelIndependence;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedFinalOutputGain;
    PkDistDspTargets lastStableTargets;
    uint64_t activeFinalOutputTransitionSequence = 0;
    bool finalOutputTransitionActive = false;
    bool finalOutputTransitionStateInstalled = false;
    bool hasLastStableTargets = false;
    PreparedTransferCurve currentPreparedCurve;
    PreparedTransferCurve transitionFromCurve;
    PreparedTransferCurve transitionToCurve;
    PreparedTransferCurve pendingPreparedCurve;
    float transitionFromNormalizationGain = 1.0f;
    float transitionToNormalizationGain = 1.0f;
    float pendingNormalizationGain = 1.0f;
    bool hasPreparedCurve = false;
    bool transitioningCurve = false;
    bool hasPendingPreparedCurve = false;

    juce::dsp::Oversampling<float> oversampler { 2, 2,
        juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true };
    juce::dsp::Oversampling<float> transitionOversampler { 2, 2,
        juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true };
    juce::AudioBuffer<float> oversampledWetBuffer;
    juce::AudioBuffer<float> oversampledTransitionWetBuffer;
    std::array<juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>, 4> alignmentDelays;
    std::array<juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>, 2>
        transitionWetAlignmentDelays;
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
    std::array<FilterBank, 2> normalFilterBanks;
    std::array<FilterBank, 2> oversampledFilterBanks;
    size_t activeFilterBank = 0;
    bool transitionWetAlignmentActive = false;
};

// ======================================================================================================
// calculateCompleteWetRmsGain() renders a deterministic reference off the audio
// thread. It returns the gain applied to live wet output; the reference uses
// unity compensation so normalization does not recursively measure itself.
// ======================================================================================================
double calculateCompleteWetRmsGain (const PreparedTransferCurve& preparedCurve,
                                    const CompansionParameters& compansion,
                                    double sampleRate, bool oversamplingEnabled,
                                    float dcMix, double* requestedGainDb = nullptr);
