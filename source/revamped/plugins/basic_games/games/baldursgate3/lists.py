"""Load orders and mod lists from outside MO2, matched against the mods of the
instance: BG3 Mod Manager's exports (baldursgate3/plugins/lists_view.py
shows them) and MO2 Revamped's own shared profiles (shared_profile.py).

The formats are BG3 Mod Manager's own (LaughingLeader/BG3ModManager,
DivinityModDataLoader.LoadOrderFromFile and MainWindowViewModel
.ExportLoadOrderToTextFileAs):
- a saved order, .json: {"Order": [{"UUID": ..., "Name": ...}, ...]}
- an exported order, .json: a list of mods, each {"UUID", "Name", "FileName",
  "Folder", "Version": {"Version", "VersionInt"}, "Author", ...}
- a text export, .txt: one line per mod, "<n>. <name> (<file>.pak) <urls>",
  or "Override <name> (<file>.pak) <urls>" for an override pak
- a spreadsheet export, .tsv: a header line "Index Name Author FileName Tags
  Dependencies URL" and one line per mod; Index is "Override" for overrides
- the game's own modsettings.lsx, which BG3 Mod Manager writes

Nothing here shows a window; reading the paks can run in a worker thread.
"""

from __future__ import annotations

import json
import re
import urllib.parse
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable, Iterable

from .paks import BASE_MODULE_UUIDS, is_builtin, is_part, scan_mod_paks
from .util import log_debug, log_info, log_warning

NEXUS_GAME = "baldursgate3"
NEXUS_SEARCH = "https://www.nexusmods.com/games/baldursgate3/mods?keyword={0}"
MODIO_SEARCH = "https://mod.io/g/baldursgate3?_q={0}"

_UUID_RE = re.compile(r"^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$", re.I)
_URL_RE = re.compile(r"https?://\S+", re.I)
_NEXUS_MOD_RE = re.compile(r"nexusmods\.com/(?:games/)?baldursgate3/mods/(\d+)", re.I)


class ListError(Exception):
    """A file that isn't a load order this module reads."""


@dataclass
class OrderEntry:
    """One mod of a load order from outside MO2."""

    name: str = ""
    uuid: str = ""
    pak: str = ""
    folder: str = ""
    urls: list[str] = field(default_factory=list)
    version64: int = 0

    def label(self) -> str:
        return self.name or self.pak or self.folder or self.uuid


def _norm(text: str) -> str:
    """A name compared loosely: case, spaces and punctuation aside."""
    return re.sub(r"[\W_]+", "", str(text or "").casefold())


# ------------------------------------------------------------------ reading


def read_order_file(path: Path) -> list[OrderEntry]:
    """The mods of a BG3 Mod Manager export (or modsettings.lsx), in load
    order. Raises ListError for a file it can't read as one."""
    try:
        data = path.read_bytes()
    except OSError as e:
        raise ListError(str(e)) from None
    text = data.decode("utf-8-sig", "replace")
    suffix = path.suffix.casefold()
    if suffix == ".json":
        entries = parse_json(text)
    elif suffix == ".tsv":
        entries = parse_tsv(text)
    elif suffix == ".txt":
        entries = parse_text(text)
    elif suffix in (".lsx", ".xml"):
        entries = parse_lsx(text)
    else:
        raise ListError(f"unknown kind of file: {path.name}")
    entries = [e for e in entries if e.uuid.casefold() not in BASE_MODULE_UUIDS]
    if not entries:
        raise ListError(f"no mods in {path.name}")
    return entries


def _version(value: Any) -> int:
    if isinstance(value, dict):
        value = value.get("VersionInt") or 0
    try:
        return max(int(value or 0), 0)
    except (TypeError, ValueError):
        return 0


def parse_json(text: str) -> list[OrderEntry]:
    try:
        data = json.loads(text)
    except ValueError as e:
        raise ListError(f"not JSON: {e}") from None
    items: Any
    if isinstance(data, dict):
        items = data.get("Order")
        if not isinstance(items, list):
            raise ListError("a JSON file without an Order list")
    elif isinstance(data, list):
        items = data
    else:
        raise ListError("not a load order")
    entries = []
    for item in items:
        if not isinstance(item, dict):
            continue
        uuid = str(item.get("UUID") or "").strip()
        entry = OrderEntry(
            name=str(item.get("Name") or "").strip(),
            uuid=uuid if _UUID_RE.match(uuid) else "",
            pak=Path(str(item.get("FileName") or "")).name,
            folder=str(item.get("Folder") or ""),
            version64=_version(item.get("Version")),
        )
        if entry.uuid or entry.name or entry.pak:
            entries.append(entry)
    return entries


