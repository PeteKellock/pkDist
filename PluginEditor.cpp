#include "PluginEditor.h"
#include "BuildTimestamp.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
constexpr std::array<const char*, 9> parameterIDs
    { "a2", "a3", "a4", "a5", "depth", "frequency", "phase", "clipAmount", "threshold" };
constexpr std::array<const char*, 9> parameterNames
    { "a₂", "a₃", "a₄", "a₅", "Depth D", "Frequency F", "Phase (degrees)",
      "Clipping amount C", "Clip threshold R" };
constexpr std::array<float, 9> parameterMinimums
    { -2.0f, -2.0f, -2.0f, -2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
constexpr std::array<float, 9> parameterMaximums
    { 2.0f, 2.0f, 2.0f, 2.0f, 1.0f, 10.0f, 180.0f, 1.0f, 1.0f };
constexpr std::array<float, 9> parameterSteps
    { 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.05f, 1.0f, 0.01f, 0.01f };

bool sameParameters (const TransferCurveParameters& a, const TransferCurveParameters& b)
{
    const auto sameFloat = [] (double left, double right)
    {
        return std::memcmp (&left, &right, sizeof (double)) == 0;
    };

    return sameFloat (a.a2, b.a2) && sameFloat (a.a3, b.a3)
        && sameFloat (a.a4, b.a4) && sameFloat (a.a5, b.a5)
        && sameFloat (a.depth, b.depth) && sameFloat (a.frequency, b.frequency)
        && sameFloat (a.phaseDegrees, b.phaseDegrees)
        && sameFloat (a.clippingAmount, b.clippingAmount)
        && sameFloat (a.threshold, b.threshold)
        && a.normalize == b.normalize;
}
}

TransferCurveDisplay::TransferCurveDisplay (PkDistAudioProcessor& audioProcessor)
    : processor (audioProcessor)
{
    setOpaque (true);
    timerCallback();
    startTimerHz (15);
}

void TransferCurveDisplay::timerCallback()
{
    const auto parameters = processor.getTransferCurveParameters();
    if (hasParameters && sameParameters (parameters, lastParameters))
        return;

    lastParameters = parameters;
    hasParameters = true;
    const auto gain = calculateTransferCurveGain (parameters);
    const auto twoPi = 2.0 * std::acos (-1.0);

    for (size_t i = 0; i < pointCount; ++i)
    {
        const auto proportion = static_cast<double> (i) / static_cast<double> (pointCount - 1);
        const auto x = -1.0 + 2.0 * proportion;
        curveValues[i] = static_cast<float> (gain * evaluateTransferCurve (x, parameters));
        const auto waveInput = std::sin (twoPi * 2.0 * proportion);
        waveformValues[i] = static_cast<float> (gain * evaluateTransferCurve (waveInput, parameters));
    }

    repaint();
}

void TransferCurveDisplay::paint (juce::Graphics& graphics)
{
    auto area = getLocalBounds();
    constexpr auto gap = 12;
    const auto width = (area.getWidth() - gap) / 2;
    auto left = area.removeFromLeft (width);
    area.removeFromLeft (gap);

    drawPlot (graphics, left, "Transfer Curve",
              "Input x: −1 to 1 · static transfer output",
              curveValues, false);
    drawPlot (graphics, area, "Sine Input → Output",
              "Two sine cycles · memoryless; excludes DC blocking",
              waveformValues, true);
}

