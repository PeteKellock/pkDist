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
    TransferCurveParameters lastGainParameters;
    double lastCalculatedGain = 1.0;
    float lastAmount = 0.0f;
    float lastDcMix = 0.0f;
    double lastSampleRate = 0.0;
    bool lastOversamplingEnabled = false;
    uint64_t requestedGeneration = 0;
    bool hasParameters = false;
    bool hasGainParameters = false;
    SineResponseWorker sineResponseWorker;
};

class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);
    ~PkDistAudioProcessorEditor() override;

    void paint (juce::Graphics& graphics) override;
    void resized() override;

private:
    void updateAmountValue();
    void updateReversalControlState();

    PkDistAudioProcessor& pluginProcessor;
    PkDistLookAndFeel lookAndFeel;
    TransferCurveDisplay graphDisplay;
    std::array<juce::GroupComponent, 5> groups;
    juce::Rectangle<int> amountPanelBounds;
    juce::Rectangle<int> optionsPanelBounds;
    juce::Slider amountSlider;
    juce::Label amountLabel;
    juce::Label amountValueLabel;
    std::array<juce::Slider, 15> sliders;
    std::array<juce::Label, 15> parameterLabels;
    std::array<juce::Label, 15> valueLabels;
    std::array<juce::Slider, 4> linearSliders;
    std::array<juce::Label, 4> linearLabels;
    std::array<juce::Label, 4> linearValueLabels;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 4>
        linearSliderAttachments;
    juce::ToggleButton rmsToggle;
    juce::ToggleButton dcToggle;
    juce::ToggleButton oversamplingToggle;
    juce::Label dspLoadLabel;
    juce::TextButton resetButton { "Reset" };
    juce::TextButton randomizeButton { "Randomize" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 15> sliderAttachments;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> rmsAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dcAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> oversamplingAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessorEditor)
};
