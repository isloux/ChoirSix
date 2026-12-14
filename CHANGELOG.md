# Changelog

## 1.0.0-rc1

First release candidate.

### Sound
- Six diatonic harmony voices following the detected input note, in a chosen key and scale
  (the seven modes Ionian, Dorian, Phrygian, Lydian, Mixolydian, Aeolian, Locrian, or Chromatic), +/- 2 octaves per voice.
- Pitch-synchronous shifting: within 3 cents on sines and saws, no level dips.
- Per voice: detune (+/- 50 ct), delay up to 2.4 s (free or tempo-synced), level, pan, mute, solo.
- Voice feedback (stacking harmonies) and a stereo loop delay (up to 4.8 s, free or synced),
  with soft clipping, DC blocking and loop gains capped below 1: tails always decay.
- Anti-alias filtering on upward shifts (an octave up: aliasing at -72 dB instead of 0 dB).

### Control
- Harmony grid: drag voices for interval and delay; wheel for level, pan, detune; right-click menu.
- MIDI Key: incoming notes set the key root. MIDI learn on every knob and slider.
- 10 factory presets (also listed as host programs) and user preset files.

### Performance
- About 0.85% of one CPU core with all six voices at 48 kHz (detector work cut 7x in this release).

### Known limitations
- Monophonic input only (chords are not tracked).
- Harmonies sit about 22 ms behind the dry signal (not reported to the host as latency, by design).
- Windows x64 tested; macOS builds in CI but has not been tested on a Mac.
