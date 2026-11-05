#!/bin/bash
# Selects the Shittim Logon scene the lock screen shows, and what the clock says.
#
# This is the macOS counterpart of the Windows settings app, kept small on purpose:
# the pieces that matter are the scene, the clock, and getting the saver onto the lock
# screen. Preferences are the screen saver's own defaults domain, so no config file
# format is invented here.

set -euo pipefail

domain="dev.shittim.logon.saver"
here="$(cd "$(dirname "$0")/.." && pwd)"

usage() {
	cat <<'EOF'
usage: shittim-settings <command>

  scenes                 list the scenes this build can play
  scene <name>           pin one scene (omit to go back to time-of-day rotation)
  rotate                 time-of-day rotation: day 06:00-18:00, night otherwise
  clock24 on|off         24-hour clock (default on)
  show                   show the current settings
  install                install the saver and select it (runs scripts/install.sh)
EOF
}

cmd="${1:-show}"
case "$cmd" in
	scenes)
		"$here/build/render_still" --list-scenes
		;;
	scene)
		name="${2:-}"
		if [[ -z "$name" ]]; then
			defaults delete "$domain" pinnedScene 2>/dev/null || true
			echo "scene rotation restored"
		else
			if ! "$here/build/render_still" --list-scenes | grep -qx "$name"; then
				echo "no such scene: $name" >&2
				exit 1
			fi
			defaults write "$domain" pinnedScene -string "$name"
			echo "pinned $name"
		fi
		;;
	rotate)
		defaults delete "$domain" pinnedScene 2>/dev/null || true
		echo "time-of-day rotation restored"
		;;
	clock24)
		v="${2:-on}"
		if [[ "$v" == "on" ]]; then defaults write "$domain" force24Hour -bool true
		else defaults write "$domain" force24Hour -bool false; fi
		echo "force24Hour=$v"
		;;
	show)
		echo "scene:   $(defaults read "$domain" pinnedScene 2>/dev/null || echo 'time-of-day rotation')"
		echo "clock24: $(defaults read "$domain" force24Hour 2>/dev/null || echo 'true (default)')"
		echo "saver:   $([[ -d "$HOME/Library/Screen Savers/ShittimLogon.saver" ]] && echo installed || echo 'not installed')"
		;;
	install)
		"$here/scripts/install.sh"
		;;
	*)
		usage
		exit 1
		;;
esac
