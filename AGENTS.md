# pkDist — Project Instructions

## Project purpose and current status

pkDist is a personal, non-commercial JUCE audio distortion plug-in and a learning project for C++, Git, GitHub, VS Code, CMake, and audio plug-in development. The current implementation is a configurable transfer-curve effect; it is no longer the initial single-knob prototype.

At the time these instructions were updated (2026-10-29):

- The current branch is `main` at `1abb8d6` (`WIP: first transfer curve integration`).
- The user reports that the Release ARM64 VST3 has been tested successfully in Ableton Live.
- The six AA design files are tracked under `_Design_Specs/`. The local ZIP archive in `_Design_Specs/vAA/` is excluded by `.gitignore`; the vAB GUI mock-up is a local, untracked reference. Preserve these files unless the user explicitly asks to change them.

These are a dated repository snapshot, not permanent requirements. Check Git before each task and preserve existing user changes.

## Shared working folders

- Names beginning with `_` are shared working folders. Both Pete and Codex may add or edit files there. Expect manual edits and preserve them when making changes. Examples include `_Presets/`, `_Design_Specs/`, `_Test Results/`, and `_User Manual/`.
- Names without a leading `_` are Codex-managed. Pete generally leaves their contents to Codex. Apply the scope of each task and normal Git instructions when working in them.

## Project layout and build

- C++17, JUCE, and CMake are used. `CMakeLists.txt` expects JUCE at `../JUCE` relative to the project root.
- The JUCE shared-code target is `pkDist`; `pkDist_VST3` is the VST3 build target and the project currently builds the VST3 format only.
- Keep the project structure and CMake configuration suitable for future Windows builds.
- The established local build directory is `build/`, configured as Release for Apple Silicon with `CMAKE_OSX_ARCHITECTURES=arm64`.
- Configure and build from the project root with:

  ```sh
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
  cmake --build build --config Release --target pkDist_VST3
  ```

- The expected bundle is `build/pkDist_artefacts/Release/VST3/pkDist.vst3`; its executable is `Contents/MacOS/pkDist`. CMake runs ad-hoc code signing after the bundle is built.
- Check the actual build output for compilation and linking; do not infer freshness from a successful exit code or a pre-existing bundle. Verify the executable path and architecture when requested (for example, with `file` and `lipo -archs`).
- Keep build products in the ignored `build/` directory. Do not delete generated files or user data as housekeeping without authorization.
- The CMake test executable and CTest test are both named `pkDist_transfer_curve_tests`. Do not call this target `pkDistTest` or rename it without being asked.

## Current plug-in implementation

### Audio path and transfer curve

The plug-in accepts matching mono or stereo input/output layouts. For each sample, it evaluates a memoryless transfer function, optionally applies normalization and DC removal, then blends the processed result with the dry input using Amount:

```text
output = input + Amount * (processed - input)
```

The source defines the transfer curve as follows. `a2`–`a5` are polynomial coefficients; `D`, `F`, and phase define the sinusoidal term; `C` controls the clipping blend; and `R` controls the clipping threshold:

```text
polynomial = x + a2*x^2 + a3*x^3 + a4*x^4 + a5*x^5
shaped = polynomial + D * sin(2*pi*F*x + phase)
clipBlend = sqrt(clamp(C, 0, 1))
clipThreshold = 1 - 0.95 * clamp(R, 0, 1)
curve(x) = (1 - clipBlend)*shaped
           + clipBlend*clamp(shaped, -clipThreshold, clipThreshold)
```

Phase is stored in degrees and converted to radians in the curve evaluation. The coefficient, depth, frequency, phase, clipping, and threshold mappings below are taken from the current APVTS parameter definitions; do not silently change these ranges or defaults.

### Parameters

All parameters are APVTS parameters, attached to the UI and available to the host. The nine curve values, Amount, normalization gain, and DC-removal mix use 20 ms linear smoothing; Normalize itself controls the normalization path. Current ranges, increments where explicitly defined, and defaults are:

