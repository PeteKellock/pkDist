#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <chrono>
#include <cstring>
#include <charconv>
#include <limits>
#include <string>
#include <vector>

namespace
{
constexpr std::array<const char*, 19> curveParameterIDs
    { "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase", "clipAmount",
      "threshold", "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal",
      "expLogMix", "filterCutoffHz", "filterSlope", "sinusoidDepthScaling",
      "sinusoidFreqScaling" };
constexpr std::array<const char*, 4> linearParameterIDs
    { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" };
constexpr std::array<const char*, 6> activeStageParameterIDs
    { "activeLinear", "activeExponentialLog", "activePolynomial", "activeSinusoid", "activeClipping", "activeFilter" };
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

std::array<double, 30> getCurveValues (const TransferCurveParameters& p)
{
    std::array<double, 30> values { p.a1, p.a2, p.a3, p.a4, p.a5,
             p.depth, p.frequency, p.phaseDegrees, p.clippingAmount,
             p.threshold, p.singleCurve, p.splitCurve, p.upperHalfReversal,
             p.lowerHalfReversal, p.expLogMix, p.linearPosition, p.linearDeviation,
             static_cast<double> (p.linearSegments), p.linearMaxDeviation,
             0.0f, 0.0f };
    values[26] = p.filterCutoffHz;
    values[27] = p.filterSlopeDbPerOctave;
    values[28] = p.sinusoidDepthScaling;
    values[29] = p.sinusoidFrequencyScaling;
    for (size_t i = 0; i < p.linearRandomFractions.size(); ++i)
        values[19 + i] = p.linearRandomFractions[i];
    return values;
}

std::string doubleToRoundTripText (double value)
{
    std::array<char, 64> buffer {};
    const auto result = std::to_chars (buffer.data(), buffer.data() + buffer.size(), value,
                                       std::chars_format::general,
                                       std::numeric_limits<double>::max_digits10);
    return result.ec == std::errc {} ? std::string (buffer.data(), result.ptr) : "0";
}

bool parseFiniteDouble (const juce::String& text, double& value)
{
    const auto utf8 = text.toStdString();
    if (utf8.empty()) return false;
    char* end = nullptr;
    value = std::strtod (utf8.c_str(), &end);
    return end == utf8.c_str() + utf8.size() && end != utf8.c_str() && std::isfinite (value);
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

class PkDistAudioProcessor::InvertedBypassParameter final : public juce::AudioProcessorParameterWithID
{
public:
    explicit InvertedBypassParameter (PkDistAudioProcessor& owner)
        : AudioProcessorParameterWithID (juce::ParameterID { "byps", 1 }, "Bypass"), processor (owner) {}
    float getValue() const override { return 1.0f - processor.pluginOnParameter->load (std::memory_order_relaxed); }
    void setValue (float value) override
    {
        if (auto* parameter = processor.parameters.getParameter ("pluginOn"))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (1.0f - juce::jlimit (0.0f, 1.0f, value)));
    }
    float getDefaultValue() const override { return 0.0f; }
    int getNumSteps() const override { return 2; }
    bool isDiscrete() const override { return true; }
    bool isBoolean() const override { return true; }
    juce::String getText (float value, int maximumLength) const override
    { return juce::AudioProcessorParameter::getText (value, maximumLength); }
    float getValueForText (const juce::String& text) const override
    { return text.equalsIgnoreCase ("on") || text == "1" ? 1.0f : 0.0f; }
    void pluginOnChanged (float value) { sendValueChangedMessageToListeners (1.0f - value); }
private:
    PkDistAudioProcessor& processor;
};

PkDistAudioProcessor::PkDistAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("pkDist RMS normalization"),
      parameters (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = parameters.getRawParameterValue ("amount");
    pluginOnParameter = parameters.getRawParameterValue ("pluginOn");
    invertedBypassParameter = std::make_unique<InvertedBypassParameter> (*this);
    rmsNormalizeParameter = parameters.getRawParameterValue ("rmsNormalize");
    removeDcParameter = parameters.getRawParameterValue ("removeDc");
    oversamplingParameter = parameters.getRawParameterValue ("oversampling4x");
    normalizeTCParameter = parameters.getRawParameterValue ("normalizeTC");
    normalizeEveryStageParameter = parameters.getRawParameterValue ("normalizeEveryStage");
    levelIndependenceParameter = parameters.getRawParameterValue ("levelIndependence");
    compansionAttackParameter = parameters.getRawParameterValue ("compansionAttackMs");
    compansionReleaseParameter = parameters.getRawParameterValue ("compansionReleaseMs");
    stageOrderParameter = dynamic_cast<juce::RangedAudioParameter*> (
        parameters.getParameter ("stageOrder"));

    for (size_t i = 0; i < curveParameterIDs.size(); ++i)
        curveParameters[i] = parameters.getRawParameterValue (curveParameterIDs[i]);

    for (size_t i = 0; i < 6; ++i)
    {
        activeStageParameters[i] = parameters.getRawParameterValue (activeStageParameterIDs[i]);
    }
    parameters.addParameterListener ("stageOrder", this);
    parameters.addParameterListener ("pluginOn", this);
    for (size_t i = 0; i < linearParameterIDs.size(); ++i)
    {
        linearParameters[i] = parameters.getRawParameterValue (linearParameterIDs[i]);
        parameters.addParameterListener (linearParameterIDs[i], this);
    }
    parameters.addParameterListener ("compansionAttackMs", this);
    parameters.addParameterListener ("compansionReleaseMs", this);
    for (auto& fraction : randomFractions)
        fraction.store (packDouble (2.0 * static_cast<double> (randomGenerator.nextFloat()) - 1.0),
                        std::memory_order_relaxed);

    auto initialSnapshot = prepareTransferCurve (getTransferCurveParameters());
    publishPreparedSnapshot (initialSnapshot);

    startThread();
}

PkDistAudioProcessor::~PkDistAudioProcessor()
{
    for (const auto* parameterID : linearParameterIDs)
        parameters.removeParameterListener (parameterID, this);
    parameters.removeParameterListener ("stageOrder", this);
    parameters.removeParameterListener ("pluginOn", this);
    parameters.removeParameterListener ("compansionAttackMs", this);
    parameters.removeParameterListener ("compansionReleaseMs", this);
    stopThread (-1);
}

juce::AudioProcessorValueTreeState::ParameterLayout PkDistAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto f = [&layout] (const char* id, const char* name, float lo, float hi, float step, float initial,
                               juce::NormalisableRange<float> range = {}, bool customRange = false)
    {
        if (! customRange) range = { lo, hi, step };
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, initial));
    };
    const auto b = [&layout] (const char* id, const char* name, bool initial)
    { layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, initial)); };
    const auto logarithmic = [] (float lo, float hi)
    {
        return juce::NormalisableRange<float> (lo, hi,
            [] (float a, float z, float t) { return a * std::pow (z / a, t); },
            [] (float a, float z, float v) { return std::log (juce::jlimit (a, z, v) / a) / std::log (z / a); });
    };
    f ("amount", "Dry/Wet", 0, 1, 0, 0);
    f ("linearPosition", "Linear - Position", .001f, .999f, .001f, .5f);
    f ("linearDeviation", "Linear - Deviation", -1, 1, .001f, 0);
    f ("linearSegments", "Linear - # of Segments", 3, 8, 1, 3);
    f ("linearMaxDeviation", "Linear - Max Deviation", 0, 1, .001f, 0);
    b ("activeLinear", "Linear - Active", true);
    f ("singleCurve", "E/L - Single Curve", -20, 20, .05f, 0);
    f ("splitCurve", "E/L - Split Curve", -20, 20, .05f, 0);
    f ("upperHalfReversal", "E/L - Upper Half Reversal", 0, 1, .01f, 0);
    f ("lowerHalfReversal", "E/L - Lower Half Reversal", 0, 1, .01f, 0);
    f ("expLogMix", "E/L - Exp/Log", 0, 1, .01f, 0);
    b ("activeExponentialLog", "E/L - Active", true);
    f ("a1", "Polynomial - 1st Order", -1, 1, .01f, 1);
    f ("a2", "Polynomial - 2nd Order", -1, 1, .01f, 0);
    f ("a3", "Polynomial - 3rd Order", -1, 1, .01f, 0);
    f ("a4", "Polynomial - 4th Order", -1, 1, .01f, 0);
    f ("a5", "Polynomial - 5th Order", -1, 1, .01f, 0);
    b ("activePolynomial", "Polynomial - Active", true);
    f ("depth", "Sinusoid - Depth", 0, 1, 0, 0, juce::NormalisableRange<float> { 0, 1, 0, 0.5f }, true);
    f ("frequency", "Sinusoid - # of Cycles", .1f, 100, 0, .1f, logarithmic (.1f, 100), true);
    f ("phase", "Sinusoid - Phase", 0, 180, 1, 0);
    f ("sinusoidDepthScaling", "Sinusoid - Depth Scaling", -1, 1, .01f, 0);
    f ("sinusoidFreqScaling", "Sinusoid - Freq Scaling", -1, 1, .01f, 0);
    b ("activeSinusoid", "Sinusoid - Active", true);
    f ("clipAmount", "Clipping - Clip Amount", 0, 1, .01f, 0);
    f ("threshold", "Clipping - Clip Threshold", 0, 1, .01f, 0);
    b ("activeClipping", "Clipping - Active", true);
    f ("filterCutoffHz", "Filter - Cutoff", 20, 20000, 0, 20000, logarithmic (20, 20000), true);
    f ("filterSlope", "Filter - Slope", 6, 48, 6, 6);
    b ("activeFilter", "Filter - Active", false);
    b ("oversampling4x", "Oversampling 4x", false);
    b ("normalizeTC", "Normalize Final TC", false);
    b ("normalizeEveryStage", "Normalize Multiple TC Stages", false);
    b ("rmsNormalize", "RMS Level Compensation", false);
    b ("removeDc", "Remove DC", false);
    auto stageOrderAttributes = juce::AudioParameterIntAttributes()
        .withStringFromValueFunction ([] (int index, int maximumLength)
        {
            const auto text = juce::String (formatTransferCurveStageOrder (
                unrankTransferCurveStageOrder (index)));
            return maximumLength > 0 ? text.substring (0, maximumLength) : text;
        })
        .withValueFromStringFunction ([] (const juce::String& text)
        {
            auto order = defaultTransferCurveStageOrder;
            if (parseTransferCurveStageOrder (text.toStdString(), order))
                return rankTransferCurveStageOrder (order);
            return juce::jlimit (0, transferCurveStageOrderPermutationCount - 1,
                                 text.getIntValue());
        });
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "stageOrder", 1 }, "Stage Order", 0,
        transferCurveStageOrderPermutationCount - 1, 0, stageOrderAttributes));
    f ("levelIndependence", "LI - Compansion Ratio", 0, 1, 0, 0);
    f ("compansionAttackMs", "LI - Attack", 1, 1000, 0, 5, logarithmic (1, 1000), true);
    f ("compansionReleaseMs", "LI - Release", 1, 1000, 0, 150, logarithmic (1, 1000), true);
    b ("pluginOn", "Plugin On", true);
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
    return invertedBypassParameter.get();
}

void PkDistAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages)
{
    const auto processingStart = std::chrono::steady_clock::now();
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    if (pluginOnParameter->load (std::memory_order_relaxed) < 0.5f)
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
    std::array<double, 7> fractions {};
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

bool PkDistAudioProcessor::setTransferCurveStageOrder (const TransferCurveStageOrder& order) noexcept
{
    if (! isValidTransferCurveStageOrder (order)) return false;
    const auto packed = encodeTransferCurveStageOrder (order);
    if (stageOrderPacked.load (std::memory_order_relaxed) != packed)
        stageOrderPacked.store (packed, std::memory_order_release);

    const auto index = rankTransferCurveStageOrder (order);
    if (decodeNormalizedTransferCurveStageOrder (stageOrderParameter->getValue()) != index)
        stageOrderParameter->setValueNotifyingHost (
            static_cast<float> (encodeNormalizedTransferCurveStageOrder (index)));
    return true;
}

std::array<bool, 6> PkDistAudioProcessor::getActiveStages() const noexcept
{
    auto active = std::array<bool, 6> {};
    for (size_t i = 0; i < active.size(); ++i)
        active[i] = activeStageParameters[i]->load (std::memory_order_relaxed) >= 0.5f;
    return active;
}

bool PkDistAudioProcessor::setActiveStage (size_t stageIndex, bool active) noexcept
{
    if (stageIndex >= activeStageParameters.size()) return false;
    auto* parameter = parameters.getParameter (activeStageParameterIDs[stageIndex]);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (active ? 1.0f : 0.0f));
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
    std::array<double, 7> values {};
    std::copy (fractions.begin(), fractions.end(), values.begin());
    publishRandomFractions (values);
}

