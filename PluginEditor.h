#pragma once

#include "PluginProcessor.h"

class PkDistAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PkDistAudioProcessorEditor (PkDistAudioProcessor& processor);

    void paint (juce::Graphics& graphics) override;
    void resized() override;
};
