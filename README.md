# ChoirSix

A 6-voice diatonic harmonizer plugin (VST3 + Standalone), C++23, JUCE 9.

## Requirements
- CMake 3.22+
- Windows: Visual Studio 2022 (17.10+) · macOS: Xcode 15+
- JUCE 9.0.6 and Catch2 3.16.1 are fetched automatically at configure time.

## Build (Windows)
```powershell
cmake --preset vs2022
cmake --build --preset vs2022-release --parallel
ctest --preset vs2022-release
pwsh scripts/pluginval.ps1 -Config Release -Strictness 5
```
Artefacts: `build/vs2022/ChoirSix_artefacts/Release/{VST3,Standalone}/`.
To use the VST3 in a host, copy `ChoirSix.vst3` to `C:\Program Files\Common Files\VST3\`.

## Layout
- `src/dsp/` – pure C++23 DSP core (no JUCE), unit-tested. `Config.hpp` holds `kNumVoices = 6`.
- `src/plugin/` – JUCE processor and editor.
- `src/dsp/PitchDetector.hpp` – real-time YIN on a decimated copy of the input (50–1200 Hz).
- `src/dsp/DiatonicMapper.hpp` – key, scale and scale-step interval maths (constexpr).
- `src/dsp/PitchShifter.hpp` – pitch-synchronous delay-line shifter (splices are whole periods, refined by waveform matching).
- `src/dsp/HarmonizerEngine.hpp` – detector → note tracker → mapper → `kNumVoices` × [shifter → delay → level/pan] → stereo.
- `src/dsp/DelayLine.hpp` – per-voice delay up to 2.4 s and the loop delay (4.8 s); time changes crossfade (no pitch bend).
- `src/dsp/Safety.hpp` – soft clipper, DC blocker, damping filter, denormal flush, NaN guard for the feedback paths.
- `src/dsp/TempoSync.hpp` – note divisions (1/64 … 1/1, triplets, dotted).
- `src/plugin/Parameters.*` – parameter IDs, defaults and layout (4 global + 9 per voice).
- `src/plugin/PluginEditor.*`, `src/plugin/ui/` – the editor: harmony grid, voice strips, meters, look-and-feel (vector-drawn, resizable).
- `tests/PluginTests.cpp` – the real processor: parameters, state round-trip, automation (`choirsix_plugin_tests`).
- `tests/UiTests.cpp` – editor: grid editing and gestures, layout at every size, 1x/2x rendering.
  Snapshots for visual review: `build/vs2022/ui-snapshots/editor@1x.png` and `editor@2x.png`.

## Harmony grid controls
| Action | Effect |
|---|---|
| Drag a node | interval (vertical) and delay (horizontal; snaps to divisions when synced) |
| Shift + drag | lock to the axis you move most along |
| Wheel / Shift + wheel / Alt + wheel | level / pan / detune |
| Double-click | mute |
| Right-click | mute, solo, sync, division, centre pan, reset detune, reset voice |
- `tests/` – Catch2 tests. Tags: `[diatonic]`, `[detector]`, `[shifter]`, `[engine]`.
  CPU benchmark (not run by ctest): `build/vs2022/tests/Release/choirsix_tests.exe "[.bench]"`.
- `scripts/pluginval.ps1` – downloads pluginval into `tools/` and validates the VST3.

## Install into hosts (development)
`pwsh scripts/install-vst3.ps1` copies the Release VST3 to `C:\Program Files\Common Files\VST3` (asks for admin rights).

## Release
See RELEASE.md. `pwsh scripts/build-installer.ps1` builds, tests, validates, signs (if configured) and
produces the Windows installer (needs Inno Setup 6). macOS: `scripts/package-macos.sh` (CI).

## Presets and MIDI
- **Factory presets** are exposed to the host as programs (they appear in the host's preset/program list) and in the preset bar.
- **User presets** are saved from the preset bar as `.choirsixpreset` files in
  `%APPDATA%\Subterra Software\ChoirSix\Presets` (Windows) or `~/Library/Application Support/Subterra Software/ChoirSix/Presets` (macOS).
- **MIDI Key** (top right): when on, each incoming note-on sets the key root.
- **MIDI learn**: right-click any knob or slider -> MIDI Learn, then move a controller. Mappings are saved with the session.

## Licence note
JUCE is dual-licensed AGPLv3 / commercial. A closed-source release requires a commercial JUCE licence.
