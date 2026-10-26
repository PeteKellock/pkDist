#include "PluginEditor.h"
#include "BuildTimestamp.h"

PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& audioProcessor)
    : AudioProcessorEditor (&audioProcessor)
{
    modeSelector.addItem ("Soft Clipping", 1);
    modeSelector.addItem ("Hard Clipping", 2);
    addAndMakeVisible (modeSelector);

    modeLabel.setText ("Mode", juce::dontSendNotification);
    modeLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (modeLabel);

    amountSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    amountSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible (amountSlider);

    amountLabel.setText ("Amount", juce::dontSendNotification);
    amountLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (amountLabel);

    amountValueLabel.setJustificationType (juce::Justification::centred);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (18.0f)));
    addAndMakeVisible (amountValueLabel);

    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.parameters, "mode", modeSelector);
    amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        audioProcessor.parameters, "amount", amountSlider);
    amountSlider.onValueChange = [this]
    {
        amountValueLabel.setText (juce::String (amountSlider.getValue(), 2), juce::dontSendNotification);
    };
    amountSlider.onValueChange();

    setSize (320, 320);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colours::darkgrey);
    graphics.setColour (juce::Colours::white);
    graphics.setFont (18.0f);
    graphics.drawFittedText ("pkDist", getLocalBounds().removeFromTop (36), juce::Justification::centred, 1);

    graphics.setColour (juce::Colours::lightgrey);
    graphics.setFont (11.0f);
    graphics.drawFittedText ("Build Time: " + juce::String (PKDIST_BUILD_TIMESTAMP),
                             getLocalBounds().removeFromBottom (18),
                             juce::Justification::centred, 1);
}

void PkDistAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().withTrimmedTop (36);
    modeLabel.setBounds (area.removeFromTop (22));
    modeSelector.setBounds (area.removeFromTop (28).withSizeKeepingCentre (180, 28));
    area.removeFromTop (10);
    amountLabel.setBounds (area.removeFromTop (24));
    amountSlider.setBounds (area.removeFromTop (140).withSizeKeepingCentre (120, 120));
    amountValueLabel.setBounds (area.removeFromTop (28));
}
