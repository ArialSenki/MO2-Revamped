"""The real deployment's declaration (MO2 Revamped's deploymentapi.h): the
active mods' files put in the game folder before the game starts and taken back
after it, instead of the VFS. Off unless the instance turns it on (Settings >
Workarounds); MO2's core asks with deploymentTargets() and does the rest: the
links and copies, the journal, the giving back.

  <game>/archive   hard links: the game only reads them
  <game>/mods      hard links (REDmods)
  <game>/bin       copies: Cyber Engine Tweaks and its mods write their
  <game>/engine    settings next to themselves, redscript and REDmod their
  <game>/r6        caches. What was written, and any new file, goes to
  <game>/red4ext   Overwrite, as with the VFS. Files only read are linked
  <game>           copies of the rest of the mods' root/, only when there is
                   some; what the game writes there stays
  <documents>      a copy of the profile's UserSettings.json, when the profile
                   has its own game settings; the game's copy is set aside
                   and put back after, and what the game changed in the
                   profile's is taken back to the profile (take_back_settings)

Windows then loads CET's and RED4ext's loaders (version.dll, winmm.dll) by
itself: no forced loads. REDmod's own deploy keeps the VFS (KEEP_VFS): it runs
before the game's files are placed and writes to Overwrite, where the plugin
looks for what it deployed and the game's own deployment takes it from.
"""

from __future__ import annotations

import os
import shutil
from pathlib import Path

from .layout import AUDIO_SUFFIXES, TOP_FOLDERS, TWEAK_SUFFIXES
from .util import log_info, log_warning

EXECUTABLES = ("bin/x64/Cyberpunk2077.exe", "REDprelauncher.exe")
KEEP_VFS = ("tools/redmod/bin/redMod.exe",)

# the game's folders the mods' files go to, and how
LINKED = ("archive", "mods")
COPIED = ("bin", "engine", "r6", "red4ext")
# files only read, linked in the copied folders too: archives and audio for
# their size, scripts and tweaks for their number (a large list has thousands:
# copying them, and the antivirus reading each new copy, took seconds). Not
# Lua: a CET mod may write its own .lua files (its settings), and through a
# link that would change the mod's file itself instead of going to Overwrite
LINKED_FILES = tuple(
    f"*{suffix}"
    for suffix in (".archive", ".reds", ".png", *TWEAK_SUFFIXES, *AUDIO_SUFFIXES)
)

SETTINGS_FILE = "UserSettings.json"
SETTINGS_TARGET = "settings"


def settings_target(profile_settings: Path) -> str:
    """The target's id for one profile's settings: what the game changed is
    collected under it, so it goes back to that profile only."""
    import hashlib

    key = os.path.normcase(os.path.abspath(profile_settings.parent))
    return f"{SETTINGS_TARGET}-{hashlib.sha1(key.encode('utf-8')).hexdigest()[:12]}"

# what Overwrite had before a run wrote it again (deploy/<game>/replaced): the
# scripts' cache is written on every start, so only the last few stay
REPLACED_KEPT = 3


def support() -> dict:
    """The answer without a profile: the game has a deployment, off until the
    instance turns it on."""
    return {"executables": list(EXECUTABLES), "default": False}


def under_wine() -> bool:
    try:
        import ctypes

        return hasattr(ctypes.WinDLL("ntdll"), "wine_get_version")
    except (OSError, AttributeError):
        return False


def root_extras(folders: list[Path]) -> list[dict]:
    """The files of the folders' root/ outside the game's folders above, a
    later folder's over an earlier one's."""
    chosen: dict[str, dict] = {}

    def add(relative: str, source: Path) -> None:
        chosen[relative.casefold()] = {"path": relative, "source": str(source)}

    for folder in folders:
        root = folder / "root"
        if not root.is_dir():
            continue
        for entry in root.iterdir():
            if entry.is_file():
                add(entry.name, entry)
            elif entry.is_dir() and entry.name.casefold() not in TOP_FOLDERS:
                for parent, _dirs, files in os.walk(entry):
                    for name in files:
                        file = Path(parent, name)
                        add(file.relative_to(root).as_posix(), file)
    return [
        item for item in chosen.values() if not item["path"].casefold().endswith(".mohidden")
    ]


