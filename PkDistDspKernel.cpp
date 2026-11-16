#include "PkDistDspKernel.h"

#include <algorithm>
#include <cstring>
#include <limits>

// ======================================================================================================
// PkDistDspKernel.cpp is the sample-processing implementation behind
// PkDistAudioProcessor::processBlock(). It combines the prepared transfer curve,
// optional low-pass filtering/4x oversampling, level independence, DC removal,
// and the smoothed dry/wet blend using state prepared before audio starts.
// ======================================================================================================

// ======================================================================================================
// getCurveValues() flattens the curve controls into the same fixed order used by
// the kernel's smoothing arrays. Keep this list aligned with TransferCurve.h.
// ======================================================================================================
std::array<float, 17> PkDistDspKernel::getCurveValues (const TransferCurveParameters& p)
{
    return { static_cast<float> (p.a1), static_cast<float> (p.a2),
             static_cast<float> (p.a3),
             static_cast<float> (p.a4), static_cast<float> (p.a5),
             static_cast<float> (p.depth), static_cast<float> (p.frequency),
             static_cast<float> (p.phaseDegrees), static_cast<float> (p.clippingAmount),
             static_cast<float> (p.threshold), static_cast<float> (p.singleCurve),
             static_cast<float> (p.splitCurve), static_cast<float> (p.upperHalfReversal),
             static_cast<float> (p.lowerHalfReversal), static_cast<float> (p.expLogMix),
             static_cast<float> (p.sinusoidDepthScaling),
             static_cast<float> (p.sinusoidFrequencyScaling) };
}

// ======================================================================================================
// FilterBank methods design/reset/run the low-pass sections. configure() uses
// cutoff in Hz, slope in dB/octave, and the active (normal or 4x) sample rate.
// ======================================================================================================
void PkDistDspKernel::FilterBank::configure (double cutoff, int slope, double rate) noexcept
{
    // Keep the cutoff below Nyquist and quantize slope to 6 dB/octave sections;
    // the integer order then determines one first-order or several biquad stages.
    cutoff = std::clamp (cutoff, 5.0, std::max (5.0, rate * 0.45));
    slope = std::clamp (slope, 6, 48);
    slope = ((slope + 3) / 6) * 6;
    if (std::memcmp (&cutoffHz, &cutoff, sizeof (double)) == 0
        && slopeDbPerOctave == slope
        && std::memcmp (&sampleRate, &rate, sizeof (double)) == 0)
        return;

    cutoffHz = cutoff;
    slopeDbPerOctave = slope;
    sampleRate = rate;
    reset();
    // The bilinear-transform frequency term maps the analog Butterworth design
    // into the current sample rate. Odd orders start with a first-order section.
    const auto order = slope / 6;
    const auto k = std::tan (transferCurvePi * cutoff / rate);
    auto section = 0;
    if ((order & 1) != 0)
    {
        const auto normalizer = 1.0 / (1.0 + k);
        coefficients[static_cast<size_t> (section++)] = {
            static_cast<float> (k * normalizer), static_cast<float> (k * normalizer),
            0.0f, static_cast<float> ((k - 1.0) * normalizer), 0.0f
        };
    }

    // Remaining pole pairs use Butterworth Q values, producing the requested
    // monotonic low-pass slope without resonant peaking.
    const auto biquadCount = order / 2;
    for (auto index = 0; index < biquadCount; ++index)
    {
        const auto theta = transferCurvePi * (2.0 * index + 1.0) / (2.0 * order);
        const auto q = 1.0 / (2.0 * std::sin (theta));
        const auto normalizer = 1.0 / (1.0 + k / q + k * k);
        const auto b0 = k * k * normalizer;
        coefficients[static_cast<size_t> (section++)] = {
            static_cast<float> (b0), static_cast<float> (2.0 * b0),
            static_cast<float> (b0),
            static_cast<float> (2.0 * (k * k - 1.0) * normalizer),
            static_cast<float> ((1.0 - k / q + k * k) * normalizer)
        };
    }
    sectionCount = section;
}

void PkDistDspKernel::FilterBank::reset() noexcept
{
    for (auto& states : state1)
        states.fill (0.0f);
    for (auto& states : state2)
        states.fill (0.0f);
}

float PkDistDspKernel::FilterBank::process (float input, size_t channel) noexcept
{
    // Each section is transposed direct-form II; state is per section/channel
    // and persists across blocks to preserve filter continuity.
    auto value = input;
    for (auto section = 0; section < sectionCount; ++section)
    {
        const auto& c = coefficients[static_cast<size_t> (section)];
        const auto output = c.b0 * value + state1[static_cast<size_t> (section)][channel];
        state1[static_cast<size_t> (section)][channel]
            = c.b1 * value - c.a1 * output + state2[static_cast<size_t> (section)][channel];
        state2[static_cast<size_t> (section)][channel] = c.b2 * value - c.a2 * output;
        value = output;
    }
    return value;
}

// ======================================================================================================
// evaluateChainSample() applies the ordered active stages to one sample, inserts
// the stateful low-pass at its selected position, and applies requested static
// affine normalizers. The caller selects smoothed or snapshot curve parameters.
// ======================================================================================================
float PkDistDspKernel::evaluateChainSample (float input,
                                           const PreparedTransferCurve& prepared,
                                           FilterBank& filter, size_t channel,
                                           bool useSmoothedCurve,
                                           const TransferCurveParameters* smoothed,
                                           double sampleRate) noexcept
{
    juce::ignoreUnused (sampleRate);
    // Use prepared.parameters for discrete switches/order and choose the live
    // smoother copy only for continuous curve coefficients.
    const auto& p = prepared.parameters;
    const auto& curve = useSmoothedCurve && smoothed != nullptr ? *smoothed : p;
    auto value = static_cast<double> (input);
    for (const auto stage : p.stageOrder)
    {
        // The same ordered pass is used at normal rate and 4x. Filter is special:
        // it must advance its state even while bypassed so reactivation is warm.
        const auto active = p.activeStages[static_cast<size_t> (stage)];
        if (stage == TransferCurveStage::filterLowPass)
        {
            const auto filtered = filter.process (static_cast<float> (value), channel);
            if (active)
                value = filtered;
            continue;
        }
        if (! active)
            continue;
        // Non-filter stages are memoryless and consume the previous stage's
        // output; the prepared affine map is indexed by the stage identity.
        value = evaluateTransferCurveStage (stage, value, curve);
        const auto hasStageNormalizer = stage == TransferCurveStage::polynomial
                                     || stage == TransferCurveStage::sinusoid
                                     || stage == TransferCurveStage::clipping;
        if (prepared.parameters.normalizeEveryStage && hasStageNormalizer)
            value = applyCurveNormalization (value, prepared.stages[static_cast<size_t> (stage)]);
    }
    if (p.normalizeTC)
        // Final normalization belongs after every active stage in the order.
        value = applyCurveNormalization (value, prepared.finalCurve);
    // Never allow a bad intermediate to poison the audio stream; passthrough is
    // the conservative fallback for this sample.
    return std::isfinite (value) ? static_cast<float> (value) : input;
}