| Parameter | Range | Increment | Default |
| --- | ---: | ---: | ---: |
| Amount | 0–1 | No explicit interval | 0 |
| a2, a3, a4, a5 | −2–2 each | 0.01 | 0 each |
| Depth D | 0–1 | 0.01 | 0 |
| Frequency F | 0–10 | 0.05 | 0 |
| Phase | 0–180 degrees | 1 degree | 0 |
| Clipping amount C | 0–1 | 0.01 | 0 |
| Clip threshold R | 0–1 | 0.01 | 0 |
| Normalize (RMS) | Boolean | — | Off |
| Remove DC Offset | Boolean | — | Off |

The APVTS state is serialized as XML for host state save/restore. The UI's Reset Sliders and Randomize Sliders buttons affect only the nine transfer-curve sliders; they do not change Amount or either toggle.

### Normalization and DC removal

- Normalize (RMS) computes static loudness compensation from a deterministic broadband reference at four input amplitudes. It compares dry and wet RMS, with gain capped at 10×. A worker thread calculates the gain from a mailbox snapshot; stale results are discarded. The audio callback uses a result only when its sequence matches the latest submitted snapshot and applies existing gain smoothing.
- Remove DC Offset crossfades to a first-order 5 Hz high-pass on the normalized processed signal before the Amount dry/processed blend. It has its own smoothed mix control.
- Do not add oversampling, other distortion algorithms, psychoacoustic-similarity evaluation, or other deferred systems unless the user explicitly requests them.

### User interface and graphs

- The editor has an Amount horizontal slider and numeric value, nine labelled/value-displayed transfer-curve sliders arranged under Polynomial, Sinusoid, and Clipping groups, Normalize (RMS) and Remove DC Offset toggles, Reset Sliders and Randomize Sliders buttons, and two graphs.
- The transfer-curve graph samples the normalized static transfer curve from `x=-1` to `1`. The second graph shows the memoryless response to a two-cycle sine input. It does not include the Amount dry blend or DC blocking; its footer states that DC blocking is excluded.
- The graph refreshes at 15 Hz when transfer-curve parameters change. Its vertical display range is fixed at −1.5 to 1.5.
- The editor displays the generated build timestamp. This is informational and does not replace checking which executable was built.

## Coding and collaboration preferences

- Prefer straightforward, readable C++ and JUCE conventions. Make focused, incremental changes and avoid unnecessary abstractions, dependencies, or features.
- Work in small steps. Explain the current step briefly, then wait for the user's result or approval before proceeding to the next substantial stage.
- Keep the audio callback real-time safe: do not add file I/O, blocking work, dynamic allocation, or locks there. Static normalization calculations belong on the existing worker thread or another explicitly designed non-audio path.
- Preserve existing behaviour unless the requested change requires otherwise. Do not change the distortion curve, parameter mappings, UI, or project identity as incidental cleanup.
- When the user requests a plan-first approach, explain proposed source changes and wait for approval before editing. Otherwise, use judgment and proceed within the task's scope.
- The user prefers CLI commands to be run through the VS Code integrated terminal and prefers exact commands with brief explanations when terminal instructions are needed.
- The user is an experienced C programmer learning this C++/JUCE workflow. Explain unfamiliar concepts briefly, avoid excessive alternatives, and verify important results rather than assuming a command or save succeeded.
- Do not commit or push unless explicitly asked. Never switch branches, reset, revert, discard user changes, or perform unrelated cleanup without explicit authorization.

## Testing and reporting

- Use CMake as the build-system entry point. When a build is requested, report configuration, target, actual compile/link evidence, and any errors accurately.
- The current unit test target is `pkDist_transfer_curve_tests`; its CTest name is also `pkDist_transfer_curve_tests`. Run tests only when requested.
- Do not claim a host test, build, or verification was performed unless it was actually performed in the current task. The user's Ableton Live test is user-reported.

## Naming

- Project and plug-in name: `pkDist`.
- Current CMake test target: `pkDist_transfer_curve_tests`.
- Do not use the name “Poik” for this project.
