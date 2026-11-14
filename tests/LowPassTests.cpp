#include "../PkDistDspKernel.h"

#include <cmath>
#include <iostream>
#include <initializer_list>

// ======================================================================================================
// Measures the low-pass stage's response and activation transitions through PkDistDspKernel at audio rate.
// This isolates filter behavior from the editor and host while retaining the production DSP path.
// ======================================================================================================

namespace
{
    // ======================================================================================================
    // Signal generation and RMS/transition helpers support the cutoff, slope, and click checks in main().
    // ======================================================================================================
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;
    constexpr int warmupSamples = 8192;
    constexpr int measuredSamples = 8192;

    double measureRms (int slope, double frequency, bool oversampling)
    {
        // Enable only Filter and place it first so the measured sine response is
        // the filter itself. Warm-up is discarded before accumulating energy.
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

    double measureWetMinusDryDb (const PreparedTransferCurve& prepared, double gain,
                                 double frequency, bool squareWave)
    {
        // Render a sine or square tone after warm-up, then compare centered
        // wet/dry RMS so any reported dB change is due to filtering/gain.
        constexpr auto inputAmplitude = 0.1;
        constexpr auto warmup = 8192;
        constexpr auto capture = 48000;
        PkDistDspTargets targets;
        targets.curve = prepared.parameters;
        targets.preparedCurve = prepared;
        targets.amount = 1.0f;
        targets.normalizationGain = static_cast<float> (gain);

        PkDistDspKernel kernel;
        kernel.prepare (sampleRate, blockSize, 1, targets);
        juce::AudioBuffer<float> buffer (1, blockSize);
        auto drySum = 0.0;
        auto wetSum = 0.0;
        auto drySquares = 0.0;
        auto wetSquares = 0.0;
        auto inputIndex = int64_t { 0 };
        for (auto offset = 0; offset < warmup + capture; offset += blockSize)
        {
            for (auto sample = 0; sample < blockSize; ++sample, ++inputIndex)
            {
                const auto phase = 2.0 * transferCurvePi * frequency
                                 * static_cast<double> (inputIndex) / sampleRate;
                const auto input = squareWave
                    ? (std::sin (phase) >= 0.0 ? inputAmplitude : -inputAmplitude)
                    : inputAmplitude * std::sin (phase);
                buffer.setSample (0, sample, static_cast<float> (input));
            }
            kernel.process (buffer, 1, targets);
            if (offset >= warmup)
            {
                for (auto sample = 0; sample < blockSize; ++sample)
                {
                    const auto inputIndexInCapture = offset + sample - warmup;
                    const auto phase = 2.0 * transferCurvePi * frequency
                                     * static_cast<double> (inputIndexInCapture) / sampleRate;
                    const auto dry = squareWave
                        ? (std::sin (phase) >= 0.0 ? inputAmplitude : -inputAmplitude)
                        : inputAmplitude * std::sin (phase);
                    const auto wet = static_cast<double> (buffer.getSample (0, sample));
                    drySum += dry;
                    wetSum += wet;
                    drySquares += dry * dry;
                    wetSquares += wet * wet;
                }
            }
        }
        const auto sampleCount = static_cast<double> (capture);
        const auto dryRms = std::sqrt (std::max (0.0, drySquares - drySum * drySum / sampleCount)
                                       / sampleCount);
        const auto wetRms = std::sqrt (std::max (0.0, wetSquares - wetSum * wetSum / sampleCount)
                                       / sampleCount);
        return 20.0 * std::log10 (wetRms / dryRms);
    }

    bool near (double actual, double expected, double tolerance)
    {
        return std::abs (actual - expected) <= tolerance;
    }

    bool activationIsSmooth()
    {
        // Toggle the filter while processing a steady tone and inspect the
        // output boundary for a discontinuity caused by changing filter state.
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

    bool pendingFilterOnlyUpdateAppliesNewestCutoff()
    {
        constexpr int localBlockSize = 64;
        auto curve = TransferCurveParameters {};
        curve.activeStages.fill (false);
        curve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
        curve.filterCutoffHz = 20000.0;
        curve.filterSlopeDbPerOctave = 48;
        auto prepared = prepareTransferCurve (curve, 1);

        PkDistDspTargets targets;
        targets.curve = curve;
        targets.preparedCurve = prepared;
        targets.amount = 1.0f;
        PkDistDspKernel kernel;
        kernel.prepare (sampleRate, localBlockSize, 1, targets);

        auto phase = 0.0;
        const auto processBlock = [&] (double cutoff)
        {
            curve.filterCutoffHz = cutoff;
            targets.curve = curve;
            targets.preparedCurve.parameters.filterCutoffHz = cutoff;
            juce::AudioBuffer<float> buffer (1, localBlockSize);
            for (auto sample = 0; sample < localBlockSize; ++sample)
            {
                buffer.setSample (0, sample, static_cast<float> (0.5 * std::sin (phase)));
                phase += 2.0 * transferCurvePi * 1000.0 / sampleRate;
            }
            kernel.process (buffer, 1, targets);
            return buffer;
        };

        for (auto block = 0; block < 40; ++block)
            processBlock (20000.0);
        processBlock (5000.0);
        processBlock (200.0);
        for (auto block = 0; block < 60; ++block)
            processBlock (200.0);

        auto energy = 0.0;
        constexpr auto captureBlocks = 64;
        for (auto block = 0; block < captureBlocks; ++block)
        {
            const auto output = processBlock (200.0);
            for (auto sample = 0; sample < localBlockSize; ++sample)
            {
                const auto value = static_cast<double> (output.getSample (0, sample));
                if (! std::isfinite (value))
                    return false;
                energy += value * value;
            }
        }
        const auto rms = std::sqrt (energy / (captureBlocks * localBlockSize));
        return rms < 0.002;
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

    bool asymmetricRmsCompensationIsBounded()
    {
        constexpr auto maximumGainDb = 3.0;
        constexpr auto minimumGainDb = -36.0;
        const auto gainFor = [] (TransferCurveParameters curve, double& requestedDb)
        {
            const auto prepared = prepareTransferCurve (curve, 4);
            CompansionParameters compansion;
            compansion.attackMilliseconds = 5.0;
            compansion.releaseMilliseconds = 10.0;
            return calculateCompleteWetRmsGain (prepared, compansion, sampleRate, false,
                                                 0.0f, &requestedDb);
        };

        auto open = TransferCurveParameters {};
        open.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
        open.filterCutoffHz = 20000.0;
        open.filterSlopeDbPerOctave = 48;
        auto requestedOpenDb = 0.0;
        const auto openGain = gainFor (open, requestedOpenDb);
        if (! std::isfinite (openGain) || requestedOpenDb < minimumGainDb
            || requestedOpenDb > maximumGainDb
            || ! near (20.0 * std::log10 (openGain), requestedOpenDb, 0.02))
            return false;

        auto low = open;
        low.filterCutoffHz = 200.0;
        auto requestedLowDb = 0.0;
        const auto lowGain = gainFor (low, requestedLowDb);
        const auto maximumGain = std::pow (10.0, maximumGainDb / 20.0);
        if (! std::isfinite (lowGain) || requestedLowDb <= maximumGainDb
            || ! near (lowGain, maximumGain, 1.0e-6))
            return false;

        const auto lowPrepared = prepareTransferCurve (low, 5);
        const auto drySineLevel = measureWetMinusDryDb (lowPrepared, 1.0, 40.0, false);
        const auto compensatedSineLevel = measureWetMinusDryDb (lowPrepared, lowGain, 40.0, false);
        const auto drySquareLevel = measureWetMinusDryDb (lowPrepared, 1.0, 1000.0, true);
        const auto compensatedSquareLevel = measureWetMinusDryDb (lowPrepared, lowGain, 1000.0, true);
        if (std::abs (drySineLevel) > 0.1
            || ! near (compensatedSineLevel, maximumGainDb, 0.08)
            || compensatedSquareLevel > -30.0
            || ! near (compensatedSquareLevel - drySquareLevel, maximumGainDb, 0.08))
            return false;

        auto loudCurve = TransferCurveParameters {};
        loudCurve.a2 = loudCurve.a3 = loudCurve.a4 = loudCurve.a5 = 2.0;
        auto requestedLoudDb = 0.0;
        const auto loudGain = gainFor (loudCurve, requestedLoudDb);
        if (! std::isfinite (loudGain) || requestedLoudDb >= 0.0 || loudGain >= 1.0)
            return false;

        auto nearZeroCurve = TransferCurveParameters {};
        nearZeroCurve.activeStages.fill (false);
        nearZeroCurve.activeStages[static_cast<size_t> (TransferCurveStage::filterLowPass)] = true;
        nearZeroCurve.filterCutoffHz = 20.0;
        nearZeroCurve.filterSlopeDbPerOctave = 48;
        auto requestedNearZeroDb = 0.0;
        const auto nearZeroGain = gainFor (nearZeroCurve, requestedNearZeroDb);
        return std::isfinite (requestedNearZeroDb) && requestedNearZeroDb > maximumGainDb
            && std::isfinite (nearZeroGain) && near (nearZeroGain, maximumGain, 1.0e-6);
    }
} // namespace

// ======================================================================================================
// Runs the filter response and state-transition checks across the supported slopes and sample scenarios.
// ======================================================================================================
int main()
{
    // --- Verify the editor has enough width for both display and edit strings. ---
    // These calculations use JUCE's actual font metrics so Cutoff/Filter units
    // do not overlap the shared track or the adjacent Clipping readouts.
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

    // --- Measure Butterworth response in both processing-rate modes. ---
    // The cutoff should be -3 dB and each additional section contributes the
    // selected dB/octave slope at frequencies well above cutoff.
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

    // --- Check compatibility defaults and stateful filter transitions. ---
    // Legacy order parsing is a state-restore concern; filter activation and
    // cutoff updates must also remain smooth in the live kernel.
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

    if (! activationIsSmooth() || ! pendingFilterOnlyUpdateAppliesNewestCutoff()
        || ! rmsReferenceIncludesFilter()
        || ! asymmetricRmsCompensationIsBounded())
        return 6;

    std::cout << "Butterworth response, transition, RMS-reference, and legacy-order checks passed.\n";
    return 0;
}
