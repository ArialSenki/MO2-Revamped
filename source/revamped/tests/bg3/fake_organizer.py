"""A small stand-in for MO2's IOrganizer over real folders: a game folder, mods,
Overwrite and a profile, merged by priority like the VFS (Baldur's Gate 3 tests)."""

from __future__ import annotations

import fnmatch
from pathlib import Path

import mobase
from harness import make_tree


class FakeMod:
    def __init__(self, name: str, path: Path):
        self._name, self._path = name, path

    def name(self) -> str:
        return self._name

    def absolutePath(self) -> str:
        return str(self._path)

    def isSeparator(self) -> bool:
        return self._name.endswith("_separator")

    def isForeign(self) -> bool:
        return False

    def isOverwrite(self) -> bool:
        return False

    def fileTree(self):
        return make_tree(_relative_files(self._path))

    # meta.ini as MO2 holds it: read from the file, changed through setters
    def _meta(self, key: str) -> str:
        from PyQt6.QtCore import QSettings

        meta = self._path / "meta.ini"
        if not meta.is_file():
            return ""
        return str(QSettings(str(meta), QSettings.Format.IniFormat).value(key) or "")

    def comments(self) -> str:
        return self._meta("comments")

    def notes(self) -> str:
        return self._meta("notes")

    def url(self) -> str:
        return _ORGANIZERS.get(self._path.parent, {}).get(("url", self._name)) or self._meta("url")

    def setUrl(self, url: str) -> None:
        _ORGANIZERS.setdefault(self._path.parent, {})[("url", self._name)] = url

    def version(self):
        given = _ORGANIZERS.get(self._path.parent, {}).get(("version", self._name))
        return mobase.VersionInfo(given or self._meta("version") or "")

    def setVersion(self, version) -> None:
        _ORGANIZERS.setdefault(self._path.parent, {})[("version", self._name)] = version.canonicalString()

    def setNewestVersion(self, version) -> None:
        _ORGANIZERS.setdefault(self._path.parent, {})[("newest", self._name)] = version.canonicalString()

    def addCategory(self, name: str) -> None:
        _ORGANIZERS.setdefault(self._path.parent, {}).setdefault(("categories", self._name), []).append(name)


# what the fake mods were given, by mods folder (a FakeMod is made anew each time)
_ORGANIZERS: dict = {}


def _relative_files(root: Path) -> list[str]:
    return [file.relative_to(root).as_posix() for file in root.rglob("*") if file.is_file()]


class FakeModList:
    def __init__(self, organizer: "FakeOrganizer"):
        self._organizer = organizer

    def allModsByProfilePriority(self) -> list[str]:
        return list(self._organizer.mod_order)

    def state(self, name: str):
        if name in self._organizer.active:
            return mobase.ModState.ACTIVE | mobase.ModState.VALID
        return mobase.ModState.VALID

    def getMod(self, name: str):
        return FakeMod(name, self._organizer.mods / name)

    def priority(self, name: str) -> int:
        return self._organizer.mod_order.index(name)

    def setPriority(self, name: str, priority: int) -> bool:
        order = self._organizer.mod_order
        if name not in order:
            return False
        order.remove(name)
        order.insert(max(0, min(priority, len(order))), name)
        return True

    def setActive(self, name, active: bool = True):
        names = [name] if isinstance(name, str) else list(name)
        changed = 0
        for one in names:
            if one not in self._organizer.mod_order:
                continue
            if active:
                self._organizer.active.add(one)
            else:
                self._organizer.active.discard(one)
            changed += 1
        return bool(changed) if isinstance(name, str) else changed

    def onModStateChanged(self, callback) -> bool:
        return True

    onModInstalled = onModRemoved = onModMoved = onModStateChanged


class FakeDownloadManager:
    """MO2's downloads: a Nexus download "finishes" when the test says so,
    with its .meta beside the archive as MO2 writes it."""

    def __init__(self, organizer: "FakeOrganizer"):
        self.organizer = organizer
        self.asked: list[tuple[int, int]] = []
        self.archives: list[Path] = []
        self.complete: list = []
        self.failed: list = []

    def startDownloadNexusFile(self, mod_id: int, file_id: int) -> int:
        self.asked.append((mod_id, file_id))
        return len(self.asked) - 1

    def onDownloadComplete(self, callback) -> bool:
        self.complete.append(callback)
        return True

    def onDownloadFailed(self, callback) -> bool:
        self.failed.append(callback)
        return True

    def add_archive(self, archive: Path, mod_id: int, file_id: int) -> int:
        archive.with_name(archive.name + ".meta").write_text(
            f"[General]\nmodID={mod_id}\nfileID={file_id}\n", encoding="utf-8"
        )
        self.archives.append(archive)
        return len(self.archives) - 1

    def downloadPath(self, index: int) -> str:
        return str(self.archives[index])


class FakeFeatures:
    def __init__(self):
        self.features = []

    def registerFeature(self, game, feature, priority, replace) -> bool:
        self.features.append(feature)
        return True


