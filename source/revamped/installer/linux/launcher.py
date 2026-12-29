"""Start one managed MO2 installation, including links from the Linux NXM handler."""
import fcntl
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

TITLE = "MO2 Revamped"
REPAIR = "La instalación está incompleta. Vuelve a abrir el instalador de Linux."
ASSOCIATE = ("Abre la instancia del juego en esta instalación de MO2 y vuelve a "
             "registrar los enlaces en Ajustes → Nexus.")
INVALID = "El enlace de descarga de Nexus no es válido."
# Keep in sync with wine/linuxnxm.h. Do not decode or re-encode signed URLs.
LINK = re.compile(
    r'nxm://([a-z0-9_-]+)/(?:mods/([1-9][0-9]{0,9})/files/([1-9][0-9]{0,9})'
    r'|collections/[a-z0-9_-]+/revisions/([1-9][0-9]{0,9}))/?(?:\?[^\s"\\#\x00-\x1f\x7f]*)?',
    re.I | re.ASCII)


class LaunchError(Exception):
    """A message safe to display even when invoked with a private download link."""


def _tr(es, en):
    # Also needed before steam.py is available, e.g. for an incomplete install.
    for key in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"):
        locale = os.environ.get(key)
        if locale:
            return es if re.split(r"[:._-]", locale, maxsplit=1)[0].lower() == "es" else en
    return en


def _repair():
    return _tr(REPAIR, "The installation is incomplete. Reopen the Linux installer.")


def _associate():
    return _tr(ASSOCIATE, "Open the game instance in this copy of MO2 and register "
               "download links again under Settings → Nexus.")


def _invalid():
    return _tr(INVALID, "The Nexus download link is invalid.")


def require(condition, message):
    if not condition:
        raise LaunchError(message)


def steam_module(base):
    # -I excludes the script directory. Load the installed helper by exact path
    # rather than making the entire prefix or the caller's directory importable.
    helper = base / "steam.py"
    require(helper.is_file() and not helper.is_symlink(), _repair())
    spec = importlib.util.spec_from_file_location("mo2_revamped_steam", helper)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def verify(base, exe):
    receipt = base / "versions.json"
    require(receipt.is_file() and not receipt.is_symlink(), _repair())
    state = json.loads(receipt.read_bytes())
    require(isinstance(state, dict), _repair())
    require("pending" not in state, _tr(
        "Se interrumpió la actualización. Vuelve a abrir el instalador de Linux "
        "para recuperar la versión anterior.",
        "The update was interrupted. Reopen the Linux installer to restore "
        "the previous version."))
    require((base / "pfx/system.reg").is_file() and (base / "version").is_file()
            and exe.is_file() and not exe.is_symlink(), _repair())
    digest = hashlib.sha256()
    with exe.open("rb") as file:
        for block in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(block)
    require(isinstance(state.get("active"), dict)
            and state["active"].get("ModOrganizer.exe") == digest.hexdigest(),
            _tr("El ejecutable de MO2 no coincide con la versión instalada. "
                "Verifica los archivos antes de abrir el programa.",
                "The MO2 executable does not match the installed version. "
                "Verify the files before opening MO2."))


def link_argument(args):
    # open.py uses only --nxm and passes the URL through the environment.
    if args == ["--nxm"]:
        return os.environ.get("MO2R_NXM_URL", "")
    if len(args) == 2 and args[0] == "--nxm":
        return args[1]
    if len(args) == 1 and args[0].lower().startswith("nxm:"):
        return args[0]
    require(not any(a == "--nxm" or "nxm:" in a.lower() for a in args), _invalid())
    return None


