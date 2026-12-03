#!/bin/bash
# Turns the Shittim Logon lock-screen extension on or off.
set -euo pipefail

here="$(cd "$(dirname "$0")/.." && pwd)"
app="$here/build/ShittimLockScreen.app"
ext_id="dev.shittim.logon.lockscreen"
support="$HOME/Library/Application Support/ShittimLogon"
exchange="$support/LockScreenExchange"
store="$HOME/Library/Application Support/com.apple.wallpaper/Store/Index.plist"
journal_dir="$support/StoreBackup"
journal="$journal_dir/ActiveIdle.plist"
desktop_journal="$journal_dir/ActiveDesktopProbe.plist"
assets_src="$here/../../assets"
if [[ -x "$here/../MacOS/ShittimLockScreen" ]]; then
    app="$(cd "$here/../.." && pwd)"
    assets_src="$exchange/assets"
fi

scene="${2:-night_1}"
action="${1:-}"
case "$action" in
    enable|enable-live|restore-live|restore-idle|restore-active|disable|status) ;;
    *) echo "usage: $0 enable [scene] | enable-live [scene] | restore-live | restore-idle | restore-active | disable | status" >&2; exit 1 ;;
esac

version=$(sw_vers -productVersion)
if [[ "${version%%.*}" -lt 26 ]]; then
    echo "this lock-screen host requires macOS 26 or later; found $version" >&2
    exit 1
fi

edit_store() {
    python3 "$here/scripts/wallpaper-store.py" "$1" "$store" "$journal"
}

# WallpaperMachine renders its desktop in separate windows. Its native Desktop
# choice can remain after disabling its experimental lock screen.
activate_selection() {
    local options=(--field "$field")
    if [[ "$field" == Desktop ]] &&
       [[ "$(/usr/bin/defaults read app.wallpapermachine WallpaperMachineAnimateLockScreen 2>/dev/null)" == 0 ]]; then
        options+=(--allow-wallpaper-machine-desktop)
    fi
    python3 "$here/scripts/wallpaper-store.py" "$1" "$store" "$journal" "${options[@]}"
}

if [[ "$action" == status ]]; then
    if registration=$(/usr/bin/pluginkit -m -A -D -v -i "$ext_id"); then
        echo "extension registered: ${registration:-none}"
    else
        echo "extension registered: unavailable"
    fi
    echo "exchange config:      $(ls "$exchange/configuration.json" 2>/dev/null || echo none)"
    echo "log subsystem:        $ext_id"
    if pgrep -x WallpaperMachine >/dev/null; then
        echo "WallpaperMachine:     running"
    else
        echo "WallpaperMachine:     not running"
    fi
    echo "WallpaperMachine lock screen: $(/usr/bin/defaults read app.wallpapermachine WallpaperMachineAnimateLockScreen 2>/dev/null || echo unknown)"
    edit_store status
    python3 "$here/scripts/wallpaper-store.py" status "$store" "$desktop_journal" --field Desktop
    exit 0
fi

restore_selection() {
    local field="$1" undo="$2" attempt
    local editor="$here/scripts/wallpaper-store.py"
    if [[ ! -f "$undo" ]]; then
        python3 "$editor" restore "$store" "$undo" --field "$field"
        return
    fi
    for attempt in 1 2 3; do
        if python3 "$editor" restore "$store" "$undo" --field "$field"; then
            "$here/scripts/reload-wallpaper-agent.sh"
            # WallpaperAgent may flush an old selection as it exits. Keep the undo
            # data until the restarted agent has had time to load its selection.
            sleep 2
            if python3 "$editor" finish-restore "$store" "$undo" --field "$field"; then
                return 0
            fi
        fi
    done
    echo "Could not restore $field; retained the undo journal for another attempt." >&2
    return 1
}

if [[ "$action" == restore-live ]]; then
    restore_selection Desktop "$desktop_journal"
    exit 0
fi

if [[ "$action" == restore-idle ]]; then
    restore_selection Idle "$journal"
    exit 0
fi

