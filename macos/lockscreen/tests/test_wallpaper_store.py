import contextlib
import copy
import importlib.util
import io
from pathlib import Path
import plistlib
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    "wallpaper_store", Path(__file__).parents[1] / "scripts/wallpaper-store.py")
store = importlib.util.module_from_spec(spec)
spec.loader.exec_module(store)


def selection(provider, config=b"original"):
    return {"Content": {"Choices": [{"Provider": provider, "Configuration": config}]}}


class RecoveryTests(unittest.TestCase):
    def test_legacy_recovery_limits_changes_to_orphans_in_the_requested_field(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            base = Path(directory)
            path = base / "store.plist"
            journal = base / "undo.plist"
            original = selection(store.WALLPAPER_MACHINE)
            shittim = selection(store.PROVIDER)
            later = selection("later")
            (base / "Index.plist").write_bytes(plistlib.dumps({"SystemDefault": {"Desktop": original}}))
            root = {"SystemDefault": {"Desktop": shittim, "Idle": later},
                    "Displays": {"inherited": {"Desktop": shittim}, "changed": {"Desktop": later}}}
            path.write_bytes(plistlib.dumps(root))
            store.run("recover-legacy", path, journal, "Desktop")
            self.assertEqual(plistlib.loads(path.read_bytes()), root)
            store.run("restore", path, journal, "Desktop")
            store.run("finish-restore", path, journal, "Desktop")
            self.assertEqual(plistlib.loads(path.read_bytes()), {
                "SystemDefault": {"Desktop": original, "Idle": later},
                "Displays": {"inherited": {"Desktop": original}, "changed": {"Desktop": later}}})
            self.assertFalse(journal.exists())

    def test_wallpaper_machine_blocks_only_the_selected_field(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "store.plist"
            journal = Path(directory) / "undo.plist"
            wallpaper_machine = selection(store.WALLPAPER_MACHINE)
            before = plistlib.dumps({"SystemDefault": {
                "Desktop": wallpaper_machine, "Idle": selection("default")}})
            path.write_bytes(before)
            for action in ("check-enable", "enable"):
                with self.assertRaisesRegex(ValueError, "WallpaperMachine"):
                    store.run(action, path, journal, "Desktop")
                self.assertEqual(path.read_bytes(), before)
                self.assertFalse(journal.exists())
            with contextlib.redirect_stdout(io.StringIO()):
                store.run("check-enable", path, journal, "Desktop", allow_wallpaper_machine_desktop=True)
                store.run("enable", path, journal, "Desktop", allow_wallpaper_machine_desktop=True)
                self.assertEqual(plistlib.loads(path.read_bytes())["SystemDefault"]["Idle"], selection("default"))
                store.run("restore", path, journal, "Desktop")
                store.run("finish-restore", path, journal, "Desktop")
                self.assertEqual(plistlib.loads(path.read_bytes()), plistlib.loads(before))
                store.run("enable", path, journal, "Idle")
            self.assertEqual(plistlib.loads(path.read_bytes())["SystemDefault"]["Desktop"],
                             wallpaper_machine)

    def test_desktop_compatibility_does_not_override_wallpaper_machine_saver(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "store.plist"
            journal = Path(directory) / "undo.plist"
            path.write_bytes(plistlib.dumps({"SystemDefault": {
                "Idle": selection(store.WALLPAPER_MACHINE)}}))
            with self.assertRaisesRegex(ValueError, "WallpaperMachine"):
                store.run("enable", path, journal, "Idle", allow_wallpaper_machine_desktop=True)
            self.assertFalse(journal.exists())

    def test_new_space_display_and_normalized_choice_restore(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "store.plist"
            journal = Path(directory) / "undo.plist"
            original = selection("default")
            root = {"SystemDefault": {"Desktop": original}, "Spaces": {
                "space": {"Default": {"Desktop": selection("space-original")},
                          "Displays": {}}}}
            path.write_bytes(plistlib.dumps(root))
            with contextlib.redirect_stdout(io.StringIO()):
                store.run("enable", path, journal, "Desktop")
                active = plistlib.loads(path.read_bytes())
                inherited = copy.deepcopy(active["SystemDefault"]["Desktop"])
                inherited["Content"]["Choices"][0]["SystemMetadata"] = True
                active["Spaces"]["space"]["Displays"]["new-display"] = {
                    "Desktop": inherited}
                other = selection("user-new-wallpaper")
                active["Displays"] = {"external": {"Desktop": other}}
                path.write_bytes(plistlib.dumps(active))
                store.run("restore", path, journal, "Desktop")
                restored = plistlib.loads(path.read_bytes())
                self.assertEqual(restored["SystemDefault"]["Desktop"], original)
                self.assertEqual(restored["Spaces"]["space"]["Displays"]["new-display"]["Desktop"],
                                 selection("space-original"))
                self.assertEqual(restored["Displays"]["external"]["Desktop"], other)
                self.assertTrue(journal.exists())
                store.run("finish-restore", path, journal, "Desktop")
                self.assertFalse(journal.exists())
                store.run("enable", path, journal, "Desktop")

    def test_unknown_original_and_mixed_providers_leave_store_unchanged(self):
        for mixed in (False, True):
            with self.subTest(mixed=mixed), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "store.plist"
                journal = Path(directory) / "undo.plist"
                current = selection(store.PROVIDER)
                if mixed:
                    current["Content"]["Choices"].append({"Provider": "other"})
                path.write_bytes(plistlib.dumps({"Displays": {"new": {"Desktop": current}}}))
                journal.write_bytes(plistlib.dumps({"version": 1,
                    "choice": {"Provider": store.PROVIDER}, "entries": []}))
                before = path.read_bytes()
                with self.assertRaises(ValueError):
                    store.run("restore", path, journal, "Desktop")
                self.assertEqual(path.read_bytes(), before)
                self.assertTrue(journal.exists())


if __name__ == "__main__":
    unittest.main()
