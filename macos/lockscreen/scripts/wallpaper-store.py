"""Edit only existing selections; keep an undo journal for one activation."""
import argparse
import datetime
import fcntl
import os
from pathlib import Path
import plistlib
import stat
import tempfile

PROVIDER = "dev.shittim.logon.lockscreen"
WALLPAPER_MACHINE = "app.wallpapermachine.wallpaper-extension"


def entries(root, field):
    paths = [("AllSpacesAndDisplays",), ("SystemDefault",)]
    paths += [("Displays", key) for key in root.get("Displays", {})]
    for key, space in root.get("Spaces", {}).items():
        paths.append(("Spaces", key, "Default"))
        paths.extend(("Spaces", key, "Displays", d) for d in space.get("Displays", {}))
    for path in paths:
        node = root
        for key in path:
            node = node.get(key, {}) if isinstance(node, dict) else {}
        if isinstance(node, dict) and isinstance(node.get(field), dict):
            yield path, node


def choices(idle):
    return idle.get("Content", {}).get("Choices", [])


def owned(selection):
    selected = choices(selection)
    return bool(selected) and all(c.get("Provider") == PROVIDER for c in selected)


def selected_providers(nodes, field):
    return {c["Provider"] for n in nodes.values() for c in choices(n[field])
            if isinstance(c.get("Provider"), str)}


def original_for(path, originals):
    # WallpaperAgent creates display/Space combinations while an activation is
    # running. Restore their inherited selection from the closest saved ancestor.
    candidates = [path]
    if path[0] == "Spaces" and len(path) == 4:
        candidates += [("Spaces", path[1], "Default"), ("Displays", path[3])]
    candidates += [("AllSpacesAndDisplays",), ("SystemDefault",)]
    for candidate in candidates:
        if candidate in originals:
            return originals[candidate]
    raise ValueError("no saved original for an inherited Shittim selection; store left unchanged")


def write(path, data, mode=0o600, expected=None):
    fd, name = tempfile.mkstemp(dir=path.parent, prefix="." + path.name + ".")
    try:
        with os.fdopen(fd, "wb") as out:
            os.fchmod(out.fileno(), mode)
            plistlib.dump(data, out, fmt=plistlib.FMT_BINARY)
            out.flush()
            os.fsync(out.fileno())
        if expected is not None and path.read_bytes() != expected:
            raise ValueError("wallpaper store changed during the operation; try again")
        os.replace(name, path)
    finally:
        Path(name).unlink(missing_ok=True)


