# Shared Baldur's Gate 3 profile, format version 1

MO2 Revamped writes this file with **Tools > BG3 Tools > Export Shared Profile**
and reads it with **Import Shared Profile** (`shared_profile.py`). It is one
UTF-8 JSON object.

```json
{
  "format": "mo2r-bg3-profile",
  "format_version": 1,
  "game": "baldursgate3",
  "name": "My playthrough",
  "created": "2026-12-07T21:30:00Z",
  "created_by": "MO2 Revamped",
  "game_version": "4.1.1.6758295",
  "mods": [
    {
      "name": "ImprovedUI",
      "version": "3.20.4",
      "modules": [
        {
          "uuid": "4e2b8bd6-1b8f-4b5a-9b40-1c7a6a6b3f2a",
          "name": "ImprovedUI",
          "folder": "ImprovedUI",
          "version": "3.20.4.0",
          "version64": 36310271995674624
        }
      ],
      "source": {"type": "nexus", "mod_id": 366, "file_id": 54321,
                 "url": "https://www.nexusmods.com/baldursgate3/mods/366"}
    },
    {
      "name": "Some mod.io mod",
      "modules": [{"uuid": "...", "name": "...", "folder": "...", "version": "1.0.0.0", "version64": 36028797018963968}],
      "source": {"type": "modio", "mod_id": 4012345,
                 "url": "https://mod.io/g/baldursgate3/m/some-mod"}
    },
    {
      "name": "Script Extender",
      "modules": [],
      "source": {"type": "manual", "url": "https://github.com/Norbyte/bg3se"}
    }
  ],
  "load_order": [
    {"uuid": "4e2b8bd6-1b8f-4b5a-9b40-1c7a6a6b3f2a", "name": "ImprovedUI", "mod": "ImprovedUI"}
  ]
}
```

## Fields

- `format`: always `mo2r-bg3-profile`. A file with another value is refused.
- `format_version`: `1`. A reader refuses a version newer than it knows; a
  later version only adds fields, so a version-1 reader may read it once the
  number allows it.
- `game`: `baldursgate3` (Nexus Mods' name of the game).
- `name`, `created` (UTC, ISO 8601), `created_by`, `game_version`: for people;
  the import shows `name`.
- `mods`: the profile's **active** mods in MO2's priority order, lowest
  first (the first loads first). Separators and Overwrite are left out.
  - `name`: the mod's name in MO2.
  - `version`: its version in MO2, when it has one.
  - `modules`: the modules its paks hold (their `meta.lsx`): UUID, name,
    folder and version, as text and as the game's `Version64`. Empty for a mod
    without paks (the Script Extender, loose files, native mods).
  - `source`: where to get it.
    - `{"type": "nexus", "mod_id", "file_id", "url"}`: from the mod's
      `meta.ini` (`modid`, and the file id of `[installedFiles]` or of the
      download's `.meta` found through `installationFile`).
    - `{"type": "modio", "mod_id", "url"}`: a mod from the game's mod manager.
      `mod_id` is its pak's `PublishHandle` (0 when it has none); `url` its
      mod.io page, when known. A PublishHandle is usually not the mod.io id
      (mod.io answers 404 for it), so the import looks the mod up by its
      module's name first and tries `mod_id` only when the name isn't found.
    - `{"type": "manual", "url"}`: anything else; `url` is the page in the
      mod's `meta.ini`, when it has one.
- `load_order`: the modules in the order the game will load them, as MO2
  Revamped writes `modsettings.lsx` (MO2's order, each mod moved before the
  first one that needs it). `mod` is the MO2 mod that holds the module.

## Import

Each mod is matched to the instance's mods by a module's UUID, then its
Nexus id, its mod.io id and last its name. Then:

- installed: used as it is;
- from Nexus Mods with a file id: MO2 downloads it (a Premium account is needed
  to start Nexus downloads from MO2; otherwise the summary links each page)
  and installs it when the download finishes;
- from mod.io, with the user's read-only API key (setting `modio_api_key`):
  the mod's current file is downloaded into MO2's downloads folder and
  installed. If mod.io refuses the download to an API key (401/403: the game
  or mod wants a signed-in user, OAuth), the mod is listed as manual;
- anything else is listed with its page, or a search on Nexus Mods and mod.io.

The matched and installed mods are then put in the file's order in MO2's
mod list (each in one of the places those mods hold; other mods don't move)
and activated. Optionally, the active mods that aren't in the file are
turned off. When the last Nexus download is installed, the order is applied
again.
