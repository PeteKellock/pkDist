#include "PluginEditor.h"

PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& audioProcessor)
    : AudioProcessorEditor (&audioProcessor)
{
    amountSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    amountSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible (amountSlider);

    amountLabel.setText ("Amount", juce::dontSendNotification);
    amountLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (amountLabel);

    amountValueLabel.setJustificationType (juce::Justification::centred);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (18.0f)));
    addAndMakeVisible (amountValueLabel);

    amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        audioProcessor.parameters, "amount", amountSlider);
    amountSlider.onValueChange = [this]
    {
        amountValueLabel.setText (juce::String (amountSlider.getValue(), 2), juce::dontSendNotification);
    };
    amountSlider.onValueChange();

    setSize (320, 240);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colours::darkgrey);
    graphics.setColour (juce::Colours::white);
    graphics.setFont (18.0f);
    graphics.drawFittedText ("pkDist", getLocalBounds().removeFromTop (36), juce::Justification::centred, 1);
}

void PkDistAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().withTrimmedTop (36);
    amountLabel.setBounds (area.removeFromTop (24));
    amountSlider.setBounds (area.removeFromTop (140).withSizeKeepingCentre (120, 120));
    amountValueLabel.setBounds (area.removeFromTop (28));
}
