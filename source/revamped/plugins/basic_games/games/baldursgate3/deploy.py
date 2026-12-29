"""The real deployment's declaration (MO2 Revamped's deploymentapi.h): what
goes where when the instance puts the profile's files in place for the game
instead of the VFS (deployment=real in the instance's settings, Root Builder
off). MO2's core asks for it with deploymentTargets() and does the rest: the
links and copies, the journal, the giving back and what goes to Overwrite.

  documents/Mods                  junction, hard links to the active mods' paks
  documents/Script Extender       copies of the mods' SE and MCM configs; what
                                  the SE or MCM writes goes to Overwrite, its
                                  logs stay
  documents/PlayerProfiles/Public a copy of the profile's modsettings.lsx; the
                                  rest of the folder (the game's profile, its
                                  settings) is the game's and stays
  .../Public/Savegames/Story      junction straight to the profile's saves,
                                  only with the profile's local saves on
  <game>/bin                      copies of the mods' bin/ and Root/bin/ (the
                                  Script Extender, Native Mod Loader, native
                                  mods); the game's logs and db/ stay
  <game>/Data                     hard links to the mods' loose files
  <game>                          copies of the rest of the mods' Root/ (only
                                  when there is some); the game's own files
                                  and what it writes there stay

LevelCache, Stats, Temp and the rest of the documents folder are never
deployed: they stay in the game's real folder (no more Overwrite clean-up).
"""

from __future__ import annotations

import configparser
import json
import os
import shutil
import time
from pathlib import Path

from .loadorder import is_workspace
from .paks import scan_mod_paks
from .util import (
    SE_CONFIG_FOLDER,
    TOP_LEVEL_DATA_FOLDERS,
    log_debug,
    log_info,
    log_warning,
    subfolders,
)

# how long an answer is used again for the same mods and paks
CACHE_SECONDS = 10.0

EXECUTABLES = ["bin/bg3.exe", "bin/bg3_dx11.exe", "Launcher/LariLauncher.exe"]

# what the game, the Script Extender and Native Mod Loader write to bin/:
# theirs, kept in the game folder
BIN_LEFT = ["*.log", "gold.*", "network.*", "db/*", "*.dmp"]
# the Script Extender's logs in its documents folder
SE_LEFT = ["*.log", "log.txt", "*/log.txt", "LogFiles/*", "Logs/*"]

# the changed modsettings.lsx is taken back to the profile by the plugin
# after the game (launch.after_run); the copy left is collected aside
MODSETTINGS_KEPT = 3

_top_level_data_folders = {f.casefold() for f in TOP_LEVEL_DATA_FOLDERS}
_mod_root_folders = {"bin", "root", "script extender", SE_CONFIG_FOLDER.casefold(), "pak_files"}


def local_saves(profile_path: Path) -> bool:
    """Whether the profile keeps its own saves (its settings.ini, as MO2
    writes it)."""
    config = configparser.ConfigParser(interpolation=None, strict=False)
    try:
        config.read_string(
            (profile_path / "settings.ini").read_bytes().decode("utf-8-sig", "replace")
        )
    except (OSError, configparser.Error):
        return False
    return config.get("General", "LocalSaves", fallback="false").strip().casefold() == "true"


def _files(folder: Path) -> list[Path]:
    out: list[Path] = []
    for root, _dirs, files in os.walk(folder):
        out.extend(Path(root, f) for f in files)
    return out


def _add_folder(chosen: dict[str, dict], folder: Path, rel_base: str) -> None:
    # strings, not Paths: a large list has thousands of loose files
    top = str(folder)
    prefix = rel_base + "/" if rel_base else ""
    for root, _dirs, files in os.walk(top):
        sub = root[len(top) + 1 :].replace("\\", "/")
        base = prefix + sub + "/" if sub else prefix
        for name in files:
            rel = base + name
            chosen[rel.casefold()] = {"path": rel, "source": os.path.join(root, name)}


