#pragma once

#include "PluginProcessor.h"
#include "SineResponseWorker.h"

#include <array>
#include <functional>
#include <memory>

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

class EditableValueLabel final : public juce::Label
{
public:
    std::function<void (const juce::String&)> onCommit;

    void applyCurrentEntryAndContinueEditing()
    {
        auto* editor = getCurrentTextEditor();
        if (editor == nullptr)
            return;

        if (! onCommit)
        {
            juce::Label::textEditorReturnKeyPressed (*editor);
            return;
        }

        applyingEnter = true;
        onCommit (editor->getText());
        applyingEnter = false;

        if (auto* activeEditor = getCurrentTextEditor())
        {
            activeEditor->setText (lastAppliedText, false);
            activeEditor->setHighlightedRegion ({ 0, lastAppliedText.length() });
            activeEditor->grabKeyboardFocus();
        }
    }

    void cancelCurrentEntryAndClose()
    {
        if (auto* editor = getCurrentTextEditor())
        {
            editor->setText (lastAppliedText, false);
            juce::Label::textEditorReturnKeyPressed (*editor);
        }
    }

    void commitCurrentEntryAndClose()
    {
        if (auto* editor = getCurrentTextEditor())
            juce::Label::textEditorReturnKeyPressed (*editor);
    }

    void setDisplayText (const juce::String& text)
    {
        if (applyingEnter && isBeingEdited())
        {
            if (auto* editor = getCurrentTextEditor())
            {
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
        const auto editedText = getText();
        if (onCommit && editedText != lastAppliedText)
            onCommit (editedText);
    }

    void editorShown (juce::TextEditor* editor) override
    {
        lastAppliedText = getText();
        juce::Label::editorShown (editor);
    }

    void textEditorReturnKeyPressed (juce::TextEditor& editor) override
    {
        juce::ignoreUnused (editor);
        applyCurrentEntryAndContinueEditing();
    }

    void textEditorEscapeKeyPressed (juce::TextEditor& editor) override
    {
        juce::ignoreUnused (editor);
        cancelCurrentEntryAndClose();
    }

    void textEditorFocusLost (juce::TextEditor& editor) override
    {
        juce::ignoreUnused (editor);
        commitCurrentEntryAndClose();
    }

    void inputAttemptWhenModal() override
    {
        commitCurrentEntryAndClose();
    }

private:
    juce::String lastAppliedText;
    bool applyingEnter = false;
};

class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);
    ~PkDistAudioProcessorEditor() override;

    void paint (juce::Graphics& graphics) override;
    void resized() override;

private:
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
