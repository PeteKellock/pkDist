#include "SineResponseWorker.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr size_t waveformPointCount = 513;
constexpr int samplesPerCycle = 256;
constexpr int renderBlockSize = 256;
}

SineResponseWorker::SineResponseWorker()
    : juce::Thread ("pkDist sine response renderer")
{
    startThread();
}

SineResponseWorker::~SineResponseWorker()
{
    signalThreadShouldExit();
    requestAvailable.signal();
    stopThread (-1);
}

void SineResponseWorker::submit (const SineResponseRequest& request)
{
    {
        const juce::ScopedLock scopedLock (lock);
        pendingRequest = request;
        latestGeneration = request.generation;
        hasPendingRequest = true;
    }
    requestAvailable.signal();
}

bool SineResponseWorker::takeLatestResult (SineResponseResult& result)
{
    const juce::ScopedLock scopedLock (lock);
    if (! hasCompletedResult)
        return false;

    result = completedResult;
    hasCompletedResult = false;
    return true;
}

void SineResponseWorker::run()
{
    while (! threadShouldExit())
    {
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
                completedResult = result;
                hasCompletedResult = true;
            }
        }
    }
}

SineResponseResult SineResponseWorker::render (const SineResponseRequest& request)
{
    SineResponseResult result;
    result.generation = request.generation;

    auto targets = PkDistDspTargets {};
    targets.curve = request.preparedCurve.parameters;
    targets.preparedCurve = request.preparedCurve;
    targets.amount = request.amount;
    targets.normalizationGain = static_cast<float> (request.preparedCurve.rmsGain);
    targets.dcMix = request.dcMix;
    targets.oversamplingEnabled = request.oversamplingEnabled;
    targets.compansion = request.compansion;

    const auto sampleRate = request.sampleRate > 0.0 ? request.sampleRate : 44100.0;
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
    const auto slowestTimeConstant = std::max ({ dcFilterTimeConstant,
        attackTimeConstant, releaseTimeConstant, parameterAndGainSmoothingSeconds,
        filterSettlingTime });
    const auto settlingSamples = settlingTimeConstants * slowestTimeConstant * sampleRate;
    const auto settlingCycles = static_cast<size_t> (
        std::ceil (settlingSamples / static_cast<double> (samplesPerCycle)));
    const auto warmupSamples = settlingCycles * static_cast<size_t> (samplesPerCycle);
    const auto totalSamples = warmupSamples + waveformPointCount;

    juce::AudioBuffer<float> buffer (2, renderBlockSize);
    auto sampleOffset = size_t { 0 };
    while (sampleOffset < totalSamples)
    {
        const auto chunkSize = juce::jmin (static_cast<size_t> (renderBlockSize),
                                           totalSamples - sampleOffset);
        for (size_t i = 0; i < chunkSize; ++i)
        {
            const auto inputIndex = sampleOffset + i;
            const auto waveInput = static_cast<float> (std::sin (
                twoPi * static_cast<double> (inputIndex) / samplesPerCycle));
            buffer.setSample (0, static_cast<int> (i), waveInput);
            buffer.setSample (1, static_cast<int> (i), waveInput);
        }

        auto activeBuffer = buffer.getArrayOfWritePointers();
        juce::AudioBuffer<float> block (activeBuffer, 2, static_cast<int> (chunkSize));
        kernel.process (block, 2, targets);

        for (size_t i = 0; i < chunkSize; ++i)
        {
            const auto inputIndex = sampleOffset + i;
            if (inputIndex >= warmupSamples)
            {
                const auto outputIndex = inputIndex - warmupSamples;
                if (outputIndex < result.waveform.size())
                    result.waveform[outputIndex] = buffer.getSample (0, static_cast<int> (i));
            }
        }

        sampleOffset += chunkSize;
    }

    return result;
}
