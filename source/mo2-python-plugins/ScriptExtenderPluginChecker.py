from enum import Enum, auto
from pathlib import Path
import re
from collections import namedtuple

from PyQt6.QtCore import QCoreApplication, qDebug

try:
    import mobase
except ImportError:
    import mock_mobase as mobase


class PluginMessage():
    kUnknownOrigin = "<unknown>"

    def __init__(self, pluginPath, organizer):
        self._pluginPath = Path(pluginPath)
        try:
            self._pluginOrigin = organizer.getFileOrigins(
                str(self._pluginPath.relative_to(organizer.managedGame().dataDirectory().absolutePath())))[0]
        except:
            self._pluginOrigin = PluginMessage.kUnknownOrigin

    def successful(self):
        return not self.valid()

    def valid(self):
        return self._pluginOrigin != PluginMessage.kUnknownOrigin

    def asMessage(self):
        return self.tr("{0} ({1})").format(self._pluginPath.name, self._pluginOrigin)

    def tr(self, str):
        return QCoreApplication.translate("PluginMessage", str)

    def pluginPath(self):
        return self._pluginPath

    messageTypes = []

    @staticmethod
    def registerMessageType(messageType):
        PluginMessage.messageTypes.append(messageType)

    @staticmethod
    def PluginMessageFactory(line, organizer):
        parsed = PluginMessage.parseLine(line)
        return parsed[0](parsed[1], organizer) if parsed else None

    @staticmethod
    def parseLine(line):
        """The message class and the match for a log line, or None."""
        for messageType in PluginMessage.messageTypes:
            match = messageType[0].fullmatch(line)
            if match:
                return messageType[1], match
        return None


class NormalPluginMessage(PluginMessage):
    def __init__(self, match, organizer):
        super(NormalPluginMessage, self).__init__(match.group("pluginPath"), organizer)
        self.__infoVersion = int(match.group("infoVersion"), 16)
        self.__name = match.group("name")
        self.__version = int(match.group("version"), 16)
        self.__loadStatus = match.group("loadStatus")

    def successful(self):
        return not self.valid() or self.__loadStatus == "loaded correctly" or self.__loadStatus == "no version data"

    def asMessage(self):
        return self.tr("{0} version {1} ({2}, {4}) {3}.").format(self.__name, self.__version, self._pluginPath.name,
                                                                   self.__trLoadStatus(), self._pluginOrigin)

    def __trLoadStatus(self):
        # We need to list the possible options so they get detected as translatable strings.
        loadStatusTranslations = {
            "loaded correctly": self.tr("loaded correctly"),
            # Messages taken from SKSE64 2.1.3
            "disabled, address library needs to be updated": self.tr("disabled, address library needs to be updated"),
            "disabled, fatal error occurred while loading plugin": self.tr(
                "disabled, fatal error occurred while loading plugin"),
            "disabled, bad version data": self.tr("disabled, bad version data"),
            "disabled, no name specified": self.tr("disabled, no name specified"),
            "disabled, unsupported version independence method": self.tr(
                "disabled, unsupported version independence method"),
            "disabled, incompatible with current runtime version": self.tr(
                "disabled, incompatible with current runtime version"),
            "disabled, requires newer script extender": self.tr("disabled, requires newer script extender"),
            # Legacy messages
            "reported as incompatible during query": self.tr("reported as incompatible during query"),
            "reported as incompatible during load": self.tr("reported as incompatible during load"),
            "disabled, fatal error occurred while checking plugin compatibility": self.tr(
                "disabled, fatal error occurred while checking plugin compatibility"),
            "disabled, fatal error occurred while querying plugin": self.tr(
                "disabled, fatal error occurred while querying plugin"),
        }
        if self.__loadStatus in loadStatusTranslations:
            return loadStatusTranslations[self.__loadStatus]
        else:
            # There's a blacklist of known broken plugins that get excluded, each with their own reason.
            # We aren't translating that.
            return self.__loadStatus

    def tr(self, str):
        return QCoreApplication.translate("NormalPluginMessage", str)


PluginMessage.registerMessageType((re.compile(
    r"plugin (?P<pluginPath>.+) \((?P<infoVersion>[\dA-Fa-f]{8}) (?P<name>.*) (?P<version>[\dA-Fa-f]{8})\) (?P<loadStatus>.+?)(?P<errorCode> \d+)?( \(handle \d+\))?\s$"),
                                   NormalPluginMessage))


