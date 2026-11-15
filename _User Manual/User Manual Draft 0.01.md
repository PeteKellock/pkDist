# pkDist User Manual

## Document identity

This manual describes pkDist at Git commit `b9e6905372fa80ca7f6a307ec8a1b1f940f1832d`. The corresponding Apple Silicon ARM64 VST3 build identifier is `2026-11-14 22:28:16`. The supplied signal-flow figure PDF carries the same revision and build identifier. Parameter defaults, ranges, labels, and DSP behavior below are pinned to that source revision.

This is a source-verified draft, not a claim that every host-specific behavior was tested in Max or Ableton Live. Items requiring those checks are collected at the end of Installation and Getting Started.

## Contents

- [1. Installation and Getting Started](#1-installation-and-getting-started)
- [2. Reference Manual](#2-reference-manual)
- [3. Tutorials](#3-tutorials)
- [4. Inner Workings](#4-inner-workings)

# 1. Installation and Getting Started

## What pkDist does

pkDist is a configurable waveshaping effect. It sends the input through a chain of six stages, each of which can be reordered or bypassed, then mixes that processed signal with the original. The transfer-curve graph shows how a static input amplitude maps to output amplitude; the Sine Response graph runs a separate test signal through the processing path so you can see the time-domain result.

The documented product is a macOS ARM64 VST3. The project configuration builds VST3 only; this revision does not include a verified Windows binary or installer. Do not treat a successful build on this Mac as evidence of Windows compatibility. [CMakeLists.txt, lines 10–22]

## Install the VST3 on macOS

The built bundle is `pkDist.vst3`. The project’s local Release output is `build/pkDist_artefacts/Release/VST3/pkDist.vst3`. For a per-user install, copy the complete bundle to `~/Library/Audio/Plug-Ins/VST3/`; the system-wide location is `/Library/Audio/Plug-Ins/VST3/`. Quit hosts before copying or replacing a bundle. Ableton documents both locations and requires an Apple Silicon-native VST3 when Live runs natively on Apple Silicon. [Ableton, “Using AU and VST plug-ins on macOS”](https://help.ableton.com/hc/en-us/articles/209068929-Using-AU-and-VST-plug-ins-on-macOS)

The specific VST3 named here was built for ARM64. If a host is running under Rosetta, or if the host’s plug-in scanner reports an architecture mismatch, use a host build that can load ARM64 plug-ins natively or obtain a matching Intel build. The latter is not part of this manual’s pinned build. [Ableton, “Plug-ins on Mac in Live 11.1 and later”](https://help.ableton.com/hc/en-us/articles/4410323149074-Plug-ins-on-Mac-in-Live-11-1-and-later)

## Load pkDist in Max

Max loads VST3 plug-ins through `vst~` (or its multichannel wrapper `mc.vst~`). Max can scan for plug-ins at launch; use the Plug-ins browser’s Full Scan after installing while Max is already open. You can also create a `vst~` object and load pkDist through its plug-in browser or the `plug_vst3` message. The native pkDist editor is opened from the plug-in UI’s wrench/editor control. [Cycling ’74, “Audio Plugins”](https://docs.cycling74.com/userguide/plugins/)

For parameter inspection, send `params` to the left inlet of `vst~` and inspect the parameter-list outlet. A `get` query can return the current normalized value by parameter name or number; a two-item list sent to the object sets a parameter by its numbered row and normalized value. The Max reference defines parameter numbering as one-based. Exact pkDist names and the actual Max row numbers still need checking in the installed Max version; see “Host checks” below. [Cycling ’74, `mcs.vst~` reference](https://docs.cycling74.com/reference/mcs.vst~)

## Load pkDist in Ableton Live

In Live, open **Settings/Preferences → Plug-Ins** and enable the VST3 system folder. Allow the background scan to finish, then find pkDist in the Browser under Plug-ins and drag it onto an audio track. The macOS VST3 system folder is `/Library/Audio/Plug-Ins/VST3/`; a user-installed bundle may be under `~/Library/Audio/Plug-Ins/VST3/`. If pkDist does not appear, toggle the VST3 source off and on or use Live’s rescan control. These are installation steps from Ableton’s documentation, not a report that this exact build has been opened in Live. [Ableton, “Using AU and VST plug-ins on macOS”](https://help.ableton.com/hc/en-us/articles/209068929-Using-AU-and-VST-plug-ins-on-macOS)

## Platform note

This manual documents the ARM64 macOS VST3 only. Windows installation instructions are deferred until a Windows build and install path have been verified. The code’s CMake project is portable in intent, but the pinned build identifier and artifact are macOS-specific. [CMakeLists.txt, lines 10–22]

## The two linked signal-flow figures

**Figure 1a** follows the original dry signal and processed wet signal to the final Dry/Wet blend. Level Independence detects the input, raises the wet-path drive before the curve, then its time-aligned gain is undone after the normal-rate/4× crossfade. RMS Level Compensation follows, then optional DC removal. The original dry path is latency-aligned before it enters Dry/Wet. [PkDistDspKernel.cpp, lines 447–475] [PkDistDspKernel.cpp, lines 643–697]

The normal-rate transfer curve always runs. With Oversampling 4x on, the wet input also goes through upsampling, a separate 4× curve evaluation, and downsampling; the 4× branch keeps running through the switch-off fade so the two rate paths can crossfade. Both curve boxes in Figure 1a expand to Figure 1b. [PkDistDspKernel.cpp, lines 419–420] [PkDistDspKernel.cpp, lines 477–490] [PkDistDspKernel.cpp, lines 554–570]

**Figure 1b** expands that same transfer-curve block. `Stage Order` selects the order of the full Linear, Exponential/Log, Polynomial, Sinusoid, Clipping, and Low Pass Filter sequence. Each stage’s `Active` toggle controls that stage. `Normalize Multiple TC Stages` inserts a static curve normalization after active Polynomial, Sinusoid, and Clipping stages; `Normalize Final TC` adds a final map after the complete sequence. [PkDistDspKernel.cpp, lines 127–152]

The diagrams are the supplied vector pages from `pkDist-Signal-Flow-Figures.pdf`, retained without redrawing. Both are source-checked against commit `b9e6905` and build `2026-11-14 22:28:16`.

{{FLOW_FIGURES}}

## Read the editor at a glance

The available editor capture below is from build `2026-11-14 17:19:25`, not the pinned `22:28:16` build. It is included to orient the reader to the control groups and graphs, not as evidence that the final build was visually checked. A screenshot captured from the pinned build is still needed before a release edition.

{{GUI_OVERVIEW}}

The top row contains the product title and **Plugin On**. The long **Dry/Wet** slider controls the final blend. The six stage panels are Linear, Exponential/Log, Polynomial, Sinusoid, Clipping, and Filter (Low Pass); Clipping and Filter share the right-hand column. Each panel has its stage controls, an **Active** switch, and stage-specific **Reset** and **Rand** buttons. The lower panel holds global processing switches, Stage Order, Level Independence, and preset actions.

The **Transfer Curve** graph samples the prepared static curve at 513 evenly spaced input values from −1 to +1. Its horizontal axis is input amplitude; it does not display a time waveform. It includes the curve’s static per-stage/final normalizers, but does not apply the Level Independence detector, the RMS output gain, DC-removal state, or Dry/Wet blend. [PluginEditor.cpp, lines 494–503] [TransferCurve.h, lines 567–575]

The **Sine Response** graph uses a separate, full-scale sine input with two cycles over its horizontal time axis, warms its private kernel, and captures 513 output samples after settling. It processes the requested curve with Dry/Wet, Level Independence, RMS gain, optional DC removal, and the selected oversampling mode. It is therefore a processed test waveform, not a plot of the external audio currently connected to the plug-in. [SineResponseWorker.cpp, lines 111–158] [SineResponseWorker.cpp, lines 160–201]

## Five-minute first session

1. Insert pkDist after a test oscillator or signal generator. Use a sine wave at **440 Hz** with a **0.5 peak** level. In a patch or test host, set that amplitude explicitly rather than relying on a track fader position.
2. Turn **Plugin On** on and set **Dry/Wet** to `1.00`. Turn **Oversampling 4x**, both curve-normalization switches, **RMS Level Compensation**, **Remove DC**, and Level Independence off/minimum. Leave the default Stage Order `LEPSCF`.
3. Leave only **Linear → Active** on. Turn the other five stage Active switches off. Set **Position** to `0.65` and **Deviation** to `0.55`; leave `# of Segments` and `Max Deviation` at their reset values.
4. Watch the **Transfer Curve** bend around the knee. Because the input sine peaks at 0.5, its live samples occupy only the shaded −0.5 to +0.5 portion of the curve’s full −1 to +1 horizontal range. The **Sine Response** graph still renders its own full-scale two-cycle input. Listen for the new harmonics caused by the bent transfer; this is a code-based expectation, not a host listening result.
5. Lower Dry/Wet to about `0.25`, keep the same curve settings, and replace the test oscillator with a musical signal. Compare the mostly dry sound with the fully processed sound by moving Dry/Wet, then restore the amount you prefer.

This session can be reproduced without randomization. The four Linear sliders are host parameters; the default mode is the two-segment knee. The exercise’s graph and listening descriptions are derived from the DSP implementation. Max listening has not been performed for this manual draft.

## Host checks needed before final release

- **Current-build screenshot:** replace the orientation screenshot with a capture whose editor build line reads `2026-11-14 22:28:16`.
- **Max parameter listing and numbering:** insert the installed VST3 in a fresh `vst~` object; send `params`, record all rows and their one-based numbers, and check whether the standard `Bypass` adapter appears as a separate row. Compare names with the registration list in Section 2.
- **Max Plugin On / Bypass polarity:** with Dry/Wet set to a non-default value such as `0.37`, set Plugin On to host value `1` and then `0`; verify audio processing toggles while Dry/Wet remains `0.37`. If a separate Bypass row is exposed, set it to `1` and `0` and verify it maps inversely to Plugin On.
- **Max listening:** complete Tutorials 1–4 with the listed signals and settings. In particular, listen to the three Freq Scaling values, the two Stage Orders, and quiet/loud Level Independence with RMS compensation first off and then on. Record actual listening observations; the manual currently labels its plots and predictions as code-derived.
- **Ableton Live:** install the ARM64 bundle, enable VST3 in Preferences, let Live scan, insert it on an audio track, check parameter automation and host bypass, save/close/reopen a Set, and confirm session recall. This is a separate host check from Max.
- **Windows:** wait for a verified Windows build and install path before adding Windows-specific instructions.

# 2. Reference Manual

## How to read the entries

**Default** is the native value loaded by a fresh processor. **Range** is the parameter’s native DSP range and unit; a Max or VST host generally sends a normalized value from `0` to `1`, which JUCE maps to that native range. **Host name** is the host-visible parameter name from the pinned registration list. GUI labels are shown exactly as they appear in the editor. The current registration has 40 APVTS parameters in fixed order; the standard VST3 `Bypass` adapter is separate from those APVTS entries. Max’s displayed numbering and whether it shows that adapter separately have not been host-verified. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 291–361]

## Global header and Dry/Wet

### Plugin On

**Default:** On. **Range:** Boolean; Off/On. **Host name:** `Plugin On` (the standard host adapter is named `Bypass`). Plugin On enables the pkDist processing path; Off passes the audio buffer through dry and preserves the Dry/Wet setting. The standard Bypass adapter uses opposite polarity: Bypass on means Plugin On off. Max and Live synchronization for this pinned build still requires host verification. [PluginProcessor.cpp, lines 149–175] [PluginProcessor.cpp, lines 435–438]

### Build timestamp

This is a display-only build identifier, not a parameter. Confirm it against the build you installed; the manual documents `2026-11-14 22:28:16`.

### Dry/Wet

**Default:** `0.00` (fully dry). **Range:** `0.00–1.00`, linear mix. **Host name:** `Dry/Wet`. At zero, output is the aligned original signal; at one, it is the processed wet output. Intermediate settings use `dry + amount × (wet − dry)`. The plotted Transfer Curve is independent of this control; Sine Response includes it. [PluginProcessor.cpp, lines 293–294] [PkDistDspKernel.cpp, lines 689–697]

## Linear

Linear has two modes. The default **two-segment** mode connects `(−1,−1)` to a movable knee and then to `(1,1)`. Position chooses the knee’s input coordinate and Deviation changes its output height. Position maps native `0–1` to input `−1–+1`; zero deviation is the identity curve. [TransferCurve.h, lines 355–402]

Changing **Position** or **Deviation** returns the stage to two-segment mode. Changing **# of Segments** or **Max Deviation**, or using **Rand**, selects random mode. Random mode places evenly spaced interior breakpoints and offsets each with one of seven stored fractions times Max Deviation; the endpoints remain at −1 and +1. A segment count of 3 uses two interior fractions; a count of 8 uses all seven. Those controls can request a new random shape, so a preset is the way to recall the exact same generated curve. [PluginProcessor.cpp, lines 741–768] [TransferCurve.h, lines 404–427]

- **Position** — Knee location on the input axis. **Default:** `0.500`. **Range:** `0.001–0.999`, normalized position. **Host name:** `Linear - Position`.
- **Deviation** — Signed vertical displacement of the knee. **Default:** `0.000`. **Range:** `−1.000–+1.000`, curve amplitude. **Host name:** `Linear - Deviation`.
- **# of Segments** — Number of straight segments in random mode. **Default:** `3`. **Range:** `3–8`, integer segments. **Host name:** `Linear - # of Segments`.
- **Max Deviation** — Maximum magnitude used to scale each stored random fraction. **Default:** `0.000`. **Range:** `0.000–1.000`, curve amplitude. **Host name:** `Linear - Max Deviation`.
- **Active** — Includes or bypasses the Linear stage. **Default:** On. **Range:** Boolean. **Host name:** `Linear - Active`.
- **Reset** — Restores Position `0.500`, Deviation `0.000`, 3 segments, Max Deviation `0.000`, two-segment mode, and zero random fractions.
- **Rand** — Randomizes the four visible Linear controls and generates seven signed deviation fractions. **Active** is unchanged.

For a worked comparison of Position, Deviation, segment count, Max Deviation, and exact random-shape recall, see [Tutorial 1](#tutorial-1-linear-shaping-and-repeatable-random-curves).

## Exponential/Log

The section heading is **Exponential/Log**; its final slider label is **Exp/Log**. Single Curve bends the whole normalized interval. Split Curve bends upper and lower halves separately; Upper Half Reversal and Lower Half Reversal alter the direction of the corresponding half’s bend. The signed Single and Split amounts weight their relative contribution, while Exp/Log blends the exponential and logarithmic forms. Zero bend is linear. Samples outside −1 to +1 pass through this stage unchanged. [TransferCurve.h, lines 313–347] [TransferCurve.h, lines 439–453]

- **Single Curve** — Whole-range bend amount. **Default:** `0.00`. **Range:** `−20.00–+20.00`, dimensionless bend. **Host name:** `E/L - Single Curve`.
- **Split Curve** — Bend amount for the two halves. **Default:** `0.00`. **Range:** `−20.00–+20.00`, dimensionless bend. **Host name:** `E/L - Split Curve`.
- **Upper Half Reversal** — Changes the upper-half bend direction. **Default:** `0.00`. **Range:** `0.00–1.00`, normalized. **Host name:** `E/L - Upper Half Reversal`.
- **Lower Half Reversal** — Changes the lower-half bend direction. **Default:** `0.00`. **Range:** `0.00–1.00`, normalized. **Host name:** `E/L - Lower Half Reversal`.
- **Exp/Log** — Blend from the exponential shape toward the logarithmic shape. **Default:** `0% Log`. **Range:** `0–100%`, normalized mix. **Host name:** `E/L - Exp/Log`.
- **Active** — Includes or bypasses the stage. **Default:** On. **Range:** Boolean. **Host name:** `E/L - Active`.
- **Reset** — Sets all five curve sliders to zero; Active is unchanged.
- **Rand** — Randomizes the five curve sliders; Active is unchanged.

## Polynomial

The stage evaluates `a1·x + a2·x² + a3·x³ + a4·x⁴ + a5·x⁵`. The first-order term sets the base slope; the remaining signed coefficients add even- and odd-order curvature. Defaults therefore produce the identity line. It receives the output of whichever stage precedes it in Stage Order. [TransferCurve.h, lines 455–462] [TransferCurve.h, lines 535–558]

- **1st Order** — First-order coefficient. **Default:** `1.00`. **Range:** `−1.00–+1.00`, coefficient. **Host name:** `Polynomial - 1st Order`.
- **2nd Order** — Second-order coefficient. **Default:** `0.00`. **Range:** `−1.00–+1.00`, coefficient. **Host name:** `Polynomial - 2nd Order`.
- **3rd Order** — Third-order coefficient. **Default:** `0.00`. **Range:** `−1.00–+1.00`, coefficient. **Host name:** `Polynomial - 3rd Order`.
- **4th Order** — Fourth-order coefficient. **Default:** `0.00`. **Range:** `−1.00–+1.00`, coefficient. **Host name:** `Polynomial - 4th Order`.
- **5th Order** — Fifth-order coefficient. **Default:** `0.00`. **Range:** `−1.00–+1.00`, coefficient. **Host name:** `Polynomial - 5th Order`.
- **Active** — Includes or bypasses the stage. **Default:** On. **Range:** Boolean. **Host name:** `Polynomial - Active`.
- **Reset** — Restores first order to `1.00` and the other coefficients to `0.00`; Active is unchanged.
- **Rand** — Randomizes the five coefficients; Active is unchanged.

## Sinusoid

The stage adds a sinusoidal contribution to its input. At neutral scaling it computes `x + Depth × sin(π × C × x + Phase)`, where `C` is # of Cycles. The cycles count across the Transfer Curve’s **input-amplitude axis from −1 to +1**. Moving left to right across that axis advances the phase; it does not mean the external audio signal has traversed time. The separate Sine Response graph uses a two-cycle full-scale sine as its own time-domain test input. [TransferCurve.h, lines 485–498] [SineResponseWorker.cpp, lines 132–176]

Both the GUI thumb and the host’s normalized `0–1` value use the parameter’s logarithmic mapping to the native `0.1–100` cycle range. The displayed/editable value remains in cycles. A thumb halfway along its track, or normalized host value `0.5`, maps to the geometric midpoint, about `3.16` cycles—not the arithmetic midpoint `50.05`. [PluginProcessor.cpp, lines 280–289] [PluginProcessor.cpp, lines 315–322] [PluginEditor.cpp, lines 694–747]

Freq Scaling redistributes a fixed total cycle count along the input axis while keeping phase anchored at x=0. At `+1`, a two-cycle curve places roughly 1½ cycles in the left half and ½ in the right; at `−1`, that split reverses. At zero, one cycle lies in each half. Depth Scaling varies the amplitude of the added sine toward one edge; it does not scale the direct `x` term. Outside ±1, the local depth and cycle density hold their nearest endpoint values while the phase extends continuously. [TransferCurve.h, lines 464–498]

- **Depth** — Base amplitude of the sinusoidal contribution. **Default:** `0.00`. **Range:** `0.00–1.00`, curve amplitude. **Host name:** `Sinusoid - Depth`.
- **# of Cycles** — Cycles across the complete −1…+1 input-amplitude axis. **Default:** `0.1`. **Range:** `0.1–100`, cycles; GUI travel linear, normalized host mapping logarithmic. **Host name:** `Sinusoid - # of Cycles`.
- **Phase** — Phase offset. **Default:** `0`. **Range:** `0–180`, degrees. **Host name:** `Sinusoid - Phase`.
- **Depth Scaling** — Edge-dependent multiplier on the sine contribution. **Default:** `0.00`. **Range:** `−1.00–+1.00`, normalized scaling. **Host name:** `Sinusoid - Depth Scaling`.
- **Freq Scaling** — Edge-dependent redistribution of cycle density. **Default:** `0.00`. **Range:** `−1.00–+1.00`, normalized scaling. **Host name:** `Sinusoid - Freq Scaling`.
- **Active** — Includes or bypasses the stage. **Default:** On. **Range:** Boolean. **Host name:** `Sinusoid - Active`.
- **Reset** — Restores Depth to `0`, # of Cycles to `0.1`, Phase and both scaling controls to `0`; Active is unchanged.
- **Rand** — Randomizes the five Sinusoid controls; Active is unchanged.

See [Tutorial 2](#tutorial-2-sinusoid-cycle-redistribution) for matched plots at Freq Scaling `−1`, `0`, and `+1`.

## Clipping

Clip Amount crossfades the current signal toward a hard-clamped signal. Its audible blend is the square root of the control, making small settings responsive. Clip Threshold moves the clamp from ±1 toward ±0.05 as the slider increases. At Clip Amount zero, the stage is the identity. [TransferCurve.h, lines 500–508]

- **Clip Amount** — Blend toward the hard-clamped signal. **Default:** `0.00`. **Range:** `0.00–1.00`, normalized amount. **Host name:** `Clipping - Clip Amount`.
- **Clip Threshold** — Clamp limit mapping. **Default:** `0.00`. **Range:** `0.00–1.00`, normalized; resulting limit is `1 − 0.95 × value`. **Host name:** `Clipping - Clip Threshold`.
- **Active** — Includes or bypasses the stage. **Default:** On. **Range:** Boolean. **Host name:** `Clipping - Active`.
- **Reset** — Restores both clipping controls to `0`; Active is unchanged.
- **Rand** — Randomizes Clip Amount and Clip Threshold; Active is unchanged.

## Filter (Low Pass)

The stateful Low Pass Filter is the sixth reorderable stage. Cutoff is in Hz and uses logarithmic GUI and host mappings. Slope chooses a Butterworth order in 6 dB/octave increments. Its static transfer-curve graph uses unity response for this stateful stage; the Sine Response and live audio run the actual filter. The filter advances internal state even when inactive, but its output is passed through unless Active is on. [PluginEditor.cpp, lines 189–222] [TransferCurve.h, lines 520–533] [PkDistDspKernel.cpp, lines 129–138]

- **Cutoff** — Low-pass corner frequency. **Default:** `20.0 kHz` (`20000 Hz`). **Range:** `20 Hz–20 kHz`, logarithmic. **Host name:** `Filter - Cutoff`.
- **Slope** — Low-pass slope/order. **Default:** `6 dB/oct`. **Range:** `6–48 dB/oct`, steps of 6. **Host name:** `Filter - Slope`.
- **Active** — Uses the filter output in the chain. **Default:** Off. **Range:** Boolean. **Host name:** `Filter - Active`.
- **Reset** — Restores Cutoff to `20 kHz` and Slope to `6 dB/oct`; Active is unchanged.
- **Rand** — Randomizes Cutoff and Slope; Active is unchanged.

## Stage behavior and stage actions

All stages take the previous stage’s output, so reordering non-commuting stages changes the curve. The six Active switches are independent Boolean host parameters. Turning a stage off does not change its settings. For the Low Pass Filter, the kernel continues to run the filter state while selecting the unfiltered signal when inactive; this keeps the filter warm for reactivation. [TransferCurve.h, lines 535–558] [PkDistDspKernel.cpp, lines 127–143]

Each panel’s **Reset** restores only its curve controls; it does not turn Active on/off. The Linear Reset also restores the manual two-segment mode and clears the seven random fractions. Each panel’s **Rand** randomizes only that stage’s controls, with Linear also generating its hidden random shape. The six Active switches are not randomized. [PluginEditor.cpp, lines 1082–1117] [PluginEditor.cpp, lines 1125–1199]

**Reset All Stages** restores the 23 visible stage sliders (19 non-Linear and four Linear) and Linear’s manual state. It leaves Active switches, Stage Order, Dry/Wet, Plugin On, global processing options, and Level Independence untouched. **Randomize All Stages** randomizes those stage sliders and Linear deviations as one worker-visible batch; it likewise leaves those other controls untouched. [PluginEditor.cpp, lines 1202–1227]

## Global processing options

- **Oversampling 4x** — **Default:** Off. **Range:** Boolean. **Host name:** `Oversampling 4x`. When enabled, a second wet curve path runs at four times the host rate and is crossfaded with the normal-rate path. The 4× path remains active through the switch-off fade. It adds fixed latency that the kernel aligns across dry, normal-rate wet, and detector gain. [PluginProcessor.cpp, lines 329–329] [PkDistDspKernel.cpp, lines 208–249] [PkDistDspKernel.cpp, lines 477–570]
- **Normalize Final TC** — **Default:** Off. **Range:** Boolean. **Host name:** `Normalize Final TC`. Adds an affine map after the complete ordered transfer curve, including any enabled per-stage maps. It is curve normalization, not output loudness compensation. [PluginProcessor.cpp, lines 330–331] [TransferCurve.h, lines 567–575]
- **Normalize Multiple TC Stages** — **Default:** Off. **Range:** Boolean. **Host name:** `Normalize Multiple TC Stages`. Applies a prepared affine map after each active Polynomial, Sinusoid, and Clipping stage. It has no separate map for Linear, Exponential/Log, or the Low Pass Filter. [PkDistDspKernel.cpp, lines 141–149]
- **RMS Level Compensation** — **Default:** Off. **Range:** Boolean. **Host name:** `RMS Level Compensation`. Enables a worker-rendered static gain intended to match the complete wet reference RMS to the dry reference. The reference includes Level Independence, DC-removal setting, and oversampling, but not the final Dry/Wet mix. The result is smoothed and is accepted only for its matching parameter generation. [PkDistDspKernel.cpp, lines 790–890] [PluginProcessor.cpp, lines 463–475]
- **Remove DC** — **Default:** Off. **Range:** Boolean mix, `0–1`. **Host name:** `Remove DC`. Crossfades the processed path toward a first-order 5 Hz high-pass before the Dry/Wet blend. It can also affect very low frequencies. [PluginEditor.cpp, lines 950–962] [PkDistDspKernel.cpp, lines 689–697]
- **DSP Load** — Display-only percentage of the measured audio callback time relative to the block duration, smoothed for readability. If curve-normalization preparation detects a non-finite range, the display can instead read `TC normalization fallback`. It is not a parameter and does not control processing. [PluginProcessor.cpp, lines 504–515] [PluginEditor.cpp, lines 1040–1063]

Curve normalization reshapes the curve’s output range. RMS Level Compensation multiplies the complete wet path after undoing dynamic Level Independence gain. Because the two controls solve different problems, compare them separately: see [Tutorial 4](#tutorial-4-level-independence-and-rms-compensation).

## Stage Order

The editor shows a six-letter order, default `LEPSCF`. **Reset Order** restores it. **Rand Order** chooses a different valid permutation. Typing a complete six-letter permutation applies it as one change; host changes use one stepped parameter. Selecting a stage already in a position is a no-op for the GUI’s swap semantics; selecting a different stage swaps it with that stage’s current position. The packed DSP order always contains one of each stage. [PluginProcessor.cpp, lines 578–603] [PluginEditor.cpp, lines 1821–1840]

The one VST3 parameter `Stage Order` has 720 steps, native integer indices `0–719`. The source enumerates permutations in `L,E,P,S,C,F` order: index `0` is `LEPSCF`, `1` is `LEPSFC`, and `719` is `FCSPEL`. Host normalized value `v` decodes as `round(clamp(v,0,1) × 719)`; native index `i` encodes as `i/719`. For example, index `422` encodes as about `0.586926287` and decodes to `SPCELF`. [TransferCurve.h, lines 40–59] [TransferCurve.h, lines 193–228] [PluginProcessor.cpp, lines 334–356]

If the host supports text formatting, it can display the six-letter string. Max sends normalized numbers, so enter `422/719` (about `0.586926287`) to select index 422. A concrete Max workflow for locating and setting the actual row is in “Host automation and parameter names.”

## Level Independence

The first slider is named **Compansion Ratio** in the GUI. It stores a normalized value `d` from 0 to 1 and displays the corresponding ratio from 1:1 to 32:1 using `2^(2d³ + 3d²)`. At minimum, the detector gain is unity. As the ratio rises, the detector raises below-full-scale wet input before the curve, then divides the processed signal by the matching delayed gain afterward. This reduces how strongly the curve’s response changes with input level; it is not a compressor placed after the distortion. [Compansion.h, lines 34–47] [Compansion.h, lines 106–138] [PkDistDspKernel.cpp, lines 447–475] [PkDistDspKernel.cpp, lines 665–687]

- **Compansion Ratio** — **Default:** `1:1`. **Range:** `1:1–32:1` displayed; stored `0–1` normalized control. **Host name:** `LI - Compansion Ratio`.
- **Attack** — Envelope rise time. **Default:** `5 ms`. **Range:** `1–1000 ms`, logarithmic GUI and host mapping. **Host name:** `LI - Attack`.
- **Release** — Envelope fall time. **Default:** `150 ms`. **Range:** `1–1000 ms`, logarithmic GUI and host mapping. **Host name:** `LI - Release`. Release is constrained to be at least Attack. [PluginProcessor.cpp, lines 357–360] [PluginEditor.cpp, lines 835–869] [PluginProcessor.cpp, lines 771–798]

Level Independence and RMS Level Compensation interact because the RMS reference renders the wet path using the current LI settings. Hold RMS off when first comparing quiet and loud signals; enable RMS afterward to hear the separate static output-level correction. See [Tutorial 4](#tutorial-4-level-independence-and-rms-compensation).

## Presets: Save Preset and Load Preset

The buttons save and load `.pkdist` files. A version 1 UTF-8 XML preset stores one native value per current registered parameter, using the exact host-visible name in each `PARAM` `id`. It also stores `<linearDeviations mode="random">` or `mode="twoSegment"` and all seven signed double fractions at round-trip precision. Stage Order is saved as one native integer index. This preserves the actual Linear random shape, not merely the sliders that describe it. [PluginProcessor.cpp, lines 1513–1557]

On load, pkDist parses and validates the whole file before applying it: current names must be present exactly once, values must be finite/in-range/legal, Stage Order must be an integer from 0 through 719, Attack/Release must satisfy Release ≥ Attack, and all seven deviations and a valid Linear mode must be present. An invalid file leaves the running state intact. The accepted state is then applied through the same state-restore path that updates APVTS, GUI, and DSP. [PluginProcessor.cpp, lines 1560–1733]

The two file dialogs share a remembered last-successful folder in pkDist’s per-user JUCE preferences. On first use, or if that folder is missing, the dialog starts on the Desktop. A folder is remembered only after a successful save or load. [PluginEditor.cpp, lines 23–58] [PluginEditor.cpp, lines 1247–1320]

Preset files and host session state are related but distinct. A `.pkdist` file is an explicit user-managed XML file. A host session stores JUCE’s binary-wrapped APVTS state and pkDist’s extra Linear mode/deviation and stage-order metadata through `getStateInformation()` and `setStateInformation()`. Both restore routes keep exact deviation state, but the host session remains the host’s project-level recall mechanism. [PluginProcessor.cpp, lines 1341–1376] [PluginProcessor.cpp, lines 1378–1511]

## Host automation and parameter names

Each APVTS parameter has a stable internal ID used by JUCE sessions, while the VST3 host sees its registered display name. The registration sequence is fixed in `createParameterLayout()` and currently contains 40 APVTS parameters. The separate standard VST3 `Bypass` adapter has inverse polarity to `Plugin On`; whether Max includes it as a separate parameter row is not yet verified. Do not assume a Max row number until querying the installed build. [PluginProcessor.cpp, lines 263–361] [PluginProcessor.cpp, lines 414–417]

Code-defined APVTS order (expected host order, subject to the Max check in Section 1):

1. `Dry/Wet`
2. `Linear - Position`
3. `Linear - Deviation`
4. `Linear - # of Segments`
5. `Linear - Max Deviation`
6. `Linear - Active`
7. `E/L - Single Curve`
8. `E/L - Split Curve`
9. `E/L - Upper Half Reversal`
10. `E/L - Lower Half Reversal`
11. `E/L - Exp/Log`
12. `E/L - Active`
13. `Polynomial - 1st Order`
14. `Polynomial - 2nd Order`
15. `Polynomial - 3rd Order`
16. `Polynomial - 4th Order`
17. `Polynomial - 5th Order`
18. `Polynomial - Active`
19. `Sinusoid - Depth`
20. `Sinusoid - # of Cycles`
21. `Sinusoid - Phase`
22. `Sinusoid - Depth Scaling`
23. `Sinusoid - Freq Scaling`
24. `Sinusoid - Active`
25. `Clipping - Clip Amount`
26. `Clipping - Clip Threshold`
27. `Clipping - Active`
28. `Filter - Cutoff`
29. `Filter - Slope`
30. `Filter - Active`
31. `Oversampling 4x`
32. `Normalize Final TC`
33. `Normalize Multiple TC Stages`
34. `RMS Level Compensation`
35. `Remove DC`
36. `Stage Order`
37. `LI - Compansion Ratio`
38. `LI - Attack`
39. `LI - Release`
40. `Plugin On`

In Max, create or open a `vst~` object, load pkDist, send it `params`, and record the names and one-based rows from the parameter-list outlet. Then send a two-item list `[row] [normalized value]` to set a control; the host value is 0–1, not the native unit. For example, find the row printed beside `Sinusoid - Freq Scaling` and send `[that row] 1.` to reach native `+1`. Query that row with `get [row]` and confirm the editor displays `1.00`. Max also accepts parameter names in `get`/set messages, but the exact name quoting for names containing spaces or `#` and the presence/numbering of Bypass need confirmation in the installed Max version. Cycling ’74 documents `params`, one-based numbered list assignment, and normalized `get` values. [Cycling ’74, `mcs.vst~` reference](https://docs.cycling74.com/reference/mcs.vst~)

For Stage Order, locate the `Stage Order` row, then send normalized value `0.586926287` to select index 422; the corresponding six-letter order is `SPCELF`. Query the value again and check that the editor displays the same order. Max listing and both the parameter row and formatted string behavior remain to be verified in Max.

## Graphs and diagnostic readouts

The left graph uses input amplitude `−1…+1` as its horizontal axis and static transfer output vertically. The right graph uses normalized time `0…1` horizontally across its own full-scale two-cycle test sine, with the complete processed output vertically. Both axes’ vertical plot scale is fixed to `−1.5…+1.5`; the x-axis labels differ because one is amplitude and the other is time. Dry/Wet changes the Sine Response but not the Transfer Curve. [PluginEditor.cpp, lines 494–513] [PluginEditor.cpp, lines 567–605]

# 3. Tutorials

The examples below specify code-derived settings and graph expectations. No Max or Ableton listening check has been performed for this manual. Use the steps to verify the predicted sound in Max before treating any listening description as a host-tested result.

## Tutorial 1: Linear shaping and repeatable random curves

**Signal:** 440 Hz sine at 0.5 peak. **Starting state:** Plugin On; Dry/Wet 1.00; Linear active; all other stages inactive; Stage Order `LEPSCF`; Oversampling 4x, Normalize Final TC, Normalize Multiple TC Stages, RMS Level Compensation, Remove DC off; Level Independence 1:1. The Transfer Curve is static and shows −1…+1, while this external sine visits only −0.5…+0.5 of that range.

| Control | Initial value |
| --- | ---: |
| Position / Deviation | 0.500 / 0.000 |
| # of Segments / Max Deviation | 3 / 0.000 |
| Dry/Wet | 1.00 |
| Other stages and global options | Off, except Linear Active |

1. Hold Position at `0.500`; sweep Deviation from `−0.60` through `0` to `+0.60`. The Transfer Curve shows the knee moving vertically while remaining at the center input. The Sine Response should acquire additional harmonics as the mapping bends. This is a DSP prediction; verify its audibility in Max.
2. Hold Deviation at `+0.60`; move Position from `0.35` to `0.70`. The knee shifts right along the input-amplitude axis. The output curve is piecewise linear between endpoints and knee; the Sine Response changes because the sine spends different portions of its cycle on each slope.
3. Set `# of Segments` to `6` and `Max Deviation` to `0.40`. These edits select random mode and request a generated set of seven signed fractions. Only the first five are used at six segments. Press **Save Preset**.
4. Change Max Deviation, save a second file if desired, then **Load Preset** the first file. The saved mode and all seven fractions should return exactly, restoring the same Transfer Curve. The XML stores the real deviations at double round-trip precision, which is why a parameter-only recall would be insufficient.

## Tutorial 2: Sinusoid cycle redistribution

**Signal:** external 440 Hz sine at **0.5 peak**. That signal visits only **−0.5 to +0.5** on the Transfer Curve’s complete **−1 to +1 input-amplitude axis**. Sine Response does not use that external test signal; its worker renders its own full-scale sine with two cycles over time. [SineResponseWorker.cpp, lines 132–176]

| Setting | Value |
| --- | --- |
| Plugin On / Dry/Wet | On / 1.00 |
| Active stages | Sinusoid only |
| Depth / # of Cycles / Phase | 0.65 / 2 / 0° |
| Depth Scaling | 0 |
| Freq Scaling comparisons | −1, then 0, then +1 |
| Oversampling / curve normalizers / RMS / DC | Off |
| Level Independence | 1:1 |

At Freq Scaling `0`, one of the two cycles lies in each half of the input axis. At `+1`, about 1½ cycles lie in the left half and ½ in the right. At `−1`, that distribution reverses. Total phase advance across −1…+1 remains two cycles, and the phase offset remains anchored at input `x=0`. The figure below is calculated from the pinned sinusoid formula. All panels share identical axes, the gray band marks the external test sine’s −0.5…+0.5 input range, and the dotted line is `y=x`. It is not a Max screenshot. [TransferCurve.h, lines 473–498]

{{SINUSOID_PLOTS}}

1. Keep # of Cycles at `2`, Phase at `0`, and Depth Scaling at `0`. Compare Freq Scaling `0`, `+1`, and `−1`. Watch the transfer curve’s sine ripple bunch toward the corresponding end of the input axis. Listen for a change in the harmonic pattern; exact subjective descriptions await the Max check.
2. Return Freq Scaling to `0`. Enter or select # of Cycles values `1` and `4` while keeping Depth at `0.65`. The ripple count across the full Transfer Curve should change from one to four. Both the GUI thumb travel and host normalized values are logarithmic, so equal thumb or host-value steps do not produce equal cycle increments.
3. Turn on the Transfer Curve plot’s −0.5…+0.5 marker when reproducing this exercise in a custom plot, or use the shading in this code-derived figure. The full curve is still sampled across −1…+1.

## Tutorial 3: Stage Order changes the interaction

**Signal:** 440 Hz sine at 0.7 peak, followed by a short percussive or guitar signal for listening. Use Dry/Wet 1.00, Plugin On, all normalizations/RMS/DC/oversampling off, and Level Independence 1:1. Keep only Polynomial and Clipping Active. Set Polynomial 1st Order `1.00`, 2nd Order `0.70`, and all higher terms `0.00`; set Clip Amount `1.00`, Clip Threshold `0.60` (clamp level ±0.43).

1. Set Stage Order to `LEPSCF`: Polynomial precedes Clipping; Linear, Exponential/Log, Sinusoid, and Filter remain inactive.
2. Keep every parameter fixed and set Stage Order to `LECSPF`, which swaps only the Polynomial and Clipping positions: Clipping now precedes Polynomial. The two functions do not commute: in the first order, the polynomial’s curved output is clamped; in the reverse order, the input is clamped before the polynomial curves it. Compare the Transfer Curve and Sine Response, then listen to the same sine and musical phrase at matched input level.
3. Restore `LEPSCF` with **Reset Order** after the comparison.

The changed curves are implied by the code’s ordered stage loop and the polynomial/clipping equations. Listening results have not been checked in Max. [PkDistDspKernel.cpp, lines 127–149] [TransferCurve.h, lines 455–462] [TransferCurve.h, lines 500–508]

## Tutorial 4: Level Independence and RMS compensation

**Signal:** a 1 kHz sine at two calibrated levels, first 0.05 peak (about −26 dBFS) and then 0.50 peak (about −6 dBFS). Use a clipping curve so changes in drive are easy to see: Clip Amount `1.00`, Clip Threshold `0.50`; only Clipping Active. Dry/Wet `1.00`, Plugin On, oversampling and both transfer-curve normalizers off, Remove DC off. Set Attack `10 ms`, Release `100 ms` and wait at least five Release times after each level change before judging steady behavior.

1. Set Compansion Ratio to `1:1`, RMS Level Compensation off. Alternate quiet and loud input. The quiet signal drives the curve less strongly; expect less clipping. Keep levels and all other controls fixed between comparisons.
2. Raise Compansion Ratio to `8:1` by editing the displayed ratio. The envelope increases wet-path drive below full scale; the same gain is undone after the curve. A nonlinear curve therefore reacts more consistently across input levels, though the output is not guaranteed identical because clipping is nonlinear and the detector has Attack/Release dynamics.
3. Hold the ratio and all other settings fixed. Turn on RMS Level Compensation and wait for the worker result to settle. This applies a static gain calculated from a deterministic multi-level reference to match average wet RMS; it does not replace the time-varying LI envelope. Compare the output level and listen for the distinction.

The first two comparisons isolate Level Independence because RMS stays off. The last step introduces RMS separately. The exact output levels are code-dependent but host listening is still required. [Compansion.h, lines 106–138] [PkDistDspKernel.cpp, lines 447–475] [PkDistDspKernel.cpp, lines 665–688] [PkDistDspKernel.cpp, lines 790–890]

# 4. Inner Workings

All source references in this section refer to Git commit `b9e6905`. The corresponding VST3 build identifier is `2026-11-14 22:28:16`.

## 4.1 What Max loads

### A plug-in is a hosted object

Max is the host application: it owns the patch, audio engine, and user interface, and asks a plug-in to process audio as part of that engine. A VST3 is the binary plug-in format and host protocol used here. It lets Max discover a component, instantiate it, ask what buses and parameters it supports, call it with audio blocks, and save/restore its state. CMake declares a VST3 product named pkDist and JUCE supplies the wrapper that translates VST3 calls into the C++ callbacks in `PkDistAudioProcessor`. [CMakeLists.txt, lines 10–22] [PluginProcessor.cpp, lines 1736–1743]

The host begins by asking the plug-in factory for an instance. JUCE calls `createPluginFilter()`, which constructs `PkDistAudioProcessor`. That processor is the long-lived object for one plug-in instance: it registers parameters, owns the live DSP kernel and background worker, answers host callbacks, and can create an optional editor. [PluginProcessor.cpp, lines 178–188] [PluginProcessor.cpp, lines 1736–1743]

### Callback, buffer, and block

A **callback** is a function the host calls when a particular event happens. The host calls `prepareToPlay()` when the sample rate and maximum block size are known, `processBlock()` whenever the next audio block is ready, and `releaseResources()` when playback stops or the device configuration changes. Those names are JUCE’s lifecycle hooks; the plug-in does not choose their schedule. [PluginProcessor.h, lines 45–54] [PluginProcessor.cpp, lines 364–399]

An **audio buffer** is the block of sample arrays passed by the host. In stereo it contains one array per channel; the same sample index across arrays is one time frame. `processBlock()` receives that mutable buffer and writes processed samples back into it. A **block** is the host’s chunk of consecutive frames; it is the unit of the callback, even though the DSP computes many operations one sample at a time. [PluginProcessor.cpp, lines 420–438] [PluginProcessor.cpp, lines 496–502]

`prepareToPlay()` configures sample-rate-dependent state and preallocates the kernel’s scratch buffers, oversamplers, and alignment delays. It reports the kernel’s fixed latency to the host so the host can compensate other tracks. If the host changes sample rate or block size, it can call this again. [PluginProcessor.cpp, lines 364–390] [PkDistDspKernel.cpp, lines 163–249]

The host may create or close the editor independently. `createEditor()` returns a `PkDistAudioProcessorEditor` tied to the processor, but the editor is not the sound engine. Closing the window does not discard the processor’s parameters or audio state; reopening creates another view of the existing processor instance. [PluginProcessor.h, lines 56–61] [PluginProcessor.cpp, lines 1270–1279]

## 4.2 The main pkDist objects

### `PkDistAudioProcessor`

`PkDistAudioProcessor` is the JUCE `AudioProcessor` subclass. Think of it as the host-facing coordinator: it knows the parameter registry, caches atomic access to frequently read parameters, constructs the editor on demand, forwards each block to `PkDistDspKernel`, and implements session/preset serialization. It also privately inherits from JUCE’s parameter listener and thread classes so the same object can receive parameter notifications and run its background preparation loop. [PluginProcessor.h, lines 26–34] [PluginProcessor.h, lines 103–139]

### `AudioProcessorValueTreeState` (APVTS)

JUCE’s `AudioProcessorValueTreeState` is the shared parameter model. It registers named parameters with the host, stores their current values, offers atomic raw-value access for DSP-side reads, and keeps a hierarchical `ValueTree` that can be serialized. An editor attachment binds a visible slider or toggle to one APVTS parameter; the attachment sends GUI gestures into JUCE’s parameter API and reflects host automation back into the control. The APVTS is not the DSP kernel and it does not process audio. [PluginProcessor.h, lines 39–43] [PluginEditor.cpp, lines 670–691] [PluginEditor.cpp, lines 1181–1199]

The APVTS parameter value is native (for example Hz, milliseconds, or a coefficient). Hosts normally communicate a normalized 0–1 value; JUCE’s parameter range converts between that normalized coordinate and the native value. Separate IDs are the stable internal keys, while the parameter names are what hosts display. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 291–361]

### `PkDistDspKernel`

`PkDistDspKernel` owns the state that must persist between samples and blocks: parameter smoothers, filter histories, oversamplers, delay lines, the LI envelope, and DC-filter history. The processor owns one kernel for live audio. The sine-response worker and RMS-reference calculation can own separate private kernels, so their rendering never borrows or mutates the live kernel’s state. [PkDistDspKernel.h, lines 33–47] [PkDistDspKernel.h, lines 86–129] [SineResponseWorker.h, lines 53–65]

The kernel receives a `PkDistDspTargets` value snapshot at each block. It contains the selected curve parameters, worker-prepared curve maps, LI settings, Dry/Wet, RMS gain, DC mix, and oversampling flag. This explicit structure is the handoff from processor to DSP: the kernel does not query the GUI or walk the APVTS tree. [PkDistDspKernel.h, lines 18–31] [PkDistDspKernel.cpp, lines 391–416]

### Background workers

The processor’s `run()` thread coalesces curve changes, generates Linear random fractions, prepares static normalization maps, and renders the deterministic reference used for RMS Level Compensation. It publishes results as a complete versioned snapshot for the audio callback. The audio callback never waits for this work. [PluginProcessor.h, lines 116–139] [PluginProcessor.cpp, lines 1120–1264]

`SineResponseWorker` is a separate worker owned by the graph display. It receives a copy of the graph request, renders through its own kernel, and publishes a 513-sample waveform tagged with a generation number. Its short lock protects only request/result copying; the render runs outside the lock. [SineResponseWorker.h, lines 15–65] [SineResponseWorker.cpp, lines 42–105]

## 4.3 Follow one audio block

### Entry through `processBlock()`

When Max needs the next output block, it calls `PkDistAudioProcessor::processBlock()`. JUCE provides the buffer and a MIDI buffer; pkDist ignores MIDI and handles matching mono or stereo channels. The function measures callback duration for a diagnostic readout and disables denormal slow paths. [PluginProcessor.cpp, lines 420–438] [PluginProcessor.cpp, lines 496–515]

Before doing any curve work, the processor checks `Plugin On`. If it is off, it returns without changing the buffer. That is a dry passthrough and leaves Dry/Wet alone, so turning processing back on restores the previous mix setting. [PluginProcessor.cpp, lines 435–438]

### Current controls and prepared curve data are different inputs

For a normal parameter edit, `processBlock()` reads current raw parameter values into `rawSnapshot`, and separately reads the most recently published `preparedSnapshot`. The raw snapshot contains the current APVTS values and custom Linear state; the prepared snapshot contains derived affine maps, its source parameters, RMS metadata, and generation number. They serve different purposes: current controls are not themselves the prepared normalization coefficients. [PluginProcessor.cpp, lines 443–448] [PluginProcessor.cpp, lines 518–570] [PluginProcessor.cpp, lines 1013–1048]

The processor normally sends current curve parameters to the kernel while carrying the prepared snapshot beside them. It modifies the prepared copy’s filter cutoff and slope from the selected processing snapshot so filter setup follows the same chosen control set. The kernel then uses its smoothers for continuous values and the prepared snapshot for discrete stage state and curve maps. [PluginProcessor.cpp, lines 477–497] [PkDistDspKernel.cpp, lines 397–420] [PkDistDspKernel.cpp, lines 122–152]

### A concrete pending-randomization example

Press **Randomize All Stages**. The editor calls `beginRandomizationUpdate()`, changes the stage sliders through their parameter attachments, generates Linear random fractions, then calls `endRandomizationUpdate()`. The processor marks the update pending and active while the group is being changed, preventing the worker from preparing a partial mixture of old and new slider values. [PluginEditor.cpp, lines 1215–1224] [PluginProcessor.cpp, lines 682–695]

During the batch, the host may call `processBlock()` between any two messages. The processor sees `batchActive` and holds `preparedSnapshot.parameters`, the last complete curve, rather than combining some new controls with the previous random fractions. After the batch ends, it keeps holding the previous curve while the worker prepares the complete new curve. [PluginProcessor.cpp, lines 449–461]

The worker polls the atomic parameter snapshot, constructs new prepared maps if either curve-normalization mode is enabled, and computes RMS gain if RMS Level Compensation is enabled. Before publication it rechecks that the mailbox sequence has not changed, the current curve parameters still equal the source it rendered, the RMS reference settings still match, and a randomization batch has not restarted. If another edit arrived during the render, the worker discards that stale result and prepares the newer request on a later pass. [PluginProcessor.cpp, lines 1200–1263]

After publication, the audio callback accepts the new curve only when the prepared snapshot generation matches the latest submitted request and, for a randomized update, its source parameters match the current raw values. It then clears the pending flag and uses the new current controls. This check guarantees the held random curve is never assembled from mismatched slider and deviation generations; it does not mean ordinary control edits are all frozen until the worker responds. [PluginProcessor.cpp, lines 445–461]

### RMS gain generation check

RMS gain is another worker result, associated with the same requested generation. The processor starts with unity as the local normalization target. It uses the computed gain only when RMS is enabled, the request/result sequences match, and the prepared curve generation also matches the submitted sequence. If a curve update is pending or the gain belongs to another generation, it retains the kernel’s last safe normalization target. Thus a newly rendered gain cannot be paired with a different curve snapshot. [PluginProcessor.cpp, lines 463–475]

### Inside `PkDistDspKernel::process()`

`process()` receives one block of targets and advances its own DSP state. It first updates the prepared-curve transition state, sets smoothing targets, determines whether the oversampled branch is active, and splits a host block that exceeds its preallocated scratch-buffer size into chunks. These chunks preserve the same smoothers, filters, and delay histories. [PkDistDspKernel.cpp, lines 388–429]

For each input frame, the detector reads the original input. In stereo, it takes the larger absolute channel sample so both channels share one linked envelope and the stereo image does not shift. Attack and Release are milliseconds converted to per-sample coefficients. `CompansionEnvelope::nextGain()` smooths toward that linked peak and returns a positive gain; at minimum LI, it returns unity. [PkDistDspKernel.cpp, lines 430–475] [Compansion.h, lines 75–93] [Compansion.h, lines 106–138]

The original sample remains in the host buffer as the dry source. The wet copy is multiplied by the LI gain and stored in `preCompandedBuffer`. The gain itself is written to a delay line whose delay equals oversampling latency; the delayed value is kept in `compansionGainBuffers`. This lets pkDist later divide out the same gain that was applied to the matching sample, after the wet processing has incurred its latency. [PkDistDspKernel.cpp, lines 450–475] [PkDistDspKernel.cpp, lines 225–249]

### Two wet-rate branches

The normal-rate curve always evaluates the gain-adjusted wet signal. If Oversampling 4x is enabled, the kernel also upsamples that wet copy, evaluates a separate curve at four times the sample rate, and downsamples it. A smoothed `modeMix` crossfades the normal and 4× results. The 4× branch remains alive while its switch-off mix is above zero so the transition reaches a continuous endpoint. [PkDistDspKernel.cpp, lines 477–556] [PkDistDspKernel.cpp, lines 568–570] [PkDistDspKernel.cpp, lines 658–670]

The oversampler reports fixed latency during `prepare()`. The kernel delays the dry sample and normal-rate wet candidate by that amount; the 4× output carries the corresponding oversampler delay. It also aligns the LI gain by the same fixed amount. During a prepared-curve transition it uses alternate filter banks and alternate normal-rate alignment delays so the old and new complete curves can run in parallel without sharing incompatible filter histories. [PkDistDspKernel.cpp, lines 208–249] [PkDistDspKernel.cpp, lines 643–664]

### Figure 1b inside the sample loop

`evaluateChainSample()` loops over the current six-stage order. Each active memoryless stage receives the previous stage’s output. Polynomial uses its coefficient sum; Sinusoid adds the shaped sine contribution; Clipping blends toward a hard clamp. The Low Pass Filter is stateful, so the kernel processes it even while inactive to keep its history warm, but selects the unfiltered value unless its Active flag is true. [PkDistDspKernel.cpp, lines 114–155] [TransferCurve.h, lines 455–508]

When Normalize Multiple TC Stages is on, the kernel applies a prepared affine map after each active Polynomial, Sinusoid, and Clipping stage. It does not normalize after Linear or Exponential/Log, which have no separate per-stage maps, or after the Low Pass Filter. Normalize Final TC applies after every ordered stage. Figure 1b shows these two distinct insertion points. [PkDistDspKernel.cpp, lines 141–152] [TransferCurve.h, lines 710–743]

### Finish the wet path and mix

The kernel first crossfades the aligned normal-rate candidate and downsampled 4× candidate. It then divides by the time-aligned LI gain when that gain is above unity. RMS Level Compensation multiplies the resulting wet signal; while a prepared-curve transition is active, the old and new curves use their own RMS gains and are blended together. [PkDistDspKernel.cpp, lines 643–688]

Next the kernel evaluates a first-order 5 Hz DC blocker continuously and crossfades its result according to Remove DC. Finally, it blends the latency-aligned original sample with the processed wet signal using Dry/Wet, writing the result back into the host buffer. This is Figure 1a’s endpoint. [PkDistDspKernel.cpp, lines 689–697]

## 4.4 Follow one control change

### Ordinary GUI slider: Sinusoid Depth

The editor creates a `juce::Slider`, assigns the stable ID `depth`, and creates a `SliderAttachment` for the APVTS parameter with that ID. The attachment is the JUCE connection: it listens for APVTS/host updates and routes the user’s slider gesture back to the same registered parameter. The editor’s display callback formats the native value; it does not own a second DSP value. [PluginEditor.cpp, lines 694–730] [PluginEditor.cpp, lines 748–791]

The APVTS raw value is a lock-free atomic float. `processBlock()` loads it into a local parameter snapshot once per block rather than touching a GUI component. The kernel receives the copied structure and ramps continuous controls over about 20 ms, avoiding a sudden step when a user drags Depth or automation changes it. [PluginProcessor.h, lines 19–24] [PluginProcessor.cpp, lines 518–570] [PkDistDspKernel.cpp, lines 170–180] [PkDistDspKernel.cpp, lines 397–416]

Host automation joins this path at the parameter object. The host changes the parameter using a normalized value; JUCE maps it to native units, updates APVTS, and the next processor snapshot sees the new value. For controls with dependent state, APVTS also calls `parameterChanged()`. That listener runs on the thread that made the change, so it performs only short bookkeeping and leaves curve construction to the worker. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 702–769]

### Stage Order: one native parameter, one complete sequence

The host sees one stepped `Stage Order` parameter, not six independent positions. Its native integer index is decoded into a complete permutation. `parameterChanged()` updates `stageOrderPacked` once, so the audio callback reads all six stage identities from one atomic packed word. `setTransferCurveStageOrder()` also updates the normalized host parameter when a GUI action or complete text entry changes the sequence. [PluginProcessor.cpp, lines 334–356] [PluginProcessor.cpp, lines 724–735] [PluginProcessor.cpp, lines 578–603]

In the GUI, typing a six-letter order is validated as one whole permutation. The processor then publishes that full order, and a timer refreshes the visible field if the change came from the host or preset loader. This avoids six intermediate sequences that might duplicate or omit a stage. [PluginEditor.cpp, lines 1015–1038] [PluginEditor.cpp, lines 1040–1059] [PluginEditor.cpp, lines 1821–1840]

### Linear controls: parameter values plus mode and random data

Linear has four APVTS parameters but also custom state: a mode flag and seven stored random fractions. Changing Position or Deviation selects the deterministic two-segment mode. Changing # of Segments or Max Deviation selects random mode and requests fresh deviations. The editor’s Rand action changes the four visible values and publishes fractions inside a randomization batch so the worker sees one coherent result. [PluginProcessor.cpp, lines 741–768] [PluginEditor.cpp, lines 1082–1095] [PluginEditor.cpp, lines 1125–1133]

The fractions are doubles stored as packed bit patterns in lock-free integer atomics. A sequence counter marks a write in progress; the reader accepts the seven values only when the sequence is unchanged before and after the copy. This preserves exact preset precision without blocking `processBlock()`. [PluginProcessor.h, lines 187–202] [PluginProcessor.cpp, lines 805–849]

## 4.5 Thread boundaries, publication, and generations

### Why the audio callback cannot wait

An audio callback has a deadline: the host needs the output block before the next block is due. A lock, file read, dynamic allocation, or a potentially long curve-range scan in the callback could miss that deadline and create an audible glitch. pkDist therefore prepares curves and renders RMS references on its processor worker, and renders the Sine Response on a different worker. The live kernel only reads prepared snapshots and advances already-created state. [PluginProcessor.cpp, lines 420–424] [PkDistDspKernel.cpp, lines 382–386] [PluginProcessor.cpp, lines 1120–1129]

An **atomic** is a value that concurrent threads can read/write without a data race; the processor asserts that the atomic types used for callback access are always lock-free on the target. A **snapshot** is a copied set of related values representing one moment in control state. A snapshot avoids the audio thread walking a mutable parameter tree while the UI or worker edits it. [PluginProcessor.h, lines 16–24] [PluginProcessor.cpp, lines 518–570]

{{CONTROL_FLOW}}

### Worker input mailbox

The processor worker needs a consistent group of 42 values, including continuous parameters, Linear random fractions, stage order, Active flags, normalization switches, and mode. `publishNormalizationSnapshot()` marks the mailbox sequence odd while writing and even when complete. The worker reads all slots and accepts them only if the sequence is the same even number on both sides of the copy. If a writer is active or the sequence changed, it skips that read and polls again. [PluginProcessor.h, lines 162–177] [PluginProcessor.cpp, lines 910–1010]

This is a bounded synchronization pattern, not a mutex that can block audio. The publisher may use short atomics to mark a complete mailbox; the audio callback never waits for the worker. `run()` polls every 5 ms, skips work while a randomization batch is active, and coalesces rapid edits to the newest request. [PluginProcessor.cpp, lines 1156–1172]

### Curve preparation and RMS calculation

When the worker accepts a new input snapshot, it prepares static curve normalizers only if Normalize Final TC or Normalize Multiple TC Stages is enabled. Preparation scans the ordered curve’s range and builds affine scale/offset maps; this can be much more work than a sample evaluation and belongs off the audio thread. If RMS Level Compensation is enabled, the worker separately renders a deterministic complete-wet reference using a private kernel and computes its gain. [PluginProcessor.cpp, lines 1220–1246] [TransferCurve.h, lines 684–743] [PkDistDspKernel.cpp, lines 790–890]

Before publishing, the worker checks that the request sequence is still current, the mailbox has not changed, current curve parameters still match its snapshot, the RMS reference settings are still equal, and randomization is not mid-batch. A new edit arriving during preparation makes the old computation stale, so that work is dropped rather than published as if current. [PluginProcessor.cpp, lines 1247–1263]

### Prepared output mailbox

The worker publishes source parameters, per-stage affine maps, final map, RMS gain, flags, generation, stage order, and Active flags into a second fixed-size mailbox. An odd/even publication sequence marks the copy. The reader tries a bounded number of times and keeps its previous safe snapshot if it cannot read a consistent version; it never spins indefinitely in the audio callback. [PluginProcessor.h, lines 178–185] [PluginProcessor.cpp, lines 1013–1117]

The generation is the request’s sequence number. The prepared curve and RMS result are accepted together only if their generation matches the latest submitted sequence. During an ordinary non-random parameter edit, current raw parameters can be used with the last prepared maps while the kernel manages any required prepared transition. During a grouped Randomize All Stages update, the explicit pending flag tells `processBlock()` to retain the previous complete curve until raw values, random fractions, and prepared data agree. If RMS is enabled and its generation is not current, the processor retains the kernel’s previous gain target instead of applying a gain computed for a different curve. [PluginProcessor.cpp, lines 443–475] [PkDistDspKernel.cpp, lines 313–379]

## 4.6 State restoration and graph generation

### Host session state

When a host saves its project, it calls `getStateInformation()`. pkDist copies the APVTS `ValueTree`, adds custom properties for Linear mode, all seven exact deviations, Active flags, and the formatted stage sequence, converts the tree to XML, and wraps that XML in JUCE’s binary state format expected by the host. This is project/session recall, not a `.pkdist` disk file. [PluginProcessor.cpp, lines 1341–1376]

On reopening, the host calls `setStateInformation()`. The processor parses the host data, reads custom values before replacing APVTS state, temporarily suppresses dependent parameter side effects, then restores the order, six Active flags, Linear mode, and precise deviations. It re-enforces the Attack/Release relationship after the complete state is applied. A legacy stage-order encoding can also be parsed. [PluginProcessor.cpp, lines 1378–1511]

### `.pkdist` preset load

The editor’s Save/Load buttons open asynchronous file choosers on the message thread. They do not perform file I/O from `processBlock()`. Save asks the processor to serialize its current host-ordered parameters plus Linear mode and deviations. Load reads the file, then calls `loadPresetXmlText()`. [PluginEditor.cpp, lines 1243–1320] [PluginProcessor.cpp, lines 1513–1558]

`loadPresetXmlText()` first builds a staged state tree and validates every required current host-visible parameter, its native range and legal interval, the Stage Order integer, the Attack/Release pair, the deviation mode, and all seven indexed finite fractions. No live APVTS state changes until the entire file passes. The staged tree is then sent through `setStateInformation()` so the GUI attachments, packed order, host values, worker snapshots, and DSP converge through the shared state route. [PluginProcessor.cpp, lines 1560–1663] [PluginProcessor.cpp, lines 1665–1733]

The state file keeps the exact random shape by storing the mode and each double fraction. Max Deviation and # of Segments describe how those fractions are used but are not substitutes for the fractions themselves. The loader restores the exact array after parameter values are staged, so the next worker-generated shape is not allowed to overwrite the just-loaded shape. [PluginProcessor.cpp, lines 1542–1557] [PluginProcessor.cpp, lines 1711–1733]

### Transfer Curve graph data

The editor’s 15 Hz timer obtains a prepared curve snapshot and samples `evaluatePreparedTransferCurve()` at 513 evenly spaced x values including both −1 and +1. These samples become the left graph’s cached array; `paint()` draws them without running DSP or touching live audio. Thus the left graph is a static curve visualization, not a meter and not a recording of current input. [PluginEditor.cpp, lines 443–503] [PluginEditor.cpp, lines 525–541]

### Sine Response graph data

The same timer packages a request containing the prepared curve, amount, DC mix, oversampling state, LI settings, sample rate, and a new generation. The graph worker prepares a private kernel, warms it for twenty times the slowest relevant state time constant, then runs a full-scale sine with exactly two cycles and captures the post-warmup window. The editor accepts only a result whose generation still matches the latest request. [PluginEditor.cpp, lines 505–522] [SineResponseWorker.cpp, lines 111–158] [SineResponseWorker.cpp, lines 160–201] [SineResponseWorker.cpp, lines 93–103]

The two graphs can differ because their inputs and included stages differ. Transfer Curve scans amplitude directly through the static prepared chain. Sine Response renders a particular time-varying sine through the full kernel, including Level Independence, output gain, DC mix, oversampling, and Dry/Wet; it also exercises the Low Pass Filter’s state history. The Sine Response input is generated internally and does not depend on whether the host audio track is silent. [PluginEditor.cpp, lines 494–513] [SineResponseWorker.cpp, lines 116–176]

## 4.7 Source-reading route

Read the source in this order while following Figures 1a, 1b, and the control/state diagram:

1. `CMakeLists.txt` — plug-in format, source files, and test targets.
2. `PluginProcessor.h`, `PkDistDspKernel.h`, and `TransferCurve.h` — the processor, DSP target snapshot, kernel state, stage order, parameter-state model, and transfer-curve data types.
3. `PluginProcessor.cpp`, `createPluginFilter()`, constructor, `createParameterLayout()`, then `prepareToPlay()` — instance creation, fixed host parameter order, native ranges, host callbacks, and kernel setup.
4. `PluginProcessor.cpp`, `processBlock()` — raw versus prepared snapshots, generation checks, and per-block target assembly.
5. `PkDistDspKernel.cpp`, `process()` and `evaluateChainSample()` — the Figure 1a audio route and Figure 1b stage evaluation.
6. `Compansion.h` — the Level Independence ratio mapping, envelope, Attack/Release units, and per-sample gain.
7. `PluginProcessor.cpp`, `run()`, mailbox publication/consumption, and `parameterChanged()` — background preparation, randomization, and update sequencing.
8. `PluginEditor.cpp`, `PkDistAudioProcessorEditor` constructor, `resized()`, and `TransferCurveDisplay` — APVTS attachments, controls, layout, and graph request path.
9. `SineResponseWorker.cpp`, `render()` — the independent two-cycle graph signal, warm-up, and capture.
10. `PluginProcessor.cpp`, `getStateInformation()`, `setStateInformation()`, `createPresetXmlText()`, and `loadPresetXmlText()` — host session recall and explicit `.pkdist` presets.
11. `tests/HostParameterTests.cpp`, `tests/TransferCurveTests.cpp`, `tests/AudioReferenceTests.cpp`, `tests/CompansionTests.cpp`, `tests/LowPassTests.cpp`, `tests/SineResponseKernelTests.cpp`, and `tests/AudioProcessingSafetyTests.cpp` — focused assertions around parameter names and mappings, permutation ordering, curve normalization, audio transitions, LI, filter behavior, sine rendering, bypass, and processing/state safety.

## Rebuild notes

The manual is authored in `User Manual Draft 0.01.md`. The vector figure pages are retained in `pkDist-Signal-Flow-Figures.pdf`; `build_manual.swift` generates the new vector control/state diagram and sinusoid plots, lays out the manuscript, inserts the supplied figure pages, and writes the review PDF. Run the rebuild command in `_User Manual/README-build.txt`. The PDF is a review draft; replace the annotated GUI capture and complete the listed host checks before treating the manual as a verified release edition.
