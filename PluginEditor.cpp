#include "PluginEditor.h"
#include "BuildTimestamp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>

// ======================================================================================================
// PluginEditor.cpp implements the controls and graphs shown by the host. JUCE owns the editor while it is
// open; its attachments keep controls synchronized with the processor's APVTS, and its callbacks pass
// user edits into the processor without putting UI work on the audio thread.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // These private helpers provide preset-folder persistence, parameter display metadata, and editable
    // readout parsing. They are used only by this editor translation unit.
    // ======================================================================================================
    juce::ApplicationProperties& getPresetApplicationProperties()
    {
        static juce::ApplicationProperties properties;
        static const auto initialized = [] (juce::ApplicationProperties& appProperties)
        {
            juce::PropertiesFile::Options options;
            options.applicationName = "pkDist";
            options.folderName = "pkDist";
            options.filenameSuffix = "settings";
            options.osxLibrarySubFolder = "Preferences";
            options.storageFormat = juce::PropertiesFile::storeAsXML;
            options.commonToAllUsers = false;
            appProperties.setStorageParameters (options);
            return true;
        } (properties);
        juce::ignoreUnused (initialized);
        return properties;
    }

    juce::File getPresetDialogFolder()
    {
        // Reuse the last successful folder when it still exists; otherwise
        // start from the user's Desktop without rewriting the stored setting.
        auto* settings = getPresetApplicationProperties().getUserSettings();
        const auto remembered = juce::File (settings->getValue ("lastPresetFolder"));
        if (remembered.isDirectory()) return remembered;
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
            .getChildFile ("Desktop");
    }

    void rememberPresetDialogFolder (const juce::File& folder)
    {
        auto* settings = getPresetApplicationProperties().getUserSettings();
        settings->setValue ("lastPresetFolder", folder.getFullPathName());
        settings->saveIfNeeded();
    }

    constexpr float uiScale = 0.6f;
    constexpr int readoutTextInset = 2;
    int ui (int value) { return juce::roundToInt (static_cast<float> (value) * uiScale); }
    float ui (float value) { return value * uiScale; }
    float uiFont (float value) { return std::max (8.0f, ui (value)); }
    int pluginOnToggleWidth()
    {
        const juce::Font font (juce::FontOptions (uiFont (20.0f)));
        const auto labelWidth = juce::roundToInt (
            juce::GlyphArrangement::getStringWidth (font, "Plugin On"));
        const auto switchWidth = std::max (32, ui (48));
        return labelWidth + 7 + switchWidth + 2 * ui (2);
    }

    // Parameter display metadata is indexed with the editor's slider arrays.
    // IDs bind to APVTS, while names/ranges/steps/defaults control presentation.
    constexpr std::array<const char*, 19> parameterIDs
        { "a1", "a2", "a3", "a4", "a5", "depth", "frequency", "phase",
          "sinusoidDepthScaling", "sinusoidFreqScaling", "singleCurve", "splitCurve",
          "upperHalfReversal", "lowerHalfReversal", "expLogMix", "clipAmount", "threshold",
          "filterCutoffHz", "filterSlope" };
    constexpr std::array<const char*, 19> parameterNames
        { "1st Order", "2nd Order", "3rd Order", "4th Order", "5th Order", "Depth",
          "# of Cycles", "Phase", "Depth Scaling", "Freq Scaling", "Single Curve",
          "Split Curve", "Upper Half Reversal", "Lower Half Reversal", "Exp/Log",
          "Clip Amount", "Clip Threshold", "Cutoff", "Slope" };
    constexpr std::array<float, 19> parameterMinimums
        { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, 0.0f, 0.1f, 0.0f, -1.0f, -1.0f,
          -20.0f, -20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 20.0f, 6.0f };
    constexpr std::array<float, 19> parameterMaximums
        { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 100.0f, 180.0f, 1.0f, 1.0f,
          20.0f, 20.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 20000.0f, 48.0f };
    constexpr std::array<float, 19> parameterSteps
        { 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.0f, 1.0f, 0.01f, 0.01f,
          0.05f, 0.05f, 0.01f, 0.01f, 0.01f, 0.01f, 0.01f, 0.0f, 6.0f };
    constexpr std::array<float, 19> parameterDefaults
        { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f,
          0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 20000.0f, 6.0f };
    constexpr std::array<const char*, 4> linearParameterIDs
        { "linearPosition", "linearDeviation", "linearSegments", "linearMaxDeviation" };
    constexpr std::array<const char*, 4> linearParameterNames
        { "Position", "Deviation", "# of Segments", "Max Deviation" };
    constexpr std::array<float, 4> linearParameterMinimums { 0.001f, -1.0f, 3.0f, 0.0f };
    constexpr std::array<float, 4> linearParameterMaximums { 0.999f, 1.0f, 8.0f, 1.0f };
    constexpr std::array<float, 4> linearParameterSteps { 0.001f, 0.001f, 1.0f, 0.001f };
    constexpr std::array<float, 4> linearParameterDefaults { 0.5f, 0.0f, 3.0f, 0.0f };
    constexpr std::array<const char*, 3> compansionParameterIDs
        { "levelIndependence", "compansionAttackMs", "compansionReleaseMs" };
    constexpr std::array<const char*, 3> compansionParameterNames
        { "Compansion Ratio", "Attack", "Release" };

    bool sameParameters (const TransferCurveParameters& a, const TransferCurveParameters& b)
    {
        const auto sameFloat = [] (double left, double right)
        {
            // Byte comparison treats exact snapshot identity as a bit-level
            // condition, including signed zero and tiny host-float residues.
            return std::memcmp (&left, &right, sizeof (double)) == 0;
        };

        return sameFloat (a.a1, b.a1) && sameFloat (a.a2, b.a2) && sameFloat (a.a3, b.a3)
            && sameFloat (a.a4, b.a4) && sameFloat (a.a5, b.a5)
            && sameFloat (a.depth, b.depth) && sameFloat (a.frequency, b.frequency)
            && sameFloat (a.phaseDegrees, b.phaseDegrees)
            && sameFloat (a.sinusoidDepthScaling, b.sinusoidDepthScaling)
            && sameFloat (a.sinusoidFrequencyScaling, b.sinusoidFrequencyScaling)
            && sameFloat (a.clippingAmount, b.clippingAmount)
            && sameFloat (a.threshold, b.threshold)
            && sameFloat (a.singleCurve, b.singleCurve)
            && sameFloat (a.splitCurve, b.splitCurve)
            && sameFloat (a.upperHalfReversal, b.upperHalfReversal)
            && sameFloat (a.lowerHalfReversal, b.lowerHalfReversal)
            && sameFloat (a.expLogMix, b.expLogMix)
            && sameFloat (a.filterCutoffHz, b.filterCutoffHz)
            && a.filterSlopeDbPerOctave == b.filterSlopeDbPerOctave
            && a.linearMode == b.linearMode
            && sameFloat (a.linearPosition, b.linearPosition)
            && sameFloat (a.linearDeviation, b.linearDeviation)
            && a.linearSegments == b.linearSegments
            && sameFloat (a.linearMaxDeviation, b.linearMaxDeviation)
            && a.linearRandomFractions == b.linearRandomFractions
            && a.stageOrder == b.stageOrder
            && a.activeStages == b.activeStages
            && a.rmsNormalize == b.rmsNormalize
            && a.normalizeTC == b.normalizeTC
            && a.normalizeEveryStage == b.normalizeEveryStage;
    }

    bool sameFloat (float a, float b)
    {
        return std::memcmp (&a, &b, sizeof (float)) == 0;
    }

    bool sameDouble (double a, double b)
    {
        return std::memcmp (&a, &b, sizeof (double)) == 0;
    }

    bool parseDisplayedValue (juce::String text, bool isPercent, double& value)
    {
        // Accept the display suffixes this editor generates, then require the
        // remaining text to contain exactly one finite numeric value.
        text = text.trim();
        if (isPercent)
        {
            const auto lowerText = text.toLowerCase();
            if (lowerText.endsWith ("log") || lowerText.endsWith ("exp"))
                text = text.substring (0, text.length() - 3).trim();
            if (text.endsWith ("%"))
                text = text.dropLastCharacters (1).trim();
        }

        const auto input = text.toStdString();
        const auto* start = input.c_str();
        char* end = nullptr;
        const auto parsed = std::strtod (start, &end);
        // strtod accepts valid prefixes, so check the unconsumed tail below.
        if (end == start || ! std::isfinite (parsed))
            return false;

        while (*end != '\0' && std::isspace (static_cast<unsigned char> (*end)))
            ++end;
        if (*end != '\0')
            return false;

        value = isPercent ? parsed / 100.0 : parsed;
        return std::isfinite (value);
    }

    juce::String formatFilterCutoff (double cutoffHz)
    {
        return cutoffHz >= 1000.0
            ? juce::String (cutoffHz / 1000.0, 1) + " kHz"
            : juce::String (juce::roundToInt (cutoffHz)) + " Hz";
    }

    bool parseFilterCutoff (juce::String text, double& value)
    {
        // Convert an optional kHz suffix to the parameter's native Hz unit.
        text = text.trim().toLowerCase();
        auto multiplier = 1.0;
        if (text.endsWith ("khz"))
        {
            text = text.dropLastCharacters (3).trim();
            multiplier = 1000.0;
        }
        else if (text.endsWith ("hz"))
            text = text.dropLastCharacters (2).trim();
        if (! parseDisplayedValue (text, false, value))
            return false;
        value *= multiplier;
        return std::isfinite (value);
    }

    bool parseFilterSlope (juce::String text, double& value)
    {
        // The host/DSP store slope as a number of dB per octave; the suffix is
        // only a display aid and is not part of the parameter value.
        text = text.trim();
        if (text.toLowerCase().endsWith ("db/oct"))
            text = text.dropLastCharacters (6).trim();
        return parseDisplayedValue (text, false, value);
    }

    juce::String formatCompansionRatio (double levelIndependence)
    {
        const auto sliderValue = std::clamp (levelIndependence, 0.0, 1.0);
        if (sliderValue <= 0.0)
            return "1:1";
        if (sliderValue >= 1.0)
            return "32:1";

        auto ratioText = juce::String (compansionRatioFromSlider (sliderValue), 2);
        while (ratioText.endsWith ("0"))
            ratioText = ratioText.dropLastCharacters (1);
        if (ratioText.endsWith ("."))
            ratioText = ratioText.dropLastCharacters (1);
        return ratioText + ":1";
    }

    void makeValueLabelEditable (EditableValueLabel& label, juce::Slider& slider,
                                 bool isPercent, std::function<void()> refreshDisplay)
    {
        // Reusable path for labels whose display unit is otherwise the slider's
        // native value. Specialized units provide their own commit parser.
        label.setEditable (true, false, false);
        label.onCommit = [&slider, isPercent, refreshDisplay] (const juce::String& text)
        {
            double enteredValue = 0.0;
            if (! parseDisplayedValue (text, isPercent, enteredValue))
            {
                refreshDisplay();
                return;
            }

            const auto boundedValue = juce::jlimit (slider.getMinimum(), slider.getMaximum(),
                                                    enteredValue);
            slider.setValue (boundedValue, juce::sendNotificationSync);
            refreshDisplay();
        };
    }
} // namespace

