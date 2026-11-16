#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <chrono>
#include <cstring>
#include <charconv>
#include <limits>
#include <string>
#include <vector>

// ======================================================================================================
// PluginProcessor.cpp orientation: JUCE's host creates PkDistAudioProcessor,
// calls prepareToPlay() when the audio format is ready, and calls processBlock()
// for each block. The editor is a separate view of this same processor; APVTS
// parameters are shared with the host and its attached GUI controls.
//
// For controls with dependent rules, parameterChanged() handles the extra state;
// run() polls APVTS values, prepares a curve snapshot, and processBlock() passes
// it to PkDistDspKernel. Host sessions use get/setStateInformation();
// .pkdist files use createPresetXmlText()/loadPresetXmlText(). Curve preparation
// and RMS reference rendering stay off the real-time audio thread; processBlock()
// consumes atomic values and published snapshots without blocking or file I/O.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // These ID arrays map APVTS values into the fields consumed by
    // getTransferCurveParameters(); their order matches the snapshot readers.
    // ======================================================================================================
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

    // ======================================================================================================
    // sameCurveParameters() checks whether worker output still describes the
    // current request. Exact floating-point bit comparisons invalidate stale work.
    // ======================================================================================================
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

    // ======================================================================================================
    // getCurveValues() flattens inputs into mailbox order. Slots 19-25 carry
    // Linear's seven random deviations; the readers below use this exact layout.
    // ======================================================================================================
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

    // ======================================================================================================
    // doubleToRoundTripText() preserves exact double values in preset XML, which
    // matters for restoring Linear's random deviations without numeric drift.
    // ======================================================================================================
    std::string doubleToRoundTripText (double value)
    {
        std::array<char, 64> buffer {};
        const auto result = std::to_chars (buffer.data(), buffer.data() + buffer.size(), value,
                                           std::chars_format::general,
                                           std::numeric_limits<double>::max_digits10);
        return result.ec == std::errc {} ? std::string (buffer.data(), result.ptr) : "0";
    }

    // ======================================================================================================
    // parseFiniteDouble() validates preset number text before it is staged for
    // application; a valid prefix or infinity is not an acceptable full value.
    // ======================================================================================================
    bool parseFiniteDouble (const juce::String& text, double& value)
    {
        const auto utf8 = text.toStdString();
        if (utf8.empty()) return false;
        char* end = nullptr;
        value = std::strtod (utf8.c_str(), &end);
        return end == utf8.c_str() + utf8.size() && end != utf8.c_str() && std::isfinite (value);
    }

    // ======================================================================================================
    // packDouble()/unpackDouble() move double bits through lock-free integer
    // atomics, preserving values without type-punning or taking a mutex.
    // ======================================================================================================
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

} // namespace

// ======================================================================================================
// InvertedBypassParameter adapts JUCE's conventional host Bypass polarity to
// pkDist's shared Plugin On APVTS parameter: host bypass=1 means Plugin On=0.
// The host may automate this parameter independently of the visible editor.
// ======================================================================================================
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

// ======================================================================================================
// Processor construction and teardown: build APVTS parameters, cache atomic
// accessors, register dependent-state listeners, and start/stop the background
// worker. JUCE calls these as it loads and removes a plug-in instance.
// ======================================================================================================
PkDistAudioProcessor::PkDistAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("pkDist RMS normalization"),
      parameters (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    // --- Cache frequently read parameters and construct cross-thread bridges. ---
    // APVTS creates host parameters and owns their serializable ValueTree. Cache
    // its atomic values so the audio callback can read controls without a tree lookup.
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

    // --- Build pointer tables using the same order as snapshot serialization. ---
    // Cache curve parameter atomics in the order expected by
    // getTransferCurveParameters(). The worker polls these values as a group.
    for (size_t i = 0; i < curveParameterIDs.size(); ++i)
        curveParameters[i] = parameters.getRawParameterValue (curveParameterIDs[i]);

    for (size_t i = 0; i < 6; ++i)
    {
        activeStageParameters[i] = parameters.getRawParameterValue (activeStageParameterIDs[i]);
    }
    // --- Register callbacks only where one parameter affects another view. ---
    // Register callbacks only for controls with dependent state. JUCE listeners
    // are notifications, not another parameter store; APVTS remains authoritative
    // while these callbacks update associated DSP-side bookkeeping.
    parameters.addParameterListener ("stageOrder", this);
    parameters.addParameterListener ("pluginOn", this);
    for (size_t i = 0; i < linearParameterIDs.size(); ++i)
    {
        linearParameters[i] = parameters.getRawParameterValue (linearParameterIDs[i]);
        parameters.addParameterListener (linearParameterIDs[i], this);
    }
    parameters.addParameterListener ("compansionAttackMs", this);
    parameters.addParameterListener ("compansionReleaseMs", this);
    // --- Initialize hidden Linear shape state before first publication. ---
    // Start with a valid randomized shape. Each fraction is stored as double
    // bits in an atomic word so preset round trips can preserve it exactly.
    for (auto& fraction : randomFractions)
        fraction.store (packDouble (2.0 * static_cast<double> (randomGenerator.nextFloat()) - 1.0),
                        std::memory_order_relaxed);

    auto initialSnapshot = prepareTransferCurve (getTransferCurveParameters());
    publishPreparedSnapshot (initialSnapshot);

    // The worker does not touch audio buffers. It prepares immutable snapshots
    // that processBlock can consume without waiting.
    startThread();
}