void PkDistAudioProcessor::setLinearRandomFractions (
    const std::array<double, 7>& fractions) noexcept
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

    if (parameterID == "pluginOn")
    { if (invertedBypassParameter != nullptr) invertedBypassParameter->pluginOnChanged (newValue); return; }
    if (parameterID == "stageOrder")
    {
        juce::ignoreUnused (newValue);
        const auto index = decodeNormalizedTransferCurveStageOrder (stageOrderParameter->getValue());
        const auto packed = encodeTransferCurveStageOrder (unrankTransferCurveStageOrder (index));
        if (stageOrderPacked.load (std::memory_order_relaxed) != packed)
            stageOrderPacked.store (packed, std::memory_order_release);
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

void PkDistAudioProcessor::publishRandomFractions (const std::array<double, 7>& fractions) noexcept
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
        randomFractions[i].store (packDouble (fractions[i]), std::memory_order_relaxed);
    randomFractionsSequence.store (sequence + 2, std::memory_order_release);
}

bool PkDistAudioProcessor::readRandomFractions (std::array<double, 7>& fractions) const noexcept
{
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const auto before = randomFractionsSequence.load (std::memory_order_acquire);
        if ((before & 1u) != 0)
            continue;
        for (size_t i = 0; i < fractions.size(); ++i)
            fractions[i] = unpackDouble (randomFractions[i].load (std::memory_order_relaxed));
        const auto after = randomFractionsSequence.load (std::memory_order_acquire);
        if (before == after)
            return true;
    }

    fractions.fill (0.0);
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
            randomFractions[i].store (packDouble (fractions[i]), std::memory_order_relaxed);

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
        normalizationMailbox[i].store (packDouble (values[i]), std::memory_order_seq_cst);
    constexpr auto orderOffset = size_t { 30 };
    constexpr auto activeOffset = orderOffset + 6;
    for (size_t i = 0; i < p.stageOrder.size(); ++i)
        normalizationMailbox[orderOffset + i].store (packDouble (static_cast<double> (p.stageOrder[i])),
                                            std::memory_order_seq_cst);
    for (size_t i = 0; i < p.activeStages.size(); ++i)
        normalizationMailbox[activeOffset + i].store (packDouble (p.activeStages[i] ? 1.0 : 0.0),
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

    std::array<double, 42> values {};
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = unpackDouble (normalizationMailbox[i].load (std::memory_order_seq_cst));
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
        std::array<double, 7> snapshot {};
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
                           juce::String (doubleToRoundTripText (fractions[i])), nullptr);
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
        auto hasRestoredOrder = hasSixStageOrder || isLegacyOrder;

        const auto findParameterValue = [&restoredState] (const juce::String& parameterID,
                                                            float& value)
        {
            for (auto childIndex = 0; childIndex < restoredState.getNumChildren(); ++childIndex)
            {
                const auto child = restoredState.getChild (childIndex);
                if (child.getProperty ("id").toString() == parameterID)
                {
                    value = static_cast<float> (child.getProperty ("value"));
                    return true;
                }
            }
            return false;
        };

        // Older APVTS-only states may not contain the custom sequence property.
        // Prefer the current indexed parameter, then reconstruct from the former
        // six normalized position parameters if present.
        if (! hasRestoredOrder)
        {
            auto parameterValue = 0.0f;
            if (findParameterValue ("stageOrder", parameterValue))
            {
                restoredOrder = unrankTransferCurveStageOrder (
                    juce::roundToInt (parameterValue));
                hasRestoredOrder = true;
            }
            else
            {
                constexpr std::array<const char*, 6> oldOrderParameterIDs {
                    "stageOrder1", "stageOrder2", "stageOrder3",
                    "stageOrder4", "stageOrder5", "stageOrder6" };
                auto oldOrder = TransferCurveStageOrder {};
                auto hasAllOldValues = true;
                for (size_t i = 0; i < oldOrder.size(); ++i)
                {
                    if (! findParameterValue (oldOrderParameterIDs[i], parameterValue))
                    {
                        hasAllOldValues = false;
                        break;
                    }
                    const auto stageIndex = juce::jlimit (0, 5,
                        juce::roundToInt (parameterValue * 5.0f));
                    oldOrder[i] = static_cast<TransferCurveStage> (stageIndex);
                }
                if (hasAllOldValues && isValidTransferCurveStageOrder (oldOrder))
                {
                    restoredOrder = oldOrder;
                    hasRestoredOrder = true;
                }
            }
        }
        std::array<bool, 6> restoredActiveStages { true, true, true, true, true, true };
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            restoredActiveStages[i] = static_cast<bool> (restoredState.getProperty (
                "activeStage" + juce::String (static_cast<int> (i)), true));
        if (isLegacyOrder || ! hasSixStageOrder)
            restoredActiveStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = false;
        std::array<double, 7> restoredFractions {};
        for (size_t i = 0; i < restoredFractions.size(); ++i)
        {
            const auto encoded = restoredState.getProperty (
                "linearRandomFraction" + juce::String (static_cast<int> (i)), "0").toString();
            if (! parseFiniteDouble (encoded, restoredFractions[i]))
                restoredFractions[i] = 0.0;
        }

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
        if (hasRestoredOrder)
            setTransferCurveStageOrder (restoredOrder);
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            setActiveStage (i, restoredActiveStages[i]);
        linearRandomMode.store (restoreRandomMode, std::memory_order_release);
        publishRandomFractions (restoredFractions);
        restoringState.store (false, std::memory_order_release);
        enforceCompansionRelease (false);
    }
}