class FakeOrganizer:
    def __init__(self, base: Path):
        self.base = base
        self.mods = base / "mods"
        self.overwrite = base / "overwrite"
        self.profile = base / "profiles" / "Default"
        self.plugin_data = base / "plugin_data"
        self.profile.mkdir(parents=True, exist_ok=True)
        self.mods.mkdir(parents=True, exist_ok=True)
        self.overwrite.mkdir(parents=True, exist_ok=True)
        self.game_dir: Path | None = None
        self.mod_order: list[str] = []
        self.active: set[str] = set()
        self.settings: dict[tuple[str, str], object] = {}
        self.persist: dict[tuple[str, str], object] = {}
        self.enabled_plugins: set[str] = set()
        self.started: list[tuple[str, list[str], str]] = []
        self.exit_code = 0
        self.game = None
        self.about_to_run = []
        self._features = FakeFeatures()

    # test helpers

    def add_mod(self, name: str, files: list[str], active: bool = True) -> Path:
        root = self.mods / name
        for relative in files:
            file = root / relative
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(relative.encode())
        self.mod_order.append(name)
        if active:
            self.active.add(name)
        return root

    def origins(self) -> dict[str, Path]:
        """Virtual path (casefolded) -> the real file that wins."""
        winners: dict[str, Path] = {}
        roots = ([self.game_dir] if self.game_dir else []) + [
            self.mods / name for name in self.mod_order if name in self.active
        ] + [self.overwrite]
        for root in roots:
            if root.is_dir():
                for file in root.rglob("*"):
                    if file.is_file():
                        winners[file.relative_to(root).as_posix().casefold()] = file
        return winners

    # IOrganizer

    def gameFeatures(self):
        return self._features

    def managedGame(self):
        return self.game

    def pluginSetting(self, plugin: str, key: str):
        if (plugin, key) in self.settings:
            return self.settings[(plugin, key)]
        if key == "game_installed_mods_action":
            # "ask" opens a dialog: the tests that want it set it
            return "add"
        for setting in self.game.settings():
            if setting.key == key:
                return setting.default_value
        return None

    def setPluginSetting(self, plugin: str, key: str, value) -> None:
        self.settings[(plugin, key)] = value

    def persistent(self, plugin: str, key: str, default=None):
        return self.persist.get((plugin, key), default)

    def setPersistent(self, plugin: str, key: str, value, sync: bool = True) -> None:
        self.persist[(plugin, key)] = value

    def isPluginEnabled(self, name) -> bool:
        return name in self.enabled_plugins

    def modList(self):
        return FakeModList(self)

    def profilePath(self) -> str:
        return str(self.profile)

    def profileName(self) -> str:
        return self.profile.name

    def downloadsPath(self) -> str:
        return str(self.base / "downloads")

    def refresh(self, save_changes: bool = True) -> None:
        self.refreshed = getattr(self, "refreshed", 0) + 1

    def given(self, kind: str, name: str):
        """What a mod was given through setUrl / addCategory."""
        return _ORGANIZERS.get(self.mods, {}).get((kind, name))

    def downloadManager(self):
        if getattr(self, "_downloads", None) is None:
            self._downloads = FakeDownloadManager(self)
        return self._downloads

    def installMod(self, archive: str, name: str = ""):
        """Installs a zip as MO2 would for a simple archive: its files in a
        new mod, active after the refresh, at the end of the list."""
        import zipfile

        name = name or Path(archive).stem
        self.installed_archives = getattr(self, "installed_archives", []) + [archive]
        root = self.mods / name
        root.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(archive) as z:
            z.extractall(root)
        if name not in self.mod_order:
            self.mod_order.append(name)
        return FakeMod(name, root)

    def pluginDataPath(self) -> str:
        return str(self.plugin_data)

    def basePath(self) -> str:
        return str(self.base)

    def onFinishedRun(self, callback) -> bool:
        return True

    def onPluginSettingChanged(self, callback) -> bool:
        return True

    def modsPath(self) -> str:
        return str(self.mods)

    def overwritePath(self) -> str:
        return str(self.overwrite)

    def findFiles(self, path: str, pattern: str) -> list[str]:
        folder = path.replace("\\", "/").strip("/").casefold()
        found = []
        for virtual, real in self.origins().items():
            parent, _, name = virtual.rpartition("/")
            if parent == folder and fnmatch.fnmatch(name, pattern.casefold()):
                found.append(str(real))
        return found

    def virtualFileTree(self):
        return make_tree(sorted(self.origins()))

    def startApplication(self, binary, args, cwd="", *rest):
        self.started.append((str(binary), list(args), str(cwd)))
        for callback in self.about_to_run:
            if not callback(str(binary), cwd, " ".join(args)):
                return 0
        if Path(str(binary)).name.casefold() == "redmod.exe" and self.exit_code == 0:
            deployed = self.overwrite / "r6/cache/modded/final.redscripts"
            deployed.parent.mkdir(parents=True, exist_ok=True)
            deployed.write_text("deployed")
        return 1234

    def waitForApplication(self, handle, refresh=True):
        return (self.exit_code == 0, self.exit_code)

    def onUserInterfaceInitialized(self, callback) -> bool:
        return True

    def onPluginEnabled(self, *args) -> bool:
        return True

    def onAboutToRun(self, callback) -> bool:
        self.about_to_run.append(callback)
        return True

    def onProfileChanged(self, callback) -> bool:
        return True
