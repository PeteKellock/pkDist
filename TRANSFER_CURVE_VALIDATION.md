# pkDist AA transfer-curve validation

The static normalization peak search evaluates the transfer function on 32,768 intervals spanning the complete input range `[-1, 1]`. It includes both endpoints, locates sampled local maxima of the absolute output, and refines each candidate with 48 golden-section iterations. This also handles clipping plateaus without refining every plateau sample.

`tests/TransferCurveTests.cpp` checks the identity curve, an analytic interior maximum (`x - x^3`), a fully clipped curve, and normalization gain. It also checks 24 deterministic randomized legal parameter combinations against an independent 262,145-point uniform scan. The accepted difference is at most `2e-6` in peak magnitude.

Release test result on 2026-10-27:

- All peak-search checks passed.
- Maximum absolute difference from the independent dense scans: `1.44625e-09`.
- CTest test `pkDist_transfer_curve_tests`: passed.

The dense scan is a comparison reference rather than a mathematical proof; the analytic interior-extremum case provides a separate check that the search does not rely only on the endpoints.

## Audio-thread handoff

At each audio-block boundary, the processor copies the relevant APVTS atomic values into a fixed snapshot. If that snapshot changed, the audio thread publishes the scalar fields through atomic mailbox slots bracketed by an odd/even sequence number. The worker accepts a copy only when the sequence is unchanged before and after reading every field. After the peak search it checks that the snapshot is still current; outdated results are discarded. The worker publishes the derived gain and its sequence through lock-free atomics. The audio thread adopts only a gain tagged for its latest submitted snapshot, then smooths the gain locally. Peak searching and graph sampling/rendering remain outside the audio callback; no locks or dynamic allocations are used by the audio processing path.
