#!/bin/bash
# Package a Git source snapshot and the built app; exclude the local assets tree.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
version="${1:?usage: package-release.sh VERSION [SOURCE_REF]}"
source_tree="$(git rev-parse --verify --end-of-options "${2:-HEAD}^{tree}")"
if [[ ! "$version" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
    echo "invalid version" >&2; exit 1
fi
app="macos/lockscreen/build/ShittimLockScreen.app"
codesign --verify --deep --strict "$app"
out="$root/release/$version"
mkdir -p "$out"
stage="$(mktemp -d /tmp/shittim-release.XXXXXX)"
trap 'rm -rf "$stage"' EXIT
name="shittim-logon-Mac-$version"
git archive --format=zip --prefix="$name/" "$source_tree" > "$out/$name-source.zip"
git archive --format=tar --prefix="$name/" "$source_tree" | gzip -n > "$out/$name-source.tar.gz"
ditto "$app" "$stage/ShittimLockScreen.app"
# Rebuild the selected original icon from the committed source image.
iconset="$stage/AppIcon.iconset"
mkdir -p "$iconset"
git show "$source_tree:macos/resources/AppIcon.png" > "$stage/AppIcon.png"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$stage/AppIcon.png" --out "$iconset/icon_${size}x${size}.png" >/dev/null
    double=$((size * 2))
    sips -z "$double" "$double" "$stage/AppIcon.png" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$stage/ShittimLockScreen.app/Contents/Resources/AppIcon.icns"
# Preview images may come from a private local asset set.
rm -rf "$stage/ShittimLockScreen.app/Contents/Resources/SettingsPreviews"
mkdir -p "$stage/ShittimLockScreen.app/Contents/Resources/Licenses"
for notice in LICENSE NOTICE.md SPINE-LICENSE.txt; do
    git show "$source_tree:$notice" > "$stage/ShittimLockScreen.app/Contents/Resources/Licenses/$notice"
done
codesign --force --sign - --timestamp=none "$stage/ShittimLockScreen.app"
codesign --verify --deep --strict "$stage/ShittimLockScreen.app"
ditto -c -k --sequesterRsrc --keepParent "$stage/ShittimLockScreen.app" "$out/$name-arm64.app.zip"
git show "$source_tree:README.md" > "$out/README.md"
(cd "$out" && shasum -a 256 ./*.zip ./*.tar.gz > SHA256SUMS.txt)
echo "Packages: $out"
