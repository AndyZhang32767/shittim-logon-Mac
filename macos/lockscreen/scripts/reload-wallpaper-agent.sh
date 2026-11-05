#!/bin/bash
# Restarts WallpaperAgent so it rereads the wallpaper store we just wrote.
#
# Mirrors WallpaperMachine's reload: verify the process's effective uid and executable
# path before signalling, never signal by name alone, and never touch loginwindow. A
# SIGTERM is what the system itself uses; launchd relaunches it and the relaunch reads
# the store.
set -euo pipefail
pid_list=$(pgrep -f "/System/Library/CoreServices/WallpaperAgent.app/Contents/MacOS/WallpaperAgent" || true)
if [[ -z "$pid_list" ]]; then
	echo "WallpaperAgent is not running; launchd will start it with the new store"
	exit 0
fi
for pid in $pid_list; do
	owner=$(stat -f "%Su" /dev/null >/dev/null 2>&1; ps -o user= -p "$pid" 2>/dev/null | tr -d ' ')
	if [[ "$owner" != "$USER" ]]; then
		echo "skipping WallpaperAgent pid $pid owned by $owner" >&2
		continue
	fi
	if kill -TERM "$pid" 2>/dev/null; then
		echo "signalled WallpaperAgent pid $pid"
	else
		echo "could not signal WallpaperAgent pid $pid" >&2
	fi
done
