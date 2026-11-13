#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <chrono>
#include <cstring>

namespace
{
constexpr std::array<const char*, 19> curveParameterIDs
    { "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase", "clipAmount",
      "threshold", "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal",
      "expLogMix", "filterCutoffHz", "filterSlope", "sinusoidDepthScaling",
      "sinusoidFreqScaling" };
constexpr std::array<const char*, 4> linearParameterIDs
    { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" };
constexpr size_t preparedMailboxSize = 63;

bool sameCurveParameters (const TransferCurveParameters& a, const TransferCurveParameters& b)
{
    const auto sameFloat = [] (double left, double right)
    {
        return std::memcmp (&left, &right, sizeof (double)) == 0;
    };

    return sameFloat (a.a1, b.a1) && sameFloat (a.a2, b.a2) && sameFloat (a.a3, b.a3)
        && sameFloat (a.a4, b.a4) && sameFloat (a.a5, b.a5)
        && sameFloat (a.depth, b.depth) && sameFloat (a.frequency, b.frequency)
        && sameFloat (a.phaseDegrees, b.phaseDegrees)
        && sameFloat (a.sinusoidDepthScaling, b.sinusoidDepthScaling)
        && sameFloat (a.sinusoidFrequencyScaling, b.sinusoidFrequencyScaling)
        && sameFloat (a.clippingAmount, b.clippingAmount)
        && sameFloat (a.threshold, b.threshold)
        && sameFloat (a.singleCurve, b.singleCurve)
        && sameFloat (a.splitCurve, b.splitCurve)
        && sameFloat (a.upperHalfReversal, b.upperHalfReversal)
        && sameFloat (a.lowerHalfReversal, b.lowerHalfReversal)
        && sameFloat (a.expLogMix, b.expLogMix)
        && sameFloat (a.filterCutoffHz, b.filterCutoffHz)
        && a.filterSlopeDbPerOctave == b.filterSlopeDbPerOctave
        && a.linearMode == b.linearMode
        && sameFloat (a.linearPosition, b.linearPosition)
        && sameFloat (a.linearDeviation, b.linearDeviation)
        && a.linearSegments == b.linearSegments
        && sameFloat (a.linearMaxDeviation, b.linearMaxDeviation)
        && a.linearRandomFractions == b.linearRandomFractions
        && a.rmsNormalize == b.rmsNormalize
        && a.normalizeTC == b.normalizeTC
        && a.normalizeEveryStage == b.normalizeEveryStage
        && a.stageOrder == b.stageOrder
        && a.activeStages == b.activeStages;
}

std::array<float, 30> getCurveValues (const TransferCurveParameters& p)
{
    std::array<float, 30> values { static_cast<float> (p.a1), static_cast<float> (p.a2),
             static_cast<float> (p.a3),
             static_cast<float> (p.a4), static_cast<float> (p.a5),
             static_cast<float> (p.depth), static_cast<float> (p.frequency),
             static_cast<float> (p.phaseDegrees), static_cast<float> (p.clippingAmount),
             static_cast<float> (p.threshold), static_cast<float> (p.singleCurve),
             static_cast<float> (p.splitCurve), static_cast<float> (p.upperHalfReversal),
             static_cast<float> (p.lowerHalfReversal), static_cast<float> (p.expLogMix),
             static_cast<float> (p.linearPosition), static_cast<float> (p.linearDeviation),
             static_cast<float> (p.linearSegments), static_cast<float> (p.linearMaxDeviation),
             0.0f, 0.0f };
    values[26] = static_cast<float> (p.filterCutoffHz);
    values[27] = static_cast<float> (p.filterSlopeDbPerOctave);
    values[28] = static_cast<float> (p.sinusoidDepthScaling);
    values[29] = static_cast<float> (p.sinusoidFrequencyScaling);
    for (size_t i = 0; i < p.linearRandomFractions.size(); ++i)
        values[19 + i] = static_cast<float> (p.linearRandomFractions[i]);
    return values;
}

uint64_t packDouble (double value) noexcept
{
    uint64_t bits = 0;
    std::memcpy (&bits, &value, sizeof (bits));
    return bits;
}

double unpackDouble (uint64_t bits) noexcept
{
    double value = 0.0;
    std::memcpy (&value, &bits, sizeof (value));
    return value;
}

}

PkDistAudioProcessor::PkDistAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("pkDist RMS normalization"),
      parameters (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = parameters.getRawParameterValue ("amount");
    bypassParameter = parameters.getRawParameterValue ("byps");
    rmsNormalizeParameter = parameters.getRawParameterValue ("rmsNormalize");
    removeDcParameter = parameters.getRawParameterValue ("removeDc");
    oversamplingParameter = parameters.getRawParameterValue ("oversampling4x");
    normalizeTCParameter = parameters.getRawParameterValue ("normalizeTC");
    normalizeEveryStageParameter = parameters.getRawParameterValue ("normalizeEveryStage");
    levelIndependenceParameter = parameters.getRawParameterValue ("levelIndependence");
    compansionAttackParameter = parameters.getRawParameterValue ("compansionAttackMs");
    compansionReleaseParameter = parameters.getRawParameterValue ("compansionReleaseMs");

    for (size_t i = 0; i < curveParameterIDs.size(); ++i)
        curveParameters[i] = parameters.getRawParameterValue (curveParameterIDs[i]);

    for (size_t i = 0; i < linearParameterIDs.size(); ++i)
    {
        linearParameters[i] = parameters.getRawParameterValue (linearParameterIDs[i]);
        parameters.addParameterListener (linearParameterIDs[i], this);
    }
    parameters.addParameterListener ("compansionAttackMs", this);
    parameters.addParameterListener ("compansionReleaseMs", this);
    for (auto& fraction : randomFractions)
        fraction.store (2.0f * randomGenerator.nextFloat() - 1.0f, std::memory_order_relaxed);

    auto initialSnapshot = prepareTransferCurve (getTransferCurveParameters());
    publishPreparedSnapshot (initialSnapshot);

    startThread();
}

PkDistAudioProcessor::~PkDistAudioProcessor()
{
    for (const auto* parameterID : linearParameterIDs)
        parameters.removeParameterListener (parameterID, this);
    parameters.removeParameterListener ("compansionAttackMs", this);
    parameters.removeParameterListener ("compansionReleaseMs", this);
    stopThread (-1);
}

juce::AudioProcessorValueTreeState::ParameterLayout PkDistAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "amount", 1 }, "Dry/Wet",
        juce::NormalisableRange<float> { 0.0f, 1.0f }, 0.0f));

    const auto addFloat = [&layout] (const char* id, const char* name, float minimum,
                                     float maximum, float step, float initial)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float> { minimum, maximum, step }, initial));
    };
    const auto frequencyRange = juce::NormalisableRange<float> (
        0.1f, 100.0f,
        [] (float start, float end, float proportion)
        {
            return start * std::pow (end / start, proportion);
        },
        [] (float start, float end, float value)
        {
            value = juce::jlimit (start, end, value);
            return std::log (value / start) / std::log (end / start);
        });
    const auto attackRange = juce::NormalisableRange<float> (
        static_cast<float> (compansionMinimumTimeMilliseconds),
        static_cast<float> (compansionMaximumTimeMilliseconds),
        [] (float start, float end, float proportion)
        {
            return start * std::pow (end / start, proportion);
        },
        [] (float start, float end, float value)
        {
            value = juce::jlimit (start, end, value);
            return std::log (value / start) / std::log (end / start);
        });
    const auto releaseRange = juce::NormalisableRange<float> (
        static_cast<float> (compansionMinimumTimeMilliseconds),
        static_cast<float> (compansionMaximumTimeMilliseconds),
        [] (float start, float end, float proportion)
        {
            return start * std::pow (end / start, proportion);
        },
        [] (float start, float end, float value)
        {
            value = juce::jlimit (start, end, value);
            return std::log (value / start) / std::log (end / start);
        });

    addFloat ("a2", "a2", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a3", "a3", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a4", "a4", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a5", "a5", -1.0f, 1.0f, 0.01f, 0.0f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "depth", 1 }, "Depth D",
        juce::NormalisableRange<float> { 0.0f, 1.0f, 0.0f, 0.5f }, 0.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "frequency", 1 }, "Frequency F", frequencyRange, 0.1f));
    addFloat ("phase", "Phase (degrees)", 0.0f, 180.0f, 1.0f, 0.0f);
    addFloat ("clipAmount", "Clipping amount C", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("threshold", "Clip threshold R", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a1", "a1", -1.0f, 1.0f, 0.01f, 1.0f);
    addFloat ("singleCurve", "Single Curve", -20.0f, 20.0f, 0.05f, 0.0f);
    addFloat ("splitCurve", "Split Curve", -20.0f, 20.0f, 0.05f, 0.0f);
    addFloat ("upperHalfReversal", "Upper Half Reversal", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("lowerHalfReversal", "Lower Half Reversal", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("expLogMix", "Exponential/Log", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("linearPosition", "Position", 0.001f, 0.999f, 0.001f, 0.5f);
    addFloat ("linearDeviation", "Deviation", -1.0f, 1.0f, 0.001f, 0.0f);
    addFloat ("linearSegments", "# of Segments", 3.0f, 8.0f, 1.0f, 3.0f);
    addFloat ("linearMaxDeviation", "Max Deviation", 0.0f, 1.0f, 0.001f, 0.0f);
    addFloat ("levelIndependence", "Level Independence", 0.0f, 1.0f, 0.0f, 0.0f);
    const auto filterCutoffRange = juce::NormalisableRange<float> (
        20.0f, 20000.0f,
        [] (float start, float end, float proportion)
        {
            return start * std::pow (end / start, proportion);
        },
        [] (float start, float end, float value)
        {
            return std::log (juce::jlimit (start, end, value) / start)
                 / std::log (end / start);
        });
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "filterCutoffHz", 1 }, "Filter Cutoff", filterCutoffRange,
        20000.0f));
    addFloat ("filterSlope", "Filter Slope", 6.0f, 48.0f, 6.0f, 6.0f);
    addFloat ("sinusoidDepthScaling", "Sinusoid Depth Scaling", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("sinusoidFreqScaling", "Sinusoid Frequency Scaling", -1.0f, 1.0f, 0.01f, 0.0f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compansionAttackMs", 1 }, "Compansion Attack", attackRange, 5.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compansionReleaseMs", 1 }, "Compansion Release", releaseRange,
        150.0f));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "rmsNormalize", 1 }, "RMS Level Compensation", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "removeDc", 1 }, "Remove DC Offset", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "oversampling4x", 1 }, "Oversampling 4×", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "normalizeTC", 1 }, "Normalize TC", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "normalizeEveryStage", 1 }, "Normalize Every Stage", false));
    // Keep this last to retain the existing host parameter ordering, where the
    // VST3 wrapper previously appended its generated Bypass parameter.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "byps", 1 }, "Bypass", false));
    return layout;
}

void PkDistAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    hostSampleRate = sampleRate;
    rmsReferenceSampleRate.store (sampleRate, std::memory_order_release);
    PkDistDspTargets initialTargets;
    initialTargets.curve = getTransferCurveParameters();
    initialTargets.preparedCurve = getPreparedTransferCurve();
    initialTargets.compansion.levelIndependence = levelIndependenceParameter->load();
    initialTargets.compansion.attackMilliseconds = compansionAttackParameter->load();
    initialTargets.compansion.releaseMilliseconds = compansionReleaseParameter->load();
    initialTargets.amount = amountParameter->load();
    initialTargets.dcMix = removeDcParameter->load();
    initialTargets.oversamplingEnabled = oversamplingParameter->load() >= 0.5f;
    dspKernel.prepare (sampleRate, samplesPerBlock, getTotalNumInputChannels(), initialTargets);
    setLatencySamples (dspKernel.getLatencySamples());

    smoothedDspLoadPercent = 0.0f;
    dspLoadPercent.store (0.0f, std::memory_order_relaxed);
}

void PkDistAudioProcessor::releaseResources()
{
}

bool PkDistAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto outputChannels = layouts.getMainOutputChannelSet();
    return (outputChannels == juce::AudioChannelSet::mono()
            || outputChannels == juce::AudioChannelSet::stereo())
        && outputChannels == layouts.getMainInputChannelSet();
}

