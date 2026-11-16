#pragma once

#include "PluginProcessor.h"
#include "SineResponseWorker.h"

#include <array>
#include <functional>
#include <memory>

// ======================================================================================================
// PluginEditor.h contains pkDist's JUCE GUI classes. PkDistAudioProcessorEditor
// owns controls attached to processor parameters, while TransferCurveDisplay
// requests graph data and paints it as an independent child component.
// ======================================================================================================

// ======================================================================================================
// PkDistLookAndFeel customizes JUCE's standard control drawing. Components still
// own behavior and bounds; this class changes their fonts, colors, and shapes.
// ======================================================================================================
class PkDistLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    PkDistLookAndFeel();

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawGroupComponentOutline (juce::Graphics&, int width, int height,
                                    const juce::String& text, const juce::Justification&,
                                    juce::GroupComponent&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
};

// ======================================================================================================
// TransferCurveDisplay is a child Component painted by JUCE on the message
// thread. Its timer detects parameter changes, asks SineResponseWorker for a
// waveform, and refreshes the transfer-curve and sine-response plots.
// ======================================================================================================
class TransferCurveDisplay final : public juce::Component,
                                   private juce::Timer
{
public:
    explicit TransferCurveDisplay (PkDistAudioProcessor& processor);
    ~TransferCurveDisplay() override;
    void paint (juce::Graphics& graphics) override;
    std::function<void()> onTimerTick;

private:
    static constexpr size_t pointCount = 513;

    void timerCallback() override;
    void drawPlot (juce::Graphics& graphics, juce::Rectangle<int> bounds,
                   const juce::String& title, const juce::String& footer,
                   const std::array<float, pointCount>& values, bool waveform);

    PkDistAudioProcessor& processor;
    std::array<float, pointCount> curveValues {};
    std::array<float, pointCount> waveformValues {};
    TransferCurveParameters lastParameters;
    float lastAmount = 0.0f;
    float lastDcMix = 0.0f;
    CompansionParameters lastCompansion;
    double lastSampleRate = 0.0;
    bool lastOversamplingEnabled = false;
    uint64_t requestedGeneration = 0;
    bool hasParameters = false;
    SineResponseWorker sineResponseWorker;
};

// ======================================================================================================
// EditableValueLabel extends Label's text-entry behavior so Enter can apply a
// value and keep editing, Escape restores the last applied text, and focus loss
// commits. onCommit routes the accepted text to the editor's parameter logic.
// ======================================================================================================
class EditableValueLabel final : public juce::Label
{
public:
    std::function<void (const juce::String&)> onCommit;

    // These related helpers keep an in-place edit open after Enter, close it on
    // Escape/focus loss, and synchronize displayed text with the active editor.
    void applyCurrentEntryAndContinueEditing()
    {
        // Label owns the temporary TextEditor only while editing; ask JUCE for
        // it rather than retaining a pointer that could outlive that editor.
        auto* editor = getCurrentTextEditor();
        if (editor == nullptr)
            return;

        if (! onCommit)
        {
            // Labels without a custom parameter callback keep JUCE's standard
            // Enter-to-finish behavior.
            juce::Label::textEditorReturnKeyPressed (*editor);
            return;
        }

        applyingEnter = true;
        // Mark the callback-driven text refresh so setDisplayText knows to
        // update the in-place editor rather than only the hidden Label text.
        onCommit (editor->getText());
        applyingEnter = false;

        if (auto* activeEditor = getCurrentTextEditor())
        {
            // Reopen the accepted display string and select it for quick
            // replacement; a failed parse can restore the previous value here.
            activeEditor->setText (lastAppliedText, false);
            activeEditor->setHighlightedRegion ({ 0, lastAppliedText.length() });
            activeEditor->grabKeyboardFocus();
        }
    }

    void cancelCurrentEntryAndClose()
    {
        if (auto* editor = getCurrentTextEditor())
        {
            // Escape discards uncommitted text and delegates closing to Label.
            editor->setText (lastAppliedText, false);
            juce::Label::textEditorReturnKeyPressed (*editor);
        }
    }

    void commitCurrentEntryAndClose()
    {
        // Return is handled by our override; call the base implementation here
        // to close the editor without re-entering the custom apply path.
        if (auto* editor = getCurrentTextEditor())
            juce::Label::textEditorReturnKeyPressed (*editor);
    }

    void setDisplayText (const juce::String& text)
    {
        if (applyingEnter && isBeingEdited())
        {
            if (auto* editor = getCurrentTextEditor())
            {
                // Keep the typed field and the visible label synchronized while
                // the user remains in the edit session after pressing Enter.
                lastAppliedText = text;
                editor->setText (text, false);
                editor->setHighlightedRegion ({ 0, text.length() });
                editor->grabKeyboardFocus();
                return;
            }
        }

        setText (text, juce::dontSendNotification);
    }

protected:
    void textWasEdited() override
    {
        // JUCE calls this when the temporary editor commits text. Ignore an
        // unchanged string so formatting refreshes do not re-notify the DSP.
        const auto editedText = getText();
        if (onCommit && editedText != lastAppliedText)
            onCommit (editedText);
    }

