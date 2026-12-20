"""BG3 Mod Manager's load orders and shared profiles (baldursgate3/lists.py,
shared_profile.py and plugins/lists_view.py), with a fake window."""

from __future__ import annotations

import io
import json
import time
import urllib.error
import zipfile
from pathlib import Path

from basic_games.games.baldursgate3 import lists, shared_profile
from basic_games.games.baldursgate3.plugins import lists_view, tools
from basic_games.games.baldursgate3.plugins import createPlugins
from paktools import mod_pak
from test_plugin import PluginBase

UA, UB, UC, UD = (f"20000000-0000-0000-0000-00000000000{i}" for i in (1, 2, 3, 4))
GUSTAVX = "cb555efe-2d9e-131f-8195-a89329d218ea"


class FakeUI:
    def __init__(self, path=None, accept=True, option=False):
        self.path, self.accept, self.option = path, accept, option
        self.reviews, self.results, self.messages, self.errors = [], [], [], []

    def open_file(self, title, filters):
        return self.path

    def save_file(self, title, default, filters):
        self.default = default
        return self.path

    def review(self, title, summary, rows, option, accept):
        self.reviews.append((summary, rows, option))
        return self.accept, self.option

    def result(self, title, summary, rows):
        self.results.append((summary, rows))

    def message(self, title, text):
        self.messages.append(text)

    def error(self, title, text):
        self.errors.append(text)


def write_meta(root: Path, text: str) -> None:
    (root / "meta.ini").write_text(text, encoding="utf-8")


class ParseTest(PluginBase):
    def write(self, name: str, text: str) -> Path:
        path = self.tmp / name
        path.write_text(text, encoding="utf-8")
        return path

    def test_saved_order_json(self):
        path = self.write("order.json", json.dumps({"Order": [{"UUID": UA, "Name": "A"}, {"UUID": "bad", "Name": "B"}]}))
        entries = lists.read_order_file(path)
        self.assertEqual([(e.uuid, e.name) for e in entries], [(UA, "A"), ("", "B")])

    def test_exported_mods_json(self):
        mods = [
            {"Index": 0, "UUID": UA, "Name": "A", "FileName": "C:/x/A.pak", "Folder": "A_f", "Version": {"Version": "1.0.0.0", "VersionInt": 36028797018963968}},
            {"Index": 1, "UUID": GUSTAVX, "Name": "GustavX"},
        ]
        entries = lists.read_order_file(self.write("export.json", "\ufeff" + json.dumps(mods)))
        self.assertEqual(len(entries), 1)
        self.assertEqual((entries[0].pak, entries[0].folder, entries[0].version64), ("A.pak", "A_f", 36028797018963968))

    def test_text_export_of_paks_with_parentheses(self):
        entries = lists.parse_text(
            "0. Mod A (Mod A (1).pak) https://x/y\n1. Mod (v2) (B (x) (y).pak)\n2. Odd (one (C.pak)\n"
        )
        self.assertEqual([(e.name, e.pak) for e in entries],
                         [("Mod A", "Mod A (1).pak"), ("Mod (v2)", "B (x) (y).pak"), ("Odd (one", "C.pak")])
        self.assertEqual(entries[0].urls, ["https://x/y"])
        for text in ("(a)" * 5000, "(" * 10000, "(a(b)" * 3000):  # a long line that isn't one is quick
            start = time.perf_counter()
            self.assertEqual(lists.parse_text("0. " + text), [])
            self.assertLess(time.perf_counter() - start, 2)

    def test_text_export(self):
        text = (
            "0. Mod A (ModA.pak) https://www.nexusmods.com/baldursgate3/mods/12\n"
            "Override Some Override (Over.pak) \n"
            "1. Mod (B) (ModB.pak)\n"
            "garbage line\n"
        )
        entries = lists.read_order_file(self.write("order.txt", text))
        self.assertEqual([e.pak for e in entries], ["ModA.pak", "ModB.pak"])
        self.assertEqual(entries[0].urls, ["https://www.nexusmods.com/baldursgate3/mods/12"])
        self.assertEqual(lists.nexus_id_in(entries[0].urls), 12)

    def test_tsv_export(self):
        text = (
            "Index\tName\tAuthor\tFileName\tTags\tDependencies\tURL\n"
            "0\tMod A\tMe\tModA.pak\t\t\thttps://a;https://b\n"
            "Override\tO\tMe\tO.pak\t\t\t\n"
            "1\tMod B\tMe\tModB.pak\n"
        )
        entries = lists.read_order_file(self.write("order.tsv", text))
        self.assertEqual([(e.name, e.pak) for e in entries], [("Mod A", "ModA.pak"), ("Mod B", "ModB.pak")])
        self.assertEqual(entries[0].urls, ["https://a", "https://b"])
        with self.assertRaises(lists.ListError):
            lists.read_order_file(self.write("bad.tsv", "Index\tName\n0\tA\n"))

    def test_modsettings(self):
        from basic_games.games.baldursgate3 import modsettings

        text = modsettings.render(
            [dict(modsettings.GUSTAVX), {"uuid": UB, "name": "B", "folder": "B", "version64": 1}], (4, 8, 0, 500)
        )
        entries = lists.read_order_file(self.write("modsettings.lsx", text))
        self.assertEqual([e.uuid for e in entries], [UB])

    def test_unreadable_files(self):
        for name, text in [("x.json", "{nope"), ("x.json", "3"), ("x.json", '{"a": 1}'), ("x.doc", "x"), ("e.txt", "nothing")]:
            with self.assertRaises(lists.ListError, msg=name):
                lists.read_order_file(self.write(name, text))
        with self.assertRaises(lists.ListError):
            lists.read_order_file(self.tmp / "gone.json")

    def test_search_links(self):
        links = lists.search_links("Mod A")
        self.assertEqual([l for l, _ in links], ["Nexus Mods", "mod.io"])
        self.assertIn("Mod%20A", links[0][1])
        given = lists.search_links("x", ["https://github.com/x", "ftp://no", "https://mod.io/g/baldursgate3/m/x"])
        self.assertEqual([l for l, _ in given], ["GitHub", "mod.io"])


