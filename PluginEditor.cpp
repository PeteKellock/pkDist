#include "PluginEditor.h"
#include "BuildTimestamp.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
constexpr float uiScale = 0.6f;
int ui (int value) { return juce::roundToInt (static_cast<float> (value) * uiScale); }
float ui (float value) { return value * uiScale; }
float uiFont (float value) { return std::max (8.0f, ui (value)); }

constexpr std::array<const char*, 13> parameterIDs
    { "a1", "a2", "a3", "a4", "a5", "a6", "a7", "a8", "depth", "frequency", "phase",
      "clipAmount", "threshold" };
constexpr std::array<const char*, 13> parameterNames
    { "1st Order", "2nd Order", "3rd Order", "4th Order", "5th Order", "6th Order",
      "7th Order", "8th Order", "Depth", "Frequency", "Phase (deg)", "Clip Amount",
      "Clip Threshold" };
constexpr std::array<float, 13> parameterMinimums
    { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f,
      0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
constexpr std::array<float, 13> parameterMaximums
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
      1.0f, 10.0f, 180.0f, 1.0f, 1.0f };
constexpr std::array<float, 13> parameterSteps
    { 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.01f,
      0.01f, 0.05f, 1.0f, 0.01f, 0.01f };
constexpr std::array<float, 13> parameterDefaults
    { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
      0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

bool sameParameters (const TransferCurveParameters& a, const TransferCurveParameters& b)
{
    const auto sameFloat = [] (double left, double right)
    {
        return std::memcmp (&left, &right, sizeof (double)) == 0;
    };

    return sameFloat (a.a1, b.a1) && sameFloat (a.a2, b.a2) && sameFloat (a.a3, b.a3)
        && sameFloat (a.a4, b.a4) && sameFloat (a.a5, b.a5)
        && sameFloat (a.a6, b.a6) && sameFloat (a.a7, b.a7) && sameFloat (a.a8, b.a8)
        && sameFloat (a.depth, b.depth) && sameFloat (a.frequency, b.frequency)
        && sameFloat (a.phaseDegrees, b.phaseDegrees)
        && sameFloat (a.clippingAmount, b.clippingAmount)
        && sameFloat (a.threshold, b.threshold)
        && a.rmsNormalize == b.rmsNormalize;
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

juce::Font PkDistLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    juce::ignoreUnused (buttonHeight);
    return juce::Font (juce::FontOptions (uiFont (19.0f)));
}

void PkDistLookAndFeel::drawGroupComponentOutline (juce::Graphics& graphics, int width, int height,
                                                    const juce::String& text,
                                                    const juce::Justification& position,
                                                    juce::GroupComponent& group)
{
    graphics.saveState();
    constexpr auto groupDrawingScale = 0.8f;
    graphics.addTransform (juce::AffineTransform::scale (groupDrawingScale));
    juce::LookAndFeel_V4::drawGroupComponentOutline (
        graphics, juce::roundToInt (static_cast<float> (width) / groupDrawingScale),
        juce::roundToInt (static_cast<float> (height) / groupDrawingScale),
                                                      text, position, group);
    graphics.restoreState();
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

    auto bounds = button.getLocalBounds().toFloat().reduced (ui (1.0f));
    graphics.setColour (colour);
    graphics.fillRoundedRectangle (bounds, ui (7.0f));
    graphics.setColour (juce::Colour (0xff686c71));
    graphics.drawRoundedRectangle (bounds, ui (7.0f), ui (1.0f));
}

void PkDistLookAndFeel::drawToggleButton (juce::Graphics& graphics, juce::ToggleButton& button,
                                          bool shouldDrawButtonAsHighlighted,
                                          bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (ui (2.0f), ui (3.0f));
    const auto switchWidth = std::max (32.0f, ui (48.0f));
    const auto switchHeight = std::max (18.0f, ui (26.0f));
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

    const auto thumbDiameter = switchHeight - ui (6.0f);
    const auto thumbX = isOn ? track.getRight() - thumbDiameter - ui (3.0f)
                             : track.getX() + ui (3.0f);
    graphics.setColour (juce::Colour (0xfff2f3f4));
    graphics.fillEllipse (thumbX, track.getCentreY() - thumbDiameter * 0.5f,
                          thumbDiameter, thumbDiameter);

    auto textArea = bounds.withRight (switchX - 12.0f);
    graphics.setColour (button.findColour (juce::ToggleButton::textColourId));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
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
    const auto trackHeight = std::max (4.0f, ui (6.0f));
    auto track = juce::Rectangle<float> (static_cast<float> (x) + ui (7.0f),
                                          static_cast<float> (y) + height * 0.5f - trackHeight * 0.5f,
                                          static_cast<float> (juce::jmax (0, width - ui (14))),
                                          trackHeight);
    const auto thumbX = juce::jlimit (track.getX(), track.getRight(), sliderPos);

    graphics.setColour (slider.findColour (juce::Slider::backgroundColourId));
    graphics.fillRoundedRectangle (track, trackHeight * 0.5f);
    graphics.setColour (slider.findColour (juce::Slider::trackColourId));
    graphics.fillRoundedRectangle (track.withRight (thumbX), trackHeight * 0.5f);

    const auto thumbDiameter = std::max (10.0f, ui (17.0f));
    graphics.setColour (juce::Colour (0xffbfc4ca));
    graphics.fillEllipse (thumbX - thumbDiameter * 0.5f + ui (0.7f),
                          track.getCentreY() - thumbDiameter * 0.5f + ui (1.0f),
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
    if (onTimerTick)
        onTimerTick();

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
    if (! hasGainParameters || ! sameParameters (parameters, lastGainParameters))
    {
        lastCalculatedGain = calculateTransferCurveGain (parameters);
        lastGainParameters = parameters;
        hasGainParameters = true;
    }
    const auto gain = lastCalculatedGain;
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
    const auto gap = ui (12);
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

    auto plot = bounds.reduced (ui (10), ui (8));
    graphics.setColour (juce::Colour (0xfff2f2f2));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (17.0f)).withStyle ("Bold")));
    graphics.drawText (title, plot.removeFromTop (ui (20)), juce::Justification::centredLeft);
    auto footerArea = plot.removeFromBottom (ui (26));
    plot.reduce (ui (30), ui (2));
    plot.removeFromBottom (ui (8));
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
                           juce::roundToInt (x) - juce::jmax (ui (18), 12),
                           plot.getBottom() + ui (1), juce::jmax (ui (36), 24),
                           juce::jmax (ui (11), 10),
                           juce::Justification::centred);
    }

    graphics.setColour (juce::Colour (0xff85898d));
    graphics.drawHorizontalLine (juce::roundToInt (yFor (0.0)), static_cast<float> (plot.getX()),
                                 static_cast<float> (plot.getRight()));

    graphics.setColour (juce::Colour (0xffe2e4e6));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (10.0f))));
    const auto axisLabelWidth = juce::jmax (ui (26), 18);
    const auto axisLabelHeight = juce::jmax (ui (12), 10);
    graphics.drawFittedText ("1", bounds.getX() + ui (2), juce::roundToInt (yFor (1.0)) - ui (6), axisLabelWidth, axisLabelHeight,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("0", bounds.getX() + ui (2), juce::roundToInt (yFor (0.0)) - ui (6), axisLabelWidth, axisLabelHeight,
                             juce::Justification::centredRight, 1);
    graphics.drawFittedText ("-1", bounds.getX() + ui (2), juce::roundToInt (yFor (-1.0)) - ui (6), axisLabelWidth, axisLabelHeight,
                             juce::Justification::centredRight, 1);

    juce::Path curve;
    curve.startNewSubPath (xFor (0), yFor (values[0]));
    for (size_t i = 1; i < pointCount; ++i)
        curve.lineTo (xFor (i), yFor (values[i]));

    graphics.saveState();
    graphics.reduceClipRegion (plot);
    graphics.setColour (juce::Colour (0xff438fee));
    graphics.strokePath (curve, juce::PathStrokeType (ui (2.0f)));
    graphics.restoreState();

    graphics.setColour (juce::Colour (0xffb4b7ba));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (21.0f))));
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
    amountLabel.setFont (juce::Font (juce::FontOptions (uiFont (20.0f)).withStyle ("Bold")));
    amountValueLabel.setJustificationType (juce::Justification::centredRight);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (uiFont (17.0f))));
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
        parameterLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
        parameterLabels[i].setJustificationType (juce::Justification::centredLeft);
        valueLabels[i].setJustificationType (juce::Justification::centredRight);
        valueLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (18.0f))));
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

    rmsToggle.setButtonText ("Normalize (RMS)");
    dcToggle.setButtonText ("Remove DC");
    dcToggle.setTooltip ("A 5 Hz high-pass filter removes DC and slightly affects very low frequencies.");
    addAndMakeVisible (rmsToggle);
    addAndMakeVisible (dcToggle);
    rmsAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "rmsNormalize", rmsToggle);
    dcAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "removeDc", dcToggle);
    oversamplingToggle.setButtonText ("Oversampling 4×");
    oversamplingToggle.setTooltip ("Run the transfer curve at four times the host sample rate.");
    addAndMakeVisible (oversamplingToggle);
    oversamplingAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "oversampling4x", oversamplingToggle);
    dspLoadLabel.setText ("DSP Load: 0.0%", juce::dontSendNotification);
    dspLoadLabel.setJustificationType (juce::Justification::centredRight);
    dspLoadLabel.setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
    addAndMakeVisible (dspLoadLabel);
    graphDisplay.onTimerTick = [this]
    {
        dspLoadLabel.setText ("DSP Load: " + juce::String (pluginProcessor.getDspLoad(), 1) + "%",
                              juce::dontSendNotification);
    };
    resetButton.onClick = [this]
    {
        for (size_t i = 0; i < sliders.size(); ++i)
            sliders[i].setValue (parameterDefaults[i], juce::sendNotificationSync);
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
    setResizeLimits (ui (1080), ui (760), ui (1800), ui (1200));
    setSize (ui (1440), ui (960));
}

