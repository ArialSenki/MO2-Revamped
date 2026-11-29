from pathlib import Path
from typing import List

import mobase
from PyQt6.QtCore import QDir

from ..basic_features import BasicGameSaveGameInfo
from ..basic_features.basic_save_game_info import BasicGameSaveGame
from ..basic_game import BasicGame


class Witcher2SaveGame(BasicGameSaveGame):
    def allFiles(self):
        # MO2 Revamped: full paths, as MO2 deletes and transfers them; the bare
        # names were taken relative to MO2's own folder. The picture only when
        # there is one.
        files = [str(self._filepath)]
        picture = self._filepath.with_name(
            self._filepath.name.replace(".sav", "_640x360.bmp")
        )
        if picture.is_file():
            files.append(str(picture))
        return files


class Witcher2Game(BasicGame):
    Name = "Witcher 2 Support Plugin"
    Author = "DefinitelyNotSade"
    Version = "1.0.0"

    GameName = "The Witcher 2: Assassins of Kings"
    GameShortName = "witcher2"
    GaneNexusHame = "witcher2"
    # GameNexusId = 952
    GameSteamId = 20920
    GameGogId = 1207658930
    GameLauncher = "Launcher.exe"
    GameBinary = "bin/witcher2.exe"
    GameDataPath = "CookedPC"
    GameSaveExtension = "sav"
    GameDocumentsDirectory = "%DOCUMENTS%/witcher 2/Config"
    GameSavesDirectory = "%GAME_DOCUMENTS%/../gamesaves"

    def init(self, organizer: mobase.IOrganizer):
        super().init(organizer)
        self._register_feature(
            BasicGameSaveGameInfo(
                lambda s: Path(str(s.parent) + "\\" + s.stem + "_640x360").with_suffix(
                    ".bmp"
                )
            )
        )
        return True

    def iniFiles(self):
        return [
            "User.ini",
            "Rendering.ini",
            "Community.ini",
            "UserContent.ini",
            "DIMapping.ini",
            "Input_QWERTY.ini",
            "Input_AZERTY.ini",
            "Input_QWERTZ.ini",
        ]

    def listSaves(self, folder: QDir) -> List[mobase.ISaveGame]:
        ext = self._mappings.savegameExtension.get()
        return [
            Witcher2SaveGame(path)
            for path in Path(folder.absolutePath()).glob(f"*.{ext}")
        ]