class Instance(PluginBase):
    def setUp(self):
        super().setUp()
        self.install()

    def make(self, name, uuid=None, active=True, meta="", **kw):
        if uuid:
            root = self.pak_mod(name, uuid, active, **kw)
        else:
            root = self.organizer.add_mod(name, ["Root/bin/x.dll"], active)
        if meta:
            write_meta(root, meta)
        return root

    def installed(self):
        return lists.installed_mods(self.organizer, self.game.launch().cache)


class InstalledTest(Instance):
    def test_modules_and_origin(self):
        self.make("A", UA, meta="[General]\nmodid=12\ngameName=baldursgate3\ninstallationFile=A-12-1-0.zip\n"
                  "[installedFiles]\n1\\modid=12\n1\\fileid=345\nsize=1\n")
        self.make("B", UB, active=False, meta="[General]\nmodid=7\ninstallationFile=B.zip\n")
        downloads = Path(self.organizer.downloadsPath())
        downloads.mkdir(parents=True)
        (downloads / "B.zip.meta").write_text("[General]\nmodID=7\nfileID=99\n", encoding="utf-8")
        self.make("SE")
        self.organizer.add_mod("Sep_separator", [])
        found = {m.name: m for m in self.installed()}
        self.assertEqual(sorted(found), ["A", "B", "SE"])
        self.assertEqual((found["A"].nexus_id, found["A"].file_id, found["A"].active), (12, 345, True))
        self.assertEqual((found["B"].nexus_id, found["B"].file_id, found["B"].active), (7, 99, False))
        self.assertEqual(found["A"].uuids, {UA.casefold()})
        self.assertEqual(found["SE"].modules, [])