// ======================================================================================================
// StageSequenceInputFilter keeps the editable stage-order field to the six supported stage letters before
// commitStageSequence() validates and publishes the complete permutation.
// ======================================================================================================
juce::String PkDistAudioProcessorEditor::StageSequenceInputFilter::filterNewText (
    juce::TextEditor&, const juce::String& input)
{
    auto result = juce::String {};
    for (auto character : input)
    {
        character = juce::CharacterFunctions::toUpperCase (character);
        if (character == 'L' || character == 'E' || character == 'P'
            || character == 'S' || character == 'C' || character == 'F')
            result += juce::String::charToString (character);
    }
    return result;
}

// ======================================================================================================
// PkDistLookAndFeel centralizes the plug-in's dark palette and compact control drawing. JUCE calls these
// drawing hooks while painting the editor; they only render state and do not alter processor parameters.
// ======================================================================================================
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

    const auto labelSwitchGap = button.getName() == "pluginOn" ? 7.0f
        : (button.getName().startsWith ("activeStage") ? 4.0f : 12.0f);
    auto textArea = bounds.withRight (switchX - labelSwitchGap);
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
    const auto sliderName = slider.getName();
    const auto isCurveStageSlider = std::any_of (
        parameterIDs.begin(), parameterIDs.end(), [&sliderName] (const char* id)
        {
            return sliderName == id;
        }) || std::any_of (
        linearParameterIDs.begin(), linearParameterIDs.end(), [&sliderName] (const char* id)
        {
            return sliderName == id;
        });
    const auto thumbDiameter = std::max (10.0f, ui (17.0f));
    const auto trackInset = isCurveStageSlider ? 2.0f : ui (7.0f);
    const auto trackHeight = std::max (4.0f, ui (6.0f));
    const auto trackWidth = isCurveStageSlider
        ? juce::jmax (0.0f, static_cast<float> (width) - 2.0f * trackInset)
        : static_cast<float> (juce::jmax (0, width - ui (14)));
    auto track = juce::Rectangle<float> (static_cast<float> (x) + trackInset,
                                          static_cast<float> (y) + height * 0.5f - trackHeight * 0.5f,
                                          trackWidth,
                                          trackHeight);
    const auto thumbX = juce::jlimit (track.getX(), track.getRight(), sliderPos);

    graphics.setColour (slider.findColour (juce::Slider::backgroundColourId));
    graphics.fillRoundedRectangle (track, trackHeight * 0.5f);
    graphics.setColour (slider.findColour (juce::Slider::trackColourId));
    graphics.fillRoundedRectangle (track.withRight (thumbX), trackHeight * 0.5f);

    graphics.setColour (juce::Colour (0xffbfc4ca));
    graphics.fillEllipse (thumbX - thumbDiameter * 0.5f + ui (0.7f),
                          track.getCentreY() - thumbDiameter * 0.5f + ui (1.0f),
                          thumbDiameter, thumbDiameter);
    graphics.setColour (slider.findColour (juce::Slider::thumbColourId));
    graphics.fillEllipse (thumbX - thumbDiameter * 0.5f,
                          track.getCentreY() - thumbDiameter * 0.5f,
                          thumbDiameter, thumbDiameter);
}

// ======================================================================================================
// TransferCurveDisplay samples processor snapshots for the two graphs. Its timer runs on JUCE's message
// thread, while the processor publishes parameter/DSP snapshots safely for display.
// ======================================================================================================
TransferCurveDisplay::TransferCurveDisplay (PkDistAudioProcessor& audioProcessor)
    : processor (audioProcessor)
{
    setOpaque (true);
    timerCallback();
    startTimerHz (15);
}

TransferCurveDisplay::~TransferCurveDisplay()
{
    stopTimer();
}

// ======================================================================================================
// The timer notices new curve state and requests repainting; paint() and drawPlot() then render the static
// transfer curve and the processed two-cycle sine response without touching live audio buffers.
// ======================================================================================================
void TransferCurveDisplay::timerCallback()
{
    // This timer is attached to the display Component and therefore runs on
    // JUCE's message thread, not the host's audio callback.
    if (onTimerTick)
        onTimerTick();

    const auto prepared = processor.getPreparedTransferCurve();
    const auto& parameters = prepared.parameters;
    // Compare the last message-thread snapshot first. Unchanged controls need
    // neither a new 513-point curve sample nor another background render request.
    const auto amount = processor.parameters.getRawParameterValue ("amount")->load();
    const auto dcMix = processor.parameters.getRawParameterValue ("removeDc")->load();
    const auto compansion = CompansionParameters {
        processor.parameters.getRawParameterValue ("levelIndependence")->load(),
        processor.parameters.getRawParameterValue ("compansionAttackMs")->load(),
        processor.parameters.getRawParameterValue ("compansionReleaseMs")->load()
    };
    const auto oversamplingEnabled = processor.parameters.getRawParameterValue ("oversampling4x")->load() >= 0.5f;
    const auto sampleRate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 44100.0;
    if (hasParameters && sameParameters (parameters, lastParameters)
        && sameFloat (amount, lastAmount) && sameFloat (dcMix, lastDcMix)
        && sameDouble (compansion.levelIndependence, lastCompansion.levelIndependence)
        && sameDouble (compansion.attackMilliseconds, lastCompansion.attackMilliseconds)
        && sameDouble (compansion.releaseMilliseconds, lastCompansion.releaseMilliseconds)
        && oversamplingEnabled == lastOversamplingEnabled
        && sameDouble (sampleRate, lastSampleRate))
    {
        // Even when controls are unchanged, a background graph render may have
        // completed since the previous tick; collect it without resubmitting.
        SineResponseResult result;
        if (sineResponseWorker.takeLatestResult (result)
            && result.generation == requestedGeneration)
        {
            waveformValues = result.waveform;
            repaint();
        }
        return;
    }

    lastParameters = parameters;
    lastAmount = amount;
    lastDcMix = dcMix;
    lastCompansion = compansion;
    lastOversamplingEnabled = oversamplingEnabled;
    lastSampleRate = sampleRate;
    hasParameters = true;
    // The left plot is static transfer output over [-1,1]. The sine plot includes
    // the full kernel and is rendered asynchronously from this same snapshot.
    for (size_t i = 0; i < pointCount; ++i)
    {
        // Include both endpoints and evenly spaced inputs so the plotted x axis
        // matches the graph labels exactly.
        const auto proportion = static_cast<double> (i) / static_cast<double> (pointCount - 1);
        const auto x = -1.0 + 2.0 * proportion;
        curveValues[i] = static_cast<float> (evaluatePreparedTransferCurve (x, prepared));
    }

    SineResponseRequest request;
    request.generation = ++requestedGeneration;
    request.sampleRate = sampleRate;
    request.preparedCurve = prepared;
    request.amount = amount;
    request.dcMix = dcMix;
    request.oversamplingEnabled = oversamplingEnabled;
    request.compansion = compansion;
    sineResponseWorker.submit (request);

    SineResponseResult result;
    if (sineResponseWorker.takeLatestResult (result)
        && result.generation == requestedGeneration)
    {
        waveformValues = result.waveform;
    }

    repaint();
}

