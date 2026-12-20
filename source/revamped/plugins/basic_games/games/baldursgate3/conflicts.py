"""Pak conflicts: the files two or more active mods' paks hold under the same
path inside the pak, and which one the game uses.

The game reads every pak into one virtual tree; of two paks with the same
file, the one that loads later wins. Here that is:
- the modules in the load order MO2 writes (lowest first, after the sort by
  dependencies), then
- the paks without a module of their own (overrides), which the game loads
  whatever the load order says, after the modules, by file name (the order
  the game finds them in its Mods folder).

The file lists come from each pak's index (lspk, a few milliseconds a pak)
and are kept in their own cache file, keyed by path, size and time like the
pak cache, so a check with nothing new reads no pak. It is a separate file
because the lists are big (a texture pak has thousands of files) and only
this check needs them.
"""

from __future__ import annotations

import json
import os
import threading
from pathlib import Path
from typing import Any, Iterable

from . import lspk
from .util import log_warning, write_atomically

# 2: version 1 also kept as unreadable the paks another program had open
CACHE_VERSION = 2

# not content: every module has its own, and the game never mixes them
_ignored_names = {"meta.lsx"}


def _stamp(path: Path) -> tuple[int, int] | None:
    try:
        st = path.stat()
    except OSError:
        return None
    return st.st_size, st.st_mtime_ns


class FileListCache:
    """pak path -> the paths inside it, while the pak keeps its size
    and time. A pak this reader doesn't know (it needs LSLib) or can't read
    gives None and is left out of the check."""

    def __init__(self, file: Path):
        self.file = file
        self._lock = threading.Lock()
        # one save at a time: the load order window's worker and MO2's refresh
        # (archiveContents) both save, through the same .part file
        self._save_lock = threading.Lock()
        self._entries: dict[str, dict[str, Any]] | None = None
        self._dirty = False
        # pak -> its stamp when Windows didn't let it be read (an antivirus or
        # LSLib had it open): not for the file, files() tries it again
        self._locked: dict[str, tuple[int, int]] = {}

    def _load(self) -> dict[str, dict[str, Any]]:
        if self._entries is None:
            entries: dict[str, dict[str, Any]] = {}
            try:
                raw = json.loads(self.file.read_text(encoding="utf-8"))
                if raw.get("version") == CACHE_VERSION and isinstance(raw.get("paks"), dict):
                    entries = raw["paks"]
            except (OSError, ValueError, AttributeError):
                pass
            self._entries = entries
        return self._entries

    @staticmethod
    def key(path: Path) -> str:
        return os.path.normcase(os.path.abspath(path))

    def files(self, path: Path) -> list[str] | None:
        stamp = _stamp(path)
        if stamp is None:
            return None
        key = self.key(path)
        with self._lock:
            entry = self._load().get(key)
        if entry is not None and (entry.get("size"), entry.get("mtime")) == stamp:
            return entry.get("files")
        try:
            names = lspk.Package(path).names
        except (OSError, MemoryError):
            with self._lock:
                self._locked[key] = stamp
            return None
        except (lspk.Unsupported, ValueError, OverflowError):
            names = None
        files = None
        if names is not None:
            # the names as the pak has them (MO2's Conflicts tab shows them),
            # one per path whatever its case
            by_fold: dict[str, str] = {}
            for name in names:
                name = name.replace("\\", "/")
                if name.rsplit("/", 1)[-1].casefold() not in _ignored_names:
                    by_fold.setdefault(name.casefold(), name)
            files = sorted(by_fold.values(), key=str.casefold)
        with self._lock:
            self._load()[key] = {"size": stamp[0], "mtime": stamp[1], "files": files}
            self._dirty = True
        return files

    def known(self, path: Path) -> tuple[bool, list[str] | None]:
        """(whether the cache knows the pak as it is now, its files): never
        reads the pak."""
        stamp = _stamp(path)
        if stamp is None:
            return True, None
        with self._lock:
            entry = self._load().get(self.key(path))
            locked = self._locked.get(self.key(path))
        if entry is not None and (entry.get("size"), entry.get("mtime")) == stamp:
            return True, entry.get("files")
        # a locked one counts as known, or every refresh would read it again
        return locked == stamp, None

    def save(self) -> None:
        with self._save_lock:
            self._save()

    def _save(self) -> None:
        # only the copy under the lock: the checks of every pak and the
        # encoding (big, with texture paks) would keep MO2's refresh
        # (archiveContents, known()) waiting
        with self._lock:
            if not self._dirty or self._entries is None:
                return
            snapshot = dict(self._entries)
            self._dirty = False
        gone = [k for k in snapshot if not os.path.exists(k)]
        for k in gone:
            del snapshot[k]
        data = json.dumps(
            {"version": CACHE_VERSION, "paks": snapshot}, ensure_ascii=False, separators=(",", ":")
        ).encode("utf-8")
        if gone:
            with self._lock:
                for k in gone:
                    # unless it was read again meanwhile
                    if k in self._entries and not os.path.exists(k):
                        del self._entries[k]
        try:
            write_atomically(self.file, data)
        except OSError as e:
            log_warning(f"couldn't save the pak file list cache {self.file}: {e}")