class MatchAndApplyTest(Instance):
    def test_match_by_uuid_pak_and_name(self):
        self.make("A", UA)
        self.make("B", UB)
        self.make("Old C", UC, active=False)
        self.make("New C", UC)
        entries = [
            lists.OrderEntry(name="whatever", uuid=UC),
            lists.OrderEntry(name="x", pak="B.pak"),
            lists.OrderEntry(name="a"),
            lists.OrderEntry(name="Not here", uuid=UD),
        ]
        matches = lists.match_entries(entries, self.installed())
        self.assertEqual([(m.mod, m.how) for m in matches], [("New C", "uuid"), ("B", "pak"), ("A", "name"), (None, "")])
        self.assertEqual(lists.ordered_mods(matches), ["New C", "B", "A"])

    def test_desired_order_keeps_other_places(self):
        self.assertEqual(
            lists.desired_order(["A", "x", "B", "y", "C"], ["C", "A", "B", "gone"]),
            ["C", "x", "A", "y", "B"],
        )

    def test_apply_orders_activates_and_turns_off(self):
        for name, uuid in (("A", UA), ("x_separator", None), ("B", UB), ("SE", None), ("C", UC), ("D", UD)):
            if name.endswith("_separator"):
                self.organizer.add_mod(name, [])
            else:
                self.make(name, uuid, active=name != "B")
        installed = self.installed()
        others = lists.paks_not_listed(installed, ["C", "A", "B"])
        self.assertEqual(others, ["D"])
        result = lists.apply_order(self.organizer.modList(), ["C", "A", "B"], True, others)
        self.assertEqual(self.organizer.mod_order, ["C", "x_separator", "A", "SE", "B", "D"])
        self.assertEqual(result, {"moved": 3, "activated": 1, "turned_off": 1})
        self.assertIn("B", self.organizer.active)
        self.assertNotIn("D", self.organizer.active)
        self.assertIn("SE", self.organizer.active)
        again = lists.apply_order(self.organizer.modList(), ["C", "A", "B"])
        self.assertEqual(again["moved"], 0)


class BG3MMFlowTest(Instance):
    def test_import(self):
        self.make("A", UA)
        self.make("B", UB, active=False)
        self.make("Z", UD)
        order = self.tmp / "order.json"
        order.write_text(json.dumps({"Order": [{"UUID": UB, "Name": "B"}, {"UUID": UA, "Name": "A"}, {"UUID": UC, "Name": "Missing One"}]}))
        ui = FakeUI(order, option=True)
        result = lists_view.ListsFlow(self.game, self.organizer, ui).import_bg3mm()
        summary, rows, option = ui.reviews[0]
        self.assertIn("1", option)
        self.assertEqual(rows[2][1], "Not installed")
        self.assertEqual([l for l, _ in rows[2][2]], ["Nexus Mods", "mod.io"])
        self.assertEqual(result["missing"], 1)
        self.assertEqual(self.organizer.mod_order[:2], ["B", "A"])
        self.assertEqual(self.organizer.active, {"A", "B"})
        self.assertEqual(len(ui.messages), 1)

    def test_canceled_or_unreadable_changes_nothing(self):
        self.make("A", UA)
        self.make("B", UB)
        order = self.tmp / "order.json"
        order.write_text(json.dumps({"Order": [{"UUID": UB}, {"UUID": UA}]}))
        flow = lists_view.ListsFlow(self.game, self.organizer, FakeUI(order, accept=False))
        self.assertIsNone(flow.import_bg3mm())
        self.assertEqual(self.organizer.mod_order, ["A", "B"])
        self.assertIsNone(lists_view.ListsFlow(self.game, self.organizer, FakeUI(None)).import_bg3mm())
        bad = self.tmp / "bad.json"
        bad.write_text("{")
        ui = FakeUI(bad)
        self.assertIsNone(lists_view.ListsFlow(self.game, self.organizer, ui).import_bg3mm())
        self.assertEqual(len(ui.errors), 1)


def modio_fetch(answers: dict):
    """A fake mod.io: each path (without the query) to its answer; an int
    answer is an HTTP error code."""
    asked = []

    def fetch(url: str):
        path = url.split("/v1", 1)[1].split("?", 1)[0]
        asked.append(url)
        answer = answers.get(path)
        if answer is None or isinstance(answer, int):
            raise urllib.error.HTTPError(url, answer or 404, "no", None, None)
        return answer

    fetch.asked = asked
    return fetch