void TransferCurveDisplay::paint (juce::Graphics& graphics)
{
    // paint() only draws cached arrays. It performs no DSP or file/thread wait,
    // so repeated host repaints remain cheap and message-thread safe.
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

    // Keep title/footer outside the plot rectangle so axes and data share one
    // fixed inner region in both graph panels.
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

    // The graph uses a fixed vertical range of -1.5..1.5; x maps evenly over
    // all 513 samples, including both ends of the displayed interval.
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
    // Draw half-unit horizontal guides, including the zero line which is
    // redrawn brighter below to make positive/negative output easy to compare.
    for (int tick = -3; tick <= 3; ++tick)
    {
        const auto value = static_cast<double> (tick) * 0.5;
        const auto y = yFor (value);
        graphics.drawHorizontalLine (juce::roundToInt (y), static_cast<float> (plot.getX()),
                                     static_cast<float> (plot.getRight()));
    }

    constexpr auto xTicks = 4;
    // The left graph uses input x=-1..1; the right graph uses normalized time
    // 0..1 across its two-cycle capture.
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
    // Build the entire path before clipping so the panel boundary clips strokes
    // rather than changing the sampled waveform data.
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

// ======================================================================================================
// The editor constructor creates controls, attaches them to APVTS parameters, and wires non-parameter
// actions such as preset dialogs and stage-order editing. JUCE constructs it when the host opens the UI.
// ======================================================================================================
PkDistAudioProcessorEditor::PkDistAudioProcessorEditor (PkDistAudioProcessor& audioProcessor)
    : AudioProcessorEditor (&audioProcessor),
      pluginProcessor (audioProcessor),
      graphDisplay (audioProcessor)
{
    // --- Establish the editor's JUCE ownership and drawing context. ---
    // AudioProcessorEditor is the host-owned window around these Components;
    // pluginProcessor is a reference back to the longer-lived audio processor.
    // The graph also reads processor snapshots, but never asks the audio thread
    // to call into a Component.
    setLookAndFeel (&lookAndFeel);
    setOpaque (true);

    // --- Create the six visual containers before placing their children. ---
    // GroupComponent paints a titled outline; it does not own or parameterize
    // the sliders that will be added to the same editor separately.
    groups[0].setText ("Linear");
    groups[1].setText ("Exponential/Log");
    groups[2].setText ("Polynomial");
    groups[3].setText ("Sinusoid");
    groups[4].setText ("Clipping");
    groups[5].setText ("Filter (Low Pass)");
    for (auto& group : groups)
        addAndMakeVisible (group);

    // --- Configure the global Dry/Wet control. ---
    // A SliderAttachment is a JUCE bridge: it listens for host/APVTS changes
    // and sends GUI gestures back through the same parameter. The separate
    // value Label remains editable while the slider draws only its track/thumb.
    amountLabel.setText ("Dry/Wet", juce::dontSendNotification);
    amountLabel.setJustificationType (juce::Justification::centredLeft);
    amountLabel.setFont (juce::Font (juce::FontOptions (uiFont (20.0f)).withStyle ("Bold")));
    amountValueLabel.setJustificationType (juce::Justification::centredRight);
    amountValueLabel.setFont (juce::Font (juce::FontOptions (uiFont (17.0f))));
    amountValueLabel.setName ("amountValue");
    amountSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    amountSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible (amountLabel);
    addAndMakeVisible (amountValueLabel);
    addAndMakeVisible (amountSlider);
    amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        pluginProcessor.parameters, "amount", amountSlider);
    // Slider callbacks run on the message thread; updating this label here
    // keeps the displayed native value in step with mouse and host automation.
    amountSlider.onValueChange = [this] { updateAmountValue(); };
    updateAmountValue();
    makeValueLabelEditable (amountValueLabel, amountSlider, false,
                            [this] { updateAmountValue(); });

    // --- Build the 19 transfer-curve sliders from parallel metadata tables. ---
    // The array index selects a control's label/range/formatting together. The
    // stable parameter ID is the actual connection key; visible text is free to
    // change without changing host automation identity or saved session state.
    for (size_t i = 0; i < sliders.size(); ++i)
    {
        // Configure the visual control independently from its APVTS parameter.
        // SliderAttachment below is what makes the visual value bidirectional.
        auto& slider = sliders[i];
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setName (parameterIDs[i]);
        slider.setRange (parameterMinimums[i], parameterMaximums[i], parameterSteps[i]);
        slider.setNumDecimalPlacesToDisplay (i == 7 || i == 18 ? 0 : 2);
        parameterLabels[i].setText (parameterNames[i], juce::dontSendNotification);
        parameterLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
        parameterLabels[i].setJustificationType (juce::Justification::centredLeft);
        parameterLabels[i].setBorderSize ({ 0, 0, 0, 0 });
        valueLabels[i].setJustificationType (juce::Justification::centredLeft);
        valueLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (18.0f))));
        valueLabels[i].setBorderSize ({ 0, readoutTextInset, 0, 0 });
        valueLabels[i].setName (parameterIDs[i]);
        if (i == 12 || i == 13)
        {
            valueLabels[i].onEditorShow = [this, i] { valueLabels[i].setAlpha (1.0f); };
            valueLabels[i].onEditorHide = [this, i]
            {
                const auto enabled = sliders[10].getValue() != 0.0;
                valueLabels[i].setAlpha (enabled ? 1.0f : 0.21f);
            };
        }
        addAndMakeVisible (parameterLabels[i]);
        addAndMakeVisible (valueLabels[i]);
        addAndMakeVisible (slider);

        sliderAttachments[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            pluginProcessor.parameters, parameterIDs[i], slider);
        // Cutoff is logarithmic in frequency: equal normalized movement should
        // cover octaves evenly rather than spending most travel near 20 kHz.
        if (i == 17)
        {
            constexpr auto cutoffStart = 20.0;
            constexpr auto cutoffEnd = 20000.0;
            slider.setNormalisableRange ({ cutoffStart, cutoffEnd,
                [] (double, double, double proportion)
                {
                    return cutoffStart * std::pow (cutoffEnd / cutoffStart, proportion);
                },
                [] (double, double, double value)
                {
                    value = juce::jlimit (cutoffStart, cutoffEnd, value);
                    return std::log (value / cutoffStart) / std::log (cutoffEnd / cutoffStart);
                }});
        }
        // The callback formats native values for people, while APVTS continues
        // to store native units (for example Hz rather than a displayed kHz).
        // These callbacks are invoked by the attachment as well as user edits.
        slider.onValueChange = [this, i]
        {
            if (i == 14)
            {
                const auto logPercent = juce::roundToInt (sliders[i].getValue() * 100.0);
                valueLabels[i].setDisplayText (juce::String (logPercent) + "% Log");
            }
            else if (i == 17)
                valueLabels[i].setDisplayText (formatFilterCutoff (sliders[i].getValue()));
            else if (i == 18)
                valueLabels[i].setDisplayText (
                    juce::String (juce::roundToInt (sliders[i].getValue())) + " dB/oct");
            else
            {
                valueLabels[i].setDisplayText (
                    juce::String (sliders[i].getValue(), i == 7 ? 0 : 2));
            }
            if (i == 10)
                updateReversalControlState();
        };
        slider.onValueChange();
        if (i == 17 || i == 18)
        {
            // Cutoff and slope accept unit suffixes; their specialized parsers
            // strip those suffixes before setting the native parameter value.
            auto& label = valueLabels[i];
            label.setEditable (true, false, false);
            label.onCommit = [this, i] (const juce::String& text)
            {
                double value = 0.0;
                const auto valid = i == 17 ? parseFilterCutoff (text, value)
                                           : parseFilterSlope (text, value);
                if (valid)
                    sliders[i].setValue (value, juce::sendNotificationSync);
                sliders[i].onValueChange();
            };
        }
        else
            makeValueLabelEditable (valueLabels[i], slider, i == 14,
                                   [this, i] { sliders[i].onValueChange(); });
    }

    // --- Configure Linear controls, whose random curve has extra state. ---
    // The four sliders are ordinary APVTS parameters. Random mode and its seven
    // precise deviation fractions are processor state, so the section actions
    // below update them through processor methods as well as moving sliders.
    for (size_t i = 0; i < linearSliders.size(); ++i)
    {
        // Linear values are shown separately because Segment count is integer,
        // while Position/Deviation/Max Deviation have three decimal places.
        auto& slider = linearSliders[i];
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setName (linearParameterIDs[i]);
        slider.setRange (linearParameterMinimums[i], linearParameterMaximums[i],
                         linearParameterSteps[i]);
        linearLabels[i].setText (linearParameterNames[i], juce::dontSendNotification);
        linearLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
        linearLabels[i].setJustificationType (juce::Justification::centredLeft);
        linearLabels[i].setBorderSize ({ 0, 0, 0, 0 });
        linearValueLabels[i].setJustificationType (juce::Justification::centredLeft);
        linearValueLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (18.0f))));
        linearValueLabels[i].setBorderSize ({ 0, readoutTextInset, 0, 0 });
        linearValueLabels[i].setDisplayText ("0.00");
        linearValueLabels[i].setName (linearParameterIDs[i]);
        addAndMakeVisible (linearLabels[i]);
        addAndMakeVisible (linearValueLabels[i]);
        addAndMakeVisible (slider);
        linearSliderAttachments[i] = std::make_unique<
            juce::AudioProcessorValueTreeState::SliderAttachment> (
                pluginProcessor.parameters, linearParameterIDs[i], slider);
        // Segment count is rendered as an integer; the other Linear values
        // retain three decimal places so small stored deviations are visible.
        slider.onValueChange = [this, i]
        {
            const auto precision = i == 2 ? 0 : 3;
            linearValueLabels[i].setDisplayText (
                juce::String (linearSliders[i].getValue(), precision));
        };
        slider.onValueChange();
        makeValueLabelEditable (linearValueLabels[i], slider, false,
                               [this, i] { linearSliders[i].onValueChange(); });
    }

    // --- Configure Level Independence (compansion) controls. ---
    // The first slider is a normalized control rendered as a ratio. Attack and
    // Release are native milliseconds with logarithmic pointer travel; the
    // processor also enforces Release >= Attack for host-originated edits.
    for (size_t i = 0; i < compansionSliders.size(); ++i)
    {
        // Read the range from APVTS so GUI and host share native bounds. Attack
        // and Release then use a logarithmic slider mapping over milliseconds.
        auto& slider = compansionSliders[i];
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setName (compansionParameterIDs[i]);
        auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (
            pluginProcessor.parameters.getParameter (compansionParameterIDs[i]));
        if (parameter != nullptr)
        {
            // Reuse the APVTS range as the source of truth instead of duplicating
            // bounds here. The custom mapping changes only slider travel, not
            // the value stored in the parameter tree or passed to the DSP.
            const auto& range = parameter->getNormalisableRange();
            slider.setRange (range.start, range.end, range.interval);
            if (i > 0)
            {
                const auto start = static_cast<double> (range.start);
                const auto end = static_cast<double> (range.end);
                slider.setNormalisableRange ({ start, end,
                    [start, end] (double, double, double proportion)
                    {
                        return start * std::pow (end / start, proportion);
                    },
                    [start, end] (double, double, double value)
                    {
                        value = juce::jlimit (start, end, value);
                        return std::log (value / start) / std::log (end / start);
                    }});
            }
        }
        compansionLabels[i].setText (compansionParameterNames[i], juce::dontSendNotification);
        compansionLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
        compansionLabels[i].setJustificationType (juce::Justification::centredLeft);
        compansionValueLabels[i].setJustificationType (juce::Justification::centredRight);
        compansionValueLabels[i].setFont (juce::Font (juce::FontOptions (uiFont (18.0f))));
        compansionValueLabels[i].setName (compansionParameterIDs[i]);
        addAndMakeVisible (compansionLabels[i]);
        addAndMakeVisible (compansionValueLabels[i]);
        addAndMakeVisible (slider);
        compansionSliderAttachments[i] = std::make_unique<
            juce::AudioProcessorValueTreeState::SliderAttachment> (
                pluginProcessor.parameters, compansionParameterIDs[i], slider);
        slider.onValueChange = [this, i]
        {
            // Keep the timing pair valid immediately for GUI edits. The
            // processor's listener applies the same invariant to host changes.
            if (i == 1)
            {
                const auto attackMilliseconds = compansionSliders[1].getValue();
                if (std::abs (compansionSliders[2].getValue() - attackMilliseconds) > 1.0e-6)
                    compansionSliders[2].setValue (attackMilliseconds,
                                                   juce::sendNotificationSync);
            }
            else if (i == 2)
            {
                const auto attackMilliseconds = compansionSliders[1].getValue();
                if (compansionSliders[2].getValue() < attackMilliseconds)
                    compansionSliders[2].setValue (attackMilliseconds,
                                                   juce::sendNotificationSync);
            }

            if (i == 0)
                compansionValueLabels[i].setDisplayText (
                    formatCompansionRatio (compansionSliders[i].getValue()));
            else
                compansionValueLabels[i].setDisplayText (
                    juce::String (compansionSliders[i].getValue(), 2));
        };
        slider.onValueChange();
        if (i == 0)
        {
            // A typed ratio is converted back to the normalized slider value;
            // this avoids exposing the internal 0..1 mapping in the UI.
            auto& valueLabel = compansionValueLabels[i];
            valueLabel.setEditable (true, false, false);
            valueLabel.onCommit = [this, i] (const juce::String& text)
            {
                auto ratioText = text.trim();
                if (ratioText.endsWith (":1"))
                    ratioText = ratioText.dropLastCharacters (2).trim();
                double ratio = 0.0;
                if (! parseDisplayedValue (ratioText, false, ratio) || ratio <= 0.0)
                {
                    compansionSliders[i].onValueChange();
                    return;
                }
                ratio = std::clamp (ratio, 1.0, compansionMaximumRatio);
                const auto levelIndependence = compansionSliderFromRatio (ratio);
                compansionSliders[i].setValue (levelIndependence,
                                               juce::sendNotificationSync);
                compansionSliders[i].onValueChange();
            };
        }
        else
        {
            makeValueLabelEditable (compansionValueLabels[i], slider, false,
                [this, i] { compansionSliders[i].onValueChange(); });
        }
    }
    // The ratio control displays a 1:1..32:1 label while retaining its normalized
    // APVTS value; Attack and Release labels display their native milliseconds.
    compansionHeading.setText ("Level Independence", juce::dontSendNotification);
    compansionHeading.setName ("levelIndependenceHeading");
    compansionHeading.setFont (juce::Font (juce::FontOptions (uiFont (20.0f)).withStyle ("Bold")));
    compansionHeading.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (compansionHeading);
    updateReversalControlState();

    // --- Bind the utility toggles to APVTS booleans. ---
    // ButtonAttachment is the toggle equivalent of SliderAttachment. Plugin On
    // is handled explicitly because the VST3 wrapper's standard Bypass control
    // has opposite polarity and must share this same processor setting.
    rmsToggle.setButtonText ("RMS Level Compensation");
    dcToggle.setButtonText ("Remove DC");
    dcToggle.setTooltip ("A 5 Hz high-pass filter removes DC and slightly affects very low frequencies.");
    addAndMakeVisible (rmsToggle);
    addAndMakeVisible (dcToggle);
    rmsAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "rmsNormalize", rmsToggle);
    dcAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "removeDc", dcToggle);
    oversamplingToggle.setButtonText ("Oversampling 4x");
    oversamplingToggle.setTooltip ("Run the transfer curve at four times the host sample rate.");
    addAndMakeVisible (oversamplingToggle);
    oversamplingAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "oversampling4x", oversamplingToggle);
    normalizeTCToggle.setButtonText ("Normalize Final TC");
    addAndMakeVisible (normalizeTCToggle);
    normalizeTCAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        pluginProcessor.parameters, "normalizeTC", normalizeTCToggle);
    normalizeEveryStageToggle.setButtonText ("Normalize Multiple TC Stages");
    addAndMakeVisible (normalizeEveryStageToggle);
    normalizeEveryStageAttachment = std::make_unique<
        juce::AudioProcessorValueTreeState::ButtonAttachment> (
            pluginProcessor.parameters, "normalizeEveryStage", normalizeEveryStageToggle);
    pluginOnToggle.setButtonText ("Plugin On");
    pluginOnToggle.setName ("pluginOn");
    pluginOnToggle.setToggleState (
        pluginProcessor.parameters.getRawParameterValue ("pluginOn")->load() >= 0.5f,
        juce::dontSendNotification);
    pluginOnToggle.onClick = [this]
    {
        // setValueNotifyingHost sends the GUI gesture through JUCE's parameter
        // API, so automation and the wrapper's inverted Bypass view stay synced.
        auto* pluginOn = pluginProcessor.parameters.getParameter ("pluginOn");
        pluginOn->setValueNotifyingHost (pluginOn->convertTo0to1 (
            pluginOnToggle.getToggleState() ? 1.0f : 0.0f));
    };
    addAndMakeVisible (pluginOnToggle);
    buildTimestampLabel.setText ("Build: " + juce::String (PKDIST_BUILD_TIMESTAMP),
                                 juce::dontSendNotification);
    buildTimestampLabel.setName ("buildTimestamp");
    buildTimestampLabel.setJustificationType (juce::Justification::centredLeft);
    buildTimestampLabel.setFont (juce::Font (juce::FontOptions (uiFont (16.0f))));
    addAndMakeVisible (buildTimestampLabel);
    saveButton.setButtonText ("Save Preset");
    loadButton.setButtonText ("Load Preset");
    saveButton.setName ("savePreset");
    loadButton.setName ("loadPreset");
    loadedPresetNameLabel.setName ("loadedPresetName");
    loadedPresetNameLabel.setJustificationType (juce::Justification::centredLeft);
    loadedPresetNameLabel.setBorderSize ({ 0, 0, 0, 0 });
    loadedPresetNameLabel.setFont (compansionValueLabels[0].getFont());
    loadedPresetNameLabel.setColour (juce::Label::textColourId, juce::Colour (0xffb9bcc0));
    loadedPresetNameLabel.setText ("No preset loaded", juce::dontSendNotification);
    saveButton.onClick = [this] { showPresetDialog (true); };
    loadButton.onClick = [this] { showPresetDialog (false); };
    addAndMakeVisible (saveButton);
    addAndMakeVisible (loadButton);
    addAndMakeVisible (loadedPresetNameLabel);
    setLoadedPresetName (pluginProcessor.getLastLoadedPresetName());
    dspLoadLabel.setText ("DSP Load: 0.0%", juce::dontSendNotification);
    dspLoadLabel.setName ("dspLoadReadout");
    dspLoadLabel.setJustificationType (juce::Justification::centredLeft);
    dspLoadLabel.setFont (juce::Font (juce::FontOptions (uiFont (20.0f))));
    addAndMakeVisible (dspLoadLabel);
    sequenceLabel.setText ("Stage Order", juce::dontSendNotification);
    sequenceLabel.setName ("tcSequenceLabel");
    sequenceLabel.setJustificationType (juce::Justification::centredLeft);
    sequenceLabel.setFont (juce::Font (juce::FontOptions (uiFont (18.0f))));
    addAndMakeVisible (sequenceLabel);
    // --- Wire stage order as one editable six-letter transaction. ---
    // The input filter limits characters as they are typed, but commitStageSequence
    // still validates the full permutation before the processor changes anything.
    sequenceEditor.setInputFilter (&sequenceInputFilter, false);
    sequenceEditor.setName ("tcSequenceEditor");
    sequenceEditor.setInputRestrictions (6);
    sequenceEditor.setText ("LEPSCF", juce::dontSendNotification);
    sequenceEditor.setJustification (juce::Justification::centred);
    sequenceEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff252729));
    sequenceEditor.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff51555a));
    sequenceEditor.setColour (juce::TextEditor::textColourId, juce::Colour (0xfff2f2f2));
    sequenceEditor.onReturnKey = [this] { commitStageSequence(); };
    sequenceEditor.onFocusLost = [this] { commitStageSequence(); };
    addAndMakeVisible (sequenceEditor);
    resetSequenceButton.setName ("resetSequence");
    resetSequenceButton.onClick = [this]
    {
        // Reset is one complete-order update, not six intermediate host changes.
        pluginProcessor.setTransferCurveStageOrder (defaultTransferCurveStageOrder);
        sequenceEditor.setText ("LEPSCF", juce::dontSendNotification);
    };
    addAndMakeVisible (resetSequenceButton);
    randomizeSequenceButton.onClick = [this] { randomizeStageSequence(); };
    randomizeSequenceButton.setName ("randomizeSequence");
    addAndMakeVisible (randomizeSequenceButton);
    // --- Refresh display-only state on JUCE's message thread. ---
    // Timer callbacks are safe places to touch Components. The audio callback
    // only publishes atomics/snapshots and never invokes these visual updates.
    graphDisplay.onTimerTick = [this]
    {
        const auto prepared = pluginProcessor.getPreparedTransferCurve();
        // Active buttons and the order field also reflect changes made by the
        // host or preset loader, not just actions originating in this editor.
        const auto activeStages = pluginProcessor.getActiveStages();
        for (size_t i = 0; i < activeStages.size(); ++i)
            if (activeStageToggles[i].getToggleState() != activeStages[i])
                activeStageToggles[i].setToggleState (activeStages[i], juce::dontSendNotification);
        if (! sequenceEditor.hasKeyboardFocus (true))
            sequenceEditor.setText (pluginProcessor.getTransferCurveStageOrder().size() == 6
                ? formatTransferCurveStageOrder (pluginProcessor.getTransferCurveStageOrder())
                : "LEPSCF", juce::dontSendNotification);
        const auto pluginOn = pluginProcessor.parameters.getRawParameterValue ("pluginOn")
            ->load (std::memory_order_relaxed) >= 0.5f;
        if (pluginOnToggle.getToggleState() != pluginOn)
            pluginOnToggle.setToggleState (pluginOn, juce::dontSendNotification);
        dspLoadLabel.setText (prepared.normalizationDiagnostic
            ? "TC normalization fallback"
            : "DSP Load: " + juce::String (pluginProcessor.getDspLoad(), 1) + "%",
            juce::dontSendNotification);
    };
    // --- Define shared reset/random operations for section buttons. ---
    // Random values are selected in native units, then sent through Slider so
    // attachments notify the host exactly as they do for a manual drag.
    auto* random = &juce::Random::getSystemRandom();
    const auto randomizeSlider = [random] (juce::Slider& slider, float minimum,
                                             float maximum, float step)
    {
        if (step <= 0.0f)
        {
            slider.setValue (slider.getNormalisableRange().convertFrom0to1 (random->nextDouble()),
                             juce::sendNotificationSync);
            return;
        }
        const auto count = juce::roundToInt ((maximum - minimum) / step);
        const auto selectedStep = random->nextInt (count + 1);
        slider.setValue (minimum + selectedStep * step, juce::sendNotificationSync);
    };
    const auto randomizeLinearSection = [this, randomizeSlider, random]
    {
        // First choose the four exposed values; then choose the hidden curve
        // shape used only when Linear is in random mode.
        for (size_t i = 0; i < linearSliders.size(); ++i)
            randomizeSlider (linearSliders[i], linearParameterMinimums[i],
                             linearParameterMaximums[i], linearParameterSteps[i]);
        std::array<float, 7> fractions {};
        for (auto& fraction : fractions)
            fraction = 2.0f * random->nextFloat() - 1.0f;
        // Mode and fractions are custom state alongside the four APVTS controls.
        // Publish them before ending the batch so the worker sees one coherent shape.
        pluginProcessor.setLinearCurveMode (LinearCurveMode::random);
        pluginProcessor.setLinearRandomFractions (fractions);
    };
    const auto randomizeCurveRange = [this, randomizeSlider] (size_t first, size_t count)
    {
        for (size_t i = first; i < first + count; ++i)
            randomizeSlider (sliders[i], parameterMinimums[i],
                             parameterMaximums[i], parameterSteps[i]);
    };

    const auto resetLinearSection = [this]
    {
        // Reset returns Linear to its deterministic two-segment interpretation
        // and clears the random fractions kept outside the APVTS parameter tree.
        for (size_t i = 0; i < linearSliders.size(); ++i)
            linearSliders[i].setValue (linearParameterDefaults[i], juce::sendNotificationSync);
        pluginProcessor.setLinearCurveMode (LinearCurveMode::twoSegment);
        pluginProcessor.resetLinearRandomFractions();
    };
    const auto resetCurveRange = [this] (size_t first, size_t count)
    {
        for (size_t i = first; i < first + count; ++i)
            sliders[i].setValue (parameterDefaults[i], juce::sendNotificationSync);
    };

    sectionRandomizeButtons[0].setName ("randomizeLinear");
    sectionRandomizeButtons[1].setName ("randomizeExponentialLog");
    sectionRandomizeButtons[2].setName ("randomizePolynomial");
    sectionRandomizeButtons[3].setName ("randomizeSinusoid");
    sectionRandomizeButtons[4].setName ("randomizeClipping");
    sectionRandomizeButtons[5].setName ("randomizeFilter");
    // --- Connect per-section actions. ---
    // A batch brackets multi-slider edits. The worker can then prepare one
    // coherent final curve rather than snapshots of partially randomized UI.
    sectionRandomizeButtons[0].onClick = [this, randomizeLinearSection]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeLinearSection();
        pluginProcessor.endRandomizationUpdate();
    };
    sectionRandomizeButtons[1].onClick = [this, randomizeCurveRange]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeCurveRange (10, 5);
        pluginProcessor.endRandomizationUpdate();
    };
    sectionRandomizeButtons[2].onClick = [this, randomizeCurveRange]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeCurveRange (0, 5);
        pluginProcessor.endRandomizationUpdate();
    };
    sectionRandomizeButtons[3].onClick = [this, randomizeCurveRange]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeCurveRange (5, 5);
        pluginProcessor.endRandomizationUpdate();
    };
    sectionRandomizeButtons[4].onClick = [this, randomizeCurveRange]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeCurveRange (15, 2);
        pluginProcessor.endRandomizationUpdate();
    };
    sectionRandomizeButtons[5].onClick = [this, randomizeCurveRange]
    {
        pluginProcessor.beginRandomizationUpdate();
        randomizeCurveRange (17, 2);
        pluginProcessor.endRandomizationUpdate();
    };
    for (auto& button : sectionRandomizeButtons)
        addAndMakeVisible (button);

    sectionResetButtons[0].setName ("resetLinear");
    sectionResetButtons[1].setName ("resetExponentialLog");
    sectionResetButtons[2].setName ("resetPolynomial");
    sectionResetButtons[3].setName ("resetSinusoid");
    sectionResetButtons[4].setName ("resetClipping");
    sectionResetButtons[5].setName ("resetFilter");
    sectionResetButtons[0].onClick = resetLinearSection;
    sectionResetButtons[1].onClick = [resetCurveRange] { resetCurveRange (10, 5); };
    sectionResetButtons[2].onClick = [resetCurveRange] { resetCurveRange (0, 5); };
    sectionResetButtons[3].onClick = [resetCurveRange] { resetCurveRange (5, 5); };
    sectionResetButtons[4].onClick = [resetCurveRange] { resetCurveRange (15, 2); };
    sectionResetButtons[5].onClick = [resetCurveRange] { resetCurveRange (17, 2); };
    for (auto& button : sectionResetButtons)
        addAndMakeVisible (button);
    // The six Active buttons use APVTS attachments too; their processor
    // parameter listener publishes the same booleans used by the DSP snapshot.
    constexpr std::array<const char*, 6> activeStageComponentNames
        { "activeStageLinear", "activeStageExponentialLog", "activeStagePolynomial",
          "activeStageSinusoid", "activeStageClipping", "activeStageFilter" };
    constexpr std::array<const char*, 6> activeStageParameterNames
        { "activeLinear", "activeExponentialLog", "activePolynomial", "activeSinusoid",
          "activeClipping", "activeFilter" };
    const auto activeStages = pluginProcessor.getActiveStages();
    for (size_t i = 0; i < activeStageToggles.size(); ++i)
    {
        auto& toggle = activeStageToggles[i];
        toggle.setButtonText ("Active");
        toggle.setName (activeStageComponentNames[i]);
        toggle.setToggleState (activeStages[i], juce::dontSendNotification);
        addAndMakeVisible (toggle);
        activeStageAttachments[i] = std::make_unique<
            juce::AudioProcessorValueTreeState::ButtonAttachment> (
                pluginProcessor.parameters, activeStageParameterNames[i], toggle);
    }

    // --- Connect global curve actions and graph display. ---
    // These buttons intentionally touch curve controls and Linear's custom
    // shape state only; Dry/Wet, Plugin On, and processing options are preserved.
    resetButton.setName ("resetAll");
    resetButton.onClick = [this]
    {
        for (size_t i = 0; i < sliders.size(); ++i)
            sliders[i].setValue (parameterDefaults[i], juce::sendNotificationSync);
        for (size_t i = 0; i < linearSliders.size(); ++i)
            linearSliders[i].setValue (linearParameterDefaults[i], juce::sendNotificationSync);
        pluginProcessor.setLinearCurveMode (LinearCurveMode::twoSegment);
        pluginProcessor.resetLinearRandomFractions();
    };
    randomizeButton.onClick = [this, randomizeSlider, randomizeLinearSection]
    {
        // Keep the batch open across all sliders and Linear's custom fractions.
        pluginProcessor.beginRandomizationUpdate (true);
        for (size_t i = 0; i < sliders.size(); ++i)
            randomizeSlider (sliders[i], parameterMinimums[i],
                             parameterMaximums[i], parameterSteps[i]);
        randomizeLinearSection();
        pluginProcessor.endRandomizationUpdate();
    };
    addAndMakeVisible (resetButton);
    randomizeButton.setName ("randomizeAll");
    addAndMakeVisible (randomizeButton);
    addAndMakeVisible (graphDisplay);

    // JUCE calls resized() after construction and whenever the host resizes the
    // editor. Bounds are therefore derived there rather than fixed here.
    setResizable (true, true);
    setResizeLimits (ui (1800), ui (1040), ui (2400), ui (1400));
    setSize (ui (2080), ui (1100));
}