# the pak's own name can have parentheses: "Mod (Mod (1).pak)"
_TEXT_LINE = re.compile(
    r"^\s*(?P<index>\d+\.|Override)\s+(?P<name>.*?)\s*"
    r"\((?P<pak>(?:[^()]|\([^()]*\))+\.pak)\)(?P<rest>.*)$",
    re.I,
)


def parse_text(text: str) -> list[OrderEntry]:
    entries = []
    for line in text.splitlines():
        match = _TEXT_LINE.match(line)
        if not match or match["index"].casefold() == "override":
            # BG3 Mod Manager's own import leaves override paks out too
            continue
        entries.append(
            OrderEntry(
                name=match["name"].strip(),
                pak=Path(match["pak"].strip()).name,
                urls=_URL_RE.findall(match["rest"]),
            )
        )
    return entries


def parse_tsv(text: str) -> list[OrderEntry]:
    lines = [line for line in text.splitlines() if line.strip()]
    if not lines:
        return []
    header = [h.strip() for h in lines[0].split("\t")]
    if "FileName" not in header:
        raise ListError("a .tsv without a FileName column")
    col = {name: i for i, name in enumerate(header)}

    def cell(row: list[str], name: str) -> str:
        i = col.get(name, -1)
        return row[i].strip() if 0 <= i < len(row) else ""

    entries = []
    for line in lines[1:]:
        row = line.split("\t")
        if cell(row, "Index").casefold() == "override":
            continue
        pak = Path(cell(row, "FileName")).name
        if not pak:
            continue
        entries.append(
            OrderEntry(
                name=cell(row, "Name"),
                pak=pak,
                urls=[u for u in cell(row, "URL").split(";") if u.strip().startswith("http")],
            )
        )
    return entries


def parse_lsx(text: str) -> list[OrderEntry]:
    from . import modsettings

    settings = modsettings.parse(text)
    return [
        OrderEntry(
            name=m.get("name") or "",
            uuid=m["uuid"],
            folder=m.get("folder") or "",
            version64=int(m.get("version64") or 0),
        )
        for m in settings.mods
        if not is_builtin(m)
    ]


# ------------------------------------------------- the instance's mods


@dataclass
class InstalledMod:
    """A mod of the instance and what identifies it."""

    name: str
    active: bool = False
    modules: list[dict[str, Any]] = field(default_factory=list)
    paks: list[str] = field(default_factory=list)
    nexus_id: int = 0
    file_id: int = 0
    nexus_game: str = ""
    installation_file: str = ""
    url: str = ""
    version: str = ""
    comments: str = ""

    @property
    def uuids(self) -> set[str]:
        return {m["uuid"].casefold() for m in self.modules}

    @property
    def modio_ids(self) -> set[int]:
        return {int(m.get("publish_handle") or 0) for m in self.modules} - {0}

    def is_modio(self) -> bool:
        """From the game's mod manager: its comments say mod.io (as
        after_game writes them, in any language) or its page is on mod.io,
        and it isn't a Nexus mod. Not by the paks' PublishHandle: nearly
        every pak has one, Nexus mods included."""
        if self.nexus_id > 0:
            return False
        return "mod.io/" in self.url.casefold() or self.comments.strip().casefold().startswith("mod.io")


def read_meta_ini(mod_folder: Path, downloads: Path | None = None) -> dict[str, Any]:
    """What MO2 keeps of a mod's origin in its meta.ini: the Nexus mod and
    file ids (the file id from [installedFiles], else from the download's
    .meta), the archive it came from, its page and its version."""
    from PyQt6.QtCore import QSettings

    found: dict[str, Any] = {"modid": 0, "fileid": 0, "game": "", "file": "", "url": "", "version": "", "comments": ""}
    path = mod_folder / "meta.ini"
    if not path.is_file():
        return found
    meta = QSettings(str(path), QSettings.Format.IniFormat)

    def number(value: Any) -> int:
        try:
            return max(int(str(value or 0)), 0)
        except ValueError:
            return 0

    found["modid"] = number(meta.value("modid"))
    found["game"] = str(meta.value("gameName") or "")
    found["file"] = str(meta.value("installationFile") or "")
    found["url"] = str(meta.value("url") or "")
    found["version"] = str(meta.value("version") or "")
    comments = meta.value("comments") or ""
    # an unquoted comma makes QSettings read a list
    found["comments"] = ", ".join(map(str, comments)) if isinstance(comments, list) else str(comments)
    size = meta.beginReadArray("installedFiles")
    for i in range(size):
        meta.setArrayIndex(i)
        if number(meta.value("modid")) == found["modid"] and number(meta.value("fileid")):
            found["fileid"] = number(meta.value("fileid"))
    meta.endArray()
    if not found["fileid"] and found["file"] and downloads is not None:
        archive = Path(found["file"])
        archive = archive if archive.is_absolute() else downloads / archive
        sidecar = archive.with_name(archive.name + ".meta")
        if sidecar.is_file():
            dl = QSettings(str(sidecar), QSettings.Format.IniFormat)
            if number(dl.value("modID")) in (0, found["modid"]):
                found["fileid"] = number(dl.value("fileID"))
    return found


