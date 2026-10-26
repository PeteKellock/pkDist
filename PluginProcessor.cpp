#include "PluginProcessor.h"
#include "PluginEditor.h"

PkDistAudioProcessor::PkDistAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "PARAMETERS", createParameterLayout()),
      amountParameter (parameters.getRawParameterValue ("amount")),
      modeParameter (parameters.getRawParameterValue ("mode"))
{
}

juce::AudioProcessorValueTreeState::ParameterLayout PkDistAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "amount", 1 }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 1.0f }, 0.0f));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "mode", 1 }, "Mode",
        juce::StringArray { "Soft Clipping", "Hard Clipping" }, 0));
    return layout;
}

void PkDistAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (sampleRate, samplesPerBlock);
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
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const auto amount = amountParameter->load (std::memory_order_relaxed);
    const auto mode = static_cast<int> (modeParameter->load (std::memory_order_relaxed));

    if (amount > 0.0f)
    {
        const auto numSamples = buffer.getNumSamples();

        if (mode == 1)
        {
            const auto drive = std::pow (64.0f, amount);

            for (auto channel = 0; channel < getTotalNumInputChannels(); ++channel)
            {
                auto* samples = buffer.getWritePointer (channel);

                for (auto sample = 0; sample < numSamples; ++sample)
                {
                    const auto dry = samples[sample];
                    const auto wet = 0.35f * juce::jlimit (-1.0f, 1.0f, drive * dry);
                    samples[sample] = dry + amount * (wet - dry);
                }
            }
        }
        else
        {
            const auto drive = 1.0f + 9.0f * amount;

            for (auto channel = 0; channel < getTotalNumInputChannels(); ++channel)
            {
                auto* samples = buffer.getWritePointer (channel);

                for (auto sample = 0; sample < numSamples; ++sample)
                {
                    const auto dry = samples[sample];
                    const auto wet = std::tanh (drive * dry) / drive;
                    samples[sample] = dry + amount * (wet - dry);
                }
            }
        }
    }

    for (auto channel = getTotalNumInputChannels();
         channel < getTotalNumOutputChannels();
         ++channel)
        buffer.clear (channel, 0, buffer.getNumSamples());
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
