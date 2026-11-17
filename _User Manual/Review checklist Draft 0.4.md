# pkDist User Manual Draft 0.4 — review checklist

Documented source: Git commit `52d450eb8811fae83db76d2a86edcde44b8f8114`.
Documented artifact: Release ARM64 VST3, build identifier `2026-11-17 15:51:11`.

Remaining host checks require testing beyond opening the plug-in editor. The manual marks measurements and code-derived predictions separately from listening observations.

## Max

1. Open the Release VST3 at `build/pkDist_artefacts/Release/VST3/pkDist.vst3` in a fresh `vst~`/`mcs.vst~` instance. Send `params`; record the actual row numbers and names. Check whether the standard `Bypass` adapter appears in the list. The source registers 40 APVTS parameters in the order listed in Reference Manual; Max row numbering and the extra wrapper row are not claimed as verified.
2. Confirm **Plugin On** polarity with **Dry/Wet** at `0.37`: set Plugin On to normalized `1`, then `0`, and confirm processing toggles while Dry/Wet remains `0.37`. If Max lists standard **Bypass**, test it separately and confirm its polarity is inverse. Record the actual row or accepted name syntax before using a pasteable Stage Order message. To verify Stage Order, set index `422` as normalized value `422/719` (`0.5869262865`); the editor should show `SPCELF`.
3. Run Tutorials 1–4 exactly as written. For Tutorial 2, compare the three Freq Scaling values; for Tutorial 4, confirm the `±0.43` clip limit and compare 1:1 with 8:1 while keeping RMS off, then turn RMS on separately. Add listening observations only after auditioning the settings.
4. On a sustained note or chord, press **Randomize All Stages**, then load a preset. Check that the old sound fades down, the new state switches at silence, and sound fades back up without a click. The expected ramps are 20 ms down and 20 ms up; the total dip can last longer while preparation and internal transitions finish.
5. Load `01 Soft Brass.pkdist` and `02 Tidal Glass.pkdist`; compare against dry with matched input level. The offline results in `_Presets/Preset Harness Results/12-Preset Bank/` are measurements, not host listening results.
6. Load a preset, edit a parameter, save the Max patch, quit/reopen Max, and verify both the edited value and displayed preset filename return. Repeat with a name originating from **Save Preset** and from **Load Preset**.

## Screenshot, figures, and build

- Screenshot complete: opened the Release ARM64 VST3 in Max 9.1.1 and confirmed the editor’s visible build identifier `2026-11-17 15:51:11`. The identifier is visible in the rebuilt PDF on page 6; callouts 1–5 were checked against the panels and graphs. Capture: `pkDist User Manual Draft 0.4 Max capture.png`. The original `_Test Results/Screenshot 2026-11-14 at 17.37.58.png` remains preserved.
- Figures complete: pages 4 and 5 are inserted from `pkDist-replacement-pages-4-5.pdf` at the supplied 612 × 792 pt page dimensions. Rendered comparisons are pixel-identical to the supplied pages; the supplied PDF contains no image XObjects, and its vector artwork is preserved.

## Ableton Live

Install the ARM64 VST3, enable VST3 in Live preferences, wait for scanning, insert pkDist on an audio track, and check parameter automation and Plugin On/host bypass. Save and reopen a Set to verify state recall, including the displayed preset name and a parameter edited after preset load. This build has not been opened in Live as part of this manual pass.

## Windows

No verified Windows build or installation path is available. Add Windows instructions only after a Windows VST3 and install workflow are verified.
