"""Installer and revision manager for MO2 Revamped under native Steam. No persistent launcher."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time
import zipfile

HOME = Path.home()
DATA = Path(os.environ.get("XDG_DATA_HOME") or HOME / ".local/share")
BASE = DATA / "mo2-revamped/linux-rc6"
DESKTOP = DATA / "applications/mo2-revamped-linux-rc6.desktop"
EXE = BASE / "pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
GAMES = {"22380": ("Fallout New Vegas", "FalloutNV.exe"),
         "489830": ("Skyrim SE", "SkyrimSE.exe")}
PROTON = "1493710"
TITLE = "MO2 Revamped 2.0.0-rc.6 · Linux Dev Preview 1"
ZEN = shutil.which("zenity") if os.getenv("DISPLAY") or os.getenv("WAYLAND_DISPLAY") else None
progress = None


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def status(percent, message):
    print(message, flush=True)
    if progress and progress.poll() is None:
        try:
            print(f"# {message}\n{percent}", file=progress.stdin, flush=True)
        except BrokenPipeError:
            pass


def steam_root():
    for path in (HOME / ".steam/root", HOME / ".steam/steam", DATA / "Steam",
                 HOME / ".local/share/Steam"):
        if (path / "steamapps/libraryfolders.vdf").is_file():
            return path.resolve()
    raise RuntimeError("Instala Steam nativo e inicia sesión una vez. Steam Flatpak no está validado.")


def scan(root):
    vdf = (root / "steamapps/libraryfolders.vdf").read_text(errors="replace")
    found = {}
    paths = re.findall(r'(?im)^\s*"(?:path|[0-9]+)"\s*"(/[^"\r\n]+)"', vdf)
    for library in dict.fromkeys([root, *(Path(p).resolve() for p in paths)]):
        apps = library / "steamapps"
        for appid in (*GAMES, PROTON):
            acf = apps / f"appmanifest_{appid}.acf"
            if not acf.is_file():
                continue
            fields = dict(re.findall(r'(?m)^\s*"([^"]+)"\s*"([^"]*)"', acf.read_text(errors="replace")))
            name = fields.get("installdir", "")
            if (not name or name in (".", "..") or any(c in name for c in "/\\:\n\r")
                    or fields.get("appid") != appid or fields.get("StateFlags") != "4"):
                continue
            directory = apps / "common" / name
            if appid == PROTON:
                if not all((directory / f).is_file() for f in ("proton", "version", "files/bin/wine")):
                    continue
            elif not (directory / GAMES[appid][1]).is_file():
                continue
            require(appid not in found, f"Steam presenta dos instalaciones de {name}. Revisa las bibliotecas.")
            found[appid] = directory
    return found


def acquire(root):
    runtime = scan(root).get(PROTON)
    if runtime:
        return runtime / "proton"
    steam = shutil.which("steam")
    require(steam, "No se encontró el cliente nativo de Steam.")
    status(5, "Acepta en Steam la instalación de Proton Experimental. Esperando la descarga…")
    sp.Popen([steam, "steam://install/" + PROTON], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    for _ in range(600):
        time.sleep(2)
        runtime = scan(root).get(PROTON)
        if runtime:
            return runtime / "proton"
        if progress and progress.poll() is not None:
            break
    raise RuntimeError("Steam no terminó de instalar Proton. Vuelve a abrir el instalador cuando esté listo.")


def environment(root, data, appid="0", game=None):
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("STEAM_COMPAT_", "WINE", "MO2R_", "PROTON_"))}
    env.update(STEAM_COMPAT_CLIENT_INSTALL_PATH=str(root), STEAM_COMPAT_DATA_PATH=str(data),
               PROTON_USE_XALIA="0",
               WINEDLLOVERRIDES="winemenubuilder.exe=d")
    for key in ("SteamAppId", "SteamGameId", "SteamOverlayGameId"):
        env.pop(key, None)
    if game:
        env.update(SteamAppId=appid, SteamGameId=appid, STEAM_COMPAT_INSTALL_PATH=str(game), STEAM_COMPAT_APP_ID=appid)
    return env


def run(runtime, env, args, verb="run"):
    with (BASE / "install.log").open("ab") as log:
        proc = sp.run(["/usr/bin/python3", "-E", "-s", str(runtime), verb, *args],
                      env=env, cwd=BASE, stdout=log, stderr=sp.STDOUT)
    require(not proc.returncode, f"Proton terminó con código {proc.returncode}. Consulta {BASE}/install.log")


def prefix_ok(data):
    return ((data / "pfx/system.reg").is_file() and (data / "pfx/drive_c").is_dir()
            and (data / "version").is_file())


def game_prefix(root, runtime, appid, game):
    name = GAMES[appid][0]
    data = game.parents[1] / "compatdata" / appid
    if data.is_symlink() or data.exists():
        if not prefix_ok(data):
            return name + " tiene un prefijo incompleto. Se conservó sin cambios."
        if (data / "version").read_bytes() != (BASE / "version").read_bytes():
            return name + " usa otra versión de prefijo. Se conservó. Revisa la compatibilidad en Steam."
        return name + " ya tenía un prefijo compatible. Se conservó."
    data.mkdir(parents=True, exist_ok=False)
    run(runtime, environment(root, data, appid, game), [str(game)], "getcompatpath")
    require(prefix_ok(data), "Proton no completó el prefijo de " + name)
    return name + " · prefijo nuevo preparado."


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for block in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def verify(bundle):
    files = json.loads(bundle.read("manifest.json"))["Files"]
    for entry in files:
        path = EXE.parent / entry["Path"].replace(chr(92), "/")
        require(path.is_file() and sha(path).upper() == entry["Sha256"].upper(),
                f"El archivo {path.name} falta o ha cambiado. No se sobrescribió.")
    require(prefix_ok(BASE) and EXE.is_file(), "No se completó el prefijo de MO2.")
    status(70, f"Verificados {len(files)} archivos.")


# Keep the prefix and all non-package files in place. Only changed package
# files are staged. Each revision references content by verified SHA-256.
def manifest(files):
    result = {}
    seen = set()
    for entry in files:
        name = entry["Path"].replace(chr(92), "/")
        parts = name.split("/")
        digest = entry["Sha256"].lower()
        require(not any(p in ("", ".", "..") or ":" in p for p in parts)
                and parts[0].lower() not in ("profiles", "mods", "downloads", "overwrite",
                                             "saves", "modorganizer.ini", "portable.txt")
                and name.casefold() not in seen and re.fullmatch("[0-9a-f]{64}", digest),
                "Manifiesto no válido.")
        result[name] = digest
        seen.add(name.casefold())
    require("ModOrganizer.exe" in result, "Falta el ejecutable principal.")
    return result


def checked(mapping):
    return manifest([{"Path": k, "Sha256": v} for k, v in mapping.items()])


def destination(name):
    path = EXE.parent
    for part in name.split("/"):
        path /= part
        require(not path.is_symlink(), f"Se conservó el enlace local {path.name}.")
    require(not path.exists() or path.is_file(), f"Destino ocupado por una carpeta en {name}.")
    return path


def file_hash(path):
    return sha(path) if path.exists() else None


def sync_dir(folder):
    fd = os.open(folder, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def atomic_file(path, source, digest=None, mode=0o600):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        temp = Path(f.name)
        try:
            if digest:
                shutil.copyfileobj(source, f, 1024**2)
            else:
                f.write(source)
            f.flush()
            os.fchmod(f.fileno(), mode)
            os.fsync(f.fileno())
            if digest:
                require(sha(temp) == digest, f"Contenido dañado en {path.name}.")
            os.replace(temp, path)
            sync_dir(path.parent)
        finally:
            temp.unlink(missing_ok=True)


def record(state):
    atomic_file(BASE / "versions.json", json.dumps(state, sort_keys=True).encode())


def idle():
    # A different install (including a different Wine prefix) may stay open.
    folder = EXE.parent.resolve()
    encoded = os.fsencode(folder)
    for proc in Path("/proc").glob("[0-9]*"):
        try:
            if proc.stat().st_uid != os.getuid():
                continue
            args = (proc / "cmdline").read_bytes()
            if not any(n in args.lower() for n in (b"modorganizer.exe", b"nxmhandler.exe")):
                continue
            busy = encoded in args or (proc / "cwd").resolve().is_relative_to(folder)
            if not busy:
                env = (proc / "environ").read_bytes().split(b"\0")
                busy = (b"WINEPREFIX=" + os.fsencode(BASE / "pfx") in env or
                        b"STEAM_COMPAT_DATA_PATH=" + os.fsencode(BASE) in env or
                        encoded + b"/" in (proc / "maps").read_bytes())
            require(not busy, "Cierra esta instalación de MO2 y el gestor de enlaces.")
        except (FileNotFoundError, ProcessLookupError):
            continue
        except PermissionError:
            if (proc / "comm").read_text().strip().lower() in ("modorganizer.exe", "nxmhandler.exe"):
                raise RuntimeError("No se pudo comprobar si MO2 sigue abierto.")


def changes(old, new):
    # Replace the main executable last. Unknown files are never enumerated.
    return sorted((n for n in old.keys() | new.keys() if old.get(n) != new.get(n)),
                  key=lambda n: (n == "ModOrganizer.exe", n))


def blob(digest):
    store = BASE / "versions"
    require(not store.is_symlink(), "La carpeta de versiones es un enlace.")
    path = store / digest
    require(not path.is_symlink(), "Copia de versión no válida.")
    return path


def apply_files(old, new, recovering=False):
    for name in changes(old, new):
        path = destination(name)
        current = file_hash(path)
        if recovering and current == new.get(name):
            continue
        require(current == old.get(name), f"Conflicto local en {name}. Se conservó tu archivo.")
        if name in new:
            with blob(new[name]).open("rb") as src:
                mode = path.stat().st_mode & 0o777 if path.exists() else 0o644
                atomic_file(path, src, new[name], mode)
        else:
            path.unlink()
            sync_dir(path.parent)


def recover(state):
    if "pending" in state:
        status(10, "Restaurando la instalación interrumpida…")
        apply_files(checked(state["pending"]), checked(state["active"]), True)
        record({k: v for k, v in state.items() if k != "pending"})
        del state["pending"]


def stage(bundle, info, needed):
    with tempfile.TemporaryFile(dir=BASE) as data, bundle.open("setup.exe") as setup:
        setup.seek(info["offset"])
        remaining = info["size"]
        while remaining:
            block = setup.read(min(remaining, 1024**2))
            require(block, "El paquete está incompleto.")
            data.write(block)
            remaining -= len(block)
        with zipfile.ZipFile(data) as payload:
            for name, digest in needed.items():
                with payload.open(name) as src:
                    atomic_file(blob(digest), src, digest)


def switch(state, target, bundle=None, info=None):
    old = checked(state["active"])
    new = checked(target)
    changed = changes(old, new)
    if not changed:
        return "La versión instalada ya coincide con este paquete."
    idle()
    needed = {}
    for name in changed:
        path = destination(name)
        require(file_hash(path) == old.get(name),
                f"Conflicto local en {name}. No se modificó la instalación.")
        if name in old and file_hash(blob(old[name])) != old[name]:
            with path.open("rb") as src:
                atomic_file(blob(old[name]), src, old[name])
        if name in new and file_hash(blob(new[name])) != new[name]:
            needed[name] = new[name]
    if needed:
        require(bundle is not None, "La copia anterior está incompleta o dañada.")
        status(35, "Verificando y preparando la nueva versión…")
        stage(bundle, info, needed)
    idle()
    status(75, "Aplicando los archivos del programa…")
    pending = dict(state, pending=new)
    record(pending)
    try:
        apply_files(old, new)
        for name in changed:
            require(file_hash(destination(name)) == new.get(name), "Error de verificación.")
        record(dict(active=new, previous=old))
    except Exception:
        recover(pending)
        raise
    return (f"Versión activa · {new['ModOrganizer.exe'][:12]}\n"
            f"Versión anterior · {old['ModOrganizer.exe'][:12]}\n"
            "Se conservaron los perfiles, los mods y el prefijo.")


def maintenance(bundle, action):
    idle()
    for p in (BASE / "pfx", BASE / "pfx/drive_c", EXE.parent, BASE / "versions.json"):
        require(not p.is_symlink(), "La ruta de mantenimiento contiene un enlace.")
    state_file = BASE / "versions.json"
    target = manifest(json.loads(bundle.read("manifest.json"))["Files"])
    info = json.loads(bundle.read("update.json"))
    if state_file.exists():
        state = json.loads(state_file.read_text())
        recover(state)
    else:
        # Legacy RC.6 has no receipt. Only adopt a known complete installation.
        current = file_hash(destination("ModOrganizer.exe"))
        candidates = [target] + [manifest(item["Files"]) for item in info["legacy"]]
        active = next((m for m in candidates if m["ModOrganizer.exe"] == current and
                       all(file_hash(destination(n)) == h for n, h in m.items())), None)
        require(active, "Instalación anterior desconocida o modificada. Se conservó sin cambios.")
        state = dict(active=active)
        record(state)
    if action == "rollback":
        require("previous" in state, "No hay una versión anterior guardada.")
        return switch(state, state["previous"])
    return switch(state, target, bundle, info)


def quote(value):
    require(not any(c in value for c in '\n\r\x00'), "Ruta de escritorio no válida.")
    for char in ('\\', '"', '$', '`'):
        value = value.replace(char, chr(92) + char)
    return '"' + value.replace(chr(92), chr(92)*2).replace('%', '%%') + '"'


def shortcut(root, runtime, bundle):
    env = environment(root, BASE)
    args = [k+"="+env[k] for k in ("STEAM_COMPAT_CLIENT_INSTALL_PATH","STEAM_COMPAT_DATA_PATH",
                                    "PROTON_USE_XALIA","WINEDLLOVERRIDES")]
    args += ["/usr/bin/python3", "-E", "-s", str(runtime), "run", str(EXE)]
    command = "/usr/bin/env -u SteamAppId -u SteamGameId -u SteamOverlayGameId " + " ".join(map(quote, args))
    icon = BASE / "icon.png"
    icon.write_bytes(bundle.read("icon.png"))
    DESKTOP.parent.mkdir(parents=True, exist_ok=True)
    text = ("[Desktop Entry]\nType=Application\nName=MO2 Revamped (Linux RC.6)\n"
            "X-MO2R-Owner=linux-rc6\nTerminal=false\nCategories=Game;\n"
            f"Icon={icon}\nExec={command}\n")
    with tempfile.NamedTemporaryFile("w", dir=DESKTOP.parent, delete=False) as file:
        file.write(text)
    os.replace(file.name, DESKTOP)


def install(root, games, action="install"):
    require(DATA.is_absolute() and not any(c in str(DATA) for c in "\n\r:\\"), "Ruta XDG incompatible.")
    require(not DESKTOP.is_symlink() and (not DESKTOP.exists() or
            "\nX-MO2R-Owner=linux-rc6\n" in DESKTOP.read_text()), "El acceso de destino ya pertenece a otra aplicación.")
    require(not BASE.is_symlink(), "El destino de MO2 es un enlace.")
    marker = BASE / ".mo2-linux-rc6"
    if action != "install":
        require(marker.is_file() and not marker.is_symlink() and marker.read_text() == "ready",
                "No hay una instalación completa que gestionar.")
    if not BASE.exists():
        BASE.mkdir(parents=True, mode=0o700)
        marker.write_text("pending")
    require(not marker.is_symlink() and marker.is_file() and marker.read_text() in ("pending","ready"), "El destino ya está ocupado.")
    with marker.open("r+") as lock, zipfile.ZipFile(sys.argv[0]) as bundle:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if action != "install":
            result = maintenance(bundle, action)
            status(100, result)
            return result
        runtime = acquire(root)
        if marker.read_text() == "pending" and not EXE.exists():
            require(shutil.disk_usage(BASE).free > 3*1024**3, "Se necesitan 3 GiB libres en el destino.")
            status(20, "Preparando el entorno privado de MO2…")
            with tempfile.TemporaryDirectory(dir=BASE) as folder:
                setup = Path(folder) / "setup.exe"
                with bundle.open("setup.exe") as src, setup.open("wb") as target:
                    shutil.copyfileobj(src, target, 1024**2)
                require(sha(setup) == bundle.read("setup.sha256").decode(), "El instalador está dañado.")
                status(35, "Instalando MO2 Revamped…")
                run(runtime, environment(root, BASE), [str(setup), "/S", r"/dir=C:\MO2 Revamped",
                                                       "/nodesktop", "/nostartmenu", "/nonxm"])
        verify(bundle)
        if marker.read_text() == "pending":
            record(dict(active=manifest(json.loads(bundle.read("manifest.json"))["Files"])))
            marker.write_text("ready")
        notes = []
        for appid, game in games.items():
            status(80, "Comprobando " + GAMES[appid][0] + "…")
            try:
                notes.append(game_prefix(root, runtime, appid, game))
            except (OSError, RuntimeError) as error:
                notes.append(f"{GAMES[appid][0]} pendiente. {error}")
        shortcut(root, runtime, bundle)
        if not games:
            notes.append("Cuando instales Skyrim SE o New Vegas, vuelve a ejecutar este archivo.")
        if not shutil.which("xdg-mime"):
            notes.append("Falta xdg-mime para asociar los enlaces de Nexus.")
        status(100, "Instalación verificada.")
        return "Abre MO2 Revamped (Linux RC.6) desde el menú de aplicaciones y elige tu instancia.\n\n" + "\n".join(notes)


def main():
    global progress
    parser = argparse.ArgumentParser(description=TITLE)
    parser.add_argument("--check", action="store_true", help="Solo detectar Steam, Proton y juegos")
    parser.add_argument("--yes", action="store_true", help="Instalar sin diálogos del asistente")
    parser.add_argument("--only-mo2", action="store_true", help="No preparar prefijos de juegos")
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--update", action="store_true", help="Actualizar el programa instalado")
    actions.add_argument("--rollback", action="store_true", help="Volver a la versión anterior")
    args = parser.parse_args()
    gui = ZEN and not args.yes and not args.check
    result = 0
    try:
        require(sys.platform == "linux" and os.geteuid() != 0, "Ejecuta como usuario de Linux, sin sudo.")
        marker = BASE / ".mo2-linux-rc6"
        ready = marker.is_file() and not marker.is_symlink() and marker.read_text() == "ready"
        action = "rollback" if args.rollback else "update" if args.update or ready else "install"
        root, games = None, {}
        if action == "install" or args.check:
            root = steam_root()
            apps = scan(root)
            games = {k:v for k,v in apps.items() if k in GAMES and not args.only_mo2}
            names = ", ".join(GAMES[k][0] for k in games) or "ninguno"
            message = (f"Destino · {BASE}\nSteam · {root}\nProton Experimental · " +
                       ("disponible" if PROTON in apps else "Steam solicitará la descarga") +
                       f"\nJuegos · {names}\n\nSe crearán solo los prefijos ausentes. Se conservarán los existentes."
                       "\nCierra los juegos antes de continuar.")
        else:
            message = (f"Destino · {BASE}\n\nCierra MO2 y los juegos. Se mantendrán los perfiles, "
                       "los mods, las descargas y los prefijos. Solo se cambiarán archivos del programa.")
        print(message, flush=True)
        if args.check:
            return 0
        labels = {"install": "Instalar", "update": "Actualizar", "rollback": "Volver a la versión anterior"}
        if gui:
            options = [ZEN, "--question", "--no-markup", "--title="+TITLE, "--width=520",
                       "--ok-label="+labels[action], "--cancel-label=Cancelar", "--text="+message]
            state_file = BASE / "versions.json"
            if ready and not (args.rollback or args.update) and state_file.is_file():
                receipt = json.loads(state_file.read_text())
                if "previous" in receipt:
                    options.append("--extra-button="+labels["rollback"])
            choice = sp.run(options, stdout=sp.PIPE, text=True)
            if choice.stdout.strip() == labels["rollback"]:
                action = "rollback"
            elif choice.returncode:
                return 0
            progress = sp.Popen([ZEN, "--progress", "--no-cancel", "--auto-close", "--width=500",
                                 "--title="+TITLE, "--text=Comprobando Steam…"], stdin=sp.PIPE, text=True)
        elif not args.yes and input(labels[action]+" [s/N] ").strip().lower() not in ("s","sí","si","y"):
            return 0
        message = install(root, games, action)
    except (OSError, EOFError, RuntimeError, ValueError, KeyError, TypeError, AttributeError, zipfile.BadZipFile) as exc:
        result, message = 1, str(exc)
    finally:
        if progress and progress.poll() is None:
            progress.terminate()
            progress.wait()
    print(message)
    if gui:
        sp.call([ZEN, "--error" if result else "--info", "--no-markup", "--width=520",
                 "--title="+TITLE, "--text="+message])
    return result


if __name__ == "__main__":
    sys.exit(main())
