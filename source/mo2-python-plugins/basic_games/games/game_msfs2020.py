import os
import re

from PyQt6.QtCore import QDir

from ..basic_game import BasicGame


class MSFS2020Game(BasicGame):
    Name = "Microsoft Flight Simulator 2020 Support Plugin"
    Author = "Deorder"
    Version = "0.0.1"

    GameName = "Microsoft Flight Simulator 2020"
    GameShortName = "msfs2020"
    GameNexusName = "microsoftflightsimulator"
    GameBinary = r"FlightSimulator.exe"
    GameSteamId = [1250410]
    GameSupportURL = (
        r"https://github.com/ModOrganizer2/modorganizer-basic_games/wiki/"
        "Game:-Microsoft-Flight-Simulator-(2020)"
    )

    def dataDirectory(self) -> QDir:
        # Find and use package path specified in Asobo engine options
        AppDataPath = os.path.expandvars(r"%APPDATA%\Microsoft Flight Simulator")
        UserCfgPath = os.path.join(AppDataPath, "UserCfg.opt")
        InstalledPackagesPathPattern = re.compile(
            r'InstalledPackagesPath\s*=\s*"(.*)"', re.IGNORECASE
        )
        # MO2 Revamped: a missing UserCfg.opt means the default folder, and the
        # path is the quoted group, not the whole "InstalledPackagesPath = ..." text
        try:
            with open(UserCfgPath, newline="", encoding="utf-8", errors="replace") as f:
                for line in f:
                    match = InstalledPackagesPathPattern.search(line)
                    if match:
                        return QDir(os.path.join(match.group(1), "Community"))
        except OSError:
            pass
        return QDir(os.path.join(AppDataPath, "Packages", "Community"))
