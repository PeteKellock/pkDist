#include "../PluginProcessor.h"
#include "../SineResponseWorker.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

// ======================================================================================================
// Checks the shared sinusoid DSP calculations and their use by live processing, normalization, and graph
// response generation. The tests drive the real processor/kernel interfaces with deterministic settings.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Helpers configure parameters, render cycles, measure waveform changes, and wait for worker snapshots.
    // ======================================================================================================
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;
    constexpr size_t pointCount = 513;
    constexpr size_t samplesPerCycle = 256;

    size_t warmupSamplesFor (double attackMilliseconds, double releaseMilliseconds)
    {
        constexpr auto pi = 3.14159265358979323846;
        constexpr auto dcCutoffHz = 5.0;
        constexpr auto parameterAndGainSmoothingSeconds = 0.02;
        constexpr auto settlingTimeConstants = 20.0;
        const auto slowestTimeConstant = std::max ({
            1.0 / (2.0 * pi * dcCutoffHz), attackMilliseconds * 0.001,
            releaseMilliseconds * 0.001, parameterAndGainSmoothingSeconds });
        const auto settlingSamples = settlingTimeConstants * slowestTimeConstant * sampleRate;
        return static_cast<size_t> (std::ceil (settlingSamples / samplesPerCycle)) * samplesPerCycle;
    }

    struct WaveformStats
    {
        double mean = 0.0;
        double minimum = 0.0;
        double maximum = 0.0;
        double meanCycleDifference = 0.0;
        double maxCycleDifference = 0.0;
    };

    WaveformStats getWaveformStats (const std::array<float, pointCount>& waveform)
    {
        auto stats = WaveformStats {};
        stats.minimum = std::numeric_limits<double>::infinity();
        stats.maximum = -std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < 2 * samplesPerCycle; ++i)
        {
            const auto value = static_cast<double> (waveform[i]);
            stats.mean += value;
            stats.minimum = std::min (stats.minimum, value);
            stats.maximum = std::max (stats.maximum, value);
        }
        for (size_t i = 0; i < samplesPerCycle; ++i)
        {
            const auto difference = std::abs (static_cast<double> (waveform[i])
                - static_cast<double> (waveform[i + samplesPerCycle]));
            stats.meanCycleDifference += difference;
            stats.maxCycleDifference = std::max (stats.maxCycleDifference, difference);
        }
        stats.mean /= static_cast<double> (2 * samplesPerCycle);
        stats.meanCycleDifference /= static_cast<double> (samplesPerCycle);
        return stats;
    }

    void setFloatParameter (PkDistAudioProcessor& processor, const char* parameterID, float value)
    {
        auto* parameter = processor.parameters.getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void setBoolParameter (PkDistAudioProcessor& processor, const char* parameterID, bool value)
    {
        processor.parameters.getParameter (parameterID)->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void configureParameters (PkDistAudioProcessor& processor, bool oversampling)
    {
        setFloatParameter (processor, "a2", 0.43f);
        setFloatParameter (processor, "a3", -0.27f);
        setFloatParameter (processor, "a5", 0.18f);
        setFloatParameter (processor, "depth", 0.35f);
        setFloatParameter (processor, "frequency", 3.25f);
        setFloatParameter (processor, "phase", 37.0f);
        setFloatParameter (processor, "clipAmount", 0.22f);
        setFloatParameter (processor, "threshold", 0.31f);
        setFloatParameter (processor, "filterCutoffHz", 1800.0f);
        setFloatParameter (processor, "filterSlope", 36.0f);
        setFloatParameter (processor, "singleCurve", 5.0f);
        setFloatParameter (processor, "splitCurve", -3.0f);
        setFloatParameter (processor, "upperHalfReversal", 0.23f);
        setFloatParameter (processor, "lowerHalfReversal", 0.71f);
        setFloatParameter (processor, "expLogMix", 0.46f);
        setFloatParameter (processor, "linearPosition", 0.36f);
        setFloatParameter (processor, "linearDeviation", 0.37f);
        setFloatParameter (processor, "amount", 0.68f);
        setFloatParameter (processor, "levelIndependence", 0.8f);
        setBoolParameter (processor, "removeDc", true);
        setBoolParameter (processor, "rmsNormalize", true);
        setBoolParameter (processor, "normalizeTC", true);
        setBoolParameter (processor, "normalizeEveryStage", true);
        setBoolParameter (processor, "oversampling4x", oversampling);
        auto order = defaultTransferCurveStageOrder;
        parseTransferCurveStageOrder ("CSPELF", order);
        processor.setTransferCurveStageOrder (order);
        processor.setActiveStage (static_cast<size_t> (TransferCurveStage::sinusoid), false);
        processor.setActiveStage (static_cast<size_t> (TransferCurveStage::filterLowPass), true);
    }

    std::array<float, pointCount> renderLive (bool oversampling)
    {
        // Wait for live normalization to match an independent calculation, then
        // prepare again so capture starts with fresh filter/envelope state.
        PkDistAudioProcessor processor;
        configureParameters (processor, oversampling);
        processor.prepareToPlay (sampleRate, blockSize);

        int64_t inputOffset = 0;
        auto triggerBuffer = juce::AudioBuffer<float> (2, blockSize);
        juce::MidiBuffer triggerMidi;
        processor.processBlock (triggerBuffer, triggerMidi);
        const auto expectedPrepared = prepareTransferCurve (processor.getTransferCurveParameters());
        CompansionParameters expectedCompansion;
        expectedCompansion.levelIndependence = processor.parameters.getRawParameterValue (
            "levelIndependence")->load();
        expectedCompansion.attackMilliseconds = processor.parameters.getRawParameterValue (
            "compansionAttackMs")->load();
        expectedCompansion.releaseMilliseconds = processor.parameters.getRawParameterValue (
            "compansionReleaseMs")->load();
        const auto expectedGain = calculateCompleteWetRmsGain (expectedPrepared,
            expectedCompansion, sampleRate, oversampling,
            processor.parameters.getRawParameterValue ("removeDc")->load());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (2);
        while (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5
               && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        if (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5)
            throw std::runtime_error ("Timed out waiting for live normalization result");

        processor.prepareToPlay (sampleRate, blockSize);
        const auto twoPi = 2.0 * std::acos (-1.0);
        constexpr auto attackMilliseconds = 5.0;
        constexpr auto releaseMilliseconds = 150.0;
        const auto warmupSamples = warmupSamplesFor (attackMilliseconds, releaseMilliseconds);
        std::array<float, pointCount> result {};

        // Discard the startup transient and retain exactly the graph's samples;
        // input phase advances continuously through fixed-size host blocks.
        while (static_cast<size_t> (inputOffset) < warmupSamples + pointCount)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
            {
                const auto index = inputOffset + sample;
                const auto wave = static_cast<float> (std::sin (
                    twoPi * static_cast<double> (index) / samplesPerCycle));
                buffer.setSample (0, sample, wave);
                buffer.setSample (1, sample, wave);
            }
            juce::MidiBuffer midi;
            processor.processBlock (buffer, midi);
            for (int sample = 0; sample < blockSize; ++sample)
            {
                const auto index = static_cast<size_t> (inputOffset + sample);
                if (index >= warmupSamples && index < warmupSamples + pointCount)
                    result[index - warmupSamples] = buffer.getSample (0, sample);
            }
            inputOffset += blockSize;
        }
        return result;
    }

    SineResponseResult requestResponse (SineResponseWorker& worker,
                                         const SineResponseRequest& request)
    {
        worker.submit (request);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);
        while (std::chrono::steady_clock::now() < deadline)
        {
            SineResponseResult result;
            if (worker.takeLatestResult (result) && result.generation == request.generation)
                return result;
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        throw std::runtime_error ("Timed out waiting for sine response render");
    }

    bool nearWaveform (const std::array<float, pointCount>& a,
                       const std::array<float, pointCount>& b, float tolerance)
    {
        auto maxError = 0.0f;
        size_t maxIndex = 0;
        for (size_t i = 0; i < pointCount; ++i)
        {
            const auto error = std::abs (a[i] - b[i]);
            if (error > maxError)
            {
                maxError = error;
                maxIndex = i;
            }
        }
        std::cout << "Live/kernel graph max waveform error: " << maxError
                  << " at " << maxIndex << " (" << a[maxIndex] << " vs " << b[maxIndex] << ")\n";
        return maxError <= tolerance;
    }

    float waveformDifference (const std::array<float, pointCount>& a,
                              const std::array<float, pointCount>& b)
    {
        auto maxDifference = 0.0f;
        for (size_t i = 0; i < pointCount; ++i)
            maxDifference = juce::jmax (maxDifference, std::abs (a[i] - b[i]));
        return maxDifference;
    }
} // namespace

// ======================================================================================================
// Runs sinusoid scaling, zero-setting equivalence, response, and normalization consistency checks.
// ======================================================================================================
int main()
{
    try
    {
        // --- Compare the graph renderer with fresh live-kernel renders. ---
        // Each request carries a prepared value snapshot so the graph worker
        // and live processor can be evaluated from matching settings.
        SineResponseRequest offRequest;
        offRequest.generation = 1;
        offRequest.sampleRate = sampleRate;
        auto& requestCurve = offRequest.preparedCurve.parameters;
        requestCurve.a1 = 1.0;
        requestCurve.a2 = 0.43;
        requestCurve.a3 = -0.27;
        requestCurve.a5 = 0.18;
        requestCurve.depth = 0.35;
        requestCurve.frequency = 3.25;
        requestCurve.phaseDegrees = 37.0;
        requestCurve.clippingAmount = 0.22;
        requestCurve.threshold = 0.31;
        requestCurve.singleCurve = 5.0;
        requestCurve.splitCurve = -3.0;
        requestCurve.upperHalfReversal = 0.23;
        requestCurve.lowerHalfReversal = 0.71;
        requestCurve.expLogMix = 0.46;
        requestCurve.filterCutoffHz = 1800.0;
        requestCurve.filterSlopeDbPerOctave = 36;
        requestCurve.linearMode = LinearCurveMode::twoSegment;
        requestCurve.linearPosition = 0.36;
        requestCurve.linearDeviation = 0.37;
        requestCurve.rmsNormalize = true;
        requestCurve.normalizeTC = true;
        requestCurve.normalizeEveryStage = true;
        parseTransferCurveStageOrder ("CSPELF", requestCurve.stageOrder);
        requestCurve.activeStages[static_cast<size_t> (TransferCurveStage::sinusoid)] = false;
        requestCurve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
        offRequest.preparedCurve = prepareTransferCurve (requestCurve, 1);
        offRequest.amount = 0.68f;
        offRequest.dcMix = 1.0f;
        offRequest.compansion.levelIndependence = 0.8;
        offRequest.compansion.attackMilliseconds = 5.0;
        offRequest.compansion.releaseMilliseconds = 150.0;
        offRequest.preparedCurve.rmsGain = calculateCompleteWetRmsGain (
            offRequest.preparedCurve, offRequest.compansion, sampleRate, false, offRequest.dcMix);

        auto onRequest = offRequest;
        onRequest.generation = 2;
        onRequest.oversamplingEnabled = true;
        onRequest.preparedCurve.rmsGain = calculateCompleteWetRmsGain (
            onRequest.preparedCurve, onRequest.compansion, sampleRate, true, onRequest.dcMix);

        SineResponseWorker workerOff;
        SineResponseWorker workerOn;
        const auto offResult = requestResponse (workerOff, offRequest);
        const auto onResult = requestResponse (workerOn, onRequest);

        if (! nearWaveform (offResult.waveform, renderLive (false), 5.0e-5f)
            || ! nearWaveform (onResult.waveform, renderLive (true), 5.0e-5f))
        {
            std::cerr << "Sine response differs from the live DSP kernel.\n";
            return 1;
        }

        if (waveformDifference (offResult.waveform, onResult.waveform) < 1.0e-4f)
        {
            std::cerr << "Oversampling toggle did not produce a distinct graph waveform.\n";
            return 2;
        }

        auto offAgainRequest = offRequest;
        offAgainRequest.generation = 3;
        const auto offAgain = requestResponse (workerOff, offAgainRequest);
        if (! nearWaveform (offResult.waveform, offAgain.waveform, 0.0f))
        {
            std::cerr << "Independent graph kernel state was not reset deterministically.\n";
            return 3;
        }

        // --- Exercise long settling times and realistic editor settings. ---
        // The graph must discard startup transients from the 5 Hz DC blocker,
        // low-pass state, compansion envelope, and parameter smoothing.
        auto screenshotRequest = offRequest;
        screenshotRequest.generation = 6;
        auto& screenshotCurve = screenshotRequest.preparedCurve.parameters;
        screenshotCurve.a1 = 0.23;
        screenshotCurve.a2 = 0.85;
        screenshotCurve.a3 = -0.17;
        screenshotCurve.a4 = -0.07;
        screenshotCurve.a5 = 0.96;
        screenshotCurve.linearPosition = 0.032;
        screenshotCurve.linearDeviation = -0.150;
        screenshotCurve.linearSegments = 6;
        screenshotCurve.linearMaxDeviation = 0.614;
        screenshotCurve.depth = 0.86;
        screenshotCurve.frequency = 1.44;
        screenshotCurve.phaseDegrees = 29.0;
        screenshotCurve.clippingAmount = 0.95;
        screenshotCurve.threshold = 0.90;
        screenshotCurve.singleCurve = 0.25;
        screenshotCurve.splitCurve = 18.10;
        screenshotCurve.upperHalfReversal = 0.24;
        screenshotCurve.lowerHalfReversal = 0.63;
        screenshotCurve.expLogMix = 0.68;
        screenshotRequest.preparedCurve = prepareTransferCurve (screenshotCurve, 6);
        screenshotRequest.preparedCurve.rmsGain = calculateTransferCurveGain (
            screenshotRequest.preparedCurve);
        screenshotRequest.amount = 1.0f;
        screenshotRequest.dcMix = 1.0f;
        screenshotRequest.oversamplingEnabled = true;
        screenshotRequest.compansion.levelIndependence = 1.0;
        screenshotRequest.compansion.attackMilliseconds = 9.93;
        screenshotRequest.compansion.releaseMilliseconds = 59.52;

        const auto screenshotResult = requestResponse (workerOn, screenshotRequest);
        const auto screenshotStats = getWaveformStats (screenshotResult.waveform);
        std::cout << "Screenshot settings settled sine mean/min/max/cycle diff: "
                  << screenshotStats.mean << ' ' << screenshotStats.minimum << ' '
                  << screenshotStats.maximum << ' ' << screenshotStats.maxCycleDifference << '\n';
        if (std::abs (screenshotStats.mean) > 1.0e-3
            || screenshotStats.maxCycleDifference > 1.0e-3)
        {
            std::cerr << "Sine response did not settle at the screenshot LI settings.\n";
            return 6;
        }

        auto maximumReleaseRequest = screenshotRequest;
        maximumReleaseRequest.generation = 7;
        maximumReleaseRequest.compansion.releaseMilliseconds = 1000.0;
        const auto maximumReleaseResult = requestResponse (workerOn, maximumReleaseRequest);
        const auto maximumReleaseStats = getWaveformStats (maximumReleaseResult.waveform);
        std::cout << "Maximum LI release settled sine mean/min/max/cycle diff: "
                  << maximumReleaseStats.mean << ' ' << maximumReleaseStats.minimum << ' '
                  << maximumReleaseStats.maximum << ' '
                  << maximumReleaseStats.maxCycleDifference << '\n';
        if (std::abs (maximumReleaseStats.mean) > 1.0e-3
            || maximumReleaseStats.maxCycleDifference > 1.0e-3)
        {
            std::cerr << "Sine response did not settle at maximum LI release.\n";
            return 7;
        }

        // Repeat with a random Linear curve and the reported host settings to
        // catch state-dependent offsets or a waveform that changes per cycle.
        auto reportedScreenshotRequest = screenshotRequest;
        reportedScreenshotRequest.generation = 10;
        auto& reportedCurve = reportedScreenshotRequest.preparedCurve.parameters;
        reportedCurve.a1 = 0.43;
        reportedCurve.a2 = 0.70;
        reportedCurve.a3 = 0.77;
        reportedCurve.a4 = 0.26;
        reportedCurve.a5 = 0.47;
        reportedCurve.linearMode = LinearCurveMode::random;
        reportedCurve.linearPosition = 0.073;
        reportedCurve.linearDeviation = -0.952;
        reportedCurve.linearSegments = 6;
        reportedCurve.linearMaxDeviation = 0.313;
        reportedCurve.linearRandomFractions = { 0.15, -0.45, 0.75, -0.55, 0.8, -0.2, 0.4 };
        reportedCurve.singleCurve = -12.25;
        reportedCurve.splitCurve = -17.55;
        reportedCurve.upperHalfReversal = 0.42;
        reportedCurve.lowerHalfReversal = 0.82;
        reportedCurve.expLogMix = 0.76;
        reportedCurve.depth = 0.22;
        reportedCurve.frequency = 1.77;
        reportedCurve.phaseDegrees = 139.0;
        reportedCurve.clippingAmount = 0.41;
        reportedCurve.threshold = 0.86;
        reportedCurve.rmsNormalize = true;
        reportedCurve.normalizeTC = true;
        reportedCurve.normalizeEveryStage = true;
        reportedScreenshotRequest.preparedCurve = prepareTransferCurve (reportedCurve, 10);
        reportedScreenshotRequest.preparedCurve.rmsGain = calculateTransferCurveGain (
            reportedScreenshotRequest.preparedCurve);
        reportedScreenshotRequest.amount = 1.0f;
        reportedScreenshotRequest.dcMix = 1.0f;
        reportedScreenshotRequest.oversamplingEnabled = true;
        reportedScreenshotRequest.compansion.levelIndependence = 1.0;
        reportedScreenshotRequest.compansion.attackMilliseconds = 9.06;
        reportedScreenshotRequest.compansion.releaseMilliseconds = 10.0;

        const auto reportedScreenshotResult = requestResponse (workerOn,
                                                                 reportedScreenshotRequest);
        const auto reportedScreenshotStats = getWaveformStats (reportedScreenshotResult.waveform);
        std::cout << "Reported screenshot settings settled sine mean/min/max/cycle diff: "
                  << reportedScreenshotStats.mean << ' ' << reportedScreenshotStats.minimum << ' '
                  << reportedScreenshotStats.maximum << ' '
                  << reportedScreenshotStats.maxCycleDifference << '\n';
        if (std::abs (reportedScreenshotStats.mean) > 1.0e-3
            || reportedScreenshotStats.maxCycleDifference > 1.0e-3)
        {
            std::cerr << "Sine response did not settle at the reported screenshot settings.\n";
            return 9;
        }

        // A slow request can still be rendering when controls change. The
        // generation check requires the newest request to win publication.
        auto inFlightMaximumRelease = maximumReleaseRequest;
        inFlightMaximumRelease.generation = 8;
        workerOn.submit (inFlightMaximumRelease);
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        auto changedRequest = screenshotRequest;
        changedRequest.generation = 9;
        changedRequest.amount = 0.9f;
        const auto changeStart = std::chrono::steady_clock::now();
        const auto changedResult = requestResponse (workerOn, changedRequest);
        const auto changeTime = std::chrono::duration_cast<std::chrono::milliseconds> (
            std::chrono::steady_clock::now() - changeStart).count();
        if (changedResult.generation != changedRequest.generation)
        {
            std::cerr << "Sine response did not publish the latest control state.\n";
            return 8;
        }
        std::cout << "Latest Sine Response after a maximum-release render: "
                  << changeTime << " ms\n";

        // Two queued requests before the worker wakes should coalesce to the
        // latest generation, rather than publishing the obsolete oversampling-off plot.
        auto rapidOff = offRequest;
        rapidOff.generation = 4;
        auto rapidOn = onRequest;
        rapidOn.generation = 5;
        workerOff.submit (rapidOff);
        workerOff.submit (rapidOn);
        const auto latest = requestResponse (workerOff, rapidOn);
        if (latest.generation != rapidOn.generation
            || ! nearWaveform (latest.waveform, onResult.waveform, 0.0f))
        {
            std::cerr << "Stale graph request replaced the latest oversampling state.\n";
            return 4;
        }

        std::cout << "Sine response accuracy, state isolation, and toggle update checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 5;
    }
}
