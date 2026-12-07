"""The mods from the game's mod manager (baldursgate3/modio_mods.py): BG3
Tools > Complete Mods With mod.io Info, and the reminder to unsubscribe when
one is removed."""

from __future__ import annotations

import urllib.error
import urllib.parse

from basic_games.games.baldursgate3 import modio_mods
from basic_games.games.baldursgate3.plugins import lists_view
from test_lists import FakeUI, Instance

UA, UB, UC, UD, UE, UF, UG, UH = (f"30000000-0000-0000-0000-00000000000{i}" for i in range(1, 9))


def modio(mods: dict[str, dict]):
    """A fake mod.io that knows the mods by name; asking a mod by id is a 404
    (a PublishHandle isn't an id)."""
    asked = []

    def fetch(url: str):
        path, _, query = url.split("/v1", 1)[1].partition("?")
        params = dict(urllib.parse.parse_qsl(query))
        asked.append((path, params.get("name-lk", "")))
        if path == "/games":
            return {"data": [{"id": 6715}]}
        if path == "/games/6715/tags":
            return {"data": [{"name": "Categories", "tags": ["Gameplay", "Visuals"]}, {"name": "Platform", "tags": ["PC"]}]}
        if path == "/games/6715/mods":
            hit = mods.get(params.get("name-lk", ""))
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
        self.make("Handle Mod", UB, publish_handle=999, meta="[General]\ncomments=mod.io\nnotes=mine\n")
        # nearly every pak has a PublishHandle, Nexus mods too: never picked for it
        self.make("Nexus With Handle", UF, publish_handle=555, meta="[General]\nmodid=9\n")
        self.make("Nexus Said mod.io", UG, meta="[General]\nmodid=8\ncomments=mod.io\n")
        self.make("Manual With Handle", UH, publish_handle=444)
        self.make("Has Page", UC, meta="[General]\ncomments=mod.io\nurl=https://x\n")
        self.make("Nexus Mod", UD, meta="[General]\nmodid=5\n")
        self.make("Unknown", UE, meta='[General]\ncomments="mod.io, de X"\n')
        fetch = modio({"Game Mod": remote("Game Mod", 11), "Handle Mod": remote("Handle Mod", 12, "Visuals")})
        ui = FakeUI()
        result = self.flow(ui, fetch).complete_modio()
        self.assertEqual(result, {"done": ["Game Mod", "Handle Mod"], "missing": ["Unknown"], "not_asked": 0})
        # by name only: no PublishHandle asked as an id
        self.assertFalse([p for p, _ in fetch.asked if p.startswith("/games/6715/mods/")])
        self.assertEqual(sorted(q for p, q in fetch.asked if p == "/games/6715/mods"), ["Game Mod", "Handle Mod", "Unknown"])
        self.assertEqual(self.organizer.given("url", "Game Mod"), "https://mod.io/g/baldursgate3/m/11")
        self.assertEqual(self.organizer.given("categories", "Handle Mod"), ["Visuals"])
        self.assertIsNone(self.organizer.given("url", "Has Page"))
        self.assertIsNone(self.organizer.given("url", "Nexus Mod"))
        mods = self.organizer.modList()
        self.assertEqual(mods.getMod("Game Mod").notes(), "What Game Mod does")
        self.assertEqual(mods.getMod("Handle Mod").notes(), "mine")
        self.assertEqual(self.organizer.refreshed, 1)
        self.assertIn("Unknown", ui.messages[0])

    def test_refused_search_stops_and_says_so(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        for name, uuid in (("One", UA), ("Two", UB), ("Three", UC)):
            self.make(name, uuid, meta="[General]\ncomments=mod.io\n")
        asked = []

        def refuses(url):
            path = url.split("/v1", 1)[1].split("?", 1)[0]
            if path == "/games":
                return {"data": [{"id": 6715}]}
            asked.append(path)
            raise urllib.error.HTTPError(url, 404, "no", None, None)

        ui = FakeUI()
        result = self.flow(ui, refuses).complete_modio()
        self.assertEqual(asked, ["/games/6715/mods"])
        self.assertEqual((result["done"], result["not_asked"]), ([], 2))
        self.assertIn("404", ui.messages[0])
        self.assertIsNone(self.organizer.given("url", "One"))

    def test_nothing_to_complete(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        self.make("Nexus Mod", UD)
        ui = FakeUI()
        self.assertEqual(self.flow(ui, lambda url: self.fail("asked")).complete_modio(), {"done": [], "missing": [], "not_asked": 0})
        self.assertEqual(len(ui.messages), 1)

    def test_module_name_is_asked(self):
        rows = [{"name": "Folder Name", "url": "", "comments": "mod.io", "notes": "", "path": self.tmp}]

        class Item:
            name = "Folder Name"
            nexus_id = 0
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


class Window:
    """A progress window that records what it was told."""

    def __init__(self, cancel_when=lambda: False):
        self.cancel_when = cancel_when
        self.values, self.labels, self.maximums = [], [], []
        self.auto, self.closed = [], 0

    def setAutoClose(self, value):
        self.auto.append(("close", value))

    def setAutoReset(self, value):
        self.auto.append(("reset", value))

    def setValue(self, value):
        self.values.append(value)

    def setMaximum(self, value):
        self.maximums.append(value)

    def setLabelText(self, text):
        self.labels.append(text)

    def wasCanceled(self):
        return self.cancel_when()

    def close(self):
        self.closed += 1


class ProgressTest(Instance):
    flow = CompleteTest.flow

    def setUp(self):
        super().setUp()
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        for name, uuid in (("One", UA), ("Two", UB), ("Three", UC)):
            self.make(name, uuid, meta="[General]\ncomments=mod.io\n")
        self.windows = []

    def window(self, cancel_when=lambda: False):
        def make(title, maximum, cancelable=True):
            self.windows.append(Window(cancel_when))
            return self.windows[-1]

        self.game.progress_window = make

    def test_one_window_for_the_whole_run(self):
        self.window()
        fetch = modio({n: remote(n, i) for i, n in enumerate(("One", "Two", "Three"), 1)})
        result = self.flow(FakeUI(), fetch).complete_modio()
        self.assertEqual(result["done"], ["One", "Two", "Three"])
        self.assertEqual(len(self.windows), 1)
        window = self.windows[0]
        self.assertEqual(window.closed, 1)
        # never closes or resets itself at 100 % (that made it flicker)
        self.assertEqual(window.auto, [("close", False), ("reset", False)])
        self.assertLessEqual(max(window.values), 3)

    def test_each_mod_named_in_the_window(self):
        seen = []
        rows = [{"ask": n, "name": n} for n in ("One", "Two")]
        modio_mods.ask_modio("key", rows, modio({}), lambda i, name: seen.append((i, name)))
        self.assertEqual(seen, [(0, "One"), (1, "Two"), (2, "")])

    def test_cancel_stops_after_the_current_mod_and_still_sums_up(self):
        import time

        asked = []
        inner = modio({n: remote(n, i) for i, n in enumerate(("One", "Two", "Three"), 1)})

        def slow(url):
            if "/games/6715/mods" in url:
                asked.append(url)
                time.sleep(0.2)
            return inner(url)

        self.window(cancel_when=lambda: bool(asked))
        ui = FakeUI()
        result = self.flow(ui, slow).complete_modio()
        self.assertEqual(len(asked), 1)
        self.assertEqual(result["done"], ["One"])
        self.assertEqual(result["not_asked"], 2)
        self.assertIn("2", ui.messages[0])
        self.assertEqual(self.windows[0].closed, 1)

    def test_cancel_while_reading_changes_nothing(self):
        self.window(cancel_when=lambda: True)
        flow = self.flow(FakeUI(), lambda url: self.fail("asked mod.io"))
        original = flow._in_worker

        def canceled_first(title, maximum, work, partial=False):
            return original(title, maximum, lambda progress, canceled: work(progress, lambda: True), partial)

        flow._in_worker = canceled_first
        self.assertIsNone(flow.complete_modio())
        self.assertEqual(self.organizer.given("url", "One"), None)


class UpdatesTest(Instance):
    """BG3 Tools > Check mod.io for Updates: one request for every mod with a
    mod.io page, and MO2's update arrow on the newer ones."""

    def flow(self, ui=None, fetch=None):
        flow = lists_view.ListsFlow(self.game, self.organizer, ui or FakeUI())
        flow.modio_fetch = fetch
        return flow

    @staticmethod
    def modio_pages(versions: dict[str, str]):
        asked = []

        def fetch(url: str):
            path, _, query = url.split("/v1", 1)[1].partition("?")
            params = dict(urllib.parse.parse_qsl(query))
            asked.append((path, params))
            if path == "/games/6715/tags":
                return {"data": []}
            wanted = params.get("name_id-in", "").split(",")
            return {"data": [
                {"id": i, "name": slug.title(), "name_id": slug, "modfile": {"version": versions[slug]}}
                for i, slug in enumerate(wanted, 1) if slug in versions
            ]}

        fetch.asked = asked
        return fetch

    def test_page_slug(self):
        self.assertEqual(modio_mods.page_slug("https://mod.io/g/baldursgate3/m/Elven-Head-Pack"), "elven-head-pack")
        self.assertEqual(modio_mods.page_slug("https://mod.io/g/baldursgate3/m/x?y=1"), "x")
        self.assertEqual(modio_mods.page_slug("https://www.nexusmods.com/baldursgate3/mods/1"), "")
        self.assertEqual(modio_mods.page_slug(""), "")

    def test_is_newer(self):
        self.assertTrue(modio_mods.is_newer("1.0.0.44", "1.0.0.43"))
        self.assertTrue(modio_mods.is_newer("1.1", "1.0.0.9"))
        self.assertFalse(modio_mods.is_newer("1.0.0.43", "1.0.0.43"))
        self.assertFalse(modio_mods.is_newer("1.0", "1.0.0.0"))
        self.assertFalse(modio_mods.is_newer("1.0.0.1", "1.0.0.2"))
        self.assertFalse(modio_mods.is_newer("", "1.0"))
        self.assertTrue(modio_mods.is_newer("beta 2", "beta 1"))
        self.assertFalse(modio_mods.is_newer("Beta", "beta"))
        self.assertTrue(modio_mods.is_newer("v2", "1.0"))

    def test_marks_the_newer_mods_with_one_request(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        page = "https://mod.io/g/baldursgate3/m/"
        self.make("Old", UA, meta=f"[General]\nversion=1.0.0.43\nurl={page}queens-garments\n")
        self.make("Current", UB, meta=f"[General]\nversion=1.0.0.5\nurl={page}elven-head-pack\n")
        self.make("Gone", UC, meta=f"[General]\nversion=1.0\nurl={page}removed-mod\n")
        self.make("Nexus", UD, meta="[General]\nmodid=5\nurl=https://www.nexusmods.com/baldursgate3/mods/5\n")
        fetch = self.modio_pages({"queens-garments": "1.0.0.44", "elven-head-pack": "1.0.0.5"})
        ui = FakeUI()
        self.assertEqual(self.flow(ui, fetch).check_modio_updates(), ["Old"])
        mods_asked = [p for p, _ in fetch.asked if p == "/games/6715/mods"]
        self.assertEqual(len(mods_asked), 1)
        self.assertEqual(
            sorted(dict(fetch.asked)["/games/6715/mods"]["name_id-in"].split(",")),
            ["elven-head-pack", "queens-garments", "removed-mod"],
        )
        self.assertEqual(self.organizer.given("newest", "Old"), "1.0.0.44")
        self.assertIsNone(self.organizer.given("newest", "Current"))
        self.assertIn("1.0.0.43", ui.messages[0])
        self.assertIn("1.0.0.44", ui.messages[0])

    def test_up_to_date_and_without_pages(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        ui = FakeUI()
        self.assertEqual(self.flow(ui, lambda url: self.fail("asked")).check_modio_updates(), [])
        self.assertIn("Complete Mods With mod.io Info", ui.messages[0])
        self.make("Current", UB, meta="[General]\nversion=1.0.0.5\nurl=https://mod.io/g/baldursgate3/m/elven-head-pack\n")
        ui = FakeUI()
        self.assertEqual(self.flow(ui, self.modio_pages({"elven-head-pack": "1.0.0.5"})).check_modio_updates(), [])
        self.assertIn("1", ui.messages[0])

    def test_without_key_and_refused(self):
        ui = FakeUI()
        self.assertIsNone(self.flow(ui, lambda url: self.fail("asked")).check_modio_updates())
        self.assertIn("modio_api_key", ui.errors[0])
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        self.make("Old", UA, meta="[General]\nversion=1.0\nurl=https://mod.io/g/baldursgate3/m/a\n")

        def refuses(url):
            raise urllib.error.HTTPError(url, 403, "no", None, None)

        ui = FakeUI()
        self.assertIsNone(self.flow(ui, refuses).check_modio_updates())
        self.assertEqual(len(ui.errors), 1)
        self.assertIsNone(self.organizer.given("newest", "Old"))

    def test_many_mods_go_100_to_a_request(self):
        from basic_games.games.baldursgate3.modio import ModIo

        fetch = self.modio_pages({f"m{i}": "2.0" for i in range(250)})
        found = ModIo("key", fetch).mods_by_slug([f"m{i}" for i in range(250)])
        self.assertEqual(len(found), 250)
        self.assertEqual(len([p for p, _ in fetch.asked if p == "/games/6715/mods"]), 3)