PkDistAudioProcessorEditor::~PkDistAudioProcessorEditor()
{
    graphDisplay.onTimerTick = {};
    setLookAndFeel (nullptr);
}

void PkDistAudioProcessorEditor::updateAmountValue()
{
    amountValueLabel.setText (juce::String (amountSlider.getValue(), 2), juce::dontSendNotification);
}

void PkDistAudioProcessorEditor::paint (juce::Graphics& graphics)
{
    graphics.fillAll (juce::Colour (0xff292929));

    auto outerBounds = getLocalBounds().reduced (ui (4)).toFloat();
    graphics.setColour (juce::Colour (0xff2d2f30));
    graphics.fillRoundedRectangle (outerBounds, ui (9.0f));
    graphics.setColour (juce::Colour (0xff3e4143));
    graphics.drawRoundedRectangle (outerBounds, ui (9.0f), ui (1.0f));

    const auto drawPanel = [&graphics] (juce::Rectangle<int> bounds)
    {
        if (bounds.isEmpty())
            return;
        graphics.setColour (juce::Colour (0xff303234));
        graphics.fillRoundedRectangle (bounds.toFloat(), ui (8.0f));
        graphics.setColour (juce::Colour (0xff4a4d50));
        graphics.drawRoundedRectangle (bounds.toFloat(), ui (8.0f), ui (1.0f));
    };

    drawPanel (amountPanelBounds);
    for (const auto& group : groups)
        drawPanel (group.getBounds());
    drawPanel (optionsPanelBounds);

    auto header = getLocalBounds().reduced (ui (28), ui (8)).removeFromTop (ui (62));
    auto brandArea = header.removeFromLeft (ui (184));
    graphics.setColour (juce::Colour (0xfff5f5f5));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (42.0f)).withStyle ("Bold")));
    graphics.drawText ("pkDist", brandArea, juce::Justification::centredLeft);

    const auto dividerX = header.getX() + ui (4);
    graphics.setColour (juce::Colour (0xff777b7e));
    graphics.drawVerticalLine (dividerX, static_cast<float> (header.getY() + ui (9)),
                               static_cast<float> (header.getBottom() - ui (9)));
    header.removeFromLeft (ui (20));

    auto timestampArea = header.removeFromRight (ui (260));
    graphics.setColour (juce::Colour (0xffd2d4d6));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
    graphics.drawText ("Build: " + juce::String (PKDIST_BUILD_TIMESTAMP),
                       timestampArea, juce::Justification::centredRight);

    graphics.setColour (juce::Colour (0xfff2f2f2));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (24.0f))));
    graphics.drawText ("Transfer Curve Distortion", header,
                       juce::Justification::centredLeft);
}

