#pragma once

#include "PluginProcessor.h"

class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);

    void paint (juce::Graphics& graphics) override;
    void resized() override;

private:
    juce::Slider amountSlider;
    juce::Label amountLabel;
    juce::Label amountValueLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
};
