#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <chrono>
#include <cstring>

namespace
{
constexpr std::array<const char*, 13> curveParameterIDs
    { "a2", "a3", "a4", "a5", "depth", "frequency", "phase", "clipAmount", "threshold",
      "a1", "a6", "a7", "a8" };

bool sameCurveParameters (const TransferCurveParameters& a, const TransferCurveParameters& b)
{
    const auto sameFloat = [] (double left, double right)
    {
        return std::memcmp (&left, &right, sizeof (double)) == 0;
    };

    return sameFloat (a.a1, b.a1) && sameFloat (a.a2, b.a2) && sameFloat (a.a3, b.a3)
        && sameFloat (a.a4, b.a4) && sameFloat (a.a5, b.a5)
        && sameFloat (a.a6, b.a6) && sameFloat (a.a7, b.a7) && sameFloat (a.a8, b.a8)
        && sameFloat (a.depth, b.depth) && sameFloat (a.frequency, b.frequency)
        && sameFloat (a.phaseDegrees, b.phaseDegrees)
        && sameFloat (a.clippingAmount, b.clippingAmount)
        && sameFloat (a.threshold, b.threshold)
        && a.rmsNormalize == b.rmsNormalize;
}

std::array<float, 13> getCurveValues (const TransferCurveParameters& p)
{
    return { static_cast<float> (p.a2), static_cast<float> (p.a3),
             static_cast<float> (p.a4), static_cast<float> (p.a5),
             static_cast<float> (p.depth), static_cast<float> (p.frequency),
             static_cast<float> (p.phaseDegrees), static_cast<float> (p.clippingAmount),
             static_cast<float> (p.threshold), static_cast<float> (p.a1),
             static_cast<float> (p.a6), static_cast<float> (p.a7), static_cast<float> (p.a8) };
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
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "rmsNormalize", 1 }, "Normalize (RMS)", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "removeDc", 1 }, "Remove DC Offset", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "oversampling4x", 1 }, "Oversampling 4×", false));
    addFloat ("a6", "a6", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a7", "a7", -1.0f, 1.0f, 0.01f, 0.0f);
    addFloat ("a8", "a8", -1.0f, 1.0f, 0.01f, 0.0f);
    return layout;
}

void PkDistAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    hostSampleRate = sampleRate;
    const auto smoothingSeconds = 0.02;

    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        smoothedCurveParameters[i].reset (sampleRate, smoothingSeconds);
        smoothedCurveParameters[i].setCurrentAndTargetValue (curveParameters[i]->load());
    }

    smoothedAmount.reset (sampleRate, smoothingSeconds);
    smoothedAmount.setCurrentAndTargetValue (amountParameter->load());
    smoothedNormalizationGain.reset (sampleRate, smoothingSeconds);
    smoothedNormalizationGain.setCurrentAndTargetValue (1.0f);
    smoothedDcMix.reset (sampleRate, smoothingSeconds);
    smoothedDcMix.setCurrentAndTargetValue (removeDcParameter->load());

    oversamplingMix.reset (sampleRate, 0.015);
    oversamplingMix.setCurrentAndTargetValue (oversamplingParameter->load() >= 0.5f ? 1.0f : 0.0f);
    for (size_t i = 0; i < oversampledCurveSmoothers.size(); ++i)
    {
        oversampledCurveSmoothers[i].reset (sampleRate * 4.0, smoothingSeconds);
        oversampledCurveSmoothers[i].setCurrentAndTargetValue (curveParameters[i]->load());
    }

    preparedBlockSize = juce::jmax (1, samplesPerBlock);
    oversampler.initProcessing (static_cast<size_t> (preparedBlockSize));
    fixedLatencySamples = juce::roundToInt (oversampler.getLatencyInSamples());
    setLatencySamples (fixedLatencySamples);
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
    smoothedDspLoadPercent = 0.0f;
    dspLoadPercent.store (0.0f, std::memory_order_relaxed);

    previousDcInput.fill (0.0f);
    previousDcOutput.fill (0.0f);
    const auto safeSampleRate = juce::jmax (1.0, sampleRate);
    dcFilterCoefficient = static_cast<float> (std::exp (-2.0 * std::acos (-1.0) * 5.0 / safeSampleRate));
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

    const auto curveTargets = getCurveValues (snapshot);
    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        smoothedCurveParameters[i].setTargetValue (curveTargets[i]);
        oversampledCurveSmoothers[i].setTargetValue (curveTargets[i]);
    }

    smoothedAmount.setTargetValue (amountParameter->load (std::memory_order_relaxed));
    smoothedDcMix.setTargetValue (removeDcParameter->load (std::memory_order_relaxed));
    const auto oversamplingEnabled = oversamplingParameter->load (std::memory_order_relaxed) >= 0.5f;
    oversamplingMix.setTargetValue (oversamplingEnabled ? 1.0f : 0.0f);

    auto normalizationTarget = 1.0f;
    if (snapshot.rmsNormalize)
    {
        const auto resultSequence = computedNormalizationSequence.load (std::memory_order_acquire);
        if (resultSequence != 0 && resultSequence == lastSubmittedSequence)
            normalizationTarget = computedNormalizationGain.load (std::memory_order_relaxed);
        else
            normalizationTarget = smoothedNormalizationGain.getTargetValue();
    }
    smoothedNormalizationGain.setTargetValue (normalizationTarget);

    const auto numSamples = buffer.getNumSamples();
    const auto inputChannels = getTotalNumInputChannels();
    const auto oversamplingActive = oversamplingEnabled || oversamplingMix.getCurrentValue() > 0.0f;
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
                highRateParameters.a2 = oversampledCurveSmoothers[0].getNextValue();
                highRateParameters.a3 = oversampledCurveSmoothers[1].getNextValue();
                highRateParameters.a4 = oversampledCurveSmoothers[2].getNextValue();
                highRateParameters.a5 = oversampledCurveSmoothers[3].getNextValue();
                highRateParameters.depth = oversampledCurveSmoothers[4].getNextValue();
                highRateParameters.frequency = oversampledCurveSmoothers[5].getNextValue();
                highRateParameters.phaseDegrees = oversampledCurveSmoothers[6].getNextValue();
                highRateParameters.clippingAmount = oversampledCurveSmoothers[7].getNextValue();
                highRateParameters.threshold = oversampledCurveSmoothers[8].getNextValue();
                highRateParameters.a1 = oversampledCurveSmoothers[9].getNextValue();
                highRateParameters.a6 = oversampledCurveSmoothers[10].getNextValue();
                highRateParameters.a7 = oversampledCurveSmoothers[11].getNextValue();
                highRateParameters.a8 = oversampledCurveSmoothers[12].getNextValue();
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
            // Keep the oversampled parameter ramps in step so enabling remains smooth.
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
            current.a2 = smoothedCurveParameters[0].getNextValue();
            current.a3 = smoothedCurveParameters[1].getNextValue();
            current.a4 = smoothedCurveParameters[2].getNextValue();
            current.a5 = smoothedCurveParameters[3].getNextValue();
            current.depth = smoothedCurveParameters[4].getNextValue();
            current.frequency = smoothedCurveParameters[5].getNextValue();
            current.phaseDegrees = smoothedCurveParameters[6].getNextValue();
            current.clippingAmount = smoothedCurveParameters[7].getNextValue();
            current.threshold = smoothedCurveParameters[8].getNextValue();
            current.a1 = smoothedCurveParameters[9].getNextValue();
            current.a6 = smoothedCurveParameters[10].getNextValue();
            current.a7 = smoothedCurveParameters[11].getNextValue();
            current.a8 = smoothedCurveParameters[12].getNextValue();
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
    if (! oversamplingEnabled && oversamplingMix.getCurrentValue() <= 0.0f && oversamplingActive)
        oversampler.reset();
}

TransferCurveParameters PkDistAudioProcessor::getTransferCurveParameters() const
{
    TransferCurveParameters p;
    p.a2 = curveParameters[0]->load (std::memory_order_relaxed);
    p.a3 = curveParameters[1]->load (std::memory_order_relaxed);
    p.a4 = curveParameters[2]->load (std::memory_order_relaxed);
    p.a5 = curveParameters[3]->load (std::memory_order_relaxed);
    p.depth = curveParameters[4]->load (std::memory_order_relaxed);
    p.frequency = curveParameters[5]->load (std::memory_order_relaxed);
    p.phaseDegrees = curveParameters[6]->load (std::memory_order_relaxed);
    p.clippingAmount = curveParameters[7]->load (std::memory_order_relaxed);
    p.threshold = curveParameters[8]->load (std::memory_order_relaxed);
    p.a1 = curveParameters[9]->load (std::memory_order_relaxed);
    p.a6 = curveParameters[10]->load (std::memory_order_relaxed);
    p.a7 = curveParameters[11]->load (std::memory_order_relaxed);
    p.a8 = curveParameters[12]->load (std::memory_order_relaxed);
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

    std::array<float, 13> values {};
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = normalizationMailbox[i].load (std::memory_order_seq_cst);
    const auto rmsEnabled = normalizationMailboxRmsEnabled.load (std::memory_order_seq_cst);
    const auto after = mailboxSequence.load (std::memory_order_seq_cst);
    if (before != after || (after & 1u) != 0)
        return false;

    p.a2 = values[0];
    p.a3 = values[1];
    p.a4 = values[2];
    p.a5 = values[3];
    p.depth = values[4];
    p.frequency = values[5];
    p.phaseDegrees = values[6];
    p.clippingAmount = values[7];
    p.threshold = values[8];
    p.a1 = values[9];
    p.a6 = values[10];
    p.a7 = values[11];
    p.a8 = values[12];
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
