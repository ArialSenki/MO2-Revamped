"""Shared profiles: a Baldur's Gate 3 profile's active mods, where each one
comes from and the load order, in one JSON file another MO2 Revamped user
imports (a small collection). The format is described in
shared_profile_format.md, next to this file.

Export and the import's planning show no window and can be tested alone;
plugins/lists_view.py asks the user and shows the result.
"""

from __future__ import annotations

import http.client
import json
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable

from .lists import InstalledMod, OrderEntry, _norm, match_entries
from .paks import version64_text
from .util import log_info, log_warning, write_atomically

FORMAT = "mo2r-bg3-profile"
FORMAT_VERSION = 1
NEXUS_GAME = "baldursgate3"
NEXUS_MOD_URL = "https://www.nexusmods.com/baldursgate3/mods/{0}"
NEXUS_FILE_URL = "https://www.nexusmods.com/baldursgate3/mods/{0}?tab=files&file_id={1}"
DOWNLOAD_TIMEOUT = 60


class ProfileError(Exception):
    """A file that isn't a shared profile this version reads."""


# ------------------------------------------------------------------- export


def source_of(mod: InstalledMod) -> dict[str, Any]:
    """Where a mod comes from: Nexus Mods (its meta.ini's mod and file ids),
    mod.io (its pak's PublishHandle, or a mod.io page) or by hand (its page,
    when it has one)."""
    if mod.nexus_id > 0 and (not mod.nexus_game or mod.nexus_game.casefold() in (NEXUS_GAME, "bg3")):
        source: dict[str, Any] = {"type": "nexus", "mod_id": mod.nexus_id}
        if mod.file_id > 0:
            source["file_id"] = mod.file_id
        source["url"] = NEXUS_MOD_URL.format(mod.nexus_id)
        return source
    if mod.is_modio():
        source = {"type": "modio", "mod_id": min(mod.modio_ids) if mod.modio_ids else 0}
        if "mod.io/" in mod.url.casefold():
            source["url"] = mod.url
        return source
    source = {"type": "manual"}
    if mod.url:
        source["url"] = mod.url
    return source


def export_profile(
    installed: list[InstalledMod],
    load_order: list[dict[str, Any]],
    profile_name: str = "",
    game_version: str = "",
) -> dict[str, Any]:
    """The shared profile of the active mods, in MO2's priority order, and
    the modules in the order the game will load them."""
    mods = []
    for mod in installed:
        if not mod.active:
            continue
        entry: dict[str, Any] = {"name": mod.name}
        if mod.version:
            entry["version"] = mod.version
        entry["modules"] = [
            {
                "uuid": m["uuid"],
                "name": m.get("name") or "",
                "folder": m.get("folder") or "",
                "version": version64_text(int(m.get("version64") or 0)),
                "version64": int(m.get("version64") or 0),
            }
            for m in mod.modules
        ]
        entry["source"] = source_of(mod)
        mods.append(entry)
    return {
        "format": FORMAT,
        "format_version": FORMAT_VERSION,
        "game": NEXUS_GAME,
        "name": profile_name,
        "created": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "created_by": "MO2 Revamped",
        "game_version": game_version,
        "mods": mods,
        "load_order": [
            {"uuid": m["uuid"], "name": m.get("name") or "", "mod": m.get("mod") or ""}
            for m in load_order
        ],
    }


def write_profile(path: Path, data: dict[str, Any]) -> None:
    text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
    write_atomically(path, text.encode("utf-8"))
    log_info(f"shared profile written to {path}: {len(data.get('mods') or [])} mods")


# ------------------------------------------------------------------ reading


def read_profile(path: Path) -> dict[str, Any]:
    """A shared profile, checked; raises ProfileError."""
    try:
        data = json.loads(path.read_bytes().decode("utf-8-sig"))
    except (OSError, ValueError) as e:
        raise ProfileError(str(e)) from None
    return check_profile(data)


