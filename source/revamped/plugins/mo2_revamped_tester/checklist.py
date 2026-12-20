"""Tester mode's checklist: the games MO2 Revamped supports, what to try in
each, and what the event log says about it (passed, failed, never tried).

The texts are English source texts; the window translates them in the
Mo2RevampedTester context (translations/revamped_<language>.ts). Nothing
here imports Qt or mobase, so the unit tests load it alone.
"""

from __future__ import annotations

from dataclasses import dataclass, field

NEVER = "never"
PASSED = "passed"
FAILED = "failed"
MIXED = "mixed"
WARNING = "warning"

BETHESDA = "bethesda"
ELDEN_RING = "eldenring"
OTHER = "other"


@dataclass(frozen=True)
class Game:
    short: str
    name: str
    family: str
    # nobody has tried it by hand yet: the list shows it first
    needs_testers: bool = False
    note: str = ""


GAMES = [
    Game("SkyrimSE", "Skyrim Special Edition", BETHESDA),
    Game("Skyrim", "Skyrim (Legendary Edition)", BETHESDA, True),
    Game("SkyrimVR", "Skyrim VR", BETHESDA, True, "Needs a VR headset."),
    Game("Enderal", "Enderal", BETHESDA, True),
    Game("EnderalSE", "Enderal Special Edition", BETHESDA, True),
    Game("Fallout4", "Fallout 4", BETHESDA),
    Game("Fallout4VR", "Fallout 4 VR", BETHESDA, True, "Needs a VR headset."),
    Game("FalloutNV", "Fallout: New Vegas", BETHESDA),
    Game("Fallout3", "Fallout 3", BETHESDA),
    Game("TTW", "Tale of Two Wastelands", BETHESDA, True,
         "Needs Fallout 3 and New Vegas installed, and TTW made with its installer."),
    Game("Oblivion", "Oblivion", BETHESDA, True),
    Game("Nehrim", "Nehrim", BETHESDA, True),
    Game("Morrowind", "Morrowind", BETHESDA, True),
    Game("Starfield", "Starfield", BETHESDA, True),
    Game("cyberpunk2077", "Cyberpunk 2077", OTHER),
    Game("baldursgate3", "Baldur's Gate 3", OTHER),
    Game("witcher3", "The Witcher 3", OTHER, True),
    Game("stardewvalley", "Stardew Valley", OTHER, True),
    Game("valheim", "Valheim", OTHER, True),
    Game("eldenring", "Elden Ring", ELDEN_RING),
    Game("nightreign", "Elden Ring Nightreign", ELDEN_RING),
]

# where the game shows archive invalidation or a script extender before an
# instance of it was opened; once opened, what the game plugin says counts
STATIC_INVALIDATION = {"fallout3", "falloutnv", "enderal", "nehrim", "morrowind"}
STATIC_EXTENDER = {
    "skyrimse", "skyrim", "skyrimvr", "enderal", "enderalse", "fallout4", "fallout4vr",
    "falloutnv", "fallout3", "ttw", "oblivion", "nehrim", "starfield",
}


@dataclass(frozen=True)
class Item:
    id: str
    title: str
    step: str
    features: tuple
    # the families it is for (empty: all), or a capability it needs
    families: tuple = ()
    needs: str = ""
    optional: bool = False