// ======================================================================================================
// prepare() runs before this kernel starts processing. The processor calls it
// from prepareToPlay(); worker-owned kernels call it before reference rendering.
// It allocates buffers, initializes filters/smoothers, and records the format.
// ======================================================================================================
void PkDistDspKernel::prepare (double sampleRate, int maximumBlockSize, int maximumChannels,
                               const PkDistDspTargets& initialTargets)
{
    // The host invokes this before streaming; RMS and graph workers also prepare
    // private kernels before rendering their own deterministic buffers.
    // Set smoother time constants in seconds, then seed current and target
    // values together so startup does not fade from zero/default state.
    constexpr auto curveSmoothingSeconds = 0.02;
    processingSampleRate = juce::jmax (1.0, sampleRate);
    const auto initialCurveValues = getCurveValues (initialTargets.curve);
    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        // JUCE's SmoothedValue emits a linear ramp over the requested duration.
        // Seed current and target together so the first block starts at saved state.
        smoothedCurveParameters[i].reset (sampleRate, curveSmoothingSeconds);
        smoothedCurveParameters[i].setCurrentAndTargetValue (initialCurveValues[i]);
        oversampledCurveSmoothers[i].reset (sampleRate * 4.0, curveSmoothingSeconds);
        oversampledCurveSmoothers[i].setCurrentAndTargetValue (initialCurveValues[i]);
    }

    smoothedAmount.reset (sampleRate, curveSmoothingSeconds);
    smoothedAmount.setCurrentAndTargetValue (initialTargets.amount);
    smoothedNormalizationGain.reset (sampleRate, curveSmoothingSeconds);
    smoothedNormalizationGain.setCurrentAndTargetValue (1.0f);
    smoothedLevelIndependence.reset (sampleRate, 0.005);
    smoothedLevelIndependence.setCurrentAndTargetValue (
        static_cast<float> (initialTargets.compansion.levelIndependence));
    curveTransitionMix.reset (sampleRate, 0.02);
    curveTransitionMix.setCurrentAndTargetValue (1.0f);
    currentPreparedCurve = initialTargets.preparedCurve;
    // Clear transition bookkeeping whenever the sample format is re-prepared.
    hasPreparedCurve = true;
    transitioningCurve = false;
    hasPendingPreparedCurve = false;
    smoothedDcMix.reset (sampleRate, curveSmoothingSeconds);
    smoothedDcMix.setCurrentAndTargetValue (initialTargets.dcMix);
    smoothedFinalOutputGain.reset (sampleRate, 0.020);
    smoothedFinalOutputGain.setCurrentAndTargetValue (1.0f);
    activeFinalOutputTransitionSequence = initialTargets.finalOutputTransitionSequence;
    finalOutputTransitionActive = false;
    finalOutputTransitionStateInstalled = false;
    lastStableTargets = initialTargets;
    hasLastStableTargets = true;
    oversamplingMix.reset (sampleRate, 0.015);
    oversamplingMix.setCurrentAndTargetValue (initialTargets.oversamplingEnabled ? 1.0f : 0.0f);

    // Allocate every scratch buffer and oversampler here. process() can then
    // handle a long host block in chunks without resizing from the audio thread.
    preparedBlockSize = juce::jmax (1, maximumBlockSize);
    preparedChannels = juce::jlimit (1, 2, maximumChannels);
    preCompandedBuffer.setSize (preparedChannels, preparedBlockSize, false, false, true);
    compansionGainBuffers.setSize (1, preparedBlockSize, false, false, true);
    oversampler.initProcessing (static_cast<size_t> (preparedBlockSize));
    transitionOversampler.initProcessing (static_cast<size_t> (preparedBlockSize));
    fixedLatencySamples = juce::roundToInt (oversampler.getLatencyInSamples());
    oversampledWetBuffer.setSize (2, preparedBlockSize, false, false, true);
    oversampledTransitionWetBuffer.setSize (2, preparedBlockSize, false, false, true);

    // Both filter banks begin from the same design; one becomes the transition
    // destination later, allowing coefficient/state changes to crossfade.
    activeFilterBank = 0;
    transitionWetAlignmentActive = false;
    for (auto& bank : normalFilterBanks)
        bank.configure (initialTargets.curve.filterCutoffHz,
                        initialTargets.curve.filterSlopeDbPerOctave, sampleRate);
    for (auto& bank : oversampledFilterBanks)
        bank.configure (std::min (initialTargets.curve.filterCutoffHz, sampleRate * 0.45),
                        initialTargets.curve.filterSlopeDbPerOctave, sampleRate * 4.0);

    // Oversampling introduces fixed latency. Delay dry, wet, and compansion gain
    // by the same amount so their samples still correspond at the final blend.
    const juce::dsp::ProcessSpec delaySpec {
        sampleRate, static_cast<uint32_t> (preparedBlockSize), 1u
    };
    for (auto& delay : alignmentDelays)
    {
        // Prepare delay lines before audio begins; fixed latency is shared by
        // the dry path and every wet candidate used during transitions.
        delay.setMaximumDelayInSamples (juce::jmax (1, fixedLatencySamples));
        delay.prepare (delaySpec);
        delay.setDelay (static_cast<float> (fixedLatencySamples));
        delay.reset();
    }
    for (auto& delay : transitionWetAlignmentDelays)
    {
        delay.setMaximumDelayInSamples (juce::jmax (1, fixedLatencySamples));
        delay.prepare (delaySpec);
        delay.setDelay (static_cast<float> (fixedLatencySamples));
        delay.reset();
    }
    gainAlignmentDelay.setMaximumDelayInSamples (juce::jmax (1, fixedLatencySamples));
    gainAlignmentDelay.prepare (delaySpec);
    gainAlignmentDelay.setDelay (static_cast<float> (fixedLatencySamples));
    gainAlignmentDelay.reset();
    for (auto sample = 0; sample < fixedLatencySamples; ++sample)
    {
        // Prime detector-gain delay with unity, so initial samples are not
        // multiplied by the delay line's zero-filled startup contents.
        gainAlignmentDelay.pushSample (0, 1.0f);
        gainAlignmentDelay.popSample (0);
    }

    oversampler.reset();
    transitionOversampler.reset();
    compansionEnvelope.reset();
    previousDcInput.fill (0.0f);
    previousDcOutput.fill (0.0f);
    const auto safeSampleRate = juce::jmax (1.0, sampleRate);
    dcFilterCoefficient = static_cast<float> (
        std::exp (-2.0 * std::acos (-1.0) * 5.0 / safeSampleRate));
}

