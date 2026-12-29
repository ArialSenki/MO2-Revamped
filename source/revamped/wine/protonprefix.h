#pragma once
#include "linuxsteam.h"
#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QThread>
#include <QEventLoop>

namespace mo2r::wine
{
constexpr int prefixTransferred = 0x4d32;
constexpr int instanceCancelled = 0x4d33;
inline QString unixName(const QString& path)
{
  using Convert = char* (WINAPI*)(LPCWSTR);
  static auto convert = reinterpret_cast<Convert>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "wine_get_unix_file_name"));
  if (!convert || path.isEmpty()) return {};
  auto raw = convert(QDir::toNativeSeparators(path).toStdWString().c_str());
  if (!raw) return {};
  const auto name = QString::fromUtf8(raw);
  HeapFree(GetProcessHeap(), 0, raw);
  return name.startsWith('/') ? name : QString();
}

inline QString& globalRoot()
{
  static QString root;
  return root;
}

inline bool acceptPrefix(QString& identifier)
{
  if (!nativeWine()) return true;
  const auto ticket = qEnvironmentVariable("MO2R_TICKET");
  if (ticket.isEmpty()) return true;
  const auto target = qEnvironmentVariable("MO2R_TARGET");
  const auto current = qEnvironmentVariable("WINEPREFIX");
  identifier = qEnvironmentVariable("MO2R_INSTANCE");
  globalRoot() = qEnvironmentVariable("MO2R_GLOBAL_ROOT");
  for (auto key : {"MO2R_TICKET", "MO2R_TARGET", "MO2R_INSTANCE", "MO2R_GLOBAL_ROOT"})
    qunsetenv(key);
  if (!ticket.startsWith("Z:/") || !QFileInfo(ticket).fileName().startsWith("mo2r-prefix-") ||
      !target.startsWith('/') || current.isEmpty() ||
      QFileInfo("Z:" + current) != QFileInfo("Z:" + target)) return false;
  QFile started(ticket + "/started");
  return started.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}

