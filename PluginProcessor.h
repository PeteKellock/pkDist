#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "TransferCurve.h"

#include <array>
#include <atomic>

static_assert (std::atomic<float>::is_always_lock_free,
               "pkDist requires lock-free float atomics for audio-thread parameter access");
static_assert (std::atomic<uint64_t>::is_always_lock_free,
               "pkDist requires lock-free sequence atomics for snapshot publication");
static_assert (std::atomic<bool>::is_always_lock_free,
               "pkDist requires lock-free bool atomics for snapshot publication");

class PkDistAudioProcessor final : public juce::AudioProcessor,
                                   private juce::Thread
{
public:
    PkDistAudioProcessor();
    ~PkDistAudioProcessor() override;

    juce::AudioProcessorValueTreeState parameters;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destination) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    TransferCurveParameters getTransferCurveParameters() const;
    float getNormalizationGain() const noexcept;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void run() override;
    void publishNormalizationSnapshot (const TransferCurveParameters& snapshot);
    bool readNormalizationSnapshot (TransferCurveParameters& snapshot, uint64_t& sequence) const;

    std::atomic<float>* amountParameter = nullptr;
    std::array<std::atomic<float>*, 10> curveParameters {};
    std::atomic<float>* rmsNormalizeParameter = nullptr;
    std::atomic<float>* removeDcParameter = nullptr;

    std::array<std::atomic<float>, 10> normalizationMailbox {};
    std::atomic<bool> normalizationMailboxRmsEnabled { false };
    std::atomic<uint64_t> mailboxSequence { 0 };
    std::atomic<float> computedNormalizationGain { 1.0f };
    std::atomic<uint64_t> computedNormalizationSequence { 0 };
    TransferCurveParameters lastSubmittedSnapshot;
    bool hasSubmittedSnapshot = false;
    uint64_t lastSubmittedSequence = 0;

    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 10> smoothedCurveParameters;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedNormalizationGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDcMix;

    std::array<float, 2> previousDcInput {};
    std::array<float, 2> previousDcOutput {};
    float dcFilterCoefficient = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessor)
};