// ======================================================================================================
// Prepared-curve transition helpers crossfade old/new curve and normalization
// snapshots. A second filter bank preserves state when the filter path changes;
// later requests are queued until the current transition completes.
// ======================================================================================================
void PkDistDspKernel::beginPreparedTransition (const PreparedTransferCurve& snapshot,
                                               float normalizationGain) noexcept
{
    // Preserve the currently audible state as the fade's source and keep the
    // destination's gain paired with its own prepared curve.
    transitionFromCurve = currentPreparedCurve;
    transitionToCurve = snapshot;
    transitionFromNormalizationGain = smoothedNormalizationGain.getCurrentValue();
    transitionToNormalizationGain = normalizationGain;
    transitioningCurve = true;
    const auto nextBank = 1u - activeFilterBank;
    const auto sameFilterPath = transitionFromCurve.parameters.stageOrder
            == transitionToCurve.parameters.stageOrder
        && std::memcmp (&transitionFromCurve.parameters.filterCutoffHz,
                        &transitionToCurve.parameters.filterCutoffHz, sizeof (double)) == 0
        && transitionFromCurve.parameters.filterSlopeDbPerOctave
            == transitionToCurve.parameters.filterSlopeDbPerOctave;
    if (sameFilterPath)
    {
        // Same order/cutoff/slope means filter delay state is still valid; copy
        // it so both sides of the curve fade begin at the same filter history.
        normalFilterBanks[nextBank] = normalFilterBanks[activeFilterBank];
        oversampledFilterBanks[nextBank] = oversampledFilterBanks[activeFilterBank];
    }
    else
    {
        // A changed filter path needs freshly designed coefficients and state;
        // the alternate bank ramps in while the current bank keeps processing.
        normalFilterBanks[nextBank].configure (snapshot.parameters.filterCutoffHz,
            snapshot.parameters.filterSlopeDbPerOctave, processingSampleRate);
        oversampledFilterBanks[nextBank].configure (
            std::min (snapshot.parameters.filterCutoffHz, processingSampleRate * 0.45),
            snapshot.parameters.filterSlopeDbPerOctave, processingSampleRate * 4.0);
        normalFilterBanks[nextBank].reset();
        oversampledFilterBanks[nextBank].reset();
    }
    curveTransitionMix.setCurrentAndTargetValue (0.0f);
    curveTransitionMix.setTargetValue (1.0f);
}

void PkDistDspKernel::updatePreparedTarget (const PreparedTransferCurve& snapshot,
                                           float normalizationGain) noexcept
{
    // This comparison runs once per host block. It chooses whether the new
    // prepared data can be promoted directly or needs a two-bank audio crossfade.
    if (! hasPreparedCurve)
    {
        currentPreparedCurve = snapshot;
        hasPreparedCurve = true;
        return;
    }

    const auto fromUsesNormalization = currentPreparedCurve.parameters.normalizeTC
                                   || currentPreparedCurve.parameters.normalizeEveryStage;
    const auto toUsesNormalization = snapshot.parameters.normalizeTC
                                 || snapshot.parameters.normalizeEveryStage;
    const auto orderChanged = snapshot.parameters.stageOrder
                           != currentPreparedCurve.parameters.stageOrder;
    const auto activeStagesChanged = snapshot.parameters.activeStages
                                  != currentPreparedCurve.parameters.activeStages;
    const auto filterSettingsChanged = orderChanged || activeStagesChanged
        || std::memcmp (&snapshot.parameters.filterCutoffHz,
                        &currentPreparedCurve.parameters.filterCutoffHz, sizeof (double)) != 0
        || snapshot.parameters.filterSlopeDbPerOctave
            != currentPreparedCurve.parameters.filterSlopeDbPerOctave;
    if (transitioningCurve)
    {
        // A new target arriving mid-fade replaces the one-slot pending target;
        // the current fade always reaches a valid endpoint before another begins.
        const auto differsFromTransitionTarget = snapshot.generation != transitionToCurve.generation
            || std::memcmp (&snapshot.parameters.filterCutoffHz,
                            &transitionToCurve.parameters.filterCutoffHz,
                            sizeof (double)) != 0
            || snapshot.parameters.filterSlopeDbPerOctave
                != transitionToCurve.parameters.filterSlopeDbPerOctave
            || std::abs (normalizationGain - transitionToNormalizationGain) > 1.0e-6f;
        if (differsFromTransitionTarget)
        {
            // Keep only the latest requested snapshot while a fade is active;
            // starting overlapping fades would make filter-bank ownership ambiguous.
            pendingPreparedCurve = snapshot;
            pendingNormalizationGain = normalizationGain;
            hasPendingPreparedCurve = true;
        }
        return;
    }

    const auto normalizationGainChanged = std::abs (normalizationGain
        - smoothedNormalizationGain.getTargetValue()) > 1.0e-6f;
    if (snapshot.generation == currentPreparedCurve.generation
        && ! filterSettingsChanged && ! normalizationGainChanged)
        return;

    // A transition is required when either side uses prepared normalization,
    // filter history/order changes, RMS generation changes, or gain changes.
    const auto rmsTransition = currentPreparedCurve.parameters.rmsNormalize
        || snapshot.parameters.rmsNormalize;
    if (! fromUsesNormalization && ! toUsesNormalization && ! filterSettingsChanged
        && ! (rmsTransition && snapshot.generation != currentPreparedCurve.generation)
        && ! normalizationGainChanged)
    {
        currentPreparedCurve = snapshot;
        return;
    }

    beginPreparedTransition (snapshot, normalizationGain);
}

