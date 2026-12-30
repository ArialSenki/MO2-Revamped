"""Approval of mod DLLs for Elden Ring and Nightreign.

MO2 builds the forced loads before calling onAboutToRun. Refreshes can
therefore only return files already approved. A launch that needs new
approvals stops before save handling, even when the user approves them.
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from PyQt6.QtCore import Qt
from PyQt6.QtWidgets import QMessageBox

from .common import _tr, qWarning


def _dll_sha256(library: Path) -> str:
    digest = hashlib.sha256()
    with library.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


class NativeConsentMixin:
    NativeApprovalsKey = "native_dll_approvals_v1"

    def _native_loading_enabled(self) -> bool:
        return self._organizer.pluginSetting(self.name(), self.NativeDllSetting) is True

    def _native_setting_changed(self, plugin, key, old, new) -> None:
        if plugin == self.name() and key == self.NativeDllSetting and new is not True:
            self._forget_native_dlls()

    def _forget_native_dlls(self) -> None:
        self._native_revoked = True
        try:
            self._organizer.setPersistent(self.name(), self.NativeApprovalsKey, "[]")
        except (AttributeError, RuntimeError) as error:
            qWarning(f"Elden Ring MO2: could not clear DLL approvals: {error}")

    def _native_approvals(self) -> dict[tuple[str, ...], str]:
        # Instance data belonging to the game plugin, never a setting supplied
        # by a mod or by an imported native profile.
        if getattr(self, "_native_revoked", False):
            return {}
        try:
            records = json.loads(
                self._organizer.persistent(self.name(), self.NativeApprovalsKey, "[]")
            )
            if isinstance(records, list):
                return {
                    tuple(record[:-1]): record[-1]
                    for record in records
                    if isinstance(record, list) and len(record) == 5
                    and all(isinstance(part, str) for part in record)
                }
        except (AttributeError, RuntimeError, TypeError, ValueError) as error:
            qWarning(f"Elden Ring MO2: could not read DLL approvals: {error}")
        return {}

    def _native_key(self, mod_name: str, library: Path) -> tuple[str, ...]:
        # Include both the path handed to MO2 and the target of linked folders.
        return (
            self.GameShortName,
            mod_name,
            str(library.absolute()),
            str(library.resolve(strict=True)),
        )

    def _approved_native_dlls(
        self, candidates: list[tuple[str, Path]]
    ) -> list[tuple[str, Path]]:
        if not candidates or not self._native_loading_enabled():
            return []
        approvals = self._native_approvals()
        approved = []
        for mod_name, library in candidates:
            try:
                expected = approvals.get(self._native_key(mod_name, library))
                if expected and _dll_sha256(library) == expected:
                    approved.append((mod_name, library))
            except (OSError, RuntimeError, ValueError) as error:
                qWarning(f"Elden Ring MO2: could not verify '{library}': {error}")
        return approved

    def _confirm_native_dll(self, mod_name: str, library: Path, digest: str) -> bool:
        box = QMessageBox(self._message_parent())
        box.setIcon(QMessageBox.Icon.Warning)
        box.setWindowTitle(_tr("Approve mod DLL?"))
        box.setTextFormat(Qt.TextFormat.PlainText)
        box.setText(
            _tr("This DLL runs code on your computer. Approve it only if you trust "
                "the mod and its source. MO2 will ask again if the file changes.\n\n"
                "Mod: {0}\nFile: {1}\nSHA-256: {2}").format(mod_name, library, digest)
        )
        box.setStandardButtons(QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel)
        box.setDefaultButton(QMessageBox.StandardButton.Cancel)
        box.setEscapeButton(QMessageBox.StandardButton.Cancel)
        try:
            return QMessageBox.StandardButton(box.exec()) == QMessageBox.StandardButton.Yes
        finally:
            box.deleteLater()

    def _review_native_dlls(self) -> bool:
        """Only an actual VFS game launch asks. Cancel discards the whole batch."""
        if not self.isActive() or not self._native_loading_enabled():
            return True
        candidates = self._native_load_candidates(self._active_mod_names(), [])
        if not candidates:
            return True
        approvals = self._native_approvals()
        pending = {}
        try:
            for mod_name, library in candidates:
                key = self._native_key(mod_name, library)
                digest = _dll_sha256(library)
                if approvals.get(key) == digest or pending.get(key) == digest:
                    continue
                if not self._confirm_native_dll(mod_name, library, digest):
                    return False
                pending[key] = digest
            if not pending:
                return True
            if not self._native_loading_enabled():
                return False
            approvals.update(pending)
            # A dialog can stay open while a mod is being updated.
            for mod_name, library in candidates:
                key = self._native_key(mod_name, library)
                if approvals.get(key) != _dll_sha256(library):
                    raise ValueError("DLL changed during approval")
            records = [[*key, digest] for key, digest in approvals.items()]
            self._organizer.setPersistent(
                self.name(), self.NativeApprovalsKey, json.dumps(records)
            )
            self._native_revoked = False
        except (OSError, RuntimeError, ValueError, AttributeError) as error:
            qWarning(f"Elden Ring MO2: DLL approval failed for '{library}': {error}")
            QMessageBox.warning(
                self._message_parent(),
                _tr("Mod DLL approvals"),
                _tr("MO2 could not verify this DLL. The game was not started.\n\n{0}").format(library),
            )
            return False
        QMessageBox.information(
            self._message_parent(),
            _tr("Mod DLL approvals"),
            _tr("MO2 saved your approvals. The game has not started yet. "
                "Start it again to load the approved DLLs."),
        )
        return False