void PkDistAudioProcessorEditor::resized()
{
    const auto gap = ui (16);
    auto area = getLocalBounds().reduced (ui (20));
    area.removeFromTop (ui (62 + 14));

    const auto graphHeight = juce::roundToInt (static_cast<float> (area.getHeight() - gap) * 0.52f);
    const auto controlsHeight = area.getHeight() - gap - graphHeight;
    auto controlsArea = area.removeFromTop (controlsHeight);
    area.removeFromTop (gap);
    graphDisplay.setBounds (area);

    const auto leftWidth = juce::roundToInt (static_cast<float> (controlsArea.getWidth() - gap) * 0.67f);
    auto leftArea = controlsArea.removeFromLeft (leftWidth);
    controlsArea.removeFromLeft (gap);
    auto rightArea = controlsArea;

    amountPanelBounds = leftArea.removeFromTop (ui (72));
    leftArea.removeFromTop (gap);
    const auto polynomialWidth = (leftArea.getWidth() - gap) / 2;
    groups[0].setBounds (leftArea.removeFromLeft (polynomialWidth));
    leftArea.removeFromLeft (gap);
    groups[1].setBounds (leftArea);

    const auto clippingHeight = (rightArea.getHeight() - gap) / 2;
    groups[2].setBounds (rightArea.removeFromTop (clippingHeight));
    rightArea.removeFromTop (gap);
    optionsPanelBounds = rightArea;

    auto amountArea = amountPanelBounds.reduced (ui (22), ui (13));
    amountLabel.setBounds (amountArea.removeFromLeft (ui (142)));
    amountValueLabel.setBounds (amountArea.removeFromRight (ui (72)));
    amountSlider.setBounds (amountArea.reduced (ui (4), ui (4)));

    for (size_t i = 0; i < sliders.size(); ++i)
    {
        const auto groupIndex = i < 8 ? 0 : (i < 11 ? 1 : 2);
        const auto firstIndex = groupIndex == 0 ? 0 : (groupIndex == 1 ? 8 : 11);
        const auto itemCount = groupIndex == 0 ? 8 : (groupIndex == 1 ? 3 : 2);
        auto rows = groups[static_cast<size_t> (groupIndex)].getBounds().reduced (ui (18), ui (34));
        const auto rowHeight = rows.getHeight() / itemCount;
        auto row = rows.withY (rows.getY() + static_cast<int> (i - static_cast<size_t> (firstIndex)) * rowHeight)
                        .withHeight (rowHeight);

        const auto labelWidth = juce::roundToInt (static_cast<float> (row.getWidth()) * 0.36f);
        const auto valueWidth = ui (68);
        const auto columnGap = ui (8);
        parameterLabels[i].setBounds (row.removeFromLeft (labelWidth));
        row.removeFromLeft (columnGap);
        valueLabels[i].setBounds (row.removeFromRight (valueWidth));
        row.removeFromRight (columnGap);
        const auto verticalInset = groupIndex == 0
            ? juce::jmax (ui (2), rowHeight / 4)
            : juce::jmax (ui (5), rowHeight / 3);
        sliders[i].setBounds (row.reduced (0, verticalInset));
    }

    auto optionsArea = optionsPanelBounds.reduced (ui (16), ui (14));
    const auto switchWidth = juce::roundToInt (std::max (32.0f, ui (48.0f)));
    constexpr auto labelSwitchGap = 12;
    const juce::Font toggleFont (juce::FontOptions (uiFont (20.0f)));
    const auto toggleWidth = [&] (const juce::ToggleButton& toggle)
    {
        return juce::roundToInt (
            juce::GlyphArrangement::getStringWidth (toggleFont, toggle.getButtonText())
            + labelSwitchGap + switchWidth + ui (4.0f));
    };
    const auto rmsWidth = toggleWidth (rmsToggle);
    const auto dcWidth = toggleWidth (dcToggle);
    const auto toggleY = optionsArea.getY();
    rmsToggle.setBounds (optionsArea.getX(), toggleY, rmsWidth, ui (38));
    dcToggle.setBounds (optionsArea.getRight() - dcWidth, toggleY, dcWidth, ui (38));
    const auto secondRowY = toggleY + ui (40);
    oversamplingToggle.setBounds (optionsArea.getX(), secondRowY,
                                  juce::jmin (optionsArea.getWidth() / 2, ui (250)), ui (38));
    dspLoadLabel.setBounds (optionsArea.getCentreX(), secondRowY,
                            optionsArea.getWidth() - optionsArea.getWidth() / 2, ui (38));

    auto buttonArea = optionsPanelBounds.reduced (ui (16), ui (14));
    auto buttons = buttonArea.removeFromBottom (ui (44));
    const auto buttonWidth = (buttons.getWidth() - ui (12)) / 2;
    resetButton.setBounds (buttons.removeFromLeft (buttonWidth));
    buttons.removeFromLeft (ui (12));
    randomizeButton.setBounds (buttons);
}