// ======================================================================================================
// process() is called once per host audio block. It updates targets, smooths
// controls, processes chunks through the curve/filter/compansion paths, aligns
// wet and dry latency, and writes the final Amount blend back into buffer.
// All buffers and DSP objects were prepared earlier; this path must not allocate
// or wait for another thread.
// ======================================================================================================
void PkDistDspKernel::process (juce::AudioBuffer<float>& buffer, int inputChannels,
                               const PkDistDspTargets& targets) noexcept
{
    // The processor supplies a block-level target snapshot. The kernel owns the
    // sample-rate state (smoothers, filters, delays, oversamplers) and advances
    // that state here; no parameter-tree or GUI calls belong in this callback.
    jassert (inputChannels >= 0 && inputChannels <= preparedChannels);
    jassert (buffer.getNumSamples() >= 0);

    // Each explicit preset/randomize request begins a final-output fade. Keep
    // the last block's complete target active until silence and worker readiness
    // agree; a stale prepared snapshot therefore cannot replace audible state.
    if (targets.finalOutputTransitionSequence != 0
        && targets.finalOutputTransitionSequence != activeFinalOutputTransitionSequence)
    {
        activeFinalOutputTransitionSequence = targets.finalOutputTransitionSequence;
        finalOutputTransitionActive = true;
        finalOutputTransitionStateInstalled = false;
        smoothedFinalOutputGain.setTargetValue (0.0f);
    }
    const auto outputIsSilent = smoothedFinalOutputGain.getCurrentValue() <= 0.0f
        && smoothedFinalOutputGain.getTargetValue() <= 0.0f
        && ! smoothedFinalOutputGain.isSmoothing();
    if (finalOutputTransitionActive && ! finalOutputTransitionStateInstalled
        && outputIsSilent && targets.finalOutputTransitionReady)
        finalOutputTransitionStateInstalled = true;
    const auto installRequestedState = ! finalOutputTransitionActive
        || finalOutputTransitionStateInstalled;
    const auto& blockTargets = installRequestedState || ! hasLastStableTargets
        ? targets : lastStableTargets;

    // --- Latch this block's target values and start parameter ramps. ---
    // Prepared curves arrive from the processor worker as immutable snapshots;
    // copying target values here avoids repeated atomic reads in the sample loop.
    const auto curveTargets = getCurveValues (blockTargets.curve);
    updatePreparedTarget (blockTargets.preparedCurve, blockTargets.normalizationGain);
    for (size_t i = 0; i < smoothedCurveParameters.size(); ++i)
    {
        // Both paths receive the same endpoint values, but advance at their own
        // rates: host-rate samples in the normal path and 4x samples in the other.
        smoothedCurveParameters[i].setTargetValue (curveTargets[i]);
        oversampledCurveSmoothers[i].setTargetValue (curveTargets[i]);
    }

    smoothedAmount.setTargetValue (blockTargets.amount);
    smoothedDcMix.setTargetValue (blockTargets.dcMix);
    oversamplingMix.setTargetValue (blockTargets.oversamplingEnabled ? 1.0f : 0.0f);
    if (! transitioningCurve)
        smoothedNormalizationGain.setTargetValue (blockTargets.normalizationGain);
    smoothedLevelIndependence.setTargetValue (static_cast<float> (
        std::clamp (blockTargets.compansion.levelIndependence, 0.0, 1.0)));

    const auto numSamples = buffer.getNumSamples();
    const auto oversamplingActive = blockTargets.oversamplingEnabled
                                 || oversamplingMix.getCurrentValue() > 0.0f;
    // --- Split oversized host blocks into preallocated scratch-buffer chunks. ---
    // prepare() sizes temporary buffers to the host's expected maximum. A larger
    // callback is still handled safely; persistent smoothers/delays continue
    // across chunks so this boundary does not restart audio state.
    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += preparedBlockSize)
    {
        // chunkStart addresses the host buffer; scratch buffers use local sample
        // indices beginning at zero for each chunk.
        const auto chunkSize = juce::jmin (preparedBlockSize, numSamples - chunkStart);
        const auto attackMilliseconds = std::isfinite (blockTargets.compansion.attackMilliseconds)
            ? std::clamp (blockTargets.compansion.attackMilliseconds,
                          compansionMinimumTimeMilliseconds, compansionMaximumTimeMilliseconds)
            : compansionMinimumTimeMilliseconds;
        const auto requestedReleaseMilliseconds = std::isfinite (
                blockTargets.compansion.releaseMilliseconds)
            ? std::clamp (blockTargets.compansion.releaseMilliseconds,
                          compansionMinimumTimeMilliseconds, compansionMaximumTimeMilliseconds)
            : attackMilliseconds;
        const auto releaseMilliseconds = std::max (attackMilliseconds,
                                                    requestedReleaseMilliseconds);
        // Clamp again at the DSP boundary: tests or internal callers can build
        // targets without passing through the APVTS parameter listener.
        const auto attackCoefficient = compansionEnvelopeCoefficient (
            attackMilliseconds, processingSampleRate);
        const auto releaseCoefficient = compansionEnvelopeCoefficient (
            releaseMilliseconds, processingSampleRate);
        // --- Precondition the input for level-independent distortion. ---
        // The linked detector follows the louder absolute channel, then its
        // gain is delayed to line up with the wet path's fixed latency.
        auto* alignedGains = compansionGainBuffers.getWritePointer (0);
        for (int sample = 0; sample < chunkSize; ++sample)
        {
            const auto left = inputChannels > 0
                ? buffer.getSample (0, chunkStart + sample) : 0.0f;
            const auto right = inputChannels > 1
                ? buffer.getSample (1, chunkStart + sample) : 0.0f;
            const auto peak = inputChannels > 1
                ? stereoLinkedPeak (left, right)
                : std::abs (static_cast<double> (left));
            // One detector envelope controls both stereo channels so the image
            // does not shift when left and right have different levels.
            const auto gain = compansionEnvelope.nextGain (
                peak, smoothedLevelIndependence.getNextValue(),
                attackCoefficient, releaseCoefficient);
            gainAlignmentDelay.pushSample (0, gain);
            alignedGains[sample] = gainAlignmentDelay.popSample (0);
            for (int channel = 0; channel < inputChannels; ++channel)
            {
                // Store the pre-gained signal separately; the original host
                // buffer remains available as the dry signal later in the block.
                const auto original = buffer.getSample (channel, chunkStart + sample);
                preCompandedBuffer.setSample (channel, sample,
                    gain == 1.0f ? original : original * gain);
            }
        }

        // --- Produce the 4x branch when enabled or while its ramp is fading out. ---
        // It runs alongside the normal-rate branch so the later modeMix can
        // crossfade sample-aligned outputs without a discontinuous mode switch.
        auto oversampledBlock = juce::dsp::AudioBlock<float> (oversampledWetBuffer)
                                    .getSubBlock (0, static_cast<size_t> (chunkSize));
        auto oversampledTransitionBlock = juce::dsp::AudioBlock<float> (
            oversampledTransitionWetBuffer).getSubBlock (0, static_cast<size_t> (chunkSize));
        if (oversamplingActive)
        {
            // AudioBlock is a non-owning view over the preallocated JUCE buffers.
            // processSamplesUp writes 4 samples per input sample into those buffers.
            auto inputBlock = juce::dsp::AudioBlock<const float> (preCompandedBuffer)
                                  .getSubBlock (0, static_cast<size_t> (chunkSize));
            auto highRateBlock = oversampler.processSamplesUp (inputBlock);
            auto highRateTransitionBlock = transitionOversampler.processSamplesUp (inputBlock);
            // --- Advance 4x controls and evaluate both sides of a curve transition. ---
            // Parameter ramps run at the rate at which this branch consumes them;
            // otherwise a 20 ms ramp would finish four times too quickly.
            for (size_t sample = 0; sample < highRateBlock.getNumSamples(); ++sample)
            {
                const auto transitioning = transitioningCurve;
                TransferCurveParameters highRateParameters;
                highRateParameters.a1 = oversampledCurveSmoothers[0].getNextValue();
                highRateParameters.a2 = oversampledCurveSmoothers[1].getNextValue();
                highRateParameters.a3 = oversampledCurveSmoothers[2].getNextValue();
                highRateParameters.a4 = oversampledCurveSmoothers[3].getNextValue();
                highRateParameters.a5 = oversampledCurveSmoothers[4].getNextValue();
                highRateParameters.depth = oversampledCurveSmoothers[5].getNextValue();
                highRateParameters.frequency = oversampledCurveSmoothers[6].getNextValue();
                highRateParameters.phaseDegrees = oversampledCurveSmoothers[7].getNextValue();
                highRateParameters.clippingAmount = oversampledCurveSmoothers[8].getNextValue();
                highRateParameters.threshold = oversampledCurveSmoothers[9].getNextValue();
                highRateParameters.singleCurve = oversampledCurveSmoothers[10].getNextValue();
                highRateParameters.splitCurve = oversampledCurveSmoothers[11].getNextValue();
                highRateParameters.upperHalfReversal = oversampledCurveSmoothers[12].getNextValue();
                highRateParameters.lowerHalfReversal = oversampledCurveSmoothers[13].getNextValue();
                highRateParameters.expLogMix = oversampledCurveSmoothers[14].getNextValue();
                highRateParameters.sinusoidDepthScaling
                    = oversampledCurveSmoothers[15].getNextValue();
                highRateParameters.sinusoidFrequencyScaling
                    = oversampledCurveSmoothers[16].getNextValue();
                highRateParameters.linearMode = blockTargets.curve.linearMode;
                highRateParameters.linearPosition = blockTargets.curve.linearPosition;
                highRateParameters.linearDeviation = blockTargets.curve.linearDeviation;
                highRateParameters.linearSegments = blockTargets.curve.linearSegments;
                highRateParameters.linearMaxDeviation = blockTargets.curve.linearMaxDeviation;
                highRateParameters.linearRandomFractions = blockTargets.curve.linearRandomFractions;
                // Stage order and Active state are discrete and come from the
                // currently installed prepared curve, not from float smoothers.
                highRateParameters.stageOrder = currentPreparedCurve.parameters.stageOrder;
                highRateParameters.activeStages = currentPreparedCurve.parameters.activeStages;
                for (size_t channel = 0; channel < highRateBlock.getNumChannels(); ++channel)
                {
                    auto* fromSamples = highRateBlock.getChannelPointer (channel);
                    auto* toSamples = highRateTransitionBlock.getChannelPointer (channel);
                    if (transitioning)
                    {
                        // During a prepared-curve transition, each oversampled
                        // branch uses its own filter bank so histories remain valid.
                        fromSamples[sample] = evaluateChainSample (fromSamples[sample],
                            transitionFromCurve, oversampledFilterBanks[activeFilterBank],
                            channel, false, nullptr, processingSampleRate * 4.0);
                        toSamples[sample] = evaluateChainSample (toSamples[sample],
                            transitionToCurve, oversampledFilterBanks[1u - activeFilterBank],
                            channel, false, nullptr, processingSampleRate * 4.0);
                    }
                    else
                    {
                        // Outside a transition, the mutable high-rate parameter
                        // copy carries the current smoothed values into the chain.
                        fromSamples[sample] = evaluateChainSample (fromSamples[sample],
                            currentPreparedCurve, oversampledFilterBanks[activeFilterBank],
                            channel, true, &highRateParameters, processingSampleRate * 4.0);
                        toSamples[sample] = fromSamples[sample];
                    }
                }
            }
            oversampler.processSamplesDown (oversampledBlock);
            transitionOversampler.processSamplesDown (oversampledTransitionBlock);
        }
        else
        {
            // Keep 4x smoothers advancing at their own rate even while the
            // oversampled branch is off, so re-enabling does not restart ramps.
            for (int sample = 0; sample < chunkSize * 4; ++sample)
            {
                for (auto& smoother : oversampledCurveSmoothers)
                    smoother.getNextValue();
            }
        }

        // --- Evaluate the host-rate branch and assemble final output. ---
        // This is the only branch when oversampling is off; otherwise it remains
        // the reference side of the normal/4x blend.
        std::array<float*, 2> channelData {};
        for (auto channel = 0; channel < inputChannels; ++channel)
            channelData[static_cast<size_t> (channel)] = buffer.getWritePointer (channel) + chunkStart;

        for (auto sample = 0; sample < chunkSize; ++sample)
        {
            // Continuous controls are sampled once per output sample. Linear
            // custom state and discrete stage switches remain block snapshots.
            TransferCurveParameters current;
            current.a1 = smoothedCurveParameters[0].getNextValue();
            current.a2 = smoothedCurveParameters[1].getNextValue();
            current.a3 = smoothedCurveParameters[2].getNextValue();
            current.a4 = smoothedCurveParameters[3].getNextValue();
            current.a5 = smoothedCurveParameters[4].getNextValue();
            current.depth = smoothedCurveParameters[5].getNextValue();
            current.frequency = smoothedCurveParameters[6].getNextValue();
            current.phaseDegrees = smoothedCurveParameters[7].getNextValue();
            current.clippingAmount = smoothedCurveParameters[8].getNextValue();
            current.threshold = smoothedCurveParameters[9].getNextValue();
            current.singleCurve = smoothedCurveParameters[10].getNextValue();
            current.splitCurve = smoothedCurveParameters[11].getNextValue();
            current.upperHalfReversal = smoothedCurveParameters[12].getNextValue();
            current.lowerHalfReversal = smoothedCurveParameters[13].getNextValue();
            current.expLogMix = smoothedCurveParameters[14].getNextValue();
            current.sinusoidDepthScaling = smoothedCurveParameters[15].getNextValue();
            current.sinusoidFrequencyScaling = smoothedCurveParameters[16].getNextValue();
            current.linearMode = blockTargets.curve.linearMode;
            current.linearPosition = blockTargets.curve.linearPosition;
            current.linearDeviation = blockTargets.curve.linearDeviation;
            current.linearSegments = blockTargets.curve.linearSegments;
            current.linearMaxDeviation = blockTargets.curve.linearMaxDeviation;
            current.linearRandomFractions = blockTargets.curve.linearRandomFractions;
            current.stageOrder = currentPreparedCurve.parameters.stageOrder;
            current.activeStages = currentPreparedCurve.parameters.activeStages;
            const auto amount = smoothedAmount.getNextValue();
            const auto normalizationGain = smoothedNormalizationGain.getNextValue();
            const auto dcMix = smoothedDcMix.getNextValue();
            const auto modeMix = oversamplingMix.getNextValue();
            // One post-blend gate value is shared by all channels for this frame.
            const auto finalOutputGain = smoothedFinalOutputGain.getNextValue();
            const auto transitioning = transitioningCurve;
            // curveMix is shared across channels so stereo transitions stay
            // linked; it advances once per frame rather than once per channel.
            const auto curveMix = transitioning ? curveTransitionMix.getNextValue() : 1.0f;

            for (auto channel = 0; channel < inputChannels; ++channel)
            {
                const auto channelIndex = static_cast<size_t> (channel);
                auto& input = channelData[channelIndex][sample];
                const auto dry = input;
                // The copied dry sample is still pre-compansion; compansion
                // changes only the signal entering the distortion stages.
                const auto companded = preCompandedBuffer.getSample (channel, sample);
                auto normalWet = 0.0f;
                auto normalTransitionWet = 0.0f;
                if (transitioning)
                {
                    // Evaluate old and new complete stage chains in parallel.
                    // Their separate filter histories avoid reusing stale state
                    // when the filter settings or stage order changes.
                    normalWet = evaluateChainSample (companded,
                        transitionFromCurve, normalFilterBanks[activeFilterBank],
                        channelIndex, false, nullptr, processingSampleRate);
                    normalTransitionWet = evaluateChainSample (companded,
                        transitionToCurve, normalFilterBanks[1u - activeFilterBank],
                        channelIndex, false, nullptr, processingSampleRate);
                }
                else
                {
                    normalWet = evaluateChainSample (companded, currentPreparedCurve,
                        normalFilterBanks[activeFilterBank], channelIndex,
                        true, &current, processingSampleRate);
                    normalTransitionWet = normalWet;
                }
                // Align all candidates before mixing. The bank choice tracks
                // whether a transition has swapped which wet path is current.
                auto& dryAlignment = alignmentDelays[channelIndex * 2];
                auto& wetAlignment = transitionWetAlignmentActive
                    ? transitionWetAlignmentDelays[channelIndex]
                    : alignmentDelays[channelIndex * 2 + 1];
                auto& transitionWetAlignment = transitionWetAlignmentActive
                    ? alignmentDelays[channelIndex * 2 + 1]
                    : transitionWetAlignmentDelays[channelIndex];
                dryAlignment.pushSample (0, dry);
                const auto alignedDry = dryAlignment.popSample (0);
                wetAlignment.pushSample (0, normalWet);
                const auto alignedNormalWet = wetAlignment.popSample (0);
                transitionWetAlignment.pushSample (0, normalTransitionWet);
                const auto alignedTransitionNormalWet = transitionWetAlignment.popSample (0);
                const auto oversampledWet = oversamplingActive
                    ? oversampledBlock.getChannelPointer (static_cast<size_t> (channel))[sample]
                    : 0.0f;
                const auto oversampledTransitionWet = oversamplingActive
                    ? oversampledTransitionBlock.getChannelPointer (
                        static_cast<size_t> (channel))[sample]
                    : 0.0f;
                // First crossfade processing rate, then undo the dynamic
                // detector lift; static RMS compensation is applied afterward.
                const auto curveOutput = alignedNormalWet
                    + modeMix * (oversampledWet - alignedNormalWet);
                const auto transitionCurveOutput = alignedTransitionNormalWet
                    + modeMix * (oversampledTransitionWet - alignedTransitionNormalWet);
                auto processed = curveOutput;
                const auto alignedGain = alignedGains[sample];
                if (alignedGain > 1.0f)
                    processed /= alignedGain;
                if (transitioning)
                {
                    // A transition can interpolate between two distinct
                    // normalization gains because each curve has its own RMS result.
                    auto transitionProcessed = transitionCurveOutput;
                    if (alignedGain > 1.0f)
                        transitionProcessed /= alignedGain;
                    processed *= transitionFromNormalizationGain;
                    transitionProcessed *= transitionToNormalizationGain;
                    processed += curveMix * (transitionProcessed - processed);
                }
                else
                    processed *= normalizationGain;

                // --- Apply optional DC blocking, then the Dry/Wet control. ---
                // This one-pole recurrence is evaluated continuously so toggling
                // Remove DC crossfades its effect without resetting filter state.
                const auto blocked = processed - previousDcInput[channelIndex]
                                   + dcFilterCoefficient * previousDcOutput[channelIndex];
                previousDcInput[channelIndex] = processed;
                previousDcOutput[channelIndex] = blocked;
                processed += dcMix * (blocked - processed);
                input = (alignedDry + amount * (processed - alignedDry)) * finalOutputGain;
            }

            // --- Finish a prepared-curve transition at its ramp endpoint. ---
            // State promotion occurs after every channel for this sample has
            // used the old/new pair, preventing a mid-frame stereo mismatch.
            if (transitioningCurve && curveTransitionMix.getCurrentValue() >= 1.0f)
            {
                activeFilterBank = 1u - activeFilterBank;
                transitionWetAlignmentActive = ! transitionWetAlignmentActive;
                currentPreparedCurve = transitionToCurve;
                transitioningCurve = false;
                // The destination is now canonical. Snap both smoother banks to
                // its exact values so the next sample does not ramp back to old data.
                const auto completedCurveValues = getCurveValues (
                    currentPreparedCurve.parameters);
                for (size_t parameter = 0; parameter < completedCurveValues.size(); ++parameter)
                {
                    smoothedCurveParameters[parameter].setCurrentAndTargetValue (
                        completedCurveValues[parameter]);
                    oversampledCurveSmoothers[parameter].setCurrentAndTargetValue (
                        completedCurveValues[parameter]);
                }
                smoothedNormalizationGain.setCurrentAndTargetValue (
                    transitionToNormalizationGain);
                if (hasPendingPreparedCurve)
                {
                    // Only the newest queued snapshot matters: compare it to the
                    // just-promoted curve and skip work if it is already equivalent.
                    const auto pending = pendingPreparedCurve;
                    hasPendingPreparedCurve = false;
                    const auto pendingUsesNormalization = pending.parameters.normalizeTC
                        || pending.parameters.normalizeEveryStage;
                    const auto pendingFilterChanged = std::memcmp (
                            &pending.parameters.filterCutoffHz,
                            &currentPreparedCurve.parameters.filterCutoffHz,
                            sizeof (double)) != 0
                        || pending.parameters.filterSlopeDbPerOctave
                            != currentPreparedCurve.parameters.filterSlopeDbPerOctave;
                    const auto pendingGainChanged = std::abs (pendingNormalizationGain
                        - smoothedNormalizationGain.getCurrentValue()) > 1.0e-6f;
                    const auto pendingGenerationChanged
                        = pending.generation != currentPreparedCurve.generation;
                    if (pendingGenerationChanged
                        || pendingFilterChanged || pendingGainChanged
                        || pending.parameters.stageOrder
                            != currentPreparedCurve.parameters.stageOrder
                        || pending.parameters.activeStages
                            != currentPreparedCurve.parameters.activeStages)
                    {
                        // Changes requiring new filter/normalization preparation
                        // use the two-bank transition; simple changes can promote
                        // directly because they do not invalidate accumulated state.
                        if (pendingUsesNormalization
                            || currentPreparedCurve.parameters.normalizeTC
                            || currentPreparedCurve.parameters.normalizeEveryStage
                            || currentPreparedCurve.parameters.rmsNormalize
                            || pending.parameters.rmsNormalize
                            || pendingFilterChanged || pendingGainChanged
                            || pending.parameters.stageOrder
                                != currentPreparedCurve.parameters.stageOrder
                            || pending.parameters.activeStages
                                != currentPreparedCurve.parameters.activeStages)
                            beginPreparedTransition (pending, pendingNormalizationGain);
                        else
                            currentPreparedCurve = pending;
                    }
                }
            }
        }
    }

    if (! blockTargets.oversamplingEnabled && oversamplingMix.getCurrentValue() <= 0.0f
        && oversamplingActive)
    {
        // Reset only after the fade reaches zero. Resetting at the toggle moment
        // would truncate the oversampled tail during the crossfade.
        oversampler.reset();
        for (auto& bank : oversampledFilterBanks)
            bank.reset();
    }

    // Stay muted until the exact requested prepared generation is installed,
    // all internal curve/filter crossfades have finished, and parameter ramps
    // have settled. Only then start the 20 ms return fade.
    const auto curveSmoothersSettled = std::none_of (
        smoothedCurveParameters.begin(), smoothedCurveParameters.end(),
        [] (const auto& smoother) { return smoother.isSmoothing(); })
        && std::none_of (oversampledCurveSmoothers.begin(), oversampledCurveSmoothers.end(),
            [] (const auto& smoother) { return smoother.isSmoothing(); });
    const auto controlsSettled = curveSmoothersSettled
        && ! smoothedAmount.isSmoothing() && ! smoothedDcMix.isSmoothing()
        && ! smoothedNormalizationGain.isSmoothing() && ! oversamplingMix.isSmoothing()
        && ! smoothedLevelIndependence.isSmoothing();
    const auto preparedGenerationInstalled = currentPreparedCurve.generation
        == blockTargets.preparedCurve.generation;
    if (finalOutputTransitionActive && finalOutputTransitionStateInstalled
        && ! transitioningCurve && ! hasPendingPreparedCurve
        && preparedGenerationInstalled && controlsSettled)
        smoothedFinalOutputGain.setTargetValue (1.0f);

    // The fade is complete only after its final sample reaches unity. A newer
    // request replaces the sequence and starts another fade from this level.
    if (finalOutputTransitionActive
        && smoothedFinalOutputGain.getTargetValue() >= 1.0f
        && smoothedFinalOutputGain.getCurrentValue() >= 1.0f
        && ! smoothedFinalOutputGain.isSmoothing())
        finalOutputTransitionActive = false;

    lastStableTargets = blockTargets;
    hasLastStableTargets = true;
}