PkDistAudioProcessorEditor::~PkDistAudioProcessorEditor()
{
    graphDisplay.onTimerTick = {};
    setLookAndFeel (nullptr);
}

// ======================================================================================================
// Preset dialogs run on the message thread. They validate/read or write XML away from processBlock(), then
// route accepted state through the processor's preset/state application methods.
// ======================================================================================================
void PkDistAudioProcessorEditor::showPresetDialog (bool saving)
{
    // The chooser is asynchronous: it can outlive this callback, so capture a
    // SafePointer and re-check it before accessing editor-owned processor state.
    auto startFolder = getPresetDialogFolder();
    if (! startFolder.isDirectory())
        startFolder = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
            .getChildFile ("Desktop");
    const auto initialFile = startFolder.getChildFile (saving ? "Untitled.pkdist" : "");
    presetFileChooser = std::make_unique<juce::FileChooser> (
        saving ? "Save pkDist Preset" : "Load pkDist Preset", initialFile, "*.pkdist");
    juce::Component::SafePointer<PkDistAudioProcessorEditor> safeThis (this);
    const auto flags = saving
        ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
        : juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    presetFileChooser->launchAsync (flags, [safeThis, saving] (const juce::FileChooser& chooser)
    {
        // JUCE invokes this callback later, after the native chooser closes.
        // SafePointer becomes null if the editor was closed in the meantime.
        if (safeThis == nullptr) return;
        const auto selected = chooser.getResult();
        if (selected.getFullPathName().isEmpty())
        {
            safeThis->presetFileChooser.reset();
            return;
        }
        if (! selected.existsAsFile() && ! saving)
        {
            safeThis->presetFileChooser.reset();
            return;
        }
        auto target = selected;
        // Normalize the extension even if the user typed it with different case;
        // save output and the chooser's filter then agree on .pkdist.
        if (saving && target.getFileExtension() != ".pkdist")
        {
            if (target.getFileExtension().compareIgnoreCase (".pkdist") == 0)
                target = target.getSiblingFile (target.getFileNameWithoutExtension() + ".pkdist");
            else
                target = juce::File (target.getFullPathName() + ".pkdist");
        }

        // Only remember the selected folder after successful I/O; a canceled or
        // invalid operation must not silently change the next dialog's location.
        juce::String error;
        auto succeeded = false;
        if (saving)
        {
            // Serialize only after a path is accepted. replaceWithData avoids a
            // partially written preset if creating the target file fails.
            const auto preset = safeThis->pluginProcessor.createPresetXmlText();
            succeeded = target.replaceWithData (preset.toRawUTF8(),
                                                 static_cast<size_t> (preset.getNumBytesAsUTF8()));
            if (! succeeded)
                error = "The preset could not be written to:\n" + target.getFullPathName();
        }
        else
        {
            // Parsing/whole-file validation is delegated to the processor, which
            // applies state only after every value and deviation has passed.
            const auto contents = target.loadFileAsString();
            if (contents.isEmpty())
                error = "The selected preset file is empty or could not be read.";
            else
                succeeded = safeThis->pluginProcessor.loadPresetXmlText (contents, error);
        }

        if (succeeded)
        {
            rememberPresetDialogFolder (target.getParentDirectory());
            // This display metadata is part of the host patch state: record the
            // filename after either successful preset action so the next patch
            // save restores exactly the name visible in the editor.
            safeThis->pluginProcessor.setLastLoadedPresetName (
                target.getFileNameWithoutExtension());
        }
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                saving ? "Could not save preset" : "Could not load preset", error);
        safeThis->presetFileChooser.reset();
    });
}

