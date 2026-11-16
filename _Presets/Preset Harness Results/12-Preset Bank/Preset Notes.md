# pkDist 12-preset bank

All 12 bank files use Oversampling 4x, Remove DC, and both curve-normalization switches on; RMS Level Compensation is off. LI Attack and Release are set to 1 ms, the lowest legal native setting (zero is unsupported). Compansion Ratio varies by preset. There are five one-stage presets, six with two or three stages, and one all-six chain.

The following descriptions are design intent supported by offline measurements, not claims of listening in Max or on the Poikilophone. Each bank preset is listed with its suggested first input in the comparison sheet. The historic Soft Brass pilot is included in analysis only, not among the 12 files.

## Max/Poikilophone check

1. Load the Release ARM64 VST3 in Max and open a fresh `mcs.vst~` instance. Load two presets from `_Presets/`, first Soft Brass and Tidal Glass.
2. For the gentle floor, compare both matched sets in `Audio/`: the 440 Hz sine at 0.12 peak and the 120 Hz sine at 0.50 peak. Each set contains dry, the historical reference, and all four redesigned gentle presets. Then try each preset on its suggested musical input.
3. For LI behavior, compare quiet and loud notes and a swelling/fading signal with host input gain fixed. Attack and Release should both read 1 ms; Ratio differs by preset.
4. Compare level-matched clips for tone, then raw clips for actual output-level behavior. The final musicality and intensity judgments are yours in the hosts.