def data_files(mod_folders: list[Path], overwrite: Path) -> list[dict]:
    """The loose files the game reads from <game>/Data, as the VFS mapper
    lays them out (mapper.map_data_folders), a later folder's over an earlier
    one's."""
    chosen: dict[str, dict] = {}
    for modpath in mod_folders:
        for entry in subfolders(modpath):
            name = entry.name.casefold()
            if name == "data":
                _add_folder(chosen, entry, "")
            elif name == "root":
                for sub in subfolders(entry):
                    if sub.name.casefold() == "data":
                        _add_folder(chosen, sub, "")
            elif name == "mods":
                for folder in subfolders(entry):
                    _add_folder(chosen, folder, f"Mods/{folder.name}")
            elif name in _top_level_data_folders:
                _add_folder(chosen, entry, entry.name)
            elif name not in _mod_root_folders and not is_workspace(entry):
                for sub in subfolders(entry):
                    if sub.name.casefold() in _top_level_data_folders:
                        _add_folder(chosen, sub, sub.name)
    if (overwrite / "Data").is_dir():
        _add_folder(chosen, overwrite / "Data", "")
    return list(chosen.values())


def user_paks(mods_folder: Path, state: Path | None = None) -> list[Path]:
    """The paks the user has in the real documents' Mods folder (put there by
    hand or by the game's mod manager). The deployment sets that folder aside
    for its junction, so they go in with the mods' paks: under the VFS the
    game saw them too, and the load order keeps their modules
    (keep_external_mods). While a deployment is still in place the user's
    folder is the one set aside (deployengine's suffix); a junction that is
    MO2's own (into its state folder) is never read as the user's."""
    folder = mods_folder.with_name(mods_folder.name + ".mo2r-original")
    if not folder.is_dir():
        folder = mods_folder
        if folder.is_junction() and state is not None:
            try:
                target = Path(os.path.realpath(folder))
                if os.path.normcase(str(target)).startswith(os.path.normcase(str(state))):
                    return []
            except OSError:
                return []
    if not folder.is_dir():
        return []
    try:
        return sorted(
            (e for e in folder.iterdir() if e.is_file() and e.suffix.casefold() == ".pak"),
            key=lambda e: e.name.casefold(),
        )
    except OSError as e:
        log_warning(f"couldn't list the paks in {folder}: {e}")
        return []


USER_PAKS = "deploy-user-paks"


def stage_user_paks(paks: list[Path], profile: Path) -> list[Path]:
    """The user's own paks copied into the profile (USER_PAKS), where MO2
    takes files from: the deployment only places files from the mods,
    Overwrite and the profile, and the user's folder itself is set aside
    while the profile's files are in place. A copy is made again only when
    the user's file changed; a pak no longer there goes."""
    folder = profile / USER_PAKS
    wanted = {p.name.casefold(): p for p in paks}
    staged: list[Path] = []
    try:
        if folder.is_dir():
            for e in folder.iterdir():
                if e.is_file() and e.name.casefold() not in wanted:
                    e.unlink()
        elif paks:
            folder.mkdir(parents=True)
    except OSError as e:
        log_warning(f"couldn't prepare {folder}: {e}")
        return []
    for src in paks:
        dest = folder / src.name
        try:
            s = src.stat()
            d = dest.stat() if dest.is_file() else None
            if d is None or d.st_size != s.st_size or int(d.st_mtime) != int(s.st_mtime):
                shutil.copy2(src, dest)
            staged.append(dest)
        except OSError as e:
            log_warning(f"couldn't copy your pak {src} for the start: {e}")
    return staged


def pak_files(
    mod_folders: list[Path],
    overwrite: Path,
    known: dict[str, list[Path]],
    user: list[Path] | None = None,
) -> list[dict]:
    """Every active mod's paks by name into the documents' Mods folder, a
    later mod's over an earlier one's; Overwrite's Mods/*.pak last. The
    user's own paks (user_paks) come first: a mod's pak of the same name
    wins over them, as under the VFS."""
    chosen: dict[str, dict] = {}
    for pak in user or ():
        chosen[pak.name.casefold()] = {"path": pak.name, "source": str(pak)}
    for modpath in mod_folders:
        paks = known.get(str(modpath))
        for pak in paks if paks is not None else scan_mod_paks(modpath):
            chosen[pak.name.casefold()] = {"path": pak.name, "source": str(pak)}
    over_mods = overwrite / "Mods"
    if over_mods.is_dir():
        for pak in sorted(over_mods.glob("*.pak")):
            chosen[pak.name.casefold()] = {"path": pak.name, "source": str(pak)}
    return list(chosen.values())