juce::String PkDistAudioProcessor::createPresetXmlText()
{
    juce::XmlElement root ("pkdistPreset");
    root.setAttribute ("formatVersion", "1");
    auto parametersElement = std::make_unique<juce::XmlElement> ("parameters");
    for (auto* hostedParameter : getParameters())
    {
        auto* parameter = dynamic_cast<juce::AudioProcessorParameterWithID*> (hostedParameter);
        if (parameter == nullptr || parameters.getParameter (parameter->paramID) == nullptr)
            continue;
        const auto hostName = hostedParameter->getName (128);
        const auto* rawValue = parameters.getRawParameterValue (parameter->paramID);
        if (rawValue == nullptr)
            continue;
        const auto value = static_cast<double> (rawValue->load (std::memory_order_relaxed));
        auto* parameterElement = new juce::XmlElement ("PARAM");
        parameterElement->setAttribute ("id", hostName);
        parameterElement->setAttribute ("value", juce::String (doubleToRoundTripText (value)));
        parametersElement->addChildElement (parameterElement);
    }
    root.addChildElement (parametersElement.release());

    auto* deviationsElement = new juce::XmlElement ("linearDeviations");
    deviationsElement->setAttribute ("mode",
        linearRandomMode.load (std::memory_order_acquire) ? "random" : "twoSegment");
    const auto curve = getTransferCurveParameters();
    for (size_t i = 0; i < curve.linearRandomFractions.size(); ++i)
    {
        auto* deviation = new juce::XmlElement ("deviation");
        deviation->setAttribute ("index", static_cast<int> (i));
        deviation->setAttribute ("value",
            juce::String (doubleToRoundTripText (curve.linearRandomFractions[i])));
        deviationsElement->addChildElement (deviation);
    }
    root.addChildElement (deviationsElement);
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + root.toString() + "\n";
}

