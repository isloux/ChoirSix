# AGENTS.md

Guidance for AI coding agents working on ChoirSix, a 6-voice diatonic harmonizer audio plugin
(VST3 + Standalone) by Subterra Software. C++23, JUCE 9.0.6, CMake, Catch2 3.16.1.
See README.md for the user-facing overview and RELEASE.md for the release process.

## Build, test, validate

Windows (primary platform, shell commands below work from PowerShell or Git Bash):

```powershell
cmake --preset vs2022                                   # configure (fetches JUCE + Catch2)
cmake --build --preset vs2022-release --parallel        # build plugin and tests
ctest --preset vs2022-release                           # run all tests
pwsh scripts/pluginval.ps1 -Config Release -Strictness 5  # validate the built VST3
```

- macOS uses the `xcode` / `xcode-release` presets (CI only so far; not tested on a Mac).
- Run one test binary or tag directly, e.g. `build/vs2022/tests/Release/choirsix_tests.exe "[engine]"`.
  DSP tags: `[diatonic]`, `[detector]`, `[shifter]`, `[engine]`.
- The CPU benchmark is hidden from ctest: `choirsix_tests.exe "[.bench]"`.
- `build/` and `tools/` are git-ignored; never commit them.
- Always build **and run the tests** after a change. `choirsix_plugin_tests` loads the built VST3
  like a host would, so build the whole tree rather than only the test target.
- CI (`.github/workflows/ci.yml`) runs configure, build, ctest and pluginval on Windows and macOS.

## Architecture

Two layers with a strict dependency direction: `src/plugin/` -> `src/dsp/`, never the reverse.

- `src/dsp/` is the DSP core: **pure C++23 header-only, no JUCE includes**. It is the
  `choirsix::dsp` INTERFACE target and is unit-tested by `choirsix_tests`. Signal flow in
  `HarmonizerEngine.hpp`: pitch detector (YIN) -> note tracker -> diatonic mapper ->
  `kNumVoices` x [pitch shifter -> delay -> level/pan] -> stereo, plus feedback and a loop delay.
- `src/plugin/` is the JUCE layer: `PluginProcessor`, `Parameters`, `Presets`, `MidiLearn.h`,
  and the editor under `PluginEditor.*` and `ui/` (vector-drawn, resizable).
- `src/dsp/Config.hpp` holds the engine constants (`kNumVoices`, delay/feedback limits, ...).
  Changing `kNumVoices` resizes the engine, parameter set and UI; tune constants there, not inline.

### Adding a source or test file
- Plugin sources are listed once in `CHOIRSIX_PLUGIN_SOURCES` in the root `CMakeLists.txt`; that list
  feeds both the plugin and `choirsix_plugin_tests`. Add new `.cpp` files there.
- Test files must be added by name to `tests/CMakeLists.txt`: DSP tests to `choirsix_tests`
  (no JUCE), plugin/UI tests to `choirsix_plugin_tests`.

## Conventions

- **Real-time safety.** Code on the audio thread must not allocate, lock, throw, or do I/O.
  Buffers are sized in `prepare()` for the maximum sample rate (`kMaxSupportedSampleRate`).
- **Feedback paths must always decay.** Loop gains stay below 1 (`kMaxFeedbackGain`,
  `kMaxLoopFeedbackGain`), and recursive paths go through the helpers in `Safety.hpp`
  (soft clipper, DC blocker, damping, denormal flush, NaN guard). Don't bypass them.
- **No pitch bend on delay changes.** Delay time changes crossfade (`kDelayCrossfadeSeconds`);
  gain, pan, mute and solo changes ramp (`kGainRampSeconds`) to stay click-free.
- **DSP stays JUCE-free.** If a DSP header needs a JUCE type, the logic probably belongs in `src/plugin/`.
- `JUCE_MODAL_LOOPS_PERMITTED=1` is set for the test target only (tests pump the message loop). Never in the plugin.
- AVX2 + FMA is on by default (`CHOIRSIX_ENABLE_AVX2`); the flags live on the `choirsix_dsp` interface
  target so the plugin and both test executables compile the DSP headers identically.
- Match the existing style: Allman braces, a space before call parentheses (`maxDelaySamples (x)`),
  `[[nodiscard]]`/`constexpr`/`noexcept` where they apply, `namespace choirsix`, `kConstantName` constants.
- Add or update tests with behaviour changes. UI changes can be reviewed from the PNG snapshots
  written to `build/vs2022/ui-snapshots/` (`editor@1x.png`, `editor@2x.png`).

## Things not to change casually

- `PLUGIN_CODE` (`Chsx`), `PLUGIN_MANUFACTURER_CODE` (`Sbtr`), `BUNDLE_ID` and the installer `AppId`:
  hosts and Windows use them to identify the plugin. They must never change after a public release.
- The parameter IDs and layout in `Parameters.*` (4 global + 9 per voice): they are stored in host
  sessions, presets and MIDI-learn mappings, so renaming or reordering breaks saved projects.
- Avoid Eventide trademarks ("Octavox", "Harmonizer", "Notation Grid") in code, presets and docs
  (see RELEASE.md) in user-facing names and marketing text.
- JUCE is AGPLv3/commercial; don't add dependencies with incompatible licences.

## Releases

Follow RELEASE.md. Version lives in `project(... VERSION x.y.z)` in `CMakeLists.txt`, with
`CHOIRSIX_RELEASE_LABEL` for pre-releases; update CHANGELOG.md alongside. Tags `vX.Y.Z[-rcN]` trigger the
Release workflow. Signing credentials come from env vars / CI secrets and must never be committed.
