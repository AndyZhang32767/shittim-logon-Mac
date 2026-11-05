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