void PkDistAudioProcessorEditor::setLoadedPresetName (const juce::String& name)
{
    const auto hasPresetName = name.isNotEmpty();
    loadedPresetNameLabel.setColour (juce::Label::textColourId,
        hasPresetName
            ? compansionValueLabels[0].findColour (juce::Label::textColourId)
            : juce::Colour (0xffb9bcc0));
    loadedPresetNameLabel.setText (hasPresetName ? name : "No preset loaded",
                                   juce::dontSendNotification);
}

// ======================================================================================================
// These small UI refresh helpers keep formatted values and conditional reversal controls aligned with the
// latest slider state; slider attachments deliver parameter changes to the editor.
// ======================================================================================================
void PkDistAudioProcessorEditor::updateAmountValue()
{
    amountValueLabel.setDisplayText (juce::String (amountSlider.getValue(), 2));
}

void PkDistAudioProcessorEditor::updateReversalControlState()
{
    // Reversal sliders have no effect when Single Curve is at zero. Keep labels
    // readable but dim their readouts and disable slider interaction together.
    const auto enabled = sliders[10].getValue() != 0.0;
    for (const auto index : { size_t { 11 }, size_t { 12 } })
    {
        sliders[index].setEnabled (enabled);
        parameterLabels[index].setEnabled (enabled);
        valueLabels[index].setEnabled (true);
        sliders[index].setAlpha (enabled ? 1.0f : 0.42f);
        parameterLabels[index].setAlpha (enabled ? 1.0f : 0.42f);
        valueLabels[index].setAlpha (enabled ? 1.0f : 0.21f);
    }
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

    header.removeFromRight (pluginOnToggleWidth() + ui (12));

    graphics.setColour (juce::Colour (0xfff2f2f2));
    graphics.setFont (juce::Font (juce::FontOptions (uiFont (24.0f))));
    graphics.drawText ("Transfer Curve Distortion", header,
                       juce::Justification::centredLeft);
}

