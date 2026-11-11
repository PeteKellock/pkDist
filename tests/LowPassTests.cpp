#include "../PkDistDspKernel.h"

#include <cmath>
#include <iostream>
#include <initializer_list>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;
constexpr int warmupSamples = 8192;
constexpr int measuredSamples = 8192;

double measureRms (int slope, double frequency, bool oversampling)
{
    TransferCurveParameters curve;
    curve.activeStages.fill (false);
    curve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
    parseTransferCurveStageOrder ("FLEPSC", curve.stageOrder);
    curve.filterCutoffHz = 1000.0;
    curve.filterSlopeDbPerOctave = slope;

    auto prepared = prepareTransferCurve (curve, 1);
    PkDistDspTargets targets;
    targets.curve = curve;
    targets.preparedCurve = prepared;
    targets.amount = 1.0f;
    targets.normalizationGain = 1.0f;
    targets.oversamplingEnabled = oversampling;

    PkDistDspKernel kernel;
    kernel.prepare (sampleRate, blockSize, 1, targets);
    juce::AudioBuffer<float> buffer (1, blockSize);
    double energy = 0.0;
    auto phase = 0;
    const auto totalSamples = warmupSamples + measuredSamples;
    for (auto offset = 0; offset < totalSamples; offset += blockSize)
    {
        for (auto i = 0; i < blockSize; ++i, ++phase)
        {
            const auto input = static_cast<float> (std::sin (
                2.0 * transferCurvePi * frequency * phase / sampleRate));
            buffer.setSample (0, i, input);
        }
        kernel.process (buffer, 1, targets);
        if (offset + blockSize > warmupSamples)
        {
            const auto first = juce::jmax (0, warmupSamples - offset);
            for (auto i = first; i < blockSize; ++i)
            {
                const auto sample = static_cast<double> (buffer.getSample (0, i));
                energy += sample * sample;
            }
        }
    }
    return std::sqrt (energy / measuredSamples);
}

bool near (double actual, double expected, double tolerance)
{
    return std::abs (actual - expected) <= tolerance;
}

bool activationIsSmooth()
{
    constexpr int smallBlock = 64;
    TransferCurveParameters curve;
    curve.filterCutoffHz = 1000.0;
    curve.filterSlopeDbPerOctave = 48;
    curve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = false;
    auto prepared = prepareTransferCurve (curve, 1);
    PkDistDspTargets targets;
    targets.curve = curve;
    targets.preparedCurve = prepared;
    targets.amount = 1.0f;

    PkDistDspKernel kernel;
    kernel.prepare (sampleRate, smallBlock, 1, targets);
    auto inputIndex = 0;
    const auto fillSine = [&] (juce::AudioBuffer<float>& buffer)
    {
        for (auto i = 0; i < buffer.getNumSamples(); ++i, ++inputIndex)
            buffer.setSample (0, i, static_cast<float> (0.5 * std::sin (
                2.0 * transferCurvePi * 2000.0 * inputIndex / sampleRate)));
    };
    for (auto block = 0; block < 20; ++block)
    {
        juce::AudioBuffer<float> buffer (1, smallBlock);
        fillSine (buffer);
        kernel.process (buffer, 1, targets);
    }

    curve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
    targets.curve = curve;
    targets.preparedCurve = prepareTransferCurve (curve, 2);
    auto previous = 0.0f;
    auto maximumStep = 0.0f;
    for (auto block = 0; block < 20; ++block)
    {
        juce::AudioBuffer<float> buffer (1, smallBlock);
        fillSine (buffer);
        kernel.process (buffer, 1, targets);
        for (auto i = 0; i < smallBlock; ++i)
        {
            const auto value = buffer.getSample (0, i);
            if (! std::isfinite (value))
                return false;
            if (block != 0 || i != 0)
                maximumStep = std::max (maximumStep, std::abs (value - previous));
            previous = value;
        }
    }
    return maximumStep < 0.5f;
}

bool rmsReferenceIncludesFilter()
{
    auto bypass = TransferCurveParameters {};
    bypass.filterCutoffHz = 1000.0;
    bypass.filterSlopeDbPerOctave = 48;
    const auto activePrepared = [&]
    {
        auto active = bypass;
        active.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
        return prepareTransferCurve (active, 2);
    }();
    const auto bypassPrepared = prepareTransferCurve (bypass, 1);
    CompansionParameters compansion;
    compansion.attackMilliseconds = 1.0;
    compansion.releaseMilliseconds = 1.0;
    const auto bypassGain = calculateCompleteWetRmsGain (
        bypassPrepared, compansion, sampleRate, false, 0.0f);
    const auto activeGain = calculateCompleteWetRmsGain (
        activePrepared, compansion, sampleRate, false, 0.0f);
    return std::isfinite (activeGain) && activeGain > bypassGain + 0.01;
}
}

