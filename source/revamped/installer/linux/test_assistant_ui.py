"""Desktop tests only create hidden GTK widgets. No Steam or game processes."""
import os
from pathlib import Path
import threading
import time
import unittest
from unittest.mock import Mock, patch

import assistant_ui as ui


class Detection(unittest.TestCase):
    def test_headless(self):
        with patch.dict(os.environ, {}, clear=True):
            self.assertFalse(ui.available())
            self.assertFalse(ui.spanish())

    def test_locale_precedence(self):
        with patch.dict(os.environ, {"LANG": "es_MX.UTF-8"}, clear=True):
            self.assertTrue(ui.spanish())
            os.environ["LC_MESSAGES"] = "en_US.UTF-8"
            self.assertFalse(ui.spanish())
            os.environ["LANGUAGE"] = "es-ES:en"
            self.assertTrue(ui.spanish())
            os.environ["LANGUAGE"] = "en:es"
            self.assertFalse(ui.spanish())


@unittest.skipUnless(ui.available(), "requires GTK 4.6 and a display")
class AssistantTests(unittest.TestCase):
    def new(self, perform, action="install", **options):
        with patch.dict(os.environ, LANGUAGE="es_ES"):
            win = ui._Assistant(
                action=action, can_rollback=action == "update",
                destination="/home/username/.local/share/a & b/<mods>",
                games=["Fallout New Vegas", "Skyrim SE"], proton_ready=True,
                icon=(Path(__file__).parent.parent / "qtui/resources/icon.png").read_bytes(),
                perform=perform, launch=Mock(), set_spanish=Mock(), **options)
        self.addCleanup(win.window.destroy)
        self.addCleanup(ui.Gtk.StyleContext.remove_provider_for_display, win.window.get_display(), win.css)
        return win

    def wait(self, condition):
        context = ui.GLib.MainContext.default()
        deadline = time.monotonic() + 5
        while not condition():
            if time.monotonic() > deadline:
                self.fail("GUI did not process the worker result")
            if not context.iteration(False):
                time.sleep(0.01)

    def test_install_options_and_language(self):
        calls = []

        def install(action, report, only_mo2):
            calls.append((action, only_mo2, threading.current_thread()))
            report(80, "done")
            return "OK"

        win = self.new(install)
        win.group.get_last_child().get_last_child().set_active(False)
        win.language.emit("clicked")
        self.assertEqual(win.primary.get_label(), "Install")
        self.assertFalse(win.group.get_last_child().get_last_child().get_active())
        win.primary.emit("clicked")
        self.assertTrue(win.busy)
        self.assertFalse(win.window.get_deletable())
        self.wait(lambda: not win.busy)
        self.assertEqual(calls[0][:2], ("install", True))
        self.assertIsNot(calls[0][2], threading.current_thread())
        self.assertAlmostEqual(win.bar.get_fraction(), 0.8)
        self.assertTrue(win.window.get_deletable())
        win.set_spanish.assert_called_once_with(False)
        win.launch.assert_not_called()
        win.primary.emit("clicked")
        win.launch.assert_called_once_with()

    def test_rollback_and_failure(self):
        perform = Mock(side_effect=RuntimeError("Could not verify <file> & backup"))
        win = self.new(perform, action="update")
        self.assertEqual(win.primary.get_label(), "Actualizar")
        win.group.get_last_child().get_last_child().set_active(True)
        self.assertEqual(win.primary.get_label(), "Restaurar")
        win.primary.emit("clicked")
        self.wait(lambda: not win.busy)
        self.assertEqual(perform.call_args.args[0], "rollback")
        self.assertEqual(win.result, 1)
        self.assertEqual(win.primary.get_label(), "Cerrar")
        win.launch.assert_not_called()

    def test_preflight_error_does_not_depend_on_the_package(self):
        def inspect_dialog(dialog):
            try:
                labels = dialog.group.get_first_child().get_last_child()
                detail = labels.get_last_child()
                self.assertEqual(detail.get_text(), "Steam <&> Proton")
                self.assertTrue(detail.get_selectable())
                self.assertEqual(dialog.result, 1)
                return dialog.result
            finally:
                ui.Gtk.StyleContext.remove_provider_for_display(dialog.window.get_display(), dialog.css)
                dialog.window.destroy()

        with patch.object(ui._Dialog, "run", inspect_dialog):
            self.assertEqual(ui.error("Steam <&> Proton", icon=b"not a PNG"), 1)

    def test_unexpected_interrupt_stays_visible(self):
        win = self.new(Mock(side_effect=InterruptedError("unavailable")))
        win.primary.emit("clicked")
        self.wait(lambda: not win.busy)
        self.assertEqual(win.result, 1)
        self.assertEqual(win.primary.get_label(), "Cerrar")

    def test_launch_failure(self):
        win = self.new(Mock(return_value="OK"))
        win.launch.side_effect = OSError("missing")
        win.primary.emit("clicked")
        self.wait(lambda: not win.busy)
        win.primary.emit("clicked")
        self.assertEqual(win.result, 1)
        self.assertEqual(win.primary.get_label(), "Cerrar")

    def test_cancel_only_while_waiting(self):
        cancelled = threading.Event()

        def install(action, report, only_mo2):
            report(5, "waiting", waiting=True)
            if not cancelled.wait(4):
                raise RuntimeError("wait timed out")
            raise InterruptedError()

        win = self.new(install, cancel_wait=cancelled.set)
        win.primary.emit("clicked")
        self.wait(lambda: win.cancel.get_visible())
        win.cancel.emit("clicked")
        self.wait(lambda: not win.busy)
        self.assertTrue(cancelled.is_set())
        self.assertEqual(win.result, 0)
        win.launch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
