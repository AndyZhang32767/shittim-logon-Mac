#!/bin/bash
# Build the extension's real presentation code into a local, non-registering host.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
cd "$here"
arch="$(uname -m)"
mkdir -p build
clang++ -mmacosx-version-min=26.0 -std=c++17 -O2 -fobjc-arc \
  -I../third_party/spine-cpp/include -I../src -Isrc \
  -c src/ScenePresenter.mm -o build/PhasePresenter.o
swiftc -O -D SHITTIM_PHASE_PREVIEW -target "$arch-apple-macos26.0" \
  -import-objc-header src/WallpaperExtensionBridge.h \
  tools/phase_preview.swift src/ShittimWallpaperExtension.swift \
  src/WallpaperRuntime.swift src/LockScreenPreferences.swift \
  build/PhasePresenter.o "../lib/$arch/libspine-cpp.a" -lc++ \
  -framework AppKit -framework Metal -framework QuartzCore -framework CoreGraphics \
  -framework ImageIO -framework CoreText -framework ExtensionFoundation \
  -o build/ShittimPhasePreview
codesign --force --sign - --timestamp=none build/ShittimPhasePreview
echo "built $here/build/ShittimPhasePreview"
