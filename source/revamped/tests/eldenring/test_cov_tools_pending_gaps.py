"""Choices queued for an instance that has not started yet: where the queue
lives without a local app-data folder, writes and reads that fail, and a
queued save that has to wait."""

from __future__ import annotations

import os
from pathlib import Path
from unittest import mock

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_restore import PendingModes, Tool


class Gaps(PendingModes):
    def test_the_queue_beside_the_plugin_when_there_is_no_app_data(self):
        with mock.patch.dict(os.environ):
            os.environ.pop("LOCALAPPDATA", None)
            self.assertTrue(Tool._pending_modes_path().name)
            with mock.patch.object(Path, "resolve", side_effect=OSError("dead link")):
                self.assertTrue(Tool._pending_modes_path().name)

    def test_a_write_that_fails_leaves_no_temporary_file(self):
        with mock.patch.object(save_isolation.os, "replace", side_effect=PermissionError("locked")), \
                self.assertRaises(PermissionError):
            self.tool._write_pending_modes([], self.profile)
        folder = Tool._pending_modes_path().parent
        self.assertEqual([p.name for p in folder.glob("*.tmp")], [])

    def test_no_legacy_queue_to_remove(self):
        with mock.patch.object(Tool, "_legacy_pending_modes_path", return_value=None):
            self.tool._remove_legacy_pending_modes(None)

    def test_a_queue_that_cant_be_updated_is_logged(self):
        with mock.patch.object(Tool, "_read_pending_modes", side_effect=OSError("denied")), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.tool._discard_pending_mode(self.profile)
        self.assertTrue(any("could not update pending" in call[0][0] for call in info.call_args_list))

    def test_a_queued_save_that_waits_even_when_its_route_cant_be_stored(self):
        item = self.item()
        with mock.patch.object(Tool, "_read_pending_modes", return_value=[item]), \
                mock.patch.object(Tool, "_transfer_blocked_reason", staticmethod(lambda: "running")), \
                mock.patch.object(Tool, "_save_mode_directory", side_effect=OSError("read-only")), \
                mock.patch.object(Tool, "_notify_later"), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.tool._apply_pending_mode_to_active_profile()
        self.assertTrue(any("could not store the pending save mode" in call[0][0] for call in info.call_args_list))
