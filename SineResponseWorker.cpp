#include "SineResponseWorker.h"

#include <algorithm>
#include <cmath>

// ======================================================================================================
// SineResponseWorker.cpp renders the editor's two-cycle response graph using a
// private PkDistDspKernel. Requests and results are exchanged with the message
// thread; audio processing never calls this worker.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Fixed render dimensions shared with TransferCurveDisplay's 513-point plot.
    // ======================================================================================================
    constexpr size_t waveformPointCount = 513;
    constexpr int samplesPerCycle = 256;
    constexpr int renderBlockSize = 256;
} // namespace

// ======================================================================================================
// Worker lifecycle and mailbox methods: construction starts JUCE's background
// thread, destruction wakes and joins it, and submit/takeLatestResult transfer
// generation-tagged snapshots under a short lock on the non-audio UI side.
// ======================================================================================================
SineResponseWorker::SineResponseWorker()
    : juce::Thread ("pkDist sine response renderer")
{
    startThread();
}

SineResponseWorker::~SineResponseWorker()
{
    // Wake a thread blocked on the event before joining it; stopThread waits
    // until render() has exited so the kernel is not destroyed while in use.
    signalThreadShouldExit();
    requestAvailable.signal();
    stopThread (-1);
}

void SineResponseWorker::submit (const SineResponseRequest& request)
{
    {
        // Replace any waiting request with the newest one. The generation token
        // prevents an older in-flight render from overwriting a newer result.
        const juce::ScopedLock scopedLock (lock);
        pendingRequest = request;
        latestGeneration = request.generation;
        hasPendingRequest = true;
    }
    requestAvailable.signal();
}

bool SineResponseWorker::takeLatestResult (SineResponseResult& result)
{
    // The editor calls this from its timer on the message thread. The short
    // lock protects only the result copy, never the render itself.
    const juce::ScopedLock scopedLock (lock);
    if (! hasCompletedResult)
        return false;

    result = completedResult;
    // Consume the single result slot so the next poll does not redraw the same
    // generation repeatedly.
    hasCompletedResult = false;
    return true;
}

// ======================================================================================================
// run() is called by juce::Thread. It takes the newest pending request, renders
// outside the lock, and publishes only if no newer generation arrived meanwhile.
// ======================================================================================================
void SineResponseWorker::run()
{
    while (! threadShouldExit())
    {
        // Waiting on the signal sleeps when there is no graph work; unlike a
        // polling timer this worker consumes no periodic CPU while idle.
        requestAvailable.wait (-1);
        if (threadShouldExit())
            break;

        SineResponseRequest request;
        {
            const juce::ScopedLock scopedLock (lock);
            if (! hasPendingRequest)
                continue;
            request = pendingRequest;
            hasPendingRequest = false;
        }

        auto result = render (request);
        {
            const juce::ScopedLock scopedLock (lock);
            if (! threadShouldExit() && request.generation == latestGeneration)
            {
                // A newer edit may arrive during rendering. Publish only a
                // result the editor still considers current.
                completedResult = result;
                hasCompletedResult = true;
            }
        }
    }
}

