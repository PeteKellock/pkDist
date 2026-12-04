# pkDist User Manual

## Document identity

This Draft 0.3 manual documents Git commit `52d450eb8811fae83db76d2a86edcde44b8f8114`. The matching Apple Silicon ARM64 VST3 was rebuilt from that source; its verified build identifier is `2026-11-17 15:51:11`. The signal-flow figures are editable vector artwork. GUI labels, host parameters, DSP behavior, and source references below are checked against the documented commit.

This is a source-verified draft, not a claim that every host-specific behavior was tested in Max or Ableton Live. Remaining host and publication checks are in a separate review checklist file.

## Contents

See the linked contents on the following pages for chapter and subsection navigation.

# 1. Installation and Getting Started

## What pkDist does

pkDist is a configurable waveshaping effect. It sends the input through a chain of six stages, each of which can be reordered or bypassed, then mixes that processed signal with the original. The transfer-curve graph shows how a static input amplitude maps to output amplitude; the Sine Response graph runs a separate test signal through the processing path so you can see the time-domain result.

The documented product is a macOS ARM64 VST3. The project configuration builds VST3 only; this revision does not include a verified Windows binary or installer. Do not treat a successful build on this Mac as evidence of Windows compatibility. [CMakeLists.txt, lines 10–22]

## Install the VST3 on macOS

