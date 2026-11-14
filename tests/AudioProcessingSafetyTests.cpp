#include "../PluginEditor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

// ======================================================================================================
// Exercises processor and editor integration under unusual buffer sizes and parameter settings. This suite
// catches unsafe audio output and regressions in the host-facing controls without launching a DAW.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Test helpers build deterministic input blocks and check the processor's output for finite samples.
    // ======================================================================================================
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
} // namespace

// ======================================================================================================
// Runs the safety checks against a real processor instance and a JUCE-initialized editor environment.
// ======================================================================================================
int main()
{
    juce::ScopedJuceInitialiser_GUI guiInitialiser;
    PkDistAudioProcessor processor;
    // Check the registered control surface first: later checks assume these
    // APVTS IDs and Linear native mappings exist.
    auto* linearPositionParameter = processor.parameters.getParameter ("linearPosition");
    if (std::abs (processor.parameters.getRawParameterValue ("linearPosition")->load() - 0.5f) > 1.0e-7f
        || std::abs (linearPositionParameter->convertFrom0to1 (0.0f) - 0.001f) > 1.0e-7f
        || std::abs (linearPositionParameter->convertFrom0to1 (1.0f) - 0.999f) > 1.0e-7f)
    {
        std::cerr << "Linear Position range or default does not use the fractional slider mapping.\n";
        return 57;
    }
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

    // Exercise both directions of shared bypass state. Host Bypass uses the
    // opposite polarity to Plugin On, and bypass must preserve Amount.
    auto* bypassParameter = processor.getBypassParameter();
    auto* amountParameter = processor.parameters.getParameter ("amount");
    if (bypassParameter == nullptr || processor.getBypassParameter() != bypassParameter
        || processor.parameters.getParameter ("byps") != nullptr
        || amountParameter == nullptr)
    {
        std::cerr << "JUCE bypass adapter is missing or the APVTS Plugin On parameter is missing.\n";
        return 89;
    }
    amountParameter->setValueNotifyingHost (amountParameter->convertTo0to1 (0.63f));
    std::unique_ptr<juce::AudioProcessorEditor> bypassEditor (processor.createEditor());
    juce::ToggleButton* pluginOnToggle = nullptr;
    for (int i = 0; i < bypassEditor->getNumChildComponents(); ++i)
        if (auto* toggle = dynamic_cast<juce::ToggleButton*> (
                bypassEditor->getChildComponent (i));
            toggle != nullptr && toggle->getName() == "pluginOn")
            pluginOnToggle = toggle;
    if (pluginOnToggle == nullptr || ! pluginOnToggle->getToggleState())
    {
        std::cerr << "Plugin On control is missing or has the wrong default state.\n";
        return 90;
    }
    pluginOnToggle->setToggleState (false, juce::dontSendNotification);
    pluginOnToggle->onClick();
    if (processor.parameters.getRawParameterValue ("pluginOn")->load() >= 0.5f)
    {
        std::cerr << "Plugin On off did not enable host bypass.\n";
        return 91;
    }
    pluginOnToggle->setToggleState (true, juce::dontSendNotification);
    pluginOnToggle->onClick();
    if (processor.parameters.getRawParameterValue ("pluginOn")->load() < 0.5f)
    {
        std::cerr << "Plugin On on did not disable host bypass.\n";
        return 93;
    }
    bypassParameter->setValueNotifyingHost (1.0f);
    if (processor.parameters.getRawParameterValue ("pluginOn")->load() >= 0.5f)
    {
        std::cerr << "Host bypass parameter did not enable bypass.\n";
        return 91;
    }
    juce::AudioBuffer<float> bypassBuffer (2, 4);
    for (int sample = 0; sample < bypassBuffer.getNumSamples(); ++sample)
    {
        bypassBuffer.setSample (0, sample, 0.1f * static_cast<float> (sample + 1));
        bypassBuffer.setSample (1, sample, -0.15f * static_cast<float> (sample + 1));
    }
    std::array<std::array<float, 4>, 2> bypassInput {};
    for (int channel = 0; channel < bypassBuffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < bypassBuffer.getNumSamples(); ++sample)
            bypassInput[static_cast<size_t> (channel)][static_cast<size_t> (sample)]
                = bypassBuffer.getSample (channel, sample);
    juce::MidiBuffer bypassMidi;
    processor.processBlock (bypassBuffer, bypassMidi);
    for (int channel = 0; channel < bypassBuffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < bypassBuffer.getNumSamples(); ++sample)
            if (std::abs (bypassBuffer.getSample (channel, sample)
                - bypassInput[static_cast<size_t> (channel)][static_cast<size_t> (sample)])
                > 1.0e-7f)
            {
                std::cerr << "Host bypass did not pass the audio through unchanged.\n";
                return 92;
            }
    bypassParameter->setValueNotifyingHost (0.0f);
    if (processor.parameters.getRawParameterValue ("pluginOn")->load() < 0.5f
        || std::abs (processor.parameters.getRawParameterValue ("amount")->load() - 0.63f)
            > 1.0e-6f)
    {
        std::cerr << "Disabling host bypass changed Dry/Wet.\n";
        return 95;
    }
    bypassEditor.reset();

    // Test blocks larger than prepareToPlay()'s nominal size in both modes;
    // processBlock must subdivide them into the kernel's prepared chunks.
    if (! processOversizedBlock (processor, false)
        || ! processOversizedBlock (processor, true))
    {
        std::cerr << "Oversized audio block processing produced a non-finite sample.\n";
        return 1;
    }

    // Manual knee controls select two-segment mode; segment/max-deviation
    // edits request random mode and fraction generation from the worker.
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

    // Poll with a deadline because worker rendering is asynchronous; a parameter
    // callback does not mean its prepared snapshot is already available.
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

    // Host session state includes custom Linear mode/fractions, Active flags,
    // and the complete Stage Order alongside registered APVTS values.
    linearSnapshot = processor.getTransferCurveParameters();
    auto persistedOrder = defaultTransferCurveStageOrder;
    if (! parseTransferCurveStageOrder ("CSPELF", persistedOrder)
        || ! processor.setTransferCurveStageOrder (persistedOrder)
        || ! processor.setActiveStage (static_cast<size_t> (TransferCurveStage::sinusoid), false))
        return 80;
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
    if (restored.stageOrder != persistedOrder)
        return 81;
    if (restored.activeStages[static_cast<size_t> (TransferCurveStage::sinusoid)])
        return 87;
    PkDistAudioProcessor oldStateTarget;
    PkDistAudioProcessor oldStateSource;
    auto oldTree = oldStateSource.parameters.copyState();
    oldTree.setProperty ("transferCurveSequence", "ECPSL", nullptr);
    std::unique_ptr<juce::XmlElement> oldXml (oldTree.createXml());
    if (oldXml == nullptr)
        return 82;
    juce::MemoryBlock oldBinary;
    juce::AudioProcessor::copyXmlToBinary (*oldXml, oldBinary);
    oldStateTarget.setTransferCurveStageOrder (persistedOrder);
    oldStateTarget.setActiveStage (static_cast<size_t> (TransferCurveStage::linear), false);
    oldStateTarget.setStateInformation (oldBinary.getData(),
                                        static_cast<int> (oldBinary.getSize()));
    auto expectedLegacyOrder = defaultTransferCurveStageOrder;
    if (! parseLegacyTransferCurveStageOrder ("ECPSL", expectedLegacyOrder)
        || oldStateTarget.getTransferCurveStageOrder() != expectedLegacyOrder
        || oldStateTarget.getActiveStages() != std::array<bool, 6> { true, true, true, true, true, false }
        || std::abs (oldStateTarget.getTransferCurveParameters().filterCutoffHz - 20000.0) > 1.0e-3
        || oldStateTarget.getTransferCurveParameters().filterSlopeDbPerOctave != 6)
        return 83;

    // Compare worker output with an independent complete-wet reference, then
    // repeat after detector, oversampling, and DC settings change.
    processor.parameters.getParameter ("rmsNormalize")->setValueNotifyingHost (1.0f);
    processOversizedBlock (processor, false);
    const auto referenceParameters = processor.getTransferCurveParameters();
    const auto referenceCurve = prepareTransferCurve (referenceParameters);
    CompansionParameters referenceCompansion;
    referenceCompansion.levelIndependence = processor.parameters.getRawParameterValue (
        "levelIndependence")->load();
    referenceCompansion.attackMilliseconds = processor.parameters.getRawParameterValue (
        "compansionAttackMs")->load();
    referenceCompansion.releaseMilliseconds = processor.parameters.getRawParameterValue (
        "compansionReleaseMs")->load();
    const auto expectedGain = calculateCompleteWetRmsGain (referenceCurve,
        referenceCompansion, 48000.0,
        processor.parameters.getRawParameterValue ("oversampling4x")->load() >= 0.5f,
        processor.parameters.getRawParameterValue ("removeDc")->load());
    const auto gainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds (10);
    while (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5
           && std::chrono::steady_clock::now() < gainDeadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (std::abs (static_cast<double> (processor.getNormalizationGain()) - expectedGain) > 1.0e-5)
    {
        std::cerr << "Normalization worker did not use the complete wet processing reference.\n";
        return 11;
    }

    processor.parameters.getParameter ("levelIndependence")->setValueNotifyingHost (1.0f);
    processor.parameters.getParameter ("oversampling4x")->setValueNotifyingHost (1.0f);
    processor.parameters.getParameter ("removeDc")->setValueNotifyingHost (1.0f);
    if (! processor.setTransferCurveStageOrder (persistedOrder))
        return 84;
    const auto changedParameters = processor.getTransferCurveParameters();
    const auto changedCurve = prepareTransferCurve (changedParameters);
    referenceCompansion.levelIndependence = 1.0;
    const auto changedExpectedGain = calculateCompleteWetRmsGain (changedCurve,
        referenceCompansion, 48000.0, true, 1.0f);
    const auto changedGainDeadline = std::chrono::steady_clock::now()
                                   + std::chrono::seconds (10);
    while (std::abs (static_cast<double> (processor.getNormalizationGain())
                     - changedExpectedGain) > 1.0e-5
           && std::chrono::steady_clock::now() < changedGainDeadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (std::abs (static_cast<double> (processor.getNormalizationGain())
                  - changedExpectedGain) > 1.0e-5)
    {
        std::cerr << "Normalization reference was not recalculated for LI, oversampling, and DC changes.\n";
        return 12;
    }

    // The remaining checks cover host ranges and editor integration: value
    // mappings, editable labels, stage controls, and resize-safe layout bounds.
    // --- Validate parameter mappings and construct the real editor. ---
    // These checks cover GUI-facing JUCE ranges and attachments separately
    // from the DSP block tests at the start of main().
    PkDistAudioProcessor uiProcessor;
    for (const auto* id : { "normalizeTC", "normalizeEveryStage" })
        if (uiProcessor.parameters.getParameter (id) == nullptr)
        {
            std::cerr << "Missing transfer-curve normalization switch: " << id << '\n';
            return 49;
        }
    if (uiProcessor.getTransferCurveParameters().normalizeTC
        || uiProcessor.getTransferCurveParameters().normalizeEveryStage)
        return 50;
    for (const auto* id : { "levelIndependence", "compansionAttackMs", "compansionReleaseMs" })
        if (uiProcessor.parameters.getParameter (id) == nullptr)
            return 60;
    auto* levelParameter = uiProcessor.parameters.getParameter ("levelIndependence");
    auto* attackParameter = dynamic_cast<juce::RangedAudioParameter*> (
        uiProcessor.parameters.getParameter ("compansionAttackMs"));
    auto* releaseParameter = dynamic_cast<juce::RangedAudioParameter*> (
        uiProcessor.parameters.getParameter ("compansionReleaseMs"));
    if (std::abs (uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load()) > 1.0e-7f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load() - 5.0f) > 1.0e-6f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load() - 150.0f) > 1.0e-4f
        || std::abs (attackParameter->convertFrom0to1 (0.0f) - 1.0f) > 1.0e-6f
        || std::abs (attackParameter->convertFrom0to1 (1.0f / 3.0f) - 10.0f) > 1.0e-4f
        || std::abs (attackParameter->convertFrom0to1 (0.5f) - std::sqrt (1000.0f)) > 1.0e-3f
        || std::abs (attackParameter->convertFrom0to1 (2.0f / 3.0f) - 100.0f) > 1.0e-3f
        || std::abs (attackParameter->convertFrom0to1 (1.0f) - 1000.0f) > 1.0e-3f
        || std::abs (releaseParameter->convertFrom0to1 (0.0f) - 1.0f) > 1.0e-6f
        || std::abs (releaseParameter->convertFrom0to1 (1.0f / 3.0f) - 10.0f) > 1.0e-4f
        || std::abs (releaseParameter->convertFrom0to1 (0.5f) - std::sqrt (1000.0f)) > 1.0e-3f
        || std::abs (releaseParameter->convertFrom0to1 (2.0f / 3.0f) - 100.0f) > 1.0e-3f
        || std::abs (releaseParameter->convertFrom0to1 (1.0f) - 1000.0f) > 1.0e-3f
        || attackParameter->getNormalisableRange().interval != 0.0f
        || releaseParameter->getNormalisableRange().interval != 0.0f
        || levelParameter->getNormalisableRange().interval != 0.0f)
    {
        std::cerr << std::setprecision (10)
                  << "Compansion parameter defaults, mappings, or continuous ranges are incorrect: "
                  << uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load() << ' '
                  << uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load() << ' '
                  << uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load() << ' '
                  << attackParameter->convertFrom0to1 (1.0f / 3.0f) << ' '
                  << releaseParameter->convertFrom0to1 (0.5f) << ' '
                  << attackParameter->getNormalisableRange().interval << ' '
                  << releaseParameter->getNormalisableRange().interval << ' '
                  << levelParameter->getNormalisableRange().interval << '\n';
        return 61;
    }

    // Drive the same parameters through the host API. The listener must enforce
    // Release >= Attack even when no slider callback is involved.
    PkDistAudioProcessor hostAutomationProcessor;
    const auto setHostAutomationValue = [&hostAutomationProcessor] (
        const char* parameterID, float value)
    {
        auto* parameter = hostAutomationProcessor.parameters.getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };
    setHostAutomationValue ("compansionReleaseMs", 200.0f);
    setHostAutomationValue ("compansionAttackMs", 40.0f);
    if (std::abs (hostAutomationProcessor.parameters.getRawParameterValue (
                      "compansionReleaseMs")->load() - 40.0f) > 1.0e-4f)
        return 80;
    setHostAutomationValue ("compansionReleaseMs", 10.0f);
    if (std::abs (hostAutomationProcessor.parameters.getRawParameterValue (
                      "compansionReleaseMs")->load() - 40.0f) > 1.0e-4f)
        return 81;
    setHostAutomationValue ("compansionAttackMs", 5.0f);
    if (std::abs (hostAutomationProcessor.parameters.getRawParameterValue (
                      "compansionReleaseMs")->load() - 5.0f) > 1.0e-4f)
        return 82;

    // Logarithmic parameter mapping is checked at representative host positions
    // so both endpoints and inverse conversion are covered.
    auto* frequencyParameter = uiProcessor.parameters.getParameter ("frequency");
    if (std::abs (frequencyParameter->convertFrom0to1 (0.0f) - 0.1f) > 1.0e-6f
        || std::abs (frequencyParameter->convertFrom0to1 (1.0f / 3.0f) - 1.0f) > 1.0e-5f
        || std::abs (frequencyParameter->convertFrom0to1 (2.0f / 3.0f) - 10.0f) > 1.0e-4f
        || std::abs (frequencyParameter->convertFrom0to1 (1.0f) - 100.0f) > 1.0e-5f
        || std::abs (frequencyParameter->convertTo0to1 (1.0f) - 1.0f / 3.0f) > 1.0e-6f)
    {
        std::cerr << "Frequency parameter does not follow the requested logarithmic mapping.\n";
        return 39;
    }

    for (const auto* scalingID : { "sinusoidDepthScaling", "sinusoidFreqScaling" })
    {
        const auto* scalingParameter = uiProcessor.parameters.getParameter (scalingID);
        if (scalingParameter == nullptr
            || std::abs (scalingParameter->convertFrom0to1 (0.0f) + 1.0f) > 1.0e-6f
            || std::abs (scalingParameter->convertFrom0to1 (0.5f)) > 1.0e-6f
            || std::abs (scalingParameter->convertFrom0to1 (1.0f) - 1.0f) > 1.0e-6f
            || std::abs (uiProcessor.parameters.getRawParameterValue (scalingID)->load()) > 1.0e-6f)
        {
            std::cerr << "Sinusoid scaling parameter has an incorrect range or default: "
                      << scalingID << '\n';
            return 84;
        }
    }

    // Prepare non-default Linear values before editor construction; attachments
    // should initialize from APVTS rather than overwrite these host values.
    auto* positionParameter = uiProcessor.parameters.getParameter ("linearPosition");
    positionParameter->setValueNotifyingHost (positionParameter->convertTo0to1 (0.75f));
    auto* deviationParameter = uiProcessor.parameters.getParameter ("linearDeviation");
    deviationParameter->setValueNotifyingHost (deviationParameter->convertTo0to1 (-0.5f));
    auto* segmentsParameter = uiProcessor.parameters.getParameter ("linearSegments");
    segmentsParameter->setValueNotifyingHost (segmentsParameter->convertTo0to1 (6.0f));
    auto* maxDeviationParameter = uiProcessor.parameters.getParameter ("linearMaxDeviation");
    maxDeviationParameter->setValueNotifyingHost (maxDeviationParameter->convertTo0to1 (0.5f));

    // The editor is created exactly as a host would request it. Find helpers
    // below inspect its child Components by stable names without pixel capture.
    std::unique_ptr<juce::AudioProcessorEditor> editor (uiProcessor.createEditor());
    const auto findEditableValue = [&editor] (const juce::String& name) -> EditableValueLabel*
    // --- Check default stage geometry and measured slider/readout columns. ---
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* label = dynamic_cast<EditableValueLabel*> (editor->getChildComponent (index));
                label != nullptr && label->getName() == name)
                return label;
        return nullptr;
    };
    const auto findGroup = [&editor] (const juce::String& text) -> juce::GroupComponent*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* group = dynamic_cast<juce::GroupComponent*> (editor->getChildComponent (index));
                group != nullptr && group->getText() == text)
                return group;
        return nullptr;
    };
    const auto findSlider = [&editor] (const juce::String& name) -> juce::Slider*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* slider = dynamic_cast<juce::Slider*> (editor->getChildComponent (index));
                slider != nullptr && slider->getName() == name)
                return slider;
        return nullptr;
    };
    {
        constexpr std::array<const char*, 6> stageSectionNames
            { "Linear", "Exponential/Log", "Polynomial", "Sinusoid",
              "Clipping", "Filter (Low Pass)" };
        std::array<juce::GroupComponent*, 6> stageGroups {};
        for (size_t i = 0; i < stageSectionNames.size(); ++i)
        {
            stageGroups[i] = findGroup (stageSectionNames[i]);
            if (stageGroups[i] == nullptr)
            {
                std::cerr << "Missing stage section " << stageSectionNames[i] << '\n';
                return 99;
            }
        }
        if (editor->getWidth() != 1248 || stageGroups[0]->getX() != 12
            || stageGroups[0]->getX() >= stageGroups[1]->getX()
            || stageGroups[1]->getX() >= stageGroups[2]->getX()
            || stageGroups[2]->getX() >= stageGroups[3]->getX()
            || stageGroups[3]->getX() >= stageGroups[4]->getX()
            || stageGroups[4]->getX() != stageGroups[5]->getX()
            || stageGroups[4]->getY() >= stageGroups[5]->getY()
            || stageGroups[4]->getWidth() != stageGroups[5]->getWidth())
        {
            std::cerr << "Stage group geometry width=" << editor->getWidth();
            for (const auto* group : stageGroups)
                std::cerr << " [" << group->getX() << ',' << group->getY() << ','
                          << group->getWidth() << ',' << group->getHeight() << ']';
            std::cerr << '\n';
            return 99;
        }
        const auto* defaultTrack = findSlider ("linearPosition");
        // Curve sliders paint a 2 px inset at each end; check the visible travel.
        if (defaultTrack == nullptr || defaultTrack->getWidth() - 4 < 117.0)
        {
            std::cerr << "Unexpected default stage track width: "
                      << (defaultTrack != nullptr ? defaultTrack->getWidth() : -1) << '\n';
            return 100;
        }
        constexpr std::array<const char*, 8> ordinaryTrackIDs
            { "linearPosition", "singleCurve", "a1", "depth", "sinusoidDepthScaling",
              "sinusoidFreqScaling", "clipAmount", "filterCutoffHz" };
        for (const auto* id : ordinaryTrackIDs)
        {
            const auto* slider = findSlider (id);
            const auto* value = findEditableValue (id);
            if (slider == nullptr || value == nullptr
                || slider->getWidth() != defaultTrack->getWidth()
                || value->getX() != slider->getRight() + 2)
                return 101;
        }
        for (const auto* id : { "filterCutoffHz", "filterSlope" })
        {
            const auto* value = findEditableValue (id);
            if (value == nullptr
                || value->getWidth() < 50
                || value->getJustificationType() != juce::Justification::centredLeft)
                return 103;
        }
        const auto* cutoffSlider = findSlider ("filterCutoffHz");
        if (cutoffSlider == nullptr
            || std::abs (cutoffSlider->getNormalisableRange().convertFrom0to1 (1.0 / 3.0)
                         - 200.0) > 0.2
            || std::abs (cutoffSlider->getNormalisableRange().convertFrom0to1 (2.0 / 3.0)
                         - 2000.0) > 2.0)
            return 104;
        const auto* normalExpSlider = findSlider ("singleCurve");
        for (const auto* id : { "upperHalfReversal", "lowerHalfReversal" })
        {
            const auto* reversal = findSlider (id);
            if (reversal == nullptr || normalExpSlider == nullptr
                || reversal->getWidth() >= normalExpSlider->getWidth()
                || reversal->getRight() != normalExpSlider->getRight())
                return 102;
        }
    }
    const auto findNamedButton = [&editor] (const juce::String& name) -> juce::TextButton*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* button = dynamic_cast<juce::TextButton*> (editor->getChildComponent (index));
                button != nullptr && button->getName() == name)
                return button;
        return nullptr;
    };
    const auto findToggle = [&editor] (const juce::String& text) -> juce::ToggleButton*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (editor->getChildComponent (index));
                toggle != nullptr && toggle->getButtonText() == text)
                return toggle;
        return nullptr;
    };
    const auto findActiveToggle = [&editor] (const juce::String& name) -> juce::ToggleButton*
    {
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (editor->getChildComponent (index));
                toggle != nullptr && toggle->getName() == name)
                return toggle;
        return nullptr;
    };
    auto* depthParameter = dynamic_cast<juce::RangedAudioParameter*> (
        uiProcessor.parameters.getParameter ("depth"));
    auto* depthSlider = findSlider ("depth");
    auto* depthValue = findEditableValue ("depth");
    if (depthParameter == nullptr || depthSlider == nullptr || depthValue == nullptr
        || std::abs (depthParameter->getNormalisableRange().convertFrom0to1 (0.5f) - 0.25f)
            > 1.0e-6f
        || depthParameter->getNormalisableRange().start != 0.0f
        || depthParameter->getNormalisableRange().end != 1.0f)
        return 89;
    depthSlider->setValue (0.25, juce::sendNotificationSync);
    if (std::abs (depthSlider->getNormalisableRange().convertTo0to1 (depthSlider->getValue())
                  - 0.5) > 1.0e-6
        || std::abs (uiProcessor.getTransferCurveParameters().depth - 0.25) > 1.0e-6
        || depthValue->getText() != "0.25")
        return 90;
    depthValue->showEditor();
    if (auto* depthEditor = depthValue->getCurrentTextEditor())
    {
        depthEditor->setText ("0.25", false);
        depthValue->applyCurrentEntryAndContinueEditing();
    }
    else
        return 91;
    if (std::abs (uiProcessor.getTransferCurveParameters().depth - 0.25) > 1.0e-6
        || std::abs (depthSlider->getNormalisableRange().convertTo0to1 (depthSlider->getValue())
                     - 0.5) > 1.0e-6)
        return 92;
    depthValue->cancelCurrentEntryAndClose();
    depthParameter->setValueNotifyingHost (depthParameter->convertTo0to1 (0.0f));

    // This reusable geometry assertion is run at the default and enlarged sizes.
    // It checks overlap, required labels, and readout/track fit as one layout contract.
    const auto hasOptionsLayout = [&]
    {
        auto* oversampling = findToggle ("Oversampling 4x");
        auto* finalTC = findToggle ("Normalize Final TC");
        auto* stageTC = findToggle ("Normalize Multiple TC Stages");
        auto* rms = findToggle ("RMS Level Compensation");
        auto* dc = findToggle ("Remove DC");
        auto* reset = findNamedButton ("resetAll");
        auto* randomize = findNamedButton ("randomizeAll");
        auto* resetOrder = findNamedButton ("resetSequence");
        auto* randomizeSequence = findNamedButton ("randomizeSequence");
        juce::TextEditor* sequenceEditor = nullptr;
        juce::Label* sequenceLabel = nullptr;
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
        {
            if (auto* candidate = dynamic_cast<juce::TextEditor*> (
                    editor->getChildComponent (index));
                candidate != nullptr && candidate->getName() == "tcSequenceEditor")
                sequenceEditor = candidate;
            if (auto* candidate = dynamic_cast<juce::Label*> (
                    editor->getChildComponent (index));
                candidate != nullptr && candidate->getName() == "tcSequenceLabel")
                sequenceLabel = candidate;
        }
        juce::Label* compansionHeading = nullptr;
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* label = dynamic_cast<juce::Label*> (editor->getChildComponent (index));
                label != nullptr && label->getName() == "levelIndependenceHeading")
                compansionHeading = label;
        const std::array<juce::Slider*, 3> compansionSliders {
            findSlider ("levelIndependence"), findSlider ("compansionAttackMs"),
            findSlider ("compansionReleaseMs") };
        juce::Label* dspLoad = nullptr;
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* label = dynamic_cast<juce::Label*> (editor->getChildComponent (index));
                label != nullptr && label->getName() == "dspLoadReadout")
                dspLoad = label;
        if (oversampling == nullptr || finalTC == nullptr || stageTC == nullptr
            || rms == nullptr || dc == nullptr || dspLoad == nullptr || reset == nullptr
            || randomize == nullptr || resetOrder == nullptr || randomizeSequence == nullptr
            || sequenceEditor == nullptr || sequenceLabel == nullptr
            || compansionHeading == nullptr
            || reset->getButtonText() != "Reset All Stages"
            || randomize->getButtonText() != "Randomize All Stages"
            || std::any_of (compansionSliders.begin(), compansionSliders.end(),
                            [] (const auto* slider) { return slider == nullptr; }))
        {
            return false;
        }
        const auto buttonPair = reset->getBounds().getUnion (randomize->getBounds());
        const auto sequenceControls = sequenceLabel->getBounds().getUnion (
            randomizeSequence->getBounds());
        const auto resetFont = reset->getLookAndFeel().getTextButtonFont (*reset, reset->getHeight());
        const auto randomizeFont = randomize->getLookAndFeel().getTextButtonFont (
            *randomize, randomize->getHeight());
        const auto buttonsAvoidOptions = ! reset->getBounds().intersects (randomize->getBounds())
            && juce::GlyphArrangement::getStringWidth (resetFont, reset->getButtonText())
                <= static_cast<float> (reset->getWidth() - 4)
            && juce::GlyphArrangement::getStringWidth (randomizeFont, randomize->getButtonText())
                <= static_cast<float> (randomize->getWidth() - 4)
            && ! reset->getBounds().intersects (dspLoad->getBounds())
            && ! randomize->getBounds().intersects (dspLoad->getBounds())
            && ! reset->getBounds().intersects (oversampling->getBounds())
            && ! reset->getBounds().intersects (finalTC->getBounds())
            && ! reset->getBounds().intersects (stageTC->getBounds())
            && ! reset->getBounds().intersects (rms->getBounds())
            && ! reset->getBounds().intersects (dc->getBounds())
            && ! randomize->getBounds().intersects (oversampling->getBounds())
            && ! randomize->getBounds().intersects (finalTC->getBounds())
            && ! randomize->getBounds().intersects (stageTC->getBounds())
            && ! randomize->getBounds().intersects (rms->getBounds())
            && ! randomize->getBounds().intersects (dc->getBounds())
            && ! resetOrder->getBounds().intersects (randomizeSequence->getBounds())
            && ! sequenceLabel->getBounds().intersects (sequenceEditor->getBounds())
            && ! sequenceEditor->getBounds().intersects (randomizeSequence->getBounds())
            && ! sequenceLabel->getBounds().intersects (buttonPair)
            && ! sequenceEditor->getBounds().intersects (buttonPair)
            && ! randomizeSequence->getBounds().intersects (buttonPair)
            && ! reset->getBounds().intersects (sequenceLabel->getBounds())
            && ! reset->getBounds().intersects (sequenceEditor->getBounds())
            && ! reset->getBounds().intersects (resetOrder->getBounds())
            && ! reset->getBounds().intersects (randomizeSequence->getBounds())
            && ! sequenceLabel->getBounds().intersects (oversampling->getBounds())
            && ! sequenceLabel->getBounds().intersects (finalTC->getBounds())
            && ! sequenceLabel->getBounds().intersects (rms->getBounds())
            && ! sequenceEditor->getBounds().intersects (randomizeSequence->getBounds());
        if (! (oversampling->getY() == dspLoad->getY()
            && finalTC->getY() == stageTC->getY()
            && rms->getY() == dc->getY()
            && oversampling->getY() < finalTC->getY()
            && finalTC->getY() < rms->getY()
            && oversampling->getRight() <= dspLoad->getX()
            && finalTC->getRight() <= stageTC->getX()
            && rms->getRight() <= dc->getX()
            && reset->getY() == randomize->getY()
            && reset->getRight() <= randomize->getX()
            && sequenceLabel->getY() == dspLoad->getY()
            && sequenceLabel->getRight() <= sequenceEditor->getX()
            && sequenceEditor->getRight() <= resetOrder->getX()
            && resetOrder->getRight() <= randomizeSequence->getX()
            && randomize->getRight() <= editor->getWidth()
            && reset->getHeight() == findNamedButton ("resetLinear")->getHeight()
            && randomize->getHeight() == findNamedButton ("randomizeLinear")->getHeight()
            && reset->getY() > sequenceEditor->getBottom()
            && buttonPair.getCentreX() == sequenceControls.getCentreX()
            && compansionHeading->getBottom() <= compansionSliders[0]->getY()
            && buttonsAvoidOptions))
        {
            std::cerr << "Options primary layout failed: width=" << editor->getWidth()
                      << " buttonsAvoid=" << buttonsAvoidOptions
                      << " sequenceRight=" << sequenceEditor->getRight()
                      << " resetOrderX=" << resetOrder->getX()
                      << " resetRight=" << reset->getRight()
                      << " randomRight=" << randomize->getRight()
                      << " compHeadingBottom=" << compansionHeading->getBottom()
                      << " compSliderY=" << compansionSliders[0]->getY() << '\n';
            return false;
        }
        if (! editor->getLocalBounds().contains (sequenceLabel->getBounds())
            || ! editor->getLocalBounds().contains (sequenceEditor->getBounds())
            || ! editor->getLocalBounds().contains (randomizeSequence->getBounds())
            || sequenceLabel->getText() != "Stage Order"
            || resetOrder->getButtonText() != "Reset Order"
            || randomizeSequence->getButtonText() != "Rand Order"
            || resetOrder->getY() != dspLoad->getY()
            || randomizeSequence->getY() != dspLoad->getY()
            || resetOrder->getWidth() < juce::GlyphArrangement::getStringWidth (
                resetOrder->getLookAndFeel().getTextButtonFont (*resetOrder, resetOrder->getHeight()),
                resetOrder->getButtonText()) + 4.0f
            || randomizeSequence->getWidth() < juce::GlyphArrangement::getStringWidth (
                randomizeSequence->getLookAndFeel().getTextButtonFont (
                    *randomizeSequence, randomizeSequence->getHeight()),
                randomizeSequence->getButtonText()) + 4.0f
            || sequenceLabel->getBounds().intersects (compansionHeading->getBounds()))
        {
            return false;
        }
        for (const auto* slider : compansionSliders)
            if (sequenceEditor->getBounds().intersects (slider->getBounds())
                || randomizeSequence->getBounds().intersects (slider->getBounds()))
            {
                return false;
            }

        constexpr std::array<const char*, 19> standardTrackIDs {
            "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation",
            "singleCurve", "splitCurve", "expLogMix",
            "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase",
            "sinusoidDepthScaling", "sinusoidFreqScaling", "clipAmount", "threshold" };
        constexpr std::array<const char*, 19> standardTrackLabels {
            "Position", "Deviation", "# of Segments", "Max Deviation",
            "Single Curve", "Split Curve", "Exp/Log",
            "1st Order", "2nd Order", "3rd Order", "4th Order", "5th Order",
            "Depth", "# of Cycles", "Phase", "Depth Scaling", "Freq Scaling",
            "Clip Amount", "Clip Threshold" };
        constexpr std::array<const char*, 19> widestDisplayedValues {
            "0.999", "-1.000", "8", "1.000",
            "-20.00", "-20.00", "100% Log",
            "-1.00", "-1.00", "-1.00", "-1.00", "-1.00",
            "1.00", "100.00", "180", "1.00", "1.00", "1.00", "1.00" };
        constexpr std::array<const char*, 5> trackSectionNames {
            "Linear", "Exponential/Log", "Polynomial", "Sinusoid", "Clipping" };
        const auto* firstStandardTrack = findSlider (standardTrackIDs[0]);
        if (firstStandardTrack == nullptr)
        {
            return false;
        }
        const auto commonVisibleTrackWidth = firstStandardTrack->getWidth() - 4.0f;
        for (size_t i = 0; i < standardTrackIDs.size(); ++i)
        {
            const auto* track = findSlider (standardTrackIDs[i]);
            auto* value = findEditableValue (standardTrackIDs[i]);
            juce::Label* label = nullptr;
            for (auto index = 0; index < editor->getNumChildComponents(); ++index)
                if (auto* candidate = dynamic_cast<juce::Label*> (
                        editor->getChildComponent (index));
                    candidate != nullptr && candidate->getText() == standardTrackLabels[i])
                    label = candidate;
            const auto section = i < 4 ? size_t { 0 }
                : (i < 7 ? size_t { 1 } : (i < 12 ? size_t { 2 }
                : (i < 17 ? size_t { 3 } : size_t { 4 })));
            auto* group = findGroup (trackSectionNames[section]);
            if (track == nullptr || value == nullptr || label == nullptr
                || group == nullptr
                || track->getWidth() != firstStandardTrack->getWidth()
                || std::abs (static_cast<float> (track->getWidth()) - 4.0f
                             - commonVisibleTrackWidth) > 0.01f
                || track->getX() - label->getRight() != 0
                || value->getX() - track->getRight() != 2
                || label->getX() != group->getX() + 6
                || value->getRight() > group->getRight() - 1
                || juce::GlyphArrangement::getStringWidth (
                       value->getFont(), widestDisplayedValues[i])
                    > static_cast<float> (value->getWidth() - 7)
                || label->getRight() > track->getX()
                || track->getRight() >= value->getX())
            {
                std::cerr << "Stage row failed " << standardTrackIDs[i]
                          << " tW=" << (track ? track->getWidth() : -1)
                          << " lx=" << (label ? label->getX() : -1)
                          << " lr=" << (label ? label->getRight() : -1)
                          << " tx=" << (track ? track->getX() : -1)
                          << " tr=" << (track ? track->getRight() : -1)
                          << " vx=" << (value ? value->getX() : -1)
                          << " vr=" << (value ? value->getRight() : -1)
                          << " gr=" << (group ? group->getRight() : -1) << '\n';
                return false;
            }
        }
        const auto* standardExponentialTrack = findSlider ("singleCurve");
        const auto* upperReversalTrack = findSlider ("upperHalfReversal");
        const auto* lowerReversalTrack = findSlider ("lowerHalfReversal");
        if (standardExponentialTrack == nullptr || upperReversalTrack == nullptr
            || lowerReversalTrack == nullptr
            || upperReversalTrack->getX() <= standardExponentialTrack->getX()
            || lowerReversalTrack->getX() <= standardExponentialTrack->getX()
            || upperReversalTrack->getRight() != standardExponentialTrack->getRight()
            || lowerReversalTrack->getRight() != standardExponentialTrack->getRight()
            || upperReversalTrack->getWidth() >= standardExponentialTrack->getWidth()
            || lowerReversalTrack->getWidth() >= standardExponentialTrack->getWidth())
        {
            return false;
        }

        constexpr std::array<const char*, 3> compansionIDs
            { "levelIndependence", "compansionAttackMs", "compansionReleaseMs" };
        constexpr std::array<const char*, 3> compansionLabels
            { "Compansion Ratio", "Attack", "Release" };
        if (compansionHeading->getText() != "Level Independence"
            || juce::GlyphArrangement::getStringWidth (
                   compansionHeading->getFont(), compansionHeading->getText())
                > static_cast<float> (compansionHeading->getWidth()))
        {
            return false;
        }
        auto* referenceSliderLabel = static_cast<juce::Label*> (findEditableValue ("a1"));
        juce::Label* referenceParameterLabel = nullptr;
        for (auto index = 0; index < editor->getNumChildComponents(); ++index)
            if (auto* candidate = dynamic_cast<juce::Label*> (
                    editor->getChildComponent (index));
                candidate != nullptr && candidate->getText() == "1st Order")
                referenceParameterLabel = candidate;
        if (referenceSliderLabel == nullptr || referenceParameterLabel == nullptr)
        {
            return false;
        }
        for (size_t i = 0; i < compansionSliders.size(); ++i)
        {
            auto* value = findEditableValue (compansionIDs[i]);
            juce::Label* label = nullptr;
            for (auto index = 0; index < editor->getNumChildComponents(); ++index)
                if (auto* candidate = dynamic_cast<juce::Label*> (
                        editor->getChildComponent (index));
                    candidate != nullptr && candidate->getText() == compansionLabels[i])
                    label = candidate;
            if (value == nullptr || label == nullptr
                || (i == 0 && compansionHeading->getX() != label->getX())
                || compansionSliders[i]->getBounds().intersects (buttonPair)
                || label->getBounds().intersects (buttonPair)
                || value->getBounds().intersects (buttonPair)
                || label->getBottom() <= compansionHeading->getBottom()
                || label->getRight() > compansionSliders[i]->getX()
                || compansionSliders[i]->getRight() > value->getX()
                || juce::GlyphArrangement::getStringWidth (label->getFont(), label->getText())
                    > static_cast<float> (label->getWidth())
                || juce::GlyphArrangement::getStringWidth (value->getFont(),
                       i == 0 ? juce::String ("32:1") : value->getText())
                    > static_cast<float> (value->getWidth())
                || std::abs (label->getFont().getHeight()
                             - referenceParameterLabel->getFont().getHeight()) > 0.01f
                || std::abs (value->getFont().getHeight()
                             - referenceSliderLabel->getFont().getHeight()) > 0.01f
                || (i > 0 && compansionSliders[i]->getY()
                    < compansionSliders[i - 1]->getBottom() + 1))
            {
                return false;
            }
            if (compansionSliders[i]->getWidth()
                    < 0.37f * static_cast<float> (compansionHeading->getWidth())
                || (i > 0
                    && (compansionSliders[i]->getRight() != compansionSliders[0]->getRight()
                        || value->getX() != findEditableValue (compansionIDs[0])->getX()
                        || value->getRight()
                            != findEditableValue (compansionIDs[0])->getRight())))
                return false;
        }
        return true;
    };
    if (! hasOptionsLayout()
        || uiProcessor.parameters.getParameter ("rmsNormalize")->getName (128)
            != "RMS Level Compensation")
    {
        std::cerr << "Options labels or three-row layout are incorrect.\n";
        return 63;
    }
    // Order actions must preserve Active and continuous curve parameters while
    // updating the one complete permutation value and its editor field.
    auto* resetOrderButton = findNamedButton ("resetSequence");
    auto* randOrderButton = findNamedButton ("randomizeSequence");
    auto testOrder = defaultTransferCurveStageOrder;
    parseTransferCurveStageOrder ("CSPELF", testOrder);
    const auto activeBeforeOrderButtons = uiProcessor.getActiveStages();
    const auto depthBeforeOrderButtons = uiProcessor.parameters.getRawParameterValue (
        "depth")->load();
    uiProcessor.setTransferCurveStageOrder (testOrder);
    if (resetOrderButton == nullptr || randOrderButton == nullptr)
        return 93;
    resetOrderButton->onClick();
    if (uiProcessor.getTransferCurveStageOrder() != defaultTransferCurveStageOrder
        || uiProcessor.getActiveStages() != activeBeforeOrderButtons
        || std::abs (uiProcessor.parameters.getRawParameterValue ("depth")->load()
                     - depthBeforeOrderButtons) > 1.0e-7f)
        return 94;
    randOrderButton->onClick();
    if (! isValidTransferCurveStageOrder (uiProcessor.getTransferCurveStageOrder())
        || uiProcessor.getActiveStages() != activeBeforeOrderButtons
        || std::abs (uiProcessor.parameters.getRawParameterValue ("depth")->load()
                     - depthBeforeOrderButtons) > 1.0e-7f)
        return 95;
    auto* polynomialActive = findActiveToggle ("activeStagePolynomial");
    if (polynomialActive == nullptr || ! polynomialActive->getToggleState())
        return 96;
    polynomialActive->setToggleState (false, juce::sendNotificationSync);
    if (uiProcessor.getActiveStages()[static_cast<size_t> (TransferCurveStage::polynomial)])
        return 97;
    polynomialActive->setToggleState (true, juce::sendNotificationSync);
    if (! uiProcessor.getActiveStages()[static_cast<size_t> (TransferCurveStage::polynomial)])
        return 98;
    editor->setSize (editor->getWidth() + 100, editor->getHeight());
    if (! hasOptionsLayout())
    {
        std::cerr << "Options controls overlap after resizing the editor.\n";
        return 64;
    }

    // --- Exercise editable labels as a second route into attached parameters. ---
    // Enter applies a value while leaving the inline editor open; commit then
    // closes it, and cancel restores the last accepted display string.
    constexpr std::array<const char*, 15> displayedParameterIDs
        { "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase",
          "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal",
          "expLogMix", "clipAmount", "threshold" };
    if (findEditableValue ("amountValue") == nullptr)
        return 17;
    for (const auto* parameterID : displayedParameterIDs)
        if (findEditableValue (parameterID) == nullptr
            || ! findEditableValue (parameterID)->isEditableOnSingleClick())
            return 18;
    for (const auto* parameterID : linearParameterIDs)
        if (findEditableValue (parameterID) == nullptr
            || ! findEditableValue (parameterID)->isEditableOnSingleClick())
            return 19;
    for (const auto* parameterID : { "levelIndependence", "compansionAttackMs",
                                    "compansionReleaseMs" })
        if (findEditableValue (parameterID) == nullptr
            || ! findEditableValue (parameterID)->isEditableOnSingleClick())
            return 62;
    if (! findEditableValue ("amountValue")->isEditableOnSingleClick())
        return 32;

    const auto enterText = [] (EditableValueLabel& label, const juce::String& text)
    {
        label.showEditor();
        auto* textEditor = label.getCurrentTextEditor();
        if (textEditor == nullptr)
            return false;
        textEditor->setText (text, false);
        label.applyCurrentEntryAndContinueEditing();
        const auto remainedOpen = label.isBeingEdited();
        label.commitCurrentEntryAndClose();
        return remainedOpen && ! label.isBeingEdited();
    };
    const auto setHostFloat = [&uiProcessor] (const char* id, float value)
    {
        auto* parameter = uiProcessor.parameters.getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };

    // Attack and Release have a logarithmic pointer mapping, but typed values
    // remain native milliseconds and are corrected by the processor listener.
    auto* attackSlider = findSlider ("compansionAttackMs");
    auto* releaseSlider = findSlider ("compansionReleaseMs");
    auto* releaseValue = findEditableValue ("compansionReleaseMs");
    if (attackSlider == nullptr || releaseSlider == nullptr || releaseValue == nullptr
        || std::abs (attackSlider->valueToProportionOfLength (1.0) - 0.0) > 1.0e-6
        || std::abs (attackSlider->valueToProportionOfLength (10.0) - 1.0 / 3.0) > 1.0e-6
        || std::abs (attackSlider->valueToProportionOfLength (100.0) - 2.0 / 3.0) > 1.0e-6
        || std::abs (attackSlider->valueToProportionOfLength (1000.0) - 1.0) > 1.0e-6
        || std::abs (releaseSlider->valueToProportionOfLength (1.0) - 0.0) > 1.0e-6
        || std::abs (releaseSlider->valueToProportionOfLength (10.0) - 1.0 / 3.0) > 1.0e-6
        || std::abs (releaseSlider->valueToProportionOfLength (100.0) - 2.0 / 3.0) > 1.0e-6
        || std::abs (releaseSlider->valueToProportionOfLength (1000.0) - 1.0) > 1.0e-6)
    {
        std::cerr << "Compansion Release range or logarithmic slider travel is incorrect.\n";
        return 71;
    }
    if (! enterText (*releaseValue, "10")
        || std::abs (releaseSlider->getValue() - 10.0) > 1.0e-5
        || releaseValue->getText() != "10.00")
    {
        std::cerr << "Compansion Release editable value did not accept 10 ms.\n";
        return 72;
    }
    releaseSlider->setValue (150.0, juce::sendNotificationSync);

    auto* compansionRatioSlider = findSlider ("levelIndependence");
    auto* compansionRatioValue = findEditableValue ("levelIndependence");
    if (compansionRatioSlider == nullptr || compansionRatioValue == nullptr)
        return 67;
    constexpr std::array<double, 3> ratioSliderPositions { 0.0, 0.5, 1.0 };
    constexpr std::array<const char*, 3> expectedRatioTexts { "1:1", "2:1", "32:1" };
    for (size_t i = 0; i < ratioSliderPositions.size(); ++i)
    {
        compansionRatioSlider->setValue (ratioSliderPositions[i], juce::sendNotificationSync);
        if (compansionRatioValue->getText() != expectedRatioTexts[i])
        {
            std::cerr << "Compansion Ratio display is incorrect at slider position "
                      << ratioSliderPositions[i] << ": " << compansionRatioValue->getText() << '\n';
            return 68;
        }
    }
    if (! enterText (*compansionRatioValue, "2:1")
        || std::abs (compansionRatioSlider->getValue() - 0.5) > 1.0e-6
        || compansionRatioValue->getText() != "2:1")
    {
        std::cerr << "Editable compansion ratio did not map 2:1 back to midpoint travel.\n";
        return 69;
    }
    if (! enterText (*compansionRatioValue, "32:1")
        || std::abs (compansionRatioSlider->getValue() - 1.0) > 1.0e-6
        || compansionRatioValue->getText() != "32:1")
        return 70;
    compansionRatioSlider->setValue (0.0, juce::sendNotificationSync);

    // Prepared curve updates are asynchronous. Poll a generation predicate with
    // a deadline instead of assuming a parameter notification means DSP is ready.
    const auto waitForPrepared = [&uiProcessor] (const auto& predicate)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (3);
        while (std::chrono::steady_clock::now() < deadline)
        {
            const auto prepared = uiProcessor.getPreparedTransferCurve();
            if (predicate (prepared))
                return true;
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        return false;
    };
    setHostFloat ("normalizeTC", 1.0f);
    if (! waitForPrepared ([] (const auto& p) { return p.parameters.normalizeTC
                                                && ! p.parameters.normalizeEveryStage; }))
        return 51;
    setHostFloat ("normalizeTC", 0.0f);
    setHostFloat ("normalizeEveryStage", 1.0f);
    if (! waitForPrepared ([] (const auto& p) { return ! p.parameters.normalizeTC
                                                && p.parameters.normalizeEveryStage; }))
        return 52;
    setHostFloat ("normalizeTC", 1.0f);

    for (int step = 0; step < 18; ++step)
    {
        setHostFloat ("a2", -0.8f + static_cast<float> (step) * 0.07f);
        setHostFloat ("frequency", 70.0f + static_cast<float> (step));
    }
    setHostFloat ("a2", -0.73f);
    setHostFloat ("frequency", 98.5f);
    setHostFloat ("linearSegments", 8.0f);
    setHostFloat ("linearMaxDeviation", 0.91f);
    setHostFloat ("levelIndependence", 0.37f);
    setHostFloat ("compansionAttackMs", 12.345f);
    setHostFloat ("compansionReleaseMs", 456.789f);
    if (! waitForPrepared ([&] (const auto& p)
        {
            const auto latest = uiProcessor.getTransferCurveParameters();
            return p.parameters.normalizeTC && p.parameters.normalizeEveryStage
                && p.parameters.linearMode == LinearCurveMode::random
                && p.parameters.linearSegments == 8
                && std::abs (p.parameters.linearMaxDeviation - 0.91) < 1.0e-6
                && std::abs (p.parameters.frequency - 98.5) < 1.0e-4
                && std::abs (p.parameters.a2 + 0.73) < 1.0e-6
                && p.parameters.linearRandomFractions == latest.linearRandomFractions;
        }))
    {
        std::cerr << "Rapid normalized-curve changes did not coalesce to the final snapshot.\n";
        return 53;
    }

    // Host session state is a separate serialization route from .pkdist files.
    // Restore into a new processor and verify both APVTS and custom state.
    juce::MemoryBlock savedNormalizationState;
    uiProcessor.getStateInformation (savedNormalizationState);
    PkDistAudioProcessor restoredNormalizationProcessor;
    restoredNormalizationProcessor.setStateInformation (savedNormalizationState.getData(),
        static_cast<int> (savedNormalizationState.getSize()));
    auto restoredNormalization = restoredNormalizationProcessor.getTransferCurveParameters();
    if (! restoredNormalization.normalizeTC || ! restoredNormalization.normalizeEveryStage
        || std::abs (restoredNormalizationProcessor.parameters.getRawParameterValue (
                "levelIndependence")->load() - 0.37f) > 1.0e-6f
        || std::abs (restoredNormalizationProcessor.parameters.getRawParameterValue (
                "compansionAttackMs")->load() - 12.345f) > 1.0e-4f
        || std::abs (restoredNormalizationProcessor.parameters.getRawParameterValue (
                "compansionReleaseMs")->load() - 456.789f) > 1.0e-3f)
        return 54;

    // Remove newer properties to emulate an older saved host session. Missing
    // controls should take their documented defaults after ValueTree restore.
    auto oldState = uiProcessor.parameters.copyState();
    for (int i = oldState.getNumChildren() - 1; i >= 0; --i)
    {
        const auto id = oldState.getChild (i).getProperty ("id").toString();
        if (id == "normalizeTC" || id == "normalizeEveryStage"
            || id == "levelIndependence" || id == "compansionAttackMs"
            || id == "compansionReleaseMs")
            oldState.removeChild (i, nullptr);
    }
    juce::MemoryBlock legacyState;
    const auto legacyXml = oldState.createXml();
    juce::AudioProcessor::copyXmlToBinary (*legacyXml, legacyState);
    PkDistAudioProcessor legacyProcessor;
    legacyProcessor.setStateInformation (legacyState.getData(),
        static_cast<int> (legacyState.getSize()));
    if (legacyProcessor.getTransferCurveParameters().normalizeTC
        || legacyProcessor.getTransferCurveParameters().normalizeEveryStage
        || std::abs (legacyProcessor.parameters.getRawParameterValue (
                "levelIndependence")->load()) > 1.0e-7f
        || std::abs (legacyProcessor.parameters.getRawParameterValue (
                "compansionAttackMs")->load() - 5.0f) > 1.0e-6f
        || std::abs (legacyProcessor.parameters.getRawParameterValue (
                "compansionReleaseMs")->load() - 150.0f) > 1.0e-4f)
    {
        std::cerr << "Missing normalization switches or compansion parameters in older state did not default: "
                  << std::setprecision (10)
                  << legacyProcessor.parameters.getRawParameterValue ("levelIndependence")->load() << ' '
                  << legacyProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load() << ' '
                  << legacyProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load() << '\n';
        return 55;
    }

    auto* amountValue = findEditableValue ("amountValue");
    auto* frequencyValue = findEditableValue ("frequency");
    if (! enterText (*frequencyValue, "0.41")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("frequency")->load()
                     - 0.41f) > 1.0e-6f
        || frequencyValue->getText() != "0.41")
    {
        std::cerr << "Frequency numeric entry was quantized or failed to synchronize.\n";
        return 48;
    }

    auto* attackValue = findEditableValue ("compansionAttackMs");
    if (! enterText (*attackValue, "13.7")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load()
                     - 13.7f) > 1.0e-4f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load()
                     - 13.7f) > 1.0e-4f)
        return 63;

    releaseSlider->setValue (80.0, juce::sendNotificationSync);
    if (std::abs (releaseSlider->getValue() - 80.0) > 1.0e-4
        || std::abs (attackSlider->getValue() - 13.7) > 1.0e-4)
        return 73;
    releaseSlider->setValue (1.0, juce::sendNotificationSync);
    if (std::abs (releaseSlider->getValue() - 13.7) > 1.0e-4)
        return 74;
    if (! enterText (*releaseValue, "2")
        || std::abs (releaseSlider->getValue() - 13.7) > 1.0e-4
        || releaseValue->getText() != "13.70")
        return 75;

    releaseSlider->setValue (150.0, juce::sendNotificationSync);
    attackSlider->setValue (25.0, juce::sendNotificationSync);
    if (std::abs (releaseSlider->getValue() - 25.0) > 1.0e-4)
        return 76;
    releaseSlider->setValue (80.0, juce::sendNotificationSync);
    if (std::abs (releaseSlider->getValue() - 80.0) > 1.0e-4)
        return 77;

    setHostFloat ("compansionReleaseMs", 200.0f);
    setHostFloat ("compansionAttackMs", 40.0f);
    if (std::abs (uiProcessor.parameters.getRawParameterValue (
                      "compansionReleaseMs")->load() - 40.0f) > 1.0e-4f)
        return 78;
    setHostFloat ("compansionReleaseMs", 2.0f);
    if (std::abs (uiProcessor.parameters.getRawParameterValue (
                      "compansionReleaseMs")->load() - 40.0f) > 1.0e-4f)
        return 79;

    amountValue->showEditor();
    if (auto* textEditor = amountValue->getCurrentTextEditor())
    {
        textEditor->setText ("0.123456", false);
        amountValue->applyCurrentEntryAndContinueEditing();
        if (! amountValue->isBeingEdited()
            || textEditor->getText() != "0.12"
            || textEditor->getHighlightedRegion() != juce::Range<int> (0, 4)
            || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load()
                         - 0.123456f) > 1.0e-6f)
        {
            return 35;
        }

        textEditor->setText ("0.654321", false);
        amountValue->applyCurrentEntryAndContinueEditing();
        if (! amountValue->isBeingEdited()
            || textEditor->getText() != "0.65"
            || textEditor->getHighlightedRegion() != juce::Range<int> (0, 4)
            || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load()
                         - 0.654321f) > 1.0e-6f)
        {
            std::cerr << "A second Enter did not apply while retaining the editor.\n";
            return 36;
        }
        amountValue->hideEditor (false);
    }
    else
        return 37;

    const auto amountEntryApplied = enterText (*amountValue, "0.123456");
    if (! amountEntryApplied
        || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load() - 0.123456f) > 1.0e-6f
        || amountValue->getText() != "0.12")
    {
        std::cerr << "Enter did not apply and synchronize the Dry/Wet value.\n";
        return 20;
    }

    auto* expLogValue = findEditableValue ("expLogMix");
    expLogValue->showEditor();
    if (auto* textEditor = expLogValue->getCurrentTextEditor())
        textEditor->setText ("15% Log", false);
    else
        return 21;
    expLogValue->commitCurrentEntryAndClose();
    if (std::abs (uiProcessor.parameters.getRawParameterValue ("expLogMix")->load() - 0.15f) > 1.0e-6f
        || expLogValue->getText() != "15% Log")
    {
        std::cerr << "Focus loss did not apply percentage-form Exponential/Log input.\n";
        return 22;
    }
    if (! enterText (*expLogValue, "15")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("expLogMix")->load() - 0.15f) > 1.0e-6f
        || expLogValue->getText() != "15% Log"
        || ! enterText (*expLogValue, "15%")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("expLogMix")->load() - 0.15f) > 1.0e-6f)
    {
        std::cerr << "Plain and percent-form Exponential/Log input did not map to 15%.\n";
        return 33;
    }

    auto* positionValue = findEditableValue ("linearPosition");
    if (! enterText (*positionValue, "1.234")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("linearPosition")->load() - 0.999f) > 1.0e-6f
        || positionValue->getText() != "0.999"
        || uiProcessor.getTransferCurveParameters().linearMode != LinearCurveMode::twoSegment)
    {
        std::cerr << "Linear input did not clamp, update its parameter, and preserve mode selection.\n";
        return 23;
    }

    auto* deviationValue = findEditableValue ("linearDeviation");
    if (! enterText (*deviationValue, "-0.23456")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("linearDeviation")->load()
                     + 0.235f) > 1.0e-6f
        || deviationValue->getText() != "-0.235")
    {
        std::cerr << "Linear numeric input did not snap to its 0.001 parameter step.\n";
        return 24;
    }

    auto* segmentCountValue = findEditableValue ("linearSegments");
    if (! enterText (*segmentCountValue, "4.6")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("linearSegments")->load()
                     - 5.0f) > 1.0e-6f
        || segmentCountValue->getText() != "5")
    {
        std::cerr << "Integer Linear input did not snap to its step size.\n";
        return 34;
    }

    amountValue->showEditor();
    if (auto* textEditor = amountValue->getCurrentTextEditor())
    {
        textEditor->setText ("0.9", false);
        amountValue->applyCurrentEntryAndContinueEditing();
        if (! amountValue->isBeingEdited()
            || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load() - 0.9f) > 1.0e-6f)
            return 38;
        textEditor->setText ("0.75", false);
        amountValue->cancelCurrentEntryAndClose();
    }
    else
        return 25;
    if (amountValue->isBeingEdited()
        || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load() - 0.9f) > 1.0e-6f
        || amountValue->getText() != "0.90")
    {
        std::cerr << "Escape did not cancel entry and restore the current Dry/Wet display.\n";
        return 26;
    }

    auto* polynomialValue = findEditableValue ("a2");
    const auto polynomialParameter = uiProcessor.parameters.getRawParameterValue ("a2")->load();
    if (! enterText (*polynomialValue, "not-a-number")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("a2")->load()
                     - polynomialParameter) > 1.0e-7f
        || polynomialValue->getText() != juce::String (polynomialParameter, 2))
    {
        std::cerr << "Malformed input changed a parameter or failed to restore its display.\n";
        return 27;
    }
    if (! enterText (*polynomialValue, "nan")
        || std::abs (uiProcessor.parameters.getRawParameterValue ("a2")->load()
                     - polynomialParameter) > 1.0e-7f)
    {
        std::cerr << "Non-finite input changed a parameter.\n";
        return 28;
    }

    setHostFloat ("a2", 0.42f);
    if (polynomialValue->getText() != "0.42")
    {
        std::cerr << "Host parameter change did not update the formatted value display.\n";
        return 29;
    }
    polynomialValue->showEditor();
    if (auto* textEditor = polynomialValue->getCurrentTextEditor())
    {
        textEditor->setText ("-0.8", false);
        setHostFloat ("a2", -0.37f);
    }
    else
        return 30;
    if (polynomialValue->isBeingEdited()
        || std::abs (uiProcessor.parameters.getRawParameterValue ("a2")->load() + 0.37f) > 1.0e-6f
        || polynomialValue->getText() != "-0.37")
    {
        std::cerr << "Automation during editing did not cancel the draft and synchronize the display.\n";
        return 31;
    }

    auto* resetButton = findNamedButton ("resetAll");
    auto* randomizeButton = findNamedButton ("randomizeAll");
    if (resetButton == nullptr || randomizeButton == nullptr)
    {
        std::cerr << "Could not find the Linear Reset and Randomize editor buttons.\n";
        return 12;
    }

    constexpr std::array<const char*, 21> allSliderIDs
        { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation",
          "a1", "a2", "a3", "a4", "a5", "singleCurve", "splitCurve",
          "upperHalfReversal", "lowerHalfReversal", "expLogMix", "depth", "frequency",
          "phase", "clipAmount", "threshold", "sinusoidDepthScaling",
          "sinusoidFreqScaling" };
    constexpr std::array<const char*, 5> sectionNames
        { "Linear", "Exponential/Log", "Polynomial", "Sinusoid", "Clipping" };
    constexpr std::array<const char*, 5> resetButtonNames
        { "resetLinear", "resetExponentialLog", "resetPolynomial", "resetSinusoid",
          "resetClipping" };
    constexpr std::array<const char*, 5> randomizeButtonNames
        { "randomizeLinear", "randomizeExponentialLog", "randomizePolynomial",
          "randomizeSinusoid", "randomizeClipping" };
    constexpr std::array<const char*, 5> activeToggleNames
        { "activeStageLinear", "activeStageExponentialLog", "activeStagePolynomial",
          "activeStageSinusoid", "activeStageClipping" };
    constexpr std::array<std::array<const char*, 5>, 5> sectionLabels
        {{ { "Position", "Deviation", "# of Segments", "Max Deviation", nullptr },
           { "Single Curve", "Split Curve", "Upper Half Reversal", "Lower Half Reversal",
             "Exp/Log" },
           { "1st Order", "2nd Order", "3rd Order", "4th Order", "5th Order" },
           { "Depth", "# of Cycles", "Phase", "Depth Scaling", "Freq Scaling" },
           { "Clip Amount", "Clip Threshold", nullptr, nullptr, nullptr } }};
    const auto sectionControlsFit = [&]
    {
        constexpr std::array<std::array<const char*, 5>, 5> sectionValueIDs
            {{ { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation", nullptr },
               { "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal", "expLogMix" },
               { "a1", "a2", "a3", "a4", "a5" },
               { "depth", "frequency", "phase", "sinusoidDepthScaling", "sinusoidFreqScaling" },
               { "clipAmount", "threshold", nullptr, nullptr, nullptr } }};
        for (size_t section = 0; section < sectionNames.size(); ++section)
        {
            const auto* group = findGroup (sectionNames[section]);
            auto* reset = findNamedButton (resetButtonNames[section]);
            auto* randomize = findNamedButton (randomizeButtonNames[section]);
            juce::ToggleButton* active = nullptr;
            for (auto index = 0; index < editor->getNumChildComponents(); ++index)
                if (auto* candidate = dynamic_cast<juce::ToggleButton*> (
                        editor->getChildComponent (index));
                    candidate != nullptr && candidate->getName() == activeToggleNames[section])
                    active = candidate;
            if (group == nullptr || reset == nullptr || randomize == nullptr || active == nullptr
                || reset->getY() != randomize->getY()
                || active->getButtonText() != "Active"
                || ! active->getToggleState()
                || active->getX() != group->getX() + 6
                || active->getRight() > reset->getX()
                || reset->getRight() > randomize->getX()
                || ! group->getBounds().contains (reset->getBounds())
                || ! group->getBounds().contains (active->getBounds())
                || ! group->getBounds().contains (randomize->getBounds()))
                return false;

            const auto resetFont = reset->getLookAndFeel().getTextButtonFont (*reset, reset->getHeight());
            const auto randomFont = randomize->getLookAndFeel().getTextButtonFont (
                *randomize, randomize->getHeight());
            if (juce::GlyphArrangement::getStringWidth (resetFont, reset->getButtonText())
                    > static_cast<float> (reset->getWidth() - 4)
                || juce::GlyphArrangement::getStringWidth (randomFont, randomize->getButtonText())
                    > static_cast<float> (randomize->getWidth() - 4))
                return false;

            for (const auto* parameterID : sectionValueIDs[section])
            {
                if (parameterID == nullptr)
                    continue;
                auto* value = findEditableValue (parameterID);
                if (value == nullptr || ! group->getBounds().contains (value->getBounds())
                    || value->getBounds().intersects (active->getBounds())
                    || value->getBounds().intersects (reset->getBounds())
                    || value->getBounds().intersects (randomize->getBounds()))
                    return false;
            }
            for (const auto* labelText : sectionLabels[section])
            {
                if (labelText == nullptr)
                    continue;
                juce::Label* parameterLabel = nullptr;
                for (auto index = 0; index < editor->getNumChildComponents(); ++index)
                    if (auto* label = dynamic_cast<juce::Label*> (editor->getChildComponent (index));
                        label != nullptr && label->getText() == labelText)
                        parameterLabel = label;
                if (parameterLabel == nullptr || ! group->getBounds().contains (
                        parameterLabel->getBounds())
                    || parameterLabel->getBounds().intersects (active->getBounds())
                    || parameterLabel->getBounds().intersects (reset->getBounds())
                    || parameterLabel->getBounds().intersects (randomize->getBounds())
                    || juce::GlyphArrangement::getStringWidth (
                        parameterLabel->getFont(), parameterLabel->getText())
                        > static_cast<float> (parameterLabel->getWidth()))
                    return false;
            }
        }
        return true;
    };
    if (! sectionControlsFit())
    {
        std::cerr << "Section Reset/Rand buttons or labels overlap or fall outside their section.\n";
        return 65;
    }

    const auto findSliderIndex = [&allSliderIDs] (const char* id)
    {
        for (size_t i = 0; i < allSliderIDs.size(); ++i)
            if (std::strcmp (allSliderIDs[i], id) == 0)
                return i;
        return allSliderIDs.size();
    };
    const auto sectionRandomizerWorks = [&] (const char* buttonName,
                                             std::initializer_list<const char*> sectionIDs)
    {
        std::array<bool, allSliderIDs.size()> isInSection {};
        for (const auto* id : sectionIDs)
        {
            const auto index = findSliderIndex (id);
            if (index == allSliderIDs.size())
                return false;
            isInSection[index] = true;
            auto* parameter = uiProcessor.parameters.getParameter (id);
            parameter->setValueNotifyingHost (0.0f);
        }
        std::array<float, allSliderIDs.size()> before {};
        for (size_t i = 0; i < allSliderIDs.size(); ++i)
            before[i] = uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load();
        const auto normalizeTCBefore = uiProcessor.getTransferCurveParameters().normalizeTC;
        const auto normalizeStagesBefore = uiProcessor.getTransferCurveParameters().normalizeEveryStage;
        const auto activeStagesBefore = uiProcessor.getActiveStages();
        const auto stageOrderBefore = uiProcessor.getTransferCurveStageOrder();
        const std::array<float, 3> compansionBefore {
            uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load(),
            uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load(),
            uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load() };
        auto* button = findNamedButton (buttonName);
        if (button == nullptr || button->getButtonText() != "Rand")
            return false;
        button->onClick();

        auto changedInSection = false;
        for (size_t i = 0; i < allSliderIDs.size(); ++i)
        {
            const auto after = uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load();
            if (isInSection[i])
                changedInSection |= std::abs (after - before[i]) > 1.0e-7f;
            else if (std::abs (after - before[i]) > 1.0e-7f)
                return false;
        }
        const auto parameters = uiProcessor.getTransferCurveParameters();
        return changedInSection && parameters.normalizeTC == normalizeTCBefore
            && parameters.normalizeEveryStage == normalizeStagesBefore
            && uiProcessor.getActiveStages() == activeStagesBefore
            && uiProcessor.getTransferCurveStageOrder() == stageOrderBefore
            && std::abs (uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load()
                         - compansionBefore[0]) < 1.0e-7f
            && std::abs (uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load()
                         - compansionBefore[1]) < 1.0e-5f
            && std::abs (uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load()
                         - compansionBefore[2]) < 1.0e-4f;
    };

    if (! sectionRandomizerWorks ("randomizeLinear",
            { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" })
        || ! sectionRandomizerWorks ("randomizeExponentialLog",
            { "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal", "expLogMix" })
        || ! sectionRandomizerWorks ("randomizePolynomial", { "a1", "a2", "a3", "a4", "a5" })
        || ! sectionRandomizerWorks ("randomizeSinusoid", { "depth", "frequency", "phase",
            "sinusoidDepthScaling", "sinusoidFreqScaling" })
        || ! sectionRandomizerWorks ("randomizeClipping", { "clipAmount", "threshold" }))
    {
        std::cerr << "A section Rand button changed controls outside its own section.\n";
        return 56;
    }

    constexpr std::array<float, allSliderIDs.size()> sectionResetValues
        { 0.5f, 0.0f, 3.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
          0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f,
          0.0f, 0.0f };
    constexpr std::array<float, allSliderIDs.size()> sectionCustomValues
        { 0.75f, -0.5f, 6.0f, 0.5f, 0.3f, -0.4f, 0.2f, -0.3f, 0.4f,
          4.0f, 6.0f, 0.75f, 0.25f, 0.8f, 0.6f, 1.5f, 60.0f, 0.8f, 0.6f,
          -0.4f, 0.6f };
    constexpr std::array<const char*, 9> unrelatedSettingIDs
        { "amount", "normalizeTC", "normalizeEveryStage", "rmsNormalize", "removeDc",
          "oversampling4x", "levelIndependence", "compansionAttackMs", "compansionReleaseMs" };
    const auto sectionResetWorks = [&] (const char* buttonName,
                                        std::initializer_list<const char*> sectionIDs,
                                        bool resetsLinearMode)
    {
        std::array<bool, allSliderIDs.size()> isInSection {};
        for (const auto* id : sectionIDs)
        {
            const auto index = findSliderIndex (id);
            if (index == allSliderIDs.size())
                return false;
            isInSection[index] = true;
        }
        for (size_t i = 0; i < allSliderIDs.size(); ++i)
            setHostFloat (allSliderIDs[i], sectionCustomValues[i]);

        std::array<float, allSliderIDs.size()> beforeSliders {};
        for (size_t i = 0; i < allSliderIDs.size(); ++i)
            beforeSliders[i] = uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load();
        std::array<float, unrelatedSettingIDs.size()> beforeSettings {};
        for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
            beforeSettings[i] = uiProcessor.parameters.getRawParameterValue (
                unrelatedSettingIDs[i])->load();
        const auto previousLinearMode = uiProcessor.getTransferCurveParameters().linearMode;
        const auto activeBefore = uiProcessor.getActiveStages();
        const auto orderBefore = uiProcessor.getTransferCurveStageOrder();
        auto* button = findNamedButton (buttonName);
        if (button == nullptr || button->getButtonText() != "Reset")
            return false;
        button->onClick();

        for (size_t i = 0; i < allSliderIDs.size(); ++i)
        {
            const auto after = uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load();
            const auto expected = isInSection[i] ? sectionResetValues[i] : beforeSliders[i];
            if (std::abs (after - expected) > 1.0e-5f)
            {
                std::cerr << buttonName << " changed " << allSliderIDs[i]
                          << " to " << after << ", expected " << expected << '\n';
                return false;
            }
        }
        for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
            if (std::abs (uiProcessor.parameters.getRawParameterValue (
                    unrelatedSettingIDs[i])->load() - beforeSettings[i]) > 1.0e-5f)
            {
                std::cerr << buttonName << " changed unrelated setting "
                          << unrelatedSettingIDs[i] << '\n';
                return false;
            }

        const auto currentCurve = uiProcessor.getTransferCurveParameters();
        const auto expectedMode = resetsLinearMode ? LinearCurveMode::twoSegment : previousLinearMode;
        if (currentCurve.linearMode != expectedMode)
            std::cerr << buttonName << " changed the Linear mode.\n";
        return currentCurve.linearMode == expectedMode
            && uiProcessor.getActiveStages() == activeBefore
            && uiProcessor.getTransferCurveStageOrder() == orderBefore;
    };
    const auto linearResetWorks = sectionResetWorks ("resetLinear",
        { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" }, true);
    const auto exponentialResetWorks = sectionResetWorks ("resetExponentialLog",
        { "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal", "expLogMix" }, false);
    const auto polynomialResetWorks = sectionResetWorks (
        "resetPolynomial", { "a1", "a2", "a3", "a4", "a5" }, false);
    const auto sinusoidResetWorks = sectionResetWorks (
        "resetSinusoid", { "depth", "frequency", "phase", "sinusoidDepthScaling",
            "sinusoidFreqScaling" }, false);
    const auto clippingResetWorks = sectionResetWorks (
        "resetClipping", { "clipAmount", "threshold" }, false);
    if (! linearResetWorks || ! exponentialResetWorks || ! polynomialResetWorks
        || ! sinusoidResetWorks || ! clippingResetWorks)
    {
        std::cerr << "Section Reset results: linear=" << linearResetWorks
                  << " exponential/log=" << exponentialResetWorks
                  << " polynomial=" << polynomialResetWorks
                  << " sinusoid=" << sinusoidResetWorks
                  << " clipping=" << clippingResetWorks << '\n';
        return 66;
    }

    setHostFloat ("amount", 0.64f);
    setHostFloat ("normalizeTC", 1.0f);
    setHostFloat ("normalizeEveryStage", 1.0f);
    setHostFloat ("rmsNormalize", 1.0f);
    setHostFloat ("removeDc", 1.0f);
    setHostFloat ("oversampling4x", 1.0f);
    setHostFloat ("levelIndependence", 0.31f);
    setHostFloat ("compansionAttackMs", 9.876f);
    setHostFloat ("compansionReleaseMs", 321.123f);
    if (! uiProcessor.setTransferCurveStageOrder (persistedOrder))
        return 85;
    uiProcessor.setActiveStage (static_cast<size_t> (TransferCurveStage::sinusoid), false);
    std::array<float, unrelatedSettingIDs.size()> settingsBeforeGlobalReset {};
    for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
        settingsBeforeGlobalReset[i] = uiProcessor.parameters.getRawParameterValue (
            unrelatedSettingIDs[i])->load();

    resetButton->onClick();
    const auto resetCurve = uiProcessor.getTransferCurveParameters();
    auto globalResetSlidersAtDefaults = true;
    for (size_t i = 0; i < allSliderIDs.size(); ++i)
        globalResetSlidersAtDefaults &= std::abs (
            uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load()
            - sectionResetValues[i]) <= 1.0e-5f;
    auto globalResetPreservedSettings = true;
    for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
        globalResetPreservedSettings &= std::abs (
            uiProcessor.parameters.getRawParameterValue (unrelatedSettingIDs[i])->load()
            - settingsBeforeGlobalReset[i]) <= 1.0e-5f;
    if (resetCurve.linearMode != LinearCurveMode::twoSegment
        || std::abs (resetCurve.linearPosition - 0.5) > 1.0e-6
        || std::abs (resetCurve.linearDeviation) > 1.0e-6
        || resetCurve.linearSegments != 3 || std::abs (resetCurve.linearMaxDeviation) > 1.0e-6
        || ! resetCurve.normalizeTC || ! resetCurve.normalizeEveryStage
        || ! globalResetSlidersAtDefaults || ! globalResetPreservedSettings
        || uiProcessor.getTransferCurveStageOrder() != persistedOrder
        || uiProcessor.getActiveStages()[static_cast<size_t> (TransferCurveStage::sinusoid)]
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

    std::array<float, allSliderIDs.size()> beforeGlobalRandomize {};
    for (size_t i = 0; i < allSliderIDs.size(); ++i)
        beforeGlobalRandomize[i] = uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load();
    const auto normalizeTCBeforeGlobal = uiProcessor.getTransferCurveParameters().normalizeTC;
    const auto normalizeStagesBeforeGlobal = uiProcessor.getTransferCurveParameters().normalizeEveryStage;
    const auto amountBeforeGlobal = uiProcessor.parameters.getRawParameterValue ("amount")->load();
    setHostFloat ("levelIndependence", 0.31f);
    setHostFloat ("compansionAttackMs", 9.876f);
    setHostFloat ("compansionReleaseMs", 321.123f);
    const std::array<float, 3> compansionBeforeGlobalRandomize {
        uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load(),
        uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load(),
        uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load() };
    std::array<float, unrelatedSettingIDs.size()> settingsBeforeGlobalRandomize {};
    for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
        settingsBeforeGlobalRandomize[i] = uiProcessor.parameters.getRawParameterValue (
            unrelatedSettingIDs[i])->load();
    randomizeButton->onClick();
    const auto randomizedCurve = uiProcessor.getTransferCurveParameters();
    auto globalRandomizeChangedSlider = false;
    for (size_t i = 0; i < allSliderIDs.size(); ++i)
        globalRandomizeChangedSlider |= std::abs (
            uiProcessor.parameters.getRawParameterValue (allSliderIDs[i])->load()
            - beforeGlobalRandomize[i]) > 1.0e-7f;
    auto globalRandomizePreservedSettings = true;
    for (size_t i = 0; i < unrelatedSettingIDs.size(); ++i)
        globalRandomizePreservedSettings &= std::abs (
            uiProcessor.parameters.getRawParameterValue (unrelatedSettingIDs[i])->load()
            - settingsBeforeGlobalRandomize[i]) <= 1.0e-5f;
    if (uiProcessor.getTransferCurveStageOrder() != persistedOrder)
        return 86;
    if (uiProcessor.getActiveStages()[static_cast<size_t> (TransferCurveStage::sinusoid)])
        return 88;
    if (randomizedCurve.linearMode != LinearCurveMode::random
        || randomizedCurve.linearPosition < 0.001 || randomizedCurve.linearPosition > 0.999
        || randomizedCurve.linearDeviation < -1.0 || randomizedCurve.linearDeviation > 1.0
        || randomizedCurve.linearSegments < 3 || randomizedCurve.linearSegments > 8
        || randomizedCurve.linearMaxDeviation < 0.0 || randomizedCurve.linearMaxDeviation > 1.0
        || ! randomizedCurve.normalizeTC || ! randomizedCurve.normalizeEveryStage
        || randomizedCurve.normalizeTC != normalizeTCBeforeGlobal
        || randomizedCurve.normalizeEveryStage != normalizeStagesBeforeGlobal
        || std::abs (uiProcessor.parameters.getRawParameterValue ("amount")->load()
                     - amountBeforeGlobal) > 1.0e-7f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("levelIndependence")->load()
                     - compansionBeforeGlobalRandomize[0]) > 1.0e-7f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionAttackMs")->load()
                     - compansionBeforeGlobalRandomize[1]) > 1.0e-5f
        || std::abs (uiProcessor.parameters.getRawParameterValue ("compansionReleaseMs")->load()
                     - compansionBeforeGlobalRandomize[2]) > 1.0e-4f
        || ! globalRandomizePreservedSettings
        || ! globalRandomizeChangedSlider)
    {
        std::cerr << "Randomize did not randomize Linear controls and select random mode.\n";
        return 14;
    }

    std::cout << "DelayLine initialization and oversized block processing checks passed.\n";
    return 0;
}