enum class Transfer { Skip, Started, Failed };
inline Transfer selectPrefix(const QString& id, const QString& shortName,
                             const QString& folder, const QString& identifier,
                             const QString& instances, QString& error)
{
  if (!nativeWine() || qEnvironmentVariableIsEmpty("STEAM_COMPAT_DATA_PATH") ||
      qEnvironmentVariable("MO2R_AUTO_PREFIX") == "0") return Transfer::Skip;
  for (const auto& entry : LinuxSteam().find(id, shortName)) {
    if (entry.active || entry.prefix.isEmpty() ||
        QFileInfo(entry.game) != QFileInfo(folder)) continue;
    const auto exe = unixName(QCoreApplication::applicationFilePath());
    const auto root = unixName(instances);
    QTemporaryDir ticket(QDir::tempPath() + "/mo2r-prefix-XXXXXX");
    const auto path = unixName(ticket.path());
    if (!ticket.isValid() || path.isEmpty() || exe.isEmpty() ||
        (!instances.isEmpty() && root.isEmpty()) || !QFileInfo("Z:/usr/bin/python3").isFile()) {
      error = "Cannot access Python 3 or the Linux paths for Proton.";
      return Transfer::Failed;
    }
    static const QByteArray script = R"MO2PY(
# Embedded in ModOrganizer.exe. Executed by the system Python, never a shell.
import os, sys, subprocess, time
from pathlib import Path
ticket, appid, game, prefix, exe, instance, root, *args = sys.argv[1:]
work = Path(ticket)
env = os.environ.copy()
def fail(reason):
    (work / "failed").write_text(reason, encoding="utf-8")
    sys.exit(1)
try:
    # Reuse the Proton runtime that is already running MO2.
    bindir = Path(env["PATH"].split(os.pathsep)[0])
    proton = bindir.parent.parent / "proton"
    if not bindir.is_absolute() or bindir.parts[-2:] != ("files", "bin") or not proton.is_file():
        fail("Proton runtime not found")
    source = Path(env["STEAM_COMPAT_DATA_PATH"])
    target = Path(prefix).parent
    if not appid.isdecimal() or target.name != appid or target.parent.name != "compatdata":
        fail("Invalid Proton prefix")
    if (source / "version").read_bytes() != (target / "version").read_bytes():
        fail("Different Proton versions. Start the game with the same Proton version first.")
    if not Path(exe).is_file() or not Path(game).is_dir():
        fail("Game or MO2 path unavailable")
    for key in ("WINEPREFIX", "WINESERVER", "WINELOADER", "WINELOADERNOEXEC",
                "WINEDLLPATH", "WINE_GST_REGISTRY_DIR", "WINE_SERVER_FD",
                "STEAM_COMPAT_SHADER_PATH", "STEAM_COMPAT_TRANSCODED_MEDIA_PATH",
                "STEAM_COMPAT_MEDIA_PATH", "STEAM_COMPAT_INSTALL_PATH"):
        env.pop(key, None)
    env.update(STEAM_COMPAT_DATA_PATH=str(target), STEAM_COMPAT_INSTALL_PATH=game,
               SteamAppId=appid, SteamGameId=appid, STEAM_COMPAT_APP_ID=appid,
               MO2R_TICKET="Z:"+ticket, MO2R_TARGET=prefix, MO2R_INSTANCE=instance,
               MO2R_GLOBAL_ROOT=root)
    # Steam's Windows helper reports CreateProcess errors on the steam channel.
    # Limit diagnostic collection to this invocation. Never replay a game exit.
    env["WINEDEBUG"] = env.get("WINEDEBUG", "-all") + ",err+steam"
    logfile = Path(env.get("PROTON_LOG_DIR", env["HOME"])) / ("steam-" + appid + ".log")
    def logstamp():
        try:
            if env.get("PROTON_LOG", "0") != "0" and not logfile.is_symlink() and logfile.is_file():
                stat = logfile.stat()
                return stat.st_ino, stat.st_mtime_ns
        except OSError:
            pass
        return None
    def creation_error(line):
        return (b"err:steam:run_process Failed to create process" in line and
                b"modorganizer.exe" in line.lower() and line.rstrip().endswith(b": 731"))
    for attempt in range(2):
        before = logstamp()
        if not work.is_dir() or (work / "started").exists():
            break
        failed731 = False
        with subprocess.Popen(["/usr/bin/python3", "-E", "-s", str(proton), "run", exe, *args],
                              env=env, stderr=subprocess.PIPE, stdout=subprocess.DEVNULL) as child:
            for line in child.stderr:
                if creation_error(line):
                    failed731 = True
        if not work.is_dir() or (work / "started").exists():
            break
        after = logstamp()
        if after and after != before:
            with logfile.open("rb") as stream:
                stream.seek(max(0, os.fstat(stream.fileno()).st_size - 65536))
                failed731 |= any(creation_error(line) for line in stream)
        if attempt or not failed731:
            fail("Proton could not start MO2 (731)" if failed731 else "Proton exited before MO2 started")
        (work / "retry").touch()
        time.sleep(2)
except (OSError, KeyError) as error:
    if work.is_dir():
        fail(str(error))

)MO2PY";
    QProcess bridge;
    bridge.setProgram("Z:/usr/bin/python3");
    bridge.setArguments(QStringList{"-I", "-c",
        "import base64;exec(base64.b64decode('" + QString::fromLatin1(script.toBase64()) + "'))",
        path, id, entry.game.mid(2), entry.prefix.mid(2), exe, identifier,
        root.isEmpty() ? QString() : "Z:" + root} + QCoreApplication::arguments().mid(1));
    if (!bridge.startDetached()) {
      error = bridge.errorString();
      return Transfer::Failed;
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 30000) {
      if (QFileInfo::exists(ticket.filePath("started"))) return Transfer::Started;
      QFile failed(ticket.filePath("failed"));
      if (failed.open(QIODevice::ReadOnly)) {
        error = QString::fromUtf8(failed.read(1024));
        return Transfer::Failed;
      }
      QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
      QThread::msleep(100);
    }
    error = "The target Proton prefix did not respond within 30 seconds.";
    return Transfer::Failed;
  }
  return Transfer::Skip;
}
} // namespace mo2r::wine
