#include "PluginEditor.h"

PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& processor)
    : AudioProcessorEditor (&processor)
{
    setSize (320, 180);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colours::darkgrey);
    graphics.setColour (juce::Colours::white);
    graphics.setFont (18.0f);
    graphics.drawFittedText ("pkDist", getLocalBounds(), juce::Justification::centred, 1);
}

void PkDistAudioProcessorEditor::resized()
{
}