juce::AudioProcessorParameter* PkDistAudioProcessor::getBypassParameter() const
{
    return parameters.getParameter ("byps");
}

void PkDistAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages)
{
    const auto processingStart = std::chrono::steady_clock::now();
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    if (bypassParameter->load (std::memory_order_relaxed) >= 0.5f)
        return;

    const auto rawSnapshot = getTransferCurveParameters();
    const auto preparedSnapshot = getPreparedTransferCurve();
    const auto submittedSequence = lastSubmittedSequence.load (std::memory_order_acquire);
    const auto resultSequence = computedNormalizationSequence.load (std::memory_order_acquire);
    const auto preparedMatchesRequest = preparedSnapshot.generation == submittedSequence
        && (! rawSnapshot.rmsNormalize || resultSequence == submittedSequence);
    const auto batchActive = randomizationBatchActive.load (std::memory_order_acquire);
    const auto pendingRandomization = randomizationUpdatePending.load (std::memory_order_acquire);
    const auto holdRandomizedCurve = batchActive || (pendingRandomization
        && (! preparedMatchesRequest
            || ! sameCurveParameters (rawSnapshot, preparedSnapshot.parameters)));

    if (pendingRandomization && ! batchActive && preparedMatchesRequest
        && sameCurveParameters (rawSnapshot, preparedSnapshot.parameters))
        randomizationUpdatePending.store (false, std::memory_order_release);
    const auto& processingSnapshot = holdRandomizedCurve
        ? preparedSnapshot.parameters : rawSnapshot;

    auto normalizationTarget = 1.0f;
    if (processingSnapshot.rmsNormalize)
    {
        if (! holdRandomizedCurve && resultSequence != 0
            && resultSequence == submittedSequence
            && preparedSnapshot.generation == submittedSequence)
            normalizationTarget = computedNormalizationGain.load (std::memory_order_relaxed);
        else
            normalizationTarget = dspKernel.getNormalizationGainTarget();
    }

    PkDistDspTargets targets;
    targets.curve = processingSnapshot;
    targets.preparedCurve = preparedSnapshot;
    targets.preparedCurve.parameters.filterCutoffHz = processingSnapshot.filterCutoffHz;
    targets.preparedCurve.parameters.filterSlopeDbPerOctave
        = processingSnapshot.filterSlopeDbPerOctave;
    targets.compansion.levelIndependence = levelIndependenceParameter->load (
        std::memory_order_relaxed);
    targets.compansion.attackMilliseconds = compansionAttackParameter->load (
        std::memory_order_relaxed);
    targets.compansion.releaseMilliseconds = compansionReleaseParameter->load (
        std::memory_order_relaxed);
    targets.amount = amountParameter->load (std::memory_order_relaxed);
    targets.normalizationGain = normalizationTarget;
    targets.dcMix = removeDcParameter->load (std::memory_order_relaxed);
    targets.oversamplingEnabled = oversamplingParameter->load (std::memory_order_relaxed) >= 0.5f;

    const auto numSamples = buffer.getNumSamples();
    dspKernel.process (buffer, getTotalNumInputChannels(), targets);

    for (auto channel = getTotalNumInputChannels();
         channel < getTotalNumOutputChannels();
         ++channel)
        buffer.clear (channel, 0, buffer.getNumSamples());

    const auto elapsedSeconds = std::chrono::duration<double> (
        std::chrono::steady_clock::now() - processingStart).count();
    if (numSamples > 0)
    {
        const auto blockSeconds = static_cast<double> (numSamples) / juce::jmax (1.0, hostSampleRate);
        const auto measuredPercent = static_cast<float> (100.0 * elapsedSeconds / blockSeconds);
        const auto smoothing = 1.0f - std::exp (static_cast<float> (-blockSeconds / 0.25));
        smoothedDspLoadPercent += smoothing * (measuredPercent - smoothedDspLoadPercent);
        dspLoadPercent.store (smoothedDspLoadPercent, std::memory_order_relaxed);
    }
}