class Response(io.BytesIO):
    def __init__(self, data: bytes):
        super().__init__(data)
        self.headers = {"Content-Length": str(len(data))}

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def zip_with_pak(tmp: Path, name: str, uuid: str) -> bytes:
    pak = mod_pak(tmp / f"{name}.pak", name, uuid)
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as z:
        z.write(pak, f"{name}.pak")
    pak.unlink()
    return buffer.getvalue()


class SharedProfileTest(Instance):
    def profile_instance(self):
        self.make("Nexus A", UA, publish_handle=321, meta="[General]\nmodid=12\ngameName=baldursgate3\n[installedFiles]\n1\\modid=12\n1\\fileid=345\nsize=1\n")
        self.make("ModIo B", UB, publish_handle=777, meta="[General]\nurl=https://mod.io/g/baldursgate3/m/b\n")
        self.make("SE", meta="[General]\nurl=https://github.com/Norbyte/bg3se\n")
        # a PublishHandle alone doesn't make a mod.io mod (nearly every pak has one)
        self.make("C needs A", UC, deps=[("Nexus A", UA)], publish_handle=5)
        self.make("Off", UD, active=False)
        # C needs A: the load order puts A first whatever MO2's order
        self.organizer.mod_order = ["C needs A", "Nexus A", "ModIo B", "SE", "Off"]

    def export(self) -> dict:
        path = self.tmp / "shared.json"
        ui = FakeUI(path)
        data = lists_view.ListsFlow(self.game, self.organizer, ui).export_profile()
        self.assertEqual(ui.default, "Default - BG3 profile.json")
        self.assertEqual(json.loads(path.read_text(encoding="utf-8")), data)
        return data

    def test_export(self):
        self.profile_instance()
        data = self.export()
        self.assertEqual((data["format"], data["format_version"], data["game"]), ("mo2r-bg3-profile", 1, "baldursgate3"))
        self.assertEqual([m["name"] for m in data["mods"]], ["C needs A", "Nexus A", "ModIo B", "SE"])
        sources = {m["name"]: m["source"] for m in data["mods"]}
        self.assertEqual(sources["Nexus A"], {"type": "nexus", "mod_id": 12, "file_id": 345, "url": "https://www.nexusmods.com/baldursgate3/mods/12"})
        self.assertEqual(sources["ModIo B"], {"type": "modio", "mod_id": 777, "url": "https://mod.io/g/baldursgate3/m/b"})
        self.assertEqual(sources["SE"], {"type": "manual", "url": "https://github.com/Norbyte/bg3se"})
        self.assertEqual(sources["C needs A"], {"type": "manual"})
        self.assertEqual([m["uuid"] for m in data["load_order"]], [UA, UC, UB])
        modules = {m["name"]: m["modules"] for m in data["mods"]}
        self.assertEqual(modules["SE"], [])
        self.assertEqual(modules["Nexus A"][0]["version"], "1.0.0.0")

    def test_read_profile_checks(self):
        path = self.tmp / "p.json"
        good = {"format": "mo2r-bg3-profile", "format_version": 1, "game": "baldursgate3", "mods": [{"name": "A"}, {"x": 1}, "y"]}
        path.write_text(json.dumps(good))
        data = shared_profile.read_profile(path)
        self.assertEqual([m["name"] for m in data["mods"]], ["A"])
        self.assertEqual(data["load_order"], [])
        for bad in [dict(good, format="x"), dict(good, format_version=2), dict(good, game="skyrim"), dict(good, mods=3), [1]]:
            path.write_text(json.dumps(bad))
            with self.assertRaises(shared_profile.ProfileError):
                shared_profile.read_profile(path)
        path.write_text("{")
        with self.assertRaises(shared_profile.ProfileError):
            shared_profile.read_profile(path)

    def other_instance_profile(self) -> Path:
        """A profile with: A (installed here under another name, by UUID),
        a Nexus mod to download, a mod.io mod to download, a mod.io mod
        mod.io refuses, and a manual one."""
        profile = {
            "format": "mo2r-bg3-profile", "format_version": 1, "game": "baldursgate3", "name": "Friend",
            "mods": [
                {"name": "N", "modules": [{"uuid": UC}], "source": {"type": "nexus", "mod_id": 50, "file_id": 60}},
                {"name": "A elsewhere", "modules": [{"uuid": UA}], "source": {"type": "nexus", "mod_id": 12, "file_id": 1}},
                {"name": "M", "modules": [{"uuid": UB}], "source": {"type": "modio", "mod_id": 77}},
                {"name": "Locked", "modules": [], "source": {"type": "modio", "mod_id": 88}},
                {"name": "Hand", "modules": [], "source": {"type": "manual", "url": "https://example.org/hand"}},
                {"name": "Nexus no file", "modules": [], "source": {"type": "nexus", "mod_id": 5}},
            ],
            "load_order": [],
        }
        path = self.tmp / "friend.json"
        path.write_text(json.dumps(profile))
        return path

    def test_import_downloads_installs_and_orders(self):
        self.make("Mine", UD)
        self.make("A", UA, active=False)
        path = self.other_instance_profile()
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "secret-key"
        payload = zip_with_pak(self.tmp, "M", UB)
        fetch = modio_fetch({
            "/games": {"data": [{"id": 6715}]},
            "/games/6715/mods/77": {"id": 77, "name": "M", "profile_url": "https://mod.io/g/baldursgate3/m/m",
                                   "modfile": {"id": 5, "filename": "m.zip", "download": {"binary_url": "https://cdn/m.zip"}}},
            "/games/6715/mods/88": 403,
        })
        opened = []

        def opener(request, timeout):
            opened.append(request.full_url)
            return Response(payload)

        ui = FakeUI(path, option=True)
        flow = lists_view.ListsFlow(self.game, self.organizer, ui)
        flow.modio_fetch, flow.modio_opener = fetch, opener
        result = flow.import_profile()

        summary, rows, option = ui.reviews[0]
        self.assertIn("Friend", summary)
        self.assertEqual([r[1] for r in rows][:3], ["Will be downloaded from Nexus Mods", "Installed: A", "Will be downloaded from mod.io"])
        self.assertTrue(option)
        # the key never goes to the file server
        self.assertEqual(opened, ["https://cdn/m.zip"])
        self.assertTrue(all("secret-key" not in u for u in opened))
        self.assertEqual(self.organizer.downloadManager().asked, [(50, 60)])
        items = {i.name: i for i in result["items"]}
        self.assertEqual((items["M"].action, items["M"].installed), ("use", "M"))
        self.assertEqual((items["Locked"].action, items["Locked"].note), ("manual", "oauth"))
        self.assertEqual((items["Nexus no file"].action, items["Nexus no file"].note), ("manual", "no file id"))
        self.assertEqual(items["Hand"].page(), "https://example.org/hand")
        self.assertEqual(items["N"].action, "nexus")
        self.assertEqual(result["started"], 1)
        # A and M in the profile's order and active; Mine (not in it) off
        self.assertLess(self.organizer.mod_order.index("A"), self.organizer.mod_order.index("M"))
        self.assertTrue({"A", "M"} <= self.organizer.active)
        self.assertNotIn("Mine", self.organizer.active)
        self.assertEqual(len(ui.results), 1)

        # MO2 finishes the Nexus download: installed, ordered, summary
        manager = self.organizer.downloadManager()
        archive = Path(self.organizer.downloadsPath()) / "N-50-1.zip"
        archive.write_bytes(zip_with_pak(self.tmp, "N", UC))
        other = Path(self.organizer.downloadsPath()) / "other.zip"
        other.write_bytes(b"x")
        lists_view.download_finished(self.game, self.organizer, manager, manager.add_archive(other, 1, 2))
        self.assertIsNotNone(self.game.pending_shared_import)
        lists_view.download_finished(self.game, self.organizer, manager, manager.add_archive(archive, 50, 60))
        self.assertIsNone(self.game.pending_shared_import)
        order = self.organizer.mod_order
        self.assertLess(order.index("N"), order.index("A"))
        self.assertLess(order.index("A"), order.index("M"))
        self.assertIn("N", self.organizer.active)
        self.assertEqual(len(ui.results), 2)

    def test_import_without_key_or_downloads(self):
        self.make("A", UA)
        path = self.other_instance_profile()
        ui = FakeUI(path)
        flow = lists_view.ListsFlow(self.game, self.organizer, ui)
        flow.modio_fetch = lambda url: self.fail("mod.io asked without a key")
        self.organizer.downloadManager = lambda: None
        result = flow.import_profile()
        items = {i.name: i for i in result["items"]}
        self.assertEqual((items["M"].action, items["M"].note), ("manual", "no mod.io key"))
        self.assertEqual((items["N"].action, items["N"].note), ("manual", "download failed"))
        self.assertEqual(result["started"], 0)
        self.assertIsNone(ui.reviews[0][2])
        # each mod left to the user has somewhere to look
        self.assertTrue(all(row[2] for row in ui.results[0][1] if row[3]))

    def test_failed_download_and_unreachable_modio(self):
        items = [
            shared_profile.ImportItem("X", {"type": "modio", "mod_id": 1}, action="modio"),
            shared_profile.ImportItem("Y", {"type": "modio", "mod_id": 2}, action="modio"),
        ]

        def down(url):
            raise OSError("offline")

        got = shared_profile.download_modio(items, "k", self.tmp, fetch=down)
        self.assertEqual(got, [])
        self.assertEqual([(i.action, i.note) for i in items], [("manual", "failed"), ("manual", "failed")])
        pending = shared_profile.PendingImport([shared_profile.ImportItem("N", {"type": "nexus", "mod_id": 3, "file_id": 4}, action="nexus")])
        self.assertIsNone(pending.item_for(9, 9))
        item = pending.item_for(3, 4)
        pending.failed(item)
        self.assertTrue(pending.done())
        self.assertEqual(item.note, "download failed")

    def test_download_file_refused(self):
        def opener(request, timeout):
            raise urllib.error.HTTPError(request.full_url, 401, "no", None, None)

        with self.assertRaises(shared_profile.NeedsOAuth):
            shared_profile.download_file("https://x/y", self.tmp / "y.zip", opener=opener)
        self.assertFalse((self.tmp / "y.zip.part").exists())

    def test_round_trip(self):
        """An exported profile imported into the same instance uses every
        mod and changes nothing."""
        self.profile_instance()
        data = self.export()
        before = list(self.organizer.mod_order)
        path = self.tmp / "shared.json"
        ui = FakeUI(path)
        result = lists_view.ListsFlow(self.game, self.organizer, ui).import_profile()
        self.assertTrue(all(i.action == "use" for i in result["items"]), [(i.name, i.action) for i in result["items"]])
        self.assertEqual(self.organizer.mod_order, before)
        self.assertEqual(result["moved"], 0)
        self.assertEqual(len(data["mods"]), len(result["items"]))


