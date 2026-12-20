"""The entry points MO2 loads (createPlugin in each package's __init__.py),
imported from their files with the package folders MO2 builds from the
repository's two plugin trees."""

from __future__ import annotations

import importlib.util
import sys
import unittest

from harness import PLUGINS, UPSTREAM


def load(name: str, *folders):
    spec = importlib.util.spec_from_file_location(
        name, folders[0] / "__init__.py", submodule_search_locations=[str(f) for f in folders])
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    try:
        spec.loader.exec_module(module)
    except BaseException:
        sys.modules.pop(name, None)
        raise
    return module


class Entries(unittest.TestCase):
    def test_wizard_entry_makes_the_installer_and_adds_its_lib_folder(self):
        saved = list(sys.path)
        self.addCleanup(lambda: sys.path.__setitem__(slice(None), saved))
        module = load("wizard_entry_test", UPSTREAM / "installer_wizard", PLUGINS / "installer_wizard")
        self.addCleanup(lambda: [sys.modules.pop(n) for n in list(sys.modules) if n.startswith("wizard_entry_test")])
        plugin = module.createPlugin()
        self.assertEqual(plugin.name(), "BAIN Wizard Installer")
        self.assertTrue(any(p.endswith("installer_wizard\lib") for p in sys.path))

    def test_elden_ring_archive_entry_makes_the_installer(self):
        module = load("er_archive_entry_test", UPSTREAM / "eldenring_mo2_archive_installer",
                      PLUGINS / "eldenring_mo2_archive_installer")
        self.addCleanup(lambda: [sys.modules.pop(n) for n in list(sys.modules) if n.startswith("er_archive_entry_test")])
        plugin = module.createPlugin()
        self.assertIsInstance(plugin, module.EldenRingArchiveInstaller)


if __name__ == "__main__":
    unittest.main()