TransferCurveParameters PkDistAudioProcessor::getTransferCurveParameters() const
{
    TransferCurveParameters p;
    p.a1 = curveParameters[0]->load (std::memory_order_relaxed);
    p.a2 = curveParameters[1]->load (std::memory_order_relaxed);
    p.a3 = curveParameters[2]->load (std::memory_order_relaxed);
    p.a4 = curveParameters[3]->load (std::memory_order_relaxed);
    p.a5 = curveParameters[4]->load (std::memory_order_relaxed);
    p.depth = curveParameters[5]->load (std::memory_order_relaxed);
    p.frequency = curveParameters[6]->load (std::memory_order_relaxed);
    p.phaseDegrees = curveParameters[7]->load (std::memory_order_relaxed);
    p.clippingAmount = curveParameters[8]->load (std::memory_order_relaxed);
    p.threshold = curveParameters[9]->load (std::memory_order_relaxed);
    p.singleCurve = curveParameters[10]->load (std::memory_order_relaxed);
    p.splitCurve = curveParameters[11]->load (std::memory_order_relaxed);
    p.upperHalfReversal = curveParameters[12]->load (std::memory_order_relaxed);
    p.lowerHalfReversal = curveParameters[13]->load (std::memory_order_relaxed);
    p.expLogMix = curveParameters[14]->load (std::memory_order_relaxed);
    p.filterCutoffHz = curveParameters[15]->load (std::memory_order_relaxed);
    p.filterSlopeDbPerOctave = juce::roundToInt (
        curveParameters[16]->load (std::memory_order_relaxed));
    const auto depthScaling = curveParameters[17]->load (std::memory_order_relaxed);
    const auto frequencyScaling = curveParameters[18]->load (std::memory_order_relaxed);
    p.sinusoidDepthScaling = std::abs (depthScaling) < 1.0e-6f ? 0.0 : depthScaling;
    p.sinusoidFrequencyScaling = std::abs (frequencyScaling) < 1.0e-6f
        ? 0.0 : frequencyScaling;
    p.linearMode = linearRandomMode.load (std::memory_order_acquire)
        ? LinearCurveMode::random : LinearCurveMode::twoSegment;
    p.linearPosition = linearParameters[0]->load (std::memory_order_relaxed);
    p.linearDeviation = linearParameters[1]->load (std::memory_order_relaxed);
    p.linearSegments = juce::roundToInt (linearParameters[2]->load (std::memory_order_relaxed));
    p.linearMaxDeviation = linearParameters[3]->load (std::memory_order_relaxed);
    std::array<float, 7> fractions {};
    readRandomFractions (fractions);
    for (size_t i = 0; i < fractions.size(); ++i)
        p.linearRandomFractions[i] = fractions[i];
    p.rmsNormalize = rmsNormalizeParameter->load (std::memory_order_relaxed) >= 0.5f;
    p.normalizeTC = normalizeTCParameter->load (std::memory_order_relaxed) >= 0.5f;
    p.normalizeEveryStage = normalizeEveryStageParameter->load (std::memory_order_relaxed) >= 0.5f;
    p.stageOrder = getTransferCurveStageOrder();
    p.activeStages = getActiveStages();
    return p;
}

TransferCurveStageOrder PkDistAudioProcessor::getTransferCurveStageOrder() const noexcept
{
    return decodeTransferCurveStageOrder (stageOrderPacked.load (std::memory_order_acquire));
}

bool PkDistAudioProcessor::setTransferCurveStageOrder (
    const TransferCurveStageOrder& order) noexcept
{
    if (! isValidTransferCurveStageOrder (order))
        return false;
    stageOrderPacked.store (encodeTransferCurveStageOrder (order), std::memory_order_release);
    return true;
}

std::array<bool, 6> PkDistAudioProcessor::getActiveStages() const noexcept
{
    const auto mask = activeStagesMask.load (std::memory_order_acquire);
    auto active = std::array<bool, 6> {};
    for (size_t i = 0; i < active.size(); ++i)
        active[i] = (mask & (1u << i)) != 0;
    return active;
}

bool PkDistAudioProcessor::setActiveStage (size_t stageIndex, bool active) noexcept
{
    if (stageIndex >= 6)
        return false;
    const auto bit = static_cast<uint32_t> (1u << stageIndex);
    auto previous = activeStagesMask.load (std::memory_order_relaxed);
    auto desired = previous;
    do
    {
        desired = active ? (previous | bit) : (previous & ~bit);
    }
    while (! activeStagesMask.compare_exchange_weak (previous, desired,
               std::memory_order_release, std::memory_order_relaxed));
    return true;
}

PreparedTransferCurve PkDistAudioProcessor::getPreparedTransferCurve() const noexcept
{
    PreparedTransferCurve snapshot;
    readPreparedSnapshot (snapshot);
    return snapshot;
}

void PkDistAudioProcessor::setLinearCurveMode (LinearCurveMode mode) noexcept
{
    const auto random = mode == LinearCurveMode::random;
    linearRandomMode.store (random, std::memory_order_release);
    if (! random)
    {
        const auto request = randomRequestSequence.fetch_add (1, std::memory_order_acq_rel) + 1;
        randomRequestHandledSequence.store (request, std::memory_order_release);
    }
    else
    {
        if (! randomizationBatchActive.load (std::memory_order_acquire))
            randomRequestSequence.fetch_add (1, std::memory_order_acq_rel);
    }
}

void PkDistAudioProcessor::setLinearRandomFractions (
    const std::array<float, 7>& fractions) noexcept
{
    publishRandomFractions (fractions);
}

void PkDistAudioProcessor::beginRandomizationUpdate() noexcept
{
    randomizationUpdatePending.store (true, std::memory_order_release);
    randomizationBatchActive.store (true, std::memory_order_release);
}

void PkDistAudioProcessor::endRandomizationUpdate() noexcept
{
    randomizationBatchActive.store (false, std::memory_order_release);
}

void PkDistAudioProcessor::resetLinearRandomFractions() noexcept
{
    publishRandomFractions ({});
}

void PkDistAudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    if (parameterID == "compansionAttackMs" || parameterID == "compansionReleaseMs")
    {
        if (! restoringState.load (std::memory_order_acquire))
            enforceCompansionRelease (parameterID == "compansionAttackMs");
        return;
    }

    juce::ignoreUnused (newValue);
    if (restoringState.load (std::memory_order_acquire))
        return;

    if (randomizationBatchActive.load (std::memory_order_acquire))
    {
        if (parameterID == "linearSegments" || parameterID == "linearMaxDeviation")
            linearRandomMode.store (true, std::memory_order_release);
        return;
    }

    if (parameterID == "linearPosition" || parameterID == "linearDeviation")
    {
        setLinearCurveMode (LinearCurveMode::twoSegment);
        return;
    }

    if (parameterID == "linearSegments" || parameterID == "linearMaxDeviation")
    {
        linearRandomMode.store (true, std::memory_order_release);
        randomRequestSequence.fetch_add (1, std::memory_order_acq_rel);
    }
}