ITEMS = [
    Item("instance", "Create or open an instance of the game",
         "Create an instance of the game (New instance in the instances window), or open one "
         "you have.",
         ("instance.create", "instance.open")),
    Item("install_fomod", "Install a mod with a FOMOD installer",
         "Download a mod with installer options (most big mods have one) and install it.",
         ("install.fomod",), (BETHESDA, OTHER)),
    Item("install_bain", "Install a BAIN package",
         "Install a mod packaged for Wrye Bash (numbered folders such as 00 Core).",
         ("install.bain", "install.bain_wizard"), (BETHESDA,), optional=True),
    Item("install_simple", "Install a simple mod",
         "Install a mod with no installer options, by dragging its archive onto MO2.",
         ("install.quick", "install.manual", "install.other", "install.collection_layout"),
         (BETHESDA, OTHER)),
    Item("install_er", "Install a mod with the Elden Ring organizer",
         "Install an Elden Ring mod archive: MO2 lays out its files for the game.",
         ("install.er_organizer",), (ELDEN_RING,)),
    Item("install_merge", "Add files to a mod that is installed (Merge)",
         "Install an archive again into the same mod name and choose Merge.",
         ("install.merge",), optional=True),
    Item("install_extender", "Install the script extender",
         "Install the script extender's archive from its site and let MO2 place it.",
         ("install.script_extender",), needs="extender", optional=True),
    Item("mod_toggle", "Enable and disable mods",
         "Tick and untick a few mods in the mod list.",
         ("mod.toggle",)),
    Item("mod_move", "Change the mods' order",
         "Drag a mod to another place in the mod list.",
         ("mod.move",)),
    Item("conflicts", "Work out the files and conflicts",
         "Refresh (F5) and open a mod's Conflicts tab.",
         ("vfs.refresh",)),
    Item("plugins_toggle", "Enable and disable plugins",
         "Tick and untick plugins in the Plugins tab.",
         ("plugins.toggle",), (BETHESDA,)),
    Item("plugins_move", "Change the load order",
         "Drag a plugin to another place in the Plugins tab.",
         ("plugins.move",), (BETHESDA,)),
    Item("loot", "Sort the plugins with LOOT",
         "Click Sort in the Plugins tab.",
         ("plugins.loot_sort",), (BETHESDA,)),
    Item("invalidation", "Archive invalidation",
         "Turn on Automatic archive invalidation in the Profiles window.",
         ("archive_invalidation",), needs="invalidation", optional=True),
    Item("launch_game", "Start the game from MO2 and play a few minutes",
         "Start the game with Run and load a save or start a new game; then quit it normally.",
         ("launch.game",)),
    Item("launch_extender", "Start the game through its script extender",
         "Choose the script extender's loader in the Run list and start it.",
         ("launch.script_extender",), needs="extender"),
    Item("root", "Use a mod with a Root folder",
         "Install a mod with files for the game's own folder (an ENB, a DLL loader) "
         "and start the game.",
         ("root.launch", "root.restore"), (BETHESDA, OTHER), optional=True),
    Item("launch_program", "Start a tool from MO2",
         "Add a tool (xEdit, BodySlide, a map editor) to the Run list and start it.",
         ("launch.program",), optional=True),
    Item("saves", "Look at the saves",
         "Open the Saves tab and check that your saves are listed.",
         ("saves.list",)),
    Item("download_nexus", "Download a mod from Nexus Mods",
         "Click Mod Manager Download on a Nexus Mods page and install the download.",
         ("download.nxm_link", "download.nexus")),
    Item("collection", "Install a Nexus collection",
         "Open a collection with Tools > Nexus collections and let it install.",
         ("collection.install", "collection.open"), optional=True),
    Item("wabbajack", "Install a Wabbajack list",
         "Open a list with Tools > Wabbajack lists and install it.",
         ("wabbajack.install",), (BETHESDA,), optional=True),
]

# features that belong to no game: the general part of the list
GENERAL_ITEMS = [
    Item("theme", "Change the theme",
         "Pick another theme in Settings > Theme; the window should change at once.",
         ("theme.change",)),
]