if [[ "$action" == restore-active ]]; then
    if [[ -f "$desktop_journal" ]]; then restore_selection Desktop "$desktop_journal"; fi
    if [[ -f "$journal" ]]; then restore_selection Idle "$journal"; fi
    exit 0
fi

if [[ "$action" == disable ]]; then
    if [[ -f "$journal_dir/Index.plist" ]]; then
        python3 "$here/scripts/wallpaper-store.py" recover-legacy "$store" "$desktop_journal" --field Desktop
        python3 "$here/scripts/wallpaper-store.py" recover-legacy "$store" "$journal" --field Idle
    fi
    restore_selection Desktop "$desktop_journal"
    restore_selection Idle "$journal"
    /usr/bin/pluginkit -e ignore -i "$ext_id"
    echo "disabled"
    exit 0
fi

case "$scene" in
    night_[1-5]|day_[1-4]) ;;
    *) echo "unknown scene: $scene (expected night_1–night_5 or day_1–day_4)" >&2; exit 1 ;;
esac
field=Idle
if [[ "$action" == enable-live ]]; then
    field=Desktop
    journal="$desktop_journal"
fi
if [[ -f "$journal" ]]; then
    # A previous unlock/reload may have been interrupted. Finish its recovery
    # before recording a fresh activation, rather than permanently blocking it.
    restore_selection "$field" "$journal"
fi
activate_selection check-enable
if [[ ! -d "$app" || ! -d "$assets_src" ]]; then
    echo "missing app or assets; run scripts/build.sh and check $assets_src" >&2
    exit 1
fi

echo "==> 1/4 publish configuration ($scene)"
mkdir -p "$exchange/assets"
if [[ ! "$assets_src" -ef "$exchange/assets" ]]; then
    for f in "$assets_src"/*.atlas "$assets_src"/*.skel "$assets_src"/*.png "$assets_src"/bgm*.mp3 \
             "$assets_src"/subtitle-font.ttf "$assets_src"/subtitle-font-license.txt; do
        [[ -f "$f" ]] || continue
        dest="$exchange/assets/${f##*/}"
        if ! cmp -s "$f" "$dest"; then
            cp "$f" "$dest"
        fi
    done
    if [[ -d "$assets_src/voice" ]]; then
        mkdir -p "$exchange/assets/voice"
        for voice in "$assets_src"/voice/*.mp3; do
            [[ -f "$voice" ]] || continue
            dest="$exchange/assets/voice/${voice##*/}"
            if ! cmp -s "$voice" "$dest"; then cp "$voice" "$dest"; fi
        done
    fi
fi
python3 - "$exchange/configuration.json" "$scene" <<'PYCONFIG'
import json, os, sys, tempfile, uuid
out, scene = sys.argv[1:]
# Display ID 0 is the extension's fallback for any display.
cfg = {"version": 1, "revision": "current:" + str(uuid.uuid4()), "scenes": [{
    "displayID": 0, "title": "Shittim Logon", "assetsPath": "assets",
    "sceneName": scene, "paused": False,
}]}
with tempfile.NamedTemporaryFile(mode="w", dir=os.path.dirname(out), delete=False) as f:
    json.dump(cfg, f, indent=1)
os.replace(f.name, out)
PYCONFIG

echo "==> 2/4 register the extension"
appex="$app/Contents/Extensions/ShittimWallpaper.appex"
registered_here() {
    local registration
    registration=$(/usr/bin/pluginkit -m -D -v -i "$ext_id") || return 1
    printf '%s\n' "$registration" | grep -F "$appex"
}
if ! registered_here; then
    lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
    "$lsregister" -f "$app"
    /usr/bin/pluginkit -a "$appex"
    /usr/bin/pluginkit -e use -i "$ext_id"
    if ! registered_here; then
        echo "extension registration could not be confirmed; store left unchanged" >&2
        exit 1
    fi
fi

echo "==> 3/4 point the lock screen at our extension"
activate_selection enable

echo "==> 4/4 reload WallpaperAgent"
"$here/scripts/reload-wallpaper-agent.sh"
echo "Lock the screen (Ctrl-Cmd-Q) to verify the scene. To restore the previous selection, run: $0 disable"
