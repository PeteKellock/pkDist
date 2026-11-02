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
    { "2nd Order", "3rd Order", "4th Order", "5th Order", "Depth", "Frequency",
      "Phase (deg)", "Clip Amount", "Clip Threshold" };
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

bool sameFloat (float a, float b)
{
    return std::memcmp (&a, &b, sizeof (float)) == 0;
}

bool sameDouble (double a, double b)
{
    return std::memcmp (&a, &b, sizeof (double)) == 0;
}
}

PkDistLookAndFeel::PkDistLookAndFeel()
{
    setColour (juce::Label::textColourId, juce::Colour (0xfff2f2f2));
    setColour (juce::GroupComponent::textColourId, juce::Colour (0xfff2f2f2));
    setColour (juce::GroupComponent::outlineColourId, juce::Colour (0xff4a4d50));
    setColour (juce::Slider::backgroundColourId, juce::Colour (0xff50545a));
    setColour (juce::Slider::thumbColourId, juce::Colour (0xffe1e4e8));
    setColour (juce::Slider::trackColourId, juce::Colour (0xff438fee));
    setColour (juce::ToggleButton::textColourId, juce::Colour (0xfff2f2f2));
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff51555a));
    setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff438fee));
    setColour (juce::TextButton::textColourOffId, juce::Colour (0xfff2f2f2));
    setColour (juce::TextButton::textColourOnId, juce::Colour (0xffffffff));
}

void PkDistLookAndFeel::drawButtonBackground (juce::Graphics& graphics, juce::Button& button,
                                              const juce::Colour& backgroundColour,
                                              bool shouldDrawButtonAsHighlighted,
                                              bool shouldDrawButtonAsDown)
{
    auto colour = backgroundColour;
    if (shouldDrawButtonAsDown)
        colour = colour.brighter (0.16f);
    else if (shouldDrawButtonAsHighlighted)
        colour = colour.brighter (0.08f);

    auto bounds = button.getLocalBounds().toFloat().reduced (1.0f);
    graphics.setColour (colour);
    graphics.fillRoundedRectangle (bounds, 7.0f);
    graphics.setColour (juce::Colour (0xff686c71));
    graphics.drawRoundedRectangle (bounds, 7.0f, 1.0f);
}

void PkDistLookAndFeel::drawToggleButton (juce::Graphics& graphics, juce::ToggleButton& button,
                                          bool shouldDrawButtonAsHighlighted,
                                          bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (2.0f, 3.0f);
    constexpr auto switchWidth = 48.0f;
    constexpr auto switchHeight = 26.0f;
    const auto switchX = bounds.getRight() - switchWidth;
    const auto switchY = bounds.getCentreY() - switchHeight * 0.5f;
    auto track = juce::Rectangle<float> (switchX, switchY, switchWidth, switchHeight);
    const auto isOn = button.getToggleState();
    auto trackColour = isOn ? juce::Colour (0xff438fee) : juce::Colour (0xff55595e);
    if (shouldDrawButtonAsDown)
        trackColour = trackColour.darker (0.12f);
    else if (shouldDrawButtonAsHighlighted)
        trackColour = trackColour.brighter (0.08f);

    graphics.setColour (trackColour);
    graphics.fillRoundedRectangle (track, switchHeight * 0.5f);

    const auto thumbDiameter = switchHeight - 6.0f;
    const auto thumbX = isOn ? track.getRight() - thumbDiameter - 3.0f
                             : track.getX() + 3.0f;
    graphics.setColour (juce::Colour (0xfff2f3f4));
    graphics.fillEllipse (thumbX, track.getCentreY() - thumbDiameter * 0.5f,
                          thumbDiameter, thumbDiameter);

    auto textArea = bounds.withRight (switchX - 12.0f);
    graphics.setColour (button.findColour (juce::ToggleButton::textColourId));
    graphics.setFont (juce::Font (juce::FontOptions (15.0f)));
    graphics.drawFittedText (button.getButtonText(), textArea.toNearestInt(),
                             juce::Justification::centredLeft, 1);
}

