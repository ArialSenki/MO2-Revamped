# Offline Nexus categories for Windows

The editor includes 1,066 assignable categories across 67 game catalogues. The snapshot dates from 30 December 2026. A category ID belongs to one game. For example, User Interface is 42 in Skyrim Special Edition and 37 in Fallout 4.

## Behaviour

- A new instance reads [the built-in catalogue](../source/modorganizer/src/nexusgamecategories.h) before it reads mod metadata. It works without a linked account, even on first launch. The catalogue does not require writable files until there is an edit or a refresh that changes it.
- A connected instance with category mappings enabled can refresh once the account is ready. A failed request preserves the saved catalogue. Manual links and local IDs take priority. Names from the game replace the factory spellings when a match is unambiguous.
- The old generic list is no longer available as a starting template. Migration recognises its original rows by a fingerprint. Existing assignments, custom rows and required parents survive. A fully customised list takes priority over an offline import.
- The automatic pass fills unassigned mods with matching game, source and saved Nexus metadata. It respects manual choices, including an explicit clear. The separate **Auto assign categories** action can replace existing categories. It can recover metadata from an archive sidecar or a complete download with matching installed file IDs.
- A ZIP with no metadata cannot identify its category by title alone. Choose the category manually when working offline. The four original Tony Hawk plug-ins (thps3, thps4, thug and thug2) have no verified Nexus catalogue in this snapshot. Unrecognised game domains start with an editable empty list.

## Sources and updates