void TransferCurveDisplay::drawPlot (juce::Graphics& graphics, juce::Rectangle<int> bounds,
                                     const juce::String& title, const juce::String& footer,
                                     const std::array<float, pointCount>& values, bool waveform)
{
    graphics.setColour (juce::Colour (0xfffbfbfc));
    graphics.fillRoundedRectangle (bounds.toFloat(), 7.0f);
    graphics.setColour (juce::Colour (0xffc9cbd0));
    graphics.drawRoundedRectangle (bounds.toFloat(), 7.0f, 1.0f);

    auto plot = bounds.reduced (10, 8);
    graphics.setColour (juce::Colour (0xff252a32));
    graphics.setFont (juce::Font (juce::FontOptions (14.0f).withStyle ("Bold")));
    graphics.drawText (title, plot.removeFromTop (20), juce::Justification::centredLeft);
    auto footerArea = plot.removeFromBottom (18);
    plot.reduce (30, 2);
    plot.removeFromBottom (12);
    if (plot.isEmpty())
        return;

    const auto yFor = [&plot] (double value)
    {
        return static_cast<float> (plot.getY() + (1.5 - value) / 3.0 * plot.getHeight());
    };
    const auto xFor = [&plot] (size_t i)
    {
        const auto proportion = static_cast<float> (i) / static_cast<float> (pointCount - 1);
        return static_cast<float> (plot.getX()) + proportion * static_cast<float> (plot.getWidth());
    };

    graphics.setColour (juce::Colour (0xffe1e3e7));
    for (int tick = -3; tick <= 3; ++tick)
    {
        const auto value = static_cast<double> (tick) * 0.5;
        const auto y = yFor (value);
        graphics.drawHorizontalLine (juce::roundToInt (y), static_cast<float> (plot.getX()),
                                     static_cast<float> (plot.getRight()));
    }

    constexpr auto xTicks = 4;
    for (int tick = 0; tick <= xTicks; ++tick)
    {
        const auto x = static_cast<float> (plot.getX())
                     + static_cast<float> (tick) * static_cast<float> (plot.getWidth()) / xTicks;
        graphics.drawVerticalLine (juce::roundToInt (x), static_cast<float> (plot.getY()),
                                   static_cast<float> (plot.getBottom()));
        const auto tickValue = waveform ? static_cast<double> (tick) / xTicks
                                        : -1.0 + 2.0 * static_cast<double> (tick) / xTicks;
        graphics.drawText (juce::String (tickValue, waveform && tick != 0 && tick != xTicks ? 2 : 0),
                           juce::roundToInt (x) - 18, plot.getBottom() + 1, 36, 11,
                           juce::Justification::centred);
    }

    graphics.setColour (juce::Colour (0xff858a92));
    graphics.drawHorizontalLine (juce::roundToInt (yFor (0.0)), static_cast<float> (plot.getX()),
                                 static_cast<float> (plot.getRight()));

    graphics.setColour (juce::Colour (0xff555b64));
    graphics.setFont (juce::Font (juce::FontOptions (10.0f)));
    graphics.drawFittedText ("1.5", bounds.getX() + 2, plot.getY() - 6, 26, 12,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("0", bounds.getX() + 2, juce::roundToInt (yFor (0.0)) - 6, 26, 12,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("−1.5", bounds.getX() + 2, plot.getBottom() - 6, 26, 12,
                             juce::Justification::centredRight, 1);

    juce::Path curve;
    curve.startNewSubPath (xFor (0), yFor (values[0]));
    for (size_t i = 1; i < pointCount; ++i)
        curve.lineTo (xFor (i), yFor (values[i]));

    graphics.saveState();
    graphics.reduceClipRegion (plot);
    graphics.setColour (juce::Colour (0xff3278c8));
    graphics.strokePath (curve, juce::PathStrokeType (2.0f));
    graphics.restoreState();

    graphics.setColour (juce::Colour (0xff686d75));
    graphics.setFont (juce::Font (juce::FontOptions (10.5f)));
    graphics.drawFittedText (footer, footerArea, juce::Justification::centredLeft, 1);
}

PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& audioProcessor)
    : AudioProcessorEditor (&audioProcessor),
      pluginProcessor (audioProcessor),
      graphDisplay (audioProcessor)
{
    groups[0].setText ("Polynomial");
    groups[1].setText ("Sinusoid");
    groups[2].setText ("Clipping");
    for (auto& group : groups)
        addAndMakeVisible (group);

    amountLabel.setText ("Amount · dry / AA", juce::dontSendNotification);
    amountLabel.setJustificationType (juce::Justification::centredLeft);
    amountValueLabel.setJustificationType (juce::Justification::centredRight);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (15.0f)));
    amountSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    amountSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible (amountLabel);
    addAndMakeVisible (amountValueLabel);
    addAndMakeVisible (amountSlider);
    amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        pluginProcessor.parameters, "amount", amountSlider);
    amountSlider.onValueChange = [this] { updateAmountValue(); };
    updateAmountValue();

    for (size_t i = 0; i < sliders.size(); ++i)
    {
        auto& slider = sliders[i];
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRange (parameterMinimums[i], parameterMaximums[i], parameterSteps[i]);
        slider.setNumDecimalPlacesToDisplay (i == 6 ? 0 : 2);
        parameterLabels[i].setText (parameterNames[i], juce::dontSendNotification);
        parameterLabels[i].setJustificationType (juce::Justification::centredLeft);
        valueLabels[i].setJustificationType (juce::Justification::centredRight);
        valueLabels[i].setFont (juce::Font (juce::FontOptions (12.0f)));
        addAndMakeVisible (parameterLabels[i]);
        addAndMakeVisible (valueLabels[i]);
        addAndMakeVisible (slider);

        sliderAttachments[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            pluginProcessor.parameters, parameterIDs[i], slider);
        slider.onValueChange = [this, i]
        {
            valueLabels[i].setText (i == 6 ? juce::String (juce::roundToInt (sliders[i].getValue()))
                                           : juce::String (sliders[i].getValue(), 2),
                                    juce::dontSendNotification);
        };
        slider.onValueChange();
    }

    normalizeToggle.setButtonText ("Normalize");
    dcToggle.setButtonText ("Remove DC Offset · 5 Hz high-pass");
    dcToggle.setTooltip ("A 5 Hz high-pass filter removes DC and slightly affects very low frequencies.");
    addAndMakeVisible (normalizeToggle);
    addAndMakeVisible (dcToggle);
    normalizeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "normalize", normalizeToggle);
    dcAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "removeDc", dcToggle);

    resetButton.onClick = [this]
    {
        for (auto& slider : sliders)
            slider.setValue (0.0, juce::sendNotificationSync);
    };
    randomizeButton.onClick = [this]
    {
        auto& random = juce::Random::getSystemRandom();
        for (size_t i = 0; i < sliders.size(); ++i)
        {
            const auto count = juce::roundToInt ((parameterMaximums[i] - parameterMinimums[i])
                                                  / parameterSteps[i]);
            const auto step = random.nextInt (count + 1);
            sliders[i].setValue (parameterMinimums[i] + step * parameterSteps[i],
                                 juce::sendNotificationSync);
        }
    };
    addAndMakeVisible (resetButton);
    addAndMakeVisible (randomizeButton);
    addAndMakeVisible (graphDisplay);

    setResizable (true, true);
    setResizeLimits (850, 720, 1600, 1300);
    setSize (1120, 860);
}

