#include "../PluginProcessor.h"

#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>

int main()
{
    PkDistAudioProcessor processor;
    constexpr std::array<const char*, 40> expectedNames {
        "Dry/Wet", "Linear - Position", "Linear - Deviation", "Linear - # of Segments",
        "Linear - Max Deviation", "Linear - Active", "E/L - Single Curve", "E/L - Split Curve",
        "E/L - Upper Half Reversal", "E/L - Lower Half Reversal", "E/L - Exp/Log", "E/L - Active",
        "Polynomial - 1st Order", "Polynomial - 2nd Order", "Polynomial - 3rd Order",
        "Polynomial - 4th Order", "Polynomial - 5th Order", "Polynomial - Active",
        "Sinusoid - Depth", "Sinusoid - # of Cycles", "Sinusoid - Phase",
        "Sinusoid - Depth Scaling", "Sinusoid - Freq Scaling", "Sinusoid - Active",
        "Clipping - Clip Amount", "Clipping - Clip Threshold", "Clipping - Active",
        "Filter - Cutoff", "Filter - Slope", "Filter - Active", "Oversampling 4x",
        "Normalize Final TC", "Normalize Multiple TC Stages", "RMS Level Compensation", "Remove DC",
        "Stage Order", "LI - Compansion Ratio", "LI - Attack", "LI - Release", "Plugin On"
    };
    if (processor.getParameters().size() != static_cast<int> (expectedNames.size()))
    { std::cerr << "Expected exactly 40 APVTS host parameters.\n"; return 1; }
    for (int i = 0; i < static_cast<int> (expectedNames.size()); ++i)
        if (processor.getParameters()[i]->getName (128) != expectedNames[static_cast<size_t> (i)])
        { std::cerr << "Parameter registration order/name mismatch at " << i + 1 << ": "
                    << processor.getParameters()[i]->getName (128) << '\n'; return 2; }
    if (processor.parameters.getParameter ("byps") != nullptr || processor.getBypassParameter() == nullptr)
    { std::cerr << "Expected wrapper-only standard Bypass adapter.\n"; return 3; }

    auto* stageOrder = dynamic_cast<juce::AudioParameterInt*> (
        processor.parameters.getParameter ("stageOrder"));
    auto* hostStageOrder = processor.parameters.getParameter ("stageOrder");
    auto* rangedStageOrder = dynamic_cast<juce::RangedAudioParameter*> (hostStageOrder);
    if (stageOrder == nullptr || rangedStageOrder == nullptr || stageOrder->get() != 0
        || hostStageOrder->getValue() != 0.0f
        || rangedStageOrder->getNormalisableRange().start != 0.0f
        || rangedStageOrder->getNormalisableRange().end != 719.0f
        || hostStageOrder->getNumSteps() != 720)
    { std::cerr << "Stage Order is not a 720-step normalized parameter.\n"; return 4; }

    for (int index = 0; index < transferCurveStageOrderPermutationCount; ++index)
    {
        const auto order = unrankTransferCurveStageOrder (index);
        if (! isValidTransferCurveStageOrder (order) || rankTransferCurveStageOrder (order) != index
            || decodeNormalizedTransferCurveStageOrder (
                   encodeNormalizedTransferCurveStageOrder (index)) != index)
        { std::cerr << "Permutation rank/unrank mismatch at index " << index << '\n'; return 5; }
    }
    if (formatTransferCurveStageOrder (unrankTransferCurveStageOrder (0)) != "LEPSCF"
        || formatTransferCurveStageOrder (unrankTransferCurveStageOrder (1)) != "LEPSFC"
        || formatTransferCurveStageOrder (unrankTransferCurveStageOrder (719)) != "FCSPEL"
        || decodeNormalizedTransferCurveStageOrder (-0.1) != 0
        || decodeNormalizedTransferCurveStageOrder (1.1) != 719)
    { std::cerr << "Stage Order enumeration endpoints or normalized clamping failed.\n"; return 6; }

    const auto assertStageOrder = [&] (int expectedIndex)
    {
        const auto current = processor.getTransferCurveStageOrder();
        return isValidTransferCurveStageOrder (current)
            && rankTransferCurveStageOrder (current) == expectedIndex
            && stageOrder->get() == expectedIndex
            && std::abs (hostStageOrder->getValue()
                         - static_cast<float> (encodeNormalizedTransferCurveStageOrder (expectedIndex)))
                < 1.0e-6f;
    };
    const auto setHostOrder = [&] (int index)
    {
        stageOrder->setValueNotifyingHost (
            static_cast<float> (encodeNormalizedTransferCurveStageOrder (index)));
    };
    setHostOrder (1);
    if (! assertStageOrder (1) || hostStageOrder->getText (hostStageOrder->getValue(), 32) != "LEPSFC")
    { std::cerr << "Host Stage Order index 1 did not select LEPSFC.\n"; return 7; }
    setHostOrder (719);
    if (! assertStageOrder (719) || hostStageOrder->getText (hostStageOrder->getValue(), 32) != "FCSPEL")
    { std::cerr << "Host Stage Order index 719 did not select FCSPEL.\n"; return 8; }
    setHostOrder (decodeNormalizedTransferCurveStageOrder (0.371));
    if (! assertStageOrder (decodeNormalizedTransferCurveStageOrder (0.371)))
    { std::cerr << "Normalized host Stage Order mapping did not synchronize.\n"; return 9; }

    for (size_t i = 0; i < 6; ++i)
    {
        const auto id = std::array<const char*, 6> { "activeLinear", "activeExponentialLog",
            "activePolynomial", "activeSinusoid", "activeClipping", "activeFilter" }[i];
        auto* active = processor.parameters.getParameter (id);
        if (dynamic_cast<juce::AudioParameterBool*> (active) == nullptr) return 10;
        active->setValueNotifyingHost (i == 4 ? 0.0f : 1.0f);
        if (processor.getActiveStages()[i] != (i != 4))
        { std::cerr << "Host Active parameter did not update DSP state.\n"; return 11; }
        processor.setActiveStage (i, i == 4);
        if ((active->getValue() >= 0.5f) != (i == 4))
        { std::cerr << "DSP/UI Active setter did not update host parameter.\n"; return 12; }
    }
    auto* pluginOn = processor.parameters.getParameter ("pluginOn");
    auto* bypass = processor.getBypassParameter();
    pluginOn->setValueNotifyingHost (1.0f);
    if (bypass->getValue() != 0.0f) return 13;
    bypass->setValueNotifyingHost (1.0f);
    if (pluginOn->getValue() != 0.0f || bypass->getValue() != 1.0f) return 14;
    bypass->setValueNotifyingHost (0.0f);
    if (pluginOn->getValue() != 1.0f || bypass->getValue() != 0.0f) return 15;

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    juce::TextEditor* sequence = nullptr;
    juce::TextButton* reset = nullptr;
    juce::TextButton* randomize = nullptr;
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
    {
        auto* child = editor->getChildComponent (i);
        if (child->getName() == "tcSequenceEditor") sequence = dynamic_cast<juce::TextEditor*> (child);
        if (child->getName() == "resetSequence") reset = dynamic_cast<juce::TextButton*> (child);
        if (child->getName() == "randomizeSequence") randomize = dynamic_cast<juce::TextButton*> (child);
    }
    juce::ToggleButton* activeToggle = nullptr;
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
        if (auto* toggle = dynamic_cast<juce::ToggleButton*> (editor->getChildComponent (i));
            toggle != nullptr && toggle->getName() == "activeStageSinusoid") activeToggle = toggle;
    if (sequence == nullptr || reset == nullptr || randomize == nullptr || activeToggle == nullptr) return 16;
    auto* sinusoidActive = processor.parameters.getParameter ("activeSinusoid");
    activeToggle->setToggleState (false, juce::sendNotificationSync);
    if (sinusoidActive->getValue() >= 0.5f) return 17;
    sinusoidActive->setValueNotifyingHost (1.0f);
    if (! activeToggle->getToggleState()) return 18;
    sequence->setText ("FLEPSC", juce::dontSendNotification);
    sequence->onReturnKey();
    const auto manualOrder = processor.getTransferCurveStageOrder();
    if (formatTransferCurveStageOrder (manualOrder) != "FLEPSC"
        || ! assertStageOrder (rankTransferCurveStageOrder (manualOrder))) return 18;
    reset->onClick();
    if (formatTransferCurveStageOrder (processor.getTransferCurveStageOrder()) != "LEPSCF"
        || ! assertStageOrder (0)) return 19;
    randomize->onClick();
    if (! assertStageOrder (rankTransferCurveStageOrder (
            processor.getTransferCurveStageOrder()))) return 20;

    PkDistAudioProcessor oldStateSource;
    auto oldTree = oldStateSource.parameters.copyState();
    for (auto childIndex = oldTree.getNumChildren(); --childIndex >= 0;)
        if (oldTree.getChild (childIndex).getProperty ("id").toString() == "stageOrder")
            oldTree.removeChild (childIndex, nullptr);
    const auto oldOrder = unrankTransferCurveStageOrder (719);
    for (size_t i = 0; i < oldOrder.size(); ++i)
    {
        juce::ValueTree oldParameter ("PARAM");
        oldParameter.setProperty ("id", "stageOrder" + juce::String (static_cast<int> (i + 1)), nullptr);
        oldParameter.setProperty ("value", static_cast<float> (oldOrder[i]) * 0.2f, nullptr);
        oldTree.appendChild (oldParameter, nullptr);
    }
    std::unique_ptr<juce::XmlElement> oldXml (oldTree.createXml());
    juce::MemoryBlock oldState;
    juce::AudioProcessor::copyXmlToBinary (*oldXml, oldState);
    PkDistAudioProcessor restoredProcessor;
    restoredProcessor.setStateInformation (oldState.getData(), static_cast<int> (oldState.getSize()));
    if (restoredProcessor.getTransferCurveStageOrder() != oldOrder
        || dynamic_cast<juce::AudioParameterInt*> (
               restoredProcessor.parameters.getParameter ("stageOrder"))->get() != 719)
    { std::cerr << "Legacy six-parameter Stage Order state was not preserved.\n"; return 21; }
    std::cout << "Host parameter registration, mappings, synchronization, and stage order checks passed.\n";
    return 0;
}
