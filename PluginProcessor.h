#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PkDistDspKernel.h"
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
                                   private juce::AudioProcessorValueTreeState::Listener,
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
    juce::AudioProcessorParameter* getBypassParameter() const override;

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
    juce::String createPresetXmlText();
    bool loadPresetXmlText (const juce::String& xmlText, juce::String& errorMessage);

    TransferCurveParameters getTransferCurveParameters() const;
    TransferCurveStageOrder getTransferCurveStageOrder() const noexcept;
    bool setTransferCurveStageOrder (const TransferCurveStageOrder& order) noexcept;
    std::array<bool, 6> getActiveStages() const noexcept;
    bool setActiveStage (size_t stageIndex, bool active) noexcept;
    PreparedTransferCurve getPreparedTransferCurve() const noexcept;
    void setLinearCurveMode (LinearCurveMode mode) noexcept;
    void setLinearRandomFractions (const std::array<float, 7>& fractions) noexcept;
    void setLinearRandomFractions (const std::array<double, 7>& fractions) noexcept;
    void resetLinearRandomFractions() noexcept;
    void beginRandomizationUpdate() noexcept;
    void endRandomizationUpdate() noexcept;
    float getNormalizationGain() const noexcept;
    float getDspLoad() const noexcept { return dspLoadPercent.load (std::memory_order_relaxed); }

private:
    struct RmsReferenceSettings
    {
        CompansionParameters compansion;
        float dcMix = 0.0f;
        bool oversamplingEnabled = false;
        double sampleRate = 44100.0;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void run() override;
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void enforceCompansionRelease (bool attackChanged);
    RmsReferenceSettings getRmsReferenceSettings() const noexcept;
    void publishNormalizationSnapshot (const TransferCurveParameters& snapshot);
    bool readNormalizationSnapshot (TransferCurveParameters& snapshot, uint64_t& sequence) const;
    void publishPreparedSnapshot (const PreparedTransferCurve& snapshot) noexcept;
    bool readPreparedSnapshot (PreparedTransferCurve& snapshot) const noexcept;
    void publishRandomFractions (const std::array<double, 7>& fractions) noexcept;
    bool publishGeneratedRandomFractions (const std::array<float, 7>& fractions,
                                          uint64_t requestSequence) noexcept;
    bool readRandomFractions (std::array<double, 7>& fractions) const noexcept;

    std::atomic<float>* amountParameter = nullptr;
    class InvertedBypassParameter;
    std::unique_ptr<InvertedBypassParameter> invertedBypassParameter;
    std::atomic<float>* pluginOnParameter = nullptr;
    std::array<std::atomic<float>*, 19> curveParameters {};
    std::array<std::atomic<float>*, 4> linearParameters {};
    std::array<std::atomic<float>*, 6> activeStageParameters {};
    juce::RangedAudioParameter* stageOrderParameter = nullptr;
    std::atomic<float>* rmsNormalizeParameter = nullptr;
    std::atomic<float>* removeDcParameter = nullptr;
    std::atomic<float>* oversamplingParameter = nullptr;
    std::atomic<float>* normalizeTCParameter = nullptr;
    std::atomic<float>* normalizeEveryStageParameter = nullptr;
    std::atomic<float>* levelIndependenceParameter = nullptr;
    std::atomic<float>* compansionAttackParameter = nullptr;
    std::atomic<float>* compansionReleaseParameter = nullptr;

    std::array<std::atomic<uint64_t>, 42> normalizationMailbox {};
    std::atomic<bool> normalizationMailboxRmsEnabled { false };
    std::atomic<bool> normalizationMailboxLinearRandomMode { false };
    std::atomic<bool> normalizationMailboxTCEnabled { false };
    std::atomic<bool> normalizationMailboxEveryStageEnabled { false };
    std::atomic<uint64_t> mailboxSequence { 0 };
    std::atomic<uint32_t> stageOrderPacked { 0x2c688u };

    std::array<std::atomic<uint64_t>, 63> preparedMailbox {};
    std::atomic<uint64_t> preparedMailboxSequence { 0 };
    std::atomic<float> computedNormalizationGain { 1.0f };
    std::atomic<uint64_t> computedNormalizationSequence { 0 };
    std::atomic<uint64_t> lastSubmittedSequence { 0 };

    std::atomic<bool> linearRandomMode { false };
    std::atomic<bool> randomizationBatchActive { false };
    std::atomic<bool> randomizationUpdatePending { false };
    std::atomic<bool> restoringState { false };
    std::atomic_flag compansionParameterUpdateInProgress = ATOMIC_FLAG_INIT;
    std::atomic<uint64_t> randomRequestSequence { 0 };
    std::atomic<uint64_t> randomRequestHandledSequence { 0 };
    std::atomic<uint64_t> randomFractionsSequence { 0 };
    std::array<std::atomic<uint64_t>, 7> randomFractions {};
    juce::Random randomGenerator;

    PkDistDspKernel dspKernel;
    double hostSampleRate = 44100.0;
    std::atomic<double> rmsReferenceSampleRate { 44100.0 };

    std::atomic<float> dspLoadPercent { 0.0f };
    float smoothedDspLoadPercent = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessor)
};
