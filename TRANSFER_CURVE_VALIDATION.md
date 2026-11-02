# pkDist transfer-curve validation

`tests/TransferCurveTests.cpp` checks the identity curve, unity gain when RMS normalization is disabled, unity gain for the identity curve, deterministic compensation, and gain switching. It also checks zero and near-zero curves for finite output and the 10× gain cap.

The RMS reference is generated deterministically by a fixed-seed xorshift sequence. The calculation evaluates 4,096 samples at each of four input amplitudes (`0.25`, `0.5`, `0.75`, and `1.0`) and calculates the ratio of dry RMS to wet RMS. The denominator floor limits compensation to 10×.

## Audio-thread handoff

At each audio-block boundary, the processor copies the relevant APVTS atomic values into a fixed snapshot. When that snapshot changes, the audio thread publishes its scalar fields through atomic mailbox slots bracketed by an odd/even sequence number. The worker accepts a copy only when the sequence is unchanged before and after reading every field. After calculating the RMS gain, it checks that the snapshot is still current; outdated results are discarded. The worker publishes the gain and sequence through lock-free atomics. The audio thread adopts only a gain tagged for its latest submitted snapshot, then smooths the gain locally. Reference evaluation and graph sampling/rendering remain outside the audio callback; the processing path adds no locks or dynamic allocations.