class PakConflicts:
    """What load_order_paks found, by mod and by file."""

    def __init__(self) -> None:
        # folded path -> [(mod, pak name)] in load order; the last one wins
        self.files: dict[str, list[tuple[str, str]]] = {}
        # mod -> {other mod: files it wins over the other}
        self.wins: dict[str, dict[str, int]] = {}
        # mod -> {other mod: files the other wins over it}
        self.loses: dict[str, dict[str, int]] = {}
        self.unread: list[tuple[str, str]] = []  # (mod, pak) left out

    def rows(self) -> list[tuple[str, str, list[str]]]:
        """(file, winning mod, the mods it wins over) for each file in two
        or more mods' paks, by path."""
        out = []
        for path in sorted(self.files):
            owners = self.files[path]
            mods = _unique(m for m, _ in owners)
            if len(mods) < 2:
                continue
            winner = owners[-1][0]
            out.append((path, winner, [m for m in mods if m != winner]))
        return out

    def of_mod(self, mod: str) -> tuple[dict[str, int], dict[str, int]]:
        """(the mods it wins over, the mods that win over it), with the
        number of files each time."""
        return self.wins.get(mod, {}), self.loses.get(mod, {})


def _unique(items: Iterable[str]) -> list[str]:
    seen: dict[str, None] = {}
    for item in items:
        seen.setdefault(item, None)
    return list(seen)


def find_conflicts(paks: list[tuple[str, Path]], cache: FileListCache) -> PakConflicts:
    """paks: (mod, pak) in the order the game loads them (the last wins).
    Two paks of one mod never count as a conflict between mods."""
    result = PakConflicts()
    for mod, pak in paks:
        files = cache.files(pak)
        if files is None:
            result.unread.append((mod, pak.name))
            continue
        for path in files:
            result.files.setdefault(path.casefold(), []).append((mod, pak.name))
    for path, owners in result.files.items():
        mods = _unique(m for m, _ in owners)
        if len(mods) < 2:
            continue
        # the later a mod's last pak with the file, the more it wins
        last = {m: i for i, (m, _) in enumerate(owners)}
        ranked = sorted(mods, key=last.__getitem__)
        for i, loser in enumerate(ranked):
            for winner in ranked[i + 1 :]:
                w = result.wins.setdefault(winner, {})
                w[loser] = w.get(loser, 0) + 1
                lo = result.loses.setdefault(loser, {})
                lo[winner] = lo.get(winner, 0) + 1
    return result


def load_order_paks(plan, entries) -> list[tuple[str, Path]]:
    """(mod, pak path) in the order the game loads them: the plan's modules,
    then each mod's overrides by file name."""
    by_mod = {e.name: e for e in entries}

    def path_of(mod: str, pak_name: str) -> Path | None:
        entry = by_mod.get(mod)
        if entry is None:
            return None
        return next((p for p in entry.paks if p.name == pak_name), None)

    out: list[tuple[str, Path]] = []
    for module in plan.modules:
        path = path_of(module.get("mod") or "", module.get("pak") or "")
        if path is not None:
            out.append((module["mod"], path))
    overrides = []
    for entry in entries:
        for pak_name in entry.overrides:
            path = path_of(entry.name, pak_name)
            if path is not None:
                overrides.append((pak_name.casefold(), entry.name, path))
    out.extend((mod, path) for _, mod, path in sorted(overrides, key=lambda o: o[0]))
    return out


def paks_now(game) -> list[tuple[str, Path]] | None:
    """(mod, pak) of the active mods in the order the game loads them, from
    what the pak cache knows (a pak it doesn't know yet is left out). On the
    interface's thread: it asks MO2 for the mod list. None on an error."""
    from . import loadorder

    try:
        mods = [(m.name(), Path(m.absolutePath())) for m in game.active_mods()]
        entries = loadorder.read_mods(mods, game.launch().cache, None, cached_only=True)
        return load_order_paks(loadorder.make_plan(entries, None), entries)
    except Exception as e:  # noqa: BLE001 - never break the window
        log_warning(f"Baldur's Gate 3 pak conflicts couldn't be worked out: {e}")
        return None


def conflicts_of(paks: list[tuple[str, Path]], cache: FileListCache) -> PakConflicts | None:
    """find_conflicts, then the cache saved; reads the file lists it hasn't
    got, so it can run in a worker thread (it touches nothing of MO2's)."""
    try:
        result = find_conflicts(paks, cache)
        cache.save()
    except Exception as e:  # noqa: BLE001 - never break the window
        log_warning(f"Baldur's Gate 3 pak conflicts couldn't be worked out: {e}")
        return None
    return result


_reading: dict[int, threading.Thread] = {}


