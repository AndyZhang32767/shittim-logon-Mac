#!/bin/bash
# Ends the WallpaperMachine app so its lock-screen service stops reclaiming the
# wallpaper store, and starts it again on `disable`.
#
# Only run this with the user's agreement: quitting another app is their call. The
# script is here so the operation is explicit and reversible rather than hidden inside
# `shittim-lockscreen enable`.
set -euo pipefail
action="${1:-quit}"
case "$action" in
quit|restore) ;;
*) echo "usage: $0 quit|restore" >&2; exit 1 ;;
esac

pid_list=$(pgrep -f "/Applications/WallpaperMachine.app/Contents/MacOS/WallpaperMachine" || true)
if [[ -z "$pid_list" ]]; then
	echo "WallpaperMachine is not running"
	[[ "$action" == restore ]] && open -a WallpaperMachine && echo "started WallpaperMachine"
	exit 0
fi

if [[ "$action" == quit ]]; then
	for pid in $pid_list; do
		# A polite Apple event quit, so the app saves its state and stops its service.
		osascript -e 'tell application id "app.wallpapermachine" to quit' 2>/dev/null || kill -TERM "$pid"
	done
	sleep 2
	echo "WallpaperMachine quit"
else
	open -a WallpaperMachine && echo "started WallpaperMachine"
fi