int main()
{
    const juce::Font valueFont (juce::FontOptions (10.8f));
    const juce::Font labelFont (juce::FontOptions (12.0f));
    const auto widest = [] (const juce::Font& font,
                            std::initializer_list<const char*> strings)
    {
        auto width = 0.0f;
        for (const auto* text : strings)
            width = std::max (width, juce::GlyphArrangement::getStringWidth (font, text));
        return static_cast<int> (std::ceil (width));
    };
    constexpr auto editPadding = 4;
    constexpr auto roundingAllowance = 1;
    const auto filterValueWidth = widest (valueFont,
        { "20 Hz", "20.0 kHz", "6 dB/oct", "48 dB/oct" })
        + editPadding + roundingAllowance;
    const auto filterLabelWidth = widest (labelFont, { "Cutoff", "Slope" }) + 1;
    const auto clippingValueWidth = widest (valueFont, { "0.00", "1.00" })
        + editPadding + roundingAllowance;
    const auto clippingLabelWidth = widest (labelFont, { "Clip Threshold" }) + 1;
    constexpr auto insetTotal = 8;
    constexpr auto twoGaps = 2;
    constexpr auto sliderComponentWidth = 128;
    const auto filterColumnWidth = insetTotal + filterLabelWidth + twoGaps
                                 + sliderComponentWidth + filterValueWidth;
    const auto clippingColumnWidth = insetTotal + clippingLabelWidth + twoGaps
                                   + sliderComponentWidth + clippingValueWidth;
    const auto sharedColumnWidth = juce::jmax (filterColumnWidth, clippingColumnWidth);
    const auto editorWidth = 1282 + juce::jmax (0, sharedColumnWidth - 238);
    if (sliderComponentWidth - 10.2 < 117.72 || sharedColumnWidth < filterColumnWidth
        || sharedColumnWidth < clippingColumnWidth)
        return 4;
    std::cout << "JUCE font widths: Cutoff/Slope readout box " << filterValueWidth
              << " px; Filter column " << filterColumnWidth
              << " px; Clipping column " << clippingColumnWidth
              << " px; shared right column " << sharedColumnWidth
              << " px; minimum editor width " << editorWidth << " px; "
              << "common thumb travel " << sliderComponentWidth - 10.2 << " px"
              << std::endl;

    for (const auto oversampling : { false, true })
    {
        for (auto slope = 6; slope <= 48; slope += 6)
        {
            const auto cutoffRms = measureRms (slope, 1000.0, oversampling);
            const auto cutoffDb = 20.0 * std::log10 (cutoffRms * std::sqrt (2.0));
            if (! near (cutoffDb, -3.0103, 0.12))
            {
                std::cerr << "Cutoff was not -3 dB for slope " << slope
                          << " dB/oct (oversampling=" << oversampling << "): "
                          << cutoffDb << " dB\n";
                return 1;
            }

            const auto atFourCutoffs = measureRms (slope, 2000.0, oversampling);
            const auto atEightCutoffs = measureRms (slope, 4000.0, oversampling);
            const auto octaveDrop = 20.0 * std::log10 (atEightCutoffs / atFourCutoffs);
            if (! near (octaveDrop, -static_cast<double> (slope), 2.5))
            {
                std::cerr << "Roll-off did not match slope " << slope
                          << " dB/oct (oversampling=" << oversampling << "): "
                          << octaveDrop << " dB/oct\n";
                return 2;
            }
        }
    }

    auto oldOrder = defaultTransferCurveStageOrder;
    if (! parseLegacyTransferCurveStageOrder ("c-sPeL", oldOrder)
        || formatTransferCurveStageOrder (oldOrder) != "CSPELF"
        || ! isValidTransferCurveStageOrder (defaultTransferCurveStageOrder)
        || formatTransferCurveStageOrder (defaultTransferCurveStageOrder) != "LEPSCF")
        return 3;
    if (defaultTransferCurveStageOrder.size() != 6
        || TransferCurveParameters {}.activeStages[
            static_cast<size_t> (TransferCurveStage::filterLowPass)])
        return 5;

    if (! activationIsSmooth() || ! rmsReferenceIncludesFilter())
        return 6;

    std::cout << "Butterworth response, transition, RMS-reference, and legacy-order checks passed.\n";
    return 0;
}
