#!/usr/bin/env bash
# macOS release package: sign the VST3 + app, build a .pkg, notarise and staple.
# Runs on macOS only (CI or a Mac). Not testable on Windows.
#
# Environment (all optional; without them the package is built unsigned):
#   CHOIRSIX_MAC_APP_IDENTITY   "Developer ID Application: <Name> (<TEAMID>)"
#   CHOIRSIX_MAC_PKG_IDENTITY   "Developer ID Installer: <Name> (<TEAMID>)"
#   CHOIRSIX_NOTARY_PROFILE     a notarytool keychain profile (xcrun notarytool store-credentials)
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
artefacts="$root/build/xcode/ChoirSix_artefacts/Release"
version="$(sed -nE 's/^project\(ChoirSix VERSION ([0-9.]+).*/\1/p' "$root/CMakeLists.txt")"
label="$(sed -nE 's/^set\(CHOIRSIX_RELEASE_LABEL "([^"]*)".*/\1/p' "$root/CMakeLists.txt")"
full="$version${label:+-$label}"
out="$root/build/installer"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT

vst3="$artefacts/VST3/ChoirSix.vst3"
app="$artefacts/Standalone/ChoirSix.app"
[[ -d "$vst3" && -d "$app" ]] || { echo "Build the Release configuration first (cmake --build --preset xcode-release)"; exit 1; }

if [[ -n "${CHOIRSIX_MAC_APP_IDENTITY:-}" ]]; then
  for bundle in "$vst3" "$app"; do
    codesign --force --deep --timestamp --options runtime --sign "$CHOIRSIX_MAC_APP_IDENTITY" "$bundle"
    codesign --verify --strict --verbose=2 "$bundle"
  done
else
  echo "warning: CHOIRSIX_MAC_APP_IDENTITY not set - bundles left unsigned (Gatekeeper will block them on other Macs)"
fi

mkdir -p "$stage/vst3" "$stage/app" "$out"
cp -R "$vst3" "$stage/vst3/"
cp -R "$app" "$stage/app/"

pkgbuild --root "$stage/vst3" --install-location "/Library/Audio/Plug-Ins/VST3" \
         --identifier tech.subterra.choirsix.vst3 --version "$version" "$stage/vst3.pkg"
pkgbuild --root "$stage/app" --install-location "/Applications" \
         --identifier tech.subterra.choirsix.app --version "$version" "$stage/app.pkg"

pkg="$out/ChoirSix-$full-macOS.pkg"
sign_args=()
[[ -n "${CHOIRSIX_MAC_PKG_IDENTITY:-}" ]] && sign_args=(--sign "$CHOIRSIX_MAC_PKG_IDENTITY")
productbuild "${sign_args[@]}" --package "$stage/vst3.pkg" --package "$stage/app.pkg" "$pkg"

if [[ -n "${CHOIRSIX_NOTARY_PROFILE:-}" && -n "${CHOIRSIX_MAC_PKG_IDENTITY:-}" ]]; then
  xcrun notarytool submit "$pkg" --keychain-profile "$CHOIRSIX_NOTARY_PROFILE" --wait
  xcrun stapler staple "$pkg"
else
  echo "warning: not notarised (needs CHOIRSIX_NOTARY_PROFILE and CHOIRSIX_MAC_PKG_IDENTITY)"
fi

echo "Package: $pkg"