void PkDistAudioProcessor::enforceCompansionRelease (bool attackChanged)
{
    if (compansionParameterUpdateInProgress.test_and_set (std::memory_order_acquire))
        return;

    const auto attack = compansionAttackParameter->load (std::memory_order_relaxed);
    const auto release = compansionReleaseParameter->load (std::memory_order_relaxed);
    const auto correctedRelease = attackChanged ? attack : std::max (attack, release);
    if (std::memcmp (&correctedRelease, &release, sizeof (float)) != 0)
    {
        auto* releaseParameter = parameters.getParameter ("compansionReleaseMs");
        releaseParameter->setValueNotifyingHost (
            releaseParameter->convertTo0to1 (correctedRelease));
    }

    compansionParameterUpdateInProgress.clear (std::memory_order_release);
}

void PkDistAudioProcessor::publishRandomFractions (const std::array<float, 7>& fractions) noexcept
{
    auto sequence = randomFractionsSequence.load (std::memory_order_relaxed);
    for (;;)
    {
        if ((sequence & 1u) != 0)
        {
            sequence = randomFractionsSequence.load (std::memory_order_acquire);
            continue;
        }
        if (randomFractionsSequence.compare_exchange_weak (
                sequence, sequence + 1, std::memory_order_acquire, std::memory_order_relaxed))
            break;
    }

    for (size_t i = 0; i < fractions.size(); ++i)
        randomFractions[i].store (fractions[i], std::memory_order_relaxed);
    randomFractionsSequence.store (sequence + 2, std::memory_order_release);
}

bool PkDistAudioProcessor::readRandomFractions (std::array<float, 7>& fractions) const noexcept
{
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const auto before = randomFractionsSequence.load (std::memory_order_acquire);
        if ((before & 1u) != 0)
            continue;
        for (size_t i = 0; i < fractions.size(); ++i)
            fractions[i] = randomFractions[i].load (std::memory_order_relaxed);
        const auto after = randomFractionsSequence.load (std::memory_order_acquire);
        if (before == after)
            return true;
    }

    fractions.fill (0.0f);
    return false;
}

bool PkDistAudioProcessor::publishGeneratedRandomFractions (
    const std::array<float, 7>& fractions, uint64_t request) noexcept
{
    auto sequence = randomFractionsSequence.load (std::memory_order_relaxed);
    for (;;)
    {
        if ((sequence & 1u) != 0)
        {
            sequence = randomFractionsSequence.load (std::memory_order_acquire);
            continue;
        }
        if (randomFractionsSequence.compare_exchange_weak (
                sequence, sequence + 1, std::memory_order_acquire, std::memory_order_relaxed))
            break;
    }

    const auto requestIsCurrent = linearRandomMode.load (std::memory_order_acquire)
        && randomRequestSequence.load (std::memory_order_acquire) == request;
    if (requestIsCurrent)
        for (size_t i = 0; i < fractions.size(); ++i)
            randomFractions[i].store (fractions[i], std::memory_order_relaxed);

    randomFractionsSequence.store (sequence + 2, std::memory_order_release);
    return requestIsCurrent;
}

float PkDistAudioProcessor::getNormalizationGain() const noexcept
{
    return computedNormalizationGain.load (std::memory_order_acquire);
}

PkDistAudioProcessor::RmsReferenceSettings
PkDistAudioProcessor::getRmsReferenceSettings() const noexcept
{
    RmsReferenceSettings settings;
    settings.compansion.levelIndependence = levelIndependenceParameter->load (
        std::memory_order_relaxed);
    settings.compansion.attackMilliseconds = compansionAttackParameter->load (
        std::memory_order_relaxed);
    settings.compansion.releaseMilliseconds = compansionReleaseParameter->load (
        std::memory_order_relaxed);
    settings.dcMix = removeDcParameter->load (std::memory_order_relaxed);
    settings.oversamplingEnabled = oversamplingParameter->load (std::memory_order_relaxed) >= 0.5f;
    settings.sampleRate = rmsReferenceSampleRate.load (std::memory_order_acquire);
    return settings;
}

void PkDistAudioProcessor::publishNormalizationSnapshot (const TransferCurveParameters& p)
{
    const auto oddSequence = mailboxSequence.load (std::memory_order_seq_cst) + 1;
    mailboxSequence.store (oddSequence, std::memory_order_seq_cst);

    const auto values = getCurveValues (p);
    for (size_t i = 0; i < values.size(); ++i)
        normalizationMailbox[i].store (values[i], std::memory_order_seq_cst);
    constexpr auto orderOffset = size_t { 30 };
    constexpr auto activeOffset = orderOffset + 6;
    for (size_t i = 0; i < p.stageOrder.size(); ++i)
        normalizationMailbox[orderOffset + i].store (static_cast<float> (p.stageOrder[i]),
                                            std::memory_order_seq_cst);
    for (size_t i = 0; i < p.activeStages.size(); ++i)
        normalizationMailbox[activeOffset + i].store (p.activeStages[i] ? 1.0f : 0.0f,
                                            std::memory_order_seq_cst);
    normalizationMailboxRmsEnabled.store (p.rmsNormalize, std::memory_order_seq_cst);
    normalizationMailboxLinearRandomMode.store (
        p.linearMode == LinearCurveMode::random, std::memory_order_seq_cst);
    normalizationMailboxTCEnabled.store (p.normalizeTC, std::memory_order_seq_cst);
    normalizationMailboxEveryStageEnabled.store (p.normalizeEveryStage, std::memory_order_seq_cst);
    const auto evenSequence = oddSequence + 1;
    lastSubmittedSequence.store (evenSequence, std::memory_order_release);
    mailboxSequence.store (evenSequence, std::memory_order_seq_cst);
}