def targets(
    game_dir: Path,
    documents: Path,
    mod_folders: list[Path],
    overwrite: Path,
    profile_settings: Path | None = None,
) -> dict:
    """The declaration for a start with these active mods, lowest priority
    first; profile_settings: the profile's own UserSettings.json, when it has
    one."""
    declared: list[dict] = []
    for name in LINKED + COPIED:
        target = {
            "id": name,
            "path": str(game_dir / name),
            "technique": "link" if name in LINKED else "copy",
            "from": [name, f"root/{name}"],
            "capture": name,
        }
        if name in COPIED:
            target["link"] = list(LINKED_FILES)
        declared.append(target)
    extras = root_extras(mod_folders + [overwrite])
    if extras:
        declared.append(
            {
                "id": "root",
                "path": str(game_dir),
                "technique": "copy",
                "files": extras,
                "link": list(LINKED_FILES),
                "rules": [{"pattern": "*", "action": "leave"}],
                "capture": "root",
            }
        )
    if profile_settings is not None:
        declared.append(
            {
                "id": settings_target(profile_settings),
                "path": str(documents),
                "technique": "copy",
                # empty: a new profile's, and the game has none to start it
                # from. The game calls an empty file damaged; without one it
                # makes its own, which is collected for the profile
                "files": [{"path": SETTINGS_FILE, "source": str(profile_settings)}]
                if profile_settings.stat().st_size
                else [],
                # the rest of the folder is the game's
                "rules": [
                    {"pattern": SETTINGS_FILE, "action": "capture"},
                    {"pattern": "*", "action": "leave"},
                ],
                # the copy the game changed is collected aside, then taken
                # back to the profile
                "capture": "-",
            }
        )
    return {
        "executables": list(EXECUTABLES),
        "vfs": list(KEEP_VFS),
        # outside the game folder and the settings' one, which are targets: MO2
        # refuses a lock inside one
        "lock": str(documents.with_name("mo2r-deploy-cyberpunk2077.lock")),
        "targets": declared,
    }


def state_dir(base: Path, short_name: str) -> Path:
    """MO2's state folder of the game's deployment (OrganizerCore's
    deployStateDir())."""
    return base / "deploy" / short_name


def in_place(state: Path) -> bool:
    """Whether the mods' files are in the game folder right now."""
    return (state / "journal.jsonl").exists()


def fill_empty_settings(documents: Path, profile_settings: Path) -> bool:
    """A new profile's UserSettings.json is empty when the game had none yet
    (MO2 makes it so): it starts as a copy of the game's once there is one.
    Returns whether it was filled."""
    try:
        own = documents / SETTINGS_FILE
        if profile_settings.stat().st_size or not own.stat().st_size:
            return False
        temporary = profile_settings.with_name(SETTINGS_FILE + ".mo2r-new")
        shutil.copy2(own, temporary)
        os.replace(temporary, profile_settings)
        return True
    except OSError:
        return False


def take_back_settings(state: Path, profile_settings: Path) -> bool:
    """The UserSettings.json the game changed on the last deployments
    (collected aside when they were given back) becomes the profile's, as
    under the VFS, where the game wrote the profile's own; one newer than the
    profile's only (a change made to the profile's since wins). Returns
    whether it changed the profile's."""
    try:
        stamps = sorted(entry for entry in (state / "collected").iterdir() if entry.is_dir())
    except OSError:
        return False
    target = settings_target(profile_settings)
    found = [
        stamp / target / SETTINGS_FILE for stamp in stamps if (stamp / target / SETTINGS_FILE).is_file()
    ]
    if not found:
        return False
    newest = found[-1]
    changed = False
    try:
        if not profile_settings.is_file() or newest.stat().st_mtime > profile_settings.stat().st_mtime:
            temporary = profile_settings.with_name(SETTINGS_FILE + ".mo2r-new")
            shutil.copy2(newest, temporary)
            os.replace(temporary, profile_settings)
            changed = True
    except OSError as error:
        log_warning(f"Cyberpunk 2077: could not take back the game's {SETTINGS_FILE}: {error}")
        return False
    # taken back, or older than the profile's: not looked at again
    for copy in found:
        try:
            copy.unlink()
            for folder in (copy.parent, copy.parent.parent):
                folder.rmdir()
        except OSError:
            pass
    return changed


def prune_replaced(state: Path, kept: int = REPLACED_KEPT) -> None:
    try:
        stamps = sorted(entry for entry in (state / "replaced").iterdir() if entry.is_dir())
    except OSError:
        return
    for old in stamps[:-kept]:
        try:
            shutil.rmtree(old)
        except OSError as error:
            log_warning(f"Cyberpunk 2077: could not remove {old}: {error}")


def vfs_reason(local_saves: bool) -> str:
    """Why this start keeps the VFS though the instance has the deployment
    on; empty: it doesn't."""
    if under_wine():
        # Wine takes its own version.dll and winmm.dll, not the game folder's,
        # unless told to; with the VFS MO2 loads CET's and RED4ext's itself
        return "Wine wouldn't load Cyber Engine Tweaks and RED4ext from the game folder"
    if local_saves:
        # swapping the real saves folder for the profile's while Steam or GOG
        # sync it could make them drop the player's saves from the cloud
        return "the profile has its own saves, which the virtual file system serves"
    return ""


_told: set[str] = set()


def tell_once(reason: str) -> None:
    if reason not in _told:
        _told.add(reason)
        log_info(f"Cyberpunk 2077: starting on the virtual file system: {reason}")
