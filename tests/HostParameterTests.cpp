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
    constexpr std::array<const char*, 45> expectedNames {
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
        "Stage Order #1", "Stage Order #2", "Stage Order #3", "Stage Order #4", "Stage Order #5",
        "Stage Order #6", "LI - Compansion Ratio", "LI - Attack", "LI - Release", "Plugin On"
    };
    if (processor.getParameters().size() != static_cast<int> (expectedNames.size()))
    { std::cerr << "Expected exactly 45 APVTS host parameters.\n"; return 1; }
    for (int i = 0; i < static_cast<int> (expectedNames.size()); ++i)
        if (processor.getParameters()[i]->getName (128) != expectedNames[static_cast<size_t> (i)])
        { std::cerr << "Parameter registration order/name mismatch at " << i + 1 << ": "
                    << processor.getParameters()[i]->getName (128) << '\n'; return 2; }
    if (processor.parameters.getParameter ("byps") != nullptr || processor.getBypassParameter() == nullptr)
    { std::cerr << "Expected wrapper-only standard Bypass adapter.\n"; return 3; }

    const auto stageOrderParams = std::array<const char*, 6> {
        "stageOrder1", "stageOrder2", "stageOrder3", "stageOrder4", "stageOrder5", "stageOrder6" };
    const auto assertOrderParameters = [&]
    {
        const auto order = processor.getTransferCurveStageOrder();
        for (size_t i = 0; i < 6; ++i)
        {
            auto* p = processor.parameters.getParameter (stageOrderParams[i]);
            if (std::abs (p->getValue() - static_cast<float> (order[i]) * 0.2f) > 1.0e-6f)
                return false;
        }
        return isValidTransferCurveStageOrder (order);
    };
    auto* position2 = processor.parameters.getParameter ("stageOrder2");
    position2->setValueNotifyingHost (0.6f);
    auto order = processor.getTransferCurveStageOrder();
    if (formatTransferCurveStageOrder (order) != "LSPECF" || ! assertOrderParameters()
        || position2->getText (position2->getValue(), 32) != "S"
        || std::abs (processor.parameters.getParameter ("stageOrder4")->getValue() - 0.2f) > 1.0e-6f)
    { std::cerr << "Stage Order swap/value formatting failed.\n"; return 4; }
    position2->setValueNotifyingHost (0.6f);
    if (formatTransferCurveStageOrder (processor.getTransferCurveStageOrder()) != "LSPECF")
    { std::cerr << "Selecting the current Stage Order value was not a no-op.\n"; return 5; }

    constexpr char target[] = "CSPELF";
    constexpr char letters[] = "LEPSCF";
    for (size_t i = 0; i < 6; ++i)
    {
        const auto index = static_cast<const char*> (std::memchr (letters, target[i], 6)) - letters;
        processor.parameters.getParameter (stageOrderParams[i])->setValueNotifyingHost (
            static_cast<float> (index) * 0.2f);
        if (! assertOrderParameters())
        { std::cerr << "Intermediate Stage Order was invalid during host position updates.\n"; return 6; }
    }
    if (formatTransferCurveStageOrder (processor.getTransferCurveStageOrder()) != target)
    { std::cerr << "Left-to-right host Stage Order changes gave the wrong permutation.\n"; return 7; }

    for (size_t i = 0; i < 6; ++i)
    {
        const auto id = std::array<const char*, 6> { "activeLinear", "activeExponentialLog",
            "activePolynomial", "activeSinusoid", "activeClipping", "activeFilter" }[i];
        auto* active = processor.parameters.getParameter (id);
        if (dynamic_cast<juce::AudioParameterBool*> (active) == nullptr) return 8;
        active->setValueNotifyingHost (i == 4 ? 0.0f : 1.0f);
        if (processor.getActiveStages()[i] != (i != 4))
        { std::cerr << "Host Active parameter did not update DSP state.\n"; return 9; }
        processor.setActiveStage (i, i == 4);
        if ((active->getValue() >= 0.5f) != (i == 4))
        { std::cerr << "DSP/UI Active setter did not update host parameter.\n"; return 10; }
    }
    auto* pluginOn = processor.parameters.getParameter ("pluginOn");
    auto* bypass = processor.getBypassParameter();
    pluginOn->setValueNotifyingHost (1.0f);
    if (bypass->getValue() != 0.0f) return 11;
    bypass->setValueNotifyingHost (1.0f);
    if (pluginOn->getValue() != 0.0f || bypass->getValue() != 1.0f) return 12;
    bypass->setValueNotifyingHost (0.0f);
    if (pluginOn->getValue() != 1.0f || bypass->getValue() != 0.0f) return 13;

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
    if (sequence == nullptr || reset == nullptr || randomize == nullptr || activeToggle == nullptr) return 14;
    auto* sinusoidActive = processor.parameters.getParameter ("activeSinusoid");
    activeToggle->setToggleState (false, juce::sendNotificationSync);
    if (sinusoidActive->getValue() >= 0.5f) return 18;
    sinusoidActive->setValueNotifyingHost (1.0f);
    if (! activeToggle->getToggleState()) return 19;
    sequence->setText ("FLEPSC", juce::dontSendNotification);
    sequence->onReturnKey();
    if (formatTransferCurveStageOrder (processor.getTransferCurveStageOrder()) != "FLEPSC"
        || ! assertOrderParameters()) return 15;
    reset->onClick();
    if (formatTransferCurveStageOrder (processor.getTransferCurveStageOrder()) != "LEPSCF"
        || ! assertOrderParameters()) return 16;
    randomize->onClick();
    if (! assertOrderParameters()) return 17;
    std::cout << "Host parameter registration, mappings, synchronization, and stage order checks passed.\n";
    return 0;
}