The data comes from the [public Nexus Mods API](https://graphql.nexusmods.com/) and the game indexes below. The API gives game-scoped numbers and names through the mod category field. The links in the public category indexes supplement the API for categories without indexed mods. These indexes can be cached. A snapshot cannot include categories added later.

When updating the snapshot, check the domain and category number together. Exclude headings that only group other categories. Keep categories that also contain mods of their own. Use the original category link or the API identifier, never the display order. Run the offline catalogue, migration, installation, collection and first-start tests after a change.

| Game index | Categories | Source used |
|---|---:|---|
| [assettocorsa](https://www.nexusmods.com/assettocorsa/mods/categories) | 6 | Index |
| [baldursgate3](https://www.nexusmods.com/baldursgate3/mods/categories) | 22 | API and index |
| [blackandwhite2](https://www.nexusmods.com/blackandwhite2/mods/categories) | 27 | API and index |
| [bladeandsorcery](https://www.nexusmods.com/bladeandsorcery/mods/categories) | 9 | API |
| [control](https://www.nexusmods.com/control/mods/categories) | 6 | API |
| [cyberpunk2077](https://www.nexusmods.com/cyberpunk2077/mods/categories) | 25 | API and index |
| [daggerfallunity](https://www.nexusmods.com/daggerfallunity/mods/categories) | 17 | API |
| [darkestdungeon](https://www.nexusmods.com/darkestdungeon/mods/categories) | 18 | API |
| [darkmessiahofmightandmagic](https://www.nexusmods.com/darkmessiahofmightandmagic/mods/categories) | 8 | API |
| [darksouls](https://www.nexusmods.com/darksouls/mods/categories) | 17 | API |
| [divinityoriginalsin](https://www.nexusmods.com/divinityoriginalsin/mods/categories) | 13 | API |
| [divinityoriginalsinenhancededition](https://www.nexusmods.com/divinityoriginalsinenhancededition/mods/categories) | 12 | API |
| [dragonage](https://www.nexusmods.com/dragonage/mods/categories) | 26 | API |
| [dragonage2](https://www.nexusmods.com/dragonage2/mods/categories) | 19 | API |
| [dragonsdogma](https://www.nexusmods.com/dragonsdogma/mods/categories) | 14 | API |
| [dungeonsiege1](https://www.nexusmods.com/dungeonsiege1/mods/categories) | 11 | API |
| [dungeonsiegeii](https://www.nexusmods.com/dungeonsiegeii/mods/categories) | 12 | API |
| [eldenring](https://www.nexusmods.com/eldenring/mods/categories) | 10 | API and index |
| [enderal](https://www.nexusmods.com/enderal/mods/categories) | 19 | API and index |
| [enderalspecialedition](https://www.nexusmods.com/enderalspecialedition/mods/categories) | 17 | API and index |
| [f123](https://www.nexusmods.com/f123/mods/categories) | 1 | Index |
| [fallout3](https://www.nexusmods.com/fallout3/mods/categories) | 41 | API and index |
| [fallout4](https://www.nexusmods.com/fallout4/mods/categories) | 60 | API and index |
| [finalfantasy7remake](https://www.nexusmods.com/finalfantasy7remake/mods/categories) | 7 | API |
| [grandtheftautothetrilogy](https://www.nexusmods.com/grandtheftautothetrilogy/mods/categories) | 12 | API |
| [kerbalspaceprogram](https://www.nexusmods.com/kerbalspaceprogram/mods/categories) | 6 | API |
| [kingdomcomedeliverance](https://www.nexusmods.com/kingdomcomedeliverance/mods/categories) | 12 | API |
| [metalgearsolid2mc](https://www.nexusmods.com/metalgearsolid2mc/mods/categories) | 4 | API and index |
| [metalgearsolid3mc](https://www.nexusmods.com/metalgearsolid3mc/mods/categories) | 5 | API and index |
| [microsoftflightsimulator](https://www.nexusmods.com/microsoftflightsimulator/mods/categories) | 13 | Index |
| [mirrorsedge](https://www.nexusmods.com/mirrorsedge/mods/categories) | 1 | API |
| [monsterhunterrise](https://www.nexusmods.com/monsterhunterrise/mods/categories) | 10 | API |
| [monsterhunterworld](https://www.nexusmods.com/monsterhunterworld/mods/categories) | 12 | API |
| [morrowind](https://www.nexusmods.com/morrowind/mods/categories) | 36 | API and index |
| [mountandblade2bannerlord](https://www.nexusmods.com/mountandblade2bannerlord/mods/categories) | 17 | API |
| [needforspeedhighstakes](https://www.nexusmods.com/needforspeedhighstakes/mods/categories) | 1 | API and index |
| [nehrim](https://www.nexusmods.com/nehrim/mods/categories) | 14 | API |
| [newvegas](https://www.nexusmods.com/newvegas/mods/categories) | 43 | API and index |
| [nierautomata](https://www.nexusmods.com/nierautomata/mods/categories) | 8 | API |
| [nomanssky](https://www.nexusmods.com/nomanssky/mods/categories) | 18 | API |
| [oblivion](https://www.nexusmods.com/oblivion/mods/categories) | 55 | API and index |
| [oblivionremastered](https://www.nexusmods.com/oblivionremastered/mods/categories) | 25 | API and index |
| [sekiro](https://www.nexusmods.com/sekiro/mods/categories) | 10 | API |
| [skyrim](https://www.nexusmods.com/skyrim/mods/categories) | 69 | API and index |
| [skyrimspecialedition](https://www.nexusmods.com/skyrimspecialedition/mods/categories) | 48 | API |
| [stalkeranomaly](https://www.nexusmods.com/stalkeranomaly/mods/categories) | 9 | API |
| [stardewvalley](https://www.nexusmods.com/stardewvalley/mods/categories) | 26 | API and index |
| [starfield](https://www.nexusmods.com/starfield/mods/categories) | 27 | API and index |
| [starsector](https://www.nexusmods.com/starsector/mods/categories) | 4 | API |
| [starwarsempireatwar](https://www.nexusmods.com/starwarsempireatwar/mods/categories) | 12 | API and index |
| [subnautica](https://www.nexusmods.com/subnautica/mods/categories) | 16 | API |
| [subnauticabelowzero](https://www.nexusmods.com/subnauticabelowzero/mods/categories) | 13 | API |
| [testdriveunlimited](https://www.nexusmods.com/testdriveunlimited/mods/categories) | 1 | API |
| [testdriveunlimited2](https://www.nexusmods.com/testdriveunlimited2/mods/categories) | 1 | API |
| [thebindingofisaacrebirth](https://www.nexusmods.com/thebindingofisaacrebirth/mods/categories) | 5 | API |
| [thesims4](https://www.nexusmods.com/thesims4/mods/categories) | 13 | API |
| [trackmaniaunited](https://www.nexusmods.com/trackmaniaunited/mods/categories) | 9 | API and index |
| [trainsimulatorclassic](https://www.nexusmods.com/trainsimulatorclassic/mods/categories) | 1 | Index |
| [valheim](https://www.nexusmods.com/valheim/mods/categories) | 12 | API |
| [valkyriachronicles](https://www.nexusmods.com/valkyriachronicles/mods/categories) | 1 | Index |
| [vampirebloodlines](https://www.nexusmods.com/vampirebloodlines/mods/categories) | 9 | API |
| [witcher](https://www.nexusmods.com/witcher/mods/categories) | 13 | API |
| [witcher2](https://www.nexusmods.com/witcher2/mods/categories) | 16 | API |
| [witcher3](https://www.nexusmods.com/witcher3/mods/categories) | 33 | API and index |
| [xplane11](https://www.nexusmods.com/xplane11/mods/categories) | 1 | Index |
| [yugiohmasterduel](https://www.nexusmods.com/yugiohmasterduel/mods/categories) | 7 | API |
| [zeusmasterofolympus](https://www.nexusmods.com/zeusmasterofolympus/mods/categories) | 1 | Index |
