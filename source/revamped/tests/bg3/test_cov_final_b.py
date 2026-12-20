"""What the first coverage rounds left of the load order lists, the shared
profiles, mod.io and the windows that show them: odd files, answers mod.io
can't give, downloads that stop, mods MO2 won't install and the dialogs'
buttons."""

from __future__ import annotations

import http.client
import io
import json
import threading
import time
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QApplication, QFileDialog, QMessageBox

from basic_games.games.baldursgate3 import conflicts, lists, loadorder, modio, modio_mods, shared_profile
from basic_games.games.baldursgate3.plugins import lists_view, order_view
from paktools import write_pak
from test_lists import FakeUI, Instance, Response, modio_fetch, write_meta
from test_plugin import FakeProgress, PluginBase

UA, UB, UC, UD = (f"40000000-0000-0000-0000-00000000000{i}" for i in (1, 2, 3, 4))


class ListsGaps(Instance):
    def write(self, name: str, text: str) -> Path:
        path = self.tmp / name
        path.write_text(text, encoding="utf-8")
        return path

    def test_odd_entries_in_a_json_order(self):
        text = json.dumps(
            {
                "Order": [
                    "not an entry",
                    {"UUID": UA, "Name": "A", "Version": "oops"},
                    {"UUID": UB, "Name": "B", "Version": {"VersionInt": "36028797018963968"}},
                ]
            }
        )
        entries = lists.read_order_file(self.write("order.json", text))
        self.assertEqual([(e.name, e.version64) for e in entries], [("A", 0), ("B", 36028797018963968)])

    def test_odd_tsv_orders(self):
        self.assertEqual(lists.parse_tsv("\n  \n"), [])
        text = "Index\tName\tFileName\n0\tNo file\t\n1\tMod B\tModB.pak\n"
        self.assertEqual([e.pak for e in lists.parse_tsv(text)], ["ModB.pak"])

    def test_a_nexus_mod_isnt_from_modio_whatever_its_page(self):
        self.assertTrue(lists.InstalledMod("A", url="https://mod.io/g/baldursgate3/m/a").is_modio())
        self.assertFalse(lists.InstalledMod("A", nexus_id=5, url="https://mod.io/g/baldursgate3/m/a").is_modio())
        self.assertFalse(lists.InstalledMod("A", nexus_id=5, comments="mod.io, by X").is_modio())

    def test_a_mod_id_that_isnt_a_number_is_none(self):
        root = self.make("A", UA)
        write_meta(root, "[General]\nmodid=twelve\n[installedFiles]\n1\\modid=twelve\n1\\fileid=3\nsize=1\n")
        found = lists.read_meta_ini(root)
        self.assertEqual((found["modid"], found["fileid"]), (0, 3))

    def test_no_downloads_folder_when_mo2_wont_say(self):
        self.make("A", UA)

        def refuse():
            raise RuntimeError("not ready")

        self.organizer.downloadsPath = refuse
        mods, downloads = lists.instance_mods(self.organizer)
        self.assertIsNone(downloads)
        self.assertEqual([m[0] for m in mods], ["A"])

    def test_later_parts_of_a_split_package_arent_read_as_mods(self):
        root = self.make("A", UA)
        (root / "A_1.pak").write_bytes((root / "A.pak").read_bytes())
        found = lists.read_installed([("A", root, True)], None, self.game.launch().cache)
        self.assertEqual(found[0].paks, ["A.pak"])

    def test_a_pak_that_cant_be_read_is_known_by_what_an_earlier_start_read(self):
        root = self.make("A", UA)
        pak = root / "A.pak"

        class Cache:
            def __init__(self, stale):
                self._stale, self.saved = stale, 0

            def info(self, pak, divine):
                raise RuntimeError("damaged")

            def stale(self, pak):
                return self._stale

            def save(self):
                self.saved += 1
                raise OSError("disk full")

        old = {"module": {"uuid": UA, "name": "A"}}
        found = lists.read_installed([("A", root, True)], None, Cache(old))
        self.assertEqual([m["uuid"] for m in found[0].modules], [UA])
        # nothing known from before: the mod is listed without modules
        warned = []
        with mock.patch.object(lists, "log_debug", warned.append), \
                mock.patch.object(lists, "log_warning", warned.append):
            found = lists.read_installed([("A", root, True)], None, Cache(None))
        self.assertEqual(found[0].modules, [])
        self.assertEqual(found[0].paks, [pak.name])
        self.assertIn("A: A.pak couldn't be read (damaged)", warned)
        # a cache that can't be saved isn't the end of the list
        self.assertIn("couldn't save the pak cache: disk full", warned)

    def test_a_link_search_without_a_nexus_page_finds_nothing(self):
        self.assertEqual(lists.nexus_id_in(["https://example.org/x", "https://mod.io/g/baldursgate3/m/x"]), 0)

    def test_mods_turned_off_are_never_the_wanted_ones(self):
        self.make("A", UA, active=False)
        self.make("B", UB)
        result = lists.apply_order(self.organizer.modList(), ["A"], True, ["A", "B"])
        # A is wanted: it is turned on and the turn-off list can't undo it
        self.assertEqual(result, {"moved": 0, "activated": 1, "turned_off": 1})
        self.assertIn("A", self.organizer.active)
        self.assertNotIn("B", self.organizer.active)