def root_files(folders: list[Path]) -> list[dict]:
    """The files of the folders' Root/ (Root Builder's layout) for the game
    folder itself: all but Root/bin and Root/Data, which go with the game's
    bin and Data targets. A later folder's over an earlier one's."""
    chosen: dict[str, dict] = {}
    for folder in folders:
        root = next((e for e in subfolders(folder) if e.name.casefold() == "root"), None)
        if root is None:
            continue
        for entry in root.iterdir():
            if entry.is_dir():
                if entry.name.casefold() not in ("bin", "data"):
                    _add_folder(chosen, entry, entry.name)
            elif entry.is_file():
                chosen[entry.name.casefold()] = {"path": entry.name, "source": str(entry)}
    return list(chosen.values())


def convert_configs(mod_folders: list[Path]) -> None:
    """The Script Extender's YAML configs as JSON, as the mapper does when
    the setting asks for it."""
    from .mapper import convert_yaml

    for modpath in mod_folders:
        for sub in ("Script Extender", SE_CONFIG_FOLDER, "bin", "Root/bin"):
            folder = modpath / sub
            if not folder.is_dir():
                continue
            for file in _files(folder):
                if file.name.casefold().endswith((".yaml", ".yml")):
                    convert_yaml(file)


def needs_forced_loads(game) -> bool:
    """Native mods (bin/NativeMods) without Native Mod Loader in the mods:
    under the VFS MO2 loads them itself (force_load_dlls), which a start on
    the deployment can't do, and in the game's folder nothing else would
    load them. Such a start goes on the VFS, as before."""
    try:
        if not game.setting("force_load_dlls"):
            return False
        native = [d for d in game.forced_dlls() if d.replace("\\", "/").casefold().startswith("nativemods/")]
        if not native:
            return False
        # Native Mod Loader's proxy in a mod (the game ships a bink2w64.dll of
        # its own, so MO2's merged tree always has one)
        folders = [Path(m.absolutePath()) for m in game.active_mods()] + [game.overwrite_path]
        for folder in folders:
            for sub in ("bin", "Root/bin"):
                if (folder / sub / "bink2w64.dll").is_file():
                    return False
    except Exception as e:  # noqa: BLE001 - the deployment as declared then
        log_warning(f"couldn't check the native mods: {e}")
        return False
    if not getattr(game, "_told_forced_loads", False):
        game._told_forced_loads = True
        log_info(
            "native mods without Native Mod Loader: the game starts on the virtual file "
            "system, where MO2 loads them itself (" + ", ".join(native[:5]) + ")"
        )
    return True


def targets(game, profile_path: str) -> dict | None:
    """The declaration for deploymentTargets(); None when the game isn't
    there or Root Builder handles the mods (the VFS then, as before)."""
    if not game.isInstalled() or game.root_builder_enabled():
        return None
    if needs_forced_loads(game):
        return None
    profile = Path(profile_path)
    docs = Path(game.documentsDirectory().absolutePath())
    game_dir = Path(game.gameDirectory().absolutePath())
    overwrite = game.overwrite_path
    mod_folders = [Path(m.absolutePath()) for m in game.active_mods()]
    known = game.mapper().known_paks
    own = stage_user_paks(user_paks(docs / "Mods", state_dir(game)), profile)
    paks = pak_files(mod_folders, overwrite, known, own)

    # MO2 asks twice for a start (which programs, then what to place) and the
    # load order is made in between: the same mods and paks a moment later
    # give the same answer, without walking every mod again
    convert = bool(game.setting("convert_yamls_to_json"))
    modsettings_file = profile / "modsettings.lsx"
    key = (
        str(profile),
        tuple(str(f) for f in mod_folders),
        tuple((p["path"], p["source"]) for p in paks),
        convert,
        modsettings_file.is_file(),
        local_saves(profile),
    )
    cached = getattr(game, "_deploy_cache", None)
    if cached is not None and cached[0] == key and time.monotonic() - cached[1] < CACHE_SECONDS:
        return cached[2]

    if convert:
        convert_configs(mod_folders + [overwrite])

    decl_targets: list[dict] = [
        {
            "id": "mods",
            "path": str(docs / "Mods"),
            "technique": "junction",
            "files": paks,
            "capture": "Mods",
        },
        {
            "id": "se",
            "path": str(docs / "Script Extender"),
            "technique": "copy",
            "from": ["Script Extender", SE_CONFIG_FOLDER],
            "rules": [{"pattern": p, "action": "leave"} for p in SE_LEFT],
            "capture": "Script Extender",
        },
    ]
    if modsettings_file.is_file():
        decl_targets.append(
            {
                "id": "profile",
                "path": str(docs / "PlayerProfiles" / "Public"),
                "technique": "copy",
                "files": [{"path": "modsettings.lsx", "source": str(modsettings_file)}],
                # the game's own files there (its profile, settings, saves
                # without local saves) are the game's
                "rules": [{"pattern": "*", "action": "leave"}],
                "capture": "-",
            }
        )
    if key[5]:
        decl_targets.append(
            {
                "id": "saves",
                "path": str(docs / "PlayerProfiles" / "Public" / "Savegames" / "Story"),
                "technique": "junction",
                "to": str(profile / "saves"),
            }
        )
    decl_targets.append(
        {
            "id": "bin",
            "path": str(game_dir / "bin"),
            "technique": "copy",
            "from": ["bin", "Root/bin"],
            "rules": [{"pattern": p, "action": "leave"} for p in BIN_LEFT],
            "capture": "Root/bin",
        }
    )
    root = root_files(mod_folders + [overwrite])
    if root:
        decl_targets.append(
            {
                "id": "root",
                "path": str(game_dir),
                "technique": "copy",
                "files": root,
                # the game folder is the game's: only the mods' copies that
                # were written to go to Overwrite
                "rules": [{"pattern": "*", "action": "leave"}],
                "capture": "Root",
            }
        )
    data = data_files(mod_folders, overwrite)
    if data:
        decl_targets.append(
            {
                "id": "data",
                "path": str(game_dir / "Data"),
                "technique": "link",
                "files": data,
                "capture": "Data",
            }
        )
    log_debug(
        "deployment declared: "
        + ", ".join(f"{t['id']} ({len(t.get('files', []))} files)" for t in decl_targets)
    )
    answer = {
        "executables": list(EXECUTABLES),
        "lock": str(docs / "mo2r-deploy.lock"),
        "targets": decl_targets,
    }
    game._deploy_cache = (key, time.monotonic(), answer)
    return answer