// ======================================================================================================
// render() prepares the kernel, warms its state for the slowest filter/envelope
// time constant, then captures 513 points spanning two sine cycles for the graph.
// ======================================================================================================
SineResponseResult SineResponseWorker::render (const SineResponseRequest& request)
{
    SineResponseResult result;
    result.generation = request.generation;

    // Requests contain a value snapshot, not references to live GUI/processor
    // state, so the worker can safely render after the UI has moved on.
    auto targets = PkDistDspTargets {};
    targets.curve = request.preparedCurve.parameters;
    targets.preparedCurve = request.preparedCurve;
    targets.amount = request.amount;
    targets.normalizationGain = static_cast<float> (request.preparedCurve.rmsGain);
    targets.dcMix = request.dcMix;
    targets.oversamplingEnabled = request.oversamplingEnabled;
    targets.compansion = request.compansion;

    const auto sampleRate = request.sampleRate > 0.0 ? request.sampleRate : 44100.0;
    // The editor can exist before the host calls prepareToPlay; use a sane
    // display rate until a valid host rate is available.
    kernel.prepare (sampleRate, renderBlockSize, 2, targets);

    const auto twoPi = 2.0 * std::acos (-1.0);
    constexpr double settlingTimeConstants = 20.0;
    constexpr double dcCutoffHz = 5.0;
    constexpr double parameterAndGainSmoothingSeconds = 0.02;
    const auto dcFilterTimeConstant = 1.0 / (twoPi * dcCutoffHz);
    const auto attackTimeConstant = std::max (
        0.0, request.compansion.attackMilliseconds * 0.001);
    const auto releaseTimeConstant = std::max (
        0.0, request.compansion.releaseMilliseconds * 0.001);
    const auto filterOrder = std::clamp (
        request.preparedCurve.parameters.filterSlopeDbPerOctave / 6, 1, 8);
    const auto filterCutoff = std::clamp (
        request.preparedCurve.parameters.filterCutoffHz, 5.0, sampleRate * 0.45);
    const auto filterSettlingTime = 1.0 / (twoPi * filterCutoff
        * std::sin (std::acos (-1.0) / (2.0 * filterOrder)));
    // Warm up by twenty times the slowest relevant time constant so the plot
    // starts after DC, filter, envelope, and smoothing startup transients.
    const auto slowestTimeConstant = std::max ({ dcFilterTimeConstant,
        attackTimeConstant, releaseTimeConstant, parameterAndGainSmoothingSeconds,
        filterSettlingTime });
    const auto settlingSamples = settlingTimeConstants * slowestTimeConstant * sampleRate;
    const auto settlingCycles = static_cast<size_t> (
        std::ceil (settlingSamples / static_cast<double> (samplesPerCycle)));
    const auto warmupSamples = settlingCycles * static_cast<size_t> (samplesPerCycle);
    // Round warm-up to complete input cycles so capture begins at a repeatable
    // phase, independent of how many fixed-size render blocks were needed.
    const auto totalSamples = warmupSamples + waveformPointCount;

    juce::AudioBuffer<float> buffer (2, renderBlockSize);
    auto sampleOffset = size_t { 0 };
    // Render in fixed scratch-buffer blocks. Only samples after warm-up are
    // copied into the 513-point result returned to TransferCurveDisplay.
    while (sampleOffset < totalSamples)
    {
        const auto chunkSize = juce::jmin (static_cast<size_t> (renderBlockSize),
                                           totalSamples - sampleOffset);
        for (size_t i = 0; i < chunkSize; ++i)
        {
            const auto inputIndex = sampleOffset + i;
            // Both channels receive the same periodic signal; this graph is a
            // transfer response view, not a stereo-width measurement.
            const auto waveInput = static_cast<float> (std::sin (
                twoPi * static_cast<double> (inputIndex) / samplesPerCycle));
            buffer.setSample (0, static_cast<int> (i), waveInput);
            buffer.setSample (1, static_cast<int> (i), waveInput);
        }

        auto activeBuffer = buffer.getArrayOfWritePointers();
        // This lightweight AudioBuffer view exposes only the active prefix of
        // the scratch storage to the kernel, avoiding a per-block sample copy.
        juce::AudioBuffer<float> block (activeBuffer, 2, static_cast<int> (chunkSize));
        kernel.process (block, 2, targets);

        for (size_t i = 0; i < chunkSize; ++i)
        {
            const auto inputIndex = sampleOffset + i;
            if (inputIndex >= warmupSamples)
            {
                const auto outputIndex = inputIndex - warmupSamples;
                // Keep exactly the post-settling window; result storage is fixed
                // at the plot's 513 horizontal sample positions.
                if (outputIndex < result.waveform.size())
                    result.waveform[outputIndex] = buffer.getSample (0, static_cast<int> (i));
            }
        }

        sampleOffset += chunkSize;
    }

    return result;
}