class ModioGaps(unittest.TestCase):
    def test_asking_mod_io_for_real_sends_the_key_and_reads_json(self):
        sent = []

        class Answer(io.BytesIO):
            def __enter__(self):
                return self

            def __exit__(self, *exc):
                return False

        def urlopen(request, timeout):
            sent.append((request.full_url, request.get_header("Accept"), request.get_header("User-agent"), timeout))
            return Answer(json.dumps({"data": [{"id": 5}]}).encode("utf-8"))

        with mock.patch("urllib.request.urlopen", urlopen):
            answer = modio.ModIo("KEY")._call("/games")
        self.assertEqual(answer, {"data": [{"id": 5}]})
        self.assertEqual(len(sent), 1)
        url, accept, agent, timeout = sent[0]
        self.assertTrue(url.endswith("/games?api_key=KEY"))
        self.assertEqual((accept, agent, timeout), ("application/json", "MO2-Revamped", modio.TIMEOUT))

    def test_odd_answers_are_mod_io_not_being_reached(self):
        def cut(url):
            raise http.client.IncompleteRead(b"{")

        for fetch in (cut, lambda url: [], lambda url: None, lambda url: "Sign in"):
            with self.subTest(fetch=fetch), self.assertRaises(modio.ModIoError) as caught:
                modio.ModIo("SECRET", fetch).mod(1)
            self.assertIn("couldn't be reached", str(caught.exception))
            self.assertNotIn("SECRET", str(caught.exception))
        # the mods are still made, without mod.io's data
        self.assertEqual(modio.lookup("KEY", [(1, "A")], cut), {})

    def test_a_mod_without_a_name_isnt_searched(self):
        client = modio.ModIo("KEY", lambda url: self.fail("asked"))
        self.assertIsNone(client.mod_named("   "))

    def test_a_game_without_category_groups_gives_a_mod_its_first_tag(self):
        def fetch(url):
            if "/tags" in url:
                return {"data": [{"name": "Platform", "tags": ["Windows"]}]}
            return {"id": 3, "name": "Plain", "tags": [{"name": "Hair"}, {"name": "Extra"}]}

        self.assertEqual(modio.ModIo("KEY", fetch).mod(3)["category"], "Hair")

    def test_mod_ios_own_reason_is_in_the_message_but_the_key_isnt(self):
        body = json.dumps({"error": {"error_ref": 11000, "message": "The api_key supplied is invalid."}})

        def fetch(url):
            raise urllib.error.HTTPError(url, 401, "no", None, io.BytesIO(body.encode("utf-8")))

        with self.assertRaises(modio.ModIoError) as caught:
            modio.ModIo("SECRET", fetch).mod(1)
        self.assertEqual(caught.exception.code, 401)
        self.assertIn("(error 11000: The api_key supplied is invalid.)", str(caught.exception))
        self.assertNotIn("SECRET", str(caught.exception))

    def test_an_answer_that_cant_be_read_skips_that_mod_only(self):
        def fetch(url):
            path = url.split("/v1", 1)[1].split("?", 1)[0]
            if path.endswith("/tags"):
                return {"data": []}
            if path.endswith("/mods/1"):
                return {"id": "not a number"}
            if path.endswith("/mods/2"):
                return {"id": 2, "name": "Two"}
            raise urllib.error.HTTPError(url, 404, "no", None, None)

        warned = []
        with mock.patch.object(modio, "log_warning", warned.append):
            found = modio.lookup("KEY", [(1, "One"), (2, "Two")], fetch)
        self.assertEqual(list(found), [1])
        self.assertEqual(found[1]["name"], "Two")
        self.assertEqual(warned, ["mod.io's answer for One couldn't be read: ValueError"])


class LiveMod:
    def __init__(self, name, comments="", flags=(), broken=False):
        self._name, self._comments, self.flags, self.broken = name, comments, set(flags), broken
        self.categories, self.url_set, self.newest = [], [], []

    def name(self):
        return self._name

    def isSeparator(self):
        return "separator" in self.flags

    def isForeign(self):
        return "foreign" in self.flags

    def isOverwrite(self):
        return "overwrite" in self.flags

    def absolutePath(self):
        return "C:/mods/" + self._name

    def comments(self):
        if self.broken:
            raise RuntimeError("old mobase")
        return self._comments

    def url(self):
        return ""

    def notes(self):
        return ""

    def nexusId(self):
        return 0

    def version(self):
        raise RuntimeError("no version")

    def setUrl(self, url):
        self.url_set.append(url)

    def addCategory(self, name):
        if self.broken:
            raise RuntimeError("no such category")
        self.categories.append(name)

    def setNewestVersion(self, version):
        if self.broken:
            raise RuntimeError("refused")
        self.newest.append(version.canonicalString())


class LiveOrganizer:
    def __init__(self, *mods, missing=()):
        self.mods = {m.name(): m for m in mods}
        self.missing = set(missing)
        self.refreshed = 0

    def modList(self):
        return self

    def allModsByProfilePriority(self):
        return list(self.mods) + sorted(self.missing)

    def getMod(self, name):
        return None if name in self.missing else self.mods.get(name)

    def refresh(self):
        self.refreshed += 1


