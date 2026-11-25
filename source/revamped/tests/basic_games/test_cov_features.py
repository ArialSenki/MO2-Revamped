"""basic_games' feature helpers: the mod data checker (glob patterns, merge,
fix) and the save game info (widget, preview and metadata)."""

from __future__ import annotations

import io
import shutil
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QDateTime
from PyQt6.QtGui import QColor, QImage, QPixmap
from PyQt6.QtWidgets import QWidget

from basic_games.basic_features import BasicGameSaveGameInfo, BasicModDataChecker, GlobPatterns
from basic_games.basic_features import basic_save_game_info as info
from basic_games.basic_features.basic_mod_data_checker import OptionalRegexPattern, RegexPatterns, _merge_list
from harness import make_tree, tree_paths


class Patterns(unittest.TestCase):
    def test_optional_pattern(self) -> None:
        self.assertFalse(OptionalRegexPattern(None).match("anything"))
        pattern = OptionalRegexPattern(["*.dll", "Bin"])
        self.assertTrue(pattern.match("X.DLL"))
        self.assertTrue(pattern.match("bin"))
        self.assertFalse(pattern.match("bin2"))
        # an empty list is no pattern (its regex would match every name)
        self.assertFalse(OptionalRegexPattern([]).match("x"))
        self.assertFalse(OptionalRegexPattern(iter([])).match("x"))
        self.assertTrue(OptionalRegexPattern(iter(["x*"])).match("xy"))

    def test_merge_list(self) -> None:
        self.assertIsNone(_merge_list(None, None))
        self.assertEqual(_merge_list(["a"], None), ["a"])
        self.assertEqual(_merge_list(None, ["b"]), ["b"])
        self.assertEqual(_merge_list(["a"], ["b"]), ["a", "b"])

    def test_glob_patterns_merge(self) -> None:
        one = GlobPatterns(unfold=["u1"], valid=["v1"], delete=["d1"], move={"m1": "t1/", "k": "a"})
        two = GlobPatterns(unfold=["u2"], valid=None, delete=["d2"], move={"m2": "t2/", "k": "b"})
        merged = one.merge(two, "merge")
        self.assertEqual(merged.unfold, ["u1", "u2"])
        self.assertEqual(merged.valid, ["v1"])
        self.assertEqual(merged.delete, ["d1", "d2"])
        self.assertEqual(merged.move, {"m1": "t1/", "k": "b", "m2": "t2/"})
        replaced = one.merge(two)
        self.assertEqual(replaced.unfold, ["u2"])
        self.assertEqual(replaced.valid, ["v1"])
        self.assertEqual(replaced.delete, ["d2"])
        self.assertEqual(replaced.move, two.move)
        self.assertEqual(one.merge(GlobPatterns()).move, one.move)

    def test_move_match(self) -> None:
        rp = RegexPatterns(GlobPatterns(move={"*.ext": "x/", "plugins": "y/"}))
        self.assertEqual(rp.move_match("A.EXT"), "*.ext")
        self.assertEqual(rp.move_match("Plugins"), "plugins")
        self.assertIsNone(rp.move_match("other"))


