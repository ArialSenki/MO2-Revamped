"""Tester mode's event log: one JSON object per line in
<the folder of MO2-Revamped-Global.ini>/Tester/events.jsonl.

MO2 itself (testerevents.cpp) and this plugin append to the same file; an
event is {"time", "source", "feature", "game", "result", "detail", "ms"}.
Nothing here imports Qt or mobase, so the unit tests load it alone.
"""

from __future__ import annotations

import json
import os
import sys
from datetime import datetime, timezone
from pathlib import Path

EventsFile = "events.jsonl"
PreviousFile = "events.previous.jsonl"
Results = ("ok", "failed", "warning", "info")
Problems = ("failed", "warning")
MaxDetail = 300
MaxFileSize = 8 * 1024 * 1024

# per run, as in testerevents.cpp: a working feature only its first times,
# problems more often, everything up to a total
MaxOkPerFeature = 25
MaxProblemPerFeature = 100
MaxTotal = 3000


def shortened(text: str) -> str:
    text = " ".join(str(text or "").split())
    if len(text) > MaxDetail:
        text = text[: MaxDetail - 1] + "…"
    return text


def make_event(feature: str, result: str, detail: str = "", game: str = "",
               ms: int | None = None, now: datetime | None = None,
               source: str = "plugin") -> dict:
    if result not in Results:
        result = "info"
    when = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    event = {
        "time": when.isoformat(timespec="milliseconds").replace("+00:00", "Z"),
        "source": source,
        "feature": feature,
        "game": game or "",
        "result": result,
    }
    if detail:
        event["detail"] = shortened(detail)
    if ms is not None and ms >= 0:
        event["ms"] = int(ms)
    return event


def format_event(event: dict) -> bytes:
    return (json.dumps(event, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")


def parse_lines(text: str) -> list[dict]:
    """The events of a file's text; a line cut by a crash or not an event is
    left out."""
    events = []
    for line in text.splitlines():
        # a writer that saves UTF-8 with a signature must not hide its first event
        line = line.lstrip("﻿").strip()
        if not line.startswith("{"):
            continue
        try:
            event = json.loads(line)
        except ValueError:
            continue
        if not isinstance(event, dict) or not isinstance(event.get("feature"), str):
            continue
        result = event.get("result")
        event["result"] = result if result in Results else "info"
        event["game"] = str(event.get("game") or "")
        event["detail"] = str(event.get("detail") or "")
        event["time"] = str(event.get("time") or "")
        events.append(event)
    return events


def _append(path: Path, data: bytes) -> bool:
    """One write at the end of the file (FILE_APPEND_DATA on Windows, as MO2
    writes it), so the two writers never mix their lines."""
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
    except OSError:
        return False
    if sys.platform == "win32":
        try:
            import ctypes
            from ctypes import wintypes

            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CreateFileW.restype = wintypes.HANDLE
            kernel32.CreateFileW.argtypes = [
                wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE,
            ]
            kernel32.WriteFile.argtypes = [
                wintypes.HANDLE, wintypes.LPCVOID, wintypes.DWORD,
                ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID,
            ]
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            FILE_APPEND_DATA = 0x0004
            share = 0x1 | 0x2 | 0x4
            OPEN_ALWAYS = 4
            handle = kernel32.CreateFileW(str(path), FILE_APPEND_DATA, share, None,
                                          OPEN_ALWAYS, 0x80, None)
            if handle in (None, wintypes.HANDLE(-1).value):
                return False
            try:
                written = wintypes.DWORD()
                return bool(kernel32.WriteFile(handle, data, len(data),
                                               ctypes.byref(written), None))
            finally:
                kernel32.CloseHandle(handle)
        except (OSError, AttributeError, ValueError):
            pass
    try:
        with open(path, "ab") as stream:
            stream.write(data)
        return True
    except OSError:
        return False


class EventLog:
    """Reads and writes the events of one Tester folder."""

    def __init__(self, directory: str | os.PathLike | None, is_active=lambda: True):
        self.directory = Path(directory) if directory else None
        self._is_active = is_active
        self._counts: dict[str, int] = {}
        self._total = 0

    @property
    def path(self) -> Path | None:
        return self.directory / EventsFile if self.directory else None

    @property
    def previous_path(self) -> Path | None:
        return self.directory / PreviousFile if self.directory else None

    def active(self) -> bool:
        try:
            return bool(self._is_active())
        except Exception:
            return False

    def admit(self, feature: str, result: str) -> bool:
        problem = result in Problems
        if self._total >= MaxTotal:
            return False
        key = feature + ("|p" if problem else "|o")
        count = self._counts.get(key, 0)
        if count >= (MaxProblemPerFeature if problem else MaxOkPerFeature):
            return False
        self._counts[key] = count + 1
        self._total += 1
        return True

    def reset_counts(self) -> None:
        self._counts.clear()
        self._total = 0

    def record(self, feature: str, result: str, detail: str = "", game: str = "",
               ms: int | None = None, now: datetime | None = None) -> bool:
        """Writes the event while a session is on; False when off or capped."""
        if self.path is None or not self.active() or not self.admit(feature, result):
            return False
        data = format_event(make_event(feature, result, detail, game, ms, now))
        try:
            if self.path.is_file() and self.path.stat().st_size + len(data) > MaxFileSize:
                os.replace(self.path, self.previous_path)
        except OSError:
            pass
        return _append(self.path, data)

    def read(self) -> list[dict]:
        """Every event kept, the oldest first."""
        events = []
        for path in (self.previous_path, self.path):
            if path is None:
                continue
            try:
                events.extend(parse_lines(path.read_text(encoding="utf-8", errors="replace")))
            except OSError:
                continue
        events.sort(key=lambda e: e.get("time", ""))
        return events

    def clear(self) -> None:
        for path in (self.path, self.previous_path):
            if path is None:
                continue
            try:
                path.unlink(missing_ok=True)
            except OSError:
                pass
        self.reset_counts()