class ModioModsGaps(Instance):
    def setUp(self):
        super().setUp()
        self.warned = []
        patcher = mock.patch.object(modio_mods, "log_warning", self.warned.append)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_only_real_mods_are_listed_and_a_broken_getter_is_empty(self):
        organizer = LiveOrganizer(
            LiveMod("Sep", flags=["separator"]),
            LiveMod("Foreign", flags=["foreign"]),
            LiveMod("Over", flags=["overwrite"]),
            LiveMod("Real", comments="mod.io", broken=True),
            missing=["Gone"],
        )
        rows = modio_mods.mod_rows(organizer)
        self.assertEqual([r["name"] for r in rows], ["Real"])
        self.assertEqual(rows[0]["comments"], "")

    def test_an_answer_that_cant_be_read_leaves_that_mod_unanswered(self):
        def fetch(url):
            path, _, query = url.split("/v1", 1)[1].partition("?")
            if path.endswith("/tags"):
                return {"data": []}
            if "Weird" in query:
                return {"data": [{"name": "Weird", "id": "x"}]}
            return {"data": []}

        wanted = [{"ask": "Weird", "name": "W"}, {"ask": "Other", "name": "O"}]
        answers = modio_mods.ask_modio("KEY", wanted, fetch)
        self.assertEqual([(row["name"], info) for row, info in answers], [("W", None), ("O", None)])
        self.assertEqual(self.warned[0], "mod.io's answer for Weird couldn't be read: ValueError")

    def test_notes_need_the_mods_meta_ini(self):
        self.assertFalse(modio_mods.write_notes(self.tmp / "no-such-mod", "notes"))
        folder = self.tmp / "mod"
        folder.mkdir()
        write_meta(folder, "[General]\n")
        self.assertTrue(modio_mods.write_notes(folder, "What it does"))
        self.assertIn("What it does", (folder / "meta.ini").read_text(encoding="utf-8"))

    def test_notes_that_cant_be_written_dont_stop_the_rest(self):
        mod = LiveMod("A")
        organizer = LiveOrganizer(mod)
        row = {"name": "A", "path": self.tmp / "A", "notes": ""}
        info = {"summary": "What A does", "url": "https://mod.io/g/baldursgate3/m/a", "category": "Gameplay"}
        with mock.patch.object(modio_mods, "write_notes", side_effect=OSError("read only")):
            result = modio_mods.apply_info(organizer, [(row, info)])
        self.assertEqual(result, {"done": ["A"], "missing": []})
        self.assertEqual((mod.url_set, mod.categories), (["https://mod.io/g/baldursgate3/m/a"], ["Gameplay"]))
        self.assertEqual(organizer.refreshed, 0)
        self.assertEqual(self.warned, ["couldn't write the notes of A: read only"])

    def test_a_mod_that_went_or_refuses_is_reported_missing(self):
        organizer = LiveOrganizer(LiveMod("Refuses", broken=True), missing=["Gone"])
        info = {"url": "https://mod.io/g/baldursgate3/m/x", "category": "Gameplay"}
        answers = [({"name": "Gone", "notes": "x", "path": self.tmp}, info), ({"name": "Refuses", "notes": "x", "path": self.tmp}, info)]
        result = modio_mods.apply_info(organizer, answers)
        self.assertEqual(result, {"done": [], "missing": ["Gone", "Refuses"]})
        self.assertIn("couldn't complete Refuses with mod.io's info: no such category", self.warned)

    def test_a_mod_without_a_version_has_none_to_compare(self):
        rows = modio_mods.update_rows(
            LiveOrganizerWithPage(LiveMod("A"))
        )
        self.assertEqual(rows, [{"name": "A", "slug": "a", "version": ""}])

    def test_no_rows_ask_nothing(self):
        self.assertEqual(modio_mods.ask_updates("KEY", [], lambda url: self.fail("asked")), [])

    def test_marking_updates_in_the_odd_cases(self):
        good, refusing = LiveMod("Good"), LiveMod("Refuses", broken=True)
        organizer = LiveOrganizer(good, refusing, missing=["Gone"])
        newer = [({"name": n}, {"version": "2.0"}) for n in ("Gone", "Good", "Refuses")]
        # a mod MO2 no longer has is skipped; one that refuses the arrow is still listed
        self.assertEqual(modio_mods.mark_updates(organizer, newer), ["Good", "Refuses"])
        self.assertEqual(good.newest, ["2.0.0.0"])
        self.assertIn("couldn't mark Refuses as having an update: refused", self.warned)

    def test_the_removal_watch_survives_a_mod_list_that_fails(self):
        class Broken:
            def modList(self):
                raise RuntimeError("not ready")

        watch = modio_mods.RemovalWatch(self.game, Broken())
        watch.remember()
        self.assertEqual(watch.names, set())
        self.assertEqual(self.warned, ["couldn't list the mods from mod.io: not ready"])
        watch.add(["From Game"])
        self.assertEqual(watch.names, {"From Game"})

    def test_a_notice_that_cant_be_shown_is_only_logged(self):
        def notify(game, names):
            raise RuntimeError("no window")

        watch = modio_mods.RemovalWatch(self.game, self.organizer, notify=notify, schedule=lambda ms, f: None)
        watch.pending = ["A"]
        watch.flush()
        self.assertEqual(self.warned, ["couldn't show the notice about mod.io subscriptions: no window"])


class LiveOrganizerWithPage(LiveOrganizer):
    def __init__(self, *mods):
        super().__init__(*mods)
        for mod in mods:
            mod.url = lambda: "https://mod.io/g/baldursgate3/m/a"