bool PkDistAudioProcessor::readNormalizationSnapshot (TransferCurveParameters& p,
                                                       uint64_t& sequence) const
{
    const auto before = mailboxSequence.load (std::memory_order_seq_cst);
    if (before == 0 || (before & 1u) != 0)
        return false;

    std::array<float, 42> values {};
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = normalizationMailbox[i].load (std::memory_order_seq_cst);
    const auto rmsEnabled = normalizationMailboxRmsEnabled.load (std::memory_order_seq_cst);
    const auto randomMode = normalizationMailboxLinearRandomMode.load (std::memory_order_seq_cst);
    const auto normalizeTC = normalizationMailboxTCEnabled.load (std::memory_order_seq_cst);
    const auto normalizeEveryStage = normalizationMailboxEveryStageEnabled.load (
        std::memory_order_seq_cst);
    const auto after = mailboxSequence.load (std::memory_order_seq_cst);
    if (before != after || (after & 1u) != 0)
        return false;

    p.a1 = values[0];
    p.a2 = values[1];
    p.a3 = values[2];
    p.a4 = values[3];
    p.a5 = values[4];
    p.depth = values[5];
    p.frequency = values[6];
    p.phaseDegrees = values[7];
    p.clippingAmount = values[8];
    p.threshold = values[9];
    p.singleCurve = values[10];
    p.splitCurve = values[11];
    p.upperHalfReversal = values[12];
    p.lowerHalfReversal = values[13];
    p.expLogMix = values[14];
    p.linearPosition = values[15];
    p.linearDeviation = values[16];
    p.linearSegments = juce::roundToInt (values[17]);
    p.linearMaxDeviation = values[18];
    for (size_t i = 0; i < p.linearRandomFractions.size(); ++i)
        p.linearRandomFractions[i] = values[19 + i];
    p.filterCutoffHz = values[26];
    p.filterSlopeDbPerOctave = juce::roundToInt (values[27]);
    p.linearMode = randomMode ? LinearCurveMode::random : LinearCurveMode::twoSegment;
    p.rmsNormalize = rmsEnabled;
    p.normalizeTC = normalizeTC;
    p.normalizeEveryStage = normalizeEveryStage;
    p.sinusoidDepthScaling = values[28];
    p.sinusoidFrequencyScaling = values[29];
    constexpr auto orderOffset = size_t { 30 };
    constexpr auto activeOffset = orderOffset + 6;
    for (size_t i = 0; i < p.stageOrder.size(); ++i)
        p.stageOrder[i] = static_cast<TransferCurveStage> (
            juce::roundToInt (values[orderOffset + i]));
    if (! isValidTransferCurveStageOrder (p.stageOrder))
        p.stageOrder = defaultTransferCurveStageOrder;
    for (size_t i = 0; i < p.activeStages.size(); ++i)
        p.activeStages[i] = values[activeOffset + i] >= 0.5f;
    sequence = after;
    return true;
}

void PkDistAudioProcessor::publishPreparedSnapshot (const PreparedTransferCurve& snapshot) noexcept
{
    auto sequence = preparedMailboxSequence.load (std::memory_order_relaxed);
    preparedMailboxSequence.store (sequence + 1, std::memory_order_release);
    std::array<uint64_t, preparedMailboxSize> values {};
    const auto curveValues = getCurveValues (snapshot.parameters);
    for (size_t i = 0; i < curveValues.size(); ++i)
        values[i] = packDouble (curveValues[i]);
    size_t index = curveValues.size();
    for (const auto& stage : snapshot.stages)
    {
        values[index++] = packDouble (stage.scale);
        values[index++] = packDouble (stage.offset);
    }
    values[index++] = packDouble (snapshot.finalCurve.scale);
    values[index++] = packDouble (snapshot.finalCurve.offset);
    values[index++] = packDouble (snapshot.rmsGain);
    values[index++] = snapshot.parameters.normalizeTC ? 1u : 0u;
    values[index++] = snapshot.parameters.normalizeEveryStage ? 1u : 0u;
    values[index++] = snapshot.parameters.rmsNormalize ? 1u : 0u;
    values[index++] = snapshot.parameters.linearMode == LinearCurveMode::random ? 1u : 0u;
    values[index++] = snapshot.normalizationDiagnostic ? 1u : 0u;
    values[index++] = snapshot.generation;
    for (const auto stage : snapshot.parameters.stageOrder)
        values[index++] = static_cast<uint64_t> (stage);
    for (const auto active : snapshot.parameters.activeStages)
        values[index++] = active ? 1u : 0u;
    for (size_t i = 0; i < values.size(); ++i)
        preparedMailbox[i].store (values[i], std::memory_order_relaxed);
    preparedMailboxSequence.store (sequence + 2, std::memory_order_release);
}

