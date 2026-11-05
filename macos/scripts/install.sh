#!/bin/bash
# Installs the Shittim Logon screen saver and points the lock screen at it.
#
# Two separate things, and macOS needs both:
#
#   1. the .saver bundle in ~/Library/Screen Savers, so ScreenSaverEngine can load it
#   2. com.apple.screensaver pointed at it, so the lock screen runs *this* saver
#      rather than the stock one
#
# It does not lock or unlock the machine. On macOS 26+ the lock screen is drawn by a
# private Wallpaper/ScreenSaver service, and whether a third-party .saver is shown on
# it -- rather than only in the Screen Saver preview and in Activity > Screen Saver --
# is the one open question in this port; see README.md.

set -euo pipefail

here="$(cd "$(dirname "$0")/.." && pwd)"
bundle="$here/build/ShittimLogon.saver"
dest="$HOME/Library/Screen Savers"
assets="$here/../assets"

if [[ ! -d "$bundle" ]]; then
	echo "build/ShittimLogon.saver is missing; run make saver first" >&2
	exit 1
fi

echo "==> bundling assets"
# The bundle is the only place the saver looks, on a machine that is not this one.
# 52 MB of atlas pages, so skip the copy when it is already there and current.
if [[ ! -f "$bundle/Contents/Resources/assets/arona_workpage_nighttime_2.skel" ]]; then
	rm -rf "$bundle/Contents/Resources/assets"
	cp -R "$assets" "$bundle/Contents/Resources/assets"
fi

echo "==> installing $dest"
mkdir -p "$dest"
rm -rf "$dest/ShittimLogon.saver"
cp -R "$bundle" "$dest/ShittimLogon.saver"

echo "==> selecting the saver"
# moduleDict is what ScreenSaverEngine reads to decide which saver to run.
defaults -currentHost write com.apple.screensaver moduleDict -dict \
	moduleName "ShittimLogon" \
	path "$dest/ShittimLogon.saver" \
	type -int 0

echo
echo "Done. The saver is at:"
echo "  $dest/ShittimLogon.saver"
echo
echo "To preview it: System Settings > Screen Saver, pick 'Shittim Logon'."
echo "To see it on the lock screen, set a lock delay (< 1 min) in"
echo "  System Settings > Lock Screen, then Ctrl-Cmd-Q and wait."
echo
echo "If the lock screen still shows the stock wallpaper, see README.md -- the"
echo "macOS 26 lock screen may not run third-party savers."