PkDistAudioProcessor::~PkDistAudioProcessor()
{
    // Remove listener registrations before this listener object dies, then stop
    // the worker so it cannot access processor state during teardown.
    for (const auto* parameterID : linearParameterIDs)
        parameters.removeParameterListener (parameterID, this);
    parameters.removeParameterListener ("stageOrder", this);
    parameters.removeParameterListener ("pluginOn", this);
    parameters.removeParameterListener ("compansionAttackMs", this);
    parameters.removeParameterListener ("compansionReleaseMs", this);
    stopThread (-1);
}

// ======================================================================================================
// createParameterLayout() declares the host-visible parameter order, names,
// native units, ranges, defaults, and normalized host mappings. Attachments in
// PluginEditor bind controls to these same APVTS parameters by their stable IDs.
// ======================================================================================================
juce::AudioProcessorValueTreeState::ParameterLayout PkDistAudioProcessor::createParameterLayout()
{
    // ParameterLayout is JUCE's construction-time registry. Its insertion order
    // is the host-visible order, while each ParameterID remains stable identity.
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto f = [&layout] (const char* id, const char* name, float lo, float hi, float step, float initial,
                               juce::NormalisableRange<float> range = {}, bool customRange = false)
    {
        // Floats are stored in native units. The host uses a normalized value,
        // which JUCE maps through this range in both directions.
        if (! customRange) range = { lo, hi, step };
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, initial));
    };
    const auto b = [&layout] (const char* id, const char* name, bool initial)
    // Boolean parameters travel as normalized values to the host; JUCE presents
    // them as discrete switches to attachments and hosts.
    { layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, initial)); };
    // A NormalisableRange maps the host's 0..1 automation value to the native
    // unit. Log ranges give finer control at low frequencies/times while the DSP
    // still receives Hz or milliseconds.
    const auto logarithmic = [] (float lo, float hi)
    {
        // The forward and inverse callbacks must be mathematical partners so
        // automation round-trips to the same native Hz/ms value.
        return juce::NormalisableRange<float> (lo, hi,
            [] (float a, float z, float t) { return a * std::pow (z / a, t); },
            [] (float a, float z, float v) { return std::log (juce::jlimit (a, z, v) / a) / std::log (z / a); });
    };
    // Keep these registrations in the published order: hosts enumerate this
    // list directly, independently of GUI group placement or processing order.
    f ("amount", "Dry/Wet", 0, 1, 0, 0);
    // Linear combines a fractional knee position, signed deviation, integer
    // segment count, and nonnegative maximum deviation.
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
    // Polynomial weights are independent signed terms; a1 is the identity
    // slope at its default of one.
    f ("a1", "Polynomial - 1st Order", -1, 1, .01f, 1);
    f ("a2", "Polynomial - 2nd Order", -1, 1, .01f, 0);
    f ("a3", "Polynomial - 3rd Order", -1, 1, .01f, 0);
    f ("a4", "Polynomial - 4th Order", -1, 1, .01f, 0);
    f ("a5", "Polynomial - 5th Order", -1, 1, .01f, 0);
    b ("activePolynomial", "Polynomial - Active", true);
    // Frequency is cycles over the full -1..1 input span, but its host mapping
    // is logarithmic. Phase stays in degrees at the APVTS/DSP boundary.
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
    // Stage Order is stored as one integer permutation index (0..719). Formatting
    // shows the six letters in hosts that support custom parameter text; hosts
    // that send normalized numbers are converted by the parameter's range.
    auto stageOrderAttributes = juce::AudioParameterIntAttributes()
        .withStringFromValueFunction ([] (int index, int maximumLength)
        {
            const auto text = juce::String (formatTransferCurveStageOrder (
                unrankTransferCurveStageOrder (index)));
            return maximumLength > 0 ? text.substring (0, maximumLength) : text;
        })
        .withValueFromStringFunction ([] (const juce::String& text)
        {
            // Text-capable hosts can send a six-letter permutation; numeric
            // hosts use the integer index represented by their normalized value.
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

// ======================================================================================================
// prepareToPlay() is a JUCE lifecycle callback. The host calls it before audio
// starts and may call it again when sample rate or block size changes; configure
// the DSP kernel and report any latency the host must compensate for.
// ======================================================================================================
void PkDistAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // prepareToPlay is outside the per-block callback. Refresh sample-rate
    // dependent resources and seed the kernel from one complete current target.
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
    // Report the kernel's fixed latency so the host can align other tracks.
    setLatencySamples (dspKernel.getLatencySamples());

    smoothedDspLoadPercent = 0.0f;
    dspLoadPercent.store (0.0f, std::memory_order_relaxed);
}

// ======================================================================================================
// releaseResources() is the matching JUCE lifecycle callback after playback
// stops or the device configuration changes. The current kernel needs no extra
// teardown, but the hook remains part of the processor lifecycle contract.
// ======================================================================================================
void PkDistAudioProcessor::releaseResources()
{
}

// ======================================================================================================
// Bus and bypass callbacks answer host integration questions: accept only
// matching mono/stereo buses, and identify the adapter that exposes standard
// host Bypass while sharing Plugin On state.
// ======================================================================================================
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

// ======================================================================================================
// processBlock() is the real-time host audio callback. JUCE supplies an
// AudioBuffer (channels of samples) and a MIDI buffer; pkDist ignores MIDI. This
// selects a prepared curve, passes Dry/Wet, compensation, DC, oversampling, and
// compansion targets to PkDistDspKernel, and keeps blocking work out of audio.
// See run() for curve preparation and RMS reference rendering.
// ======================================================================================================
void PkDistAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages)
{
    // Measure callback cost only for the editor's diagnostic readout; this
    // value never changes audio processing decisions.
    const auto processingStart = std::chrono::steady_clock::now();
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    // Plugin Off means dry passthrough. Returning without changing the buffer
    // also leaves the user's Dry/Wet setting intact for when processing resumes.
    if (pluginOnParameter->load (std::memory_order_relaxed) < 0.5f)
        return;

    // A parameter edit may have reached the raw APVTS values before its matching
    // prepared curve is ready. During that short interval, use the previous full
    // curve snapshot instead of combining new controls with stale coefficients.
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

    // Keep the last whole curve during a batch. This prevents live audio from
    // combining new float controls with random fractions from the prior curve.
    if (pendingRandomization && ! batchActive && preparedMatchesRequest
        && sameCurveParameters (rawSnapshot, preparedSnapshot.parameters))
        randomizationUpdatePending.store (false, std::memory_order_release);
    const auto& processingSnapshot = holdRandomizedCurve
        ? preparedSnapshot.parameters : rawSnapshot;

    // RMS compensation is calculated off-thread against a deterministic
    // reference. Use its gain only when the result belongs to this exact curve
    // generation; otherwise retain the kernel's last safe gain target.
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

    // Build the lightweight block target from current atomics and the selected
    // curve snapshot. The kernel handles smoothing and the signal path itself.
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
    targets.finalOutputTransitionSequence = finalOutputTransitionSequence.load (
        std::memory_order_acquire);
    // Preparation is ready only when the published curve represents every current
    // curve parameter and, when enabled, its RMS result belongs to that generation.
    targets.finalOutputTransitionReady = ! batchActive
        && preparedMatchesRequest
        && sameCurveParameters (rawSnapshot, preparedSnapshot.parameters);

    const auto numSamples = buffer.getNumSamples();
    dspKernel.process (buffer, getTotalNumInputChannels(), targets);

    for (auto channel = getTotalNumInputChannels();
         channel < getTotalNumOutputChannels();
         ++channel)
        buffer.clear (channel, 0, buffer.getNumSamples());

    // DSP load is diagnostic UI data, not part of the sound path. Smooth the
    // measured block cost over 250 ms so the displayed percentage is readable.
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

// ======================================================================================================
// getTransferCurveParameters() gathers APVTS values in native DSP units and
// adds non-parameter state such as Linear mode, exact deviations, stage order,
// and Active flags. The worker and audio callback use this shared snapshot shape.
// ======================================================================================================
TransferCurveParameters PkDistAudioProcessor::getTransferCurveParameters() const
{
    TransferCurveParameters p;
    // These pointers cache APVTS-owned atomics in curveParameterIDs order; the
    // copied struct is a local snapshot, not a lock on the parameter tree.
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
    // Canonicalize tiny host-float residues so the default controls take the
    // original sinusoid branch rather than the scaled formula.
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
    // Random deviations are published separately as packed double atomics so
    // a preset can restore their exact values without float conversion.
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

// ======================================================================================================
// Stage Order accessors bridge the host's single permutation index and the
// complete six-stage order used by the GUI and DSP. The setter rejects invalid
// orders before publishing them as one packed update.
// ======================================================================================================
TransferCurveStageOrder PkDistAudioProcessor::getTransferCurveStageOrder() const noexcept
{
    return decodeTransferCurveStageOrder (stageOrderPacked.load (std::memory_order_acquire));
}

bool PkDistAudioProcessor::setTransferCurveStageOrder (const TransferCurveStageOrder& order) noexcept
{
    // Reject a malformed permutation before touching either representation;
    // downstream indexing assumes each of the six stages appears exactly once.
    if (! isValidTransferCurveStageOrder (order)) return false;
    // DSP readers need the full permutation atomically; the host parameter
    // stores the same order as a single Lehmer rank from 0 through 719.
    const auto packed = encodeTransferCurveStageOrder (order);
    // Release makes all six bytes visible together to acquire readers in the
    // audio callback, avoiding a transient half-old/half-new order.
    if (stageOrderPacked.load (std::memory_order_relaxed) != packed)
        stageOrderPacked.store (packed, std::memory_order_release);

    const auto index = rankTransferCurveStageOrder (order);
    // Keep the host-facing integer parameter canonical too. Calling it only
    // when different prevents a notification loop during host/state updates.
    if (decodeNormalizedTransferCurveStageOrder (stageOrderParameter->getValue()) != index)
        stageOrderParameter->setValueNotifyingHost (
            static_cast<float> (encodeNormalizedTransferCurveStageOrder (index)));
    return true;
}

// ======================================================================================================
// Active-stage accessors expose the same six APVTS booleans to editor controls,
// host automation, and DSP. The setter uses JUCE notification so attachments
// and the host are told about programmatic changes as well.
// ======================================================================================================
std::array<bool, 6> PkDistAudioProcessor::getActiveStages() const noexcept
{
    auto active = std::array<bool, 6> {};
    // APVTS stores boolean parameters as normalized floats; 0.5 is the stable
    // threshold used throughout the processor when converting back to bool.
    for (size_t i = 0; i < active.size(); ++i)
        active[i] = activeStageParameters[i]->load (std::memory_order_relaxed) >= 0.5f;
    return active;
}

bool PkDistAudioProcessor::setActiveStage (size_t stageIndex, bool active) noexcept
{
    // Stage index follows the fixed L/E/P/S/C/F registration order.
    if (stageIndex >= activeStageParameters.size()) return false;
    auto* parameter = parameters.getParameter (activeStageParameterIDs[stageIndex]);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (active ? 1.0f : 0.0f));
    return true;
}

// ======================================================================================================
// getPreparedTransferCurve() returns the latest worker-built curve and stage
// coefficients. processBlock() reads this copy rather than preparing the curve
// in the host's real-time callback.
// ======================================================================================================
PreparedTransferCurve PkDistAudioProcessor::getPreparedTransferCurve() const noexcept
{
    PreparedTransferCurve snapshot;
    readPreparedSnapshot (snapshot);
    return snapshot;
}

// ======================================================================================================
// Linear-mode controls and randomization batching. Manual Position/Deviation
// edits select the two-segment curve; random-mode requests are generated by the
// worker, while the seven double deviations can also be restored exactly.
// ======================================================================================================
void PkDistAudioProcessor::setLinearCurveMode (LinearCurveMode mode) noexcept
{
    const auto random = mode == LinearCurveMode::random;
    // This flag is separate from the four visible Linear parameters because
    // the user's Random action selects a different curve family.
    linearRandomMode.store (random, std::memory_order_release);
    if (! random)
    {
        // Advancing and marking the sequence handled invalidates any worker
        // result that was already being generated for random mode.
        const auto request = randomRequestSequence.fetch_add (1, std::memory_order_acq_rel) + 1;
        randomRequestHandledSequence.store (request, std::memory_order_release);
    }
    else
    {
        // Outside a GUI batch, request generation immediately. Inside one, the
        // final parameter callback or end-of-batch path will request it once.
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

void PkDistAudioProcessor::beginRandomizationUpdate (bool fadeFinalOutput) noexcept
{
    // Publish pending first, then activate the guard: a worker that observes
    // either flag knows it must not prepare a partial randomized curve.
    randomizationUpdatePending.store (true, std::memory_order_release);
    randomizationBatchActive.store (true, std::memory_order_release);
    if (fadeFinalOutput)
        finalOutputTransitionSequence.fetch_add (1, std::memory_order_acq_rel);
}

void PkDistAudioProcessor::endRandomizationUpdate() noexcept
{
    // parameterChanged() records mode changes while this guard is set. run()
    // sees the cleared guard and the accumulated final slider values afterward.
    randomizationBatchActive.store (false, std::memory_order_release);
}

void PkDistAudioProcessor::resetLinearRandomFractions() noexcept
{
    publishRandomFractions ({});
}

// ======================================================================================================
// parameterChanged() is APVTS's listener callback for controls with dependent
// state. Host automation and attached GUI edits arrive here; update inexpensive
// rules only, leaving curve preparation and audio rendering to other threads.
// ======================================================================================================
void PkDistAudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    // A listener runs on the thread that changed the parameter. Keep this
    // callback short: update related atomics/parameters, and leave curve work to run().
    if (parameterID == "compansionAttackMs" || parameterID == "compansionReleaseMs")
    {
        // State restore intentionally bypasses cross-parameter correction until
        // every saved value has been installed; normal edits enforce it now.
        if (! restoringState.load (std::memory_order_acquire))
            enforceCompansionRelease (parameterID == "compansionAttackMs");
        return;
    }

    // Notify JUCE's standard Bypass adapter using inverse polarity, while
    // Plugin On remains the one authoritative APVTS value.
    if (parameterID == "pluginOn")
    { if (invertedBypassParameter != nullptr) invertedBypassParameter->pluginOnChanged (newValue); return; }
    // Stage Order's native integer is the canonical index. Mirror its decoded
    // permutation into the packed DSP atomic as a single complete update.
    if (parameterID == "stageOrder")
    {
        // Host values are normalized; decode through the registered parameter
        // range, then publish one packed permutation to audio readers.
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

    // linearSegments/Max Deviation switch the curve into random mode. During a
    // multi-control randomization pass, defer generation until the final values
    // are available; manual Position/Deviation edits select two-segment mode.
    if (randomizationBatchActive.load (std::memory_order_acquire))
    {
        // The GUI raises this guard around multi-parameter actions. Record the
        // mode change now, but wait for endRandomizationUpdate() before requesting work.
        if (parameterID == "linearSegments" || parameterID == "linearMaxDeviation")
            linearRandomMode.store (true, std::memory_order_release);
        // Do not launch worker preparation until the matching custom deviation
        // values are part of the same GUI operation.
        return;
    }

    if (parameterID == "linearPosition" || parameterID == "linearDeviation")
    {
        // Direct manipulation opts back into the explicit two-segment shape.
        setLinearCurveMode (LinearCurveMode::twoSegment);
        return;
    }

    if (parameterID == "linearSegments" || parameterID == "linearMaxDeviation")
    {
        // These parameters define the generated random curve's geometry, so a
        // fresh set of seven offsets is requested after the edit.
        linearRandomMode.store (true, std::memory_order_release);
        randomRequestSequence.fetch_add (1, std::memory_order_acq_rel);
    }
}

// ======================================================================================================
// enforceCompansionRelease() keeps the level-independent envelope's Release
// time at least as long as Attack. It may notify APVTS of a correction; the flag
// prevents that notification from recursively applying the same rule.
// ======================================================================================================
void PkDistAudioProcessor::enforceCompansionRelease (bool attackChanged)
{
    // AtomicFlag is a small recursion/concurrency guard around a corrective
    // parameter notification, not a lock held across audio processing.
    if (compansionParameterUpdateInProgress.test_and_set (std::memory_order_acquire))
        return;

    const auto attack = compansionAttackParameter->load (std::memory_order_relaxed);
    const auto release = compansionReleaseParameter->load (std::memory_order_relaxed);
    const auto correctedRelease = attackChanged ? attack : std::max (attack, release);
    // If Attack moved upward, match it exactly; if Release moved, clamp only
    // when it would otherwise become shorter than Attack.
    if (std::memcmp (&correctedRelease, &release, sizeof (float)) != 0)
    {
        // JUCE parameters expect normalized input to setValueNotifyingHost;
        // convert the corrected native millisecond value through its range.
        auto* releaseParameter = parameters.getParameter ("compansionReleaseMs");
        releaseParameter->setValueNotifyingHost (
            releaseParameter->convertTo0to1 (correctedRelease));
    }

    compansionParameterUpdateInProgress.clear (std::memory_order_release);
}

// ======================================================================================================
// Random-fraction mailbox: publish/read all seven deviations as one versioned
// snapshot. The worker may generate a replacement, but late results are dropped
// when a newer request or mode change has arrived.
// ======================================================================================================
void PkDistAudioProcessor::publishRandomFractions (const std::array<double, 7>& fractions) noexcept
{
    // Claim the single-writer version counter by changing even -> odd. The loop
    // is on GUI/worker paths; the audio reader below is explicitly bounded.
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

    // Bit-pack each double into an integer atomic so all seven values retain
    // exact preset precision without a mutex or torn floating-point read.
    for (size_t i = 0; i < fractions.size(); ++i)
        randomFractions[i].store (packDouble (fractions[i]), std::memory_order_relaxed);
    // The release store publishes the complete array and returns the sequence
    // to even so readers can accept a consistent snapshot.
    randomFractionsSequence.store (sequence + 2, std::memory_order_release);
}

bool PkDistAudioProcessor::readRandomFractions (std::array<double, 7>& fractions) const noexcept
{
    // Bounded seqlock-style read: odd means a writer is active; a changed
    // sequence means the copy overlapped a write. The reader never waits.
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

    // Prefer a safe straight-line fallback over spinning on a busy mailbox.
    fractions.fill (0.0);
    return false;
}

bool PkDistAudioProcessor::publishGeneratedRandomFractions (
    const std::array<float, 7>& fractions, uint64_t request) noexcept
{
    // Share the writer slot with manual/preset updates, then check that this
    // generated set still belongs to the latest randomization request.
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
    // Drop stale generated fractions when the user switched mode or requested
    // a newer randomization while the worker was calculating this one.
    if (requestIsCurrent)
        for (size_t i = 0; i < fractions.size(); ++i)
            randomFractions[i].store (packDouble (fractions[i]), std::memory_order_relaxed);

    randomFractionsSequence.store (sequence + 2, std::memory_order_release);
    return requestIsCurrent;
}

// ======================================================================================================
// Normalization inputs and result access. run() renders a deterministic
// complete-wet reference using these settings; processBlock() applies the gain
// only when its generation matches the current curve request.
// ======================================================================================================
float PkDistAudioProcessor::getNormalizationGain() const noexcept
{
    return computedNormalizationGain.load (std::memory_order_acquire);
}

PkDistAudioProcessor::RmsReferenceSettings
PkDistAudioProcessor::getRmsReferenceSettings() const noexcept
{
    RmsReferenceSettings settings;
    // The reference render mirrors live controls that alter the wet signal,
    // while reading each one as a lightweight atomic value.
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

// ======================================================================================================
// Normalization-input mailbox: run() stages a complete APVTS curve snapshot in
// fixed slots before preparation. Its sequence lets the worker reject a partial
// or changed-during-copy generation without taking a mutex.
// ======================================================================================================
void PkDistAudioProcessor::publishNormalizationSnapshot (const TransferCurveParameters& p)
{
    // Mark the mailbox unstable before writing. The worker accepts a copy only
    // when it sees the same even sequence before and after its read.
    const auto oddSequence = mailboxSequence.load (std::memory_order_seq_cst) + 1;
    mailboxSequence.store (oddSequence, std::memory_order_seq_cst);

    const auto values = getCurveValues (p);
    // Slots 0..29 contain continuous curve/Linear values, including all seven
    // exact random fractions; discrete order and Active flags follow at 30+.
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
    // Tie the request generation to the fully written values before making the
    // mailbox readable to the worker.
    lastSubmittedSequence.store (evenSequence, std::memory_order_release);
    mailboxSequence.store (evenSequence, std::memory_order_seq_cst);
}

bool PkDistAudioProcessor::readNormalizationSnapshot (TransferCurveParameters& p,
                                                       uint64_t& sequence) const
{
    // This worker-side consumer may skip a busy generation and retry next poll;
    // it never needs to hold up the real-time callback.
    const auto before = mailboxSequence.load (std::memory_order_seq_cst);
    if (before == 0 || (before & 1u) != 0)
        return false;

    std::array<double, 42> values {};
    // Copy raw slots first, then verify the version before decoding the struct.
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

    // Decode the fixed slot layout. These explicit assignments mirror the
    // writer and make changes to the mailbox format reviewable.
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

// ======================================================================================================
// Prepared-curve mailbox: the worker publishes the source parameters plus
// derived stage scales, offsets, and normalization metadata; processBlock() reads
// this fixed-layout snapshot without building coefficients on the audio thread.
// ======================================================================================================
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
    // Audio/message readers try a few times and otherwise keep their previous
    // safe snapshot; they do not wait for worker publication to finish.
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const auto before = preparedMailboxSequence.load (std::memory_order_acquire);
        if (before == 0 || (before & 1u) != 0)
            continue;
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = preparedMailbox[i].load (std::memory_order_relaxed);
        if (before != preparedMailboxSequence.load (std::memory_order_acquire))
            continue;

        // Only decode after confirming that no writer changed the mailbox.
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

// ======================================================================================================
// run() is JUCE's worker-thread entry point. It coalesces control changes,
// generates Linear deviations, prepares transfer curves, and calculates RMS
// compensation away from processBlock(); the audio callback keeps using its last
// valid snapshot while this work is pending.
// ======================================================================================================
void PkDistAudioProcessor::run()
{
    // This method is called repeatedly by JUCE's TimeSliceThread. Its local
    // history lets it avoid rebuilding a curve when all observed inputs match.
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
        // Compare bits so tiny floating-point changes still invalidate an RMS
        // result rather than reusing a gain computed from different settings.
        return sameDouble (a.compansion.levelIndependence, b.compansion.levelIndependence)
            && sameDouble (a.compansion.attackMilliseconds, b.compansion.attackMilliseconds)
            && sameDouble (a.compansion.releaseMilliseconds, b.compansion.releaseMilliseconds)
            && sameFloat (a.dcMix, b.dcMix)
            && a.oversamplingEnabled == b.oversamplingEnabled
            && sameDouble (a.sampleRate, b.sampleRate);
    };

    while (! threadShouldExit())
    {
        // This worker polls at 5 ms cadence; the small wait limits idle CPU use
        // without making the real-time processBlock callback wait for updates.
        wait (5);

        // A grouped UI randomization is intentionally invisible to the worker
        // until all controls and custom deviation data have been published.
        if (randomizationBatchActive.load (std::memory_order_acquire))
            continue;

        const auto randomRequest = randomRequestSequence.load (std::memory_order_acquire);
        // Coalesce rapid edits: this request number identifies the newest desired
        // random curve, so the worker need not replay earlier slider positions.
        // Multiple GUI/host changes can arrive before this poll. A monotonically
        // increasing request lets the worker skip obsolete random generations.
        if (randomRequest != randomRequestHandledSequence.load (std::memory_order_acquire))
        {
            if (! linearRandomMode.load (std::memory_order_acquire))
            {
                randomRequestHandledSequence.store (randomRequest, std::memory_order_release);
            }
            else if (std::chrono::steady_clock::now() >= nextRandomGeneration)
            {
                // Coalesce rapid slider edits into at most one generated set per
                // 100 ms, then verify the request number before publishing it.
                std::array<float, 7> fractions {};
                // Fractions are unitless signed offsets; the curve builder later
                // scales them by the user's maximum-deviation parameter.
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

        // Poll atomic APVTS values and non-parameter state together. Only a
        // changed curve, or changed reference settings while RMS is enabled, needs work.
        const auto requestedSnapshot = getTransferCurveParameters();
        const auto requestedReferenceSettings = getRmsReferenceSettings();
        // Cache reference settings even while RMS is off, so enabling it later
        // begins from the current detector and filter configuration.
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
        // A busy or already-consumed mailbox needs no expensive work this pass.
        if (! readNormalizationSnapshot (snapshot, sequence) || sequence == lastCalculatedSequence)
            continue;

        const auto referenceSettings = getRmsReferenceSettings();

        auto prepared = PreparedTransferCurve {};
        if (snapshot.normalizeTC || snapshot.normalizeEveryStage)
            // Static maps require curve range scans and extrema refinement, so
            // compute them here rather than in the audio callback.
            prepared = prepareTransferCurve (snapshot, sequence);
        else
        {
            prepared.parameters = snapshot;
            prepared.generation = sequence;
        }

        // RMS gain uses a complete stateful audio reference, separate from the
        // static transfer-curve maps above; both calculations stay off-thread.
        const auto gain = snapshot.rmsNormalize
            ? calculateCompleteWetRmsGain (prepared, referenceSettings.compansion,
                  referenceSettings.sampleRate, referenceSettings.oversamplingEnabled,
                  referenceSettings.dcMix)
            : 1.0;
        // Even with RMS disabled, publish a complete prepared record with unity
        // gain so the audio thread can switch to this generation coherently.
        prepared.rmsGain = gain;
        // Recheck every input before publishing; discard results made stale by
        // a host/UI edit that arrived during the render.
        if (! randomizationBatchActive.load (std::memory_order_acquire)
            && mailboxSequence.load (std::memory_order_seq_cst) == sequence
            && sameCurveParameters (snapshot, getTransferCurveParameters())
            && sameReferenceSettings (referenceSettings, getRmsReferenceSettings()))
        {
            // The checks above establish that the prepared curve, RMS gain, and
            // generation all describe the same current parameter snapshot.
            computedNormalizationGain.store (static_cast<float> (gain), std::memory_order_relaxed);
            computedNormalizationSequence.store (sequence, std::memory_order_release);
            publishPreparedSnapshot (prepared);
            lastCalculatedSequence = sequence;
            if (randomizationUpdatePending.load (std::memory_order_acquire))
                randomizationUpdatePending.store (false, std::memory_order_release);
        }
    }
}

// ======================================================================================================
// Editor callbacks: when a host opens the plug-in window, createEditor() builds
// a view attached to this processor; hasEditor() advertises that capability.
// Closing the view does not destroy the processor's audio or parameter state.
// ======================================================================================================
juce::AudioProcessorEditor* PkDistAudioProcessor::createEditor()
{
    return new PkDistAudioProcessorEditor (*this);
}

bool PkDistAudioProcessor::hasEditor() const
{
    return true;
}

// ======================================================================================================
// Identity and capability callbacks supply JUCE/host metadata: product name,
// MIDI support, and tail length. pkDist is an audio effect with no MIDI stream
// and no intentional output after input stops.
// ======================================================================================================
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

// ======================================================================================================
// Legacy host program callbacks: pkDist currently exposes one unnamed program.
// Save/Load Preset are separate XML file actions, not entries in this list.
// ======================================================================================================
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

// ======================================================================================================
// getStateInformation() is JUCE's host session-save callback. Copy the APVTS
// ValueTree, add pkDist's non-parameter Linear/order metadata, then binary-wrap
// its XML for the host to store with the project/session.
// ======================================================================================================
void PkDistAudioProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    // APVTS copies registered host parameters. pkDist adds custom fields for
    // deviations, mode, Active flags, and order before JUCE serializes the tree.
    auto state = parameters.copyState();
    // ValueTree is JUCE's hierarchical state container. copyState() gives this
    // callback a consistent tree to extend without mutating live APVTS state.
    const auto fractions = [&]
    {
        std::array<double, 7> snapshot {};
        readRandomFractions (snapshot);
        return snapshot;
    }();
    // Store custom fields as XML properties so sessions also retain state that
    // has no host automation parameter (notably exact Linear deviations).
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
    // Keep the name beside the same per-instance values Max already stores. It
    // is descriptive metadata only and never participates in DSP or parameters.
    state.setProperty ("lastLoadedPresetName", getLastLoadedPresetName(), nullptr);
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    // JUCE's binary wrapper is the format expected by host session callbacks.
    copyXmlToBinary (*xml, destination);
}

// ======================================================================================================
// setStateInformation() is the matching host session-restore callback. Recover
// APVTS and custom state, suppress side effects while replacing the ValueTree,
// then republish order, Active flags, and exact deviations to the running DSP.
// ======================================================================================================
void PkDistAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // Host data is untrusted serialized input; getXmlFromBinary returns null
    // for malformed data, in which case the running state is left untouched.
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName (parameters.state.getType()))
    {
        // Read metadata before replacing APVTS: replacement can notify listeners
        // and affect dependent state such as Linear random-mode generation.
        const auto restoredState = juce::ValueTree::fromXml (*xml);
        // Older sessions have no name property; empty means the editor should
        // display its neutral "No preset loaded" placeholder.
        const auto restoredPresetName = restoredState.getProperty (
            "lastLoadedPresetName", juce::String()).toString();
        // Capture custom values before replaceState emits parameter callbacks.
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
                // APVTS parameter children are keyed by their stable internal ID.
                const auto child = restoredState.getChild (childIndex);
                if (child.getProperty ("id").toString() == parameterID)
                {
                    value = static_cast<float> (child.getProperty ("value"));
                    return true;
                }
            }
            return false;
        };

        // Older host states may lack custom order metadata. Prefer the current
        // single index, then translate the former six normalized position values.
        if (! hasRestoredOrder)
        {
            // Prefer the current one-parameter representation. Older sessions
            // used six normalized stage slots and need a compatibility decode.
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
        // Older sessions predate the Filter stage, so absent Active metadata for
        // that stage is interpreted as off after checking the saved format/order.
        std::array<bool, 6> restoredActiveStages { true, true, true, true, true, true };
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            restoredActiveStages[i] = static_cast<bool> (restoredState.getProperty (
                "activeStage" + juce::String (static_cast<int> (i)), true));
        if (isLegacyOrder || ! hasSixStageOrder)
            restoredActiveStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = false;
        std::array<double, 7> restoredFractions {};
        // Parse exact decimal text before replacing the tree; invalid legacy
        // custom properties fall back to neutral deviations, not partial values.
        for (size_t i = 0; i < restoredFractions.size(); ++i)
        {
            const auto encoded = restoredState.getProperty (
                "linearRandomFraction" + juce::String (static_cast<int> (i)), "0").toString();
            if (! parseFiniteDouble (encoded, restoredFractions[i]))
                restoredFractions[i] = 0.0;
        }

        // replaceState synchronizes APVTS and may notify listeners. The guard
        // suppresses dependent effects during replacement; afterward publish
        // custom state explicitly so restored controls cannot regenerate the saved deviations.
        restoringState.store (true, std::memory_order_release);
        // Suppress parameterChanged side effects while APVTS broadcasts this
        // replacement. The explicit republish below is the single handoff to DSP.
        const auto request = randomRequestSequence.fetch_add (1, std::memory_order_acq_rel) + 1;
        randomRequestHandledSequence.store (request, std::memory_order_release);
        parameters.replaceState (restoredState);
        if (isLegacyOrder || ! hasSixStageOrder)
        {
            // Old sessions predate these controls, so install their historical
            // defaults through the host-notifying API after the tree replacement.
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
        // Reapply non-APVTS metadata after parameter restoration so the packed
        // order, Active atomics, and full-precision random fractions agree.
        for (size_t i = 0; i < restoredActiveStages.size(); ++i)
            setActiveStage (i, restoredActiveStages[i]);
        linearRandomMode.store (restoreRandomMode, std::memory_order_release);
        publishRandomFractions (restoredFractions);
        restoringState.store (false, std::memory_order_release);
        enforceCompansionRelease (false);
        setLastLoadedPresetName (restoredPresetName);
    }
}

void PkDistAudioProcessor::setLastLoadedPresetName (const juce::String& name)
{
    {
        const juce::ScopedLock lock (presetNameLock);
        lastLoadedPresetName = name;
    }

    // Update immediately for editor/save callbacks already on JUCE's message
    // thread; host restoration may arrive on another thread, so marshal that
    // case through AsyncUpdater. The processor retains the value either way.
    if (auto* manager = juce::MessageManager::getInstanceWithoutCreating();
        manager != nullptr && manager->isThisTheMessageThread())
        handleAsyncUpdate();
    else
        triggerAsyncUpdate();
}

juce::String PkDistAudioProcessor::getLastLoadedPresetName() const
{
    const juce::ScopedLock lock (presetNameLock);
    return lastLoadedPresetName;
}

void PkDistAudioProcessor::handleAsyncUpdate()
{
    // Query the active editor only on the message thread. If no editor is open,
    // the processor retains the name and a future editor reads it at creation.
    if (auto* editor = dynamic_cast<PkDistAudioProcessorEditor*> (getActiveEditor()))
        editor->setLoadedPresetName (getLastLoadedPresetName());
}

// ======================================================================================================
// createPresetXmlText() is the Save Preset path called by the editor. It writes
// registered host-visible parameters in order, plus Linear mode and seven exact
// deviations that are processor state rather than host parameters.
// ======================================================================================================
juce::String PkDistAudioProcessor::createPresetXmlText()
{
    juce::XmlElement root ("pkdistPreset");
    root.setAttribute ("formatVersion", "1");
    auto parametersElement = std::make_unique<juce::XmlElement> ("parameters");
    // Use AudioProcessor's registration list to preserve host order and each
    // exact visible name; internal APVTS IDs remain separate from preset names.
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

    // Linear mode/fractions are processor state beyond the host parameter list.
    // max_digits10 text preserves each stored double exactly on a reload.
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
    auto textFormat = juce::XmlElement::TextFormat{}.withoutHeader();
    textFormat.newLineChars = "\n";
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         + root.toString (textFormat);
}

// ======================================================================================================
// loadPresetXmlText() is the Load Preset path called by the editor. It validates
// the entire XML into temporary state before applying anything, then reuses
// setStateInformation() to synchronize APVTS, attachments, custom state, and DSP.
// ======================================================================================================
bool PkDistAudioProcessor::loadPresetXmlText (const juce::String& xmlText,
                                              juce::String& errorMessage)
{
    // The parser builds temporary data only. Every early return below occurs
    // before APVTS replacement, so a bad file cannot half-apply to the plug-in.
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

    // Host-visible names identify preset entries; APVTS IDs remain the internal
    // keys used for host automation and session state.
    struct RegisteredParameter
    {
        juce::String hostName;
        juce::String parameterID;
        juce::RangedAudioParameter* parameter = nullptr;
    };
    std::vector<RegisteredParameter> registeredParameters;
    // Build the reverse name-to-ID map from the same live host list used to save.
    for (auto* hostedParameter : getParameters())
        if (auto* parameterWithID = dynamic_cast<juce::AudioProcessorParameterWithID*> (hostedParameter);
            parameterWithID != nullptr)
            if (auto* ranged = parameters.getParameter (parameterWithID->paramID); ranged != nullptr)
                registeredParameters.push_back ({ hostedParameter->getName (128),
                                                  parameterWithID->paramID, ranged });

    // Stage a complete APVTS-shaped tree away from live state. Only after all
    // incoming values pass validation will this tree be applied.
    // Start with current values, then overwrite each required entry as it is
    // validated. This keeps the staged tree in APVTS's expected internal-ID form.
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
    // Map visible names to registered parameters and reject duplicate, unknown,
    // out-of-range, or off-step values before changing the running processor.
    for (auto* item : parameterXml->getChildIterator())
    {
        // XML uses host-visible names for portability/readability; the matching
        // registered record translates that name back to APVTS's stable ID.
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
        // Native values are checked before float conversion, preventing values
        // outside the parameter's domain from being silently clipped by JUCE.
        if (value < range.start || value > range.end
            || value < -static_cast<double> (std::numeric_limits<float>::max())
            || value > static_cast<double> (std::numeric_limits<float>::max()))
            return fail ("A parameter value is outside its supported range: " + hostName);
        // Preset values are native units, unlike host automation's 0..1 values.
        // Validate range and legal snapping before placing the value in staged APVTS state.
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

    // Linear mode and deviations are custom processor state, not host parameters.
    // Validate all seven indexed doubles before applying the preset.
    const auto mode = deviationsXml->getStringAttribute ("mode");
    if (mode != "random" && mode != "twoSegment")
        return fail ("The Linear deviation mode is invalid or missing.");
    if (deviationsXml->getNumChildElements() != 7)
        return fail ("The preset must contain all seven Linear deviations.");
    std::array<double, 7> fractions {};
    std::array<bool, 7> seenDeviations {};
    for (auto* item : deviationsXml->getChildIterator())
    {
        // Index, rather than child order, defines which stored Linear segment
        // receives each exact double fraction.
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

    // Add the metadata expected by the session restore path, then use that one
    // application route so host/UI/DSP state stay synchronized.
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
    // Validation is complete before asking the audio thread to fade. This shared
    // batch path also blocks the worker until all loaded custom state is in place.
    beginRandomizationUpdate (true);
    setStateInformation (stateData.getData(), static_cast<int> (stateData.getSize()));
    endRandomizationUpdate();
    errorMessage.clear();
    return true;
}

// ======================================================================================================
// createPluginFilter() is JUCE's plug-in factory entry point. The VST3 wrapper
// calls it when a host instantiates pkDist, before lifecycle callbacks begin.
// ======================================================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PkDistAudioProcessor();
}
