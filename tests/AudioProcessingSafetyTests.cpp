#include "../PluginEditor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

namespace
{
bool processOversizedBlock (PkDistAudioProcessor& processor, bool enableOversampling)
{
    if (enableOversampling)
        processor.parameters.getParameter ("oversampling4x")->setValueNotifyingHost (1.0f);

    juce::AudioBuffer<float> buffer (2, 257);
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            buffer.setSample (channel, sample,
                              0.25f * std::sin (0.03f * static_cast<float> (sample + channel)));

    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            if (! std::isfinite (buffer.getSample (channel, sample)))
                return false;

    return true;
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInitialiser;
    PkDistAudioProcessor processor;
    constexpr std::array<const char*, 5> newParameterIDs
        { "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal", "expLogMix" };
    for (const auto* parameterID : newParameterIDs)
        if (processor.parameters.getParameter (parameterID) == nullptr)
        {
            std::cerr << "Missing Exponential/Log parameter: " << parameterID << '\n';
            return 2;
        }
    constexpr std::array<const char*, 4> linearParameterIDs
        { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" };
    for (const auto* parameterID : linearParameterIDs)
        if (processor.parameters.getParameter (parameterID) == nullptr)
        {
            std::cerr << "Missing Linear parameter: " << parameterID << '\n';
            return 4;
        }
    for (const auto* removedParameterID : { "a6", "a7", "a8" })
        if (processor.parameters.getParameter (removedParameterID) != nullptr)
        {
            std::cerr << "Removed polynomial parameter is still registered: "
                      << removedParameterID << '\n';
            return 3;
        }

    processor.prepareToPlay (48000.0, 64);

    if (! processOversizedBlock (processor, false)
        || ! processOversizedBlock (processor, true))
    {
        std::cerr << "Oversized audio block processing produced a non-finite sample.\n";
        return 1;
    }

    const auto setLinearParameter = [&processor] (const char* id, float value)
    {
        auto* parameter = processor.parameters.getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };
    setLinearParameter ("linearPosition", 0.25f);
    setLinearParameter ("linearDeviation", -0.375f);
    if (processor.getTransferCurveParameters().linearMode != LinearCurveMode::twoSegment)
    {
        std::cerr << "Two-segment parameter automation did not select two-segment mode.\n";
        return 5;
    }

    const auto initialFractions = processor.getTransferCurveParameters().linearRandomFractions;
    setLinearParameter ("linearSegments", 6.0f);
    setLinearParameter ("linearMaxDeviation", 0.4f);
    auto linearSnapshot = processor.getTransferCurveParameters();
    if (linearSnapshot.linearMode != LinearCurveMode::random
        || linearSnapshot.linearSegments != 6
        || std::abs (linearSnapshot.linearPosition - 0.25) > 1.0e-6
        || std::abs (linearSnapshot.linearDeviation + 0.375) > 1.0e-6
        || std::abs (linearSnapshot.linearMaxDeviation - 0.4) > 1.0e-6)
    {
        std::cerr << "Random-mode automation mismatch: mode="
                  << (linearSnapshot.linearMode == LinearCurveMode::random)
                  << " segments=" << linearSnapshot.linearSegments
                  << " position=" << linearSnapshot.linearPosition
                  << " deviation=" << linearSnapshot.linearDeviation
                  << " max=" << linearSnapshot.linearMaxDeviation << '\n';
        return 6;
    }

    const auto waitForFractions = [&processor] (const std::array<double, 7>& initial)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (2);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (processor.getTransferCurveParameters().linearRandomFractions != initial)
                return true;
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        return false;
    };
    if (! waitForFractions (initialFractions))
    {
        std::cerr << "Random-mode worker did not publish a new random set.\n";
        return 7;
    }

    std::array<double, 7> observedFractions = processor.getTransferCurveParameters().linearRandomFractions;
    std::vector<std::chrono::steady_clock::time_point> randomUpdateTimes;
    const auto startRapidChanges = std::chrono::steady_clock::now();
    for (int step = 1; step <= 20; ++step)
    {
        setLinearParameter ("linearMaxDeviation", 0.4f + static_cast<float> (step) * 0.001f);
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    const auto rapidChangeEnd = std::chrono::steady_clock::now();
    auto observationDeadline = rapidChangeEnd + std::chrono::milliseconds (320);
    while (std::chrono::steady_clock::now() < observationDeadline)
    {
        const auto fractions = processor.getTransferCurveParameters().linearRandomFractions;
        if (fractions != observedFractions)
        {
            observedFractions = fractions;
            randomUpdateTimes.push_back (std::chrono::steady_clock::now());
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    for (size_t i = 1; i < randomUpdateTimes.size(); ++i)
        if (randomUpdateTimes[i] - randomUpdateTimes[i - 1] < std::chrono::milliseconds (90))
        {
            std::cerr << "Random sets were published more frequently than the 100 ms throttle.\n";
            return 8;
        }
    if (randomUpdateTimes.empty()
        || randomUpdateTimes.back() < startRapidChanges + std::chrono::milliseconds (90))
    {
        std::cerr << "Random control adjustment did not publish its trailing set.\n";
        return 9;
    }

    linearSnapshot = processor.getTransferCurveParameters();
    juce::MemoryBlock savedState;
    processor.getStateInformation (savedState);
    PkDistAudioProcessor restoredProcessor;
    restoredProcessor.setStateInformation (savedState.getData(),
                                           static_cast<int> (savedState.getSize()));
    const auto restored = restoredProcessor.getTransferCurveParameters();
    if (restored.linearMode != linearSnapshot.linearMode
        || std::abs (restored.linearPosition - linearSnapshot.linearPosition) > 1.0e-6
        || std::abs (restored.linearDeviation - linearSnapshot.linearDeviation) > 1.0e-6
        || restored.linearSegments != linearSnapshot.linearSegments
        || std::abs (restored.linearMaxDeviation - linearSnapshot.linearMaxDeviation) > 1.0e-6
        || restored.linearRandomFractions != linearSnapshot.linearRandomFractions)
    {
        std::cerr << "Linear active mode, controls, or random fractions failed state restoration.\n";
        return 10;
    }

    processor.parameters.getParameter ("rmsNormalize")->setValueNotifyingHost (1.0f);
    processOversizedBlock (processor, false);
    const auto expectedGain = calculateTransferCurveGain (processor.getTransferCurveParameters());
    const auto gainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds (2);
    while (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5
           && std::chrono::steady_clock::now() < gainDeadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5)
    {
        std::cerr << "Normalization worker did not use the complete Linear transfer curve.\n";
        return 11;
    }

    PkDistAudioProcessor uiProcessor;
    auto* positionParameter = uiProcessor.parameters.getParameter ("linearPosition");
    positionParameter->setValueNotifyingHost (positionParameter->convertTo0to1 (0.75f));
    auto* deviationParameter = uiProcessor.parameters.getParameter ("linearDeviation");
    deviationParameter->setValueNotifyingHost (deviationParameter->convertTo0to1 (-0.5f));
    auto* segmentsParameter = uiProcessor.parameters.getParameter ("linearSegments");
    segmentsParameter->setValueNotifyingHost (segmentsParameter->convertTo0to1 (6.0f));
    auto* maxDeviationParameter = uiProcessor.parameters.getParameter ("linearMaxDeviation");
    maxDeviationParameter->setValueNotifyingHost (maxDeviationParameter->convertTo0to1 (0.5f));

    std::unique_ptr<juce::AudioProcessorEditor> editor (uiProcessor.createEditor());
    const auto findButton = [&editor] (const juce::String& text) -> juce::TextButton*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* button = dynamic_cast<juce::TextButton*> (editor->getChildComponent (index));
                button != nullptr && button->getButtonText() == text)
                return button;
        return nullptr;
    };

    auto* resetButton = findButton ("Reset");
    auto* randomizeButton = findButton ("Randomize");
    if (resetButton == nullptr || randomizeButton == nullptr)
    {
        std::cerr << "Could not find the Linear Reset and Randomize editor buttons.\n";
        return 12;
    }
    resetButton->onClick();
    const auto resetCurve = uiProcessor.getTransferCurveParameters();
    if (resetCurve.linearMode != LinearCurveMode::twoSegment
        || std::abs (resetCurve.linearPosition) > 1.0e-6
        || std::abs (resetCurve.linearDeviation) > 1.0e-6
        || resetCurve.linearSegments != 3 || std::abs (resetCurve.linearMaxDeviation) > 1.0e-6
        || std::any_of (resetCurve.linearRandomFractions.begin(),
                        resetCurve.linearRandomFractions.end(), [] (double value) { return value != 0.0; }))
    {
        std::cerr << "Reset mismatch: mode="
                  << (resetCurve.linearMode == LinearCurveMode::twoSegment)
                  << " position=" << resetCurve.linearPosition
                  << " deviation=" << resetCurve.linearDeviation
                  << " segments=" << resetCurve.linearSegments
                  << " max=" << resetCurve.linearMaxDeviation << " fractions=";
        for (const auto fraction : resetCurve.linearRandomFractions)
            std::cerr << ' ' << fraction;
        std::cerr << '\n';
        return 13;
    }

    randomizeButton->onClick();
    const auto randomizedCurve = uiProcessor.getTransferCurveParameters();
    if (randomizedCurve.linearMode != LinearCurveMode::random
        || randomizedCurve.linearPosition < -1.0 || randomizedCurve.linearPosition > 1.0
        || randomizedCurve.linearDeviation < -1.0 || randomizedCurve.linearDeviation > 1.0
        || randomizedCurve.linearSegments < 3 || randomizedCurve.linearSegments > 8
        || randomizedCurve.linearMaxDeviation < 0.0 || randomizedCurve.linearMaxDeviation > 1.0)
    {
        std::cerr << "Randomize did not randomize Linear controls and select random mode.\n";
        return 14;
    }

    std::cout << "DelayLine initialization and oversized block processing checks passed.\n";
    return 0;
}