class UpdatesInTheBackground(Instance):
    """check_updates_in_background: mod.io is asked in a thread and what it
    said is put on MO2's mods from the interface's thread."""

    def setUp(self):
        super().setUp()
        self.logged = []
        for name in ("log_info", "log_warning"):
            patcher = mock.patch.object(modio_mods, name, self.logged.append)
            patcher.start()
            self.addCleanup(patcher.stop)

    def run_check(self, fetch, mod=None):
        mod = mod or LiveMod("A")
        mod.url = lambda: "https://mod.io/g/baldursgate3/m/a"
        mod.version = lambda: __import__("mobase").VersionInfo("1.0")
        organizer = LiveOrganizer(mod)
        scheduled = []
        go = threading.Event()

        def held(url):
            go.wait(10)
            return fetch(url)

        with mock.patch("PyQt6.QtCore.QTimer.singleShot", lambda ms, fn: scheduled.append(fn)):
            modio_mods.check_updates_in_background(self.game, organizer, "KEY", held)
            self.assertEqual(len(scheduled), 1)
            # mod.io hasn't answered yet: the check looks again later, and logs nothing
            scheduled.pop()()
            self.assertEqual(len(scheduled), 1)
            self.assertEqual(self.logged, [])
            go.set()
            for _ in range(500):
                fn = scheduled.pop()
                fn()
                if not scheduled:
                    break
                time.sleep(0.01)
        return mod

    def test_nothing_asked_without_a_key_or_a_page(self):
        organizer = LiveOrganizer(LiveMod("A"))
        modio_mods.check_updates_in_background(self.game, organizer, "KEY", lambda url: self.fail("asked"))
        organizer = LiveOrganizerWithPage(LiveMod("A"))
        modio_mods.check_updates_in_background(self.game, organizer, "  ", lambda url: self.fail("asked"))
        self.assertEqual(self.logged, [])

    def test_a_newer_version_gets_the_arrow(self):
        def fetch(url):
            if "/tags" in url:
                return {"data": []}
            return {"data": [{"id": 1, "name": "A", "name_id": "a", "modfile": {"version": "2.0"}}]}

        mod = self.run_check(fetch)
        self.assertEqual(mod.newest, ["2.0.0.0"])
        self.assertEqual(self.logged, ["mod.io updates: 1 mods checked, newer on mod.io: A"])

    def test_offline_is_only_a_note_for_the_next_start(self):
        def fetch(url):
            raise OSError("no network")

        mod = self.run_check(fetch)
        self.assertEqual(mod.newest, [])
        self.assertEqual(len(self.logged), 1)
        self.assertTrue(self.logged[0].startswith("mod.io updates not checked (offline?): "))

    def test_a_refusal_is_logged_as_a_warning(self):
        def fetch(url):
            raise urllib.error.HTTPError(url, 401, "no", None, None)

        self.run_check(fetch)
        self.assertEqual(len(self.logged), 1)
        self.assertTrue(self.logged[0].startswith("mod.io updates: mod.io answered 401"))

    def test_a_bug_in_the_answer_is_logged_with_its_kind(self):
        def fetch(url):
            if "/tags" in url:
                return {"data": []}
            return {"data": [{"id": 1, "name": "A", "name_id": "a", "modfile": 5}]}

        self.run_check(fetch)
        self.assertEqual(self.logged, ["mod.io updates: AttributeError: 'int' object has no attribute 'get'"])