void PkDistLookAndFeel::drawLinearSlider (juce::Graphics& graphics, int x, int y,
                                         int width, int height, float sliderPos,
                                         float minSliderPos, float maxSliderPos,
                                         juce::Slider::SliderStyle style,
                                         juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal)
    {
        juce::LookAndFeel_V4::drawLinearSlider (graphics, x, y, width, height, sliderPos,
                                               minSliderPos, maxSliderPos, style, slider);
        return;
    }

    juce::ignoreUnused (minSliderPos, maxSliderPos);
    constexpr auto trackHeight = 6.0f;
    auto track = juce::Rectangle<float> (static_cast<float> (x + 7),
                                          static_cast<float> (y) + height * 0.5f - trackHeight * 0.5f,
                                          static_cast<float> (juce::jmax (0, width - 14)),
                                          trackHeight);
    const auto thumbX = juce::jlimit (track.getX(), track.getRight(), sliderPos);

    graphics.setColour (slider.findColour (juce::Slider::backgroundColourId));
    graphics.fillRoundedRectangle (track, trackHeight * 0.5f);
    graphics.setColour (slider.findColour (juce::Slider::trackColourId));
    graphics.fillRoundedRectangle (track.withRight (thumbX), trackHeight * 0.5f);

    constexpr auto thumbDiameter = 17.0f;
    graphics.setColour (juce::Colour (0xffbfc4ca));
    graphics.fillEllipse (thumbX - thumbDiameter * 0.5f + 0.7f,
                          track.getCentreY() - thumbDiameter * 0.5f + 1.0f,
                          thumbDiameter, thumbDiameter);
    graphics.setColour (slider.findColour (juce::Slider::thumbColourId));
    graphics.fillEllipse (thumbX - thumbDiameter * 0.5f,
                          track.getCentreY() - thumbDiameter * 0.5f,
                          thumbDiameter, thumbDiameter);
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
    const auto amount = processor.parameters.getRawParameterValue ("amount")->load();
    const auto dcMix = processor.parameters.getRawParameterValue ("removeDc")->load();
    const auto sampleRate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 44100.0;
    if (hasParameters && sameParameters (parameters, lastParameters)
        && sameFloat (amount, lastAmount) && sameFloat (dcMix, lastDcMix)
        && sameDouble (sampleRate, lastSampleRate))
        return;

    lastParameters = parameters;
    lastAmount = amount;
    lastDcMix = dcMix;
    lastSampleRate = sampleRate;
    hasParameters = true;
    const auto gain = calculateTransferCurveGain (parameters);
    const auto twoPi = 2.0 * std::acos (-1.0);
    const auto dcFilterCoefficient = std::exp (-twoPi * 5.0 / sampleRate);
    auto previousDcInput = 0.0;
    auto previousDcOutput = 0.0;

    constexpr size_t samplesPerCycle = 256;
    constexpr double settlingTimeConstants = 10.0;
    const auto settlingSamples = settlingTimeConstants * sampleRate / (twoPi * 5.0);
    const auto settlingCycles = static_cast<size_t> (std::ceil (settlingSamples / samplesPerCycle));
    const auto warmupSamples = settlingCycles * samplesPerCycle;
    const auto totalSamples = warmupSamples + pointCount - 1;

    for (size_t i = 0; i < pointCount; ++i)
    {
        const auto proportion = static_cast<double> (i) / static_cast<double> (pointCount - 1);
        const auto x = -1.0 + 2.0 * proportion;
        curveValues[i] = static_cast<float> (gain * evaluateTransferCurve (x, parameters));
    }

    for (size_t sampleIndex = 0; sampleIndex <= totalSamples; ++sampleIndex)
    {
        const auto waveInput = std::sin (twoPi * static_cast<double> (sampleIndex)
                                         / static_cast<double> (samplesPerCycle));
        const auto dry = waveInput;
        const auto normalized = gain * evaluateTransferCurve (dry, parameters);
        const auto blocked = normalized - previousDcInput + dcFilterCoefficient * previousDcOutput;
        previousDcInput = normalized;
        previousDcOutput = blocked;
        const auto processed = normalized + dcMix * (blocked - normalized);
        if (sampleIndex >= warmupSamples)
        {
            const auto displayIndex = sampleIndex - warmupSamples;
            waveformValues[displayIndex] = static_cast<float> (dry + amount * (processed - dry));
        }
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
              "Input x: -1 to 1 | static transfer output",
              curveValues, false);
    drawPlot (graphics, area, "Sine Response",
              "Two sine cycles | complete processed output",
              waveformValues, true);
}

