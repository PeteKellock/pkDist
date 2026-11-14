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

// ======================================================================================================
// Compares rendered processor output with checked-in audio reference vectors. The helpers below configure
// APVTS parameters, run blocks, and collect samples so DSP changes can be checked reproducibly.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Reference fixture, parameter, rendering, and worker-wait helpers shared by the scenarios in main().
    // ======================================================================================================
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
        // Keep signal phase continuous across blocks so each reference segment
        // captures parameter behavior rather than a reset waveform phase.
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
        // Compute the expected complete-wet gain from current controls, then
        // wait for the matching worker result before capturing audio.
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
        // One processor carries state across warm-up, parameter ramps, RMS
        // settling, and both oversampling transitions, like a running session.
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
        // Rows contain scenario name and stereo samples; blank/comment rows are
        // skipped so fixture files can include human-readable notes.
        std::ifstream input (fixturePath());
        if (! input)
            throw std::runtime_error ("Reference audio fixture is missing");

        Scenarios scenarios;
        std::string line;
        while (std::getline (input, line))
        {
            // The fixture stores scenario name, frame index, left, right. Frame
            // index is documentary; sequential rows define captured sample order.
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
        // Compare scenario shape before samples so missing capture windows are
        // reported as a fixture mismatch rather than silently ignored.
        constexpr float tolerance = 2.0e-6f;
        if (actual.size() != expected.size())
            return false;

        for (const auto& [name, actualSamples] : actual)
        {
            // Use a peak error per scenario: a short transition artifact should
            // not disappear inside an average over the whole segment.
            const auto expectedIt = expected.find (name);
            if (expectedIt == expected.end() || actualSamples.size() != expectedIt->second.size())
                return false;

            // Peak absolute error keeps short transition mismatches visible
            // instead of averaging them into a small RMS difference.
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
} // namespace

// ======================================================================================================
// Loads the fixture scenarios, renders them through PkDistAudioProcessor, and reports sample mismatches.
// ======================================================================================================
int main()
{
    try
    {
        // Capture with the production processor first, then compare against the
        // checked-in deterministic scenario vectors loaded from CSV.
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