def check_profile(data: Any) -> dict[str, Any]:
    if not isinstance(data, dict) or data.get("format") != FORMAT:
        raise ProfileError("not a shared Baldur's Gate 3 profile")
    try:
        version = int(data.get("format_version") or 0)
    except (TypeError, ValueError):
        version = 0
    if version < 1 or version > FORMAT_VERSION:
        raise ProfileError(f"format version {data.get('format_version')} is not supported")
    if str(data.get("game") or NEXUS_GAME).casefold() != NEXUS_GAME:
        raise ProfileError(f"a profile of another game: {data.get('game')}")
    mods = data.get("mods")
    if not isinstance(mods, list):
        raise ProfileError("no mods list")
    clean = []
    for mod in mods:
        if not isinstance(mod, dict) or not str(mod.get("name") or "").strip():
            continue
        source = mod.get("source") if isinstance(mod.get("source"), dict) else {}
        modules = [
            m for m in mod.get("modules") or [] if isinstance(m, dict) and str(m.get("uuid") or "").strip()
        ]
        clean.append(dict(mod, name=str(mod["name"]).strip(), source=source, modules=modules))
    data = dict(data, mods=clean)
    if not isinstance(data.get("load_order"), list):
        data["load_order"] = []
    return data


def _int(value: Any) -> int:
    try:
        return max(int(value or 0), 0)
    except (TypeError, ValueError):
        return 0


# ---------------------------------------------------------- import planning


@dataclass
class ImportItem:
    """One mod of a shared profile and what the import does with it."""

    name: str
    source: dict[str, Any]
    modules: list[dict[str, Any]] = field(default_factory=list)
    installed: str | None = None  # the instance's mod it is
    action: str = ""  # "use", "nexus", "modio", "manual"
    note: str = ""

    @property
    def kind(self) -> str:
        return str(self.source.get("type") or "manual")

    @property
    def nexus_id(self) -> int:
        return _int(self.source.get("mod_id")) if self.kind == "nexus" else 0

    @property
    def file_id(self) -> int:
        return _int(self.source.get("file_id")) if self.kind == "nexus" else 0

    @property
    def modio_id(self) -> int:
        return _int(self.source.get("mod_id")) if self.kind == "modio" else 0

    def page(self) -> str:
        if self.kind == "nexus" and self.nexus_id:
            if self.file_id:
                return NEXUS_FILE_URL.format(self.nexus_id, self.file_id)
            return NEXUS_MOD_URL.format(self.nexus_id)
        url = str(self.source.get("url") or "")
        return url if url.startswith(("http://", "https://")) else ""


def plan_import(data: dict[str, Any], installed: list[InstalledMod], modio_key: str = "") -> list[ImportItem]:
    """What to do with each mod: use the instance's mod that is it (by a
    module's UUID, its Nexus id, its mod.io id or its name), download it from
    Nexus Mods (with its file id) or mod.io (with the user's key), or leave
    it to the user."""
    by_nexus = {m.nexus_id: m for m in installed if m.nexus_id}
    by_modio: dict[int, InstalledMod] = {}
    for m in installed:
        for i in m.modio_ids:
            by_modio.setdefault(i, m)
    items = []
    for mod in data["mods"]:
        item = ImportItem(mod["name"], mod.get("source") or {}, mod.get("modules") or [])
        found: str | None = None
        for module in item.modules:
            match = match_entries(
                [OrderEntry(name="", uuid=str(module.get("uuid") or ""))], installed
            )[0]
            if match.mod:
                found = match.mod
                break
        if found is None and item.nexus_id and item.nexus_id in by_nexus:
            found = by_nexus[item.nexus_id].name
        if found is None and item.modio_id and item.modio_id in by_modio:
            found = by_modio[item.modio_id].name
        if found is None:
            names = [item.name] + [m.get("name") or "" for m in item.modules]
            for other in installed:
                if any(_norm(n) and _norm(n) == _norm(other.name) for n in names):
                    found = other.name
                    break
        if found is not None:
            item.installed, item.action = found, "use"
        elif item.kind == "nexus" and item.nexus_id and item.file_id:
            item.action = "nexus"
        elif item.kind == "modio" and modio_key.strip():
            item.action = "modio"
        else:
            item.action = "manual"
            if item.kind == "nexus":
                item.note = "no file id"
            elif item.kind == "modio":
                item.note = "no mod.io key"
        items.append(item)
    return items