def run(action, store, journal, field, allow_wallpaper_machine_desktop=False):
    raw = store.read_bytes()
    root = plistlib.loads(raw)
    nodes = dict(entries(root, field))
    if action == "status":
        providers = selected_providers(nodes, field)
        print(f"store {field} providers: " + (", ".join(sorted(providers)) or "none"))
        print("active undo journal:  " + ("yes" if journal.exists() else "no"))
        if PROVIDER in providers and not journal.exists():
            print(f"warning: {field} still uses Shittim without an undo journal")
            if journal.with_name("Index.plist").exists():
                print("legacy backup found; use Restore Original Lock Screen to attempt recovery")
            else:
                print("select another wallpaper in System Settings")
        return

    if action in ("check-enable", "enable"):
        if journal.exists():
            raise ValueError("an activation journal already exists; disable before enabling again")
        if not nodes:
            raise ValueError(f"no supported {field} selections found; store left unchanged")
        providers = selected_providers(nodes, field)
        if WALLPAPER_MACHINE in providers and not (field == "Desktop" and allow_wallpaper_machine_desktop):
            raise ValueError(f"WallpaperMachine is selected for {field}; disable its corresponding animation before enabling Shittim")
        if PROVIDER in providers:
            raise ValueError(f"Shittim is already selected for {field} without an active undo journal; select another wallpaper in System Settings")
        if action == "check-enable":
            return
        mode = stat.S_IMODE(store.stat().st_mode)
        now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
        choice = {"Provider": PROVIDER, "Configuration": b"current", "Files": []}
        selection = {"Content": {"Choices": [choice], "Shuffle": "$null",
                                 "EncodedOptionValues": plistlib.dumps(
                                     {"values": {}}, fmt=plistlib.FMT_BINARY)},
                     "LastSet": now, "LastUse": now}
        write(journal, {"version": 1, "choice": choice, "entries": [
            {"path": list(path), "idle": node[field]} for path, node in nodes.items()]})
        for node in nodes.values():
            node[field] = selection
        write(store, root, mode, raw)
        print(f"updated {len(nodes)} {field} selections")
        return

    if action == "recover-legacy":
        if journal.exists() or PROVIDER not in selected_providers(nodes, field):
            return
        legacy = plistlib.loads(journal.with_name("Index.plist").read_bytes())
        originals = {path: node[field] for path, node in entries(legacy, field)
                     if (providers := selected_providers({path: node}, field))
                     and PROVIDER not in providers}
        recovered = []
        for path, node in nodes.items():
            if PROVIDER not in selected_providers({path: node}, field):
                continue
            if not owned(node[field]):
                raise ValueError(f"mixed {field} providers cannot be recovered from the legacy backup")
            recovered.append({"path": list(path), "idle": original_for(path, originals)})
        write(journal, {"version": 1, "choice": {"Provider": PROVIDER}, "entries": recovered})
        print(f"prepared recovery for {len(recovered)} {field} selections from the legacy backup")
        return

    if not journal.exists():
        if any(c.get("Provider") == PROVIDER for n in nodes.values() for c in choices(n[field])):
            raise ValueError("Shittim is selected but no active undo journal exists; select another wallpaper in System Settings")
        print("no active undo journal; store left unchanged")
        return
    if action == "finish-restore":
        if any(c.get("Provider") == PROVIDER for n in nodes.values() for c in choices(n[field])):
            raise ValueError("Shittim is still selected after reloading WallpaperAgent")
        journal.unlink()
        return
    undo = plistlib.loads(journal.read_bytes())
    if undo["version"] != 1 or undo["choice"].get("Provider") != PROVIDER:
        raise ValueError("unrecognized undo journal")
    originals = {tuple(entry["path"]): entry["idle"] for entry in undo["entries"]}
    restored = 0
    for path, node in nodes.items():
        # System metadata and newly inherited paths may differ from our write.
        # Ownership identifies our selection; never replace another provider.
        if owned(node[field]):
            node[field] = original_for(path, originals)
            restored += 1
    if any(c.get("Provider") == PROVIDER for n in nodes.values() for c in choices(n[field])):
        raise ValueError("some Shittim selections do not match the undo journal; store left unchanged")
    if restored:
        write(store, root, stat.S_IMODE(store.stat().st_mode), raw)
    print(f"restored {restored} {field} selections; later changes to other selections preserved")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("check-enable", "enable", "recover-legacy", "restore",
                                           "finish-restore", "status"))
    parser.add_argument("store", type=Path)
    parser.add_argument("journal", type=Path)
    parser.add_argument("--field", choices=("Idle", "Desktop"), default="Idle")
    parser.add_argument("--allow-wallpaper-machine-desktop", action="store_true")
    args = parser.parse_args()
    try:
        if args.action in ("status", "check-enable"):
            run(args.action, args.store, args.journal, args.field, args.allow_wallpaper_machine_desktop)
        else:
            args.journal.parent.mkdir(parents=True, exist_ok=True)
            with (args.journal.parent / "wallpaper-store.lock").open("a") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                run(args.action, args.store, args.journal, args.field, args.allow_wallpaper_machine_desktop)
    except (OSError, ValueError, TypeError, AttributeError, KeyError, plistlib.InvalidFileException) as error:
        parser.exit(1, f"wallpaper store: {error}\n")


if __name__ == "__main__":
    main()
