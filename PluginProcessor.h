#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PkDistDspKernel.h"
#include "TransferCurve.h"

#include <array>
#include <atomic>

// ======================================================================================================
// PluginProcessor.h declares pkDist's AudioProcessor, the object owned by the
// JUCE host for audio callbacks, parameter registration, and session state. The
// editor is a separate view that attaches controls to this processor's APVTS.
// ======================================================================================================

// The host calls processBlock() for audio and the state callbacks for recall;
// createEditor() supplies an optional view. APVTS is the shared parameter model,
// and its raw values are atomics so processBlock() can read them without a UI lock.
static_assert (std::atomic<float>::is_always_lock_free,
               "pkDist requires lock-free float atomics for audio-thread parameter access");
static_assert (std::atomic<uint64_t>::is_always_lock_free,
               "pkDist requires lock-free sequence atomics for snapshot publication");
static_assert (std::atomic<bool>::is_always_lock_free,
               "pkDist requires lock-free bool atomics for snapshot publication");

// ======================================================================================================
// PkDistAudioProcessor joins the JUCE host lifecycle to pkDist's DSP kernel.
// Public parameter/state methods are used by the host and editor; private
// snapshots bridge the worker thread and real-time processBlock callback.
// ======================================================================================================
class PkDistAudioProcessor final : public juce::AudioProcessor,
                                   private juce::AudioProcessorValueTreeState::Listener,
                                   private juce::Thread,
                                   private juce::AsyncUpdater
{
public:
    PkDistAudioProcessor();
    ~PkDistAudioProcessor() override;

    // ======================================================================================================
    // APVTS is JUCE's shared parameter model and serializable ValueTree. Host
    // automation and editor attachments update these same parameter objects.
    // ======================================================================================================
    juce::AudioProcessorValueTreeState parameters;

    // ======================================================================================================
    // JUCE lifecycle/audio callbacks: prepare configures resources, processBlock
    // handles each host audio block, and releaseResources follows playback.
    // ======================================================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    // ======================================================================================================
    // The host creates/destroys the editor separately from the processor, so the
    // audio and parameter state remain available when the view is closed.
    // ======================================================================================================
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

    // ======================================================================================================
    // Host session state uses JUCE's binary-wrapped APVTS tree; .pkdist presets
    // use explicit XML helpers and include the non-parameter Linear deviations.
    // ======================================================================================================
    void getStateInformation (juce::MemoryBlock& destination) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    void setLastLoadedPresetName (const juce::String& name);
    juce::String getLastLoadedPresetName() const;
    juce::String createPresetXmlText();
    bool loadPresetXmlText (const juce::String& xmlText, juce::String& errorMessage);

    // ======================================================================================================
    // Snapshot accessors serve the editor and worker. APVTS values are atomic;
    // prepared curve data is published as a versioned snapshot for audio use.
    // ======================================================================================================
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
    void beginRandomizationUpdate (bool fadeFinalOutput = false) noexcept;
    void endRandomizationUpdate() noexcept;
    float getNormalizationGain() const noexcept;
    float getDspLoad() const noexcept { return dspLoadPercent.load (std::memory_order_relaxed); }

private:
    // ======================================================================================================
    // Worker-only RMS reference settings are kept together because changes here
    // can require a new normalization render without changing the transfer curve.
    // ======================================================================================================
    struct RmsReferenceSettings
    {
        CompansionParameters compansion;
        float dcMix = 0.0f;
        bool oversamplingEnabled = false;
        double sampleRate = 44100.0;
    };

    // ======================================================================================================
    // Internal helpers: register host parameters, react to dependent changes,
    // and exchange snapshots with the worker/audio threads.
    // ======================================================================================================
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    // JUCE::Thread worker: generates Linear random fractions and prepares curve
    // / normalization snapshots away from the real-time audio callback.
    void run() override;
    // APVTS listener callback. It runs when a host or attached GUI control changes
    // a parameter, and updates dependent state (order, bypass, Linear mode, etc.).
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;
    void enforceCompansionRelease (bool attackChanged);
    RmsReferenceSettings getRmsReferenceSettings() const noexcept;
    // Sequence-marked mailbox copies let readers reject a changing snapshot
    // without locking the audio callback.
    void publishNormalizationSnapshot (const TransferCurveParameters& snapshot);
    bool readNormalizationSnapshot (TransferCurveParameters& snapshot, uint64_t& sequence) const;
    // Prepared coefficients cross to processBlock so it need not build curves.
    void publishPreparedSnapshot (const PreparedTransferCurve& snapshot) noexcept;
    bool readPreparedSnapshot (PreparedTransferCurve& snapshot) const noexcept;
    void publishRandomFractions (const std::array<double, 7>& fractions) noexcept;
    bool publishGeneratedRandomFractions (const std::array<float, 7>& fractions,
                                          uint64_t requestSequence) noexcept;
    bool readRandomFractions (std::array<double, 7>& fractions) const noexcept;

    // ======================================================================================================
    // Cached APVTS values and host-order state. Raw pointers refer to APVTS-owned
    // atomics; the packed order exposes all six stages through one atomic read.
    // ======================================================================================================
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

    // ======================================================================================================
    // Cross-thread mailboxes and request flags. Writers publish complete groups;
    // readers check sequence/generation before using the copied values.
    // ======================================================================================================
    std::array<std::atomic<uint64_t>, 42> normalizationMailbox {};
    std::atomic<bool> normalizationMailboxRmsEnabled { false };
    std::atomic<bool> normalizationMailboxLinearRandomMode { false };
    std::atomic<bool> normalizationMailboxTCEnabled { false };
    std::atomic<bool> normalizationMailboxEveryStageEnabled { false };
    // Odd sequence means a writer is publishing; matching even reads form a
    // complete input snapshot for the worker.
    std::atomic<uint64_t> mailboxSequence { 0 };
    // Six stage identities packed into one word so the audio thread never sees
    // a partially changed processing order.
    std::atomic<uint32_t> stageOrderPacked { 0x2c688u };

    // Worker-produced curve coefficients and generation; audio rejects stale data.
    std::array<std::atomic<uint64_t>, 63> preparedMailbox {};
    std::atomic<uint64_t> preparedMailboxSequence { 0 };
    // Gain and sequence are separate so processBlock can reject a valid-looking
    // gain that was calculated for an older curve generation.
    std::atomic<float> computedNormalizationGain { 1.0f };
    std::atomic<uint64_t> computedNormalizationSequence { 0 };
    std::atomic<uint64_t> lastSubmittedSequence { 0 };

    // Linear's mode/fractions are processor state beside APVTS parameters.
    std::atomic<bool> linearRandomMode { false };
    // UI batches defer worker generation until all related slider changes land.
    std::atomic<bool> randomizationBatchActive { false };
    std::atomic<bool> randomizationUpdatePending { false };
    // Preset loads and Randomize All use a monotonically increasing audio-gate
    // request so the kernel can fade down, wait for matching preparation, and fade up.
    std::atomic<uint64_t> finalOutputTransitionSequence { 0 };
    std::atomic<bool> restoringState { false };
    // Correcting Release can notify APVTS recursively; this flag guards that
    // specific correction callback without locking the audio path.
    std::atomic_flag compansionParameterUpdateInProgress = ATOMIC_FLAG_INIT;
    // Request/handled counters coalesce random generation and drop late results.
    std::atomic<uint64_t> randomRequestSequence { 0 };
    std::atomic<uint64_t> randomRequestHandledSequence { 0 };
    std::atomic<uint64_t> randomFractionsSequence { 0 };
    // Each double is stored as its bit pattern in a lock-free integer atomic.
    std::array<std::atomic<uint64_t>, 7> randomFractions {};
    juce::Random randomGenerator;

    PkDistDspKernel dspKernel;
    // hostSampleRate is message/worker diagnostic state; the atomic copy is
    // read by the background RMS renderer without a data race.
    double hostSampleRate = 44100.0;
    std::atomic<double> rmsReferenceSampleRate { 44100.0 };

    std::atomic<float> dspLoadPercent { 0.0f };
    float smoothedDspLoadPercent = 0.0f;

    // Preset display metadata is serialized with host state and guarded because
    // host state callbacks and editor creation may occur on different threads.
    juce::CriticalSection presetNameLock;
    juce::String lastLoadedPresetName;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessor)
};
