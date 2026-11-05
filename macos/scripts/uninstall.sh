#!/bin/bash
# Removes the screen saver and puts the lock screen back on the stock background.
set -euo pipefail

dest="$HOME/Library/Screen Savers/ShittimLogon.saver"

echo "==> removing $dest"
rm -rf "$dest"

echo "==> clearing the screen-saver selection"
defaults -currentHost delete com.apple.screensaver moduleDict 2>/dev/null || true

echo "Done. If the lock screen is still showing the scene, lock and unlock once."
