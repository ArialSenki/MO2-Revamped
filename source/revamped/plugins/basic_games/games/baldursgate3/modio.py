"""What mod.io says of a mod the game's mod manager installed: its page, its
summary and its category, read with the user's own read-only API key
(Settings > Plugins > modio_api_key). Without a key nothing is asked.

The mod is found by the PublishHandle of its meta.lsx, which is its mod.io
id. The key is never logged.
"""

from __future__ import annotations

import http.client
import json
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Callable

from .util import log_debug, log_info, log_warning

# mod.io answers a game's requests only on that game's own domain
# (api.mod.io is deprecated: error 14000). Baldur's Gate 3 is game 6715.
GAME_ID = 6715
API = f"https://g-{GAME_ID}.modapi.io/v1"
TIMEOUT = 6
# tag groups whose tags are the kind of mod (MO2's categories), not the
# platform, the language or a content rating
_CATEGORY_GROUPS = ("categor", "type", "genre")

Fetch = Callable[[str], Any]


def _get(url: str) -> Any:
    request = urllib.request.Request(
        url, headers={"Accept": "application/json", "User-Agent": "MO2-Revamped"}
    )
    with urllib.request.urlopen(request, timeout=TIMEOUT) as response:
        return json.loads(response.read().decode("utf-8"))


class ModIo:
    def __init__(self, key: str, fetch: Fetch | None = None):
        self.key = key.strip()
        self._fetch = fetch or _get
        self._game_id: int | None = None
        self._category_tags: set[str] | None = None

    def _call(self, path: str, **params) -> Any:
        params["api_key"] = self.key
        url = f"{API}{path}?{urllib.parse.urlencode(params)}"
        try:
            answer = self._fetch(url)
        except urllib.error.HTTPError as e:
            # the reason only: the address carries the key
            raise ModIoError(
                f"mod.io answered {e.code} for {path}{_reason(e)}", e.code
            ) from None
        except (urllib.error.URLError, http.client.HTTPException, OSError, ValueError) as e:
            raise ModIoError(f"mod.io couldn't be reached for {path}: {type(e).__name__}") from None
        if not isinstance(answer, dict):
            # a proxy's or a sign-in page's answer
            raise ModIoError(f"mod.io couldn't be reached for {path}: not its answer")
        return answer

    def game_id(self) -> int:
        return GAME_ID

    def category_tags(self) -> set[str]:
        """The game's tags that say what kind of mod it is, lower case."""
        if self._category_tags is None:
            tags: set[str] = set()
            for group in self._call(f"/games/{self.game_id()}/tags").get("data") or []:
                name = str(group.get("name", "")).casefold()
                if any(word in name for word in _CATEGORY_GROUPS):
                    tags.update(str(t).casefold() for t in group.get("tags") or [])
            self._category_tags = tags
        return self._category_tags

    def mod(self, mod_id: int) -> dict:
        """The page, summary, author, version and category of a mod."""
        return self._describe(self._call(f"/games/{self.game_id()}/mods/{int(mod_id)}"))

    def mod_named(self, name: str) -> dict | None:
        """The game's mod of exactly this name (case aside), if one."""
        wanted = name.strip().casefold()
        if not wanted:
            return None
        # a filter on the name, not _q: that is a full-text search by date,
        # where the mod itself can be past the first page; -lk ignores case
        # ("*" is its wildcard)
        found = self._call(
            f"/games/{self.game_id()}/mods",
            **{"name-lk": name.strip(), "_limit": 20},
        )
        for data in found.get("data") or []:
            if str(data.get("name") or "").strip().casefold() == wanted:
                return self._describe(data)
        return None

    def mods_by_slug(self, slugs: list[str]) -> dict[str, dict]:
        """The game's mods with these page names (the last part of each
        mod.io page address), by page name: 100 to a request."""
        found: dict[str, dict] = {}
        wanted = sorted({s.strip().casefold() for s in slugs if s and s.strip()})
        for start in range(0, len(wanted), 100):
            part = wanted[start : start + 100]
            answer = self._call(
                f"/games/{self.game_id()}/mods",
                **{"name_id-in": ",".join(part), "_limit": 100},
            )
            for data in answer.get("data") or []:
                info = self._describe(data)
                if info["slug"]:
                    found[info["slug"].casefold()] = info
        return found

    def _describe(self, data: dict) -> dict:
        tags = [str(t.get("name", "")) for t in data.get("tags") or [] if t.get("name")]
        kinds = self.category_tags()
        category = next((t for t in tags if t.casefold() in kinds), "")
        if not category and not kinds and tags:
            # a game without such groups: its first tag
            category = tags[0]
        return {
            "id": int(data.get("id") or 0),
            "name": str(data.get("name") or ""),
            "slug": str(data.get("name_id") or ""),
            "url": str(data.get("profile_url") or ""),
            "summary": str(data.get("summary") or ""),
            "author": str((data.get("submitted_by") or {}).get("username") or ""),
            "version": str((data.get("modfile") or {}).get("version") or ""),
            "category": category,
            "tags": tags,
        }


def _reason(error: urllib.error.HTTPError) -> str:
    """mod.io's own explanation of an error (its error_ref and message)."""
    try:
        body = json.loads(error.read().decode("utf-8", "replace"))
        info = body.get("error") or {}
        ref, message = info.get("error_ref"), str(info.get("message") or "")[:200]
        return f" (error {ref}: {message})" if ref or message else ""
    except Exception:  # noqa: BLE001 - the code alone then
        return ""


class ModIoError(Exception):
    def __init__(self, message: str, code: int = 0):
        super().__init__(message)
        self.code = code


def lookup(
    key: str, mods: list[tuple[int, str]], fetch: Fetch | None = None
) -> dict[int, dict]:
    """mod.io's info for each (PublishHandle, name), by its position in
    `mods`. The handle is tried as the mod.io id first; it isn't always one,
    so the mod's exact name is searched for next. A mod mod.io can't answer
    for is left out (logged); nothing is asked without a key."""
    found: dict[int, dict] = {}
    if not key or not key.strip():
        return found
    client = ModIo(key, fetch)
    for index, (handle, name) in enumerate(mods):
        try:
            info = None
            if handle > 0:
                try:
                    info = client.mod(handle)
                except ModIoError as e:
                    if e.code != 404:
                        raise
            if info is None and name:
                info = client.mod_named(name)
                if info is not None:
                    log_info(
                        f"mod.io: {name} found by its name (id {info['id']}; "
                        f"its PublishHandle is {handle})"
                    )
            if info is None:
                log_warning(f"mod.io doesn't know {name or handle}")
                continue
            found[index] = info
            log_debug(f"mod.io: {name or handle} is {info['name']} ({info['id']})")
        except ModIoError as e:
            log_warning(str(e))
            if e.code == 0 or e.code in (401, 403) or "know the game" in str(e):
                break
        except (KeyError, TypeError, ValueError) as e:
            log_warning(f"mod.io's answer for {name or handle} couldn't be read: {type(e).__name__}")
    return found
