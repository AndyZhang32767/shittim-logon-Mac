#!/bin/bash
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
temp="$(mktemp -d /tmp/shittim-effects-tests.XXXXXX)"
trap 'rm -rf "$temp"' EXIT
clang++ -std=c++17 -O2 -I"$here/src" "$here/tests/particles_test.cpp" -o "$temp/particles"
"$temp/particles"
swiftc "$here/src/LockScreenPreferences.swift" "$here/tests/preferences_test.swift" -o "$temp/preferences"
"$temp/preferences"
clang++ -std=c++17 -O2 -I"$here/../src" -I"$here/../third_party/spine-cpp/include" \
  "$here/tests/image_cache_test.mm" "$here/../lib/$(uname -m)/libspine-cpp.a" \
  -framework Foundation -framework CoreGraphics -framework ImageIO -o "$temp/image-cache"
"$temp/image-cache" "$temp"
clang++ -std=c++17 -O2 -I"$here/../src" -I"$here/../third_party/spine-cpp/include" \
  "$here/tests/wake_animation_test.mm" "$here/../lib/$(uname -m)/libspine-cpp.a" \
  -framework Foundation -framework CoreGraphics -framework ImageIO -o "$temp/wake-animation"
"$temp/wake-animation" "$here/../../assets"
python3 -m unittest discover -s "$here/tests" -p 'test_*.py'
