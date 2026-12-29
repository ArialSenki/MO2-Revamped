"""Regression cases for the navigation verifier. All profiles are synthetic."""
import importlib.util
import tempfile
import unittest
from pathlib import Path

# Isolated Python and coverage runs need not have this directory on sys.path.
spec = importlib.util.spec_from_file_location("fomod_navigation", Path(__file__).with_name("fomod_navigation.py"))
fomod_navigation = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fomod_navigation)


class NavigationVerifier(unittest.TestCase):
    def test_profile_entries(self):
        with tempfile.TemporaryDirectory() as directory:
            instance = Path(directory)
            mod = instance / "mods/Navigation Finish"
            (mod / "data").mkdir(parents=True)
            (mod / "meta.ini").touch()
            for item, content in (("Red", "Red"), ("Silver", "Silver"), ("bonusRed", "Red")):
                (mod / "data" / (item + ".txt")).write_text(content)
            profile = instance / "profiles/Default/modlist.txt"
            profile.parent.mkdir(parents=True)
            for entries in ("#Navigation Finish", "?Navigation Finish",
                            "+Navigation Finish\nNavigation Cancel",
                            "+Navigation Finish\n- Navigation Cancel ",
                            "+Navigation Finish\n-navigation CANCEL",
                            "+Navigation Finish\n-Navigation Finish"):
                with self.subTest(entries=entries), self.assertRaises(AssertionError):
                    profile.write_text(entries, encoding="utf-8-sig")
                    fomod_navigation.check(instance)
            for entries in ("Navigation Finish", "#Navigation Finish\n+Navigation Finish",
                            "-Navigation Finish", "*Navigation Finish",
                            "+navigation FINISH"):
                with self.subTest(entries=entries):
                    profile.write_text(entries, encoding="utf-8-sig")
                    fomod_navigation.check(instance)


if __name__ == "__main__":
    unittest.main()
