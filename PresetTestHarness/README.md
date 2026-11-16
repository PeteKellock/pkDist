# pkDist preset sound-design harness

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
cmake --build build --config Release --target pkDist_preset_sound_design_harness
build/pkDist_preset_sound_design_harness --work-dir build/preset-sound-design --preset-dir _Presets
```

`--work-dir` receives candidate presets and `candidate-summary.csv`. `--preset-dir`
receives the three final pilot `.pkdist` files and `Preset Harness Results/`,
which contains the CSV comparison, Markdown notes, and raw/level-matched float WAVs.
The harness preserves existing preset files and overwrites only its three named
pilot files and generated results when rerun.

The signal bank and analysis rules are documented in
`_Presets/Preset Harness Results/Comparison Sheet.md`. Candidate parameters are
defined in `makeCandidates()`; the selected pilot IDs are identified by
`isPilotCandidate()` and mapped to final filenames in `run()`.

No Max listening is automated. Use the supplied Max checklist in
`Preset Notes.md` to evaluate the level-matched clips and confirm whether the
measured sound descriptions match what you hear.