void PkDistAudioProcessorEditor::updateAmountValue()
{
    amountValueLabel.setText (juce::String (amountSlider.getValue(), 2), juce::dontSendNotification);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colour (0xffe7e8eb));
    graphics.setColour (juce::Colour (0xff20242a));
    graphics.setFont (juce::Font (juce::FontOptions (18.0f).withStyle ("Bold")));
    graphics.drawText ("pkDist", 12, 5, getWidth() - 24, 28, juce::Justification::centred);

    graphics.setColour (juce::Colour (0xff6d7178));
    graphics.setFont (juce::Font (juce::FontOptions (10.5f)));
    graphics.drawText ("Build Time: " + juce::String (PKDIST_BUILD_TIMESTAMP),
                       8, getHeight() - 20, getWidth() - 16, 14,
                       juce::Justification::centred);
}

void PkDistAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (12);
    area.removeFromTop (34);
    area.removeFromBottom (20);

    graphDisplay.setBounds (area.removeFromTop (juce::jmin (258, area.getHeight() / 3)));
    area.removeFromTop (8);

    auto amountArea = area.removeFromTop (56).reduced (8, 2);
    amountLabel.setBounds (amountArea.removeFromLeft (170));
    amountValueLabel.setBounds (amountArea.removeFromRight (52));
    amountSlider.setBounds (amountArea);
    area.removeFromTop (6);

    auto optionsArea = area.removeFromBottom (32);
    auto buttonsArea = area.removeFromBottom (38);
    const auto groupWidth = (area.getWidth() - 20) / 3;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        auto groupArea = area.withX (area.getX() + static_cast<int> (i) * (groupWidth + 10))
                             .withWidth (groupWidth);
        groups[i].setBounds (groupArea);
    }

    for (size_t i = 0; i < sliders.size(); ++i)
    {
        const auto groupIndex = i < 4 ? 0 : (i < 7 ? 1 : 2);
        const auto firstIndex = groupIndex == 0 ? 0 : (groupIndex == 1 ? 4 : 7);
        const auto itemCount = groupIndex == 0 ? 4 : (groupIndex == 1 ? 3 : 2);
        auto groupArea = groups[static_cast<size_t> (groupIndex)].getBounds().reduced (10, 22);
        const auto rowHeight = groupArea.getHeight() / itemCount;
        auto row = groupArea.withY (groupArea.getY() + static_cast<int> (i - static_cast<size_t> (firstIndex)) * rowHeight)
                            .withHeight (rowHeight);
        auto labelArea = row.removeFromTop (18);
        parameterLabels[i].setBounds (labelArea.removeFromLeft (labelArea.getWidth() - 46));
        valueLabels[i].setBounds (labelArea);
        sliders[i].setBounds (row.reduced (0, 2));
    }

    normalizeToggle.setBounds (optionsArea.removeFromLeft (150));
    dcToggle.setBounds (optionsArea);

    auto buttonRow = buttonsArea;
    resetButton.setBounds (buttonRow.removeFromLeft (150).reduced (0, 3));
    buttonRow.removeFromLeft (8);
    randomizeButton.setBounds (buttonRow.removeFromLeft (190).reduced (0, 3));
}