# what the problems list calls each feature id
FEATURE_NAMES = {
    "instance.create": "New instance",
    "instance.open": "Opening the instance",
    "install.fomod": "FOMOD install",
    "install.bain": "BAIN install",
    "install.bain_wizard": "BAIN wizard install",
    "install.quick": "Simple install",
    "install.manual": "Manual install",
    "install.bundle": "Bundle install",
    "install.omod": "OMOD install",
    "install.er_organizer": "Elden Ring organizer install",
    "install.script_extender": "Script extender install",
    "install.collection_layout": "Collection file install",
    "install.merge": "Merge into a mod",
    "install.other": "Install",
    "mod.toggle": "Enabling mods",
    "mod.move": "Mod order",
    "vfs.refresh": "Files and conflicts",
    "plugins.toggle": "Enabling plugins",
    "plugins.move": "Load order",
    "plugins.loot_sort": "LOOT sort",
    "archive_invalidation": "Archive invalidation",
    "launch.game": "Game start",
    "launch.script_extender": "Script extender start",
    "launch.program": "Tool start",
    "game.crash": "Game crash",
    "game.crash_handled": "Crash handled by the bridge",
    "root.launch": "Root folder",
    "root.restore": "Root folder clean-up",
    "saves.list": "Saves",
    "download.nexus": "Nexus download",
    "download.url": "Download",
    "download.wabbajack": "Wabbajack download",
    "download.nxm_link": "Mod Manager Download link",
    "collection.open": "Collection link",
    "collection.install": "Collection install",
    "wabbajack.install": "Wabbajack install",
    "theme.change": "Theme change",
    "ui.error_dialog": "Error shown",
    "ui.warning_dialog": "Warning shown",
    "log.error": "Error in the log",
    "python.exception": "Python plugin error",
}


def feature_name(feature: str) -> str:
    return FEATURE_NAMES.get(feature, feature)


def _key(game: str) -> str:
    return (game or "").casefold()


def find_game(short: str) -> Game | None:
    for game in GAMES:
        if _key(game.short) == _key(short):
            return game
    return None


def capabilities_from_events(events: list[dict]) -> dict[str, set]:
    """The capabilities each game's plugin told when its instance was open
    (the "instance.capabilities" event: "plugins,invalidation,extender")."""
    caps: dict[str, set] = {}
    for event in events:
        if event.get("feature") == "instance.capabilities":
            caps[_key(event.get("game", ""))] = {
                c.strip() for c in event.get("detail", "").split(",") if c.strip()
            }
    return caps


def applies(item: Item, game: Game | None, caps: set | None) -> bool:
    family = game.family if game else OTHER
    if item.families and family not in item.families:
        return False
    if item.needs:
        if caps is not None:
            return item.needs in caps
        key = _key(game.short if game else "")
        if item.needs == "invalidation":
            return key in STATIC_INVALIDATION
        if item.needs == "extender":
            return key in STATIC_EXTENDER
    return True


@dataclass
class ItemResult:
    item: Item
    status: str = NEVER
    ok: int = 0
    failed: int = 0
    warning: int = 0
    last_problem: str = ""
    last_time: str = ""


def status_of(ok: int, failed: int, warning: int) -> str:
    if ok == 0 and failed == 0 and warning == 0:
        return NEVER
    if ok == 0 and failed > 0:
        return FAILED
    if ok == 0:
        return WARNING
    if failed or warning:
        return MIXED
    return PASSED


def _tally(item: Item, events: list[dict]) -> ItemResult:
    result = ItemResult(item)
    for event in events:
        if event.get("feature") not in item.features:
            continue
        outcome = event.get("result")
        if outcome == "ok":
            result.ok += 1
        elif outcome == "failed":
            result.failed += 1
        elif outcome == "warning":
            result.warning += 1
        else:
            continue
        if outcome in ("failed", "warning"):
            result.last_problem = event.get("detail", "")
        result.last_time = event.get("time", "")
    result.status = status_of(result.ok, result.failed, result.warning)
    return result


def checklist_for(short: str, events: list[dict]) -> list[ItemResult]:
    """The items of one game, with what its events say."""
    game = find_game(short)
    caps = capabilities_from_events(events).get(_key(short))
    own = [e for e in events if _key(e.get("game", "")) == _key(short)]
    return [_tally(item, own) for item in ITEMS if applies(item, game, caps)]


def general_checklist(events: list[dict]) -> list[ItemResult]:
    return [_tally(item, events) for item in GENERAL_ITEMS]


@dataclass
class GameSummary:
    game: Game
    done: int = 0
    total: int = 0
    failed: int = 0
    tried: bool = False
    items: list = field(default_factory=list)