def state_dir(game) -> Path:
    """MO2's state folder of this game's deployment (OrganizerCore's
    deployStateDir())."""
    return Path(game._organizer.basePath()) / "deploy" / game.gameShortName()


def deployed_profile(game) -> Path | None:
    """The folder of the profile whose modsettings.lsx is in place: the last
    one the deployment's journal says it put there. None without one."""
    real = str(game.real_modsettings_path).casefold()
    profile = None
    try:
        lines = (state_dir(game) / "journal.jsonl").read_bytes().splitlines()
    except OSError:
        return None
    for line in lines:
        if b'"item"' not in line or b"modsettings.lsx" not in line:
            continue
        try:
            record = json.loads(line)
        except ValueError:
            continue  # a line a power cut left half written
        if not isinstance(record, dict) or record.get("op") != "item":
            continue
        if str(Path(str(record.get("dest", "")))).casefold() == real:
            profile = Path(str(record.get("src", ""))).parent
    return profile if profile is not None and profile.is_dir() else None


def take_back_modsettings(game) -> bool:
    """After a program, on a real deployment: the modsettings.lsx it changed
    in the game's folder becomes the profile's (as under the VFS, where it
    wrote the profile's file). The profile is the one whose file is there: a
    tool may run for another than the game's last start. Returns whether it
    changed."""
    real = game.real_modsettings_path
    mine = (deployed_profile(game) or game.run_profile) / "modsettings.lsx"
    try:
        data = real.read_bytes()
    except OSError:
        return False
    try:
        if mine.read_bytes() == data:
            return False
    except OSError:
        pass
    from .loadorder import write

    try:
        write(mine, data.decode("utf-8", "replace"), mine.parent / "modsettings-backups")
    except OSError as e:
        log_warning(f"couldn't take back the game's modsettings.lsx: {e}")
        return False
    return True


def prune_collected(game, kept: int = MODSETTINGS_KEPT) -> None:
    """The game's modsettings.lsx copies the core collected aside when it
    gave the deployment back (taken back to the profile already): the last
    few stay."""
    collected = state_dir(game) / "collected"
    try:
        stamps = sorted(p for p in collected.iterdir() if p.is_dir())
    except OSError:
        return
    olds = [s for s in stamps if (s / "profile" / "modsettings.lsx").is_file()][:-kept]
    for stamp in olds:
        try:
            (stamp / "profile" / "modsettings.lsx").unlink()
            for folder in (stamp / "profile", stamp):
                folder.rmdir()
        except OSError:
            pass
