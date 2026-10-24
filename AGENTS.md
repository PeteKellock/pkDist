# pkDist — Agent Instructions

## Project goal

Develop pkDist, a high-quality audio distortion plugin for personal, non-commercial use. The project is also intended to teach the user agentic coding, Git, GitHub, VS Code, CMake, and audio-plugin development.

The initial aim is to build a simple, working replacement for the basic soft-clipping functionality of iZotope Trash 2, then extend it incrementally.

## Technology

- Language: C++.
- Framework: JUCE.
- Build system: CMake.
- Primary editor: VS Code.
- Initial platform: macOS on Apple Silicon.
- Initial plugin format: VST3.
- Testing host: Max/MSP, using `vst~`.
- Keep the project structure and build configuration suitable for adding Windows support later.

## Initial scope

The first working version should have:

- A single audio-distortion algorithm: soft clipping.
- One user-facing parameter, Amount, controlling the distortion.
- A simple graphical interface with one Amount knob.
- Correct handling of audio processing and parameter changes.
- A working macOS VST3 build that can be tested in Max/MSP.

Do not implement oversampling, additional distortion algorithms, complex modulation, presets, or elaborate interface features yet. These can be considered after the basic plugin works reliably.

## Coding approach

- Prefer straightforward, readable code over clever abstractions.
- Keep C++ complexity to a minimum where practical.
- Avoid unnecessary classes, layers, dependencies, and design patterns.
- Follow JUCE conventions where appropriate.
- Make small, understandable changes rather than large rewrites.
- Do not introduce features that have not been requested.
- Preserve working functionality when modifying the project.

## User's working preferences

- The user is an experienced coder, particularly in C, but is learning this C++ audio-plugin workflow and agentic coding.
- Explain unfamiliar concepts and commands briefly and precisely.
- When giving terminal instructions, provide exact commands and explain what they do.
- Work incrementally: give the user a manageable next step, then wait for the result before proceeding.
- Avoid unnecessary background explanations and excessive lists of alternatives.
- Respect the user's existing coding style preferences when these are specified.
- Do not assume that a command succeeded or a file was saved; verify important results.

## Build and testing

- Use CMake as the project's build-system entry point.
- Ensure the project can be built reproducibly.
- Test each meaningful change where practical.
- Report build errors accurately; do not claim a successful build without evidence.
- Prioritise a working VST3 plugin over premature optimisation.
- Keep audio processing safe for real-time use: avoid memory allocation, file I/O, blocking operations, and unnecessary locking in the audio-processing callback.
- Add oversampling only as a later, deliberate improvement.

## Git workflow

- Keep changes focused and understandable.
- Use meaningful commit messages.
- Do not discard user changes or perform destructive Git operations without explicit permission.
- Explain before performing significant repository or build-configuration changes.
- Do not push to GitHub unless the user has asked for it or explicitly approved that step.

## Working procedure

1. Inspect the existing project before making changes.
2. Explain the proposed next step briefly.
3. Make the smallest sensible change.
4. Build or test where appropriate.
5. Report what changed, what was tested, and any remaining problems.
6. Wait for the user's input before moving to the next substantial stage.

## Important naming

- Plugin/project name: pkDist.
- Test harness name: pkDistTest.
- Do not use the name "Poik" for this project.