def order_after_import(items: list[ImportItem]) -> list[str]:
    """The instance's mods in the profile's order, each once."""
    seen: set[str] = set()
    out = []
    for item in items:
        if item.installed and item.installed not in seen:
            seen.add(item.installed)
            out.append(item.installed)
    return out


# ------------------------------------------------------------------- mod.io


class NeedsOAuth(Exception):
    """mod.io refused the download to an API key (the game or the mod asks
    for a signed-in user)."""


def modio_file(client, mod_id: int, name: str = "") -> dict[str, Any]:
    """The mod's current file on mod.io: {"id", "name", "url", "size",
    "mod_id", "page"}, the mod found by its name, else by mod_id. Raises
    ModIoError or NeedsOAuth."""
    from .modio import ModIoError

    data = None
    # by its name first: a pak's PublishHandle isn't its mod.io id (mod.io
    # answers 404 for it), only the id an earlier lookup gave is
    if name.strip():
        try:
            found = client._call(f"/games/{client.game_id()}/mods", _q=name.strip(), _limit=20)
        except ModIoError as e:
            if e.code in (401, 403):
                raise NeedsOAuth(str(e)) from None
            if e.code != 404:
                raise
            found = {}
        wanted = name.strip().casefold()
        data = next(
            (d for d in found.get("data") or [] if str(d.get("name") or "").strip().casefold() == wanted),
            None,
        )
    if data is None and mod_id > 0:
        try:
            data = client._call(f"/games/{client.game_id()}/mods/{int(mod_id)}")
        except ModIoError as e:
            if e.code in (401, 403):
                raise NeedsOAuth(str(e)) from None
            if e.code != 404:
                raise
    if not data:
        raise ModIoError(f"mod.io doesn't know {name or mod_id}", 404)
    modfile = data.get("modfile") or {}
    download = modfile.get("download") or {}
    url = str(download.get("binary_url") or "")
    if not url:
        raise NeedsOAuth(f"mod.io gives no download for {name or mod_id}")
    return {
        "id": int(modfile.get("id") or 0),
        "name": str(modfile.get("filename") or f"modio-{data.get('id')}.zip"),
        "url": url,
        "size": int(modfile.get("filesize") or 0),
        "mod_id": int(data.get("id") or 0),
        "page": str(data.get("profile_url") or ""),
        "title": str(data.get("name") or name),
    }


def _safe_file_name(name: str) -> str:
    from .after_game import clean_mod_name

    return clean_mod_name(Path(name).name) or "modio-download.zip"


def download_file(
    url: str,
    dest: Path,
    progress: Callable[[int, int], None] = lambda done, total: None,
    canceled: Callable[[], bool] = lambda: False,
    opener: Callable[..., Any] | None = None,
) -> Path:
    """The file at url into dest (whole, then renamed). Raises NeedsOAuth
    when the server wants a signed-in user, OSError otherwise. The address
    is never logged: mod.io's can carry a one-time hash."""
    opener = opener or urllib.request.urlopen
    request = urllib.request.Request(url, headers={"User-Agent": "MO2-Revamped"})
    part = dest.with_name(dest.name + ".part")
    try:
        with opener(request, timeout=DOWNLOAD_TIMEOUT) as response:
            total = int(response.headers.get("Content-Length") or 0) if getattr(response, "headers", None) else 0
            done = 0
            dest.parent.mkdir(parents=True, exist_ok=True)
            with open(part, "wb") as out:
                while True:
                    if canceled():
                        raise InterruptedError("canceled")
                    chunk = response.read(1 << 16)
                    if not chunk:
                        break
                    out.write(chunk)
                    done += len(chunk)
                    progress(done, total)
        if total and done != total:
            # a connection cut short ends like a whole file
            raise OSError(f"the download stopped at {done} of {total} bytes")
        part.replace(dest)
        return dest
    except urllib.error.HTTPError as e:
        if e.code in (401, 403):
            raise NeedsOAuth(f"the download server answered {e.code}") from None
        raise OSError(f"the download server answered {e.code}") from None
    except urllib.error.URLError as e:
        raise OSError(f"the download server couldn't be reached: {type(e.reason).__name__}") from None
    except http.client.HTTPException as e:
        raise OSError(f"the download failed: {type(e).__name__}") from None
    finally:
        try:
            part.unlink()
        except OSError:
            pass


