#!/bin/bash
# Builds the Shittim Logon lock-screen wallpaper extension.
#
# The extension is an ExtensionKit `.appex` for the `com.apple.wallpaper` extension
# point. macOS hosts it from inside a containing app (pluginkit only registers appex
# bundles that live in an .app), so this also produces the minimal containing app and
# signs both ad-hoc (the same way WallpaperMachine's distributed build is signed, and
# the same way a personal build works without a developer certificate).
#
# Output:
#   build/ShittimLockScreen.app/Contents/Extensions/ShittimWallpaper.appex
set -euo pipefail

here="$(cd "$(dirname "$0")/.." && pwd)"
root="$here/.."                      # macos/
mkdir -p "$here/build"
cd "$here"

arch="$(uname -m)"
spine_include="$root/third_party/spine-cpp/include"
spine_lib="$root/lib/$arch/libspine-cpp.a"
bundle="$here/build/ShittimWallpaper.appex"
app="$here/build/ShittimLockScreen.app"
appex="$app/Contents/Extensions/ShittimWallpaper.appex"

if [[ ! -f "$spine_lib" ]]; then
	echo "missing $spine_lib; run 'make spine' in macos/ first" >&2
	exit 1
fi

echo "==> objc++ bridge"
clang++ -fapplication-extension -mmacosx-version-min=26.0 -std=c++17 -O2 -fobjc-arc -I"$spine_include" -I"$root/src" -Isrc \
	-c src/ScenePresenter.mm -o build/ScenePresenter.o

echo "==> Xcode ExtensionKit target"
if [[ -z "${DEVELOPER_DIR:-}" && -d /Applications/Xcode.app/Contents/Developer ]]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi
xcodebuild -project ShittimWallpaper.xcodeproj -scheme ShittimWallpaper \
    -configuration Release -derivedDataPath "$here/build/xcode" \
    -disableAutomaticPackageResolution SHITTIM_SPINE_LIB="$spine_lib" ARCHS="$arch" clean build
rm -rf "$bundle"
ditto "$here/build/xcode/Build/Products/Release/ShittimWallpaper.appex" "$bundle"
codesign --force --sign - --entitlements src/ShittimWallpaperExtension.entitlements \
	--timestamp=none "$bundle"

echo "==> containing app"
rm -rf "$app"
mkdir -p "$appex"
cp -R "$bundle"/. "$appex"/
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key><string>en</string>
	<key>CFBundleExecutable</key><string>ShittimLockScreen</string>
	<key>CFBundleIdentifier</key><string>dev.shittim.logon</string>
	<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
	<key>CFBundleName</key><string>Shittim Logon</string>
	<key>CFBundleIconFile</key><string>AppIcon</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>LSUIElement</key><true/>
	<key>CFBundleShortVersionString</key><string>1.0</string>
	<key>CFBundleVersion</key><string>1</string>
	<key>LSMinimumSystemVersion</key><string>26.0</string>
</dict>
</plist>
PLIST
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/SettingsPreviews"
for preview in "$here/resources/settings/"*.png; do
    [[ -f "$preview" ]] && cp "$preview" "$app/Contents/Resources/SettingsPreviews/"
done
# Use the same original icon in local builds and release packages.
icon_source="$root/resources/AppIcon.png"
# Build the icon using macOS system tools.
iconset="$here/build/AppIcon.iconset"
mkdir -p "$iconset"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$icon_source" --out "$iconset/icon_${size}x${size}.png" >/dev/null
    double=$((size * 2))
    sips -z "$double" "$double" "$icon_source" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"
mkdir -p "$app/Contents/Resources/Licenses"
mkdir -p "$app/Contents/Resources/scripts"
cp scripts/shittim-lockscreen.sh scripts/wallpaper-store.py scripts/reload-wallpaper-agent.sh \
    "$app/Contents/Resources/scripts/"
for notice in LICENSE NOTICE.md SPINE-LICENSE.txt; do
    cp "$root/../$notice" "$app/Contents/Resources/Licenses/"
done
echo "==> menu bar app and real-time preview"
cp src/MenuBarMain.swift build/main.swift
swiftc -O -target "$arch-apple-macos26.0" build/main.swift src/LockScreenPreferences.swift \
    -framework AppKit -o "$app/Contents/MacOS/ShittimLockScreen"
clang++ -std=c++17 -O2 -fobjc-arc -I"$spine_include" -I"$root/src" -Isrc \
    tools/preview_main.mm build/ScenePresenter.o "$spine_lib" \
    -framework AppKit -framework Metal -framework QuartzCore -framework CoreGraphics \
    -framework ImageIO -framework CoreText -o "$app/Contents/MacOS/ShittimPreview"
codesign --force --sign - --timestamp=none "$app/Contents/MacOS/ShittimPreview"
codesign --force --sign - --timestamp=none "$app/Contents/MacOS/ShittimLockScreen"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --deep --strict "$app"

echo "built $appex"