class SharedProfileGaps(Instance):
    def test_a_mod_with_a_version_exports_it(self):
        self.make("Versioned", UA, meta="[General]\nversion=2.5\n")
        path = self.tmp / "shared.json"
        data = lists_view.ListsFlow(self.game, self.organizer, FakeUI(path)).export_profile()
        self.assertEqual(data["mods"][0]["version"], "2.5")

    def test_a_format_version_that_isnt_a_number_isnt_supported(self):
        path = self.tmp / "p.json"
        path.write_text(json.dumps({"format": "mo2r-bg3-profile", "format_version": "two", "game": "baldursgate3", "mods": []}))
        with self.assertRaises(shared_profile.ProfileError) as caught:
            shared_profile.read_profile(path)
        self.assertIn("format version two is not supported", str(caught.exception))

    def test_ids_that_arent_numbers_are_none(self):
        item = shared_profile.ImportItem("X", {"type": "nexus", "mod_id": "abc", "file_id": None})
        self.assertEqual((item.nexus_id, item.file_id), (0, 0))
        self.assertEqual(item.page(), "")

    def test_a_mod_is_found_by_its_nexus_or_modio_id_when_its_modules_arent_known(self):
        installed = [
            lists.InstalledMod("From Nexus", True, nexus_id=12),
            lists.InstalledMod("From mod.io", True, modules=[{"uuid": UA, "name": "Other", "publish_handle": 777}]),
        ]
        data = {
            "mods": [
                {"name": "Renamed", "source": {"type": "nexus", "mod_id": 12, "file_id": 1}},
                {"name": "Renamed too", "source": {"type": "modio", "mod_id": 777}},
            ]
        }
        items = shared_profile.plan_import(data, installed)
        self.assertEqual([(i.installed, i.action) for i in items], [("From Nexus", "use"), ("From mod.io", "use")])

    def test_what_a_mod_io_search_cant_answer(self):
        class Client:
            def __init__(self, answers):
                self.answers = answers

            def game_id(self):
                return 6715

            def _call(self, path, **params):
                answer = self.answers["search" if params else "id"]
                if isinstance(answer, Exception):
                    raise answer
                return answer

        error = modio.ModIoError
        # the key is refused at the search: the user's to sign in
        with self.assertRaises(shared_profile.NeedsOAuth):
            shared_profile.modio_file(Client({"search": error("no", 403)}), 5, "Name")
        # another error at the search, or at the id, isn't hidden
        with self.assertRaises(modio.ModIoError):
            shared_profile.modio_file(Client({"search": error("down", 500)}), 5, "Name")
        with self.assertRaises(modio.ModIoError) as caught:
            shared_profile.modio_file(Client({"search": {"data": []}, "id": error("down", 500)}), 5, "Name")
        self.assertEqual(caught.exception.code, 500)
        # nothing found by name or id
        with self.assertRaises(modio.ModIoError) as caught:
            shared_profile.modio_file(Client({"search": {"data": []}, "id": error("no", 404)}), 5, "Name")
        self.assertIn("mod.io doesn't know Name", str(caught.exception))
        self.assertEqual(caught.exception.code, 404)
        # a mod without a file to download
        with self.assertRaises(shared_profile.NeedsOAuth):
            shared_profile.modio_file(Client({"id": {"id": 5, "modfile": {"id": 1}}}), 5)

    def test_downloads_that_stop_or_fail(self):
        dest = self.tmp / "m.zip"

        def opener(request, timeout):
            return Response(b"x" * 10)

        with self.assertRaises(InterruptedError):
            shared_profile.download_file("https://x/y", dest, canceled=lambda: True, opener=opener)
        self.assertFalse(dest.exists())
        self.assertFalse((self.tmp / "m.zip.part").exists())

        def server_error(request, timeout):
            raise urllib.error.HTTPError(request.full_url, 500, "no", None, None)

        with self.assertRaises(OSError) as caught:
            shared_profile.download_file("https://x/y", dest, opener=server_error)
        self.assertEqual(str(caught.exception), "the download server answered 500")

        def unreachable(request, timeout):
            raise urllib.error.URLError(ConnectionRefusedError())

        with self.assertRaises(OSError) as caught:
            shared_profile.download_file("https://x/y", dest, opener=unreachable)
        self.assertEqual(str(caught.exception), "the download server couldn't be reached: ConnectionRefusedError")

    def test_a_download_cut_short_is_not_kept(self):
        dest = self.tmp / "m.zip"

        def opener(length):
            def open_(request, timeout):
                response = Response(b"x" * 10)
                response.headers = {"Content-Length": length} if length else {}
                return response

            return open_

        with self.assertRaises(OSError) as caught:
            shared_profile.download_file("https://x/y", dest, opener=opener("20"))
        self.assertEqual(str(caught.exception), "the download stopped at 10 of 20 bytes")

        def broken(request, timeout):
            raise http.client.IncompleteRead(b"x")

        with self.assertRaises(OSError) as caught:
            shared_profile.download_file("https://x/y", dest, opener=broken)
        self.assertEqual(str(caught.exception), "the download failed: IncompleteRead")
        self.assertEqual(list(self.tmp.glob("m.zip*")), [])
        for length in ("10", None):  # whole, or of a size the server doesn't say
            shared_profile.download_file("https://x/y", dest, opener=opener(length))
            self.assertEqual(dest.read_bytes(), b"x" * 10)
            dest.unlink()

    def modio_item(self, name="M", mod_id=77):
        return shared_profile.ImportItem(name, {"type": "modio", "mod_id": mod_id}, action="modio")

    def fetch_for_m(self):
        return modio_fetch(
            {
                "/games": {"data": [{"id": 6715}]},
                "/games/6715/mods": {"data": [{"id": 77, "name": "M", "modfile": {"id": 5, "filename": "m.zip", "download": {"binary_url": "https://cdn/m.zip"}}}]},
            }
        )

    def test_downloading_when_the_user_cancels(self):
        item = self.modio_item()
        got = shared_profile.download_modio([item], "KEY", self.tmp, fetch=self.fetch_for_m(), canceled=lambda: True)
        self.assertEqual(got, [])
        self.assertEqual((item.action, item.note), ("manual", "canceled"))
        # canceled in the middle of the file
        item = self.modio_item()
        answers = iter([False, True])
        got = shared_profile.download_modio(
            [item], "KEY", self.tmp, fetch=self.fetch_for_m(),
            opener=lambda request, timeout: Response(b"x" * 10), canceled=lambda: next(answers, True),
        )
        self.assertEqual(got, [])
        self.assertEqual((item.action, item.note), ("manual", "canceled"))
        self.assertFalse((self.tmp / "m.zip").exists())

    def test_a_file_that_is_already_there_isnt_overwritten(self):
        (self.tmp / "m.zip").write_bytes(b"theirs")
        item = self.modio_item()
        got = shared_profile.download_modio(
            [item], "KEY", self.tmp, fetch=self.fetch_for_m(), opener=lambda request, timeout: Response(b"new")
        )
        self.assertEqual([(i, a.name) for i, a in got], [(item, "m-5.zip")])
        self.assertEqual((self.tmp / "m.zip").read_bytes(), b"theirs")
        self.assertEqual((self.tmp / "m-5.zip").read_bytes(), b"new")

    def test_a_mod_that_wasnt_installed_is_left_to_the_user(self):
        item = shared_profile.ImportItem("N", {"type": "nexus", "mod_id": 3, "file_id": 4}, action="nexus")
        pending = shared_profile.PendingImport([item])
        pending.installed(item, None)
        self.assertEqual((item.action, item.note), ("manual", "not installed"))
        self.assertTrue(pending.done())
        self.assertEqual(pending.installed_now, [])

    def test_a_download_without_its_meta_has_no_ids(self):
        archive = self.tmp / "loose.zip"
        archive.write_bytes(b"x")
        self.assertEqual(shared_profile.download_ids(archive), (0, 0))


def fresh_flow(case, ui=None):
    return lists_view.ListsFlow(case.game, case.organizer, ui or FakeUI())