class CouldntLoadPluginMessage(PluginMessage):
    def __init__(self, match, organizer):
        super(CouldntLoadPluginMessage, self).__init__(match.group("pluginPath"), organizer)
        self.__lastError = int(match.group("lastError"))
        self.__scriptExtenderDetails = match.group("seDetails")
        if not self.__scriptExtenderDetails or self.__scriptExtenderDetails.isspace():
            self.__scriptExtenderDetails = ""

    def successful(self):
        return not self.valid()

    def asMessage(self):
        if self.__lastError == 126:
            message = self.tr("{0} ({2}): a DLL it needs is missing (error {1}). {3}")
        elif self.__lastError == 193:
            message = self.tr("{0} ({2}): it, or a DLL it needs, is 32-bit where the game is 64-bit (or the other way round), or the file is damaged (error {1}).")
        else:
            message = self.tr("{0} ({2}): Windows couldn't load it (error {1}).")

        return message.format(self._pluginPath.name, self.__lastError, self._pluginOrigin, self.__scriptExtenderDetails)

    def tr(self, str):
        return QCoreApplication.translate("CouldntLoadPluginMessage", str)


PluginMessage.registerMessageType((re.compile(
    r"couldn't load plugin (?P<pluginPath>.+) \(Error (code )?(?P<lastError>[-+]?\d+)(:\s*(?P<seDetails>.*))?\)\s"),
                                   CouldntLoadPluginMessage))


class NotAPluginMessage(PluginMessage):
    def __init__(self, match, organizer):
        super(NotAPluginMessage, self).__init__(match.group("pluginPath"), organizer)

    def successful(self):
        return not self.valid()

    def asMessage(self):
        return self.tr("{0} ({1}): not a script extender plugin.").format(self._pluginPath.name,
                                                                                             self._pluginOrigin)

    def tr(self, str):
        return QCoreApplication.translate("NotAPluginMessage", str)


PluginMessage.registerMessageType((re.compile(
    # grouped: an ungrouped "|" split the whole pattern, so it never matched (MO2 Revamped)
    r"plugin (?P<pluginPath>.+) does not appear to be an (?:SK|F4|NV|FO|OB)SE plugin\s"),
                                   NotAPluginMessage))


class LogLocation(Enum):
    DOCS = auto()
    INSTALL = auto()


