"""The mods from the game's mod manager (baldursgate3/modio_mods.py): BG3
Tools > Complete Mods With mod.io Info, and the reminder to unsubscribe when
one is removed."""

from __future__ import annotations

import urllib.error
import urllib.parse

from basic_games.games.baldursgate3 import modio_mods
from basic_games.games.baldursgate3.plugins import lists_view
from test_lists import FakeUI, Instance

UA, UB, UC, UD, UE = (f"30000000-0000-0000-0000-00000000000{i}" for i in (1, 2, 3, 4, 5))


def modio(mods: dict[str, dict]):
    """A fake mod.io that knows the mods by name; asking a mod by id is a 404
    (a PublishHandle isn't an id)."""
    asked = []

    def fetch(url: str):
        path, _, query = url.split("/v1", 1)[1].partition("?")
        params = dict(urllib.parse.parse_qsl(query))
        asked.append((path, params.get("_q", "")))
        if path == "/games":
            return {"data": [{"id": 629}]}
        if path == "/games/629/tags":
            return {"data": [{"name": "Categories", "tags": ["Gameplay", "Visuals"]}, {"name": "Platform", "tags": ["PC"]}]}
        if path == "/games/629/mods":
            hit = mods.get(params.get("_q", ""))
            return {"data": [hit] if hit else []}
        raise urllib.error.HTTPError(url, 404, "no", None, None)

    fetch.asked = asked
    return fetch


def remote(name: str, mod_id: int, category: str = "Gameplay") -> dict:
    return {
        "id": mod_id, "name": name, "profile_url": f"https://mod.io/g/baldursgate3/m/{mod_id}",
        "summary": f"What {name} does", "submitted_by": {"username": "Author"},
        "tags": [{"name": "PC"}, {"name": category}], "modfile": {"version": "1.2"},
    }


class CompleteTest(Instance):
    def flow(self, ui=None, fetch=None):
        flow = lists_view.ListsFlow(self.game, self.organizer, ui or FakeUI())
        flow.modio_fetch = fetch
        return flow

    def test_without_key_points_to_settings(self):
        ui = FakeUI()
        self.assertIsNone(self.flow(ui, lambda url: self.fail("asked mod.io")).complete_modio())
        self.assertIn("Settings > Plugins", ui.errors[0])

    def test_completes_the_mods_from_modio(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        self.make("Game Mod", UA, meta='[General]\ncomments="mod.io, by Someone"\n', folder="Real")
        self.make("Handle Mod", UB, publish_handle=999, meta="[General]\nnotes=mine\n")
        self.make("Has Page", UC, meta="[General]\ncomments=mod.io\nurl=https://x\n")
        self.make("Nexus Mod", UD, meta="[General]\nmodid=5\n")
        self.make("Unknown", UE, meta='[General]\ncomments="mod.io, de X"\n')
        fetch = modio({"Game Mod": remote("Game Mod", 11), "Handle Mod": remote("Handle Mod", 12, "Visuals")})
        ui = FakeUI()
        result = self.flow(ui, fetch).complete_modio()
        self.assertEqual(result, {"done": ["Game Mod", "Handle Mod"], "missing": ["Unknown"]})
        # by name only: no PublishHandle asked as an id
        self.assertFalse([p for p, _ in fetch.asked if p.startswith("/games/629/mods/")])
        self.assertEqual(sorted(q for p, q in fetch.asked if p == "/games/629/mods"), ["Game Mod", "Handle Mod", "Unknown"])
        self.assertEqual(self.organizer.given("url", "Game Mod"), "https://mod.io/g/baldursgate3/m/11")
        self.assertEqual(self.organizer.given("categories", "Handle Mod"), ["Visuals"])
        self.assertIsNone(self.organizer.given("url", "Has Page"))
        self.assertIsNone(self.organizer.given("url", "Nexus Mod"))
        mods = self.organizer.modList()
        self.assertEqual(mods.getMod("Game Mod").notes(), "What Game Mod does")
        self.assertEqual(mods.getMod("Handle Mod").notes(), "mine")
        self.assertEqual(self.organizer.refreshed, 1)
        self.assertIn("Unknown", ui.messages[0])

    def test_nothing_to_complete(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        self.make("Nexus Mod", UD)
        ui = FakeUI()
        self.assertEqual(self.flow(ui, lambda url: self.fail("asked")).complete_modio(), {"done": [], "missing": []})
        self.assertEqual(len(ui.messages), 1)

    def test_module_name_is_asked(self):
        rows = [{"name": "Folder Name", "url": "", "comments": "mod.io", "notes": "", "path": self.tmp}]

        class Item:
            name = "Folder Name"
            modio_ids = set()
            modules = [{"name": "Module Name"}]

        self.assertEqual(modio_mods.candidates(rows, [Item()])[0]["ask"], "Module Name")
        self.assertEqual(modio_mods.candidates(rows, [])[0]["ask"], "Folder Name")


class RemovalTest(Instance):
    def watch(self):
        shown, scheduled = [], []
        watch = modio_mods.RemovalWatch(
            self.game, self.organizer,
            notify=lambda game, names: shown.append(list(names)),
            schedule=lambda ms, fn: scheduled.append(fn),
        )
        return watch, shown, scheduled

    def test_one_notice_for_several_removals(self):
        self.make("From Game", UA, meta='[General]\ncomments="mod.io, por X"\n')
        self.make("Also Game", UB, meta="[General]\ncomments=mod.io\n")
        self.make("Nexus Mod", UC)
        watch, shown, scheduled = self.watch()
        watch.remember()
        self.assertEqual(watch.names, {"From Game", "Also Game"})
        # MO2 turns them off while removing them: listing again drops nothing
        self.organizer.mod_order.remove("From Game")
        watch.remember()
        watch.removed("Nexus Mod")
        watch.removed("From Game")
        watch.removed("Also Game")
        self.assertEqual(len(scheduled), 1)
        scheduled[0]()
        self.assertEqual(shown, [["From Game", "Also Game"]])
        watch.flush()
        self.assertEqual(len(shown), 1)

    def test_turned_off_and_installed(self):
        watch, shown, scheduled = self.watch()
        root = self.make("New", UA, meta="[General]\ncomments=mod.io\n")
        watch.installed(self.organizer.modList().getMod("New"))
        self.organizer.settings[(self.game.name(), modio_mods.WARN_SETTING)] = False
        watch.removed("New")
        self.assertEqual((shown, scheduled), ([], []))
        self.assertTrue(root.is_dir())

    def test_game_plugin_wires_it(self):
        self.make("From Game", UA, meta="[General]\ncomments=mod.io\n")
        shown = []
        watch = self.game.removal_watch()
        watch._notify = lambda game, names: shown.append(names)
        watch._schedule = lambda ms, fn: fn()
        self.game._on_ui(None)
        self.game._on_mod_states({})
        self.game._on_mod_removed("From Game")
        self.assertEqual(shown, [["From Game"]])
        self.game._on_mod_installed(self.organizer.modList().getMod("From Game"))
        self.assertIn("From Game", watch.names)

    def test_notice_text_and_window(self):
        text = modio_mods.unsubscribe_text(["A", "B"])
        self.assertIn("A, B", text)
        self.assertIn("mod.io", text)
        modio_mods.show_unsubscribe_notice(self.game, ["A"])
        box = self.game._unsubscribe_notice
        self.assertFalse(box.isModal())
        box.checkBox().setChecked(True)
        box.done(0)
        self.assertIs(self.organizer.settings[(self.game.name(), modio_mods.WARN_SETTING)], False)
