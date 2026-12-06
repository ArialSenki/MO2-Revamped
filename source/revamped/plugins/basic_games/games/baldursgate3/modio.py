"""What mod.io says of a mod the game's mod manager installed: its page, its
summary and its category, read with the user's own read-only API key
(Settings > Plugins > modio_api_key). Without a key nothing is asked.

The mod is found by the PublishHandle of its meta.lsx, which is its mod.io
id. The key is never logged.
"""

from __future__ import annotations

import json
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Callable

from .util import log_debug, log_warning

API = "https://api.mod.io/v1"
GAME_NAME_ID = "baldursgate3"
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
            return self._fetch(url)
        except urllib.error.HTTPError as e:
            # the reason only: the address carries the key
            raise ModIoError(f"mod.io answered {e.code} for {path}") from None
        except (urllib.error.URLError, OSError, ValueError) as e:
            raise ModIoError(f"mod.io couldn't be reached for {path}: {type(e).__name__}") from None

    def game_id(self) -> int:
        if self._game_id is None:
            data = self._call("/games", name_id=GAME_NAME_ID).get("data") or []
            if not data:
                raise ModIoError("mod.io doesn't know the game")
            self._game_id = int(data[0]["id"])
        return self._game_id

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
        data = self._call(f"/games/{self.game_id()}/mods/{int(mod_id)}")
        tags = [str(t.get("name", "")) for t in data.get("tags") or [] if t.get("name")]
        kinds = self.category_tags()
        category = next((t for t in tags if t.casefold() in kinds), "")
        if not category and not kinds and tags:
            # a game without such groups: its first tag
            category = tags[0]
        return {
            "name": str(data.get("name") or ""),
            "url": str(data.get("profile_url") or ""),
            "summary": str(data.get("summary") or ""),
            "author": str((data.get("submitted_by") or {}).get("username") or ""),
            "version": str((data.get("modfile") or {}).get("version") or ""),
            "category": category,
            "tags": tags,
        }


class ModIoError(Exception):
    pass


def lookup(key: str, mod_ids: list[int], fetch: Fetch | None = None) -> dict[int, dict]:
    """mod.io's info for each id it knows; an id it can't answer for is left
    out (logged), and nothing is asked without a key."""
    found: dict[int, dict] = {}
    if not key or not key.strip():
        return found
    client = ModIo(key, fetch)
    for mod_id in mod_ids:
        if mod_id <= 0:
            continue
        try:
            found[mod_id] = client.mod(mod_id)
            log_debug(f"mod.io: {mod_id} is {found[mod_id]['name']}")
        except ModIoError as e:
            log_warning(str(e))
            if "reached" in str(e) or "know the game" in str(e):
                break
        except (KeyError, TypeError, ValueError) as e:
            log_warning(f"mod.io's answer for {mod_id} couldn't be read: {type(e).__name__}")
    return found