    void editorShown (juce::TextEditor* editor) override
    {
        // The accepted display string is the rollback point for Escape or an
        // invalid entry; the base hook configures JUCE's editor component.
        lastAppliedText = getText();
        juce::Label::editorShown (editor);
    }

    void textEditorReturnKeyPressed (juce::TextEditor& editor) override
    {
        // Keep the field open after Return so the user can make another edit.
        juce::ignoreUnused (editor);
        applyCurrentEntryAndContinueEditing();
    }

    void textEditorEscapeKeyPressed (juce::TextEditor& editor) override
    {
        // Escape restores the most recently applied value and closes the field.
        juce::ignoreUnused (editor);
        cancelCurrentEntryAndClose();
    }

    void textEditorFocusLost (juce::TextEditor& editor) override
    {
        // Clicking elsewhere commits through the same Label close path as Return.
        juce::ignoreUnused (editor);
        commitCurrentEntryAndClose();
    }

    void inputAttemptWhenModal() override
    {
        // JUCE calls this when the user tries to interact with another modal
        // component while editing; finish the pending value before switching.
        commitCurrentEntryAndClose();
    }

private:
    juce::String lastAppliedText;
    bool applyingEnter = false;
};

// ======================================================================================================
// PkDistAudioProcessorEditor is the JUCE view paired with PkDistAudioProcessor.
// It owns visible controls and APVTS attachments, but the processor remains the
// source of parameter and DSP state if the host closes and recreates this view.
// ======================================================================================================
class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);
    ~PkDistAudioProcessorEditor() override;

    void paint (juce::Graphics& graphics) override;
    void resized() override;
    void setLoadedPresetName (const juce::String& name);

private:
    // ======================================================================================================
    // StageSequenceInputFilter restricts the editable Stage Order field to the
    // six stage letters accepted by commitStageSequence().
    // ======================================================================================================
    class StageSequenceInputFilter final : public juce::TextEditor::InputFilter
    {
    public:
        juce::String filterNewText (juce::TextEditor&, const juce::String& input) override;
    };

    void updateAmountValue();
    void updateReversalControlState();
    void commitStageSequence();
    void randomizeStageSequence();
    void showPresetDialog (bool saving);

    // Child components and attachments: attachments connect GUI changes to the
    // processor's APVTS parameters, while custom callbacks handle compound UI
    // actions such as Stage Order and file-based presets.
    PkDistAudioProcessor& pluginProcessor;
    PkDistLookAndFeel lookAndFeel;
    TransferCurveDisplay graphDisplay;
    std::array<juce::GroupComponent, 6> groups;
    juce::Rectangle<int> amountPanelBounds;
    juce::Rectangle<int> optionsPanelBounds;
    juce::Slider amountSlider;
    juce::Label amountLabel;
    EditableValueLabel amountValueLabel;
    std::array<juce::Slider, 19> sliders;
    std::array<juce::Label, 19> parameterLabels;
    std::array<EditableValueLabel, 19> valueLabels;
    std::array<juce::Slider, 4> linearSliders;
    std::array<juce::Label, 4> linearLabels;
    std::array<EditableValueLabel, 4> linearValueLabels;
    std::array<juce::Slider, 3> compansionSliders;
    std::array<juce::Label, 3> compansionLabels;
    std::array<EditableValueLabel, 3> compansionValueLabels;
    juce::Label compansionHeading;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 4>
        linearSliderAttachments;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 3>
        compansionSliderAttachments;
    juce::ToggleButton rmsToggle;
    juce::ToggleButton dcToggle;
    juce::ToggleButton oversamplingToggle;
    juce::ToggleButton normalizeTCToggle;
    juce::ToggleButton normalizeEveryStageToggle;
    juce::ToggleButton pluginOnToggle;
    juce::Label dspLoadLabel;
    juce::Label buildTimestampLabel;
    juce::TextButton saveButton { "Save" };
    juce::TextButton loadButton { "Load" };
    juce::Label loadedPresetNameLabel;
    std::unique_ptr<juce::FileChooser> presetFileChooser;
    std::array<juce::TextButton, 6> sectionRandomizeButtons {
        juce::TextButton { "Rand" }, juce::TextButton { "Rand" },
        juce::TextButton { "Rand" }, juce::TextButton { "Rand" },
        juce::TextButton { "Rand" }, juce::TextButton { "Rand" }
    };
    std::array<juce::TextButton, 6> sectionResetButtons {
        juce::TextButton { "Reset" }, juce::TextButton { "Reset" },
        juce::TextButton { "Reset" }, juce::TextButton { "Reset" },
        juce::TextButton { "Reset" }, juce::TextButton { "Reset" }
    };
    std::array<juce::ToggleButton, 6> activeStageToggles;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, 6>
        activeStageAttachments;
    juce::TextButton resetButton { "Reset All Stages" };
    juce::TextButton randomizeButton { "Randomize All Stages" };
    juce::Label sequenceLabel;
    juce::TextEditor sequenceEditor;
    StageSequenceInputFilter sequenceInputFilter;
    juce::TextButton resetSequenceButton { "Reset Order" };
    juce::TextButton randomizeSequenceButton { "Rand Order" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 19> sliderAttachments;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> rmsAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dcAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> oversamplingAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> normalizeTCAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> normalizeEveryStageAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessorEditor)
};
