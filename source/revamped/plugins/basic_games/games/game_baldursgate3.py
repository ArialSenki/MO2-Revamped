"""Baldur's Gate 3 support for MO2 Revamped.

MO2 Revamped's own plugin, replacing basic_games' game_baldursgate3.py and
keeping its identity (plugin name, game name, short names, settings), so
instances, Nexus collections and Wabbajack lists made with it keep working.

Based on basic_games' Baldur's Gate 3 plugin by daescha (Mod Organizer 2,
https://github.com/ModOrganizer2/modorganizer-basic_games, GPL-3.0): the
file mapper, the mod data checker, the LSLib download and the BG3 tools
started there. References: BG3 Mod Manager (LaughingLeader), Vortex's
Baldur's Gate 3 extension, LSLib (Norbyte) and the Script Extender (Norbyte).

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version. It is distributed WITHOUT ANY WARRANTY; see the GNU General Public
License for more details.

Loading this module costs little: the load order, LSLib and the mapper are
imported the first time an instance of Baldur's Gate 3 needs them.
"""

from __future__ import annotations

import os
from pathlib import Path
from typing import Any

import mobase
from PyQt6.QtCore import QDir

from ..basic_game import BasicGame
from .baldursgate3.util import (
    GAME_NAME,
    PLUGIN_NAME,
    log_debug,
    log_info,
    log_warning,
    root_builder_enabled,
    tr,
)

_local_app_data = (os.environ.get("LOCALAPPDATA") or "%USERPROFILE%/AppData/Local").replace(
    "\\", "/"
)