class ToolEntriesTest(PluginBase):
    def test_new_tools_are_listed(self):
        names = {p.sub_name for p in createPlugins() if isinstance(p, tools.BG3ToolPlugin)}
        self.assertTrue(
            {"Import BG3 Mod Manager Load Order", "Export Shared Profile", "Import Shared Profile"} <= names
        )

    def test_tool_runs_its_step(self):
        ran = []

        class Flow:
            def __init__(self, game, organizer, ui):
                pass

            def import_bg3mm(self):
                ran.append("bg3mm")

        original = lists_view.ListsFlow
        lists_view.ListsFlow = Flow
        try:
            tool = tools.BG3ToolImportBG3MMOrder()
            tool.init(self.organizer)
            tool.display()
        finally:
            lists_view.ListsFlow = original
        self.assertEqual(ran, ["bg3mm"])


class ListDialogTest(PluginBase):
    def test_builds_without_showing(self):
        rows = [("A", "Installed: A", [], False), ("B", "Not installed", [("Nexus Mods", "https://x/?q=a&b")], True)]
        dialog = lists_view.ListDialog(None, "t", "summary", rows, "turn off", "Apply")
        self.assertFalse(dialog.isVisible())
        self.assertFalse(dialog.option_checked())
        closing = lists_view.ListDialog(None, "t", "summary", rows, None, None)
        self.assertFalse(closing.option_checked())
        dialog.deleteLater()
        closing.deleteLater()
