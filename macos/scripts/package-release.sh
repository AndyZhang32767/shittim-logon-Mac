#!/bin/bash
# Package committed sources and the built app; never package the local assets tree.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
version="${1:?usage: package-release.sh VERSION}"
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
git archive --format=zip --prefix="$name/" HEAD > "$out/$name-source.zip"
git archive --format=tar --prefix="$name/" HEAD | gzip -n > "$out/$name-source.tar.gz"
ditto "$app" "$stage/ShittimLockScreen.app"
# Public packages always use the distributable fork icon, even if the local
# application was built with an extracted reference icon.
iconset="$stage/AppIcon.iconset"
mkdir -p "$iconset"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" macos/resources/AppIcon.png --out "$iconset/icon_${size}x${size}.png" >/dev/null
    double=$((size * 2))
    sips -z "$double" "$double" macos/resources/AppIcon.png --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$stage/ShittimLockScreen.app/Contents/Resources/AppIcon.icns"
# Preview images may come from a private local asset set.
rm -rf "$stage/ShittimLockScreen.app/Contents/Resources/SettingsPreviews"
mkdir -p "$stage/ShittimLockScreen.app/Contents/Resources/Licenses"
cp LICENSE NOTICE.md SPINE-LICENSE.txt "$stage/ShittimLockScreen.app/Contents/Resources/Licenses/"
codesign --force --sign - --timestamp=none "$stage/ShittimLockScreen.app"
codesign --verify --deep --strict "$stage/ShittimLockScreen.app"
ditto -c -k --sequesterRsrc --keepParent "$stage/ShittimLockScreen.app" "$out/$name-arm64.app.zip"
cp README.md "$out/README.md"
(cd "$out" && shasum -a 256 ./*.zip ./*.tar.gz > SHA256SUMS.txt)
echo "Packages: $out"
