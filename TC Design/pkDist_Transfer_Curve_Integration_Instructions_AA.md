# pkDist Transfer-Curve Integration Instructions — Design AA

**Purpose:** Integrate the frozen **transfer-curve design AA** into the existing pkDist JUCE plugin, while preserving the working plugin framework and implementing changes incrementally.

**Versioning convention**
- The pkDist project uses numeric versions (for example, v00, v01, v02).
- Transfer-curve algorithm/design work uses lettered versions: **AA**, AB, AC, and so on.
- This specification refers to transfer-curve design **AA**. Do not rename it to v00 or confuse it with a numeric pkDist project version.

## 1. Project and reference locations

**pkDist repository:**
`/Users/petekellock/_AgenticCoding/pkDist`

**Transfer-curve reference directory:**
`/Users/petekellock/_AgenticCoding/pkDist/Transfer Curve Design/`

The current AA package contains these five substantive reference files:

- `pkDist_transfer_curve.html` — frozen interactive simulator and its behaviour.
- `MATHEMATICS.md` — equations and definitions.
- `README.md` — simulator usage and frozen-behaviour summary.
- `Transfer Curve Design vAA.docx` — design history and earlier iterations.
- `Screenshot of mockup UI.png` — visual reference for the intended UI.

Read all five files before proposing implementation. Treat the HTML and `MATHEMATICS.md` as the authoritative frozen simulator specification; use the Word document for design history and the screenshot for UI guidance.

The directory path above is the intended reference location. First check that the files are actually present there. If they are absent or stored in a different subfolder, report what you find and ask Pete where the package should reside. Do not move, rename, overwrite, or delete files to resolve a path mismatch.

## 2. First task: inspect and plan only

**Do not edit or create project files during this first task.**

1. Read and follow the repository's `AGENTS.md`.
2. Inspect the existing source, CMake configuration, Git status, and recent commits.
3. Read all five AA reference files.
4. Compare the existing plugin with the AA specification.
5. Produce a concise implementation plan covering:
   - files likely to change;
   - the transfer-function implementation and parameter controls;
   - derived-value calculation and safe communication with the audio thread;
   - the UI and graph-rendering approach;
   - normalization and DC-blocking behaviour;
   - automation and saved state;
   - build and verification steps;
   - any unresolved decisions that require Pete's approval.

Do not implement anything until Pete has reviewed and approved the plan.

## 3. Preserve the existing plugin

Use the current working pkDist project as the baseline. Preserve unless Pete explicitly approves a change:

- the existing JUCE/CMake project structure and VST3 target;
- plugin identity/name, `pkDist`;
- the existing overall **Amount** control and its intended role;
- the build-time/version/date label and its existing mechanism;
- existing parameter automation and state-saving behaviour where practical;
- all user-created files and all AA reference materials.

Do not replace the plugin with a standalone HTML application or copy the simulator's browser code into the real-time audio path.

The existing Amount control's relationship to the new transfer-function controls is unresolved. Inspect how it currently works, then propose a clear way to retain it. Do not silently redefine or remove it; ask Pete before implementation if its intended role remains ambiguous.

## 4. Transfer function and controls

Implement the frozen AA simulator's mathematical behaviour unless a discrepancy or ambiguity is identified and approved before coding.

### 4.1 Polynomial plus sinusoid

For input sample `x`:

`s(x) = x + a2*x^2 + a3*x^3 + a4*x^4 + a5*x^5 + D*sin(2*pi*F*x + phi)`

- Convert phase `phi` from degrees to radians.
- Include controls for `a2`, `a3`, `a4`, `a5`, sinusoid depth `D`, frequency `F`, and phase.
- Use the ranges, increments, labels, and initial values specified in `pkDist_transfer_curve.html`, unless Pete approves a change.

### 4.2 Clipping blend

`c = sqrt(C)`, with clipping amount `C` in `[0, 1]`.

`T = 1 - 0.95*R`, with threshold control `R` in `[0, 1]`.

`q(x) = max(-T, min(T, s(x)))`

`y(x) = (1-c)*s(x) + c*q(x)`

The square-root response for clipping amount is intentional. Preserve the reference behaviour.

### 4.3 Static normalization

Use **static transfer-curve normalization**, not dynamic loudness normalization.

Estimate or calculate the maximum absolute transfer output over `x` in `[-1, 1]`, including interior extrema:

`P = max(abs(y(x))) for x in [-1, 1]`