def instance_mods(organizer) -> tuple[list[tuple[str, Path, bool]], Path | None]:
    """(name, folder, active) of every mod (separators and Overwrite aside)
    in MO2's priority order, and the downloads folder. Asked on MO2's
    thread: its mod list isn't read from a worker thread."""
    import mobase

    modlist = organizer.modList()
    try:
        downloads: Path | None = Path(organizer.downloadsPath())
    except Exception:  # noqa: BLE001 - a .meta beside the archive is only a fallback
        downloads = None
    mods = []
    for name in modlist.allModsByProfilePriority():
        mod = modlist.getMod(name)
        if mod is None or mod.isSeparator() or mod.isForeign() or mod.isOverwrite():
            continue
        active = bool(modlist.state(name) & mobase.ModState.ACTIVE)
        mods.append((name, Path(mod.absolutePath()), active))
    return mods, downloads


def installed_mods(
    organizer,
    cache,
    divine: Callable | None = None,
    canceled: Callable[[], bool] = lambda: False,
    progress: Callable[[int], None] = lambda done: None,
) -> list[InstalledMod]:
    """instance_mods and read_installed together, all on this thread."""
    mods, downloads = instance_mods(organizer)
    return read_installed(mods, downloads, cache, divine, canceled, progress)


def read_installed(
    mods: list[tuple[str, Path, bool]],
    downloads: Path | None,
    cache,
    divine: Callable | None = None,
    canceled: Callable[[], bool] = lambda: False,
    progress: Callable[[int], None] = lambda done: None,
) -> list[InstalledMod]:
    """Each mod with the modules its paks hold and its meta.ini's origin.
    Paks come from the cache when it knows them. Only files are read: this
    runs in a worker thread."""
    found: list[InstalledMod] = []
    for index, (name, folder, active) in enumerate(mods):
        if canceled():
            break
        item = InstalledMod(name, active=active)
        for pak in scan_mod_paks(folder):
            if is_part(pak):
                continue
            item.paks.append(pak.name)
            try:
                info = cache.info(pak, divine)
            except Exception as e:  # noqa: BLE001 - this pak is left out
                info = cache.stale(pak) or {}
                if not info:
                    log_debug(f"{name}: {pak.name} couldn't be read ({e})")
            module = info.get("module")
            if module and module.get("uuid") and module["uuid"].casefold() not in BASE_MODULE_UUIDS:
                item.modules.append(module)
        meta = read_meta_ini(folder, downloads)
        item.nexus_id, item.file_id = meta["modid"], meta["fileid"]
        item.nexus_game, item.installation_file = meta["game"], meta["file"]
        item.url, item.version, item.comments = meta["url"], meta["version"], meta["comments"]
        found.append(item)
        progress(index + 1)
    try:
        cache.save()
    except Exception as e:  # noqa: BLE001
        log_warning(f"couldn't save the pak cache: {e}")
    return found


# ----------------------------------------------------------------- matching


@dataclass
class Match:
    entry: OrderEntry
    mod: str | None = None
    how: str = ""  # "uuid", "pak", "name", "" when missing