void TransferCurveDisplay::drawPlot (juce::Graphics& graphics, juce::Rectangle<int> bounds,
                                     const juce::String& title, const juce::String& footer,
                                     const std::array<float, pointCount>& values, bool waveform)
{
    graphics.setColour (juce::Colour (0xff303234));
    graphics.fillRoundedRectangle (bounds.toFloat(), 7.0f);
    graphics.setColour (juce::Colour (0xff4a4d50));
    graphics.drawRoundedRectangle (bounds.toFloat(), 7.0f, 1.0f);

    auto plot = bounds.reduced (10, 8);
    graphics.setColour (juce::Colour (0xfff2f2f2));
    graphics.setFont (juce::Font (juce::FontOptions (17.0f).withStyle ("Bold")));
    graphics.drawText (title, plot.removeFromTop (20), juce::Justification::centredLeft);
    auto footerArea = plot.removeFromBottom (18);
    plot.reduce (30, 2);
    plot.removeFromBottom (12);
    if (plot.isEmpty())
        return;

    graphics.setColour (juce::Colour (0xff252728));
    graphics.fillRect (plot);

    const auto yFor = [&plot] (double value)
    {
        return static_cast<float> (plot.getY() + (1.5 - value) / 3.0 * plot.getHeight());
    };
    const auto xFor = [&plot] (size_t i)
    {
        const auto proportion = static_cast<float> (i) / static_cast<float> (pointCount - 1);
        return static_cast<float> (plot.getX()) + proportion * static_cast<float> (plot.getWidth());
    };

    graphics.setColour (juce::Colour (0xff3a3d3f));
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

    graphics.setColour (juce::Colour (0xff85898d));
    graphics.drawHorizontalLine (juce::roundToInt (yFor (0.0)), static_cast<float> (plot.getX()),
                                 static_cast<float> (plot.getRight()));

    graphics.setColour (juce::Colour (0xffe2e4e6));
    graphics.setFont (juce::Font (juce::FontOptions (10.0f)));
    graphics.drawFittedText ("1", bounds.getX() + 2, juce::roundToInt (yFor (1.0)) - 6, 26, 12,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("0", bounds.getX() + 2, juce::roundToInt (yFor (0.0)) - 6, 26, 12,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("-1", bounds.getX() + 2, juce::roundToInt (yFor (-1.0)) - 6, 26, 12,
                             juce::Justification::centredRight, 1);

    juce::Path curve;
    curve.startNewSubPath (xFor (0), yFor (values[0]));
    for (size_t i = 1; i < pointCount; ++i)
        curve.lineTo (xFor (i), yFor (values[i]));

    graphics.saveState();
    graphics.reduceClipRegion (plot);
    graphics.setColour (juce::Colour (0xff438fee));
    graphics.strokePath (curve, juce::PathStrokeType (2.0f));
    graphics.restoreState();

    graphics.setColour (juce::Colour (0xffb4b7ba));
    graphics.setFont (juce::Font (juce::FontOptions (10.5f)));
    graphics.drawFittedText (footer, footerArea, juce::Justification::centredLeft, 1);
}

PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& audioProcessor)
    : AudioProcessorEditor (&audioProcessor),
      pluginProcessor (audioProcessor),
      graphDisplay (audioProcessor)
{
    setLookAndFeel (&lookAndFeel);
    setOpaque (true);

    groups[0].setText ("Polynomial");
    groups[1].setText ("Sinusoid");
    groups[2].setText ("Clipping");
    for (auto& group : groups)
        addAndMakeVisible (group);

    amountLabel.setText ("Dry/Wet", juce::dontSendNotification);
    amountLabel.setJustificationType (juce::Justification::centredLeft);
    amountLabel.setFont (juce::Font (juce::FontOptions (20.0f).withStyle ("Bold")));
    amountValueLabel.setJustificationType (juce::Justification::centredRight);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (17.0f)));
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
            valueLabels[i].setText (juce::String (sliders[i].getValue(), i == 6 ? 1 : 2),
                                    juce::dontSendNotification);
        };
        slider.onValueChange();
    }

    normalizeToggle.setButtonText ("Normalize");
    dcToggle.setButtonText ("Remove DC");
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
    setResizeLimits (1080, 760, 1800, 1200);
    setSize (1440, 960);
}

