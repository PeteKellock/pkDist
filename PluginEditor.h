#pragma once

#include "PluginProcessor.h"

#include <array>

class TransferCurveDisplay final : public juce::Component,
                                   private juce::Timer
{
public:
    explicit TransferCurveDisplay (PkDistAudioProcessor& processor);
    void paint (juce::Graphics& graphics) override;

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
    bool hasParameters = false;
};

class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);

    void paint (juce::Graphics& graphics) override;
    void resized() override;

private:
    void updateAmountValue();

    PkDistAudioProcessor& pluginProcessor;
    TransferCurveDisplay graphDisplay;
    std::array<juce::GroupComponent, 3> groups;
    juce::Slider amountSlider;
    juce::Label amountLabel;
    juce::Label amountValueLabel;
    std::array<juce::Slider, 9> sliders;
    std::array<juce::Label, 9> parameterLabels;
    std::array<juce::Label, 9> valueLabels;
    juce::ToggleButton normalizeToggle;
    juce::ToggleButton dcToggle;
    juce::TextButton resetButton { "Reset Sliders" };
    juce::TextButton randomizeButton { "Randomize Sliders" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 9> sliderAttachments;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> normalizeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dcAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PkDistAudioProcessorEditor)
};