The built bundle is `pkDist.vst3`. The project’s local Release output is `build/pkDist_artefacts/Release/VST3/pkDist.vst3`. For a per-user install, copy the complete bundle to `~/Library/Audio/Plug-Ins/VST3/`; the system-wide location is `/Library/Audio/Plug-Ins/VST3/`. Quit hosts before copying or replacing a bundle. Ableton documents both locations and requires an Apple Silicon-native VST3 when Live runs natively on Apple Silicon. [Ableton, “Using AU and VST plug-ins on macOS”](https://help.ableton.com/hc/en-us/articles/209068929-Using-AU-and-VST-plug-ins-on-macOS)

The specific VST3 named here was built for ARM64. If a host is running under Rosetta, or if the host’s plug-in scanner reports an architecture mismatch, use a host build that can load ARM64 plug-ins natively or obtain a matching Intel build. The latter is not part of this manual’s pinned build. [Ableton, “Plug-ins on Mac in Live 11.1 and later”](https://help.ableton.com/hc/en-us/articles/4410323149074-Plug-ins-on-Mac-in-Live-11-1-and-later)

## Load pkDist in Max

Max loads VST3 plug-ins through `vst~` (or its multichannel wrapper `mc.vst~`). Max can scan for plug-ins at launch; use the Plug-ins browser’s Full Scan after installing while Max is already open. You can also create a `vst~` object and load pkDist through its plug-in browser or the `plug_vst3` message. The native pkDist editor is opened from the plug-in UI’s wrench/editor control. [Cycling ’74, “Audio Plugins”](https://docs.cycling74.com/userguide/plugins/)

For parameter inspection, send `params` to the left inlet of `vst~` and inspect the parameter-list outlet. A `get` query can return the current normalized value by parameter name or number; a two-item list sent to the object sets a parameter by its numbered row and normalized value. The Max reference defines parameter numbering as one-based. Exact pkDist names and the actual Max row numbers still need checking in the installed Max version; see the Draft 0.3 review checklist. [Cycling ’74, `mcs.vst~` reference](https://docs.cycling74.com/reference/mcs.vst~)

## Load pkDist in Ableton Live

In Live, open **Settings/Preferences → Plug-Ins** and enable the VST3 system folder. Allow the background scan to finish, then find pkDist in the Browser under Plug-ins and drag it onto an audio track. The macOS VST3 system folder is `/Library/Audio/Plug-Ins/VST3/`; a user-installed bundle may be under `~/Library/Audio/Plug-Ins/VST3/`. If pkDist does not appear, toggle the VST3 source off and on or use Live’s rescan control. These are installation steps from Ableton’s documentation, not a report that this exact build has been opened in Live. [Ableton, “Using AU and VST plug-ins on macOS”](https://help.ableton.com/hc/en-us/articles/209068929-Using-AU-and-VST-plug-ins-on-macOS)

## Platform note

This manual documents the ARM64 macOS VST3 only. Windows installation instructions are deferred until a Windows build and install path have been verified. The code’s CMake project is portable in intent, but the pinned build identifier and artifact are macOS-specific. [CMakeLists.txt, lines 10–22]

## The two linked signal-flow figures

**Figure 1a** follows the original dry signal and processed wet signal to the final Dry/Wet blend. Level Independence detects the input, raises the wet-path drive before the curve, then its time-aligned gain is undone after the normal-rate/4× crossfade. RMS Level Compensation follows, then optional DC removal. The original dry path is latency-aligned before it enters Dry/Wet; a smoothed final output gain is applied after the Dry/Wet blend. [PkDistDspKernel.cpp, lines 477–503] [PkDistDspKernel.cpp, lines 675–696] [PkDistDspKernel.cpp, lines 697–706] [PkDistDspKernel.cpp, lines 714–729] [PkDistDspKernel.cpp, lines 638–641]

The normal-rate transfer curve always runs. With Oversampling 4x on, the wet input also goes through upsampling, a separate 4× curve evaluation, and downsampling; the 4× branch keeps running through the switch-off fade so the two rate paths can crossfade. Both curve boxes in Figure 1a expand to Figure 1b. [PkDistDspKernel.cpp, lines 449–450] [PkDistDspKernel.cpp, lines 507–520] [PkDistDspKernel.cpp, lines 584–600]

**Figure 1b** expands that same transfer-curve block. `Stage Order` selects the order of the full Linear, Exponential/Log, Polynomial, Sinusoid, Clipping, and Low Pass Filter sequence. Each stage’s `Active` toggle controls that stage. `Normalize Multiple TC Stages` inserts a static curve normalization after active Polynomial, Sinusoid, and Clipping stages; `Normalize Final TC` adds a final map after the complete sequence. [PkDistDspKernel.cpp, lines 128–153] [TransferCurve.h, lines 710–743] [TransferCurve.h, lines 567–575]

Both signal-flow figures are drawn as editable vector paths by this manual’s builder. Figure 1a shows the source-verified route through the smoothed final output gain, and both figure footers identify the pinned source and matched VST3 build.

{{FLOW_FIGURES}}

## Read the editor at a glance

The available editor capture below is from an earlier build, not the documented `2026-11-17 15:51:11` build. It is used only to locate the control groups and graphs. A current-build screenshot is still needed for publication; see the separate review checklist.

{{GUI_OVERVIEW}}

The top row contains the product title and **Plugin On**. The long **Dry/Wet** slider controls the final blend. The six stage panels are Linear, Exponential/Log, Polynomial, Sinusoid, Clipping, and Filter (Low Pass); Clipping and Filter share the right-hand column. Each panel has its stage controls, an **Active** switch, and stage-specific **Reset** and **Rand** buttons. The lower panel holds global processing switches, Stage Order, Level Independence, and preset actions.

The **Transfer Curve** graph samples the prepared static curve at 513 evenly spaced input values from −1 to +1. Its horizontal axis is input amplitude; it does not display a time waveform. It includes the curve’s static per-stage/final normalizers, but does not apply the Level Independence detector, the RMS output gain, DC-removal state, or Dry/Wet blend. [PluginEditor.cpp, lines 494–503] [TransferCurve.h, lines 567–575]

The **Sine Response** graph uses a separate, full-scale sine input with two cycles over its horizontal time axis, warms its private kernel, and captures 513 output samples after settling. It processes the requested curve with Dry/Wet, Level Independence, RMS gain, optional DC removal, and the selected oversampling mode. It is therefore a processed test waveform, not a plot of the external audio currently connected to the plug-in. [SineResponseWorker.cpp, lines 111–158] [SineResponseWorker.cpp, lines 160–201]

## Five-minute first session

1. Insert pkDist after a test oscillator or signal generator. Set a sine to **440 Hz** and **0.5 peak**; use an explicit amplitude control rather than a track fader position.
2. Turn **Plugin On** on and set **Dry/Wet** to `1.00`. Set **Stage Order** to `LEPSCF`. Turn **Linear → Active** on and the other five stage Active switches off. Set **Oversampling 4x**, both curve-normalization switches, **RMS Level Compensation**, and **Remove DC** off; set **Compansion Ratio** to `1:1`.
3. Press Linear’s **Reset** first. Then set **Position** to `0.65` and **Deviation** to `0.55`. This makes a repeatable two-segment curve and avoids inheriting a previous random Linear mode.
4. Watch **Transfer Curve** bend at its knee. The graph always covers input amplitude `−1…+1`; your 0.5-peak sine visits only `−0.5…+0.5` of that range. There is no shaded-range control in the pkDist editor. **Sine Response** is independent: it renders its own full-scale, two-cycle sine over time. The code predicts added harmonics from the bent curve; listen in Max to judge whether they are audible at this level.
5. Lower **Dry/Wet** to about `0.25` and try the same settings on a musical signal. Move the mix toward `1.00` and back to compare the processed and dry paths. This five-minute exercise has no random step, so its curve is reproducible.

Host-specific and publication checks are listed in `_User Manual/Review checklist Draft 0.3.md`; the guide below distinguishes source-derived expectations from host-tested observations.

# 2. Reference Manual

## How to read the entries

**Default** is the native value loaded by a fresh processor. **Range** is the parameter’s native DSP range and unit; a Max or VST host generally sends a normalized value from `0` to `1`, which JUCE maps to that native range. **Host name** is the host-visible parameter name from the pinned registration list. GUI labels are shown exactly as they appear in the editor. The current registration has 40 APVTS parameters in fixed order; the standard VST3 `Bypass` adapter is separate from those APVTS entries. Max’s displayed numbering and whether it shows that adapter separately have not been host-verified. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 291–361]

## Global header and Dry/Wet

### Plugin On

**Default:** On. **Range:** Boolean; Off/On. **Host name:** `Plugin On` (the standard host adapter is named `Bypass`). Plugin On enables the pkDist processing path; Off passes the audio buffer through dry and preserves the Dry/Wet setting. The standard Bypass adapter uses opposite polarity: Bypass on means Plugin On off. Max and Live synchronization for this pinned build still requires host verification. [PluginProcessor.cpp, lines 149–175] [PluginProcessor.cpp, lines 435–438]

### Build timestamp

This is a display-only build identifier, not a parameter. The documented build reads `2026-11-17 15:51:11`.

### Dry/Wet

**Default:** `0.00` (fully dry). **Range:** `0.00–1.00`, linear mix. **Host name:** `Dry/Wet`. At zero, output is the aligned original signal; at one, it is the processed wet output. Intermediate settings use `dry + amount × (wet − dry)`. The plotted Transfer Curve is independent of this control; Sine Response includes it. [PluginProcessor.cpp, lines 293–294] [PkDistDspKernel.cpp, lines 721–729]

## Linear

The APVTS registration defines the native ranges and defaults for these controls; the two-segment and random modes are implemented in the transfer-curve code. [PluginProcessor.cpp, lines 294–300] [TransferCurve.h, lines 355–402] [TransferCurve.h, lines 404–427]

Linear has two modes. The default **two-segment** mode connects `(−1,−1)` to a movable knee and then to `(1,1)`. Position chooses the knee’s input coordinate and Deviation changes its output height. Position’s native range is `0.001–0.999`; the curve maps that fraction to an input knee from almost `−1` to almost `+1`. Zero deviation is the identity curve. [TransferCurve.h, lines 355–402]

Changing **Position** or **Deviation** returns the stage to two-segment mode. Changing **# of Segments** or **Max Deviation**, or using **Rand**, selects random mode. Random mode places evenly spaced interior breakpoints and offsets each with one of seven stored fractions times Max Deviation; the endpoints remain at −1 and +1. A segment count of 3 uses two interior fractions; a count of 8 uses all seven. Those controls can request a new random shape, so a preset is the way to recall the exact same generated curve. [PluginProcessor.cpp, lines 750–777] [TransferCurve.h, lines 404–427]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Position** — Knee location on the input axis | `0.500` | `0.001–0.999`, normalized position | `Linear - Position` |
| **Deviation** — Signed vertical displacement of the knee | `0.000` | `−1.000–+1.000`, curve amplitude | `Linear - Deviation` |
| **# of Segments** — Number of straight segments in random mode | `3` | `3–8`, integer segments | `Linear - # of Segments` |
| **Max Deviation** — Maximum magnitude used to scale each stored random fraction | `0.000` | `0.000–1.000`, curve amplitude | `Linear - Max Deviation` |
| **Active** — Includes or bypasses the Linear stage | On | Boolean | `Linear - Active` |
- **Reset** — Restores Position `0.500`, Deviation `0.000`, 3 segments, Max Deviation `0.000`, two-segment mode, and zero random fractions.
- **Rand** — Randomizes the four visible Linear controls and generates seven signed deviation fractions. **Active** is unchanged.

For a worked comparison of Position, Deviation, segment count, Max Deviation, and exact random-shape recall, see [Tutorial 1](#tutorial-1-linear-shaping-and-repeatable-random-curves).

## Exponential/Log

The registered parameter ranges/defaults and the stage evaluation are defined here. [PluginProcessor.cpp, lines 301–306] [TransferCurve.h, lines 313–347] [TransferCurve.h, lines 439–453]

The section heading is **Exponential/Log**; its final slider label is **Exp/Log**. Single Curve bends the whole normalized interval. Split Curve bends upper and lower halves separately; Upper Half Reversal and Lower Half Reversal alter the direction of the corresponding half’s bend. The signed Single and Split amounts weight their relative contribution, while Exp/Log blends the exponential and logarithmic forms. Zero bend is linear. Samples outside −1 to +1 pass through this stage unchanged. [TransferCurve.h, lines 313–347] [TransferCurve.h, lines 439–453]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Single Curve** — Whole-range bend amount | `0.00` | `−20.00–+20.00`, dimensionless bend | `E/L - Single Curve` |
| **Split Curve** — Bend amount for the two halves | `0.00` | `−20.00–+20.00`, dimensionless bend | `E/L - Split Curve` |
| **Upper Half Reversal** — Changes the upper-half bend direction | `0.00` | `0.00–1.00`, normalized | `E/L - Upper Half Reversal` |
| **Lower Half Reversal** — Changes the lower-half bend direction | `0.00` | `0.00–1.00`, normalized | `E/L - Lower Half Reversal` |
| **Exp/Log** — Blend from the exponential shape toward the logarithmic shape | `0% Log` | `0–100%`, normalized mix | `E/L - Exp/Log` |
| **Active** — Includes or bypasses the stage | On | Boolean | `E/L - Active` |
- **Reset** — Sets all five curve sliders to zero; Active is unchanged.
- **Rand** — Randomizes the five curve sliders; Active is unchanged.

## Polynomial

The polynomial parameter ranges/defaults and stage calculation are defined here. [PluginProcessor.cpp, lines 309–314] [TransferCurve.h, lines 455–462]

The stage evaluates `a1·x + a2·x² + a3·x³ + a4·x⁴ + a5·x⁵`. The first-order term sets the base slope; the remaining signed coefficients add even- and odd-order curvature. Defaults therefore produce the identity line. It receives the output of whichever stage precedes it in Stage Order. [TransferCurve.h, lines 455–462] [TransferCurve.h, lines 535–558]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **1st Order** — First-order coefficient | `1.00` | `−1.00–+1.00`, coefficient | `Polynomial - 1st Order` |
| **2nd Order** — Second-order coefficient | `0.00` | `−1.00–+1.00`, coefficient | `Polynomial - 2nd Order` |
| **3rd Order** — Third-order coefficient | `0.00` | `−1.00–+1.00`, coefficient | `Polynomial - 3rd Order` |
| **4th Order** — Fourth-order coefficient | `0.00` | `−1.00–+1.00`, coefficient | `Polynomial - 4th Order` |
| **5th Order** — Fifth-order coefficient | `0.00` | `−1.00–+1.00`, coefficient | `Polynomial - 5th Order` |
| **Active** — Includes or bypasses the stage | On | Boolean | `Polynomial - Active` |
- **Reset** — Restores first order to `1.00` and the other coefficients to `0.00`; Active is unchanged.
- **Rand** — Randomizes the five coefficients; Active is unchanged.

## Sinusoid

The Sinusoid parameter ranges/defaults and curve mapping are defined here. [PluginProcessor.cpp, lines 317–322] [TransferCurve.h, lines 464–498]

The stage adds a sinusoidal contribution to its input. At neutral scaling it computes `x + Depth × sin(π × C × x + Phase)`, where `C` is # of Cycles. The cycles count across the Transfer Curve’s **input-amplitude axis from −1 to +1**. Moving left to right across that axis advances the phase; it does not mean the external audio signal has traversed time. The separate Sine Response graph uses a two-cycle full-scale sine as its own time-domain test input. [TransferCurve.h, lines 485–498] [SineResponseWorker.cpp, lines 132–176]

The host parameter range maps normalized values logarithmically to the native `0.1–100` cycle range. The GUI slider, however, uses a linear range for this control: its thumb midpoint is about `50.05` cycles. Normalized host value `0.5` maps to the geometric midpoint, about `3.16` cycles. The displayed/editable value is in cycles. [PluginProcessor.cpp, lines 315–322] [PluginEditor.cpp, lines 86–97] [PluginEditor.cpp, lines 694–747]

Freq Scaling redistributes a fixed total cycle count along the input axis while keeping phase anchored at x=0. At `+1`, a two-cycle curve places roughly 1½ cycles in the left half and ½ in the right; at `−1`, that split reverses. At zero, one cycle lies in each half. Depth Scaling varies the amplitude of the added sine toward one edge; it does not scale the direct `x` term. Outside ±1, the local depth and cycle density hold their nearest endpoint values while the phase extends continuously. [TransferCurve.h, lines 464–498]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Depth** — Base amplitude of the sinusoidal contribution | `0.00` | `0.00–1.00`, curve amplitude | `Sinusoid - Depth` |
| **# of Cycles** — Cycles across the complete −1…+1 input-amplitude axis | `0.1` | `0.1–100`, cycles; logarithmic host mapping, linear GUI thumb | `Sinusoid - # of Cycles` |
| **Phase** — Phase offset | `0` | `0–180`, degrees | `Sinusoid - Phase` |
| **Depth Scaling** — Edge-dependent multiplier on the sine contribution | `0.00` | `−1.00–+1.00`, normalized scaling | `Sinusoid - Depth Scaling` |
| **Freq Scaling** — Edge-dependent redistribution of cycle density | `0.00` | `−1.00–+1.00`, normalized scaling | `Sinusoid - Freq Scaling` |
| **Active** — Includes or bypasses the stage | On | Boolean | `Sinusoid - Active` |
- **Reset** — Restores Depth to `0`, # of Cycles to `0.1`, Phase and both scaling controls to `0`; Active is unchanged.
- **Rand** — Randomizes the five Sinusoid controls; Active is unchanged.

See [Tutorial 2](#tutorial-2-sinusoid-cycle-redistribution) for matched plots at Freq Scaling `−1`, `0`, and `+1`.

## Clipping

The clipping parameter ranges/defaults and transfer equation are defined here. [PluginProcessor.cpp, lines 323–325] [TransferCurve.h, lines 500–508]

Clip Amount crossfades the current signal toward a hard-clamped signal. Its audible blend is the square root of the control, making small settings responsive. Clip Threshold moves the clamp from ±1 toward ±0.05 as the slider increases. At Clip Amount zero, the stage is the identity. [TransferCurve.h, lines 500–508]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Clip Amount** — Blend toward the hard-clamped signal | `0.00` | `0.00–1.00`, normalized amount | `Clipping - Clip Amount` |
| **Clip Threshold** — Clamp limit mapping | `0.00` | `0.00–1.00`, normalized; resulting limit is `1 − 0.95 × value` | `Clipping - Clip Threshold` |
| **Active** — Includes or bypasses the stage | On | Boolean | `Clipping - Active` |
- **Reset** — Restores both clipping controls to `0`; Active is unchanged.
- **Rand** — Randomizes Clip Amount and Clip Threshold; Active is unchanged.

## Filter (Low Pass)

The stateful Low Pass Filter is the sixth reorderable stage. Cutoff is in Hz and uses logarithmic GUI and host mappings. Slope chooses a Butterworth order in 6 dB/octave increments. Its static transfer-curve graph uses unity response for this stateful stage; the Sine Response and live audio run the actual filter. The filter advances internal state even when inactive, but its output is passed through unless Active is on. [PluginProcessor.cpp, lines 326–328] [PluginEditor.cpp, lines 731–747] [PkDistDspKernel.cpp, lines 36–55] [PkDistDspKernel.cpp, lines 66–74] [TransferCurve.h, lines 520–533] [PkDistDspKernel.cpp, lines 130–139]

| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Cutoff** — Low-pass corner frequency | `20.0 kHz` (`20000 Hz`) | `20 Hz–20 kHz`, logarithmic | `Filter - Cutoff` |
| **Slope** — Low-pass slope/order | `6 dB/oct` | `6–48 dB/oct`, steps of 6 | `Filter - Slope` |
| **Active** — Uses the filter output in the chain | Off | Boolean | `Filter - Active` |
- **Reset** — Restores Cutoff to `20 kHz` and Slope to `6 dB/oct`; Active is unchanged.
- **Rand** — Randomizes Cutoff and Slope; Active is unchanged.

## Stage behavior and stage actions

All stages take the previous stage’s output, so reordering non-commuting stages changes the curve. The six Active switches are independent Boolean host parameters. Turning a stage off does not change its settings. For the Low Pass Filter, the kernel continues to run the filter state while selecting the unfiltered signal when inactive; this keeps the filter warm for reactivation. [TransferCurve.h, lines 535–558] [PkDistDspKernel.cpp, lines 128–144]

Each panel’s **Reset** restores only its curve controls; it does not turn Active on/off. The Linear Reset also restores the manual two-segment mode and clears the seven random fractions. Each panel’s **Rand** randomizes only that stage’s controls, with Linear also generating its hidden random shape. The six Active switches are not randomized. [PluginEditor.cpp, lines 1090–1125] [PluginEditor.cpp, lines 1133–1207]

**Reset All Stages** restores the 23 visible stage sliders (19 non-Linear and four Linear) and Linear’s manual state. It leaves Active switches, Stage Order, Dry/Wet, Plugin On, global processing options, and Level Independence untouched. **Randomize All Stages** randomizes those stage sliders and Linear deviations as one worker-visible batch; it likewise leaves those other controls untouched. [PluginEditor.cpp, lines 1210–1235]

## Global processing options

- **Oversampling 4x** — **Default:** Off. **Range:** Boolean. **Host name:** `Oversampling 4x`. When enabled, a second wet curve path runs at four times the host rate and is crossfaded with the normal-rate path. The 4× path remains active through the switch-off fade. It adds fixed latency that the kernel aligns across dry, normal-rate wet, and detector gain. [PluginProcessor.cpp, line 329] [PkDistDspKernel.cpp, lines 216–257] [PkDistDspKernel.cpp, lines 507–600]
- **Normalize Final TC** — **Default:** Off. **Range:** Boolean. **Host name:** `Normalize Final TC`. Adds an affine map after the complete ordered transfer curve, including any enabled per-stage maps. It is curve normalization, not output loudness compensation. [PluginProcessor.cpp, lines 330–331] [TransferCurve.h, lines 567–575]
- **Normalize Multiple TC Stages** — **Default:** Off. **Range:** Boolean. **Host name:** `Normalize Multiple TC Stages`. Applies a prepared affine map after each active Polynomial, Sinusoid, and Clipping stage. It has no separate map for Linear, Exponential/Log, or the Low Pass Filter. [PkDistDspKernel.cpp, lines 142–150]
- **RMS Level Compensation** — **Default:** Off. **Range:** Boolean. **Host name:** `RMS Level Compensation`. Enables a worker-rendered static gain intended to match the complete wet reference RMS to the dry reference. The reference includes Level Independence, DC-removal setting, and oversampling, but not the final Dry/Wet mix. The result is smoothed and is accepted only for its matching parameter generation. [PkDistDspKernel.cpp, lines 852–952] [PluginProcessor.cpp, lines 463–475]
- **Remove DC** — **Default:** Off. **Range:** Boolean mix, `0–1`. **Host name:** `Remove DC`. Crossfades the processed path toward a first-order 5 Hz high-pass before the Dry/Wet blend. It can also affect very low frequencies. [PluginEditor.cpp, lines 950–962] [PkDistDspKernel.cpp, lines 721–729]
- **DSP Load** — Display-only percentage of the measured audio callback time relative to the block duration, smoothed for readability. If curve-normalization preparation detects a non-finite range, the display can instead read `TC normalization fallback`. It is not a parameter and does not control processing. [PluginProcessor.cpp, lines 511–522] [PluginEditor.cpp, lines 1048–1071]

Curve normalization reshapes the curve’s output range. RMS Level Compensation multiplies the complete wet path after undoing dynamic Level Independence gain. Because the two controls solve different problems, compare them separately: see [Tutorial 4](#tutorial-4-level-independence-and-rms-compensation).

## Stage Order

The editor shows a six-letter order, default `LEPSCF`. **Reset Order** restores it. **Rand Order** chooses a different valid permutation. Typing a complete six-letter permutation applies it as one change; host changes use one stepped parameter. Selecting a stage already in a position is a no-op for the GUI’s swap semantics; selecting a different stage swaps it with that stage’s current position. The packed DSP order always contains one of each stage. [PluginProcessor.cpp, lines 585–610] [PluginEditor.cpp, lines 1858–1877]

The one VST3 parameter `Stage Order` has 720 steps, native integer indices `0–719`. The source enumerates permutations in `L,E,P,S,C,F` order: index `0` is `LEPSCF`, `1` is `LEPSFC`, and `719` is `FCSPEL`. Host normalized value `v` decodes as `round(clamp(v,0,1) × 719)`; native index `i` encodes as `i/719`. For example, index `422` encodes as about `0.586926287` and decodes to `SPCELF`. [TransferCurve.h, lines 40–46] [TransferCurve.h, lines 165–214] [TransferCurve.h, lines 217–228] [PluginProcessor.cpp, lines 334–356]

If the host supports text formatting, it can display the six-letter string. Max sends normalized numbers, so enter `422/719` (about `0.586926287`) to select index 422. A concrete Max workflow for locating and setting the actual row is in “Host automation and parameter names.”

## Level Independence

The first slider is named **Compansion Ratio** in the GUI. It stores a normalized value `d` from 0 to 1 and displays the corresponding ratio from 1:1 to 32:1 using `2^(2d³ + 3d²)`. At minimum, the detector gain is unity. As the ratio rises, the detector raises below-full-scale wet input before the curve, then divides the processed signal by the matching delayed gain afterward. This reduces how strongly the curve’s response changes with input level; it is not a compressor placed after the distortion. [Compansion.h, lines 34–47] [Compansion.h, lines 106–138] [PkDistDspKernel.cpp, lines 477–503] [PkDistDspKernel.cpp, lines 697–706] [PluginProcessor.cpp, lines 357–359]

- **Compansion Ratio** — **Default:** `1:1`. **Range:** `1:1–32:1` displayed; stored `0–1` normalized control. **Host name:** `LI - Compansion Ratio`.
| Control and purpose | Default | Range / units | Host name |
| --- | --- | --- | --- |
| **Attack** — Envelope rise time | `5 ms` | `1–1000 ms`, logarithmic GUI and host mapping | `LI - Attack` |
| **Release** — Envelope fall time | `150 ms` | `1–1000 ms`, logarithmic GUI and host mapping | `LI - Release` |

Level Independence and RMS Level Compensation interact because the RMS reference renders the wet path using the current LI settings. Hold RMS off when first comparing quiet and loud signals; enable RMS afterward to hear the separate static output-level correction. See [Tutorial 4](#tutorial-4-level-independence-and-rms-compensation).

## Presets: Save Preset and Load Preset

The buttons save and load `.pkdist` files. A version 1 UTF-8 XML preset stores one native value per current registered parameter, using the exact host-visible name in each `PARAM` `id`. It also stores `<linearDeviations mode="random">` or `mode="twoSegment"` and all seven signed double fractions at round-trip precision. Stage Order is saved as one native integer index. This preserves the actual Linear random shape, not merely the sliders that describe it. [PluginProcessor.cpp, lines 1561–1605]

On load, pkDist parses and validates the whole file before applying it: current names must be present exactly once, values must be finite/in-range/legal, Stage Order must be an integer from 0 through 719, Attack/Release must satisfy Release ≥ Attack, and all seven deviations and a valid Linear mode must be present. An invalid file leaves the running state intact. The accepted state is then applied through the same state-restore path that updates APVTS, GUI, and DSP. [PluginProcessor.cpp, lines 1611–1788]

The project also includes a 12-preset audition bank in `_Presets/`; as a first comparison, load `02 Tidal Glass.pkdist`, then compare it with the dry path at matched input level. The offline harness measured this preset but did not listen to it in Max or Live. The two file dialogs share a remembered last-successful folder in pkDist’s per-user JUCE preferences. On first use, or if that folder is missing, the dialog starts on the Desktop. A folder is remembered only after a successful save or load. [PluginEditor.cpp, lines 23–58] [PluginEditor.cpp, lines 1255–1335]

After either button completes successfully, the editor shows the chosen filename without `.pkdist`. That display name is metadata: subsequent slider edits change the live sound but do not rename it. Saving a host patch stores the current parameter values plus that displayed name, so both return even if the source preset file has moved. A `.pkdist` file stores the sound state, not the display label. [PluginEditor.cpp, lines 1315–1335] [PluginProcessor.cpp, lines 1350–1388]

Preset files and host session state are related but distinct. A `.pkdist` file is an explicit user-managed XML file. A host session stores JUCE’s binary-wrapped APVTS state and pkDist’s extra Linear mode/deviation and stage-order metadata through `getStateInformation()` and `setStateInformation()`. Both restore routes keep exact deviation state, but the host session remains the host’s project-level recall mechanism. [PluginProcessor.cpp, lines 1350–1388] [PluginProcessor.cpp, lines 1390–1559]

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

**Signal:** 440 Hz sine at 0.5 peak. This external signal visits only `−0.5…+0.5` on the full `−1…+1` input-amplitude axis in Transfer Curve; Sine Response renders its own full-scale two-cycle sine.

| Setting | Start value |
| --- | --- |
| Plugin On / Dry/Wet | On / 1.00 |
| Active stages / Stage Order | Linear only / LEPSCF |
| Linear mode | Press Linear Reset; two-segment |
| Position / Deviation | 0.500 / 0.000 |
| # of Segments / Max Deviation | 3 / 0.000 |
| Oversampling / both curve normalizers | Off / Off |
| RMS Level Compensation / Remove DC | Off / Off |
| Level Independence | 1:1 |

1. Hold Position at `0.500`; sweep Deviation from `−0.60` through `0` to `+0.60`. The transfer curve’s center knee moves vertically. The sine response should change as the waveform encounters different slopes; this is a DSP-derived expectation, not a recorded Max observation.
2. Hold Deviation at `+0.60`; move Position from `0.35` to `0.70`. The knee moves right on the input-amplitude axis, changing how much of each sine half-cycle uses each segment.
3. Set `# of Segments` to `6` and `Max Deviation` to `0.40`. These parameter changes select random mode and request a new set of seven signed fractions; at six segments, five interior fractions shape the curve. Save a `.pkdist` file.
4. Change Max Deviation, then load the saved file. The Transfer Curve should return to the same random shape because the preset records Linear mode and all seven actual double-precision deviations, not only the controls that scale them. For the file behavior, see [Presets](#presets-save-preset-and-load-preset).

{{PAGE_BREAK}}

## Tutorial 2: Sinusoid cycle redistribution

**Signal:** an external 440 Hz sine at **0.5 peak**. Its samples visit only `−0.5…+0.5` of Transfer Curve’s full `−1…+1` input-amplitude axis. The Sine Response graph does not use this source; it renders an independent full-scale two-cycle sine over its time axis. [SineResponseWorker.cpp, lines 132–176]

| Setting | Start value |
| --- | --- |
| Plugin On / Dry/Wet | On / 1.00 |
| Active stages / Stage Order | Sinusoid only / LEPSCF |
| Depth / # of Cycles / Phase | 0.65 / 2 / 0° |
| Depth Scaling | 0 |
| Freq Scaling | 0, then compare +1 and −1 |
| Oversampling / curve normalizers | Off / Off |
| RMS Level Compensation / Remove DC | Off / Off |
| Level Independence | 1:1 |

Keep all settings fixed except Freq Scaling. At `0`, the two cycles divide evenly: one cycle in each half of the input axis. At `+1`, about **1½ cycles** fall in the left half and **½** in the right. At `−1`, the distribution reverses. The total phase advance remains two cycles and the phase offset remains anchored at `x=0`. [TransferCurve.h, lines 464–498]

1. Compare the three **code-derived Transfer Curve plots** below. Their axes and numeric ticks are identical; the band marks the external sine’s `−0.5…+0.5` input region, and the dotted `y=x` line is an identity guide. Shading is part of these manual plots, not a pkDist GUI control.
2. In Max, use the same sine and switch Freq Scaling through `0`, `+1`, and `−1`. The curve predicts that the added ripples move toward opposite ends of the input axis. Listen for the harmonic balance to change; no host listening result is claimed here.
3. Set Freq Scaling back to `0`; change # of Cycles from `2` to `1`, then `4`, keeping Depth `0.65`. The number of cycles across the full Transfer Curve changes accordingly. The host mapping is logarithmic: normalized `0.5` maps to the geometric midpoint `sqrt(0.1×100) ≈ 3.16` cycles. The GUI thumb uses a linear range, so its midpoint is about `50.05` cycles.

{{SINUSOID_PLOTS}}

## Tutorial 3: Stage Order changes the interaction

**Signal:** 440 Hz sine at 0.7 peak; repeat with the same short percussive or guitar phrase. Keep the input level fixed for each comparison.

| Setting | Start value |
| --- | --- |
| Plugin On / Dry/Wet | On / 1.00 |
| Active stages | Polynomial and Clipping only |
| Polynomial 1st / 2nd Order | 1.00 / 0.70 |
| Polynomial 3rd–5th Order | 0.00 |
| Clip Amount / Clip Threshold | 1.00 / 0.60 (limit ±0.43) |
| Oversampling / both curve normalizers | Off / Off |
| RMS Level Compensation / Remove DC | Off / Off |
| Level Independence | 1:1 |

1. Start at Stage Order `LEPSCF`, where Polynomial precedes Clipping. The other stages are inactive.
2. Change the order to `LECSPF`, swapping only Polynomial and Clipping. Keep every other setting and the input level fixed. The functions do not commute: in the first order the polynomial output is clipped; in the second the input is clipped before the polynomial. Compare both graphs, then listen to the sine and the same musical phrase at matched levels.
3. Press **Reset Order** to restore `LEPSCF`.

The curve difference follows the ordered stage loop and the polynomial/clipping equations. Listening descriptions remain for you to verify in Max. [PkDistDspKernel.cpp, lines 128–150] [TransferCurve.h, lines 455–462] [TransferCurve.h, lines 500–508]

## Tutorial 4: Level Independence and RMS compensation

**Signal:** 1 kHz sine at two calibrated peak levels: `0.05` (−26.0 dBFS peak) and `0.50` (−6.0 dBFS peak). The Clip Threshold mapping is `1 − 0.95 × control`, so setting it to `0.60` gives a hard limit of `±0.43`, between the two peaks. [TransferCurve.h, lines 500–508]

| Setting | Start value |
| --- | --- |
| Plugin On / Dry/Wet | On / 1.00 |
| Active stage | Clipping only |
| Clip Amount / Clip Threshold | 1.00 / 0.60 (limit ±0.43) |
| Compansion Ratio | 1:1 |
| Attack / Release | 10 ms / 100 ms |
| Oversampling / both curve normalizers | Off / Off |
| RMS Level Compensation / Remove DC | Off / Off |

1. At `1:1`, LI gain is unity. Alternate the two input levels: the 0.05 peak tone remains below the clamp while the 0.50 peak tone exceeds it. Compare the graph positions and listen for the level-dependent harmonic difference.
2. Change only Compansion Ratio to `8:1`. Keep RMS off. LI raises below-full-scale wet drive before clipping and divides out the same delayed gain afterward. The quieter tone moves much closer to the threshold; the louder one is driven farther past it. At this ratio, either input may enter the nonlinear clamp, but the louder signal still begins with more drive. Attack and Release make the change follow an envelope rather than the sample’s instantaneous level. Allow at least `500 ms` after each level change for five release times.
3. Keep the ratio, signal, and every other setting fixed. Turn on RMS Level Compensation and wait for the worker calculation to settle. This adds a separate static gain after LI expansion is undone. Compare the output level and sound with the prior pass.

The threshold and envelope descriptions are derived from the code and parameter ranges. The comparison isolates LI first, then introduces RMS; the actual listening result is for a Max check.


# 4. Inner Workings

All source references in this section refer to Git commit `52d450eb8811fae83db76d2a86edcde44b8f8114`. The corresponding VST3 build identifier is `2026-11-17 15:51:11`.

## 4.1 What Max loads

### A plug-in is a hosted object

Max is the host application: it owns the patch, audio engine, and user interface, and asks a plug-in to process audio as part of that engine. A VST3 is the binary plug-in format and host protocol used here. It lets Max discover a component, instantiate it, ask what buses and parameters it supports, call it with audio blocks, and save/restore its state. CMake declares a VST3 product named pkDist and JUCE supplies the wrapper that translates VST3 calls into the C++ callbacks in `PkDistAudioProcessor`. [CMakeLists.txt, lines 10–22] [PluginProcessor.cpp, lines 1791–1798]

The host begins by asking the plug-in factory for an instance. JUCE calls `createPluginFilter()`, which constructs `PkDistAudioProcessor`. That processor is the long-lived object for one plug-in instance: it registers parameters, owns the live DSP kernel and background worker, answers host callbacks, and can create an optional editor. [PluginProcessor.cpp, lines 178–188] [PluginProcessor.cpp, lines 1791–1798]

### Callback, buffer, and block

A **callback** is a function the host calls when a particular event happens. The host calls `prepareToPlay()` when the sample rate and maximum block size are known, `processBlock()` whenever the next audio block is ready, and `releaseResources()` when playback stops or the device configuration changes. Those names are JUCE’s lifecycle hooks; the plug-in does not choose their schedule. [PluginProcessor.h, lines 46–55] [PluginProcessor.cpp, lines 364–399]

An **audio buffer** is the block of sample arrays passed by the host. In stereo it contains one array per channel; the same sample index across arrays is one time frame. `processBlock()` receives that mutable buffer and writes processed samples back into it. A **block** is the host’s chunk of consecutive frames; it is the unit of the callback, even though the DSP computes many operations one sample at a time. [PluginProcessor.cpp, lines 420–438] [PluginProcessor.cpp, lines 503–509]

`prepareToPlay()` configures sample-rate-dependent state and preallocates the kernel’s scratch buffers, oversamplers, and alignment delays. It reports the kernel’s fixed latency to the host so the host can compensate other tracks. If the host changes sample rate or block size, it can call this again. [PluginProcessor.cpp, lines 364–390] [PkDistDspKernel.cpp, lines 164–257]

The host may create or close the editor independently. `createEditor()` returns a `PkDistAudioProcessorEditor` tied to the processor, but the editor is not the sound engine. Closing the window does not discard the processor’s parameters or audio state; reopening creates another view of the existing processor instance. [PluginProcessor.h, lines 57–62] [PluginProcessor.cpp, lines 1279–1288]

## 4.2 The main pkDist objects

### `PkDistAudioProcessor`

`PkDistAudioProcessor` is the JUCE `AudioProcessor` subclass. Think of it as the host-facing coordinator: it knows the parameter registry, caches atomic access to frequently read parameters, constructs the editor on demand, forwards each block to `PkDistDspKernel`, and implements session/preset serialization. It also privately inherits from JUCE’s parameter listener and thread classes so the same object can receive parameter notifications and run its background preparation loop. [PluginProcessor.h, lines 26–35] [PluginProcessor.h, lines 106–143]

### `AudioProcessorValueTreeState` (APVTS)

JUCE’s `AudioProcessorValueTreeState` is the shared parameter model. It registers named parameters with the host, stores their current values, offers atomic raw-value access for DSP-side reads, and keeps a hierarchical `ValueTree` that can be serialized. An editor attachment binds a visible slider or toggle to one APVTS parameter; the attachment sends GUI gestures into JUCE’s parameter API and reflects host automation back into the control. The APVTS is not the DSP kernel and it does not process audio. [PluginProcessor.h, lines 40–44] [PluginEditor.cpp, lines 670–691] [PluginEditor.cpp, lines 1189–1207]

The APVTS parameter value is native (for example Hz, milliseconds, or a coefficient). Hosts normally communicate a normalized 0–1 value; JUCE’s parameter range converts between that normalized coordinate and the native value. Separate IDs are the stable internal keys, while the parameter names are what hosts display. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 291–361]

### `PkDistDspKernel`

`PkDistDspKernel` owns the state that must persist between samples and blocks: parameter smoothers, filter histories, oversamplers, delay lines, the LI envelope, and DC-filter history. The processor owns one kernel for live audio. The sine-response worker and RMS-reference calculation can own separate private kernels, so their rendering never borrows or mutates the live kernel’s state. [PkDistDspKernel.h, lines 38–52] [PkDistDspKernel.h, lines 96–145] [SineResponseWorker.h, lines 53–65]

The kernel receives a `PkDistDspTargets` value snapshot at each block. It contains the selected curve parameters, worker-prepared curve maps, LI settings, Dry/Wet, RMS gain, DC mix, and oversampling flag. This explicit structure is the handoff from processor to DSP: the kernel does not query the GUI or walk the APVTS tree. [PkDistDspKernel.h, lines 19–36] [PkDistDspKernel.cpp, lines 399–446]

### Background workers

The processor’s `run()` thread coalesces curve changes, generates Linear random fractions, prepares static normalization maps, and renders the deterministic reference used for RMS Level Compensation. It publishes results as a complete versioned snapshot for the audio callback. The audio callback never waits for this work. [PluginProcessor.h, lines 119–143] [PluginProcessor.cpp, lines 1129–1273]

`SineResponseWorker` is a separate worker owned by the graph display. It receives a copy of the graph request, renders through its own kernel, and publishes a 513-sample waveform tagged with a generation number. Its short lock protects only request/result copying; the render runs outside the lock. [SineResponseWorker.h, lines 15–65] [SineResponseWorker.cpp, lines 42–105]

## 4.3 Follow one audio block

### Entry through `processBlock()`

When Max needs the next output block, it calls `PkDistAudioProcessor::processBlock()`. JUCE provides the buffer and a MIDI buffer; pkDist ignores MIDI and handles matching mono or stereo channels. The function measures callback duration for a diagnostic readout and disables denormal slow paths. [PluginProcessor.cpp, lines 420–438] [PluginProcessor.cpp, lines 503–522]

Before doing any curve work, the processor checks `Plugin On`. If it is off, it returns without changing the buffer. That is a dry passthrough and leaves Dry/Wet alone, so turning processing back on restores the previous mix setting. [PluginProcessor.cpp, lines 435–438]

### Current controls and prepared curve data are different inputs

For a normal parameter edit, `processBlock()` reads current raw parameter values into `rawSnapshot`, and separately reads the most recently published `preparedSnapshot`. The raw snapshot contains the current APVTS values and custom Linear state; the prepared snapshot contains derived affine maps, its source parameters, RMS metadata, and generation number. They serve different purposes: current controls are not themselves the prepared normalization coefficients. [PluginProcessor.cpp, lines 443–448] [PluginProcessor.cpp, lines 525–577] [PluginProcessor.cpp, lines 1022–1057]

The processor normally sends current curve parameters to the kernel while carrying the prepared snapshot beside them. It modifies the prepared copy’s filter cutoff and slope from the selected processing snapshot so filter setup follows the same chosen control set. The kernel then uses its smoothers for continuous values and the prepared snapshot for discrete stage state and curve maps. [PluginProcessor.cpp, lines 477–504] [PkDistDspKernel.cpp, lines 427–450] [PkDistDspKernel.cpp, lines 123–153]

### A concrete pending-randomization example

Press **Randomize All Stages**. The editor calls `beginRandomizationUpdate()`, changes the stage sliders through their parameter attachments, generates Linear random fractions, then calls `endRandomizationUpdate()`. The processor marks the update pending and active while the group is being changed, preventing the worker from preparing a partial mixture of old and new slider values. [PluginEditor.cpp, lines 1223–1232] [PluginProcessor.cpp, lines 689–704]

During the batch, the host may call `processBlock()` between any two messages. The processor sees `batchActive` and holds `preparedSnapshot.parameters`, the last complete curve, rather than combining some new controls with the previous random fractions. After the batch ends, it keeps holding the previous curve while the worker prepares the complete new curve. [PluginProcessor.cpp, lines 449–461]

The worker polls the atomic parameter snapshot, constructs new prepared maps if either curve-normalization mode is enabled, and computes RMS gain if RMS Level Compensation is enabled. Before publication it rechecks that the mailbox sequence has not changed, the current curve parameters still equal the source it rendered, the RMS reference settings still match, and a randomization batch has not restarted. If another edit arrived during the render, the worker discards that stale result and prepares the newer request on a later pass. [PluginProcessor.cpp, lines 1209–1272]

After publication, the audio callback accepts the new curve only when the prepared snapshot generation matches the latest submitted request and, for a randomized update, its source parameters match the current raw values. It then clears the pending flag and uses the new current controls. This check guarantees the held random curve is never assembled from mismatched slider and deviation generations; it does not mean ordinary control edits are all frozen until the worker responds. [PluginProcessor.cpp, lines 445–461]

### RMS gain generation check

RMS gain is another worker result, associated with the same requested generation. The processor starts with unity as the local normalization target. It uses the computed gain only when RMS is enabled, the request/result sequences match, and the prepared curve generation also matches the submitted sequence. If a curve update is pending or the gain belongs to another generation, it retains the kernel’s last safe normalization target. Thus a newly rendered gain cannot be paired with a different curve snapshot. [PluginProcessor.cpp, lines 463–475]

### Inside `PkDistDspKernel::process()`

`process()` receives one block of targets and advances its own DSP state. It first updates the prepared-curve transition state, sets smoothing targets, determines whether the oversampled branch is active, and splits a host block that exceeds its preallocated scratch-buffer size into chunks. These chunks preserve the same smoothers, filters, and delay histories. [PkDistDspKernel.cpp, lines 396–459]

For each input frame, the detector reads the original input. In stereo, it takes the larger absolute channel sample so both channels share one linked envelope and the stereo image does not shift. Attack and Release are milliseconds converted to per-sample coefficients. `CompansionEnvelope::nextGain()` smooths toward that linked peak and returns a positive gain; at minimum LI, it returns unity. [PkDistDspKernel.cpp, lines 460–505] [Compansion.h, lines 75–93] [Compansion.h, lines 106–138]

The original sample remains in the host buffer as the dry source. The wet copy is multiplied by the LI gain and stored in `preCompandedBuffer`. The gain itself is written to a delay line whose delay equals oversampling latency; the delayed value is kept in `compansionGainBuffers`. This lets pkDist later divide out the same gain that was applied to the matching sample, after the wet processing has incurred its latency. [PkDistDspKernel.cpp, lines 480–505] [PkDistDspKernel.cpp, lines 233–257]

### Two wet-rate branches

The normal-rate curve always evaluates the gain-adjusted wet signal. If Oversampling 4x is enabled, the kernel also upsamples that wet copy, evaluates a separate curve at four times the sample rate, and downsamples it. A smoothed `modeMix` crossfades the normal and 4× results. The 4× branch remains alive while its switch-off mix is above zero so the transition reaches a continuous endpoint. [PkDistDspKernel.cpp, lines 507–586] [PkDistDspKernel.cpp, lines 598–600] [PkDistDspKernel.cpp, lines 690–702]

The oversampler reports fixed latency during `prepare()`. The kernel delays the dry sample and normal-rate wet candidate by that amount; the 4× output carries the corresponding oversampler delay. It also aligns the LI gain by the same fixed amount. During a prepared-curve transition it uses alternate filter banks and alternate normal-rate alignment delays so the old and new complete curves can run in parallel without sharing incompatible filter histories. [PkDistDspKernel.cpp, lines 216–257] [PkDistDspKernel.cpp, lines 675–696]

### Figure 1b inside the sample loop

`evaluateChainSample()` loops over the current six-stage order. Each active memoryless stage receives the previous stage’s output. Polynomial uses its coefficient sum; Sinusoid adds the shaped sine contribution; Clipping blends toward a hard clamp. The Low Pass Filter is stateful, so the kernel processes it even while inactive to keep its history warm, but selects the unfiltered value unless its Active flag is true. [PkDistDspKernel.cpp, lines 115–156] [TransferCurve.h, lines 455–508]

When Normalize Multiple TC Stages is on, the kernel applies a prepared affine map after each active Polynomial, Sinusoid, and Clipping stage. It does not normalize after Linear or Exponential/Log, which have no separate per-stage maps, or after the Low Pass Filter. Normalize Final TC applies after every ordered stage. Figure 1b shows these two distinct insertion points. [PkDistDspKernel.cpp, lines 142–153] [TransferCurve.h, lines 710–743]

### Finish the wet path and mix

The kernel first crossfades the aligned normal-rate candidate and downsampled 4× candidate. It then divides by the time-aligned LI gain when that gain is above unity. RMS Level Compensation multiplies the resulting wet signal; while a prepared-curve transition is active, the old and new curves use their own RMS gains and are blended together. [PkDistDspKernel.cpp, lines 675–720]

Next the kernel evaluates a first-order 5 Hz DC blocker continuously and crossfades its result according to Remove DC. Finally, it blends the latency-aligned original sample with the processed wet signal using Dry/Wet, writing the result back into the host buffer. This is Figure 1a’s endpoint; the documented build then multiplies the blended output by a smoothed final-output gain for explicit preset-load and Randomize All transitions. [PkDistDspKernel.cpp, lines 721–729] [PkDistDspKernel.cpp, lines 795–837] [PkDistDspKernel.cpp, lines 721–729]

## 4.4 Follow one control change

### Ordinary GUI slider: Sinusoid Depth

The editor creates a `juce::Slider`, assigns the stable ID `depth`, and creates a `SliderAttachment` for the APVTS parameter with that ID. The attachment is the JUCE connection: it listens for APVTS/host updates and routes the user’s slider gesture back to the same registered parameter. The editor’s display callback formats the native value; it does not own a second DSP value. [PluginEditor.cpp, lines 694–730] [PluginEditor.cpp, lines 748–791]

The APVTS raw value is a lock-free atomic float. `processBlock()` loads it into a local parameter snapshot once per block rather than touching a GUI component. The kernel receives the copied structure and ramps continuous controls over about 20 ms, avoiding a sudden step when a user drags Depth or automation changes it. [PluginProcessor.h, lines 19–24] [PluginProcessor.cpp, lines 525–577] [PkDistDspKernel.cpp, lines 171–181] [PkDistDspKernel.cpp, lines 427–446]

Host automation joins this path at the parameter object. The host changes the parameter using a normalized value; JUCE maps it to native units, updates APVTS, and the next processor snapshot sees the new value. For controls with dependent state, APVTS also calls `parameterChanged()`. That listener runs on the thread that made the change, so it performs only short bookkeeping and leaves curve construction to the worker. [PluginProcessor.cpp, lines 263–289] [PluginProcessor.cpp, lines 711–778]

### Stage Order: one native parameter, one complete sequence

The host sees one stepped `Stage Order` parameter, not six independent positions. Its native integer index is decoded into a complete permutation. `parameterChanged()` updates `stageOrderPacked` once, so the audio callback reads all six stage identities from one atomic packed word. `setTransferCurveStageOrder()` also updates the normalized host parameter when a GUI action or complete text entry changes the sequence. [PluginProcessor.cpp, lines 334–356] [PluginProcessor.cpp, lines 733–744] [PluginProcessor.cpp, lines 585–610]

In the GUI, typing a six-letter order is validated as one whole permutation. The processor then publishes that full order, and a timer refreshes the visible field if the change came from the host or preset loader. This avoids six intermediate sequences that might duplicate or omit a stage. [PluginEditor.cpp, lines 1023–1046] [PluginEditor.cpp, lines 1048–1067] [PluginEditor.cpp, lines 1858–1877]

### Linear controls: parameter values plus mode and random data

Linear has four APVTS parameters but also custom state: a mode flag and seven stored random fractions. Changing Position or Deviation selects the deterministic two-segment mode. Changing # of Segments or Max Deviation selects random mode and requests fresh deviations. The editor’s Rand action changes the four visible values and publishes fractions inside a randomization batch so the worker sees one coherent result. [PluginProcessor.cpp, lines 750–777] [PluginEditor.cpp, lines 1090–1103] [PluginEditor.cpp, lines 1133–1141]

The fractions are doubles stored as packed bit patterns in lock-free integer atomics. A sequence counter marks a write in progress; the reader accepts the seven values only when the sequence is unchanged before and after the copy. This preserves exact preset precision without blocking `processBlock()`. [PluginProcessor.h, lines 191–209] [PluginProcessor.cpp, lines 814–858]

## 4.5 Thread boundaries, publication, and generations

### Why the audio callback cannot wait

An audio callback has a deadline: the host needs the output block before the next block is due. A lock, file read, dynamic allocation, or a potentially long curve-range scan in the callback could miss that deadline and create an audible glitch. pkDist therefore prepares curves and renders RMS references on its processor worker, and renders the Sine Response on a different worker. The live kernel only reads prepared snapshots and advances already-created state. [PluginProcessor.cpp, lines 420–424] [PkDistDspKernel.cpp, lines 390–394] [PluginProcessor.cpp, lines 1129–1138]

An **atomic** is a value that concurrent threads can read/write without a data race; the processor asserts that the atomic types used for callback access are always lock-free on the target. A **snapshot** is a copied set of related values representing one moment in control state. A snapshot avoids the audio thread walking a mutable parameter tree while the UI or worker edits it. [PluginProcessor.h, lines 16–24] [PluginProcessor.cpp, lines 525–577]

{{CONTROL_FLOW}}

### Worker input mailbox

The processor worker needs a consistent group of 42 values, including continuous parameters, Linear random fractions, stage order, Active flags, normalization switches, and mode. `publishNormalizationSnapshot()` marks the mailbox sequence odd while writing and even when complete. The worker reads all slots and accepts them only if the sequence is the same even number on both sides of the copy. If a writer is active or the sequence changed, it skips that read and polls again. [PluginProcessor.h, lines 166–181] [PluginProcessor.cpp, lines 919–1019]

This is a bounded synchronization pattern, not a mutex that can block audio. The publisher may use short atomics to mark a complete mailbox; the audio callback never waits for the worker. `run()` polls every 5 ms, skips work while a randomization batch is active, and coalesces rapid edits to the newest request. [PluginProcessor.cpp, lines 1165–1181]

### Curve preparation and RMS calculation

When the worker accepts a new input snapshot, it prepares static curve normalizers only if Normalize Final TC or Normalize Multiple TC Stages is enabled. Preparation scans the ordered curve’s range and builds affine scale/offset maps; this can be much more work than a sample evaluation and belongs off the audio thread. If RMS Level Compensation is enabled, the worker separately renders a deterministic complete-wet reference using a private kernel and computes its gain. [PluginProcessor.cpp, lines 1229–1255] [TransferCurve.h, lines 684–743] [PkDistDspKernel.cpp, lines 852–952]

Before publishing, the worker checks that the request sequence is still current, the mailbox has not changed, current curve parameters still match its snapshot, the RMS reference settings are still equal, and randomization is not mid-batch. A new edit arriving during preparation makes the old computation stale, so that work is dropped rather than published as if current. [PluginProcessor.cpp, lines 1256–1272]

### Prepared output mailbox

The worker publishes the source curve parameters, per-stage affine maps, final map, RMS metadata, flags, and generation in the prepared-curve mailbox. The RMS gain and its `computedNormalizationSequence` are also published through separate atomics; the callback requires both the prepared generation and the separate result sequence to match before using the new gain. An odd/even publication sequence protects the mailbox copy. The reader makes at most eight attempts and otherwise retains its prior local snapshot, so the audio callback never waits indefinitely. [PluginProcessor.h, lines 182–189] [PluginProcessor.cpp, lines 1022–1126]

The generation is the request’s sequence number. `processBlock()` calls a result ready only when the prepared snapshot matches the latest submitted request and, if RMS is enabled, the separate computed-RMS sequence matches it too. On an ordinary edit, current raw values normally go to the kernel alongside the last prepared maps; the kernel either promotes them directly or crossfades prepared state when maps, filters, stage order, Active flags, or gain require it. For Randomize All Stages, the pending/batch flags make the processor hold the previous complete curve until the source parameters and prepared generation match. A successful preset load and Randomize All Stages also increment a final-output transition sequence. The kernel keeps the old sound during a 20 ms gain ramp down, installs the new state only once the output is silent and the target is ready, waits for internal curve and parameter transitions to settle, and then ramps up over 20 ms. A newer request replaces the transition sequence, so a late worker result cannot switch the audible curve after the gain has returned to unity. [PluginProcessor.cpp, lines 443–475] [PkDistDspKernel.cpp, lines 321–387]

## 4.6 State restoration and graph generation

### Host session state

When a host saves its project, it calls `getStateInformation()`. pkDist copies the APVTS `ValueTree`, adds custom properties for Linear mode, all seven exact deviations, Active flags, and the formatted stage sequence, converts the tree to XML, and wraps that XML in JUCE’s binary state format expected by the host. This is project/session recall, not a `.pkdist` disk file. [PluginProcessor.cpp, lines 1350–1388]

On reopening, the host calls `setStateInformation()`. The processor parses the host data, reads custom values before replacing APVTS state, temporarily suppresses dependent parameter side effects, then restores the order, six Active flags, Linear mode, and precise deviations. It re-enforces the Attack/Release relationship after the complete state is applied. A legacy stage-order encoding can also be parsed. [PluginProcessor.cpp, lines 1390–1559]

### `.pkdist` preset load

The editor’s Save/Load buttons open asynchronous file choosers on the message thread. They do not perform file I/O from `processBlock()`. Save asks the processor to serialize its current host-ordered parameters plus Linear mode and deviations. Load reads the file, then calls `loadPresetXmlText()`. [PluginEditor.cpp, lines 1251–1335] [PluginProcessor.cpp, lines 1561–1609]

`loadPresetXmlText()` first builds a staged state tree and validates every required current host-visible parameter, its native range and legal interval, the Stage Order integer, the Attack/Release pair, the deviation mode, and all seven indexed finite fractions. No live APVTS state changes until the entire file passes. The staged tree is then sent through `setStateInformation()` so the GUI attachments, packed order, host values, worker snapshots, and DSP converge through the shared state route. [PluginProcessor.cpp, lines 1611–1714] [PluginProcessor.cpp, lines 1716–1788]

The state file keeps the exact random shape by storing the mode and each double fraction. Max Deviation and # of Segments describe how those fractions are used but are not substitutes for the fractions themselves. The loader restores the exact array after parameter values are staged, so the next worker-generated shape is not allowed to overwrite the just-loaded shape. [PluginProcessor.cpp, lines 1590–1605] [PluginProcessor.cpp, lines 1762–1788]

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

The editable manuscript is `User Manual Draft 0.3.md`; the builder is `build_manual_0_3.swift`. It draws both signal-flow figures, the control/state flow, and sinusoid plots as vector artwork, and writes this PDF. Run it from the pkDist project root with `swift '_User Manual/build_manual_0_3.swift'`. Drafts 0.1 and 0.2 remain preserved. The editor capture is an earlier build and host checks remain outstanding; see the Draft 0.3 review checklist.