PkDistAudioProcessorEditor::~PkDistAudioProcessorEditor()
{
    setLookAndFeel (nullptr);
}

void PkDistAudioProcessorEditor::updateAmountValue()
{
    amountValueLabel.setText (juce::String (amountSlider.getValue(), 2), juce::dontSendNotification);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colour (0xff292929));

    auto outerBounds = getLocalBounds().reduced (4).toFloat();
    graphics.setColour (juce::Colour (0xff2d2f30));
    graphics.fillRoundedRectangle (outerBounds, 9.0f);
    graphics.setColour (juce::Colour (0xff3e4143));
    graphics.drawRoundedRectangle (outerBounds, 9.0f, 1.0f);

    const auto drawPanel = [&graphics] (juce::Rectangle<int> bounds)
    {
        if (bounds.isEmpty())
            return;
        graphics.setColour (juce::Colour (0xff303234));
        graphics.fillRoundedRectangle (bounds.toFloat(), 8.0f);
        graphics.setColour (juce::Colour (0xff4a4d50));
        graphics.drawRoundedRectangle (bounds.toFloat(), 8.0f, 1.0f);
    };

    drawPanel (amountPanelBounds);
    for (const auto& group : groups)
        drawPanel (group.getBounds());
    drawPanel (optionsPanelBounds);

    auto header = getLocalBounds().reduced (28, 8).removeFromTop (62);
    auto brandArea = header.removeFromLeft (184);
    graphics.setColour (juce::Colour (0xfff5f5f5));
    graphics.setFont (juce::Font (juce::FontOptions (42.0f).withStyle ("Bold")));
    graphics.drawText ("pkDist", brandArea, juce::Justification::centredLeft);

    const auto dividerX = header.getX() + 4;
    graphics.setColour (juce::Colour (0xff777b7e));
    graphics.drawVerticalLine (dividerX, static_cast<float> (header.getY() + 9),
                               static_cast<float> (header.getBottom() - 9));
    header.removeFromLeft (20);

    auto timestampArea = header.removeFromRight (260);
    graphics.setColour (juce::Colour (0xffd2d4d6));
    graphics.setFont (juce::Font (juce::FontOptions (15.0f)));
    graphics.drawText ("Build: " + juce::String (PKDIST_BUILD_TIMESTAMP),
                       timestampArea, juce::Justification::centredRight);

    graphics.setColour (juce::Colour (0xfff2f2f2));
    graphics.setFont (juce::Font (juce::FontOptions (24.0f)));
    graphics.drawText ("Transfer Curve Distortion", header,
                       juce::Justification::centredLeft);
}