def nexus(steam, root, base, exe, url):
    match = LINK.fullmatch(url) if len(url) <= 8192 and url.isascii() else None
    require(match and all(int(n) <= 2147483647 for n in match.groups()[1:] if n)
            and not re.search(r"%(?![0-9a-fA-F]{2})", url), _invalid())
    data_home = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    try:
        routes = json.loads((data_home / "mo2-revamped/nxm/routes.json").read_bytes())
        route = routes[match[1].lower()]
        data, game = Path(route["data"]), Path(route["game"])
        instance, instances, appid = route["instance"], route["root"], route["appid"]
        require(all(isinstance(v, str) for v in (instance, instances, appid))
                and instance and instance not in (".", "..")
                and Path(route["exe"]).resolve() == exe.resolve()
                and game.is_absolute() and game.is_dir() and data.is_absolute()
                and (data / "pfx/system.reg").is_file(), _associate())
        if instances:
            require(instances.startswith("Z:/") and Path(instance).name == instance
                    and (Path(instances[2:]) / instance / "ModOrganizer.ini").is_file(),
                    _associate())
        private_prefix = data.resolve() == base
        if not private_prefix:
            require(re.fullmatch(r"[0-9]+", appid), _associate())
            # Registration canonicalises data, including an externally stored
            # compatdata prefix symlinked from the game's Steam library.
            expected = game.parent.parent / "compatdata" / appid
            require((data.name == appid and data.parent.name == "compatdata")
                    or (expected.is_dir() and expected.samefile(data)), _associate())
            require((data / "version").read_bytes() == (base / "version").read_bytes(),
                    _tr("El juego y MO2 usan versiones distintas de Proton. Abre el juego "
                        "con Proton Experimental antes de repetir la descarga.",
                        "The game and MO2 use different Proton versions. Start the game "
                        "with Proton Experimental before retrying the download."))
    except (OSError, KeyError, TypeError, ValueError, RuntimeError) as error:
        raise LaunchError(_associate()) from error
    env = steam.environment(root, data, appid, game)
    env.update(MO2R_NXM_URL=url, MO2R_NXM_ROOT=instances)
    if private_prefix:
        # A handoff after commandline.cpp consumes the URL would lose it. A
        # normal game prefix is already active and needs no override.
        env["MO2R_AUTO_PREFIX"] = "0"
    return env, ["-i", instance]


def launch(base, args):
    marker = base / ".mo2-linux-rc6"
    exe = base / "pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
    require(marker.is_file() and not marker.is_symlink(), _repair())
    with marker.open("rb") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_SH | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise LaunchError(_tr(
                "El instalador está trabajando. Espera a que termine antes de abrir MO2.",
                "The installer is running. Wait for it to finish before opening MO2.")) from error
        require(lock.read() == b"ready", _repair())
        verify(base, exe)
        steam = steam_module(base)
        try:
            root = steam.steam_root()
            runtime = steam.scan(root, (steam.PROTON,)).get(steam.PROTON)
        except RuntimeError as error:
            raise LaunchError(str(error)) from error
        require(runtime, _tr("No se encontró Proton Experimental listo para usar. "
                             "Instálalo o termina su actualización en Steam.",
                             "Proton Experimental is unavailable. Install it or "
                             "finish its update in Steam."))
        url = link_argument(args)
        if url is not None:
            env, args = nexus(steam, root, base, exe, url)
        else:
            env = steam.environment(root, base)
            if os.environ.get("MO2R_AUTO_PREFIX") == "0":
                env["MO2R_AUTO_PREFIX"] = "0"
        env["WINEDEBUG"] = "-all"
        command = ["/usr/bin/python3", "-E", "-s", str(runtime / "proton"),
                   "run", str(exe), *args]
        # A shared lock allows a running instance to receive new downloads.
        # After a handoff to a game prefix, the installer also checks /proc.
        return subprocess.run(command, env=env, cwd=exe.parent, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode


def report(message):
    print(f"{TITLE} · {message}", file=sys.stderr)
    if sys.stderr.isatty() or not (os.getenv("DISPLAY") or os.getenv("WAYLAND_DISPLAY")):
        return
    env = {k: v for k, v in os.environ.items() if not k.startswith("MO2R_")}
    try:
        if shutil.which("zenity"):
            subprocess.run(["zenity", "--error", "--no-markup", "--title=" + TITLE,
                            "--width=450", "--text=" + message], env=env)
        elif shutil.which("notify-send"):
            subprocess.run(["notify-send", TITLE, message], timeout=5, env=env)
    except (OSError, subprocess.TimeoutExpired):
        pass


def main():
    try:
        require(os.geteuid() != 0, _tr("Abre MO2 como usuario normal, sin sudo.",
                                      "Open MO2 as a regular user without sudo."))
        code = launch(Path(__file__).resolve().parent, sys.argv[1:])
        if code:
            report(_tr(f"Proton terminó con código {code}. Comprueba Steam y los "
                       "archivos de MO2 antes de volver a intentarlo.",
                       f"Proton exited with code {code}. Check Steam and the MO2 "
                       "files before trying again."))
        return code
    except LaunchError as error:
        report(str(error))
    except (OSError, ValueError, TypeError, RuntimeError, ImportError, SyntaxError):
        report(_repair())
    return 1


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    sys.exit(main())
