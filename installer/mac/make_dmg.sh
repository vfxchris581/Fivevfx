#!/bin/bash
# make_dmg.sh <build dir> <version> <output dir>
# DMG with a one-click installer package (app, VST3, AU) plus the bundles for manual drag-install.
set -euo pipefail
B="$1"; V="$2"; OUT="$3"; APP="FIVE CLICK MIX.app"; P="FIVE CLICK MIX Strip"; F="FIVE CLICK MIX"; N="FIVE CLICK MIX Send"
A="$B/FiveClickMix_artefacts/Release/$APP"; S="$B/FiveClickMixStrip_artefacts/Release"; M="$B/FiveClickMixPlugin_artefacts/Release"; D="$B/FiveClickMixSend_artefacts/Release"
for b in "$A" "$S/VST3/$P.vst3" "$S/AU/$P.component" "$M/VST3/$F.vst3" "$M/AU/$F.component" "$D/VST3/$N.vst3" "$D/AU/$N.component"; do [ -d "$b" ] || { echo "missing $b"; exit 1; }; codesign --force --deep --sign - "$b"; done
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; mkdir -p "$OUT/pkg" "$W/root/Applications" "$W/root/Library/Audio/Plug-Ins/VST3" "$W/root/Library/Audio/Plug-Ins/Components" "$W/dmg"
ditto "$A" "$W/root/Applications/$APP"; ditto "$S/VST3/$P.vst3" "$W/root/Library/Audio/Plug-Ins/VST3/$P.vst3"; ditto "$S/AU/$P.component" "$W/root/Library/Audio/Plug-Ins/Components/$P.component"
ditto "$M/VST3/$F.vst3" "$W/root/Library/Audio/Plug-Ins/VST3/$F.vst3"; ditto "$M/AU/$F.component" "$W/root/Library/Audio/Plug-Ins/Components/$F.component"
ditto "$D/VST3/$N.vst3" "$W/root/Library/Audio/Plug-Ins/VST3/$N.vst3"; ditto "$D/AU/$N.component" "$W/root/Library/Audio/Plug-Ins/Components/$N.component"
pkgbuild --analyze --root "$W/root" "$W/c.plist"; i=0
while /usr/libexec/PlistBuddy -c "Print :$i:RootRelativeBundlePath" "$W/c.plist" >/dev/null 2>&1; do /usr/libexec/PlistBuddy -c "Set :$i:BundleIsRelocatable false" "$W/c.plist" || true; i=$((i + 1)); done
pkgbuild --root "$W/root" --component-plist "$W/c.plist" --identifier com.vfxaudio.fiveclickmix.pkg --version "$V" --install-location / "$OUT/pkg/Install FIVE CLICK MIX.pkg"
cp "$OUT/pkg/Install FIVE CLICK MIX.pkg" "$W/dmg/"; ditto "$A" "$W/dmg/$APP"; mkdir "$W/dmg/Plug-ins"; ditto "$S/VST3/$P.vst3" "$W/dmg/Plug-ins/$P.vst3"; ditto "$S/AU/$P.component" "$W/dmg/Plug-ins/$P.component"; ditto "$M/VST3/$F.vst3" "$W/dmg/Plug-ins/$F.vst3"; ditto "$M/AU/$F.component" "$W/dmg/Plug-ins/$F.component"; ditto "$D/VST3/$N.vst3" "$W/dmg/Plug-ins/$N.vst3"; ditto "$D/AU/$N.component" "$W/dmg/Plug-ins/$N.component"; ln -s /Applications "$W/dmg/Applications"
cat > "$W/dmg/READ ME.txt" <<TXT
FIVE CLICK MIX $V

Double-click "Install FIVE CLICK MIX.pkg" (app + VST3 + Audio Unit).

Plug-ins: "FIVE CLICK MIX" is the whole application inside your DAW.
"FIVE CLICK MIX Strip" is the channel strip for single tracks.
"FIVE CLICK MIX Send" connects tracks in Studio One and other DAWs: put it last on each track.

This build is not notarized by Apple yet. If macOS blocks it, right-click the package and
choose Open, or use System Settings > Privacy & Security > Open Anyway.
Needs macOS 10.13 or newer, Intel or Apple Silicon.
TXT
for n in 1 2 3 4 5; do hdiutil create -volname "FIVE CLICK MIX $V" -srcfolder "$W/dmg" -ov -format UDZO "$OUT/FIVE-CLICK-MIX-$V-macOS.dmg" && exit 0; echo "hdiutil busy, retry $n"; sleep 5; done; exit 1
