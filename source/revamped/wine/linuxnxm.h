#pragma once
#include "protonprefix.h"

namespace mo2r::wine
{
inline bool registerLinuxNxm(const QStringList& domains, const QString& identifier,
                             const QString& instances, const QString& appid,
                             const QString& game, bool force, QString& error)
{
  static const QByteArray handler = R"MO2NXM(
"""Per-user MO2 Revamped handler, installed by the Nexus settings page."""
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

DESKTOP = "mo2-revamped-nxm.desktop"
MIME = "x-scheme-handler/nxm"
DATA = Path(os.environ.get("XDG_DATA_HOME") or Path.home()/".local/share")
BASE = DATA/"mo2-revamped/nxm"
ROUTES = BASE/"routes.json"
DOMAIN = re.compile(r"[a-z0-9_-]+", re.ASCII)
LINK = re.compile(r'nxm://([a-z0-9_-]+)/(?:mods/([1-9][0-9]{0,9})/files/([1-9][0-9]{0,9})|collections/[a-z0-9_-]+/revisions/([1-9][0-9]{0,9}))/?(?:\?[^\s"\\#\x00-\x1f\x7f]*)?', re.I | re.ASCII)

def write(path, data):
    if path.is_file() and path.read_bytes() == data.encode():
        return
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as file:
        file.write(data.encode())
    os.replace(file.name, path)
    return True

def routes():
    entries = json.loads(ROUTES.read_text()) if ROUTES.exists() else {}
    if not isinstance(entries, dict):
        raise ValueError("Invalid Nexus routes.")
    return entries

def default():
    return subprocess.check_output(["xdg-mime", "query", "default", MIME],
                                   text=True, timeout=5).strip()

def managed_prefix(record):
    # data is usually the *game* prefix. The launcher and maintenance
    # lock belong to the separate MO2 installation containing the exe.
    exe = Path(record["exe"]).resolve()
    for name in ("linux", "linux-rc6"):
        prefix = BASE.parent/name
        if exe != (prefix/"pfx/drive_c/MO2 Revamped/ModOrganizer.exe").resolve():
            continue
        # Original RC.6 has neither helper. Never bypass maintenance by
        # falling back to an old Proton command on a partial upgrade.
        if name == "linux" or any(os.path.lexists(prefix/file)
                                  for file in ("launcher.py", "steam.py")):
            return prefix
    return None

def installed(record):
    if not record or not (Path(record["exe"]).is_file() and
                          (Path(record["data"])/"pfx/system.reg").is_file() and
                          (managed_prefix(record) or Path(record["proton"]).is_file())):
        return False
    root = record["root"]
    return not root.startswith("Z:/") or (Path(root[2:])/record["instance"]/"ModOrganizer.ini").is_file()

def register(source, force, domains, exe, instance, root, appid, game):
    bindir = Path(os.environ["PATH"].split(os.pathsep)[0])
    proton = bindir.parent.parent/"proton"
    steam = Path(os.environ["STEAM_COMPAT_CLIENT_INSTALL_PATH"])
    data = Path(os.environ["STEAM_COMPAT_DATA_PATH"]).resolve()
    if not (bindir.is_absolute() and bindir.parts[-2:] == ("files", "bin")
            and proton.is_file() and (data/"pfx/system.reg").is_file()
            and Path(exe).is_file() and steam.is_dir() and instance):
        raise ValueError("This instance needs an initialized Proton prefix.")
    record = dict(proton=str(proton), steam=str(steam), data=str(data), exe=exe,
                  instance=instance, root=root, appid=appid, game=game)
    apps = DATA/"applications"
    apps.mkdir(parents=True, exist_ok=True)
    BASE.mkdir(parents=True, exist_ok=True, mode=0o700)
    with (BASE/"lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        entries = routes()
        for domain in domains.lower().split(","):
            if not DOMAIN.fullmatch(domain):
                continue
            previous = entries.get(domain)
            if (force or not installed(previous)
                    or (previous["exe"], previous["instance"], previous["root"]) == (exe, instance, root)):
                entries[domain] = record
        if not entries:
            raise ValueError("No compatible Nexus domain.")
        handler = BASE/"open.py"
        if any(c in str(handler) for c in '\n\r"\\`$%'):
            raise ValueError("Unsupported XDG directory.")
        desktop = ("[Desktop Entry]\nType=Application\nName=MO2 Revamped\nNoDisplay=true\n"
                   f'Exec=/usr/bin/python3 -I "{handler}" %u\nTerminal=false\nMimeType={MIME};\n')
        current = default()
        write(handler, source)
        write(ROUTES, json.dumps(entries, ensure_ascii=False))
        if write(apps/DESKTOP, desktop):
            import shutil
            if shutil.which("update-desktop-database"):
                try:
                    subprocess.run(["update-desktop-database", str(apps)], timeout=1)
                except (OSError, subprocess.TimeoutExpired):
                    pass  # xdg-mime can still register the explicit default
        if force or not current or current == DESKTOP:
            subprocess.run(["xdg-mime", "default", DESKTOP, MIME], check=True, timeout=5)
            if default() != DESKTOP:
                raise RuntimeError("Linux did not confirm the nxm association.")

def dispatch(url):
    m = LINK.fullmatch(url) if len(url) <= 8192 and url.isascii() else None
    if (not m or any(int(v) > 2147483647 for v in m.groups()[1:] if v)
            or re.search(r"%(?![0-9a-fA-F]{2})", url)):
        raise ValueError("Invalid Nexus link.")
    route = routes().get(m[1].lower())
    if not route:
        raise ValueError("Open the corresponding MO2 instance and associate Nexus links.")
    env = os.environ.copy()
    for key in ("WINEPREFIX", "WINESERVER", "WINELOADER", "PROTON_LOG", "PROTON_LOG_DIR",
                "MO2R_TICKET", "MO2R_INSTANCE", "MO2R_TARGET", "MO2R_GLOBAL_ROOT", "MO2R_NXM_ROOT"):
        env.pop(key, None)
    env["MO2R_NXM_URL"] = url
    prefix = managed_prefix(route)
    if prefix:
        launcher = prefix/"launcher.py"
        marker = prefix/".mo2-linux-rc6"
        if (prefix.is_symlink() or marker.is_symlink() or not marker.is_file()
                or launcher.is_symlink() or not launcher.is_file()):
            raise ValueError("The registered MO2 installation needs repair.")
        # The launcher checks the receipt under its shared lock, reads
        # the selected instance again and locates the current Proton.
        args = ["/usr/bin/python3", "-I", str(launcher), "--nxm"]
        return os.execve(args[0], args, env)
    if not (Path(route["exe"]).is_file() and Path(route["proton"]).is_file()
            and (Path(route["data"])/"pfx/system.reg").is_file()):
        raise ValueError("The registered MO2 installation or prefix is missing.")
    env.update(STEAM_COMPAT_CLIENT_INSTALL_PATH=route["steam"], STEAM_COMPAT_DATA_PATH=route["data"],
               STEAM_COMPAT_INSTALL_PATH=route["game"], SteamAppId=route["appid"],
               SteamGameId=route["appid"], STEAM_COMPAT_APP_ID=route["appid"],
               MO2R_NXM_ROOT=route["root"], WINEDEBUG="-all")
    args = ["/usr/bin/python3", "-E", "-s", route["proton"], "run", route["exe"],
            "-i", route["instance"]]
    os.execve(args[0], args, env)

if __name__ == "__main__":
    try:
        if len(sys.argv) != 2:
            raise ValueError("Expected one Nexus link.")
        dispatch(sys.argv[1])
    except (OSError, KeyError, ValueError, TypeError):
        import shutil
        if shutil.which("notify-send"):
            subprocess.run(["notify-send", "MO2 Revamped", "Check the link and its association in Settings > Nexus."])
        sys.exit(1)

)MO2NXM";
  QTemporaryDir ticket(QDir::tempPath() + "/mo2r-nxm-XXXXXX");
  if (!ticket.isValid() || unixName(ticket.path()).isEmpty()) return false;
  const auto root = unixName(instances);
  if (!instances.isEmpty() && root.isEmpty()) return false;
  const auto script = QStringLiteral(
      "import base64,sys\n"
      "s=base64.b64decode('%1').decode()\n"
      "__name__='register_nxm'\n"
      "exec(s)\n"
      "try:\n"
      " register(s,sys.argv[2]=='1',*sys.argv[3:])\n"
      " result='ok'\n"
      "except Exception as e:\n"
      " result=str(e)\n"
      "write(Path(sys.argv[1])/'result',result)\n").arg(QString::fromLatin1(handler.toBase64()));
  QProcess bridge;
  bridge.setProgram("Z:/usr/bin/python3");
  bridge.setArguments({"-I", "-c", script, unixName(ticket.path()), force ? "1" : "0",
                       domains.join(','), unixName(QCoreApplication::applicationFilePath()),
                       identifier, root.isEmpty() ? QString() : "Z:" + root,
                       appid, unixName(game)});
  if (!bridge.startDetached()) {
    error = bridge.errorString();
    return false;
  }
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < 17000) {
    QFile response(ticket.filePath("result"));
    if (response.open(QIODevice::ReadOnly)) {
      error = QString::fromUtf8(response.read(1024));
      return error == "ok";
    }
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    QThread::msleep(40);
  }
  error = "Linux did not respond to the Nexus registration request.";
  return false;
}
}
