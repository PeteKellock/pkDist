#include "../PluginProcessor.h"

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace
{
using StereoSample = std::array<float, 2>;
using Scenarios = std::map<std::string, std::vector<StereoSample>>;

constexpr int blockSize = 64;
constexpr double sampleRate = 48000.0;

std::filesystem::path fixturePath()
{
    return std::filesystem::path (PKDIST_SOURCE_DIR)
         / "tests" / "fixtures" / "c68f1e4_audio_vectors.csv";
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

void runBlocks (PkDistAudioProcessor& processor, int numberOfBlocks, int64_t& inputFrame,
                std::vector<StereoSample>* captured = nullptr)
{
    for (auto block = 0; block < numberOfBlocks; ++block)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int sample = 0; sample < blockSize; ++sample)
        {
            const auto n = static_cast<double> (inputFrame++);
            buffer.setSample (0, sample, static_cast<float> (
                0.21 * std::sin (0.071 * n) + 0.07 * std::cos (0.019 * n)));
            buffer.setSample (1, sample, static_cast<float> (
                0.17 * std::cos (0.053 * n) - 0.09 * std::sin (0.031 * n)));
        }

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        if (captured != nullptr)
            for (int sample = 0; sample < blockSize; ++sample)
                captured->push_back ({ buffer.getSample (0, sample), buffer.getSample (1, sample) });
    }
}

void waitForCurrentRmsReference (PkDistAudioProcessor& processor)
{
    const auto parameters = processor.getTransferCurveParameters();
    const auto prepared = prepareTransferCurve (parameters);
    CompansionParameters compansion;
    compansion.levelIndependence = processor.parameters.getRawParameterValue (
        "levelIndependence")->load();
    compansion.attackMilliseconds = processor.parameters.getRawParameterValue (
        "compansionAttackMs")->load();
    compansion.releaseMilliseconds = processor.parameters.getRawParameterValue (
        "compansionReleaseMs")->load();
    const auto expectedGain = calculateCompleteWetRmsGain (prepared, compansion, sampleRate,
        processor.parameters.getRawParameterValue ("oversampling4x")->load() >= 0.5f,
        processor.parameters.getRawParameterValue ("removeDc")->load());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (10);
    while (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5
           && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5)
        throw std::runtime_error ("Timed out waiting for complete wet RMS reference gain");
}

Scenarios captureReferenceScenarios()
{
    Scenarios scenarios;
    int64_t inputFrame = 0;
    PkDistAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);

    runBlocks (processor, 2, inputFrame, &scenarios["initial_off"]);
    runBlocks (processor, 40, inputFrame);
    runBlocks (processor, 4, inputFrame, &scenarios["steady_default_off"]);

    setFloatParameter (processor, "a2", 0.43f);
    setFloatParameter (processor, "a3", -0.27f);
    setFloatParameter (processor, "a5", 0.18f);
    setFloatParameter (processor, "depth", 0.35f);
    setFloatParameter (processor, "frequency", 3.25f);
    setFloatParameter (processor, "phase", 37.0f);
    setFloatParameter (processor, "clipAmount", 0.22f);
    setFloatParameter (processor, "threshold", 0.31f);
    setFloatParameter (processor, "amount", 0.68f);
    setBoolParameter (processor, "removeDc", true);
    runBlocks (processor, 16, inputFrame, &scenarios["parameter_change_ramp"]);
    runBlocks (processor, 6, inputFrame, &scenarios["steady_shaped_dc_off"]);

    setBoolParameter (processor, "rmsNormalize", true);
    runBlocks (processor, 1, inputFrame);
    waitForCurrentRmsReference (processor);
    runBlocks (processor, 20, inputFrame);
    runBlocks (processor, 4, inputFrame, &scenarios["steady_shaped_dc_rms_off"]);

    setBoolParameter (processor, "oversampling4x", true);
    waitForCurrentRmsReference (processor);
    runBlocks (processor, 16, inputFrame, &scenarios["oversampling_on_transition"]);
    runBlocks (processor, 4, inputFrame, &scenarios["steady_shaped_dc_rms_on"]);

    setBoolParameter (processor, "oversampling4x", false);
    waitForCurrentRmsReference (processor);
    runBlocks (processor, 16, inputFrame, &scenarios["oversampling_off_transition"]);
    runBlocks (processor, 4, inputFrame, &scenarios["steady_shaped_dc_rms_off_after_transition"]);

    return scenarios;
}

Scenarios readFixture()
{
    std::ifstream input (fixturePath());
    if (! input)
        throw std::runtime_error ("Reference audio fixture is missing");

    Scenarios scenarios;
    std::string line;
    while (std::getline (input, line))
    {
        if (line.empty() || line.front() == '#')
            continue;
        const auto first = line.find (',');
        const auto second = line.find (',', first + 1);
        const auto third = line.find (',', second + 1);
        if (first == std::string::npos || second == std::string::npos || third == std::string::npos)
            throw std::runtime_error ("Malformed reference audio fixture row");
        const auto name = line.substr (0, first);
        scenarios[name].push_back ({ std::stof (line.substr (second + 1, third - second - 1)),
                                      std::stof (line.substr (third + 1)) });
    }
    return scenarios;
}

bool verifyFixture (const Scenarios& actual, const Scenarios& expected)
{
    constexpr float tolerance = 2.0e-6f;
    if (actual.size() != expected.size())
        return false;

    for (const auto& [name, actualSamples] : actual)
    {
        const auto expectedIt = expected.find (name);
        if (expectedIt == expected.end() || actualSamples.size() != expectedIt->second.size())
            return false;

        auto maximumError = 0.0f;
        for (size_t i = 0; i < actualSamples.size(); ++i)
            for (size_t channel = 0; channel < 2; ++channel)
                maximumError = juce::jmax (maximumError,
                    std::abs (actualSamples[i][channel] - expectedIt->second[i][channel]));

        std::cout << name << ": " << actualSamples.size()
                  << " stereo frames, max absolute error " << maximumError << '\n';
        if (maximumError > tolerance)
            return false;
    }
    return true;
}
}

int main()
{
    try
    {
        const auto actual = captureReferenceScenarios();
        if (! verifyFixture (actual, readFixture()))
        {
            std::cerr << "Audio output differs from the current-main reference fixture.\n";
            return 1;
        }
        std::cout << "Audio output matches the current-main reference fixture.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