class Checker(unittest.TestCase):
    def checker(self) -> BasicModDataChecker:
        return BasicModDataChecker(
            GlobPatterns(
                unfold=["wrapper"],
                valid=["Data", "*.esp"],
                delete=["*.txt", "readme"],
                move={"*.ext2": "target/", "plugins": "Data/plugins"},
            )
        )

    def test_empty_lists_delete_nothing(self) -> None:
        checker = BasicModDataChecker(GlobPatterns(valid=["Data"], delete=[], unfold=[]))
        tree = make_tree(["Data/x", "other.bin"])
        self.assertEqual(checker.dataLooksValid(tree), mobase.ModDataChecker.INVALID)
        self.assertEqual(tree_paths(checker.fix(tree)), ["Data/x", "other.bin"])

    def test_default_checker_accepts_nothing(self) -> None:
        checker = BasicModDataChecker()
        self.assertEqual(checker.dataLooksValid(make_tree(["a.txt"])), mobase.ModDataChecker.INVALID)
        self.assertEqual(checker.dataLooksValid(make_tree([])), mobase.ModDataChecker.INVALID)

    def test_looks_valid(self) -> None:
        check = self.checker().dataLooksValid
        VALID, FIXABLE, INVALID = mobase.ModDataChecker.VALID, mobase.ModDataChecker.FIXABLE, mobase.ModDataChecker.INVALID
        self.assertEqual(check(make_tree(["Data/x.bin", "mod.ESP"])), VALID)
        self.assertEqual(check(make_tree(["notes.txt"])), FIXABLE)
        self.assertEqual(check(make_tree(["Data/x.bin", "notes.txt"])), FIXABLE)
        self.assertEqual(check(make_tree(["notes.txt", "Data/x.bin"])), FIXABLE)
        self.assertEqual(check(make_tree(["a.ext2"])), FIXABLE)
        self.assertEqual(check(make_tree(["unknown.bin"])), INVALID)
        self.assertEqual(check(make_tree(["Data/x.bin", "unknown.bin"])), INVALID)
        # an unfolded folder is judged by what is inside it
        self.assertEqual(check(make_tree(["wrapper/Data/x.bin"])), VALID)
        self.assertEqual(check(make_tree(["wrapper/unknown.bin"])), INVALID)
        # a file named like an unfolded folder
        self.assertEqual(check(make_tree(["wrapper"])), INVALID)
        self.assertEqual(check(make_tree(["wrapper", "Data/x"])), INVALID)

    def test_fix(self) -> None:
        tree = make_tree(
            [
                "wrapper/Data/inner.bin",
                "wrapper/more.esp",
                "Data/keep.bin",
                "notes.txt",
                "readme",
                "a.ext2",
                "plugins/p.dll",
                "stay.esp",
                "unknown.bin",
            ]
        )
        fixed = self.checker().fix(tree)
        paths = tree_paths(fixed)
        self.assertEqual(
            paths,
            sorted(
                [
                    "Data/inner.bin",
                    "more.esp",
                    "Data/keep.bin",
                    "target/a.ext2",
                    "Data/plugins/p.dll",
                    "stay.esp",
                    "unknown.bin",
                ]
            ),
        )