class ScriptExtenderPluginChecker(mobase.IPluginDiagnose):
    GameType = namedtuple(("GameType"), ("base", "gameSuffix", "editorSuffix"))
    supportedGames = {
        "Skyrim": GameType(LogLocation.DOCS, Path("SKSE") / "skse.log", Path("SKSE") / "skse_editor.log"),
        "Skyrim Special Edition": GameType(LogLocation.DOCS, Path("SKSE") / "skse64.log", None),
        # No editor log defined
        "Skyrim VR": GameType(LogLocation.DOCS, Path("SKSE") / "sksevr.log", None),  # No editor log defined
        # "Enderal" : GameType(LogLocation.DOCS, Path("")),
        "Fallout 4": GameType(LogLocation.DOCS, Path("F4SE") / "f4se.log", None),  # No editor log defined
        "Fallout 4 VR": GameType(LogLocation.DOCS, Path("F4SE") / "f4sevr.log", None),  # MO2 Revamped
        "Oblivion": GameType(LogLocation.INSTALL, Path("obse.log"), Path("obse_editor.log")),
        "New Vegas": GameType(LogLocation.INSTALL, Path("nvse.log"), Path("nvse_editor.log")),
        "TTW": GameType(LogLocation.INSTALL, Path("nvse.log"), Path("nvse_editor.log")),
        "Fallout 3": GameType(LogLocation.INSTALL, Path("fose.log"), Path("fose_editor.log"))
    }

    def __init__(self):
        super(ScriptExtenderPluginChecker, self).__init__()
        self.__organizer = None
        # MO2 Revamped: each log's parsed lines by path, kept while its size
        # and modification time stay the same; the problem checks ran the
        # regular expressions over the whole log every time
        self.__parsedLogs = {}

    def init(self, organizer):
        self.__organizer = organizer

        organizer.onFinishedRun(lambda a, b: self._invalidate())

        return True

    def name(self):
        return "Script Extender Plugin Load Checker"

    def localizedName(self):
        return self.tr("Script Extender Plugin Load Checker")

    def author(self):
        return "AnyOldName3"

    def description(self):
        return self.tr("Reads the script extender's log and reports the plugins (DLLs) that "
                       "didn't load.")

    def version(self):
        return mobase.VersionInfo(1, 2, 0, 0)

    def requirements(self):
        return [
            mobase.PluginRequirementFactory.gameDependency(self.supportedGames)
        ]

    def settings(self):
        return []

    def activeProblems(self):
        if self.__scanLog():
            return [0]
        else:
            return []

    def shortDescription(self, key):
        return self.tr("Some script extender plugins didn't load")

    def fullDescription(self, key):
        pluginList = self.__listBadPluginMessagess()
        pluginListString = "\n  • " + ("\n  • ".join(pluginList))
        # MO2 Revamped: what happened and what to do, in plain words
        return self.tr("The script extender's log from the last time the game or its editor "
                       "ran says these plugins didn't load:{0}\n\n"
                       "What you can do:\n"
                       "  \u2022 Update the mod, or the plugin it comes with: a game update "
                       "often needs new versions of them.\n"
                       "  \u2022 Turn off the mod, or hide the plugin's file in it.\n\n"
                       "MO2 reads the log again after the game or the editor runs.").format(pluginListString)

    def hasGuidedFix(self, key):
        return False

    def startGuidedFix(self, key):
        pass

    def tr(self, str):
        return QCoreApplication.translate("ScriptExtenderPluginChecker", str)

    def __parsedLog(self, path):
        """The (message class, match) pairs of a log's plugin lines; [] with no
        log. The plugins' origins are looked up again on every check, since
        turning a mod on or off changes them without touching the log."""
        try:
            stat = path.stat()
        except OSError:
            self.__parsedLogs.pop(str(path), None)
            return []
        key = (stat.st_size, stat.st_mtime_ns)
        cached = self.__parsedLogs.get(str(path))
        if cached is not None and cached[0] == key:
            return cached[1]
        parsed = []
        # MO2 Revamped: a byte cp1252 has no character for (a path written in
        # UTF-8, as Cyrillic often is) raised, and the whole log was ignored
        with path.open('r', encoding='cp1252', errors='replace') as logFile:
            for line in logFile:
                result = PluginMessage.parseLine(line)
                if result:
                    parsed.append(result)
        self.__parsedLogs[str(path)] = (key, parsed)
        return parsed

    def __scanLog(self):
        return len(self.__listBadPluginMessagess()) > 0

    def __listBadPluginMessagess(self):
        base, gameSuffix, editorSuffix = self.supportedGames[self.__organizer.managedGame().gameName()]

        if base == LogLocation.DOCS:
            base = Path(self.__organizer.managedGame().documentsDirectory().absolutePath())
        elif base == LogLocation.INSTALL:
            base = Path(self.__organizer.managedGame().gameDirectory().absolutePath())

        messageList = []
        editorMessageList = []
        gameMessageList = []

        if gameSuffix is not None:
            gameLogPath = base / gameSuffix
            try:
                for messageType, match in self.__parsedLog(gameLogPath):
                    gameMessageList.append(messageType(match, self.__organizer))
            except Exception as e:
                qDebug(str(e))
                # There's almost certainly just no log yet
                pass

        if editorSuffix is not None:
            editorLogPath = base / editorSuffix
            try:
                for messageType, match in self.__parsedLog(editorLogPath):
                    editorMessageList.append(messageType(match, self.__organizer))
            except Exception as e:
                qDebug(str(e))
                # There's almost certainly just no log yet
                pass

        # Search each list for plugins that are not successful in either list
        for gameMessage in gameMessageList:
            if not gameMessage.successful():
                for editorMessage in editorMessageList:
                    if gameMessage.pluginPath() == editorMessage.pluginPath() and editorMessage.successful():
                        break
                else:
                    message = gameMessage.asMessage()
                    if message not in messageList:
                        messageList.append(message)

        for editorMessage in editorMessageList:
            if not editorMessage.successful():
                for gameMessage in gameMessageList:
                    if editorMessage.pluginPath() == gameMessage.pluginPath() and gameMessage.successful():
                        break
                else:
                    message = editorMessage.asMessage()
                    if message not in messageList:
                        messageList.append(message)

        return messageList


def createPlugin():
    return ScriptExtenderPluginChecker()
