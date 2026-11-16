#include "../PluginEditor.h"

#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>

// ======================================================================================================
// Verifies the host parameter contract and state synchronization exposed by PkDistAudioProcessor, including
// registration names/order, normalized mappings, bypass, stage order, and preset round trips.
// ======================================================================================================

// ======================================================================================================
// Runs the assertions against the same AudioProcessor parameter objects a host such as Max receives.
// ======================================================================================================
int main()
{
    juce::ScopedJuceInitialiser_GUI guiInitialiser;
    PkDistAudioProcessor processor;
    // Hosts see parameters in registration order, including the wrapper-only
    // standard Bypass adapter reported separately by JUCE.
    // First assert the stable host contract: parameter count/order/names and
    // the 720-value Stage Order encoding are independent of GUI presentation.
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

    // Rank/unrank is the stable mapping contract: each 0..719 integer identifies
    // one lexicographic permutation and normalized values clamp at the endpoints.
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

    // This helper checks all three views at once: packed DSP order, integer
    // parameter value, and the host-normalized value.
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

    // Active booleans and Plugin On are bidirectional: APVTS host automation
    // updates processor state, and processor setters notify host/UI observers.
    // Each Active parameter is a JUCE bool, but the processor exposes it as a
    // plain bool array consumed by the kernel's next block snapshot.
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
    // Standard host Bypass has the inverse polarity from Plugin On. Test both
    // directions through JUCE notification methods rather than calling helpers.
    auto* pluginOn = processor.parameters.getParameter ("pluginOn");
    auto* bypass = processor.getBypassParameter();
    pluginOn->setValueNotifyingHost (1.0f);
    if (bypass->getValue() != 0.0f) return 13;
    bypass->setValueNotifyingHost (1.0f);
    if (pluginOn->getValue() != 0.0f || bypass->getValue() != 1.0f) return 14;
    bypass->setValueNotifyingHost (0.0f);
    if (pluginOn->getValue() != 1.0f || bypass->getValue() != 0.0f) return 15;

    // Construct the real JUCE editor and locate named child components. These
    // assertions check attachments and callbacks without relying on screen pixels.
    auto* editor = processor.createEditorAndMakeActive();
    juce::TextEditor* sequence = nullptr;
    juce::TextButton* reset = nullptr;
    juce::TextButton* randomize = nullptr;
    juce::TextButton* savePreset = nullptr;
    juce::TextButton* loadPreset = nullptr;
    juce::Slider* compansionRatioSlider = nullptr;
    juce::Slider* compansionReleaseSlider = nullptr;
    juce::Label* compansionRatioValue = nullptr;
    juce::Label* loadedPresetName = nullptr;
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
    {
        auto* child = editor->getChildComponent (i);
        if (child->getName() == "tcSequenceEditor") sequence = dynamic_cast<juce::TextEditor*> (child);
        if (child->getName() == "resetSequence") reset = dynamic_cast<juce::TextButton*> (child);
        if (child->getName() == "randomizeSequence") randomize = dynamic_cast<juce::TextButton*> (child);
        if (child->getName() == "savePreset") savePreset = dynamic_cast<juce::TextButton*> (child);
        if (child->getName() == "loadPreset") loadPreset = dynamic_cast<juce::TextButton*> (child);
        if (child->getName() == "levelIndependence")
        {
            if (auto* slider = dynamic_cast<juce::Slider*> (child)) compansionRatioSlider = slider;
            if (auto* label = dynamic_cast<juce::Label*> (child)) compansionRatioValue = label;
        }
        if (child->getName() == "loadedPresetName")
            loadedPresetName = dynamic_cast<juce::Label*> (child);
        if (child->getName() == "compansionReleaseMs") compansionReleaseSlider = dynamic_cast<juce::Slider*> (child);
    }
    juce::ToggleButton* activeToggle = nullptr;
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
        if (auto* toggle = dynamic_cast<juce::ToggleButton*> (editor->getChildComponent (i));
            toggle != nullptr && toggle->getName() == "activeStageSinusoid") activeToggle = toggle;
    if (sequence == nullptr || reset == nullptr || randomize == nullptr || activeToggle == nullptr) return 16;
    if (savePreset == nullptr || loadPreset == nullptr || compansionRatioSlider == nullptr
        || compansionRatioValue == nullptr
        || compansionReleaseSlider == nullptr || savePreset->getButtonText() != "Save Preset"
        || loadPreset->getButtonText() != "Load Preset"
        || savePreset->getWidth() != loadPreset->getWidth()
        || savePreset->getY() != loadPreset->getY()
        || savePreset->getRight() >= loadPreset->getX()
        || savePreset->getX() < compansionRatioValue->getRight()
        || loadedPresetName == nullptr
        || (savePreset->getX() + loadPreset->getRight()) / 2
            != (compansionRatioValue->getRight() + editor->getWidth()
                - juce::roundToInt (20.0f * 0.6f) - juce::roundToInt (2.0f * 0.6f)) / 2
        || loadedPresetName->getX() != savePreset->getX())
    {
        std::cerr << "Preset buttons are not centered on the requested rows. saveCenter="
                  << (savePreset != nullptr ? savePreset->getBounds().getCentreX() : -1)
                  << " expected=" << (compansionRatioValue != nullptr
                      ? (compansionRatioValue->getRight() + editor->getWidth()
                         - juce::roundToInt (20.0f * 0.6f) - juce::roundToInt (2.0f * 0.6f)) / 2 : -1)
                  << " readoutRight=" << (compansionRatioValue != nullptr ? compansionRatioValue->getRight() : -1)
                  << " editorWidth=" << editor->getWidth()
                  << " save=" << savePreset->getBounds().toString()
                  << " load=" << loadPreset->getBounds().toString()
                  << " ratio=" << compansionRatioSlider->getBounds().toString()
                  << " release=" << compansionReleaseSlider->getBounds().toString()
                  << " value=" << compansionRatioValue->getBounds().toString()
                  << " name=" << (loadedPresetName != nullptr ? loadedPresetName->getBounds().toString() : "missing")
                  << '\n';
        return 27;
    }
    auto* sinusoidActive = processor.parameters.getParameter ("activeSinusoid");
    activeToggle->setToggleState (false, juce::sendNotificationSync);
    if (sinusoidActive->getValue() >= 0.5f) return 17;
    sinusoidActive->setValueNotifyingHost (1.0f);
    if (! activeToggle->getToggleState()) return 18;
    // Manual entry, Reset, and Rand all use the same complete-order setter; the
    // host-facing parameter must therefore never contain a partial permutation.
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

    // Session compatibility is distinct from preset naming: old host trees can
    // still contain six legacy order values that must restore to one permutation.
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

    // Preset regression setup deliberately injects obsolete copied-tree nodes.
    // Save must export only current host registrations; load must restore custom
    // Linear mode/fractions and the one integer Stage Order entry.
    PkDistAudioProcessor presetSource;
    PkDistAudioProcessor presetTarget;
    auto setNative = [] (PkDistAudioProcessor& target, const char* id, float value)
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (target.parameters.getParameter (id));
        if (ranged != nullptr)
            ranged->setValueNotifyingHost (ranged->convertTo0to1 (value));
    };
    setNative (presetSource, "amount", 0.63f);
    setNative (presetSource, "stageOrder", 422.0f);
    setNative (presetSource, "linearSegments", 8.0f);
    setNative (presetSource, "linearMaxDeviation", 0.832f);
    setNative (presetSource, "pluginOn", 0.0f);
    setNative (presetSource, "activeSinusoid", 0.0f);
    setNative (presetSource, "compansionAttackMs", 3.2f);
    setNative (presetSource, "compansionReleaseMs", 4.8f);
    constexpr std::array<double, 7> exactFractions {
        -0.58061426877975464, -0.087333738803863525, 0.82810389995574951,
        0.16719257831573486, -0.65405833721160889, 0.67570400238037109,
        0.55471539497375488 };
    presetSource.setLinearCurveMode (LinearCurveMode::random);
    presetSource.setLinearRandomFractions (exactFractions);
    auto staleState = presetSource.parameters.copyState();
    for (const auto* obsoleteID : std::array<const char*, 11> {
             "normalize", "stageOrder1", "stageOrder2", "stageOrder3", "stageOrder4",
             "stageOrder5", "stageOrder6", "a6", "a7", "a8", "sinusoidFreqMod" })
    {
        juce::ValueTree oldParameter ("PARAM");
        oldParameter.setProperty ("id", obsoleteID, nullptr);
        oldParameter.setProperty ("value", 0.0f, nullptr);
        staleState.appendChild (oldParameter, nullptr);
    }
    presetSource.parameters.replaceState (staleState);
    if (presetSource.parameters.copyState().getNumChildren() != 51)
    { std::cerr << "Could not set up an obsolete-parameter state regression.\n"; return 29; }
    const auto attachedPreset = juce::File (PKDIST_SOURCE_DIR)
        .getChildFile ("_Test Results/pkdTest000.pkdist");
    const auto attachedText = attachedPreset.loadFileAsString();
    auto bugReference = juce::XmlDocument::parse (attachedText);
    const auto* bugReferenceParameters = bugReference != nullptr
        ? bugReference->getChildByName ("parameters") : nullptr;
    if (bugReferenceParameters == nullptr
        || bugReferenceParameters->getNumChildElements() != 51
        || ! attachedText.contains ("id=\"normalize\"")
        || ! attachedText.contains ("id=\"stageOrder1\"")
        || ! attachedText.contains ("id=\"stageOrder6\"")
        || ! attachedText.contains ("id=\"stageOrder\" value=\"422\""))
    { std::cerr << "Preset bug reference no longer matches the reported obsolete-ID case.\n"; return 33; }
    const auto presetXml = presetSource.createPresetXmlText();
    if (! presetXml.contains ("<pkdistPreset formatVersion=\"1\">")
        || ! presetXml.contains ("<linearDeviations mode=\"random\">")
        || ! presetXml.contains ("<PARAM id=\"Stage Order\" value=\"422\"/>")
        || ! presetXml.contains ("<deviation index=\"6\" value=\"0.55471539497375488\"/>"))
    { std::cerr << "Preset XML shape or double round-trip precision is incorrect.\n"; return 22; }
    auto canonicalXml = juce::XmlDocument::parse (presetXml);
    const auto* canonicalParameters = canonicalXml != nullptr
        ? canonicalXml->getChildByName ("parameters") : nullptr;
    if (canonicalParameters == nullptr
        || canonicalParameters->getNumChildElements() != presetSource.getParameters().size())
    { std::cerr << "Preset save did not emit exactly one entry per registered parameter.\n"; return 30; }
    auto hostParameterIndex = 0;
    for (auto* hostedParameter : presetSource.getParameters())
    {
        auto* identified = dynamic_cast<juce::AudioProcessorParameterWithID*> (hostedParameter);
        if (identified == nullptr) return 31;
        auto occurrences = 0;
        auto* entryAtIndex = canonicalParameters->getChildElement (hostParameterIndex++);
        if (entryAtIndex == nullptr || entryAtIndex->getStringAttribute ("id")
                != hostedParameter->getName (128))
        { std::cerr << "Saved parameter name/order differs from the host list.\n"; return 40; }
        for (auto* entry : canonicalParameters->getChildIterator())
            if (entry->getStringAttribute ("id") == hostedParameter->getName (128)) ++occurrences;
        if (occurrences != 1)
        { std::cerr << "Canonical preset name is missing or duplicated: " << hostedParameter->getName (128) << '\n'; return 32; }
    }
    juce::String presetError;
    if (! presetTarget.loadPresetXmlText (presetXml, presetError))
    { std::cerr << "Valid preset failed to load: " << presetError << '\n'; return 23; }
    const auto targetState = presetTarget.parameters.copyState();
    for (auto* hostedParameter : presetSource.getParameters())
    {
        auto* identified = dynamic_cast<juce::AudioProcessorParameterWithID*> (hostedParameter);
        if (identified == nullptr) return 39;
        const auto id = identified->paramID;
        auto matched = false;
        for (int j = 0; j < targetState.getNumChildren(); ++j)
            if (targetState.getChild (j).getProperty ("id").toString() == id)
                matched = std::abs (static_cast<double> (presetSource.parameters.getRawParameterValue (id)->load())
                    - static_cast<double> (targetState.getChild (j).getProperty ("value"))) < 1.0e-6;
        if (! matched)
        {
            for (int j = 0; j < targetState.getNumChildren(); ++j)
                if (targetState.getChild (j).getProperty ("id").toString() == id)
                    std::cerr << "Preset parameter did not round-trip: " << id << " source="
                              << presetSource.parameters.getRawParameterValue (id)->load() << " target="
                              << targetState.getChild (j).getProperty ("value").toString() << '\n';
            return 24;
        }
    }
    if (presetTarget.getTransferCurveParameters().linearRandomFractions != exactFractions
        || presetTarget.getTransferCurveParameters().linearMode != LinearCurveMode::random
        || presetTarget.parameters.getParameter ("stageOrder")->getText (
               presetTarget.parameters.getParameter ("stageOrder")->getValue(), 32)
            != juce::String (formatTransferCurveStageOrder (unrankTransferCurveStageOrder (422))))
    {
        std::cerr << "Preset restore mismatch, mode="
                  << (presetTarget.getTransferCurveParameters().linearMode == LinearCurveMode::random)
                  << " order=" << presetTarget.parameters.getParameter ("stageOrder")->getText (
                         presetTarget.parameters.getParameter ("stageOrder")->getValue(), 32)
                  << " expected=" << formatTransferCurveStageOrder (unrankTransferCurveStageOrder (422))
                  << " fractionsEqual="
                  << (presetTarget.getTransferCurveParameters().linearRandomFractions == exactFractions)
                  << '\n';
        return 25;
    }
    const auto resavedXml = presetTarget.createPresetXmlText();
    auto resavedDocument = juce::XmlDocument::parse (resavedXml);
    const auto* resavedParameters = resavedDocument != nullptr
        ? resavedDocument->getChildByName ("parameters") : nullptr;
    if (resavedParameters == nullptr
        || resavedParameters->getNumChildElements() != presetTarget.getParameters().size())
    { std::cerr << "Second preset save did not contain only registered host parameters.\n"; return 41; }
    auto foundResavedOrder = false;
    auto resavedParameterIndex = 0;
    for (auto* hostedParameter : presetTarget.getParameters())
    {
        auto* entry = resavedParameters->getChildElement (resavedParameterIndex++);
        if (entry == nullptr || entry->getStringAttribute ("id") != hostedParameter->getName (128))
        { std::cerr << "Second preset save has an incorrect host name/order.\n"; return 42; }
        if (entry->getStringAttribute ("id") == "Stage Order")
            foundResavedOrder = entry->getStringAttribute ("value") == "422";
    }
    if (! foundResavedOrder
        || presetTarget.getTransferCurveParameters().linearRandomFractions != exactFractions)
    { std::cerr << "Second preset save lost Stage Order or exact Linear deviations.\n"; return 43; }
    const auto stateBeforeInvalidLoad = presetTarget.parameters.copyState();
    auto unsupportedXml = presetXml.replace ("formatVersion=\"1\"", "formatVersion=\"2\"");
    if (presetTarget.loadPresetXmlText (unsupportedXml, presetError)
        || presetError.isEmpty()
        || presetTarget.parameters.copyState().getChild (0).getProperty ("value")
            != stateBeforeInvalidLoad.getChild (0).getProperty ("value")
        || presetTarget.getTransferCurveParameters().linearRandomFractions != exactFractions)
    { std::cerr << "Unsupported preset version changed the current state.\n"; return 26; }
    auto malformedXml = presetXml.replace ("id=\"Dry/Wet\"", "id=\"unknownParameter\"");
    if (presetTarget.loadPresetXmlText (malformedXml, presetError)
        || presetError.isEmpty()
        || presetTarget.parameters.copyState().getChild (0).getProperty ("value")
            != stateBeforeInvalidLoad.getChild (0).getProperty ("value")
        || presetTarget.getTransferCurveParameters().linearRandomFractions != exactFractions)
    { std::cerr << "Malformed preset changed the current state.\n"; return 28; }

    // Host patch recall stores the current edited APVTS values plus the displayed
    // filename stem; it does not need the original .pkdist file to remain present.
    const auto verifyPatchRecall = [&] (const juce::String& presetStem,
                                        float editedAmount, bool editorAlreadyOpen)
    {
        presetTarget.setLastLoadedPresetName (presetStem);
        auto* amount = presetTarget.parameters.getParameter ("amount");
        amount->setValueNotifyingHost (amount->convertTo0to1 (editedAmount));
        juce::MemoryBlock hostPatch;
        presetTarget.getStateInformation (hostPatch);

        PkDistAudioProcessor reopenedPatch;
        juce::AudioProcessorEditor* reopenedEditor = nullptr;
        if (editorAlreadyOpen)
            reopenedEditor = reopenedPatch.createEditorAndMakeActive();
        reopenedPatch.setStateInformation (hostPatch.getData(),
            static_cast<int> (hostPatch.getSize()));
        if (! reopenedEditor)
            reopenedEditor = reopenedPatch.createEditorAndMakeActive();

        if (reopenedPatch.getLastLoadedPresetName() != presetStem
            || std::abs (reopenedPatch.parameters.getRawParameterValue ("amount")->load()
                         - editedAmount) > 1.0e-6f)
            return false;
        for (int i = 0; i < reopenedEditor->getNumChildComponents(); ++i)
            if (auto* label = dynamic_cast<juce::Label*> (reopenedEditor->getChildComponent (i));
                label != nullptr && label->getName() == "loadedPresetName")
                return label->getText() == presetStem;
        return false;
    };
    if (! verifyPatchRecall ("01 Soft Brass", 0.37f, true))
    { std::cerr << "Loaded preset name or later parameter edit did not restore into an open editor.\n"; return 44; }
    if (! verifyPatchRecall ("My Saved Stem", 0.61f, false))
    { std::cerr << "Saved preset name or later parameter edit did not restore into a new editor.\n"; return 45; }

    std::cout << "Host parameter registration, mappings, synchronization, and stage order checks passed.\n";
    return 0;
}