class FileInfo(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="bg-saveinfo-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.shown: list = []
        patcher = mock.patch.object(QWidget, "show", lambda widget: self.shown.append(widget) if widget.isWindow() else None)
        patcher.start()
        self.addCleanup(patcher.stop)

    def save(self, name: str = "Spielstand ü.sav") -> info.BasicGameSaveGame:
        path = self.tmp / name
        path.write_bytes(b"save")
        return info.BasicGameSaveGame(path)

    def test_save_game(self) -> None:
        save = self.save()
        self.assertEqual(save.getName(), "Spielstand ü.sav")
        self.assertTrue(save.getFilepath().endswith("Spielstand ü.sav"))
        self.assertEqual(save.getSaveGroupIdentifier(), "")
        self.assertEqual(save.allFiles(), [save.getFilepath()])
        self.assertGreater(save.getCreationTime().toSecsSinceEpoch(), 1_000_000_000)

    def test_format_date(self) -> None:
        moment = QDateTime.fromSecsSinceEpoch(86400 * 365)
        self.assertTrue(info.format_date(moment))
        self.assertTrue(info.format_date("2020-05-04 10:20", "yyyy-MM-dd HH:mm"))
        self.assertTrue(info.format_date(__import__("datetime").datetime(2020, 5, 4)) is not None)
        meta = info.get_filedate_metadata(Path("x"), self.save())
        self.assertEqual(list(meta), ["File Date:"])

    def test_widget_default_shows_file_date(self) -> None:
        widget = info.BasicGameSaveGameInfoWidget(None)
        widget.setSave(self.save())
        self.assertEqual(len(self.shown), 1)
        self.assertEqual(widget._metadata_layout.count() // 2, 1)
        self.assertTrue(widget._label.pixmap().isNull())  # no preview
        # the second save replaces the first one's rows
        widget.setSave(self.save("second.sav"))
        self.assertEqual(widget._metadata_layout.count() // 2, 1)

    def test_widget_preview_kinds(self) -> None:
        image = QImage(40, 20, QImage.Format.Format_RGB32)
        image.fill(QColor("red"))
        png = self.tmp / "preview ö.png"
        image.save(str(png))
        for preview in (png, str(png), image, QPixmap.fromImage(image)):
            with self.subTest(preview=type(preview).__name__):
                widget = info.BasicGameSaveGameInfoWidget(None, get_preview=lambda p, v=preview: v, get_metadata=lambda p, s: None)
                self.shown.clear()
                widget.setSave(self.save())
                self.assertEqual(len(self.shown), 1)
                self.assertFalse(widget._label.pixmap().isNull())
                self.assertEqual(widget._label.pixmap().width(), 320)
        # a missing file is reported and nothing shown
        widget = info.BasicGameSaveGameInfoWidget(None, get_preview=lambda p: self.tmp / "none.png", get_metadata=lambda p, s: None)
        self.shown.clear()
        err = io.StringIO()
        with redirect_stderr(err):
            widget.setSave(self.save())
        self.assertIn("Failed to retrieve the preview", err.getvalue())
        self.assertEqual(self.shown, [])
        # a null pixmap, no preview at all
        for preview in (QPixmap(), None):
            widget = info.BasicGameSaveGameInfoWidget(None, get_preview=lambda p, v=preview: v, get_metadata=lambda p, s: None)
            widget.setSave(self.save())
            self.assertEqual(self.shown, [])

    def test_widget_metadata_and_width(self) -> None:
        calls: list = []

        def metadata(path, save):
            calls.append(path.name)
            return {"Name:": "Hero", "Level:": 12}

        widget = info.BasicGameSaveGameInfoWidget(None, get_metadata=metadata, max_width=200)
        widget.setSave(self.save())
        self.assertEqual(len(self.shown), 1)
        self.shown.clear()
        self.assertEqual(widget._metadata_layout.count() // 2, 2)
        self.assertEqual(calls, ["Spielstand ü.sav"])
        widget.set_maximum_width(100)
        self.assertEqual(widget._max_width, 100)
        self.assertEqual(widget._metadata_widget.maximumWidth(), 100)
        # no metadata: the form is hidden
        empty = info.BasicGameSaveGameInfoWidget(None, get_metadata=lambda p, s: {})
        empty.setSave(self.save())
        self.assertEqual(self.shown, [])
        # falsy callbacks fall back to the defaults
        widget = info.BasicGameSaveGameInfoWidget(None, get_preview=None, get_metadata=None, max_width=0)
        self.assertEqual(widget._max_width, 320)
        self.assertIsNone(widget._get_preview(Path("x")))

    def test_game_info(self) -> None:
        feature = BasicGameSaveGameInfo(lambda p: None)
        self.assertEqual(feature.getMissingAssets(self.save()), {})
        self.assertIsInstance(feature.getSaveGameWidget(None), info.BasicGameSaveGameInfoWidget)

        class Custom(QWidget):
            pass

        class MyWidget(mobase.ISaveGameInfoWidget):
            pass

        custom = BasicGameSaveGameInfo.with_widget(MyWidget)
        self.assertIsInstance(custom.getSaveGameWidget(None), MyWidget)
        self.assertIsNone(BasicGameSaveGameInfo.with_widget(None).getSaveGameWidget(None))
        # no widget factory at all
        feature._get_widget = None
        self.assertIsNone(feature.getSaveGameWidget(None))


if __name__ == "__main__":
    unittest.main()
