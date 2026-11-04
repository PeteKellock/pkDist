#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <chrono>
#include <cstring>

namespace
{
constexpr std::array<const char*, 15> curveParameterIDs
    { "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase", "clipAmount",
      "threshold", "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal",
      "expLogMix" };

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
        && sameFloat (a.clippingAmount, b.clippingAmount)
        && sameFloat (a.threshold, b.threshold)
        && sameFloat (a.singleCurve, b.singleCurve)
        && sameFloat (a.splitCurve, b.splitCurve)
        && sameFloat (a.upperHalfReversal, b.upperHalfReversal)
        && sameFloat (a.lowerHalfReversal, b.lowerHalfReversal)
        && sameFloat (a.expLogMix, b.expLogMix)
        && a.rmsNormalize == b.rmsNormalize;
}

std::array<float, 15> getCurveValues (const TransferCurveParameters& p)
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

}

PkDistAudioProcessor::PkDistAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("pkDist RMS normalization"),
      parameters (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = parameters.getRawParameterValue ("amount");
    rmsNormalizeParameter = parameters.getRawParameterValue ("rmsNormalize");
    removeDcParameter = parameters.getRawParameterValue ("removeDc");
    oversamplingParameter = parameters.getRawParameterValue ("oversampling4x");

    for (size_t i = 0; i < curveParameterIDs.size(); ++i)
        curveParameters[i] = parameters.getRawParameterValue (curveParameterIDs[i]);

    startThread();
}

PkDistAudioProcessor::~PkDistAudioProcessor()
{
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

    addFloat ("a2", "a2", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a3", "a3", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a4", "a4", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a5", "a5", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("depth", "Depth D", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("frequency", "Frequency F", 0.0f, 10.0f, 0.05f, 0.0f);
    addFloat ("phase", "Phase (degrees)", 0.0f, 180.0f, 1.0f, 0.0f);
    addFloat ("clipAmount", "Clipping amount C", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("threshold", "Clip threshold R", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a1", "a1", -1.0f, 1.0f, 0.01f, 1.0f);
    addFloat ("singleCurve", "Single Curve", -20.0f, 20.0f, 0.05f, 0.0f);
    addFloat ("splitCurve", "Split Curve", -20.0f, 20.0f, 0.05f, 0.0f);
    addFloat ("upperHalfReversal", "Upper Half Reversal", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("lowerHalfReversal", "Lower Half Reversal", 0.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("expLogMix", "Exponential/Log", 0.0f, 1.0f, 0.01f, 0.0f);
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "rmsNormalize", 1 }, "Normalize (RMS)", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "removeDc", 1 }, "Remove DC Offset", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "oversampling4x", 1 }, "Oversampling 4×", false));
    return layout;
}

void PkDistAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    hostSampleRate = sampleRate;
    PkDistDspTargets initialTargets;
    initialTargets.curve = getTransferCurveParameters();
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

void PkDistAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages)
{
    const auto processingStart = std::chrono::steady_clock::now();
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const auto snapshot = getTransferCurveParameters();
    if (! hasSubmittedSnapshot || ! sameCurveParameters (snapshot, lastSubmittedSnapshot))
    {
        publishNormalizationSnapshot (snapshot);
        lastSubmittedSnapshot = snapshot;
        hasSubmittedSnapshot = true;
    }

    auto normalizationTarget = 1.0f;
    if (snapshot.rmsNormalize)
    {
        const auto resultSequence = computedNormalizationSequence.load (std::memory_order_acquire);
        if (resultSequence != 0 && resultSequence == lastSubmittedSequence)
            normalizationTarget = computedNormalizationGain.load (std::memory_order_relaxed);
        else
            normalizationTarget = dspKernel.getNormalizationGainTarget();
    }

    PkDistDspTargets targets;
    targets.curve = snapshot;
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
    p.rmsNormalize = rmsNormalizeParameter->load (std::memory_order_relaxed) >= 0.5f;
    return p;
}

float PkDistAudioProcessor::getNormalizationGain() const noexcept
{
    return computedNormalizationGain.load (std::memory_order_acquire);
}

void PkDistAudioProcessor::publishNormalizationSnapshot (const TransferCurveParameters& p)
{
    const auto oddSequence = mailboxSequence.load (std::memory_order_seq_cst) + 1;
    mailboxSequence.store (oddSequence, std::memory_order_seq_cst);

    const auto values = getCurveValues (p);
    for (size_t i = 0; i < values.size(); ++i)
        normalizationMailbox[i].store (values[i], std::memory_order_seq_cst);
    normalizationMailboxRmsEnabled.store (p.rmsNormalize, std::memory_order_seq_cst);
    const auto evenSequence = oddSequence + 1;
    lastSubmittedSequence = evenSequence;
    mailboxSequence.store (evenSequence, std::memory_order_seq_cst);
}

bool PkDistAudioProcessor::readNormalizationSnapshot (TransferCurveParameters& p,
                                                       uint64_t& sequence) const
{
    const auto before = mailboxSequence.load (std::memory_order_seq_cst);
    if (before == 0 || (before & 1u) != 0)
        return false;

    std::array<float, 15> values {};
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = normalizationMailbox[i].load (std::memory_order_seq_cst);
    const auto rmsEnabled = normalizationMailboxRmsEnabled.load (std::memory_order_seq_cst);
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
    p.rmsNormalize = rmsEnabled;
    sequence = after;
    return true;
}

void PkDistAudioProcessor::run()
{
    auto lastCalculatedSequence = uint64_t { 0 };

    while (! threadShouldExit())
    {
        wait (5);
        TransferCurveParameters snapshot;
        uint64_t sequence = 0;
        if (! readNormalizationSnapshot (snapshot, sequence) || sequence == lastCalculatedSequence)
            continue;

        const auto gain = calculateTransferCurveGain (snapshot);
        if (mailboxSequence.load (std::memory_order_seq_cst) == sequence)
        {
            computedNormalizationGain.store (static_cast<float> (gain), std::memory_order_relaxed);
            computedNormalizationSequence.store (sequence, std::memory_order_release);
            lastCalculatedSequence = sequence;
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
    const auto state = parameters.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destination);
}

void PkDistAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName (parameters.state.getType()))
        parameters.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PkDistAudioProcessor();
}