bool PkDistAudioProcessor::loadPresetXmlText (const juce::String& xmlText,
                                              juce::String& errorMessage)
{
    const auto fail = [&errorMessage] (const juce::String& message)
    {
        errorMessage = message;
        return false;
    };
    auto xml = juce::XmlDocument::parse (xmlText);
    if (xml == nullptr || ! xml->hasTagName ("pkdistPreset"))
        return fail ("This is not a valid pkDist preset XML file.");
    if (xml->getStringAttribute ("formatVersion") != "1")
        return fail ("This pkDist preset uses an unsupported format version.");
    const auto* parameterXml = xml->getChildByName ("parameters");
    const auto* deviationsXml = xml->getChildByName ("linearDeviations");
    if (parameterXml == nullptr || deviationsXml == nullptr || xml->getNumChildElements() != 2)
        return fail ("The preset is missing its parameters or Linear deviations section.");

    struct RegisteredParameter
    {
        juce::String hostName;
        juce::String parameterID;
        juce::RangedAudioParameter* parameter = nullptr;
    };
    std::vector<RegisteredParameter> registeredParameters;
    for (auto* hostedParameter : getParameters())
        if (auto* parameterWithID = dynamic_cast<juce::AudioProcessorParameterWithID*> (hostedParameter);
            parameterWithID != nullptr)
            if (auto* ranged = parameters.getParameter (parameterWithID->paramID); ranged != nullptr)
                registeredParameters.push_back ({ hostedParameter->getName (128),
                                                  parameterWithID->paramID, ranged });

    auto stagedState = juce::ValueTree (parameters.state.getType());
    for (const auto& registered : registeredParameters)
    {
        juce::ValueTree parameterNode ("PARAM");
        parameterNode.setProperty ("id", registered.parameterID, nullptr);
        parameterNode.setProperty ("value",
            parameters.getRawParameterValue (registered.parameterID)->load(), nullptr);
        stagedState.appendChild (parameterNode, nullptr);
    }

    std::vector<bool> seenParameters (registeredParameters.size(), false);
    int stageOrderIndex = -1;
    for (auto* item : parameterXml->getChildIterator())
    {
        if (! item->hasTagName ("PARAM"))
            return fail ("The preset contains an unexpected element in parameters.");
        const auto hostName = item->getStringAttribute ("id");
        const auto registered = std::find_if (registeredParameters.begin(), registeredParameters.end(),
            [&hostName] (const RegisteredParameter& candidate) { return candidate.hostName == hostName; });
        if (registered == registeredParameters.end())
            return fail ("The preset contains an unknown parameter name: " + hostName);
        const auto parameterIndex = static_cast<size_t> (
            std::distance (registeredParameters.begin(), registered));
        if (seenParameters[parameterIndex])
            return fail ("The preset contains a duplicate parameter name: " + hostName);
        seenParameters[parameterIndex] = true;

        double value = 0.0;
        if (! item->hasAttribute ("value") || ! parseFiniteDouble (item->getStringAttribute ("value"), value))
            return fail ("A parameter value is missing or is not a finite number: " + hostName);
        auto* parameter = registered->parameter;
        const auto range = parameter->getNormalisableRange();
        if (value < range.start || value > range.end
            || value < -static_cast<double> (std::numeric_limits<float>::max())
            || value > static_cast<double> (std::numeric_limits<float>::max()))
            return fail ("A parameter value is outside its supported range: " + hostName);
        const auto native = static_cast<float> (value);
        if (std::abs (range.snapToLegalValue (native) - native) > 1.0e-5f)
            return fail ("A parameter value is not a legal value: " + hostName);
        stagedState.getChild (static_cast<int> (parameterIndex)).setProperty ("value", native, nullptr);
        if (registered->parameterID == "stageOrder")
        {
            if (std::floor (value) != value || value < 0.0 || value > 719.0)
                return fail ("Stage Order must be an integer from 0 through 719.");
            stageOrderIndex = static_cast<int> (value);
        }
    }
    if (std::find (seenParameters.begin(), seenParameters.end(), false) != seenParameters.end()
        || stageOrderIndex < 0)
        return fail ("The preset is missing one or more pkDist parameters.");

    const auto mode = deviationsXml->getStringAttribute ("mode");
    if (mode != "random" && mode != "twoSegment")
        return fail ("The Linear deviation mode is invalid or missing.");
    if (deviationsXml->getNumChildElements() != 7)
        return fail ("The preset must contain all seven Linear deviations.");
    std::array<double, 7> fractions {};
    std::array<bool, 7> seenDeviations {};
    for (auto* item : deviationsXml->getChildIterator())
    {
        if (! item->hasTagName ("deviation"))
            return fail ("The preset contains an unexpected Linear deviation element.");
        const auto index = item->getIntAttribute ("index", -1);
        double value = 0.0;
        if (index < 0 || index >= static_cast<int> (fractions.size())
            || seenDeviations[static_cast<size_t> (index)]
            || ! item->hasAttribute ("value")
            || ! parseFiniteDouble (item->getStringAttribute ("value"), value)
            || value < -1.0 || value > 1.0)
            return fail ("A Linear deviation is invalid, duplicated, or outside -1 to 1.");
        seenDeviations[static_cast<size_t> (index)] = true;
        fractions[static_cast<size_t> (index)] = value;
    }
    if (std::find (seenDeviations.begin(), seenDeviations.end(), false) != seenDeviations.end())
        return fail ("The preset is missing one or more Linear deviations.");

    const auto attack = static_cast<float> (stagedState.getChild (
        [&stagedState]
        {
            for (int i = 0; i < stagedState.getNumChildren(); ++i)
                if (stagedState.getChild (i).getProperty ("id").toString() == "compansionAttackMs") return i;
            return -1;
        }()).getProperty ("value"));
    const auto release = static_cast<float> (stagedState.getChild (
        [&stagedState]
        {
            for (int i = 0; i < stagedState.getNumChildren(); ++i)
                if (stagedState.getChild (i).getProperty ("id").toString() == "compansionReleaseMs") return i;
            return -1;
        }()).getProperty ("value"));
    if (release < attack)
        return fail ("Release must be greater than or equal to Attack in a preset.");

    stagedState.setProperty ("linearStateVersion", 1, nullptr);
    stagedState.setProperty ("transferCurveStateVersion", 2, nullptr);
    stagedState.setProperty ("transferCurveSequence",
        juce::String (formatTransferCurveStageOrder (unrankTransferCurveStageOrder (stageOrderIndex))), nullptr);
    constexpr std::array<const char*, 6> activeIDs { "activeLinear", "activeExponentialLog",
        "activePolynomial", "activeSinusoid", "activeClipping", "activeFilter" };
    for (size_t i = 0; i < activeIDs.size(); ++i)
        for (int j = 0; j < stagedState.getNumChildren(); ++j)
            if (stagedState.getChild (j).getProperty ("id").toString() == activeIDs[i])
                stagedState.setProperty ("activeStage" + juce::String (static_cast<int> (i)),
                    static_cast<float> (stagedState.getChild (j).getProperty ("value")) >= 0.5f, nullptr);
    stagedState.setProperty ("linearRandomMode", mode == "random", nullptr);
    for (size_t i = 0; i < fractions.size(); ++i)
        stagedState.setProperty ("linearRandomFraction" + juce::String (static_cast<int> (i)),
                                 juce::String (doubleToRoundTripText (fractions[i])), nullptr);
    std::unique_ptr<juce::XmlElement> stateXml (stagedState.createXml());
    juce::MemoryBlock stateData;
    copyXmlToBinary (*stateXml, stateData);
    setStateInformation (stateData.getData(), static_cast<int> (stateData.getSize()));
    errorMessage.clear();
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PkDistAudioProcessor();
}
