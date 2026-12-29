"""Read-only native Steam discovery shared by the installer and the launcher."""
import os
from pathlib import Path
import re


GAMES = {"22380": ("Fallout New Vegas", "FalloutNV.exe"),
         "489830": ("Skyrim SE", "SkyrimSE.exe")}
PROTON = "1493710"

# The client writes text KeyValues. Keep section boundaries so a nested "appid"
# in a depot, or a numeric size in "apps", cannot override the installation.
_TOKEN = re.compile(r'\s+|//[^\r\n]*|[{}]|"(?:[^"\\\r\n]|\\[^\r\n]){0,8192}"|[^"\s{}]+')
_LIMIT = 4 * 1024 * 1024


def _tr(es, en):
    # Read at the point of use: install.py may set LANGUAGE after import.
    for key in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"):
        locale = os.environ.get(key)
        if locale:
            return es if re.split(r"[:._-]", locale, maxsplit=1)[0].lower() == "es" else en
    return en


def _entries(path):
    if not path.is_file():
        raise ValueError
    with path.open("rb") as stream:
        raw = stream.read(_LIMIT + 1)
    if len(raw) > _LIMIT or b"\0" in raw:
        raise ValueError
    text = raw.decode("utf-8-sig")
    if not text.strip():
        raise ValueError
    pos, sections, key = 0, [], None
    while pos < len(text):
        match = _TOKEN.match(text, pos)
        if not match:
            raise ValueError
        token, pos = match.group(), match.end()
        if token.isspace() or token.startswith("//"):
            continue
        if token == "{":
            if key is None or len(sections) >= 32:
                raise ValueError
            sections.append(key)
            key = None
        elif token == "}":
            if not sections or key is not None:
                raise ValueError
            sections.pop()
        else:
            if token.startswith('"'):
                token = re.sub(r'\\(["\\])', r'\1', token[1:-1])
            if key is None:
                key = token.lower()
            else:
                yield tuple(sections), key, token
                key = None
    if sections or key is not None:
        raise ValueError


def _compatible(path):
    # Wine drive names and Steam's path list cannot represent these characters.
    return not any(c in str(path) for c in ":\\\r\n")


def _library_paths(index):
    for section, key, value in _entries(index):
        if section[:1] == ("libraryfolders",):
            section = section[1:]
        # Older clients use a flat numeric key, newer ones a numbered section.
        if not ((not section and (key.isdecimal() or key == "path")) or
                (len(section) == 1 and section[0].isdecimal() and key == "path")):
            continue
        if value.startswith("/") and not value.startswith("//") and _compatible(value):
            yield Path(value)


def _libraries(root):
    for index in ("steamapps/libraryfolders.vdf", "config/libraryfolders.vdf"):
        try:
            paths = list(_library_paths(root / index))
            break
        except (OSError, ValueError):
            continue
    else:
        raise RuntimeError(_tr(
            "No se pudo leer la lista de bibliotecas. Reinicia Steam e inténtalo de nuevo.",
            "Could not read the library list. Restart Steam and try again."))

    # Deduplicate aliases of the library, including links on steamapps itself.
    libraries = {}
    for path in [root, *paths]:
        try:
            library = path.resolve(strict=True)
            apps = library / "steamapps"
            if _compatible(library) and apps.is_dir():
                info = apps.stat()
                libraries.setdefault((info.st_dev, info.st_ino), library)
        except (OSError, RuntimeError):
            continue  # An offline/removable library must not hide the rest.
    return list(libraries.values())


def steam_root():
    home = Path.home()
    data = Path(os.environ.get("XDG_DATA_HOME") or home / ".local/share")
    candidates = [home / ".steam/root", home / ".steam/steam", data / "Steam",
                  home / ".local/share/Steam"]
    for path in candidates:
        if not path.is_absolute():
            continue
        try:
            root = path.resolve(strict=True)
            if (_compatible(root) and not root.is_relative_to(home / ".var/app/com.valvesoftware.Steam")
                    and _libraries(root)):
                return root
        except (OSError, RuntimeError):
            continue
    raise RuntimeError(_tr(
        "No se encontró una biblioteca de Steam. Abre Steam nativo e inicia sesión. "
        "Steam Flatpak no está validado.",
        "No Steam library found. Open the native Steam client and sign in. "
        "The Flatpak version of Steam has not been tested."))


def _installed(apps, appid):
    fields = {}
    for section, key, value in _entries(apps / f"appmanifest_{appid}.acf"):
        if section in ((), ("appstate",)) and key in ("appid", "installdir", "stateflags"):
            if key in fields:
                return None
            fields[key] = value
    name = fields.get("installdir", "")
    if (fields.get("appid") != appid or fields.get("stateflags") != "4" or
            not name.strip() or name in (".", "..") or "/" in name or not _compatible(name)):
        return None
    # Preserve the library path even if the game itself is a symlink.
    directory = apps / "common" / name
    files = ("proton", "version", "files/bin/wine") if appid == PROTON else (GAMES[appid][1],)
    if all((directory / file).is_file() for file in files):
        return directory
    return None


def scan(root, appids=None):
    """Return complete installations only, restricting discovery for launch-only use."""
    found = {}
    wanted = tuple(appid for appid in (*GAMES, PROTON) if appids is None or appid in appids)
    for library in _libraries(root):
        for appid in wanted:
            try:
                directory = _installed(library / "steamapps", appid)
            except (OSError, ValueError):
                continue  # ACF may be incomplete while Steam is downloading.
            if directory is None:
                continue
            if appid in found:
                name = "Proton Experimental" if appid == PROTON else GAMES[appid][0]
                raise RuntimeError(_tr(
                    f"Steam presenta dos instalaciones de {name}. Revisa las bibliotecas.",
                    f"Steam lists two installations of {name}. Check your Steam libraries."))
            found[appid] = directory
    return found


def environment(root, data, appid="0", game=None):
    """Start from the desktop session, dropping any inherited game or Wine prefix."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("STEAM_COMPAT_", "WINE", "MO2R_", "PROTON_"))}
    # Native Qt settings (e.g. Aetheris' wayland;xcb) otherwise override
    # QtStartup's windows:fontengine=freetype default in the Windows process.
    if env.get("QT_QPA_PLATFORM", "").partition(":")[0] != "windows":
        env.pop("QT_QPA_PLATFORM", None)
    for key in ("SteamAppId", "SteamGameId", "SteamOverlayGameId", "QT_QPA_PLATFORMTHEME",
                "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_PLUGIN_PATH", "QT_STYLE_OVERRIDE",
                "QML2_IMPORT_PATH", "QML_IMPORT_PATH"):
        env.pop(key, None)
    env.update(STEAM_COMPAT_CLIENT_INSTALL_PATH=str(root), STEAM_COMPAT_DATA_PATH=str(data),
               PROTON_USE_XALIA="0", WINEDLLOVERRIDES="winemenubuilder.exe=d")
    try:
        libraries = _libraries(root)
    except RuntimeError:
        libraries = []  # Steam may be rewriting its index since the scan.
    if libraries:
        # Proton looks for steamapps, while LinuxSteam in MO2 reads library roots.
        paths = [str(p / "steamapps") for p in libraries] + [str(p) for p in libraries]
        env["STEAM_COMPAT_LIBRARY_PATHS"] = os.pathsep.join(paths)
    if game:
        env.update(SteamAppId=appid, SteamGameId=appid, STEAM_COMPAT_INSTALL_PATH=str(game),
                   STEAM_COMPAT_APP_ID=appid)
    return env