def match_entries(entries: Iterable[OrderEntry], installed: list[InstalledMod]) -> list[Match]:
    """Each entry's mod: by the module's UUID, then by the pak's file name,
    then by the name (the module's or the mod's). Of two mods that fit, the
    active one, then the higher priority one, wins."""
    by_uuid: dict[str, InstalledMod] = {}
    by_pak: dict[str, InstalledMod] = {}
    by_name: dict[str, InstalledMod] = {}

    def better(old: InstalledMod | None, new: InstalledMod) -> bool:
        return old is None or (new.active or not old.active)

    for mod in installed:
        for uuid in mod.uuids:
            if better(by_uuid.get(uuid), mod):
                by_uuid[uuid] = mod
        for pak in mod.paks:
            if better(by_pak.get(pak.casefold()), mod):
                by_pak[pak.casefold()] = mod
        for name in [mod.name] + [m.get("name") or "" for m in mod.modules]:
            key = _norm(name)
            if key and better(by_name.get(key), mod):
                by_name[key] = mod
    out = []
    for entry in entries:
        mod, how = None, ""
        if entry.uuid and entry.uuid.casefold() in by_uuid:
            mod, how = by_uuid[entry.uuid.casefold()], "uuid"
        elif entry.pak and entry.pak.casefold() in by_pak:
            mod, how = by_pak[entry.pak.casefold()], "pak"
        else:
            for name in (entry.name, entry.folder, Path(entry.pak).stem):
                if _norm(name) and _norm(name) in by_name:
                    mod, how = by_name[_norm(name)], "name"
                    break
        out.append(Match(entry, mod.name if mod else None, how))
    return out


def search_links(name: str, urls: Iterable[str] = ()) -> list[tuple[str, str]]:
    """(label, address) to find a missing mod: the pages the list gave, else
    a search on Nexus Mods and on mod.io."""
    links = []
    for url in urls:
        url = url.strip()
        if not url.startswith(("http://", "https://")):
            continue
        low = url.casefold()
        label = "Nexus Mods" if "nexusmods.com" in low else "mod.io" if "mod.io" in low else "GitHub" if "github.com" in low else "Web"
        links.append((label, url))
    if name and not links:
        q = urllib.parse.quote(name)
        links.append(("Nexus Mods", NEXUS_SEARCH.format(q)))
        links.append(("mod.io", MODIO_SEARCH.format(q)))
    return links


def nexus_id_in(urls: Iterable[str]) -> int:
    for url in urls:
        match = _NEXUS_MOD_RE.search(url)
        if match:
            return int(match[1])
    return 0


# ---------------------------------------------------------- applying an order


def ordered_mods(matches: Iterable[Match]) -> list[str]:
    """The matched mods in the list's order, each once (a mod with two
    modules takes its first one's place)."""
    seen: set[str] = set()
    out = []
    for m in matches:
        if m.mod and m.mod not in seen:
            seen.add(m.mod)
            out.append(m.mod)
    return out


def desired_order(current: list[str], wanted: list[str]) -> list[str]:
    """MO2's whole list with the wanted mods, in the wanted order, in the
    places they hold now; every other mod keeps its place."""
    wanted_set = set(wanted)
    wanted = [w for w in wanted if w in set(current)]
    queue = iter(wanted)
    return [next(queue) if name in wanted_set else name for name in current]


def apply_order(
    modlist,
    wanted: list[str],
    activate: bool = True,
    turn_off: Iterable[str] = (),
) -> dict[str, int]:
    """Puts the wanted mods in MO2's list in that order (lowest priority
    first: the first loads first), activates them and turns off turn_off.
    Returns how many mods moved, were activated and were turned off."""
    import mobase

    wanted_set = set(wanted)
    current = list(modlist.allModsByProfilePriority())
    target = desired_order(current, wanted)
    slots = [modlist.priority(name) for name in current]
    before = {name: i for i, name in enumerate(current)}
    # from the top of the list down: each mod goes to its place, the mods
    # below it shift by one, the ones already placed never move again
    for index, name in enumerate(target):
        if current[index] == name:
            continue
        modlist.setPriority(name, slots[index])
        current = list(modlist.allModsByProfilePriority())
    moved = sum(1 for i, name in enumerate(current) if name in wanted_set and before.get(name) != i)
    activated = turned_off = 0
    if activate:
        for name in wanted:
            if not modlist.state(name) & mobase.ModState.ACTIVE:
                if modlist.setActive(name, True):
                    activated += 1
    for name in turn_off:
        if name in wanted_set:
            continue
        if modlist.state(name) & mobase.ModState.ACTIVE and modlist.setActive(name, False):
            turned_off += 1
    log_info(f"load order applied: {moved} mods moved, {activated} activated, {turned_off} turned off")
    return {"moved": moved, "activated": activated, "turned_off": turned_off}


def paks_not_listed(installed: list[InstalledMod], wanted: Iterable[str]) -> list[str]:
    """The active mods with modules that the list doesn't have: what "turn
    off the others" turns off. Mods without modules (the Script Extender,
    loose files, native mods) are never in a BG3 Mod Manager list and stay."""
    wanted = set(wanted)
    return [m.name for m in installed if m.active and m.modules and m.name not in wanted]
