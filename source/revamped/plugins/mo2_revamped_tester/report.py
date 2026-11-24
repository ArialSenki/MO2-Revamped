"""The test report: the bug report's files (summary, MO2's logs, USVFS and
bridge logs, plugin versions) plus the tester's events, the checklist, the
environment (Windows, Wine or Proton), the instance's settings and the
profile's mod and plugin lists. Every text goes through the bug report's
anonymizer (mo2_revamped_info._Redactor) before it is shown or saved.
"""

from __future__ import annotations

import json
import os
import platform
import re
from pathlib import Path

from . import checklist

# lines of a profile's list that go in (a big list has a few thousand)
MaxListLines = 6000
# what ModOrganizer.ini keeps that says nothing about the setup: window
# shapes, column widths and the like, as binary blobs
_SkippedSections = {"geometry", "widgets"}


def wine_facts() -> list[str]:
    """Wine and Proton, as Windows programs see them."""
    lines = []
    try:
        import ctypes

        ntdll = ctypes.WinDLL("ntdll")
        version = getattr(ntdll, "wine_get_version", None)
        if version is not None:
            version.restype = ctypes.c_char_p
            lines.append(f"Wine: {version().decode(errors='replace')}")
            host = getattr(ntdll, "wine_get_host_version", None)
            if host is not None:
                sysname = ctypes.c_char_p()
                release = ctypes.c_char_p()
                host.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p)]
                host(ctypes.byref(sysname), ctypes.byref(release))
                lines.append(
                    "Host: " + " ".join(
                        v.value.decode(errors="replace") for v in (sysname, release) if v.value
                    )
                )
        else:
            lines.append("Wine: no (Windows)")
    except Exception:
        lines.append("Wine: unknown")
    proton = os.environ.get("STEAM_COMPAT_TOOL_PATHS", "") or os.environ.get("PROTONPATH", "")
    if os.environ.get("STEAM_COMPAT_DATA_PATH") or "proton" in proton.casefold():
        # the tool's folder name says its version ("Proton 9.0", "GE-Proton9-20")
        names = [Path(p).name for p in re.split(r"[:;]", proton) if "proton" in p.casefold()]
        lines.append("Proton: yes" + (f" ({', '.join(names)})" if names else ""))
    elif is_linux(lines):
        lines.append("Proton: not detected")
    return lines


def is_linux(facts: list[str]) -> bool:
    return any(line.startswith("Wine: ") and not line.startswith(("Wine: no", "Wine: unknown"))
               for line in facts)


def instance_settings(text: str) -> str:
    """ModOrganizer.ini without the window shapes and binary values."""
    out = []
    section = ""
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            section = stripped[1:-1].strip().casefold()
            if section not in _SkippedSections:
                out.append(line)
            continue
        if section in _SkippedSections:
            continue
        if "@ByteArray(" in line or "@Variant(" in line:
            key = line.split("=", 1)[0]
            out.append(f"{key}=<binary value left out>")
            continue
        out.append(line)
    return "\n".join(out) + "\n"


def list_file(path: Path) -> str | None:
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return None
    if len(lines) > MaxListLines:
        lines = lines[:MaxListLines] + [f"[... {len(lines) - MaxListLines} more lines left out]"]
    return "\n".join(lines) + "\n"


def events_text(events: list[dict]) -> str:
    return "".join(json.dumps(e, ensure_ascii=False, separators=(",", ":")) + "\n"
                   for e in events) or "No events were recorded.\n"


def build(info, organizer, events: list[dict], facts: dict) -> list[tuple[str, str]]:
    """Every file of the report with its anonymized text, the paste text
    first (the preview's Copy button copies it). info is an
    mo2_revamped_info.Mo2RevampedInfo with the organizer set."""
    import mo2_revamped_info

    redact = mo2_revamped_info._Redactor()
    base = info._build_report()  # already anonymized
    files: list[tuple[str, str]] = [
        ("tester/summary.md", redact(checklist.paste_text(events, facts))),
        ("tester/checklist.txt", redact(checklist.checklist_text(events))),
        ("tester/events.jsonl", redact(events_text(events))),
        ("tester/environment.txt", redact("\n".join(facts.get("environment", [])) + "\n")),
    ]
    files.extend(base)

    # the instance's settings, from the folder MO2 keeps them in
    for folder in info._instance_data_dirs():
        ini = folder / "ModOrganizer.ini"
        if ini.is_file():
            try:
                files.append(("instance/ModOrganizer.ini",
                              redact(instance_settings(ini.read_text(encoding="utf-8",
                                                                     errors="replace")))))
            except OSError:
                pass
            break

    # the active profile's lists
    try:
        profile = Path(organizer.profilePath())
    except Exception:
        profile = None
    if profile is not None:
        for name in ("modlist.txt", "plugins.txt", "loadorder.txt", "archives.txt"):
            text = list_file(profile / name)
            if text is not None:
                files.append((f"profile/{name}", redact(text)))
    return files


def environment(info) -> dict:
    """The facts the paste text and environment.txt start with."""
    versions = {}
    try:
        versions = info._component_versions()
    except Exception:
        pass
    wine = wine_facts()
    try:
        windows = info._windows_facts()
    except Exception:
        windows = [f"Windows: {platform.platform()}"]
    system = windows[0].replace("Windows: ", "") if windows else platform.platform()
    if is_linux(wine):
        system = "Linux, " + ", ".join(w for w in wine if w.startswith(("Wine", "Proton")))
    lines = [f"MO2 Revamped: {versions.get('revamped') or 'unknown'}",
             f"Mod Organizer base: {versions.get('mo2', 'unknown')}",
             f"Qt: {versions.get('qt', 'unknown')}",
             f"Python: {platform.python_version()}",
             *windows, *wine]
    try:
        game = info._organizer.managedGame()
        if game is not None:
            lines.append(f"Managed game: {game.gameName()} ({game.gameShortName()}) "
                         f"{game.gameVersion()}")
    except Exception:
        pass
    for folder in info._instance_data_dirs():
        ini = folder / "ModOrganizer.ini"
        try:
            match = re.search(r"(?im)^game_edition\s*=\s*(.+)$",
                              ini.read_text(encoding="utf-8", errors="replace"))
        except OSError:
            continue
        if match:
            lines.append(f"Game store or edition: {match.group(1).strip()}")
        break
    return {
        "version": versions.get("revamped") or "unknown version",
        "system": system,
        "linux": is_linux(wine),
        "environment": lines,
    }