class ListsFlowGaps(Instance):
    def setUp(self):
        super().setUp()
        self.warned = []
        patcher = mock.patch.object(lists_view, "log_warning", self.warned.append)
        patcher.start()
        self.addCleanup(patcher.stop)

    # the worker under a progress window

    def test_the_work_that_fails_raises_in_the_flow(self):
        def work(progress, canceled):
            raise RuntimeError("bad pak")

        with self.assertRaisesRegex(RuntimeError, "bad pak"):
            fresh_flow(self)._in_worker("Reading", 1, work)

    def test_cancel_stops_the_work_and_keeps_what_the_caller_asks_to(self):
        self.game.progress_window = lambda *a, **k: FakeProgress(cancel_after=0)

        def work(progress, canceled):
            while not canceled():
                time.sleep(0.005)
            return "what was done"

        self.assertIsNone(fresh_flow(self)._in_worker("Reading", 1, work))
        self.assertEqual(fresh_flow(self)._in_worker("Reading", 1, work, partial=True), "what was done")

    def test_a_problem_list_that_cant_be_refreshed_doesnt_undo_an_order(self):
        self.make("A", UA)

        def refuse():
            raise RuntimeError("no list")

        self.game.invalidate_problems = refuse
        result = fresh_flow(self)._apply(["A"], [])
        self.assertEqual(result["moved"], 0)

    def test_an_order_import_stops_when_the_mods_arent_read(self):
        order = self.tmp / "order.json"
        order.write_text(json.dumps({"Order": [{"UUID": UA, "Name": "A"}]}))
        ui = FakeUI(order)
        flow = fresh_flow(self, ui)
        flow.installed = lambda: None
        self.assertIsNone(flow.import_bg3mm())
        self.assertEqual(ui.reviews, [])

    # exporting

    def test_the_profile_is_named_by_its_folder_when_mo2_wont_say(self):
        def refuse():
            raise RuntimeError("no name")

        self.organizer.profileName = refuse
        ui = FakeUI(None)
        self.assertIsNone(fresh_flow(self, ui).export_profile())
        self.assertEqual(ui.default, "Default - BG3 profile.json")

    def test_export_can_be_canceled_failed_or_unreadable(self):
        self.make("A", UA)
        path = self.tmp / "shared.json"
        # no file chosen: nothing read
        with mock.patch.object(lists, "read_installed", side_effect=AssertionError("read")):
            self.assertIsNone(fresh_flow(self, FakeUI(None)).export_profile())
        # a pak MO2 can't read
        ui = FakeUI(path)
        with mock.patch.object(lists, "read_installed", side_effect=RuntimeError("bad pak")):
            self.assertIsNone(fresh_flow(self, ui).export_profile())
        self.assertEqual(ui.errors, ["bad pak"])
        self.assertTrue(any("couldn't read the mods for the export: bad pak" in w for w in self.warned))
        # the user cancels while it reads: no error
        ui = FakeUI(path)
        with mock.patch.object(lists, "read_installed", side_effect=loadorder.Canceled("canceled")):
            self.assertIsNone(fresh_flow(self, ui).export_profile())
        self.assertEqual(ui.errors, [])
        # the window canceled before the work was done
        flow = fresh_flow(self, FakeUI(path))
        flow._in_worker = lambda *a, **k: None
        self.assertIsNone(flow.export_profile())
        self.assertFalse(path.exists())

    def test_a_file_that_cant_be_written_is_said(self):
        self.make("A", UA)
        ui = FakeUI(self.tmp / "shared.json")
        with mock.patch.object(shared_profile, "write_profile", side_effect=OSError("disk full")):
            self.assertIsNone(fresh_flow(self, ui).export_profile())
        self.assertEqual(len(ui.errors), 1)
        self.assertTrue(ui.errors[0].endswith("couldn't be written: disk full"))

    def test_the_mods_to_get_by_hand_are_listed_up_to_fifteen(self):
        for i in range(17):
            self.make(f"Loose {i:02}")
        ui = FakeUI(self.tmp / "shared.json")
        data = fresh_flow(self, ui).export_profile()
        self.assertEqual(len(data["mods"]), 17)
        text = ui.messages[0]
        self.assertIn("Loose 14", text)
        self.assertNotIn("Loose 15", text)
        self.assertTrue(text.endswith("and 2 more"))

    # importing

    def test_a_profile_import_that_stops_early(self):
        flow = fresh_flow(self, FakeUI(None))
        self.assertIsNone(flow.import_profile())
        bad = self.tmp / "bad.json"
        bad.write_text("{")
        ui = FakeUI(bad)
        self.assertIsNone(fresh_flow(self, ui).import_profile())
        self.assertEqual(len(ui.errors), 1)
        self.assertIn("bad.json couldn't be read as a shared profile", ui.errors[0])
        good = self.tmp / "good.json"
        good.write_text(json.dumps({"format": "mo2r-bg3-profile", "format_version": 1, "game": "baldursgate3", "mods": []}))
        flow = fresh_flow(self, FakeUI(good))
        flow.installed = lambda: None
        self.assertIsNone(flow.import_profile())
        # the user declines the review
        ui = FakeUI(good, accept=False)
        self.assertIsNone(fresh_flow(self, ui).import_profile())
        self.assertEqual(len(ui.reviews), 1)

    def profile_with(self, *mods) -> Path:
        path = self.tmp / "friend.json"
        path.write_text(
            json.dumps(
                {"format": "mo2r-bg3-profile", "format_version": 1, "game": "baldursgate3", "name": "Friend",
                 "mods": list(mods), "load_order": []}
            )
        )
        return path

    def modio_mod(self, name="M", uuid=UB, mod_id=77):
        return {"name": name, "modules": [{"uuid": uuid}], "source": {"type": "modio", "mod_id": mod_id}}

    def modio_flow(self, ui, archive_bytes):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        flow = fresh_flow(self, ui)
        flow.modio_fetch = modio_fetch(
            {
                "/games": {"data": [{"id": 6715}]},
                "/games/6715/mods/77": {"id": 77, "name": "M", "modfile": {"id": 5, "filename": "m.zip", "download": {"binary_url": "https://cdn/m.zip"}}},
            }
        )
        flow.modio_opener = lambda request, timeout: Response(archive_bytes)
        return flow

    def test_a_download_mo2_cant_install_is_left_to_the_user(self):
        ui = FakeUI(self.profile_with(self.modio_mod()))
        flow = self.modio_flow(ui, b"zip bytes")

        def refuse(archive, name):
            raise RuntimeError("not an archive")

        self.organizer.installMod = refuse
        result = flow.import_profile()
        item = result["items"][0]
        self.assertEqual((item.action, item.note), ("manual", "not installed"))
        self.assertIn("couldn't install m.zip: not an archive", self.warned)

    def test_the_download_the_user_cancels_is_left_to_the_user(self):
        ui = FakeUI(self.profile_with(self.modio_mod()))
        flow = self.modio_flow(ui, b"zip bytes")
        real = flow._in_worker
        flow._in_worker = lambda title, *a, **k: None if title == "Downloading from mod.io" else real(title, *a, **k)
        result = flow.import_profile()
        item = result["items"][0]
        self.assertEqual((item.action, item.note), ("manual", "canceled"))

    def test_nexus_downloads_without_a_download_manager(self):
        mod = {"name": "N", "modules": [{"uuid": UC}], "source": {"type": "nexus", "mod_id": 50, "file_id": 60}}
        ui = FakeUI(self.profile_with(mod))

        def refuse():
            raise RuntimeError("no manager")

        self.organizer.downloadManager = refuse
        result = fresh_flow(self, ui).import_profile()
        self.assertEqual(result["started"], 0)
        self.assertEqual((result["items"][0].action, result["items"][0].note), ("manual", "download failed"))
        self.assertIn("no download manager: no manager", self.warned)
        self.assertIsNone(self.game.__dict__.get("pending_shared_import"))

    def test_mods_missing_from_modio_are_listed_up_to_fifteen(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        for i in range(17):
            self.make(f"Game Mod {i:02}", meta="[General]\ncomments=mod.io\n")
        ui = FakeUI()
        flow = fresh_flow(self, ui)
        flow.modio_fetch = lambda url: {"data": []}
        result = flow.complete_modio()
        self.assertEqual(len(result["missing"]), 17)
        text = ui.messages[0]
        self.assertEqual(text.count("• "), 15)
        self.assertTrue(text.endswith("and 2 more"))

    def test_the_update_check_the_user_cancels_changes_nothing(self):
        self.organizer.settings[(self.game.name(), "modio_api_key")] = "key"
        self.make("Paged", UA, meta="[General]\nurl=https://mod.io/g/baldursgate3/m/paged\nversion=1.0\n")
        ui = FakeUI()
        flow = fresh_flow(self, ui)
        flow._in_worker = lambda *a, **k: None
        self.assertIsNone(flow.check_modio_updates())
        self.assertEqual((ui.messages, ui.errors), ([], []))

    def test_a_mod_mo2_cant_install_is_none(self):
        def refuse(archive, name):
            raise RuntimeError("not an archive")

        self.organizer.installMod = refuse
        self.assertIsNone(fresh_flow(self)._install(self.tmp / "x.zip", "X"))
        self.organizer.installMod = lambda archive, name: None
        self.assertIsNone(fresh_flow(self)._install(self.tmp / "x.zip", "X"))


class FinishedDownloads(Instance):
    """MO2's downloads finishing after a shared profile was imported."""

    def setUp(self):
        super().setUp()
        self.manager = self.organizer.downloadManager()
        self.item = shared_profile.ImportItem("N", {"type": "nexus", "mod_id": 50, "file_id": 60}, action="nexus")
        self.ui = FakeUI()
        self.game.pending_shared_import = (shared_profile.PendingImport([self.item]), self.ui)

    def archive(self) -> int:
        path = Path(self.organizer.downloadsPath()) / "N-50.zip"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x")
        return self.manager.add_archive(path, 50, 60)

    def test_the_callbacks_reach_the_import_on_the_interface_thread(self):
        lists_view.connect_downloads(self.game, self.organizer, self.manager)
        self.assertEqual((len(self.manager.complete), len(self.manager.failed)), (1, 1))
        # once per session
        lists_view.connect_downloads(self.game, self.organizer, self.manager)
        self.assertEqual(len(self.manager.complete), 1)
        index = self.archive()
        self.manager.failed[0](index)
        QApplication.processEvents()
        self.assertEqual((self.item.action, self.item.note), ("manual", "download failed"))
        # the last one finished: the summary is shown and nothing is pending
        self.assertEqual(len(self.ui.results), 1)
        self.assertIsNone(self.game.pending_shared_import)

    def test_a_finished_download_is_installed(self):
        lists_view.connect_downloads(self.game, self.organizer, self.manager)
        installed = []
        with mock.patch.object(lists_view.ListsFlow, "_install", lambda flow, archive, name: installed.append(name) or name):
            self.manager.complete[0](self.archive())
            QApplication.processEvents()
        self.assertEqual(installed, ["N"])
        self.assertEqual((self.item.action, self.item.installed), ("use", "N"))

    def test_no_manager_no_hooks(self):
        lists_view.connect_downloads(self.game, self.organizer, None)
        self.assertFalse(getattr(self.game, "_shared_import_hooked", False))

    def test_a_download_nobody_waits_for_is_ignored(self):
        self.game.pending_shared_import = None
        lists_view.download_finished(self.game, self.organizer, self.manager, 0)
        self.assertEqual(self.ui.results, [])

    def test_a_download_whose_path_mo2_wont_give_is_ignored(self):
        lists_view.download_finished(self.game, self.organizer, self.manager, 99)
        self.assertIsNotNone(self.game.pending_shared_import)
        self.assertEqual(self.item.action, "nexus")


class QtUIGaps(unittest.TestCase):
    """The real window's buttons, with Qt's static dialogs answered by the test."""

    def test_file_dialogs_give_a_path_or_nothing(self):
        ui = lists_view.QtUI(None)
        with mock.patch.object(QFileDialog, "getOpenFileName", return_value=("C:/x/order.json", "")):
            self.assertEqual(ui.open_file("Open", "*.json"), Path("C:/x/order.json"))
        with mock.patch.object(QFileDialog, "getOpenFileName", return_value=("", "")):
            self.assertIsNone(ui.open_file("Open", "*.json"))
        asked = []

        def save(parent, title, default, filters):
            asked.append(default)
            return "C:/x/out.json", ""

        with mock.patch.object(QFileDialog, "getSaveFileName", side_effect=save):
            self.assertEqual(ui.save_file("Save", "Default: my <profile>", "*.json"), Path("C:/x/out.json"))
        # the suggested name has no character Windows refuses
        self.assertEqual(asked, ["Default my profile"])
        with mock.patch.object(QFileDialog, "getSaveFileName", return_value=("", "")):
            self.assertIsNone(ui.save_file("Save", "x", "*.json"))

    def test_messages_and_errors_use_the_right_boxes(self):
        ui = lists_view.QtUI(None)
        shown = []
        with mock.patch.object(QMessageBox, "warning", lambda parent, title, text: shown.append(("warning", title, text))), \
                mock.patch.object(QMessageBox, "information", lambda parent, title, text: shown.append(("information", title, text))):
            ui.error("Title", "went wrong")
            ui.message("Title", "all done")
        self.assertEqual(shown, [("warning", "Title", "went wrong"), ("information", "Title", "all done")])

    def test_the_review_window_says_what_the_user_chose(self):
        made = []

        class Dialog:
            answer, checked = 1, True

            def __init__(self, parent, title, summary, rows, option, accept):
                made.append((title, summary, rows, option, accept))

            def exec(self):
                return Dialog.answer

            def option_checked(self):
                return Dialog.checked

        ui = lists_view.QtUI(None)
        with mock.patch.object(lists_view, "ListDialog", Dialog):
            self.assertEqual(ui.review("T", "S", [("A", "x", [], False)], "turn off", "Apply"), (True, True))
            Dialog.answer, Dialog.checked = 0, False
            self.assertEqual(ui.review("T", "S", [], None, "Apply"), (False, False))
            ui.result("T", "Done", [("A", "x", [], False)])
        self.assertEqual(made[2], ("T", "Done", [("A", "x", [], False)], None, None))


class OrderViewGaps(PluginBase):
    def test_late_and_outdated_modules_say_so(self):
        plan = loadorder.Plan()
        plan.modules = [{"name": "M", "mod": "ModA", "uuid": "u", "version64": 0}]
        label = order_view._mod_label(plan.modules[0])
        plan.late = [(label, "Dep", "DepMod")]
        plan.outdated = [(label, "GustavDev")]
        notes = order_view.rows(plan)[0][3]
        self.assertEqual(
            notes.split("; "),
            ["loads before Dep, which it needs", "made for an earlier game version (needs GustavDev)"],
        )

    def conflicts_tab(self):
        self.install()
        self.pak_mod("ModA", "50000000-0000-0000-0000-000000000001")
        bad = self.organizer.add_mod("Bad", [])
        bad.mkdir(parents=True, exist_ok=True)
        (bad / "Bad.pak").write_bytes(b"not a pak")
        launch = self.game.launch()
        launch.quick_plan()
        launch.read_in_background()
        launch._background.join(10)
        dialog = order_view.LoadOrderDialog(self.game, self.organizer)
        self.addCleanup(dialog.close)
        return dialog

    def test_paks_that_cant_be_read_are_counted_in_the_summary(self):
        dialog = self.conflicts_tab()
        bad = self.organizer.mods / "Bad" / "Bad.pak"
        with mock.patch.object(order_view, "paks_now", lambda game: [("Bad", bad)]):
            dialog._tabs.setCurrentIndex(1)
        self.assertIn("1 paks couldn't be read and aren't counted.", dialog._conflicts_tab._summary.text())

    def test_a_window_closed_while_the_paks_are_read_shows_nothing(self):
        from PyQt6 import sip

        dialog = self.conflicts_tab()
        tab = dialog._conflicts_tab

        def close_meanwhile(paks, cache):
            sip.delete(tab)
            return None

        with mock.patch.object(order_view, "conflicts_of", close_meanwhile):
            tab.load()
        self.assertTrue(sip.isdeleted(tab))


if __name__ == "__main__":
    unittest.main()