// ======================================================================================================
// resized() is called by JUCE when the host changes editor bounds. It lays out the complete interface from
// the current editor rectangle; it does not change parameter values or DSP state.
// ======================================================================================================
void PkDistAudioProcessorEditor::resized()
{
    // --- Reserve the header and graph before allocating the control rows. ---
    // The graph gets a fixed share of the remaining height; all horizontal
    // measurements below respond to the width at which the host opened the UI.
    const auto gap = ui (16);
    const auto stageColumnGap = ui (12);
    auto area = getLocalBounds().reduced (ui (20));
    area.removeFromTop (ui (62 + 14));

    auto header = getLocalBounds().reduced (ui (28), ui (8)).removeFromTop (ui (62));
    auto headerControls = header.removeFromRight (pluginOnToggleWidth());
    const auto pluginToggleHeight = ui (34);
    const auto pluginToggleY = headerControls.getY()
        + (ui (62) - pluginToggleHeight) / 2;
    pluginOnToggle.setBounds (headerControls.withY (pluginToggleY)
        .withHeight (pluginToggleHeight));
    auto titleArea = getLocalBounds().reduced (ui (28), ui (8)).removeFromTop (ui (62));
    titleArea.removeFromLeft (ui (184) + ui (20));
    titleArea.removeFromRight (pluginOnToggleWidth() + ui (12));
    buildTimestampLabel.setBounds (titleArea.withY (
        pluginOnToggle.getBottom() + ui (6)).withHeight (ui (25)));

    // Reserve the header first, then divide the remaining editor height between
    // controls and graphs. The horizontal section geometry below uses measured
    // text widths so the layout fits both displayed and edited values.
    const auto graphHeight = juce::roundToInt (static_cast<float> (area.getHeight() - gap) * 0.40f);
    const auto controlsHeight = area.getHeight() - gap - graphHeight;
    auto controlsArea = area.removeFromTop (controlsHeight);
    area.removeFromTop (gap);
    graphDisplay.setBounds (area);

    amountPanelBounds = controlsArea.removeFromTop (ui (72));
    controlsArea.removeFromTop (gap);
    optionsPanelBounds = controlsArea.removeFromBottom (ui (156));
    controlsArea.removeFromBottom (gap);

    constexpr auto stageColumnsRightInset = 5;
    // Leave a deliberate inset from the panel bounds for the label glyphs;
    // JUCE's GroupComponent outline stroke and font rasterization consume part of it.
    constexpr auto sectionLeftInset = 6;
    constexpr auto sectionRightInset = 3;
    constexpr auto labelTrackGap = 0;
    constexpr auto trackValueGap = 2;
    constexpr int minimumComponentWidth = 116;
    std::array<int, 6> labelWidths {};
    std::array<int, 6> valueWidths {};
    const auto sectionForSlider = [] (size_t index)
    {
        if (index < 5) return size_t { 2 };
        if (index < 10) return size_t { 3 };
        if (index < 15) return size_t { 1 };
        if (index < 17) return size_t { 4 };
        return size_t { 5 };
    };
    // Measure rendered labels and widest possible values before allocating each
    // panel. This preserves edit-mode fit, including suffixes and minus signs.
    for (size_t i = 0; i < sliders.size(); ++i)
    {
        const auto section = sectionForSlider (i);
        // The longest label determines the left column for every row in that
        // stage group, so short labels do not make their tracks jump around.
        const auto labelWidth = static_cast<int> (std::ceil (
            juce::GlyphArrangement::getStringWidth (
                parameterLabels[i].getFont(), parameterLabels[i].getText()))) + 1;
        if (! (section == 1 && (i == 12 || i == 13)))
            labelWidths[section] = juce::jmax (labelWidths[section], labelWidth);

        auto widest = 0.0f;
        const auto measure = [&] (const juce::String& text)
        {
            widest = std::max (widest, juce::GlyphArrangement::getStringWidth (
                valueLabels[i].getFont(), text));
        };
        if (i == 14)
            measure ("100% Log");
        else if (i == 17)
        {
            measure ("20 Hz");
            measure ("20.0 kHz");
        }
        else if (i == 18)
        {
            measure ("6 dB/oct");
            measure ("48 dB/oct");
        }
        else
        {
            measure (juce::String (parameterMinimums[i], i == 7 || i == 18 ? 0 : 2));
            measure (juce::String (parameterMaximums[i], i == 7 || i == 18 ? 0 : 2));
        }
        measure (valueLabels[i].getText());
        constexpr auto editPadding = 6; // JUCE TextEditor uses 4 px left and 2 px right.
        const auto needed = static_cast<int> (std::ceil (widest)) + 1 + editPadding;
        // The extra pixel covers glyph rounding; TextEditor padding is included
        // because clicking a readout replaces the Label with an editor.
        valueWidths[section] = juce::jmax (valueWidths[section], needed);
    }
    const auto linearLabelWidthRequired = [&]
    {
        auto width = 0;
        for (const auto& label : linearLabels)
            width = juce::jmax (width, static_cast<int> (std::ceil (
                juce::GlyphArrangement::getStringWidth (label.getFont(), label.getText()))) + 1);
        return width;
    }();
    constexpr auto editableTextHorizontalPadding = 6; // 4 px left + 2 px right in TextEditor.
    const auto linearValueWidthRequired = static_cast<int> (std::ceil (
        juce::GlyphArrangement::getStringWidth (linearValueLabels[0].getFont(), "-1.000")))
        + 1 + editableTextHorizontalPadding;
    // Linear's displayed deviation is the widest signed three-decimal value;
    // reserve its own readout width while all stage tracks share one length.
    const auto& allocationLabelWidths = labelWidths;
    std::array<int, 5> minimumWidths {
        sectionLeftInset + sectionRightInset + linearLabelWidthRequired + linearValueWidthRequired
            - readoutTextInset + labelTrackGap + trackValueGap + minimumComponentWidth,
        sectionLeftInset + sectionRightInset + allocationLabelWidths[1] + valueWidths[1] - readoutTextInset
            + labelTrackGap + trackValueGap + minimumComponentWidth,
        sectionLeftInset + sectionRightInset + allocationLabelWidths[2] + valueWidths[2] - readoutTextInset
            + labelTrackGap + trackValueGap + minimumComponentWidth,
        sectionLeftInset + sectionRightInset + allocationLabelWidths[3] + valueWidths[3] - readoutTextInset
            + labelTrackGap + trackValueGap + minimumComponentWidth,
        sectionLeftInset + sectionRightInset + juce::jmax (allocationLabelWidths[4] + valueWidths[4],
                                       allocationLabelWidths[5] + valueWidths[5]) - readoutTextInset
            + labelTrackGap + trackValueGap + minimumComponentWidth
    };
    // --- Allocate stage columns from measured minimum requirements. ---
    // Share available stage width after satisfying each panel's label, readout,
    // and minimum track travel. The final column contains both Clipping and Filter.
    const auto requiredGroupWidth = std::accumulate (
        minimumWidths.begin(), minimumWidths.end(), 0);
    const auto minimumEditorWidth = getWidth()
        + juce::jmax (0, requiredGroupWidth + 4 * stageColumnGap + stageColumnsRightInset
                         - controlsArea.getWidth());
    if (getWidth() < minimumEditorWidth)
    {
        // A user can resize below the content's usable minimum. Grow only the
        // width and let JUCE call resized() again with the corrected bounds.
        setSize (minimumEditorWidth, getHeight());
        return;
    }
    const auto availableGroupWidth = controlsArea.getWidth() - 4 * stageColumnGap
        - stageColumnsRightInset;
    const auto extraWidth = availableGroupWidth - requiredGroupWidth;
    const auto evenExtraWidth = extraWidth / 5;
    const auto remainingExtraWidth = extraWidth % 5;
    // Distribute remainder pixels across columns so their total exactly matches
    // available width instead of leaving a rounding gap at the right edge.
    std::array<int, 5> stageColumnWidths {};
    for (size_t i = 0; i < stageColumnWidths.size(); ++i)
    {
        const auto remainderAdjustment = static_cast<int> (i)
            < std::abs (remainingExtraWidth)
                ? (remainingExtraWidth > 0 ? 1 : -1) : 0;
        stageColumnWidths[i] = minimumWidths[i] + evenExtraWidth + remainderAdjustment;
    }

    // Place five columns in their fixed order; Clipping and Filter share the
    // final column vertically so the six processing stages fit the editor width.
    groups[0].setBounds (controlsArea.removeFromLeft (stageColumnWidths[0]));
    controlsArea.removeFromLeft (stageColumnGap);
    groups[1].setBounds (controlsArea.removeFromLeft (stageColumnWidths[1]));
    controlsArea.removeFromLeft (stageColumnGap);
    groups[2].setBounds (controlsArea.removeFromLeft (stageColumnWidths[2]));
    controlsArea.removeFromLeft (stageColumnGap);
    groups[3].setBounds (controlsArea.removeFromLeft (stageColumnWidths[3]));
    controlsArea.removeFromLeft (stageColumnGap);
    auto rightColumn = controlsArea.removeFromLeft (stageColumnWidths[4]);
    jassert (controlsArea.getWidth() == stageColumnsRightInset);
    const auto stackedGap = ui (6);
    const auto stackedHeight = (rightColumn.getHeight() - stackedGap) / 2;
    groups[4].setBounds (rightColumn.removeFromTop (stackedHeight));
    rightColumn.removeFromTop (stackedGap);
    groups[5].setBounds (rightColumn);

    // --- Lay out the wide Dry/Wet row independently from the stage groups. ---
    auto amountArea = amountPanelBounds.reduced (ui (22), ui (13));
    amountLabel.setBounds (amountArea.removeFromLeft (ui (142)));
    amountValueLabel.setBounds (amountArea.removeFromRight (ui (72)));
    amountSlider.setBounds (amountArea.reduced (ui (4), ui (4)));

    std::array<int, 6> sectionLabelWidths {};
    std::array<int, 5> reversalLabelWidths {};
    std::array<int, 6> sectionValueWidths = valueWidths;
    sectionLabelWidths = labelWidths;
    reversalLabelWidths[1] = static_cast<int> (std::ceil (
        juce::GlyphArrangement::getStringWidth (parameterLabels[12].getFont(),
                                                parameterLabels[12].getText()))) + 1;
    reversalLabelWidths[1] = juce::jmax (reversalLabelWidths[1], static_cast<int> (std::ceil (
        juce::GlyphArrangement::getStringWidth (parameterLabels[13].getFont(),
                                                parameterLabels[13].getText()))) + 1);

    // --- Find the shared visible track length and place Linear rows. ---
    // Linear uses its own track/readout widths, but shares the common visible
    // track length chosen to fit every ordinary stage row.
    auto linearRows = groups[0].getBounds().withTrimmedLeft (sectionLeftInset)
                                           .withTrimmedRight (sectionRightInset);
    linearRows.removeFromTop (ui (30));
    linearRows.removeFromBottom (ui (38));
    const auto linearRowHeight = linearRows.getHeight() / static_cast<int> (linearSliders.size());
    const auto linearLabelWidth = linearLabelWidthRequired;
    const auto linearValueWidth = linearValueWidthRequired;
    auto commonStageTrackWidth = linearRows.getWidth() - linearLabelWidth
        - (linearValueWidth - readoutTextInset) - labelTrackGap - trackValueGap;
    for (size_t section = 1; section < groups.size(); ++section)
    {
        // The narrowest feasible ordinary row sets the common length; this
        // keeps sliders visually aligned across columns with different labels.
        const auto rowWidth = groups[section].getWidth()
            - sectionLeftInset - sectionRightInset;
        commonStageTrackWidth = juce::jmin (commonStageTrackWidth,
            rowWidth - allocationLabelWidths[section] - sectionValueWidths[section]
                + readoutTextInset
                - labelTrackGap - trackValueGap);
    }
    jassert (commonStageTrackWidth >= minimumComponentWidth);
    for (size_t i = 0; i < linearSliders.size(); ++i)
    {
        // Linear's readout starts after the shared track plus one measured gap.
        auto row = linearRows.withY (linearRows.getY() + static_cast<int> (i) * linearRowHeight)
                             .withHeight (linearRowHeight);
        const auto controlX = row.getX();
        const auto sliderX = controlX + linearLabelWidth + labelTrackGap;
        const auto valueX = sliderX + commonStageTrackWidth + trackValueGap;
        linearLabels[i].setBounds (controlX, row.getY(), linearLabelWidth, row.getHeight());
        linearValueLabels[i].setBounds (valueX, row.getY(), linearValueWidth, row.getHeight());
        const auto verticalInset = juce::jmax (ui (2), row.getHeight() / 4);
        linearSliders[i].setBounds (sliderX, row.getY() + verticalInset, commonStageTrackWidth,
                                    juce::jmax (0, row.getHeight() - 2 * verticalInset));
    }

    // --- Position the 19 curve rows from each panel's measured columns. ---
    // Position each stage row from its panel's measured maximum label/readout.
    // Reversal rows keep their extra indent and shorten only their tracks.
    for (size_t i = 0; i < sliders.size(); ++i)
    {
        const auto groupIndex = sectionForSlider (i);
        const auto firstIndex = groupIndex == 2 ? 0 : (groupIndex == 3 ? 5
            : (groupIndex == 1 ? 10 : (groupIndex == 4 ? 15 : 17)));
        const auto itemCount = groupIndex == 2 || groupIndex == 1 || groupIndex == 3 ? 5 : 2;
        auto rows = groups[groupIndex].getBounds().withTrimmedLeft (sectionLeftInset)
                                                  .withTrimmedRight (sectionRightInset);
        rows.removeFromTop (ui (28));
        rows.removeFromBottom (ui (38));
        const auto rowHeight = rows.getHeight() / itemCount;
        auto rowY = rows.getY() + static_cast<int> (i - static_cast<size_t> (firstIndex)) * rowHeight;
        auto actualRowHeight = rowHeight;
        auto row = rows.withY (rowY).withHeight (actualRowHeight);

        const auto isReversal = groupIndex == 1 && (i == 12 || i == 13);
        // Reversal labels retain their intentional indentation. Their shorter
        // tracks end at the same x coordinate as the other E/L tracks.
        const auto labelIndent = isReversal ? ui (22) : 0;
        const auto labelWidth = isReversal
            ? reversalLabelWidths[groupIndex] : sectionLabelWidths[groupIndex];
        const auto valueWidth = sectionValueWidths[groupIndex];
        const auto labelX = row.getX() + labelIndent;
        const auto normalSliderX = row.getX() + sectionLabelWidths[groupIndex] + labelTrackGap;
        const auto valueX = normalSliderX + commonStageTrackWidth + trackValueGap;
        const auto reversalTrackIndent = ui (12);
        const auto sliderX = isReversal
            ? juce::jmax (labelX + labelWidth + labelTrackGap,
                          normalSliderX + reversalTrackIndent)
            : normalSliderX;
        const auto sliderWidth = isReversal
            ? juce::jmax (0, normalSliderX + commonStageTrackWidth - sliderX)
            : commonStageTrackWidth;
        parameterLabels[i].setBounds (labelX, row.getY(), labelWidth, row.getHeight());
        valueLabels[i].setBounds (valueX, row.getY(), valueWidth, row.getHeight());
        const auto verticalInset = groupIndex == 1
            ? juce::jmax (ui (2), actualRowHeight / 5)
            : juce::jmax (ui (2), actualRowHeight / 4);
        sliders[i].setBounds (sliderX, row.getY() + verticalInset, sliderWidth,
                              juce::jmax (0, row.getHeight() - 2 * verticalInset));
    }

    // --- Lay out utility toggles, section actions, and the lower panel groups. ---
    auto optionsArea = optionsPanelBounds.reduced (ui (16), ui (14));
    const auto switchWidth = juce::roundToInt (std::max (32.0f, ui (48.0f)));
    constexpr auto labelSwitchGap = 12;
    const juce::Font toggleFont (juce::FontOptions (uiFont (20.0f)));
    const auto toggleWidth = [&] (const juce::ToggleButton& toggle)
    {
        // Reserve text, label-to-switch gap, drawn switch width, and component
        // inset so toggle labels never collide with the custom switch graphic.
        return juce::roundToInt (
            juce::GlyphArrangement::getStringWidth (toggleFont, toggle.getButtonText())
            + labelSwitchGap + switchWidth + ui (4.0f));
    };
    const auto firstColumnWidth = juce::jmax (toggleWidth (normalizeTCToggle),
        juce::jmax (toggleWidth (rmsToggle), toggleWidth (oversamplingToggle)));
    const auto secondColumnWidth = juce::jmax (
        toggleWidth (normalizeEveryStageToggle),
        juce::jmax (toggleWidth (dcToggle), juce::roundToInt (
            juce::GlyphArrangement::getStringWidth (toggleFont, "DSP Load: 100.0%")) + ui (4)));
    const auto optionsColumnGap = ui (24);
    // The two-column toggle area ends before the flexible Stage Order group.
    const auto toggleY = optionsArea.getY();
    const auto secondColumnX = optionsArea.getX() + firstColumnWidth + optionsColumnGap;
    oversamplingToggle.setBounds (optionsArea.getX(), toggleY, firstColumnWidth, ui (38));
    dspLoadLabel.setBounds (secondColumnX, toggleY, secondColumnWidth, ui (38));
    const auto secondRowY = toggleY + ui (40);
    normalizeTCToggle.setBounds (optionsArea.getX(), secondRowY, firstColumnWidth, ui (38));
    normalizeEveryStageToggle.setBounds (secondColumnX, secondRowY, secondColumnWidth, ui (38));
    const auto thirdRowY = toggleY + 2 * ui (40);
    rmsToggle.setBounds (optionsArea.getX(), thirdRowY, firstColumnWidth, ui (38));
    dcToggle.setBounds (secondColumnX, thirdRowY, secondColumnWidth, ui (38));

    // --- Anchor Reset/Rand and Active controls to each stage panel footer. ---
    // Anchor section actions to the bottom of each stage panel; stage-active
    // toggles share that row but remain separate host parameters.
    const auto sectionButtonWidth = ui (70);
    const auto sectionButtonHeight = ui (30);
    const auto sectionButtonGap = ui (4);
    const auto sectionButtonInset = ui (5);
    const auto activeStageWidth = ui (130);
    for (size_t i = 0; i < sectionRandomizeButtons.size(); ++i)
    {
        const auto group = groups[i].getBounds();
        const auto rowY = group.getBottom() - sectionButtonInset - sectionButtonHeight;
        const auto randomizeX = group.getRight() - sectionButtonInset - sectionButtonWidth;
        sectionResetButtons[i].setBounds (
            randomizeX - sectionButtonGap - sectionButtonWidth, rowY,
            sectionButtonWidth, sectionButtonHeight);
        sectionRandomizeButtons[i].setBounds (
            randomizeX, rowY, sectionButtonWidth, sectionButtonHeight);
        activeStageToggles[i].setBounds (
            group.getX() + ui (10),
            rowY, activeStageWidth, sectionButtonHeight);
    }

    // --- Compute four lower-panel groups from their required widths. ---
    // The bottom panel is laid out as four groups. Remaining horizontal room is
    // divided into flexible gaps after reserving each group's required width.
    const auto globalButtonWidth = ui (210);
    const auto globalButtonHeight = sectionButtonHeight;
    const auto globalButtonGap = ui (6);
    const auto globalButtonsWidth = 2 * globalButtonWidth + globalButtonGap;
    const auto sequenceLabelWidth = ui (110);
    const auto sequenceEditorWidth = ui (84);
    const auto resetOrderWidth = ui (100);
    const auto randomOrderWidth = ui (100);
    const auto sequenceGap = ui (5);
    const auto sequenceControlsWidth = sequenceLabelWidth + sequenceEditorWidth
        + resetOrderWidth + randomOrderWidth + 3 * sequenceGap;
    const auto stageOrderGroupWidth = juce::jmax (sequenceControlsWidth, globalButtonsWidth);
    const auto optionsGroupWidth = secondColumnX + secondColumnWidth - optionsArea.getX();
    const auto compansionClusterWidth = ui (440);
    const auto presetButtonGap = ui (10);
    const juce::Font presetButtonFont (juce::FontOptions (uiFont (19.0f)));
    const auto presetButtonTextWidth = juce::roundToInt (std::max (
        juce::GlyphArrangement::getStringWidth (presetButtonFont, "Save Preset"),
        juce::GlyphArrangement::getStringWidth (presetButtonFont, "Load Preset")));
    const auto presetButtonWidth = presetButtonTextWidth + ui (24);
    const auto presetPairWidth = 2 * presetButtonWidth + presetButtonGap;
    const auto presetLayoutWidth = presetPairWidth;
    const auto panelRightInset = ui (50);
    const auto freeWidth = optionsArea.getWidth() - panelRightInset - optionsGroupWidth
        - stageOrderGroupWidth - compansionClusterWidth - presetLayoutWidth;
    const auto groupGap = freeWidth / 3;
    const auto optionsToStageGap = groupGap * 7 / 10;
    const auto stageToLevelGap = groupGap * 8 / 10;
    const auto stageOrderX = optionsArea.getX() + optionsGroupWidth + optionsToStageGap;
    const auto compansionClusterX = stageOrderX + stageOrderGroupWidth + stageToLevelGap;
    const auto globalButtonsX = stageOrderX + (stageOrderGroupWidth - globalButtonsWidth) / 2;
    const auto globalButtonsY = toggleY + 5;
    const auto compansionLabelWidth = ui (180);
    const auto compansionValueWidth = ui (82);
    const auto compansionColumnGap = ui (6);
    // Fixed group widths preserve current control sizes; only the gaps absorb
    // the remaining editor width.
    compansionHeading.setBounds (compansionClusterX, optionsArea.getY() + ui (1),
                                 compansionClusterWidth, ui (20));
    for (size_t i = 0; i < compansionSliders.size(); ++i)
    {
        // Split each row into label, gap, right-aligned value, gap, and the
        // remaining slider track so the readout column stays aligned.
        auto row = juce::Rectangle<int> (
            compansionClusterX, optionsArea.getY() + ui (28) + static_cast<int> (i) * ui (28),
            compansionClusterWidth, ui (25));
        compansionLabels[i].setBounds (row.removeFromLeft (compansionLabelWidth));
        row.removeFromLeft (compansionColumnGap);
        compansionValueLabels[i].setBounds (row.removeFromRight (compansionValueWidth));
        row.removeFromRight (compansionColumnGap);
        compansionSliders[i].setBounds (row.reduced (0, ui (4)));
    }
    // --- Place Stage Order and preset actions in their reserved spaces. ---
    // Align Stage Order to the lower options row, and center preset buttons in
    // the unused span to the right of Level Independence readouts.
    const auto bottomOptionsCentreY = (rmsToggle.getBounds().getCentreY()
        + dcToggle.getBounds().getCentreY()
        + compansionSliders[2].getBounds().getCentreY()
        + compansionSliders[2].getBounds().getCentreY()) / 4;
    const auto sequenceY = bottomOptionsCentreY - sectionButtonHeight / 2;
    const auto presetSpaceLeft = compansionValueLabels[0].getRight();
    const auto presetSpaceRight = optionsPanelBounds.getRight() - ui (2);
    const auto presetButtonsX = presetSpaceLeft
        + (presetSpaceRight - presetSpaceLeft - presetPairWidth) / 2;
    const auto presetButtonHeight = sectionButtonHeight;
    const auto presetRowCentreY = (compansionLabels[0].getBounds().getCentreY()
        + compansionLabels[1].getBounds().getCentreY()) / 2;
    saveButton.setBounds (presetButtonsX,
        presetRowCentreY - presetButtonHeight / 2,
        presetButtonWidth, presetButtonHeight);
    loadButton.setBounds (presetButtonsX + presetButtonWidth + presetButtonGap,
        saveButton.getY(),
        presetButtonWidth, presetButtonHeight);
    loadedPresetNameLabel.setBounds (
        saveButton.getX(), compansionLabels[2].getY(), presetPairWidth,
        compansionLabels[2].getHeight());

    // Global reset/randomize sit above the Stage Order row; the order field and
    // its two actions stay grouped on one lower row.
    resetButton.setBounds (globalButtonsX, globalButtonsY,
                           globalButtonWidth, globalButtonHeight);
    randomizeButton.setBounds (globalButtonsX + globalButtonWidth + globalButtonGap,
                               globalButtonsY, globalButtonWidth, globalButtonHeight);
    auto sequenceX = stageOrderX
        + (stageOrderGroupWidth - sequenceControlsWidth + 1) / 2;
    const auto pairShift = ui (5);
    sequenceLabel.setBounds (sequenceX + pairShift, sequenceY,
                             sequenceLabelWidth, sectionButtonHeight);
    sequenceEditor.setBounds (sequenceX + sequenceLabelWidth + sequenceGap - pairShift,
                              sequenceY, sequenceEditorWidth, sectionButtonHeight);
    sequenceX += sequenceLabelWidth + sequenceGap + sequenceEditorWidth + sequenceGap;
    resetSequenceButton.setBounds (sequenceX, sequenceY, resetOrderWidth, sectionButtonHeight);
    sequenceX += resetOrderWidth + sequenceGap;
    randomizeSequenceButton.setBounds (sequenceX, sequenceY, randomOrderWidth,
                                       sectionButtonHeight);
}

// ======================================================================================================
// Stage-order actions create one complete permutation and send it through the processor's shared update
// path, so the host parameter, text field, and DSP never observe a partial order.
// ======================================================================================================
void PkDistAudioProcessorEditor::commitStageSequence()
{
    auto order = defaultTransferCurveStageOrder;
    const auto text = sequenceEditor.getText().toStdString();
    if (parseTransferCurveStageOrder (text, order))
        pluginProcessor.setTransferCurveStageOrder (order);
    sequenceEditor.setText (
        formatTransferCurveStageOrder (pluginProcessor.getTransferCurveStageOrder()),
        juce::dontSendNotification);
}

void PkDistAudioProcessorEditor::randomizeStageSequence()
{
    auto order = defaultTransferCurveStageOrder;
    auto& random = juce::Random::getSystemRandom();
    for (int i = static_cast<int> (order.size()) - 1; i > 0; --i)
        std::swap (order[static_cast<size_t> (i)],
                   order[static_cast<size_t> (random.nextInt (i + 1))]);
    pluginProcessor.setTransferCurveStageOrder (order);
    sequenceEditor.setText (formatTransferCurveStageOrder (order), juce::dontSendNotification);
}