bool PkDistAudioProcessor::readPreparedSnapshot (PreparedTransferCurve& snapshot) const noexcept
{
    std::array<uint64_t, preparedMailboxSize> values {};
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const auto before = preparedMailboxSequence.load (std::memory_order_acquire);
        if (before == 0 || (before & 1u) != 0)
            continue;
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = preparedMailbox[i].load (std::memory_order_relaxed);
        if (before != preparedMailboxSequence.load (std::memory_order_acquire))
            continue;

        auto& p = snapshot.parameters;
        p.a1 = unpackDouble (values[0]);
        p.a2 = unpackDouble (values[1]);
        p.a3 = unpackDouble (values[2]);
        p.a4 = unpackDouble (values[3]);
        p.a5 = unpackDouble (values[4]);
        p.depth = unpackDouble (values[5]);
        p.frequency = unpackDouble (values[6]);
        p.phaseDegrees = unpackDouble (values[7]);
        p.clippingAmount = unpackDouble (values[8]);
        p.threshold = unpackDouble (values[9]);
        p.singleCurve = unpackDouble (values[10]);
        p.splitCurve = unpackDouble (values[11]);
        p.upperHalfReversal = unpackDouble (values[12]);
        p.lowerHalfReversal = unpackDouble (values[13]);
        p.expLogMix = unpackDouble (values[14]);
        p.linearPosition = unpackDouble (values[15]);
        p.linearDeviation = unpackDouble (values[16]);
        p.linearSegments = juce::roundToInt (unpackDouble (values[17]));
        p.linearMaxDeviation = unpackDouble (values[18]);
        for (size_t i = 0; i < p.linearRandomFractions.size(); ++i)
            p.linearRandomFractions[i] = unpackDouble (values[19 + i]);
        p.filterCutoffHz = unpackDouble (values[26]);
        p.filterSlopeDbPerOctave = juce::roundToInt (unpackDouble (values[27]));
        p.sinusoidDepthScaling = unpackDouble (values[28]);
        p.sinusoidFrequencyScaling = unpackDouble (values[29]);
        auto index = size_t { 30 };
        for (auto& stage : snapshot.stages)
        {
            stage.scale = unpackDouble (values[index++]);
            stage.offset = unpackDouble (values[index++]);
        }
        snapshot.finalCurve.scale = unpackDouble (values[index++]);
        snapshot.finalCurve.offset = unpackDouble (values[index++]);
        snapshot.rmsGain = unpackDouble (values[index++]);
        snapshot.parameters.normalizeTC = values[index++] != 0;
        snapshot.parameters.normalizeEveryStage = values[index++] != 0;
        snapshot.parameters.rmsNormalize = values[index++] != 0;
        snapshot.parameters.linearMode = values[index++] != 0
            ? LinearCurveMode::random : LinearCurveMode::twoSegment;
        snapshot.normalizationDiagnostic = values[index++] != 0;
        snapshot.generation = values[index];
        ++index;
        for (auto& stage : snapshot.parameters.stageOrder)
            stage = static_cast<TransferCurveStage> (values[index++]);
        if (! isValidTransferCurveStageOrder (snapshot.parameters.stageOrder))
            snapshot.parameters.stageOrder = defaultTransferCurveStageOrder;
        for (auto& active : snapshot.parameters.activeStages)
            active = values[index++] != 0;
        return true;
    }
    return false;
}

void PkDistAudioProcessor::run()
{
    auto lastCalculatedSequence = uint64_t { 0 };
    auto nextRandomGeneration = std::chrono::steady_clock::time_point::min();
    auto hasRequestedSnapshot = false;
    TransferCurveParameters lastRequestedSnapshot;
    RmsReferenceSettings lastRequestedReferenceSettings;
    const auto sameReferenceSettings = [] (const RmsReferenceSettings& a,
                                           const RmsReferenceSettings& b)
    {
        const auto sameDouble = [] (double left, double right)
        {
            return std::memcmp (&left, &right, sizeof (double)) == 0;
        };
        const auto sameFloat = [] (float left, float right)
        {
            return std::memcmp (&left, &right, sizeof (float)) == 0;
        };
        return sameDouble (a.compansion.levelIndependence, b.compansion.levelIndependence)
            && sameDouble (a.compansion.attackMilliseconds, b.compansion.attackMilliseconds)
            && sameDouble (a.compansion.releaseMilliseconds, b.compansion.releaseMilliseconds)
            && sameFloat (a.dcMix, b.dcMix)
            && a.oversamplingEnabled == b.oversamplingEnabled
            && sameDouble (a.sampleRate, b.sampleRate);
    };

    while (! threadShouldExit())
    {
        wait (5);

        if (randomizationBatchActive.load (std::memory_order_acquire))
            continue;

        const auto randomRequest = randomRequestSequence.load (std::memory_order_acquire);
        if (randomRequest != randomRequestHandledSequence.load (std::memory_order_acquire))
        {
            if (! linearRandomMode.load (std::memory_order_acquire))
            {
                randomRequestHandledSequence.store (randomRequest, std::memory_order_release);
            }
            else if (std::chrono::steady_clock::now() >= nextRandomGeneration)
            {
                std::array<float, 7> fractions {};
                for (auto& fraction : fractions)
                    fraction = 2.0f * randomGenerator.nextFloat() - 1.0f;

                nextRandomGeneration = std::chrono::steady_clock::now()
                                    + std::chrono::milliseconds (100);
                if (! threadShouldExit()
                    && linearRandomMode.load (std::memory_order_acquire)
                    && randomRequestSequence.load (std::memory_order_acquire) == randomRequest)
                {
                    if (publishGeneratedRandomFractions (fractions, randomRequest))
                        randomRequestHandledSequence.store (randomRequest, std::memory_order_release);
                }
            }
        }

        const auto requestedSnapshot = getTransferCurveParameters();
        const auto requestedReferenceSettings = getRmsReferenceSettings();
        const auto curveChanged = ! hasRequestedSnapshot
            || ! sameCurveParameters (requestedSnapshot, lastRequestedSnapshot);
        const auto referenceSettingsChanged = ! hasRequestedSnapshot
            || ! sameReferenceSettings (requestedReferenceSettings, lastRequestedReferenceSettings);
        if (curveChanged || (requestedSnapshot.rmsNormalize && referenceSettingsChanged))
        {
            publishNormalizationSnapshot (requestedSnapshot);
            lastRequestedSnapshot = requestedSnapshot;
            hasRequestedSnapshot = true;
        }
        lastRequestedReferenceSettings = requestedReferenceSettings;

        TransferCurveParameters snapshot;
        uint64_t sequence = 0;
        if (! readNormalizationSnapshot (snapshot, sequence) || sequence == lastCalculatedSequence)
            continue;

        const auto referenceSettings = getRmsReferenceSettings();

        auto prepared = PreparedTransferCurve {};
        if (snapshot.normalizeTC || snapshot.normalizeEveryStage)
            prepared = prepareTransferCurve (snapshot, sequence);
        else
        {
            prepared.parameters = snapshot;
            prepared.generation = sequence;
        }

        const auto gain = snapshot.rmsNormalize
            ? calculateCompleteWetRmsGain (prepared, referenceSettings.compansion,
                  referenceSettings.sampleRate, referenceSettings.oversamplingEnabled,
                  referenceSettings.dcMix)
            : 1.0;
        prepared.rmsGain = gain;
        if (! randomizationBatchActive.load (std::memory_order_acquire)
            && mailboxSequence.load (std::memory_order_seq_cst) == sequence
            && sameCurveParameters (snapshot, getTransferCurveParameters())
            && sameReferenceSettings (referenceSettings, getRmsReferenceSettings()))
        {
            computedNormalizationGain.store (static_cast<float> (gain), std::memory_order_relaxed);
            computedNormalizationSequence.store (sequence, std::memory_order_release);
            publishPreparedSnapshot (prepared);
            lastCalculatedSequence = sequence;
            if (randomizationUpdatePending.load (std::memory_order_acquire))
                randomizationUpdatePending.store (false, std::memory_order_release);
        }
    }
}