If Normalize is enabled and `P > 0`, use `G = 1/P`; otherwise use `G = 1`.

The normalized transfer output is `G*y(x)`.

- Recalculate the derived gain when relevant parameters change, not for every audio sample.
- Do not assume the extrema occur only at `x = -1` or `x = +1`.
- Do not implement a dynamic peak follower or automatic loudness controller in this initial version.
- A fixed-grid peak estimate may be a starting point, but state its accuracy and whether a more reliable extrema search is warranted.
- Avoid clicks when parameter changes alter the gain; propose a suitable smoothing approach in the plan.
- Normalization targets peak transfer-curve output, not perceived loudness.

### 4.4 DC offset: plugin behaviour differs intentionally from simulator behaviour

The frozen simulator's **Remove DC Offset** checkbox estimates and subtracts the mean of output samples generated by a two-cycle sine input. That is useful for simulator curve comparison, but it is not a general solution for arbitrary live audio.

For the initial plugin design, use an optional **DC-blocking high-pass filter with a nominal cutoff around 5 Hz**, controlled by Remove DC Offset.

- Process the filter sample-by-sample with persistent state; do not calculate a large windowed mean for every sample.
- Handle stereo channels independently and handle sample-rate changes and reset/state behaviour safely.
- Document that a 5 Hz high-pass filter slightly affects very low frequencies.
- Make the processing order explicit. The intended starting order is: transfer function and clipping blend, optional static normalization gain, then optional 5 Hz DC blocker.
- Do not also apply the simulator's static curve-mean subtraction unless Pete explicitly approves that additional behaviour.

This is a deliberate difference between the frozen simulator and the plugin's real-time implementation. Preserve the simulator unchanged as the AA reference.

## 5. UI expectations

Use the HTML and supplied screenshot as functional and visual references. Adapt them to the existing JUCE plugin UI while retaining the existing Amount control and build-time label.

Reference controls:
- **Polynomial:** `a2`, `a3`, `a4`, `a5`
- **Sinusoid:** depth `D`, frequency `F`, phase in degrees
- **Clipping:** amount `C`, threshold `R`
- **Options:** Normalize and Remove DC Offset
- **Buttons:** Reset Sliders and Randomize Sliders
- **Graphs:** Transfer Curve and Sine Input → Output, displaying two sine cycles

Assess a practical window size and layout rather than copying the HTML layout blindly. Propose how graphs will be rendered and refreshed without doing graph work or allocating memory in the audio callback.

Keep the existing Amount control. If the right way to combine it with the new controls is unclear, present options and ask Pete before coding.

## 6. Real-time audio and implementation quality

- Keep the audio callback efficient, deterministic, and free of avoidable allocations, locks, file I/O, and graph rendering.
- Do not perform large peak-search loops in the audio callback. Calculate derived values when parameters change and transfer them safely to the audio thread.
- Preserve current mono/stereo layout support.
- Avoid abrupt parameter or derived-gain discontinuities where practical; identify necessary smoothing in the plan.
- Preserve parameter automation and plugin state persistence.
- Avoid unnecessary dependencies and unrelated refactoring.

## 7. Git and file safety

- Report the initial Git status before making any changes.
- Preserve all existing tracked and untracked user work.
- Do not delete, move, overwrite, or rename any AA reference files.
- Do not reset or discard untracked changes.
- Do not commit or push unless Pete explicitly asks.
- After approval, work in small, reviewable stages and build after each stage.

## 8. Acceptance and verification

Include these checks in the implementation plan:

1. CMake Release build of `pkDist_VST3` succeeds.
2. The VST3 loads in Ableton Live.
3. Plugin identity and build-time/version/date label remain correct.
4. The existing Amount control remains, with its role documented and agreed.
5. Transfer-function equations and control ranges match the frozen AA reference.
6. Normalization is static and is not recalculated per audio sample.
7. The optional DC blocker uses a nominal cutoff near 5 Hz.
8. Parameter automation and saved state continue to work.
9. UI controls and graphs remain responsive, with no graph rendering in the audio callback.
10. All reference files remain untouched.

## 9. Required first response from Codex

After inspection, return **the implementation plan only**. Do not edit or create files, build, commit, or start implementation during this first task.

Explicitly identify:
- how the existing Amount control currently works and options for retaining it;
- any mismatch between the AA simulator and the proposed plugin behaviour;
- the proposed order of transfer processing, normalization, and DC blocking;
- any decision that requires Pete's approval.
