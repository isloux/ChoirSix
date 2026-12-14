# Release checklist

## Decisions only the owner can make (blocking a public release)

- [ ] **JUCE licence.** JUCE is AGPLv3 or commercial. Selling or distributing a closed-source
      build requires a commercial JUCE licence (https://juce.com/get-juce). The alternative is
      publishing the full source under AGPLv3.
- [ ] **Name clearance for "ChoirSix".** A quick web search (not a legal search) found no product,
      plug-in or mark called "ChoirSix". Nearest names: "Choirside" (a choir practice-track app,
      music-adjacent) and several unrelated companies called "Choir". "Choir" is descriptive, so
      expect a weak mark rather than a conflict. ("Xavox" was dropped: too close to Nuro Audio's
      "Xvox" vocal plug-in and to Eventide's "Octavox".)
      Have a trademark search done (EUIPO / USPTO / WIPO, class 9 software) before the first public release.
      If the name changes: `PRODUCT_NAME`, `BUNDLE_ID`, `PLUGIN_CODE`, the wordmark (PluginEditor.cpp),
      the installer scripts and the installer `AppId`. **After the first public release, never change
      `PLUGIN_CODE` or `AppId`**: hosts and Windows use them to recognise the plug-in and the installed copy.
- [ ] **No Eventide trademarks** anywhere in the product, presets or marketing
      ("Octavox", "Harmonizer", "Notation Grid").
- [ ] **End-user licence (EULA)** text, then enable `LicenseFile` in installer/windows/ChoirSix.iss.
- [ ] **Windows code signing.** A certificate from a trusted CA (OV/EV) or Azure Trusted Signing.
      The self-signed certificate in the current user store is only trusted on this PC:
      SmartScreen still warns everyone else. Configure via `CHOIRSIX_SIGN_PFX` (+ password)
      or `CHOIRSIX_SIGN_THUMBPRINT`; in CI via the `WINDOWS_SIGN_*` secrets.
- [ ] **macOS.** Apple Developer Program membership: "Developer ID Application" and
      "Developer ID Installer" certificates and notarisation credentials (`MAC_*`, `APPLE_*` secrets).

## Every release

1. Update the version in `CMakeLists.txt` (`project(... VERSION x.y.z)`) and
   `CHOIRSIX_RELEASE_LABEL` (`rc2`, or `""` for a final release). Update CHANGELOG.md.
2. `pwsh scripts/build-installer.ps1` builds, runs all tests and pluginval (strictness 10),
   signs (if configured) and creates `build/installer/ChoirSix-<version>-Windows-x64.exe`.
3. Install it on a clean Windows machine or VM, then test by hand in each host:
   - [ ] Ableton Live 12: loads, grid editing, MIDI Key via a MIDI track's "MIDI To", presets, save/reopen the set
   - [ ] Reaper: programs listed in the preset menu, automation record/playback
   - [ ] Cubase or Nuendo (the reference VST3 host)
   - [ ] Bitwig
   - [ ] offline render matches realtime; 44.1 / 48 / 96 kHz; buffer sizes 32 .. 2048
   - [ ] uninstall removes the plug-in and leaves user presets in place
4. Tag `vX.Y.Z[-rcN]` and push: the Release workflow builds both platforms' installers.