juce::AudioProcessorEditor* PkDistAudioProcessor::createEditor()
{
    return new PkDistAudioProcessorEditor (*this);
}

bool PkDistAudioProcessor::hasEditor() const
{
    return true;
}

const juce::String PkDistAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool PkDistAudioProcessor::acceptsMidi() const
{
    return false;
}

bool PkDistAudioProcessor::producesMidi() const
{
    return false;
}

bool PkDistAudioProcessor::isMidiEffect() const
{
    return false;
}

double PkDistAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int PkDistAudioProcessor::getNumPrograms()
{
    return 1;
}

int PkDistAudioProcessor::getCurrentProgram()
{
    return 0;
}

void PkDistAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String PkDistAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void PkDistAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

void PkDistAudioProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    auto state = parameters.copyState();
    const auto fractions = [&]
    {
        std::array<float, 7> snapshot {};
        readRandomFractions (snapshot);
        return snapshot;
    }();
    state.setProperty ("linearStateVersion", 1, nullptr);
    state.setProperty ("transferCurveStateVersion", 2, nullptr);
    state.setProperty ("transferCurveSequence",
                       juce::String (formatTransferCurveStageOrder (getTransferCurveStageOrder())), nullptr);
    const auto activeStages = getActiveStages();
    for (size_t i = 0; i < activeStages.size(); ++i)
        state.setProperty ("activeStage" + juce::String (static_cast<int> (i)),
                           activeStages[i], nullptr);
    state.setProperty ("linearRandomMode", linearRandomMode.load (std::memory_order_acquire), nullptr);
    for (size_t i = 0; i < fractions.size(); ++i)
        state.setProperty ("linearRandomFraction" + juce::String (static_cast<int> (i)),
                           fractions[i], nullptr);
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destination);
}

void PkDistAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName (parameters.state.getType()))
    {
        const auto restoredState = juce::ValueTree::fromXml (*xml);
        const auto restoreRandomMode = static_cast<bool> (
            restoredState.getProperty ("linearRandomMode", false));
        auto restoredOrder = defaultTransferCurveStageOrder;
        const auto orderText = restoredState.getProperty ("transferCurveSequence").toString().toStdString();
        const auto hasSixStageOrder = parseTransferCurveStageOrder (orderText, restoredOrder);
        const auto isLegacyOrder = ! hasSixStageOrder
            && parseLegacyTransferCurveStageOrder (orderText, restoredOrder);
        std::array<bool, 6> restoredActiveStages { true, true, true, true, true, true };
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            restoredActiveStages[i] = static_cast<bool> (restoredState.getProperty (
                "activeStage" + juce::String (static_cast<int> (i)), true));
        if (isLegacyOrder || ! hasSixStageOrder)
            restoredActiveStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = false;
        std::array<float, 7> restoredFractions {};
        for (size_t i = 0; i < restoredFractions.size(); ++i)
            restoredFractions[i] = static_cast<float> (restoredState.getProperty (
                "linearRandomFraction" + juce::String (static_cast<int> (i)), 0.0));

        restoringState.store (true, std::memory_order_release);
        const auto request = randomRequestSequence.fetch_add (1, std::memory_order_acq_rel) + 1;
        randomRequestHandledSequence.store (request, std::memory_order_release);
        parameters.replaceState (restoredState);
        if (isLegacyOrder || ! hasSixStageOrder)
        {
            for (const auto& defaultValue : std::array<std::pair<const char*, float>, 4> {
                     std::pair { "filterCutoffHz", 20000.0f },
                     std::pair { "filterSlope", 6.0f },
                     std::pair { "sinusoidDepthScaling", 0.0f },
                     std::pair { "sinusoidFreqScaling", 0.0f } })
            {
                if (auto* parameter = parameters.getParameter (defaultValue.first))
                    parameter->setValueNotifyingHost (
                        parameter->convertTo0to1 (defaultValue.second));
            }
        }
        setTransferCurveStageOrder (restoredOrder);
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            setActiveStage (i, restoredActiveStages[i]);
        linearRandomMode.store (restoreRandomMode, std::memory_order_release);
        publishRandomFractions (restoredFractions);
        restoringState.store (false, std::memory_order_release);
        enforceCompansionRelease (false);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PkDistAudioProcessor();
}
