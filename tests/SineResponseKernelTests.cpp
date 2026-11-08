#include "../PluginProcessor.h"
#include "../SineResponseWorker.h"

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;
constexpr size_t pointCount = 513;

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
}

std::array<float, pointCount> renderLive (bool oversampling)
{
    PkDistAudioProcessor processor;
    configureParameters (processor, oversampling);
    processor.prepareToPlay (sampleRate, blockSize);

    int64_t inputOffset = 0;
    auto triggerBuffer = juce::AudioBuffer<float> (2, blockSize);
    juce::MidiBuffer triggerMidi;
    processor.processBlock (triggerBuffer, triggerMidi);
    const auto expectedPrepared = prepareTransferCurve (processor.getTransferCurveParameters());
    const auto expectedGain = calculateTransferCurveGain (expectedPrepared);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (2);
    while (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5
           && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5)
        throw std::runtime_error ("Timed out waiting for live normalization result");

    processor.prepareToPlay (sampleRate, blockSize);
    const auto twoPi = 2.0 * std::acos (-1.0);
    constexpr int samplesPerCycle = 256;
    constexpr double settlingTimeConstants = 10.0;
    const auto warmupSamples = static_cast<size_t> (std::ceil (
        settlingTimeConstants * sampleRate / (twoPi * 5.0 * samplesPerCycle))) * samplesPerCycle;
    std::array<float, pointCount> result {};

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
    for (size_t i = 0; i < pointCount; ++i)
        maxError = juce::jmax (maxError, std::abs (a[i] - b[i]));
    std::cout << "Live/kernel graph max waveform error: " << maxError << '\n';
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
}

int main()
{
    try
    {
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
        requestCurve.linearMode = LinearCurveMode::twoSegment;
        requestCurve.linearPosition = 0.36;
        requestCurve.linearDeviation = 0.37;
        requestCurve.rmsNormalize = true;
        requestCurve.normalizeTC = true;
        requestCurve.normalizeEveryStage = true;
        offRequest.preparedCurve = prepareTransferCurve (requestCurve, 1);
        offRequest.preparedCurve.rmsGain = calculateTransferCurveGain (offRequest.preparedCurve);
        offRequest.amount = 0.68f;
        offRequest.dcMix = 1.0f;
        offRequest.compansion.levelIndependence = 0.8;

        auto onRequest = offRequest;
        onRequest.generation = 2;
        onRequest.oversamplingEnabled = true;

        SineResponseWorker workerOff;
        SineResponseWorker workerOn;
        const auto offResult = requestResponse (workerOff, offRequest);
        const auto onResult = requestResponse (workerOn, onRequest);

        if (! nearWaveform (offResult.waveform, renderLive (false), 2.0e-6f)
            || ! nearWaveform (onResult.waveform, renderLive (true), 2.0e-6f))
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
