import struct
from pathlib import Path

import mobase
from PyQt6.QtGui import QImage

from ..basic_features import BasicGameSaveGameInfo
from ..basic_game import BasicGame


class DarkMessiahOfMightAndMagicGame(BasicGame):
    Name = "Dark Messiah of Might and Magic Support Plugin"
    Author = "Holt59"
    Version = "0.1.0"

    GameName = "Dark Messiah of Might & Magic"
    GameShortName = "darkmessiahofmightandmagic"
    GameNexusName = "darkmessiahofmightandmagic"
    GameNexusId = 628
    GameSteamId = 2100
    GameBinary = "mm.exe"
    GameDataPath = "mm"
    GameSupportURL = (
        r"https://github.com/ModOrganizer2/modorganizer-basic_games/wiki/"
        "Game:-Dark-Messiah-of-Might-&-Magic"
    )

    GameDocumentsDirectory = "%GAME_PATH%/mm"
    GameSavesDirectory = "%GAME_PATH%/mm/SAVE"
    GameSaveExtension = "sav"

    def _read_save_tga(self, filepath: Path) -> QImage | None:
        # Qt TGA reader does not work for TGA, I hope that all files
        # have the same format:
        # MO2 Revamped: no .tga next to the save (or a cut one) is no preview,
        # not an error out of the save list's tooltip
        try:
            with open(
                filepath.parent.joinpath(filepath.name.replace(".sav", ".tga")), "rb"
            ) as fp:
                data = fp.read()
            _, _, w, h, bpp, _ = struct.unpack("<HHHHBB", data[8:18])
        except (OSError, struct.error):
            return None
        if bpp != 24:
            return None
        # MO2 Revamped: Qt was given neither the line length (it took rows as
        # 4-byte aligned) nor a check that the pixels are all there (a header
        # bigger than its file was read past the end); the copy owns its pixels
        pixels = data[18 : 18 + w * h * 3]
        if w == 0 or h == 0 or len(pixels) < w * h * 3:
            return None
        return QImage(pixels, w, h, w * 3, QImage.Format.Format_RGB888).copy()

    def init(self, organizer: mobase.IOrganizer):
        super().init(organizer)
        self._register_feature(BasicGameSaveGameInfo(self._read_save_tga))
        return True
