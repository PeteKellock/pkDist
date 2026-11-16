# pkDist preset sound-design harness

The harness source and this guide live in `_Presets/Preset Test Harness/`.

This standalone CMake target evaluates deliberately authored preset candidates
through pkDist's production `prepareTransferCurve()` and `PkDistDspKernel` code.
It writes each candidate with `PkDistAudioProcessor::createPresetXmlText()`,
reloads the exported file with `loadPresetXmlText()`, verifies host parameter
values and the exact Stage Order/Linear mode/seven stored deviations, then
renders the signal bank from the restored state.

## Build and run

From the pkDist project root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --config Release --target pkDist_VST3 pkDist_preset_sound_design_harness
build/pkDist_preset_sound_design_harness --work-dir build/preset-sound-design --preset-dir _Presets
```

`--work-dir` receives candidate presets and `candidate-summary.csv`. `--preset-dir`
receives the 12 numbered bank `.pkdist` files. The comparison sheet, per-signal
CSV, notes, and raw/level-matched float WAVs are written to
`_Presets/Preset Harness Results/12-Preset Bank/`. Older result files remain in
place. A rerun overwrites only the 12 numbered bank files and that new results
subfolder; other preset files directly in `_Presets/` are left alone.

The signal bank and analysis rules are documented in
`_Presets/Preset Harness Results/12-Preset Bank/Comparison Sheet.md`. Candidate
parameters and names are defined in `makeCandidates()`; `isPilotCandidate()`
selects the 12 exported designs, while the historical Soft Brass configuration
is retained as an analysis-only reference.

No Max listening is automated. Use the supplied Max/Poikilophone checklist in
`_Presets/Preset Harness Results/12-Preset Bank/Preset Notes.md` to audition the
bank and compare measured descriptions with what you hear.