// ======================================================================================================
// The processor worker normally calls this to render deterministic noise through
// a temporary kernel off the audio thread, measuring centered dry/wet energy at
// four input levels. Gain is limited to -36..+3 dB; the optional output reports
// the unclamped requested gain in dB for diagnostics.
// ======================================================================================================
double calculateCompleteWetRmsGain (const PreparedTransferCurve& preparedCurve,
                                    const CompansionParameters& compansion,
                                    double sampleRate, bool oversamplingEnabled,
                                    float dcMix, double* requestedGainDb)
{
    constexpr auto minimumGainDb = -36.0;
    constexpr auto maximumGainDb = 3.0;
    constexpr auto inverseUInt24Max = 1.0 / 16777215.0;
    constexpr auto blockSize = 256;
    // Estimate warm-up from the slowest stateful stage, then wait twenty time
    // constants so the captured energy is not dominated by startup response.
    const auto safeSampleRate = std::isfinite (sampleRate) ? juce::jmax (1.0, sampleRate) : 44100.0;
    const auto attackSeconds = std::clamp (compansion.attackMilliseconds,
        compansionMinimumTimeMilliseconds, compansionMaximumTimeMilliseconds) * 0.001;
    const auto releaseSeconds = std::clamp (compansion.releaseMilliseconds,
        compansionMinimumTimeMilliseconds, compansionMaximumTimeMilliseconds) * 0.001;
    const auto filterOrder = std::clamp (preparedCurve.parameters.filterSlopeDbPerOctave / 6, 1, 8);
    const auto filterCutoff = std::clamp (preparedCurve.parameters.filterCutoffHz,
        5.0, safeSampleRate * 0.45);
    const auto filterTimeConstant = 1.0 / (2.0 * transferCurvePi * filterCutoff
        * std::sin (transferCurvePi / (2.0 * filterOrder)));
    const auto settlingSeconds = 20.0 * std::max ({ 0.02, attackSeconds, releaseSeconds,
        1.0 / (2.0 * transferCurvePi * 5.0), filterTimeConstant });
    const auto warmupBlocks = static_cast<uint64_t> (
        std::ceil (settlingSeconds * safeSampleRate / blockSize));

    auto randomState = uint32_t { 0x6d2b79f5u };
    auto dryEnergy = 0.0;
    auto wetEnergy = 0.0;
    auto sampleCount = uint64_t { 0 };
    // Each amplitude gets a fresh kernel, while the fixed-seed generator keeps
    // the overall reference deterministic across parameter recalculations.
    for (const auto amplitude : rmsReferenceAmplitudes)
    {
        PkDistDspTargets targets;
        targets.curve = preparedCurve.parameters;
        targets.preparedCurve = preparedCurve;
        targets.compansion = compansion;
        targets.amount = 1.0f;
        targets.normalizationGain = 1.0f; // Bypass the gain being calculated.
        targets.dcMix = std::clamp (dcMix, 0.0f, 1.0f);
        targets.oversamplingEnabled = oversamplingEnabled;

        PkDistDspKernel kernel;
        kernel.prepare (safeSampleRate, blockSize, 1, targets);
        juce::AudioBuffer<float> buffer (1, blockSize);
        std::array<float, blockSize> drySamples {};
        auto runBlock = [&] (bool measure, double& drySum, double& wetSum,
                             double& drySquares, double& wetSquares)
        {
            // xorshift produces repeatable broadband input; retain dry samples
            // because kernel.process() replaces the buffer with complete wet output.
            for (auto i = 0; i < blockSize; ++i)
            {
                randomState ^= randomState << 13;
                randomState ^= randomState >> 17;
                randomState ^= randomState << 5;
                const auto unit = static_cast<double> (randomState >> 8) * inverseUInt24Max;
                const auto dry = static_cast<float> (amplitude * (2.0 * unit - 1.0));
                drySamples[static_cast<size_t> (i)] = dry;
                buffer.setSample (0, i, dry);
            }
            kernel.process (buffer, 1, targets);
            if (measure)
            {
                for (auto i = 0; i < blockSize; ++i)
                {
                    const auto dry = static_cast<double> (drySamples[static_cast<size_t> (i)]);
                    const auto wet = static_cast<double> (buffer.getSample (0, i));
                    drySum += dry;
                    wetSum += wet;
                    drySquares += dry * dry;
                    wetSquares += wet * wet;
                }
            }
        };

        // Advance state through the startup transient without counting it.
        auto unusedDrySum = 0.0;
        auto unusedWetSum = 0.0;
        auto unusedDrySquares = 0.0;
        auto unusedWetSquares = 0.0;
        for (auto block = uint64_t { 0 }; block < warmupBlocks; ++block)
            runBlock (false, unusedDrySum, unusedWetSum, unusedDrySquares, unusedWetSquares);

        auto groupDrySum = 0.0;
        auto groupWetSum = 0.0;
        auto groupDrySquares = 0.0;
        auto groupWetSquares = 0.0;
        constexpr auto captureBlocks = rmsReferenceSamplesPerAmplitude / blockSize;
        for (size_t block = 0; block < captureBlocks; ++block)
            runBlock (true, groupDrySum, groupWetSum, groupDrySquares, groupWetSquares);

        // Remove each capture's DC mean before summing energy, then combine the
        // four amplitude groups into one dry/wet RMS ratio.
        constexpr auto groupSamples = static_cast<double> (rmsReferenceSamplesPerAmplitude);
        dryEnergy += std::max (0.0, groupDrySquares - groupDrySum * groupDrySum / groupSamples);
        wetEnergy += std::max (0.0, groupWetSquares - groupWetSum * groupWetSum / groupSamples);
        sampleCount += rmsReferenceSamplesPerAmplitude;
    }

    const auto dryRms = std::sqrt (dryEnergy / static_cast<double> (sampleCount));
    const auto wetRms = std::sqrt (wetEnergy / static_cast<double> (sampleCount));
    if (! std::isfinite (dryRms) || ! std::isfinite (wetRms) || dryRms <= 0.0)
    {
        if (requestedGainDb != nullptr)
            *requestedGainDb = 0.0;
        return 1.0;
    }

    // Convert the RMS ratio to dB, clamp requested correction, and return linear
    // gain. The caller may retain the unclamped dB value for diagnostics.
    const auto safeWetRms = std::max (wetRms, std::numeric_limits<double>::min());
    const auto gainDb = 20.0 * (std::log10 (dryRms) - std::log10 (safeWetRms));
    if (! std::isfinite (gainDb))
    {
        if (requestedGainDb != nullptr)
            *requestedGainDb = 0.0;
        return 1.0;
    }

    if (requestedGainDb != nullptr)
        *requestedGainDb = gainDb;
    const auto limitedGainDb = std::clamp (gainDb, minimumGainDb, maximumGainDb);
    const auto gain = std::pow (10.0, limitedGainDb / 20.0);
    return std::isfinite (gain) ? gain : 1.0;
}