def overview(events: list[dict]) -> list[GameSummary]:
    """Every game, the ones that need testers first, then by name. A game
    seen in the log that isn't in the catalog is listed too."""
    shorts = [g.short for g in GAMES]
    for event in events:
        game = event.get("game", "")
        if game and find_game(game) is None and game not in shorts:
            shorts.append(game)
    summaries = []
    for short in shorts:
        game = find_game(short) or Game(short, short, OTHER)
        items = checklist_for(short, events)
        required = [r for r in items if not r.item.optional]
        summary = GameSummary(
            game,
            done=sum(1 for r in required if r.status in (PASSED, MIXED)),
            total=len(required),
            failed=sum(1 for r in items if r.status in (FAILED, MIXED, WARNING)),
            tried=any(r.status != NEVER for r in items),
            items=items,
        )
        summaries.append(summary)
    summaries.sort(key=lambda s: (not s.tried, not s.game.needs_testers, s.game.name.casefold()))
    return summaries


def next_steps(short: str, events: list[dict], limit: int = 5) -> list[Item]:
    """What to try next in a game: the required items not passed yet, the
    failed ones first (to try again), then the optional ones."""
    items = checklist_for(short, events)
    failed = [r.item for r in items if r.status in (FAILED, WARNING)]
    never = [r.item for r in items if r.status == NEVER and not r.item.optional]
    optional = [r.item for r in items if r.status == NEVER and r.item.optional]
    return (failed + never + optional)[:limit]


def problems(events: list[dict], limit: int = 50) -> list[dict]:
    """The failures and warnings, the newest first."""
    found = [e for e in events if e.get("result") in ("failed", "warning")]
    found.sort(key=lambda e: e.get("time", ""), reverse=True)
    return found[:limit]


MARKS = {PASSED: "[ok]", FAILED: "[FAILED]", MIXED: "[problems]", WARNING: "[warning]",
         NEVER: "[ ]"}


def checklist_text(events: list[dict]) -> str:
    """The checklist of every game tried, as plain text for the report."""
    lines = []
    for summary in overview(events):
        if not summary.tried:
            continue
        lines.append(f"{summary.game.name} ({summary.game.short}): "
                     f"{summary.done} of {summary.total} done")
        for r in summary.items:
            mark = MARKS[r.status]
            counts = f" ok {r.ok}, failed {r.failed}, warnings {r.warning}" if r.status != NEVER else ""
            optional = " (optional)" if r.item.optional else ""
            lines.append(f"  {mark} {r.item.title}{optional}{counts}")
            if r.last_problem:
                lines.append(f"      last problem: {r.last_problem}")
        lines.append("")
    general = general_checklist(events)
    lines.append("General")
    for r in general:
        lines.append(f"  {MARKS[r.status]} {r.item.title}")
    untried = [s.game.name for s in overview(events) if not s.tried]
    if untried:
        lines.append("")
        lines.append("Not tried: " + ", ".join(untried))
    return "\n".join(lines) + "\n"


def paste_text(events: list[dict], facts: dict) -> str:
    """The short text a tester pastes into Nexus Mods or GitHub (Markdown
    that reads as plain text too). facts: version, system, linux."""
    lines = [f"**MO2 Revamped test report** - {facts.get('version', 'unknown version')}",
             f"System: {facts.get('system', 'unknown')}"]
    tried = [s for s in overview(events) if s.tried]
    if not tried:
        lines.append("No game tried yet.")
    for s in tried:
        status = "no failed checks" if s.failed == 0 else f"{s.failed} checks with problems"
        lines.append(f"- {s.game.name}: {s.done}/{s.total} checks done, {status}")
    found = problems(events, 8)
    if found:
        lines.append("")
        lines.append("Problems:")
        for e in found:
            game = find_game(e.get("game", ""))
            where = game.name if game else (e.get("game") or "general")
            lines.append(f"- {where}, {feature_name(e.get('feature', ''))} ({e.get('feature')}): "
                         f"{e.get('detail', '')}"[:240])
    lines.append("")
    lines.append("The full report (anonymized) is in the attached ZIP.")
    return "\n".join(lines) + "\n"