def download_modio(
    items: list[ImportItem],
    key: str,
    downloads: Path,
    fetch=None,
    opener=None,
    progress: Callable[[str], None] = lambda name: None,
    canceled: Callable[[], bool] = lambda: False,
) -> list[tuple[ImportItem, Path]]:
    """Downloads the "modio" items into MO2's downloads folder with the
    user's key. An item that can't be downloaded becomes "manual" with the
    reason in its note. Returns (item, archive) for each one downloaded."""
    from .modio import ModIo, ModIoError

    client = ModIo(key, fetch)
    got = []
    for item in items:
        if item.action != "modio":
            continue
        if canceled():
            item.action, item.note = "manual", "canceled"
            continue
        progress(item.name)
        try:
            names = [str(m.get("name") or "") for m in item.modules if str(m.get("name") or "").strip()]
            info = modio_file(client, item.modio_id, names[0] if names else item.name)
            if info["page"] and not item.source.get("url"):
                item.source["url"] = info["page"]
            archive = downloads / _safe_file_name(info["name"])
            if archive.exists():
                stem, suffix = archive.stem, archive.suffix
                archive = downloads / f"{stem}-{info['id'] or item.modio_id}{suffix}"
            if not archive.exists():
                download_file(info["url"], archive, canceled=canceled, opener=opener)
            got.append((item, archive))
        except NeedsOAuth:
            item.action, item.note = "manual", "oauth"
            log_warning(f"mod.io wants a signed-in user to download {item.name}")
        except InterruptedError:
            item.action, item.note = "manual", "canceled"
        except (ModIoError, OSError, KeyError, TypeError, ValueError) as e:
            item.action, item.note = "manual", "failed"
            log_warning(f"couldn't download {item.name} from mod.io: {e}")
            if isinstance(e, ModIoError) and ("reached" in str(e) or "know the game" in str(e)):
                for rest in items:
                    if rest.action == "modio" and rest is not item:
                        rest.action, rest.note = "manual", "failed"
                break
    return got


# ---------------------------------------------------- an import in progress


class PendingImport:
    """A shared profile's import while MO2 downloads its Nexus mods. MO2
    numbers a Nexus download only once Nexus answers, so a finished download
    is known by the mod and file ids MO2 keeps beside its archive (.meta).
    Each one is installed; once none is left the profile's order is applied
    again (plugins/lists_view.py connects this to MO2)."""

    def __init__(self, items: list[ImportItem], turn_off: list[str] | None = None):
        self.items = items
        self.turn_off = list(turn_off or [])
        self.waiting: dict[tuple[int, int], ImportItem] = {
            (i.nexus_id, i.file_id): i for i in items if i.action == "nexus"
        }
        self.installed_now: list[str] = []

    def done(self) -> bool:
        return not self.waiting

    def item_for(self, mod_id: int, file_id: int) -> ImportItem | None:
        return self.waiting.get((int(mod_id or 0), int(file_id or 0)))

    def installed(self, item: ImportItem, mod_name: str | None) -> None:
        self.waiting.pop((item.nexus_id, item.file_id), None)
        if mod_name:
            item.installed, item.action, item.note = mod_name, "use", ""
            self.installed_now.append(mod_name)
        else:
            item.action, item.note = "manual", "not installed"

    def failed(self, item: ImportItem) -> None:
        self.waiting.pop((item.nexus_id, item.file_id), None)
        item.action, item.note = "manual", "download failed"


def download_ids(archive: Path) -> tuple[int, int]:
    """The Nexus mod and file ids MO2 keeps in a download's .meta."""
    from PyQt6.QtCore import QSettings

    sidecar = archive.with_name(archive.name + ".meta")
    if not sidecar.is_file():
        return 0, 0
    meta = QSettings(str(sidecar), QSettings.Format.IniFormat)
    return _int(meta.value("modID")), _int(meta.value("fileID"))


def summary_counts(items: list[ImportItem]) -> dict[str, int]:
    counts: dict[str, int] = {"use": 0, "nexus": 0, "modio": 0, "manual": 0}
    for item in items:
        counts[item.action] = counts.get(item.action, 0) + 1
    return counts