def _read_later(
    cache: FileListCache,
    paks: list[Path],
    launch: Any = None,
    unread: list[Path] | None = None,
    on_done: Any = None,
) -> None:
    """What MO2's refresh didn't have, read in a thread of their own (one at
    a time per cache): the file lists of paks, and first the metadata of the
    paks the pak cache doesn't know yet (unread, through launch's cache).
    Then on_done() (from that thread) if anything was read, so MO2 refreshes
    once more and the conflicts show without waiting for the next refresh.
    A pak that can't be read is remembered as such, so this never loops."""
    running = _reading.get(id(cache))
    if running is not None and running.is_alive():
        return
    unread = list(unread or ())

    def read() -> None:
        done = False
        if unread and launch is not None:
            from .launch import _read_paks

            todo = [p for p in unread if launch.cache.get(p) is None]
            if todo:
                _read_paks(launch.cache, todo, launch._unreadable)
                done = True
            for pak in unread:
                if launch.cache.get(pak) is not None:
                    paks.append(pak)
        for pak in paks:
            if cache.known(pak)[0]:
                continue
            try:
                cache.files(pak)
                done = True
            except Exception:  # noqa: BLE001 - left out again next time
                pass
        cache.save()
        if done and on_done is not None:
            try:
                on_done()
            except Exception as e:  # noqa: BLE001 - only a refresh is lost
                log_warning(f"couldn't ask MO2 to show the paks just read: {e}")

    thread = threading.Thread(target=read, daemon=True, name="BG3 pak file lists")
    _reading[id(cache)] = thread
    thread.start()


def data_moves(mod: str, modpath: Path, map_root: bool) -> list[dict[str, str]]:
    """The mod's loose folders the BG3 mapper (mapper.map_data_folders) puts
    in <game>/Data, as moves for MO2's file structure: there the files sit
    where the mod has them, and a top-level Public/ would never meet the
    paks' files (Data/Public/...) or another mod's Data/Public/. Data/ itself
    is already in place."""
    from .loadorder import is_workspace
    from .mapper import _mod_root_folders, _top_level_data_folders
    from .util import subfolders

    out: list[dict[str, str]] = []

    def move(folder: str, to: str) -> None:
        out.append({"mod": mod, "folder": folder, "to": to})

    for entry in subfolders(modpath):
        name = entry.name.casefold()
        if name == "data":
            continue
        if name == "root":
            if map_root:
                for sub in subfolders(entry):
                    if sub.name.casefold() == "data":
                        move(f"{entry.name}/{sub.name}", "Data")
        elif name == "mods":
            for folder in subfolders(entry):
                move(f"{entry.name}/{folder.name}", f"Data/Mods/{folder.name}")
        elif name in _top_level_data_folders:
            move(entry.name, f"Data/{entry.name}")
        elif name not in _mod_root_folders and not is_workspace(entry):
            for sub in subfolders(entry):
                if sub.name.casefold() in _top_level_data_folders:
                    move(f"{entry.name}/{sub.name}", f"Data/{sub.name}")
    return out


def archive_contents(game, mods: list) -> list[dict[str, Any]]:
    """For MO2's file structure (the game plugin's archiveContents, see
    ModOrganizer's gamearchives.h): each pak of the given mods ([name,
    folder], lowest priority first) with its files under Data/ (where the
    game reads them) and the order the game loads it in, then the moves of
    the mods' loose folders the mapper puts in Data (data_moves). Only paks
    whose metadata and file list are cached are listed: the others are read
    in a thread of their own, which then asks MO2 for one more refresh
    (game.pak_lists_read). No pak is read
    and nothing is written here. Never raises."""
    from . import loadorder

    try:
        pairs = [(str(m[0]), Path(str(m[1]))) for m in mods or ()]
        entries = loadorder.read_mods(pairs, game.launch().cache, None, cached_only=True)
        plan = loadorder.make_plan(entries, None)
        cache = game.pak_file_lists()
        roots = {e.name: e.path for e in entries}
        out = []
        unread: list[Path] = []
        for order, (mod, pak) in enumerate(load_order_paks(plan, entries)):
            # never read here: MO2's interface waits for this answer
            known, files = cache.known(pak)
            if not known:
                unread.append(pak)
                continue
            if not files:
                continue
            try:
                archive = pak.relative_to(roots[mod]).as_posix()
            except (KeyError, ValueError):
                archive = pak.name
            out.append(
                {"mod": mod, "archive": archive, "order": order, "files": ["Data/" + f for f in files]}
            )
        # the paks whose metadata no one read yet (not in the plan above),
        # but not the ones that couldn't be read: those wait until they change
        from .launch import _stamp as pak_stamp

        launch = game.launch()
        no_meta = [
            p
            for e in entries
            for p in e.unread
            if pak_stamp(p) not in launch._unreadable
        ]
        if unread or no_meta:
            _read_later(cache, unread, launch, no_meta, getattr(game, "pak_lists_read", None))
        map_root = not game.root_builder_enabled()
        for mod, path in pairs:
            out.extend(data_moves(mod, path, map_root))
        return out
    except Exception as e:  # noqa: BLE001 - MO2's refresh must go on
        log_warning(f"Baldur's Gate 3 paks couldn't be listed for MO2's file structure: {e}")
        return []