class BG3Game(BasicGame, mobase.IPluginFileMapper):
    # the plugin's name is its identity: instances keep its settings under it
    Name = PLUGIN_NAME
    Author = "MO2 Revamped"
    Version = "1.0.0"
    Description = (
        "Baldur's Gate 3 support for MO2 Revamped: pak mods and their load order, "
        "loose files, the Script Extender, native mods and saves. Based on the plugin "
        "by daescha."
    )
    DescriptionContext = "BaldursGate3Game"
    GameName = GAME_NAME
    GameShortName = "baldursgate3"
    GameNexusName = "baldursgate3"
    GameValidShortNames = ["bg3"]
    GameLauncher = "Launcher/LariLauncher.exe"
    GameBinary = "bin/bg3.exe"
    GameDataPath = ""
    GameDocumentsDirectory = _local_app_data + "/Larian Studios/Baldur's Gate 3"
    GameSavesDirectory = "%GAME_DOCUMENTS%/PlayerProfiles/Public/Savegames/Story"
    GameSaveExtension = "lsv"
    GameNexusId = 3474
    GameSteamId = 1086940
    GameGogId = 1456460669
    GameSupportURL = "https://wiki.bg3.community"

    def __init__(self) -> None:
        BasicGame.__init__(self)
        mobase.IPluginFileMapper.__init__(self)
        self.main_window = None
        self._launch = None
        self._mapper = None
        self._lslib = None
        self._base_dlls: set[str] | None = None
        self._problems = None
        self._pak_file_lists = None
        # MO2 put this start's files in place (deploymentTargets() was asked
        # for it): no VFS, the game's own folders
        self.deployed_run = False
        # the Script Extender's errors of the last start; when the game's new
        # paks are looked for (a start's time); the paks waiting for a
        # deployment still in place, from that time
        self.se_errors: list[str] = []
        self._run_started: float | None = None

    @property
    def import_since(self) -> float | None:
        """When the run began whose new paks still wait in a deployment (kept
        across MO2's restarts)."""
        try:
            value = self._organizer.persistent(self.name(), "import_since", None)
            return float(value) if value not in (None, "") else None
        except (AttributeError, TypeError, ValueError):
            return None

    @import_since.setter
    def import_since(self, value: float | None) -> None:
        try:
            # as text: MO2's settings take no float
            self._organizer.setPersistent(
                self.name(), "import_since", repr(value) if value else "", True
            )
        except (AttributeError, TypeError) as e:
            log_info(f"couldn't keep when the game's paks are looked for: {e}")

    @property
    def run_profile(self) -> Path:
        """The folder of the profile the last start was for: what the game
        wrote is that one's, whichever is selected when it closes."""
        try:
            value = self._organizer.persistent(self.name(), "run_profile", None)
            if value and Path(str(value)).is_dir():
                return Path(str(value))
        except (AttributeError, TypeError, OSError):
            pass
        return self.modsettings_path.parent

    def keep_run_profile(self) -> None:
        try:
            self._organizer.setPersistent(
                self.name(), "run_profile", str(self.modsettings_path.parent), True
            )
        except (AttributeError, TypeError) as e:
            log_info(f"couldn't keep the profile of the start: {e}")

    # ------------------------------------------------------------- IPlugin

    def init(self, organizer: mobase.IOrganizer) -> bool:
        super().init(organizer)
        from .baldursgate3.layout import BG3DataContent, BG3ModDataChecker
        from .baldursgate3.saves import preview_of, save_metadata

        from ..basic_features import BasicLocalSavegames
        from ..basic_features.basic_save_game_info import BasicGameSaveGameInfo

        self._register_feature(BG3ModDataChecker())
        self._register_feature(BG3DataContent())
        self._register_feature(
            BasicGameSaveGameInfo(lambda p: preview_of(Path(p)), save_metadata)
        )
        self._register_feature(BasicLocalSavegames(self))
        organizer.onAboutToRun(self._on_about_to_run)
        organizer.onFinishedRun(self._on_finished_run)
        organizer.onUserInterfaceInitialized(self._on_ui)
        organizer.modList().onModInstalled(self._on_mod_installed)
        # the reminder to unsubscribe from a mod.io mod removed in MO2
        organizer.modList().onModRemoved(self._on_mod_removed)
        organizer.modList().onModStateChanged(self._on_mod_states)
        self._removal_watch = None
        # the pak file lists read in a thread (baldursgate3/conflicts.py) ask
        # for one more refresh, on MO2's thread: queued, never from that thread
        from PyQt6.QtCore import QObject, Qt, pyqtSignal

        class PakListsRead(QObject):
            read = pyqtSignal()

        self._pak_notice = PakListsRead()
        self._pak_notice.read.connect(self._refresh_for_paks, Qt.ConnectionType.QueuedConnection)
        return True

    def pak_lists_read(self) -> None:
        """Called from the thread that read paks MO2's refresh didn't have
        (conflicts.archive_contents): MO2 refreshes once more, so the pak
        conflicts show at once, not on the next refresh."""
        notice = getattr(self, "_pak_notice", None)
        if notice is not None:
            notice.read.emit()

    def _refresh_for_paks(self) -> None:
        try:
            if self._organizer.managedGame() is self:
                self._organizer.refresh(False)
        except Exception as e:  # noqa: BLE001 - only the conflicts wait
            log_warning(f"couldn't refresh for the paks just read: {e}")

    def _on_ui(self, window: Any) -> None:
        self.main_window = window
        if self._organizer.managedGame() is self:
            self.removal_watch().remember()
        from PyQt6.QtCore import QTimer

        # it asks, and this runs while MO2's window is being shown: the question
        # came before it, alone on the screen
        QTimer.singleShot(500, self._import_pending)
        self._check_modio_updates()

    def _check_modio_updates(self) -> None:
        """mod.io's newer versions get MO2's update arrow as MO2 opens (with
        the user's key; one request in a thread)."""
        if self._organizer.managedGame() is not self:
            return
        try:
            from .baldursgate3 import modio_mods
            from .baldursgate3.after_game import MODIO_KEY_SETTING

            key = str(self.setting(MODIO_KEY_SETTING) or "")
            modio_mods.check_updates_in_background(self, self._organizer, key)
        except Exception as e:  # noqa: BLE001 - MO2 opens all the same
            from .baldursgate3.util import log_warning

            log_warning(f"mod.io updates couldn't be checked: {e}")

    def _import_pending(self) -> None:
        """The game's paks a deployment held when MO2 last closed: in
        Overwrite now (MO2 gave the deployment back), made mods. Only as MO2
        opens: at a start the mod list wouldn't know the new mods yet, and
        the paks are deployed from Overwrite all the same."""
        from .baldursgate3 import after_game

        since = self.import_since
        if since is None or self._organizer.managedGame() is not self:
            return
        if after_game.deployment_in_place(self):
            return
        after_game.finish_given_back(self, self._organizer, since, mobase.GuessedString)

    def settings(self) -> list[mobase.PluginSetting]:
        # the keys and defaults of basic_games' plugin, so instances keep theirs
        settings = super().settings() + [
            mobase.PluginSetting(
                "force_load_dlls",
                "Force load all dlls detected in active mods. Removes the need for "
                "'Native Mod Loader' and similar mods.",
                True,
            ),
            mobase.PluginSetting(
                "log_diff",
                "Log a diff of modsettings.lsx before and after the game runs "
                "(debug log level).",
                False,
            ),
            mobase.PluginSetting(
                "delete_levelcache_folders_older_than_x_days",
                "Maximum number of days a folder in overwrite/LevelCache is kept "
                "after the game closes. Negative to keep them.",
                3,
            ),
            mobase.PluginSetting(
                "autobuild_paks",
                "Pack mod workspaces (unpacked mods with Mods/<name>/meta.lsx) into "
                "paks when the game starts. Needs LSLib.",
                True,
            ),
            mobase.PluginSetting(
                "convert_yamls_to_json",
                "Convert YAMLs to JSONs when the game starts, so Script Extender "
                "mods can be configured with YAML files.",
                False,
            ),
            mobase.PluginSetting(
                "import_game_installed_mods",
                "After the game, deal with the paks its mod manager (mod.io) installed "
                "as game_installed_mods_action says; off leaves them in Overwrite.",
                True,
            ),
            mobase.PluginSetting(
                "game_installed_mods_action",
                "What is done with the mods the game's mod manager (mod.io) installed, "
                "once the game closes: ask, add (to the mod list, active), overwrite "
                "(left there), remove (to the Recycle Bin).",
                "ask",
            ),
            mobase.PluginSetting(
                "modio_api_key",
                "Your read-only mod.io API key (mod.io > your account > API access). "
                "With it, a mod the game's mod manager installed gets its category, "
                "page and summary from mod.io when it is added to the mod list.",
                "",
            ),
            mobase.PluginSetting(
                "warn_unsubscribe_modio",
                "When a mod from the game's mod manager (mod.io) is removed in MO2, "
                "remind to cancel its subscription, or the game downloads it again.",
                True,
            ),
            mobase.PluginSetting(
                "keep_external_mods",
                "Keep in the load order the mods enabled outside MO2 (the in-game "
                "mod manager, paks put in the documents' Mods folder) while their "
                "pak is there.",
                True,
            ),
            mobase.PluginSetting(
                "warn_missing_dependencies",
                "Before the game starts, ask when an active mod needs a mod that "
                "isn't active (the game turns such mods off).",
                True,
            ),
            mobase.PluginSetting(
                "clear_mod_crash_check",
                "Clear the game's ModCrashSanityCheck folder before it starts, so a "
                "crash doesn't make the game turn all mods off (as BG3 Mod Manager "
                "does).",
                True,
            ),
        ]
        for setting in settings:
            setting.description = tr(setting.description)
        return settings

    def setting(self, key: str) -> mobase.MoVariant:
        return self._organizer.pluginSetting(self.name(), key)

    def set_setting(self, key: str, value: mobase.MoVariant) -> None:
        self._organizer.setPluginSetting(self.name(), key, value)

    # ---------------------------------------------------------- IPluginGame

    def gameVersion(self) -> str:
        """bin/bg3.exe's product version (4.1.1.x); its file version is
        always 1.0.0.0."""
        if not self.isInstalled():
            return ""
        exe = self.gameDirectory().absoluteFilePath(self.binaryName())
        for read in ("getProductVersion", "getFileVersion"):
            try:
                version = getattr(mobase, read)(exe)
            except Exception:  # noqa: BLE001 - missing or unreadable exe
                continue
            if version and version != "1.0.0.0":
                return version
        return ""

    def listSaves(self, folder: QDir) -> list[mobase.ISaveGame]:
        from .baldursgate3.saves import list_saves

        return list_saves(Path(folder.absolutePath()))

    def executables(self) -> list[mobase.ExecutableInfo]:
        if not self.isInstalled():
            return []
        game_dir = self.gameDirectory()
        # the titles of basic_games' plugin: MO2 matches an instance's
        # executables by title
        execs = [
            mobase.ExecutableInfo(
                f"{self.gameName()}: DX11", game_dir.absoluteFilePath("bin/bg3_dx11.exe")
            ),
            mobase.ExecutableInfo(
                f"{self.gameName()}: Vulkan", game_dir.absoluteFilePath(self.binaryName())
            ),
        ]
        launcher = game_dir.absoluteFilePath(self.getLauncherName())
        if Path(launcher).exists():
            execs.append(mobase.ExecutableInfo("Larian Launcher", launcher))
        return execs

    def executableForcedLoads(self) -> list[mobase.ExecutableForcedLoadSetting]:
        if not self.isInstalled() or not self.setting("force_load_dlls"):
            return []
        dlls = self.forced_dlls()
        if not dlls:
            return []
        log_debug(f"dlls to force load: {dlls}")
        exes = ("bg3.exe", "bg3_dx11.exe")
        return [
            mobase.ExecutableForcedLoadSetting(exe, dll).withEnabled(True)
            for dll in dlls
            for exe in exes
        ]

    def forced_dlls(self) -> list[str]:
        """The DLLs the game should load from the mods, relative to bin/:
        the Script Extender's DWrite.dll and the native mods (NativeMods/).

        The game imports bink2w64.dll as it starts, before the VFS is there,
        so it always gets its own: Native Mod Loader's proxy never runs under
        MO2, and the native mods it would load are loaded here instead (as
        the original plugin did). The DLLs with the name of one of the
        game's (that proxy) and NML's renamed original are never forced."""
        tree = self._organizer.virtualFileTree()
        libs: dict[str, str] = {}
        base = self.base_dlls()
        def add(relpath: str) -> None:
            folded = relpath.casefold()
            if folded not in base and folded != "bink2w64_original.dll":
                libs.setdefault(folded, relpath)

        folder = tree.find("bin")
        if isinstance(folder, mobase.IFileTree):

            def visit(_: Any, entry: mobase.FileTreeEntry, folder=folder) -> mobase.IFileTree.WalkReturn:
                relpath = entry.pathFrom(folder).replace("\\", "/")
                if relpath and entry.hasSuffix("dll"):
                    add(relpath)
                return mobase.IFileTree.WalkReturn.CONTINUE

            folder.walk(visit)

        # a mod's Root/bin (Wabbajack lists made with Root Builder): read from
        # the active mods' folders, highest priority first, whatever the data
        # tree lists
        if not root_builder_enabled(self._organizer):
            for root in self._root_folders():
                root_bin = root / "bin"
                if not root_bin.is_dir():
                    continue
                for dll in root_bin.rglob("*.dll"):
                    add(dll.relative_to(root_bin).as_posix())
        return list(libs.values())

    def _root_folders(self) -> list[Path]:
        """The Root folders the game gets, highest priority first: Overwrite's,
        then the active mods'. Read from their folders: the data tree leaves
        Root/ out where the data folder is the game folder."""
        folders = [Path(self._organizer.overwritePath()) / "Root"]
        mods = self._organizer.modList()
        for name in reversed(list(mods.allModsByProfilePriority())):
            if not mods.state(name) & mobase.ModState.ACTIVE:
                continue
            mod = mods.getMod(name)
            if mod is not None:
                folders.append(Path(mod.absolutePath()) / "Root")
        return folders

    def base_dlls(self) -> set[str]:
        if self._base_dlls is None:
            base_bin = Path(self.gameDirectory().absoluteFilePath("bin"))
            try:
                self._base_dlls = {f.name.casefold() for f in base_bin.glob("*.dll")}
            except OSError:
                self._base_dlls = set()
        return self._base_dlls

    def has_script_extender(self) -> bool:
        if not self.isInstalled():
            return False
        if Path(self.gameDirectory().absoluteFilePath("bin/DWrite.dll")).exists():
            return True
        tree = self._organizer.virtualFileTree()
        if tree.find("bin/DWrite.dll") is not None:
            return True
        # a Root/bin (a mod's or Overwrite's), from its folder, whatever the
        # data tree lists
        return any((root / "bin" / "DWrite.dll").is_file() for root in self._root_folders())

    # ------------------------------------------------- the real deployment

    def deploymentTargets(self, profile_path: str):
        """What MO2 Revamped puts in place for the game when the instance
        uses a real deployment (deployment=real; see baldursgate3/deploy.py).
        The core asks only then, and never with Root Builder on: the VFS, the
        file mapper and the forced DLL loads stay for every other start.

        Without a profile it is only asked whether the game supports one
        (MO2's Settings): nothing is looked at or changed."""
        from .baldursgate3.deploy import EXECUTABLES, targets

        if not profile_path:
            return {"executables": list(EXECUTABLES)}
        try:
            answer = targets(self, profile_path)
        except Exception as e:  # noqa: BLE001 - the core then refuses the start
            import traceback

            log_warning(f"the deployment couldn't be declared: {e}\n{traceback.format_exc()}")
            return None
        self.deployed_run = answer is not None
        return answer

    def archiveContents(self, mods: list) -> list[dict[str, Any]]:
        """The files inside the active mods' paks, for MO2's file structure:
        with archive parsing on (Settings > Workarounds) they take part in
        the mod list's conflict flags and the mod info's Conflicts tab, like
        Bethesda's BSAs (ModOrganizer's gamearchives.h)."""
        if not self.isInstalled():
            return []
        from .baldursgate3.conflicts import archive_contents

        return archive_contents(self, mods)

    def pak_file_lists(self):
        """The file lists of the paks (baldursgate3/conflicts.py), kept for
        the session: each refresh asks for them."""
        if self._pak_file_lists is None:
            from .baldursgate3.conflicts import FileListCache

            self._pak_file_lists = FileListCache(self.plugin_data_path / "pak_files_cache.json")
        return self._pak_file_lists

    def loadOrderMechanism(self) -> mobase.LoadOrderMechanism:
        return mobase.LoadOrderMechanism.PLUGINS_TXT

    # ----------------------------------------------------- IPluginFileMapper

    def mappings(self) -> list[mobase.Mapping]:
        if not self.isInstalled():
            return []
        return self.mapper().mappings()

    # ---------------------------------------------------- parts, made lazily

    def mapper(self):
        if self._mapper is None:
            from .baldursgate3.mapper import FileMapper

            self._mapper = FileMapper(self)
        return self._mapper

    def launch(self):
        if self._launch is None:
            from .baldursgate3.launch import Launch

            self._launch = Launch(self)
        return self._launch

    def lslib(self):
        if self._lslib is None:
            from .baldursgate3.lslib import LSLibRetriever

            self._lslib = LSLibRetriever(self)
        return self._lslib

    def divine(self):
        from .baldursgate3.lslib import Divine

        return Divine(self.tools_dir)

    # ------------------------------------------------------------- paths

    @property
    def plugin_data_path(self) -> Path:
        return Path(self._organizer.pluginDataPath(), self.name()).absolute()

    @property
    def tools_dir(self) -> Path:
        return self.plugin_data_path / "tools"

    @property
    def overwrite_path(self) -> Path:
        return Path(self._organizer.overwritePath())

    @property
    def log_dir(self) -> Path:
        return Path(self._organizer.basePath()) / "logs"

    @property
    def modsettings_path(self) -> Path:
        # it follows the profile
        return Path(self._organizer.profilePath()) / "modsettings.lsx"

    @property
    def modsettings_backups(self) -> Path:
        return Path(self._organizer.profilePath()) / "modsettings-backups"

    @property
    def real_modsettings_path(self) -> Path:
        """The game's own copy, outside the VFS (what it wrote when it last
        ran without MO2, or the in-game mod manager)."""
        return Path(self.documentsDirectory().absolutePath()) / "PlayerProfiles/Public/modsettings.lsx"

    def root_builder_enabled(self) -> bool:
        return root_builder_enabled(self._organizer)

    def active_mods(self) -> list[mobase.IModInterface]:
        modlist = self._organizer.modList()
        mods = []
        for name in modlist.allModsByProfilePriority():
            if not modlist.state(name) & mobase.ModState.ACTIVE:
                continue
            mod = modlist.getMod(name)
            if mod is None or mod.isSeparator() or mod.isForeign() or mod.isOverwrite():
                continue
            mods.append(mod)
        return mods

    # ------------------------------------------------------------- windows

    def progress_window(self, title: str, maximum: int, cancelable: bool = True):
        from PyQt6.QtCore import Qt
        from PyQt6.QtWidgets import QProgressDialog

        progress = QProgressDialog(
            tr(title), tr("Cancel") if cancelable else None, 0, maximum, self.main_window
        )
        progress.setWindowTitle(tr("Baldur's Gate 3"))
        progress.setWindowModality(Qt.WindowModality.ApplicationModal)
        progress.setMinimumDuration(400)
        return progress

    def create_progress_window(
        self, title: str, max_progress: int, msg: str = "", cancelable: bool = True
    ):
        # for LSLibRetriever
        progress = self.progress_window(msg or title, max_progress, cancelable)
        progress.show()
        return progress

    def tr(self, text: str) -> str:
        return tr(text)

    @staticmethod
    def process_events() -> None:
        from PyQt6.QtWidgets import QApplication

        QApplication.processEvents()

    def invalidate_problems(self) -> None:
        if self._problems is not None:
            self._problems()

    # ---------------------------------------------------------- callbacks

    def _on_about_to_run(self, exec_path: str, working_dir: QDir | None = None, args: str = "") -> bool:
        from .baldursgate3.launch import check_dotnet_before_run

        if not check_dotnet_before_run(self, exec_path):
            return False
        from .baldursgate3 import after_game
        from .baldursgate3.util import runs_the_game

        # asked again after this, for the start itself
        self.deployed_run = False
        if not self.launch().before_run(exec_path):
            return False
        self._run_started = after_game.now() if runs_the_game(exec_path) else None
        return True

    def _on_finished_run(self, exec_path: str, exit_code: int) -> None:
        self.launch().after_run(exec_path)
        since, self._run_started = self._run_started, None
        if since is not None:
            from PyQt6.QtCore import QTimer

            from .baldursgate3 import after_game

            try:
                after_game.after_game(
                    self, self._organizer, since, QTimer.singleShot, mobase.GuessedString
                )
            except Exception as e:  # noqa: BLE001 - never in the way of the run's end
                log_warning(f"after the game: {e}")

    def removal_watch(self):
        if self._removal_watch is None:
            from .baldursgate3.modio_mods import RemovalWatch

            self._removal_watch = RemovalWatch(self, self._organizer)
        return self._removal_watch

    def _on_mod_removed(self, name: str) -> None:
        if self._organizer.managedGame() is not self:
            return
        try:
            self.removal_watch().removed(name)
        except Exception as e:  # noqa: BLE001 - only a reminder
            log_info(f"after {name} was removed: {e}")

    def _on_mod_states(self, _states: dict[str, mobase.ModState]) -> None:
        """A mod made from a mod.io pak is activated right after it is made:
        the mod.io mods are listed again then (cheap: MO2's own data)."""
        if self._removal_watch is not None and self._organizer.managedGame() is self:
            self._removal_watch.remember()

    def _on_mod_installed(self, mod: mobase.IModInterface) -> None:
        """The new mod's paks are read now (cheap), so the problem list and the
        next start know them; a pak that can't be read doesn't make the
        installation look failed."""
        if self._removal_watch is not None:
            try:
                self._removal_watch.installed(mod)
            except Exception:  # noqa: BLE001
                pass
        try:
            from .baldursgate3.paks import scan_mod_paks

            # in a worker thread: a big pak read on the interface's thread
            # froze MO2 right after the installation
            launch = self.launch()
            launch.unread.extend(scan_mod_paks(Path(mod.absolutePath())))
            launch.read_in_background()
        except Exception as e:  # noqa: BLE001
            log_info(f"couldn't read the paks of the new mod {mod.name()}: {e}")
