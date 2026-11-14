#pragma once

// ======================================================================================================
// SineResponseWorker.h defines the request/result messages and background worker
// used by TransferCurveDisplay. It renders the graph waveform off the message
// thread so editor painting does not run DSP or block UI interaction.
// ======================================================================================================

#include "PkDistDspKernel.h"

#include <juce_events/juce_events.h>

#include <array>

// ======================================================================================================
// Request/result snapshots cross the editor/worker boundary. Generation numbers
// let the editor discard a completed waveform if newer controls were requested.
// ======================================================================================================
struct SineResponseRequest
{
    uint64_t generation = 0;
    double sampleRate = 44100.0;
    PreparedTransferCurve preparedCurve;
    float amount = 0.0f;
    float dcMix = 0.0f;
    bool oversamplingEnabled = false;
    CompansionParameters compansion;
};

struct SineResponseResult
{
    uint64_t generation = 0;
    std::array<float, 513> waveform {};
};

// ======================================================================================================
// SineResponseWorker owns the render thread and a one-request/one-result mailbox.
// The editor submits snapshots, then polls for the latest matching generation.
// ======================================================================================================
class SineResponseWorker final : private juce::Thread
{
public:
    SineResponseWorker();
    ~SineResponseWorker() override;

    void submit (const SineResponseRequest& request);
    bool takeLatestResult (SineResponseResult& result);

private:
    void run() override;
    SineResponseResult render (const SineResponseRequest& request);

    // These mailbox fields are protected only while copying a request/result;
    // render() runs after releasing this lock.
    juce::CriticalSection lock;
    juce::WaitableEvent requestAvailable;
    // One pending slot intentionally coalesces rapid UI edits to the newest view.
    SineResponseRequest pendingRequest;
    uint64_t latestGeneration = 0;
    bool hasPendingRequest = false;
    SineResponseResult completedResult;
    bool hasCompletedResult = false;
    // The worker owns this kernel and its filter/envelope histories. It is
    // independent from the processor's real-time kernel and audio state.
    PkDistDspKernel kernel;
};