void PkDistAudioProcessorEditor::resized()
{
    constexpr auto gap = 16;
    auto area = getLocalBounds().reduced (20);
    area.removeFromTop (62 + 14);

    const auto graphHeight = juce::roundToInt (static_cast<float> (area.getHeight() - gap) * 0.52f);
    const auto controlsHeight = area.getHeight() - gap - graphHeight;
    auto controlsArea = area.removeFromTop (controlsHeight);
    area.removeFromTop (gap);
    graphDisplay.setBounds (area);

    const auto leftWidth = juce::roundToInt (static_cast<float> (controlsArea.getWidth() - gap) * 0.67f);
    auto leftArea = controlsArea.removeFromLeft (leftWidth);
    controlsArea.removeFromLeft (gap);
    auto rightArea = controlsArea;

    amountPanelBounds = leftArea.removeFromTop (72);
    leftArea.removeFromTop (gap);
    const auto polynomialWidth = (leftArea.getWidth() - gap) / 2;
    groups[0].setBounds (leftArea.removeFromLeft (polynomialWidth));
    leftArea.removeFromLeft (gap);
    groups[1].setBounds (leftArea);

    const auto clippingHeight = (rightArea.getHeight() - gap) / 2;
    groups[2].setBounds (rightArea.removeFromTop (clippingHeight));
    rightArea.removeFromTop (gap);
    optionsPanelBounds = rightArea;

    auto amountArea = amountPanelBounds.reduced (22, 13);
    amountLabel.setBounds (amountArea.removeFromLeft (142));
    amountValueLabel.setBounds (amountArea.removeFromRight (72));
    amountSlider.setBounds (amountArea.reduced (4, 4));

    for (size_t i = 0; i < sliders.size(); ++i)
    {
        const auto groupIndex = i < 4 ? 0 : (i < 7 ? 1 : 2);
        const auto firstIndex = groupIndex == 0 ? 0 : (groupIndex == 1 ? 4 : 7);
        const auto itemCount = groupIndex == 0 ? 4 : (groupIndex == 1 ? 3 : 2);
        auto rows = groups[static_cast<size_t> (groupIndex)].getBounds().reduced (18, 34);
        const auto rowHeight = rows.getHeight() / itemCount;
        auto row = rows.withY (rows.getY() + static_cast<int> (i - static_cast<size_t> (firstIndex)) * rowHeight)
                        .withHeight (rowHeight);

        const auto labelWidth = juce::roundToInt (static_cast<float> (row.getWidth()) * 0.36f);
        constexpr auto valueWidth = 68;
        constexpr auto columnGap = 8;
        parameterLabels[i].setBounds (row.removeFromLeft (labelWidth));
        row.removeFromLeft (columnGap);
        valueLabels[i].setBounds (row.removeFromRight (valueWidth));
        row.removeFromRight (columnGap);
        sliders[i].setBounds (row.reduced (0, juce::jmax (5, rowHeight / 3)));
    }

    auto optionsArea = optionsPanelBounds.reduced (16, 14);
    constexpr auto switchWidth = 48;
    constexpr auto labelSwitchGap = 12;
    constexpr auto pairGap = 24;
    const juce::Font toggleFont (juce::FontOptions (15.0f));
    const auto normalizeWidth = juce::roundToInt (
        juce::GlyphArrangement::getStringWidth (toggleFont, normalizeToggle.getButtonText())
        + labelSwitchGap + switchWidth + 4.0f);
    const auto dcWidth = juce::roundToInt (
        juce::GlyphArrangement::getStringWidth (toggleFont, dcToggle.getButtonText())
        + labelSwitchGap + switchWidth + 4.0f);
    const auto pairWidth = normalizeWidth + pairGap + dcWidth;
    auto toggleX = optionsArea.getX() + (optionsArea.getWidth() - pairWidth) / 2;
    const auto toggleY = optionsArea.getY();
    normalizeToggle.setBounds (toggleX, toggleY, normalizeWidth, 38);
    toggleX += normalizeWidth + pairGap;
    dcToggle.setBounds (toggleX, toggleY, dcWidth, 38);

    auto buttonArea = optionsPanelBounds.reduced (16, 14);
    auto buttons = buttonArea.removeFromBottom (44);
    const auto buttonWidth = (buttons.getWidth() - 12) / 2;
    resetButton.setBounds (buttons.removeFromLeft (buttonWidth));
    buttons.removeFromLeft (12);
    randomizeButton.setBounds (buttons);
}
