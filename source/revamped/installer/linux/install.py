"""Install and maintain MO2 Revamped for Linux in a private Proton prefix."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess as sp
import sys
import tempfile
import threading
import time
import zipfile

from steam import GAMES, PROTON, environment, scan, steam_root

VERSION = "1.0.0-rc.1"
TITLE = "MO2 Revamped · Linux " + VERSION
HOME = Path.home()
DATA = Path(os.environ.get("XDG_DATA_HOME") or HOME / ".local/share")
MARKER = ".mo2-linux-rc6"  # Stable on-disk ID and lock, including old shortcuts.


def locations(data):
    parent = data / "mo2-revamped"
    base = parent / "linux"
    old = parent / "linux-rc6"
    if not base.exists() and not base.is_symlink() and (old / MARKER).is_file():
        base = old
    return base, data / "applications" / f"mo2-revamped-{base.name}.desktop"


BASE, DESKTOP = locations(DATA)
EXE = BASE / "pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
ZEN = shutil.which("zenity") if os.getenv("DISPLAY") or os.getenv("WAYLAND_DISPLAY") else None
progress = None
reporter = None
cancelled = threading.Event()
spanish = True


def set_spanish(value):
    global spanish
    spanish = value


def select_language(value):
    set_spanish(value)
    os.environ["LANGUAGE"] = "es" if value else "en"


def tr(es, en):
    return es if spanish else en


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def status(percent, message, waiting=False):
    print(message, flush=True)
    if reporter is not None:
        reporter(percent, message, waiting=waiting)
    if progress and progress.poll() is None:
        try:
            print(f"# {message}\n{percent}", file=progress.stdin, flush=True)
        except BrokenPipeError:
            pass


def acquire(root):
    runtime = scan(root, (PROTON,)).get(PROTON)
    if runtime:
        return runtime / "proton"
    steam = shutil.which("steam")
    require(steam, tr("No se encontró el cliente nativo de Steam.", "Steam is missing. Install the native Linux client."))
    status(5, tr("Acepta en Steam la instalación de Proton Experimental. Esperando la descarga…",
                 "Confirm the installation of Proton Experimental in Steam. Waiting for the download…"),
           waiting=True)
    sp.Popen([steam, "steam://install/" + PROTON], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    for _ in range(600):
        time.sleep(2)
        if cancelled.is_set() or (progress and progress.poll() is not None):
            raise InterruptedError(tr("Instalación cancelada.", "Installation cancelled."))
        runtime = scan(root, (PROTON,)).get(PROTON)
        if runtime:
            return runtime / "proton"
    raise RuntimeError(tr("Steam no terminó de instalar Proton. Vuelve a abrir el instalador cuando esté listo.",
                          "Reopen the installer when Steam finishes downloading Proton Experimental."))


def run(runtime, env, args, verb="run"):
    with (BASE / "install.log").open("ab") as log:
        proc = sp.run(["/usr/bin/python3", "-E", "-s", str(runtime), verb, *args],
                      env=env, cwd=BASE, stdout=log, stderr=sp.STDOUT)
    require(not proc.returncode, tr(f"Proton terminó con código {proc.returncode}. Consulta {BASE}/install.log",
                                  f"Proton exited with code {proc.returncode}. See {BASE}/install.log"))


def prefix_ok(data):
    return ((data / "pfx/system.reg").is_file() and (data / "pfx/drive_c").is_dir()
            and (data / "version").is_file())


def game_prefix(root, runtime, appid, game):
    name = GAMES[appid][0]
    data = game.parents[1] / "compatdata" / appid
    if data.is_symlink() or data.exists():
        if not prefix_ok(data):
            return name + tr(" tiene un prefijo incompleto. Se conservó sin cambios.",
                             " has an incomplete prefix. It was left untouched.")
        if (data / "version").read_bytes() != (BASE / "version").read_bytes():
            return name + tr(" usa otra versión de prefijo. Revisa la compatibilidad en Steam.",
                             " uses a different prefix version. Check compatibility in Steam.")
        return name + tr(" · prefijo compatible conservado.", " · compatible prefix preserved.")
    data.mkdir(parents=True, exist_ok=False)
    run(runtime, environment(root, data, appid, game), [str(game)], "getcompatpath")
    require(prefix_ok(data), tr("Proton no completó el prefijo de ", "Proton did not create the prefix for ") + name)
    return name + tr(" · prefijo nuevo preparado.", " · new prefix ready.")


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for block in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def install_program(bundle):
    # The prefix stays private and marked pending until every checksum passes.
    # A retry can reuse complete files. Never overwrite an unknown local file.
    files = json.loads(bundle.read("manifest.json"))["Files"]
    target = expanded_manifest(files)
    require(len(target) == len(files), tr("Faltan bibliotecas en el paquete.", "Missing runtime files."))
    for entry in files:
        name = entry["Path"].replace(chr(92), "/")
        require(bundle.getinfo("payload/" + name).file_size == entry["Length"],
                tr("Tamaño incorrecto en ", "Incorrect file size for ") + name)
    names = sorted(target, key=lambda n: n == "ModOrganizer.exe")
    with batch_sync():
        for index, name in enumerate(names):
            path = destination(name)
            if path.exists():
                require(sha(path) == target[name],
                        tr(f"Se conservó el archivo local {name}. Comprueba la instalación.",
                           f"Local file {name} has been preserved. Check your installation."))
            else:
                with bundle.open("payload/" + name) as src:
                    atomic_file(path, src, target[name], 0o755 if name.lower().endswith(".exe") else 0o644)
            if index % 75 == 0:
                status(30 + 40 * index // len(names),
                       tr("Instalando componentes", "Installing components") + f" ({index + 1}/{len(names)})…")
    # GlobalSettings::language reads the setup choice only on first run.
    language = destination("setup-language.txt")
    if not language.exists():
        atomic_file(language, tr(b"es", b"en_US"))
    record(dict(active=target))
    status(75, tr(f"Verificados {len(names)} archivos.", f"Verified {len(names)} files."))


# Keep the prefix and all non-package files in place. Only changed package
# files are staged. Each revision references content by verified SHA-256.
def manifest(files):
    result = {}
    seen = set()
    folders = {}
    for entry in files:
        name = entry["Path"].replace(chr(92), "/")
        parts = name.split("/")
        digest = entry["Sha256"].lower()
        # Wine treats names that differ only by case as the same file.
        key = name.casefold()
        require(not any(not p or p.endswith((" ", ".")) or re.search(r'[\x00-\x1f:*?"<>|]', p)
                        for p in parts)
                and parts[0].casefold() not in ("profiles", "mods", "downloads", "overwrite",
                                                "saves", "modorganizer.ini", "portable.txt",
                                                "instances", "logs", "webcache", "crashdumps")
                and key not in seen and key not in folders and re.fullmatch("[0-9a-f]{64}", digest),
                tr("Manifiesto no válido.", "Invalid file manifest."))
        for index in range(1, len(parts)):
            parent = "/".join(parts[:index])
            folded = parent.casefold()
            require(folded not in seen and folders.setdefault(folded, parent) == parent,
                    tr("Carpetas incompatibles en el manifiesto.", "Conflicting folders in the file manifest."))
        result[name] = digest
        seen.add(key)
    require("ModOrganizer.exe" in result, tr("Falta el ejecutable principal.", "The main executable is missing."))
    return result


def checked(mapping):
    return manifest([{"Path": k, "Sha256": v} for k, v in mapping.items()])


def with_runtime_copies(mapping):
    # Match Mo2RevampedSetup.AddWineRuntimeCopies, including files already
    # provided directly by the payload. The extra copies share one blob.
    result = dict(mapping)
    names = {name.casefold() for name in mapping}
    for path, digest in mapping.items():
        if re.fullmatch(r"vcruntime-wine/[^/]+\.dll", path, re.I):
            name = path.split("/")[1]
            for dest in (name, "dlls/" + name):
                if dest.casefold() not in names:
                    result[dest] = digest
    return checked(result)


def expanded_manifest(files):
    return with_runtime_copies(manifest(files))


def destination(name):
    path = EXE.parent
    for part in name.split("/"):
        path /= part
        require(not path.is_symlink(), tr(f"Se conservó el enlace local {path.name}.",
                                         f"The local symbolic link {path.name} was left untouched."))
        if not path.exists() and path.parent.exists():
            conflict = tr(f"Conflicto de nombres en {name}. Comprueba las mayúsculas y minúsculas.",
                          f"Name conflict at {name}. Check the spelling and capitalization.")
            require(path.parent.is_dir(), conflict)
            with os.scandir(path.parent) as contents:
                require(not any(item.name.casefold() == part.casefold() for item in contents), conflict)
    require(not path.exists() or path.is_file(),
            tr(f"El destino {name} está ocupado.", f"The destination {name} is already in use."))
    return path


def file_hash(path):
    return sha(path) if path.exists() else None


_writing = threading.local()
_BATCH_BYTES = 32 * 1024**2


def _sync_directory(folder):
    fd = os.open(folder, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def sync_dir(folder):
    batch = getattr(_writing, "batch", None)
    if batch is None:
        _sync_directory(folder)
    else:
        batch.folders.add(folder)


def _identity(path):
    try:
        st = path.lstat()
    except FileNotFoundError:
        return None
    return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns


class batch_sync:
    """Group writes without publishing any file before its own fsync."""

    def __enter__(self):
        if getattr(_writing, "batch", None) is not None:
            raise RuntimeError("Nested file batch")
        self.pending = []
        self.folders = set()
        self.size = 0
        self.limit = min(96, max(1, os.sysconf("SC_OPEN_MAX") // 4))
        _writing.batch = self
        return self

    def add(self, path, temp, file, original):
        # Keep the original open file description, including writeback errors.
        self.pending.append((path, temp, os.dup(file.fileno()), original))
        self.size += file.tell()
        if len(self.pending) >= self.limit or self.size >= _BATCH_BYTES:
            self.flush()

    def discard(self):
        for _, temp, fd, _ in self.pending:
            os.close(fd)
            temp.unlink(missing_ok=True)
        self.pending.clear()
        self.size = 0

    def flush(self):
        for _, _, fd, _ in self.pending:
            os.fsync(fd)
        for path, temp, _, original in self.pending:
            require(_identity(path) == original,
                    tr(f"Se conservó un cambio local en {path.name}.",
                       f"A local change to {path.name} was preserved."))
            os.replace(temp, path)
            self.folders.add(path.parent)
        self.discard()

    def __exit__(self, kind, value, traceback):
        _writing.batch = None
        try:
            if kind is None:
                self.flush()
        finally:
            self.discard()
            # The next journal write is outside the batch. Ensure every
            # rename and new subdirectory is durable before that write.
            for folder in sorted(self.folders, key=lambda p: -len(p.parts)):
                _sync_directory(folder)


def discard_staged():
    # A kill between hashing and rename can leave dozens of complete
    # temporaries. Only discard content we can identify in the private
    # staging directory while holding the exclusive maintenance lock.
    folder = BASE / ".staging"
    if not folder.exists() or folder.is_symlink():
        return
    for path in folder.iterdir():
        name = re.fullmatch(r"([0-9a-f]{64})-[a-zA-Z0-9_]+[.]part", path.name)
        if name and not path.is_symlink() and path.is_file() and sha(path) == name[1]:
            path.unlink()


def atomic_file(path, source, digest=None, mode=0o600):
    batch = getattr(_writing, "batch", None)
    original = _identity(path) if batch is not None else None
    # A newly created directory must itself be durable before the journal
    # can depend on its contents, in particular on the first update.
    missing = []
    folder = path.parent
    while folder.parent != folder and not folder.exists():
        missing.append(folder)
        folder = folder.parent
    for folder in reversed(missing):
        folder.mkdir(exist_ok=True)
        sync_dir(folder.parent)
    folder = path.parent
    prefix = ".mo2-"
    if batch is not None and digest and folder.stat().st_dev == BASE.stat().st_dev:
        # Keep abandoned .part files out of the application's plugin and DLL
        # search paths. Use a sibling temporary for separately mounted trees.
        folder = BASE / ".staging"
        require(not folder.is_symlink(), tr("Directorio temporal no válido.", "Invalid staging directory."))
        folder.mkdir(mode=0o700, exist_ok=True)
        prefix = digest + "-"
        batch.folders.add(folder)
    with tempfile.NamedTemporaryFile(dir=folder, prefix=prefix, suffix=".part", delete=False) as f:
        temp = Path(f.name)
        try:
            if digest:
                shutil.copyfileobj(source, f, 1024**2)
            else:
                f.write(source)
            f.flush()
            os.fchmod(f.fileno(), mode)
            if digest:
                require(sha(temp) == digest, tr(f"Contenido dañado en {path.name}.",
                                                f"Damaged content in {path.name}."))
            if batch is not None:
                batch.add(path, temp, f, original)
                temp = None
                return
            os.fsync(f.fileno())
            os.replace(temp, path)
            sync_dir(path.parent)
        finally:
            if temp is not None:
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
            require(not busy, tr("Cierra esta instalación de MO2 y el gestor de enlaces.",
                                 "Close this copy of MO2 and its link handler."))
        except (FileNotFoundError, ProcessLookupError):
            continue
        except PermissionError:
            try:
                command = (proc / "comm").read_text().strip().lower()
            except (FileNotFoundError, ProcessLookupError):
                continue
            if command in ("modorganizer.ex", "modorganizer.exe", "nxmhandler.exe"):
                raise RuntimeError(tr("No se pudo comprobar si MO2 sigue abierto.",
                                      "Could not check whether MO2 is running."))


def changes(old, new):
    # Replace the main executable last. Only change files owned by a revision.
    return sorted((n for n in old.keys() | new.keys() if old.get(n) != new.get(n)),
                  key=lambda n: (n == "ModOrganizer.exe", n))


def blob(digest):
    store = BASE / "versions"
    require(not store.is_symlink() and (not store.exists() or store.is_dir()),
            tr("La carpeta de versiones no es válida.", "Invalid version store."))
    require(re.fullmatch("[0-9a-f]{64}", digest), tr("Huella de versión no válida.", "Invalid file checksum."))
    path = store / digest
    require(not path.is_symlink() and (not path.exists() or path.is_file()),
            tr("Copia de versión no válida.", "Invalid backup file."))
    return path


def apply_files(old, new, recovering=False):
    for name in changes(old, new):
        path = destination(name)
        current = file_hash(path)
        if recovering and current == new.get(name):
            continue
        require(current == old.get(name),
                tr(f"Conflicto local en {name}. Se conservó tu archivo.",
                   f"Local change in {name}. Your file was preserved."))
        if name in new:
            with blob(new[name]).open("rb") as src:
                mode = path.stat().st_mode & 0o777 if path.exists() else (
                    0o755 if name.lower().endswith(".exe") else 0o644)
                atomic_file(path, src, new[name], mode)
        else:
            path.unlink()
            sync_dir(path.parent)


def recover(state):
    if "pending" in state:
        status(10, tr("Restaurando la instalación interrumpida…", "Recovering an interrupted installation…"))
        pending, active = checked(state["pending"]), checked(state["active"])
        # A user edit or a damaged backup must not lead to another partial
        # restore. Keep the receipt until every replacement has completed.
        for name in changes(pending, active):
            current = file_hash(destination(name))
            if current == active.get(name):
                continue
            require(current == pending.get(name),
                    tr(f"Conflicto durante la recuperación en {name}. Se conservó tu archivo.",
                       f"Recovery stopped at {name}. Your local file was preserved."))
            if name in active:
                require(file_hash(blob(active[name])) == active[name],
                        tr(f"Falta una copia válida de {name} para recuperar la instalación.",
                           f"A valid backup of {name} is required for recovery."))
        with batch_sync():
            apply_files(pending, active, True)
        record({k: v for k, v in state.items() if k != "pending"})
        del state["pending"]


def stage(bundle, info, needed):
    for name, digest in needed.items():
        with bundle.open("payload/" + name) as src:
            atomic_file(blob(digest), src, digest)


def check_space(old, new, changed, sizes, missing):
    # One backup per digest, positive growth of the installation and the
    # largest temporary batch (in either direction). Allow room for metadata.
    before = [sizes[old[n]] if n in old else 0 for n in changed]
    after = [sizes[new[n]] if n in new else 0 for n in changed]
    scratch = min(sum(before + after), _BATCH_BYTES + max(before + after))
    required = (sum(sizes[h] for h in missing) + scratch
                + sum(max(0, b - a) for a, b in zip(before, after))
                + 4 * 1024**2 + 8192 * len(changed))
    free = shutil.disk_usage(BASE).free
    needed_mib = (required + 1024**2 - 1) // 1024**2
    free_mib = free // 1024**2
    require(free >= required, tr(
        f"Espacio insuficiente. Se necesitan {needed_mib} MiB y hay {free_mib} MiB libres. "
        "No se modificó el programa.",
        f"Not enough disk space. MO2 needs {needed_mib} MiB and {free_mib} MiB are available. "
        "Program files were left untouched."))


def restore_missing(bundle, old, new):
    # A diff skips files common to both releases. These can be restored
    # independently: the same bytes are valid before and after a rollback.
    # An edited file, in contrast, must never be treated as missing.
    missing = {}
    for name, digest in new.items():
        if old.get(name) != digest:
            continue
        path = destination(name)
        if not path.exists():
            missing[name] = digest
        elif path.suffix.lower() in (".dll", ".exe") and sha(path) != digest:
            raise RuntimeError(tr(f"Se conservó el archivo modificado {name}. Comprueba tu instalación.",
                                  f"Modified file {name} has been preserved. Check your installation."))
    if not missing:
        return 0
    idle()
    status(25, tr("Restaurando componentes ausentes…", "Restoring missing components…"))
    with batch_sync():
        for name, digest in missing.items():
            path = destination(name)
            require(not path.exists(), tr(f"Conflicto local en {name}.", f"Local change in {name}."))
            with bundle.open("payload/" + name) as src:
                atomic_file(path, src, digest, 0o755 if name.lower().endswith(".exe") else 0o644)
    return len(missing)


def switch(state, target, bundle=None, info=None):
    old = checked(state["active"])
    new = checked(target)
    changed = changes(old, new)
    if not changed:
        require(file_hash(destination("ModOrganizer.exe")) == old["ModOrganizer.exe"],
                tr("Falta el ejecutable principal o ha cambiado. Se conservó la instalación.",
                   "The main executable is missing or modified. The installation was left untouched."))
        return tr("La versión instalada ya coincide con este paquete.",
                  "This version is already installed.")
    idle()
    originals, targets, sizes = {}, set(), {}
    for name in changed:
        path = destination(name)
        require(file_hash(path) == old.get(name),
                tr(f"Conflicto local en {name}. No se modificó la instalación.",
                   f"Local change in {name}. The installation was left untouched."))
        if name in old:
            originals[old[name]] = path
            sizes[old[name]] = path.stat().st_size
        if name in new:
            targets.add(new[name])
    missing = set()
    for digest in originals.keys() | targets:
        cached = blob(digest)
        if file_hash(cached) == digest:
            sizes[digest] = cached.stat().st_size
        else:
            missing.add(digest)
    needed = {}
    if missing - originals.keys():
        require(bundle is not None, tr("La copia anterior está incompleta o dañada.",
                                       "The previous backup is incomplete or damaged."))
        # Repeated content, including Wine DLLs, only needs staging once.
        members = {e["Sha256"].lower(): e for e in json.loads(bundle.read("manifest.json"))["Files"]}
        for digest in missing - originals.keys():
            require(digest in members, tr("Falta un componente en el paquete.",
                                          "A package component is missing."))
            entry = members[digest]
            sizes[digest] = entry["Length"]
            name = entry["Path"].replace(chr(92), "/")
            require(type(sizes[digest]) is int and sizes[digest] >= 0 and
                    bundle.getinfo("payload/" + name).file_size == sizes[digest],
                    tr(f"Tamaño incorrecto en {name}.", f"Incorrect file size for {name}."))
            needed[name] = digest
    check_space(old, new, changed, sizes, missing)
    with batch_sync():
        for digest in missing & originals.keys():
            with originals[digest].open("rb") as src:
                atomic_file(blob(digest), src, digest)
        if needed:
            status(35, tr("Verificando y preparando la nueva versión…", "Checking the new version…"))
            stage(bundle, info, needed)
    check_space(old, new, changed, sizes, set())
    idle()
    status(75, tr("Aplicando los archivos del programa…", "Updating program files…"))
    pending = dict(state, pending=new)
    record(pending)
    try:
        with batch_sync():
            apply_files(old, new)
        for name in changed:
            require(file_hash(destination(name)) == new.get(name),
                    tr(f"No se pudo verificar {name}.", f"Could not verify {name}."))
        record(dict(active=new, previous=old))
    except Exception:
        # A directory sync can fail after os.replace committed the new
        # receipt. In that case the new files and the receipt already agree.
        if "pending" in json.loads((BASE / "versions.json").read_text()):
            recover(pending)
        raise
    current = new["ModOrganizer.exe"][:12]
    previous = old["ModOrganizer.exe"][:12]
    return tr(f"Versión activa · {current}\nVersión anterior · {previous}\n"
              "Se conservaron los perfiles, los mods y el prefijo.",
              f"Current build · {current}\nPrevious build · {previous}\n"
              "Your profiles, mods and Proton prefix were preserved.")


def maintenance(bundle, action):
    idle()
    for p in (BASE, BASE / "pfx", BASE / "pfx/drive_c", EXE.parent, BASE / "versions.json"):
        require(not p.is_symlink(), tr("La ruta de mantenimiento contiene un enlace.",
                                       "The maintenance path contains a symbolic link."))
    state_file = BASE / "versions.json"
    require(not state_file.exists() or state_file.is_file(),
            tr("El registro de versiones no es válido.", "Invalid version history."))
    no_previous = tr("No hay una versión anterior guardada.", "No previous version is available.")
    if state_file.exists():
        state = json.loads(state_file.read_text())
        recover(state)
        # RC.6 receipts did not include the two app-local copies of each
        # Wine DLL. Only assume ownership when the local bytes match.
        active = checked(state["active"])
        for name, digest in with_runtime_copies(active).items():
            if name not in active and file_hash(destination(name)) == digest:
                active[name] = digest
        state["active"] = active
        if action == "rollback":
            require("previous" in state, no_previous)
            return switch(state, with_runtime_copies(checked(state["previous"])))
    target = expanded_manifest(json.loads(bundle.read("manifest.json"))["Files"])
    info = json.loads(bundle.read("update.json"))
    if not state_file.exists():
        require(action != "rollback", no_previous)
        # Legacy RC.6 has no receipt. Only adopt a known complete installation.
        current = file_hash(destination("ModOrganizer.exe"))
        candidates = [target] + [expanded_manifest(item["Files"]) for item in info["legacy"]]
        active = next((m for m in candidates if m["ModOrganizer.exe"] == current and
                       all(file_hash(destination(n)) == h for n, h in m.items())), None)
        require(active, tr("Instalación anterior desconocida o modificada. Se conservó sin cambios.",
                           "The previous installation is unknown or modified. It was left untouched."))
        state = dict(active=active)
        record(state)
    count = restore_missing(bundle, state["active"], target)
    message = switch(state, target, bundle, info)
    if count:
        message += tr(f"\nArchivos restaurados · {count}", f"\nFiles restored · {count}")
    return message


def quote(value):
    require(not any(c in value for c in '\n\r\x00'), "Ruta de escritorio no válida.")
    for char in ('\\', '"', '$', '`'):
        value = value.replace(char, chr(92) + char)
    return '"' + value.replace(chr(92), chr(92)*2).replace('%', '%%') + '"'


def shortcut(bundle):
    # Keep the existing desktop ID on RC.6 upgrades so pinned favourites work.
    for name in ("icon.png", "steam.py", "launcher.py"):
        atomic_file(BASE / name, bundle.read(name))
    command = "/usr/bin/python3 -I " + quote(str(BASE / "launcher.py"))
    text = ("[Desktop Entry]\nType=Application\nName=MO2 Revamped (Linux)\n"
            f"X-MO2R-Owner={BASE.name}\nTerminal=false\nCategories=Game;\n"
            f"Icon={BASE / 'icon.png'}\nExec={command}\n")
    atomic_file(DESKTOP, text.encode(), mode=0o644)


def install(root, games, action="install"):
    require(DATA.is_absolute() and not any(c in str(DATA) for c in "\n\r:\\"),
            tr("Ruta XDG incompatible.", "Incompatible XDG data path."))
    require(not DESKTOP.is_symlink() and (not DESKTOP.exists() or
            f"\nX-MO2R-Owner={BASE.name}\n" in DESKTOP.read_text()),
            tr("El acceso ya pertenece a otra aplicación.", "The shortcut belongs to another application."))
    require(not BASE.is_symlink(), tr("El destino de MO2 es un enlace.", "MO2's target is a symlink."))
    marker = BASE / MARKER
    if action != "install":
        require(marker.is_file() and not marker.is_symlink() and marker.read_text() == "ready",
                tr("No hay una instalación completa que gestionar.", "No completed installation was found."))
    if not BASE.exists():
        BASE.mkdir(parents=True, mode=0o700)
        atomic_file(marker, b"pending")
    require(not marker.is_symlink() and marker.is_file() and marker.read_text() in ("pending", "ready"),
            tr("El destino ya está ocupado.", "The destination is already in use."))
    with marker.open("rb") as lock, zipfile.ZipFile(sys.argv[0]) as bundle:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError(tr("Cierra MO2 y los demás instaladores antes de continuar.",
                                  "Close MO2 and other installers before continuing.")) from None
        for path in (BASE / "pfx", BASE / "pfx/drive_c", EXE.parent, BASE / "versions.json",
                     BASE / "install.log", BASE / "launcher.py", BASE / "steam.py", BASE / "icon.png"):
            require(not path.is_symlink(), tr("Se conservó un enlace local en ", "Preserved a local link at ") + path.name)
        discard_staged()
        if action != "install":
            result = maintenance(bundle, action)
            shortcut(bundle)
            status(100, tr("Mantenimiento completado.", "Maintenance completed."))
            return result
        require(lock.read() == b"pending", tr("La instalación ya se ha completado.", "Installation already completed."))
        require(shutil.disk_usage(BASE).free >= 2 * 1024**3,
                tr("Se necesitan 2 GiB libres en el destino.", "Allow 2 GiB of free space at the destination."))
        runtime = acquire(root)
        status(15, tr("Preparando el entorno privado de MO2…", "Preparing the private MO2 prefix…"))
        # Ask Proton to create its own prefix. Extraction and maintenance are
        # native Linux operations and never start a Windows setup program.
        run(runtime, environment(root, BASE), [str(BASE)], "getcompatpath")
        require(prefix_ok(BASE), tr("Proton no completó el prefijo de MO2.", "Proton did not create the MO2 prefix."))
        install_program(bundle)
        notes = []
        for appid, game in games.items():
            status(80, tr("Comprobando ", "Checking ") + GAMES[appid][0] + "…")
            try:
                notes.append(game_prefix(root, runtime, appid, game))
            except (OSError, RuntimeError) as error:
                notes.append(GAMES[appid][0] + tr(" pendiente. ", " pending. ") + str(error))
        shortcut(bundle)
        if not games:
            notes.append(tr("Elige un juego al crear tu instancia en MO2.",
                            "Choose a game when creating your instance in MO2."))
        if not shutil.which("xdg-mime"):
            notes.append(tr("Falta xdg-mime para asociar los enlaces de Nexus.",
                            "Install xdg-mime to associate Nexus links."))
        atomic_file(marker, b"ready")
        status(100, tr("Instalación verificada.", "Installation verified."))
        return tr("Abre MO2 Revamped (Linux) desde el menú de aplicaciones.",
                  "Open MO2 Revamped (Linux) from the applications menu.") + "\n\n" + "\n".join(notes)


def verify_installation():
    receipt = BASE / "versions.json"
    marker = BASE / MARKER
    require(not any(p.is_symlink() for p in (BASE, marker, BASE / "pfx", BASE / "pfx/drive_c",
                                             EXE.parent, receipt))
            and marker.is_file() and marker.read_bytes() == b"ready"
            and receipt.is_file() and prefix_ok(BASE),
            tr("No se encontró la instalación.", "Installation not found."))
    state = json.loads(receipt.read_bytes())
    require("pending" not in state, tr("Abre el instalador para recuperar la actualización interrumpida.",
                                       "Reopen the installer to recover the interrupted update."))
    active = checked(state["active"])
    for name, digest in active.items():
        require(file_hash(destination(name)) == digest,
                tr("Falta un archivo o ha cambiado. ", "Missing or changed file. ") + name)
    print(tr(f"Verificados {len(active)} archivos.", f"Verified {len(active)} files."))


def launch():
    sp.Popen(["/usr/bin/python3", "-I", str(BASE / "launcher.py")],
             cwd=BASE, start_new_session=True, stdout=sp.DEVNULL, stderr=sp.DEVNULL)


def main():
    global progress
    import assistant_ui
    set_spanish(assistant_ui.spanish())
    parser = argparse.ArgumentParser(description=TITLE)
    parser.add_argument("--version", action="version", version=TITLE)
    parser.add_argument("--yes", action="store_true", help=tr("Sin diálogos", "Skip dialogs"))
    parser.add_argument("--only-mo2", action="store_true", help=tr("Omitir los juegos", "Skip game prefixes"))
    parser.add_argument("--lang", choices=["es", "en"], help=tr("Idioma inicial", "Initial language"))
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--check", action="store_true", help=tr("Detectar Steam, Proton y juegos", "Detect Steam, Proton and games"))
    actions.add_argument("--verify", action="store_true", help=tr("Verificar los archivos instalados", "Verify installed files"))
    actions.add_argument("--update", action="store_true", help=tr("Actualizar el programa", "Update the program"))
    actions.add_argument("--rollback", action="store_true", help=tr("Volver a la versión anterior", "Restore previous version"))
    args = parser.parse_args()
    if args.lang:
        select_language(args.lang == "es")
    interactive = not (args.yes or args.check or args.verify)
    gui = interactive and ZEN
    result = 0
    try:
        require(sys.platform == "linux" and os.geteuid() != 0 and platform.machine() == "x86_64",
                tr("Necesitas Linux x86-64. Ejecuta sin sudo.", "Run on x86-64 Linux without sudo."))
        if args.verify:
            verify_installation()
            return 0
        marker = BASE / MARKER
        ready = marker.is_file() and not marker.is_symlink() and marker.read_text() == "ready"
        action = "rollback" if args.rollback else "update" if args.update or ready else "install"
        root, games, proton = None, {}, None
        if action == "install" or args.check:
            root = steam_root()
            apps = scan(root, (PROTON,) if args.only_mo2 else None)
            games = {k: v for k, v in apps.items() if k in GAMES}
            names = ", ".join(GAMES[k][0] for k in games) or tr("ninguno", "none")
            proton = PROTON in apps
            message = (tr("Destino", "Destination") + f" · {BASE}\nSteam · {root}\nProton Experimental · " +
                       (tr("disponible", "available") if proton else tr("pendiente de descarga", "download required")) +
                       tr("\nJuegos · ", "\nGames · ") + names)
            if args.check:
                print(TITLE + "\n" + message)
                return 0
            message += tr("\n\nCierra los juegos. Se crearán solo los prefijos ausentes.",
                          "\n\nClose your games. Only missing prefixes will be created.")
        else:
            message = str(BASE) + tr("\n\nCierra MO2 y los juegos. Se conservarán perfiles, mods y descargas.",
                                     "\n\nClose MO2 and your games. Profiles, mods and downloads will be preserved.")
        labels = {"install": tr("Instalar", "Install"), "update": tr("Actualizar", "Update"),
                  "rollback": tr("Volver a la versión anterior", "Restore previous version")}
        receipt = BASE / "versions.json"
        can_rollback = (ready and receipt.is_file() and not receipt.is_symlink() and
                        "previous" in json.loads(receipt.read_text()))
        if interactive and assistant_ui.available():
            with zipfile.ZipFile(sys.argv[0]) as bundle:
                icon = bundle.read("icon.png")

            def perform(choice, report, only_mo2=False):
                global reporter
                reporter = report
                try:
                    return install(root, {} if only_mo2 else games, choice)
                finally:
                    reporter = None

            return assistant_ui.run(action=action, can_rollback=can_rollback, destination=BASE,
                                    games=[GAMES[k][0] for k in games], proton_ready=proton, icon=icon,
                                    perform=perform, launch=launch, set_spanish=select_language,
                                    cancel_wait=cancelled.set, version=VERSION)
        print(message, flush=True)
        if gui:
            options = [ZEN, "--question", "--no-markup", "--title="+TITLE, "--width=520",
                       "--ok-label="+labels[action], "--cancel-label="+tr("Cancelar", "Cancel"), "--text="+message]
            if can_rollback and not (args.rollback or args.update):
                options.append("--extra-button="+labels["rollback"])
            choice = sp.run(options, stdout=sp.PIPE, text=True)
            if choice.stdout.strip() == labels["rollback"]:
                action = "rollback"
            elif choice.returncode:
                return 0
            progress = sp.Popen([ZEN, "--progress", "--no-cancel", "--auto-close", "--width=500",
                                 "--title="+TITLE, "--text="+tr("Comprobando Steam…", "Checking Steam…")],
                                stdin=sp.PIPE, text=True)
        elif interactive and input(labels[action]+tr(" [s/N] ", " [y/N] ")).strip().lower() not in ("s","sí","si","y"):
            return 0
        message = install(root, games, action)
    except (OSError, EOFError, RuntimeError, ValueError, KeyError, TypeError, AttributeError, zipfile.BadZipFile) as exc:
        result, message = 1, str(exc)
    finally:
        if progress and progress.poll() is None:
            progress.terminate()
            progress.wait()
    print(message)
    if result and interactive and assistant_ui.available():
        return assistant_ui.error(message, version=VERSION)
    if gui:
        sp.call([ZEN, "--error" if result else "--info", "--no-markup", "--width=520",
                 "--title="+TITLE, "--text="+message])
    return result


if __name__ == "__main__":
    sys.exit(main())
