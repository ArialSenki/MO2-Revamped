"""Tester mode's event log and checklist (plugins/mo2_revamped_tester), without
MO2: both modules need neither Qt nor mobase (not shipped).

    py -3.12 -I source/revamped/tests/stability/test_tester_mode.py
"""

from __future__ import annotations

import importlib.util
import json
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

HERE = Path(__file__).resolve().parent
PACKAGE = HERE.parents[1] / "plugins" / "mo2_revamped_tester"


def load(name: str):
    spec = importlib.util.spec_from_file_location(f"tester_{name}", PACKAGE / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


events = load("events")
checklist = load("checklist")

T0 = datetime(2026, 11, 24, 12, 0, tzinfo=timezone.utc)


def ev(feature, result="ok", game="SkyrimSE", detail="", minutes=0):
    return events.make_event(feature, result, detail, game, None, T0 + timedelta(minutes=minutes))


class EventFormat(unittest.TestCase):
    def test_line_is_one_json_object(self):
        data = events.format_event(events.make_event("install.fomod", "ok", "a\nb", "SkyrimSE",
                                                     1500, T0))
        self.assertTrue(data.endswith(b"\n"))
        self.assertEqual(data.count(b"\n"), 1)
        event = json.loads(data)
        self.assertEqual(event["feature"], "install.fomod")
        self.assertEqual(event["detail"], "a b")
        self.assertEqual(event["ms"], 1500)
        self.assertEqual(event["time"], "2026-11-24T12:00:00.000Z")
        self.assertEqual(event["source"], "plugin")

    def test_unknown_result_is_info_and_long_detail_is_cut(self):
        event = events.make_event("x", "bogus", "y" * 1000)
        self.assertEqual(event["result"], "info")
        self.assertEqual(len(event["detail"]), events.MaxDetail)

    def test_parse_skips_broken_lines(self):
        text = ('{"feature":"a","result":"ok","time":"1"}\n'
                '{"feature":"b","res\n'          # cut by a crash
                'not json\n'
                '[1,2]\n'
                '{"result":"ok"}\n'              # no feature
                '{"feature":"c","result":"weird"}\n')
        parsed = events.parse_lines(text)
        self.assertEqual([e["feature"] for e in parsed], ["a", "c"])
        self.assertEqual(parsed[1]["result"], "info")
        self.assertEqual(parsed[1]["game"], "")

    def test_mo2_written_line_parses(self):
        # as testerevents.cpp writes it
        line = ('{"detail":"x.7z -> X (Fomod Installer)","feature":"install.fomod",'
                '"game":"SkyrimSE","ms":812,"result":"ok","source":"mo2",'
                '"time":"2026-11-24T10:00:00.250Z"}')
        self.assertEqual(events.parse_lines(line)[0]["ms"], 812)


class EventLogFile(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.on = True
        self.log = events.EventLog(self.dir / "Tester", lambda: self.on)

    def test_nothing_written_while_off(self):
        self.on = False
        self.assertFalse(self.log.record("mod.toggle", "ok"))
        self.assertFalse((self.dir / "Tester" / events.EventsFile).exists())

    def test_written_and_read_in_order(self):
        self.log.record("b", "ok", now=T0 + timedelta(seconds=5))
        self.log.record("a", "failed", "boom", "Starfield", 3, now=T0)
        read = self.log.read()
        self.assertEqual([e["feature"] for e in read], ["a", "b"])
        self.assertEqual(read[0]["game"], "Starfield")

    def test_previous_file_is_read_too(self):
        self.log.record("new", "ok", now=T0 + timedelta(seconds=1))
        (self.dir / "Tester" / events.PreviousFile).write_bytes(
            events.format_event(events.make_event("old", "ok", now=T0)))
        self.assertEqual([e["feature"] for e in self.log.read()], ["old", "new"])

    def test_caps_per_run(self):
        written = sum(self.log.record("vfs.refresh", "ok") for _ in range(60))
        self.assertEqual(written, events.MaxOkPerFeature)
        problems = sum(self.log.record("vfs.refresh", "failed") for _ in range(150))
        self.assertEqual(problems, events.MaxProblemPerFeature)
        self.log.reset_counts()
        self.assertTrue(self.log.record("vfs.refresh", "ok"))

    def test_clear(self):
        self.log.record("a", "ok")
        self.log.clear()
        self.assertEqual(self.log.read(), [])

    def test_no_folder(self):
        log = events.EventLog(None)
        self.assertFalse(log.record("a", "ok"))
        self.assertEqual(log.read(), [])


class Status(unittest.TestCase):
    def test_status_of(self):
        self.assertEqual(checklist.status_of(0, 0, 0), checklist.NEVER)
        self.assertEqual(checklist.status_of(2, 0, 0), checklist.PASSED)
        self.assertEqual(checklist.status_of(0, 1, 0), checklist.FAILED)
        self.assertEqual(checklist.status_of(0, 1, 3), checklist.FAILED)
        self.assertEqual(checklist.status_of(0, 0, 1), checklist.WARNING)
        self.assertEqual(checklist.status_of(1, 1, 0), checklist.MIXED)
        self.assertEqual(checklist.status_of(1, 0, 1), checklist.MIXED)


class Checklist(unittest.TestCase):
    def items(self, game, log):
        return {r.item.id: r for r in checklist.checklist_for(game, log)}

    def test_bethesda_has_plugins_and_loot(self):
        ids = self.items("SkyrimSE", [])
        for wanted in ("plugins_toggle", "plugins_move", "loot", "install_fomod",
                       "launch_extender"):
            self.assertIn(wanted, ids)
        self.assertNotIn("install_er", ids)
        self.assertNotIn("invalidation", ids)  # not in SkyrimSE's static list

    def test_other_games_have_no_plugin_list(self):
        ids = self.items("witcher3", [])
        self.assertNotIn("loot", ids)
        self.assertNotIn("plugins_toggle", ids)
        self.assertNotIn("launch_extender", ids)
        self.assertIn("install_fomod", ids)

    def test_elden_ring_uses_its_organizer(self):
        ids = self.items("eldenring", [])
        self.assertIn("install_er", ids)
        self.assertNotIn("install_fomod", ids)

    def test_capabilities_recorded_win_over_the_static_list(self):
        log = [ev("instance.capabilities", "info", "SkyrimSE", "plugins,invalidation")]
        ids = self.items("SkyrimSE", log)
        self.assertIn("invalidation", ids)
        self.assertNotIn("launch_extender", ids)  # no extender said

    def test_events_count_for_their_game_only(self):
        log = [ev("install.fomod", "ok", "SkyrimSE"),
               ev("install.fomod", "failed", "Fallout4", "broken")]
        sse = self.items("SkyrimSE", log)["install_fomod"]
        fo4 = self.items("fallout4", log)["install_fomod"]  # case doesn't matter
        self.assertEqual(sse.status, checklist.PASSED)
        self.assertEqual(fo4.status, checklist.FAILED)
        self.assertEqual(fo4.last_problem, "broken")

    def test_info_events_do_not_count(self):
        log = [ev("install.fomod", "info", detail="cancelled")]
        self.assertEqual(self.items("SkyrimSE", log)["install_fomod"].status, checklist.NEVER)

    def test_next_steps_failed_first_then_required_then_optional(self):
        log = [ev("instance.open"), ev("launch.game", "failed", detail="crashed")]
        steps = checklist.next_steps("SkyrimSE", log, limit=50)
        self.assertEqual(steps[0].id, "launch_game")
        ids = [s.id for s in steps]
        self.assertNotIn("instance", ids)
        first_optional = next(i for i, s in enumerate(steps) if s.optional)
        self.assertTrue(all(not s.optional for s in steps[1:first_optional]))
        self.assertTrue(all(s.optional for s in steps[first_optional:]))

    def test_overview_tried_first_then_needs_testers(self):
        log = [ev("instance.open", game="Fallout4")]
        order = checklist.overview(log)
        self.assertEqual(order[0].game.short, "Fallout4")
        self.assertTrue(order[0].tried)
        untried = order[1:]
        flags = [s.game.needs_testers for s in untried]
        self.assertEqual(flags, sorted(flags, reverse=True))

    def test_unknown_game_in_the_log_is_listed(self):
        log = [ev("instance.open", game="SomeNewGame")]
        shorts = [s.game.short for s in checklist.overview(log)]
        self.assertIn("SomeNewGame", shorts)

    def test_done_counts_required_items_only(self):
        log = [ev("install.merge")]  # optional
        summary = next(s for s in checklist.overview(log) if s.game.short == "SkyrimSE")
        self.assertEqual(summary.done, 0)
        self.assertTrue(summary.tried)

    def test_problems_newest_first(self):
        log = [ev("a", "failed", minutes=1), ev("b", "ok", minutes=2),
               ev("c", "warning", minutes=3)]
        self.assertEqual([e["feature"] for e in checklist.problems(log)], ["c", "a"])

    def test_texts(self):
        log = [ev("instance.open"), ev("launch.game", "failed", detail="crashed, 0xC0000005")]
        paste = checklist.paste_text(log, {"version": "1.1.0-beta.19", "system": "Windows 11"})
        self.assertIn("1.1.0-beta.19", paste)
        self.assertIn("Skyrim Special Edition", paste)
        self.assertIn("0xC0000005", paste)
        text = checklist.checklist_text(log)
        self.assertIn("[FAILED] Start the game from MO2", text)
        self.assertIn("Not tried:", text)

    def test_every_feature_of_the_items_has_a_name(self):
        for item in checklist.ITEMS + checklist.GENERAL_ITEMS:
            for feature in item.features:
                self.assertIn(feature, checklist.FEATURE_NAMES, feature)


if __name__ == "__main__":
    unittest.main()
