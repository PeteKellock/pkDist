#pragma once

#include "PkDistDspKernel.h"

#include <juce_events/juce_events.h>

#include <array>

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

    juce::CriticalSection lock;
    juce::WaitableEvent requestAvailable;
    SineResponseRequest pendingRequest;
    uint64_t latestGeneration = 0;
    bool hasPendingRequest = false;
    SineResponseResult completedResult;
    bool hasCompletedResult = false;
    PkDistDspKernel kernel;
};
