// MO2 Revamped: tests of each Bethesda game's own plugin (not shipped), included by
// gamefiles_test.cpp inside its namespace: where the games are found (a registry and
// user folders of the test's own), a new profile's files, the INIs before a program
// starts, Morrowind's lists, Starfield, and what the other games do differently.

// ---- saves: a header of each format

struct SaveBytes
{
  QByteArray b;
  template <typename T>
  SaveBytes& v(T value)
  {
    b.append(reinterpret_cast<const char*>(&value), sizeof(T));
    return *this;
  }
  SaveBytes& raw(const QByteArray& more)
  {
    b.append(more);
    return *this;
  }
  SaveBytes& zeros(int n) { return raw(QByteArray(n, '\0')); }
  SaveBytes& w(const QByteArray& s)  // 16-bit length, the bytes
  {
    return v(static_cast<std::uint16_t>(s.size())).raw(s);
  }
  SaveBytes& f3(const QByteArray& s)  // .fos: length, '|', bytes, '|'
  {
    return v(static_cast<std::uint16_t>(s.size())).raw("|").raw(s).raw("|");
  }
  SaveBytes& bz(const QByteArray& s)  // length byte, the bytes and a NUL
  {
    return v(static_cast<std::uint8_t>(s.size() + 1)).raw(s).zeros(1);
  }
};

QByteArray fallout3Header(bool newVegas)
{
  SaveBytes f;
  f.raw("FO3SAVEGAME").v(std::uint32_t{0x53}).v(std::uint32_t{0x30}).raw("|");
  if (newVegas) {
    f.raw("ENGLISH").zeros(57).raw("|");
  }
  f.v(std::uint32_t{0}).raw("|").v(std::uint32_t{0}).raw("|").v(std::uint32_t{3}).raw("|");
  f.f3("Courier").f3("Drifter").v(std::int32_t{5}).raw("|").f3("Goodsprings");
  f.f3("000.12.03");
  return f.b;
}

QByteArray skyrimHeader(const QByteArray& location)
{
  SaveBytes h;
  h.v(std::uint32_t{12}).v(std::uint32_t{42}).w("Lydia").v(std::uint32_t{31}).w(location)
      .w("Morndas").w("NordRace").v(std::uint16_t{1}).v(1.5f).v(2.5f)
      .v(std::uint64_t{133500000000000000ULL}).v(std::uint32_t{1}).v(std::uint32_t{1})
      .v(std::uint16_t{0});
  SaveBytes f;
  f.raw("TESV_SAVEGAME").v(static_cast<std::uint32_t>(h.b.size())).raw(h.b).zeros(64);
  return f.b;
}

QByteArray fallout4Header()
{
  SaveBytes h;
  h.v(std::uint32_t{15}).v(std::uint32_t{7}).w("Nora").v(std::uint32_t{12}).w("Sanctuary")
      .w("0d").w("HumanRace").v(std::uint16_t{1}).v(0.0f).v(200.0f)
      .v(std::uint64_t{134393902806640000ULL}).v(std::uint32_t{1}).v(std::uint32_t{1});
  SaveBytes f;
  f.raw("FO4_SAVEGAME").v(static_cast<std::uint32_t>(h.b.size())).raw(h.b).zeros(64);
  return f.b;
}

QByteArray oblivionHeader()
{
  const auto time = [](SaveBytes& f) {
    for (const int part : {2006, 3, 0, 20, 1, 5, 6, 7}) {
      f.v(static_cast<std::uint16_t>(part));
    }
  };
  SaveBytes f;
  f.raw("TES4SAVEGAME").v(std::uint8_t{0}).v(std::uint8_t{125});
  time(f);
  f.v(std::uint32_t{1}).v(std::uint32_t{300}).v(std::uint32_t{42}).bz("Hero");
  f.v(std::uint16_t{12}).bz("Imperial City").v(12.5f).v(std::uint32_t{9999});
  time(f);
  f.v(std::uint32_t{0}).v(std::uint8_t{0});
  return f.b;
}

QByteArray starfieldSaveFile()
{
  SaveBytes d;
  d.raw("SFS_SAVEGAME").v(std::uint32_t{200}).v(std::uint32_t{1}).v(std::uint8_t{100});
  d.v(std::uint32_t{77}).w("Spacer").v(std::uint32_t{31}).w("New Atlantis").w("12.34.56");
  d.w("HumanRace").v(std::uint16_t{1}).v(1.0f).v(2.0f).v(std::uint64_t{133500000000000000ULL});
  d.zeros(12).v(std::uint8_t{109}).w("1.14.70.0").w("1.14.70.0").v(std::uint32_t{500});
  d.v(std::uint8_t{1}).w("Starfield.esm").v(std::uint16_t{0}).zeros(64);
  uLongf size = compressBound(static_cast<uLong>(d.b.size()));
  QByteArray packed(static_cast<int>(size), '\0');
  compress2(reinterpret_cast<Bytef*>(packed.data()), &size,
            reinterpret_cast<const Bytef*>(d.b.constData()), static_cast<uLong>(d.b.size()), 6);
  packed.resize(static_cast<int>(size));
  SaveBytes f;
  f.raw("BCPS").v(std::uint32_t{1}).v(std::uint64_t{0}).v(std::uint64_t{0});
  f.v(std::uint64_t{48}).v(static_cast<std::uint64_t>(d.b.size())).zeros(8);
  while (f.b.size() % 16 != 0) {
    f.zeros(1);
  }
  f.raw(packed);
  return f.b;
}

QByteArray morrowindHeader()
{
  const auto fixed = [](SaveBytes& f, const QByteArray& s, int n) {
    f.raw(s).zeros(n - static_cast<int>(s.size()));
  };
  SaveBytes f;
  f.raw("TES3").zeros(12).raw("HEDR").v(std::uint32_t{300}).v(1.3f).v(std::uint32_t{32});
  f.zeros(32);
  fixed(f, "My little save", 256);
  f.v(std::uint32_t{1234});
  f.raw("MAST").v(std::uint32_t{14}).raw("Morrowind.esm").zeros(1);
  f.raw("DATA").v(std::uint32_t{8}).v(std::uint64_t{123456});
  f.raw("GMDT").v(std::uint32_t{124}).v(50.6f).v(100.0f).zeros(16);
  fixed(f, "Balmora", 64);
  f.v(3.6f);
  fixed(f, "Nerevar", 32);
  f.zeros(28).raw("SCRS").v(std::uint32_t{65536}).zeros(65536);
  return f.b;
}

// ---- programs: copies of Windows' files, with the version a test says

QString systemFile(const wchar_t* relative)
{
  wchar_t folder[MAX_PATH] = {};
  ::GetSystemWindowsDirectoryW(folder, MAX_PATH);
  return QDir::fromNativeSeparators(QString::fromWCharArray(folder) + "\\" +
                                    QString::fromWCharArray(relative));
}

// version.dll at `path` with its fixed file version rewritten
void programWithVersion(const QString& path, int a, int b, int c, int d)
{
  QByteArray bytes   = read(systemFile(L"System32\\version.dll"));
  const std::uint32_t magic = 0xFEEF04BD;
  const qsizetype at =
      bytes.indexOf(QByteArray(reinterpret_cast<const char*>(&magic), 4));
  CHECK(at > 0);
  if (at <= 0) {
    return;
  }
  // VS_FIXEDFILEINFO: signature, structure version, then the file version
  const std::uint32_t ms = (std::uint32_t(a) << 16) | std::uint32_t(b);
  const std::uint32_t ls = (std::uint32_t(c) << 16) | std::uint32_t(d);
  std::memcpy(bytes.data() + at + 8, &ms, 4);
  std::memcpy(bytes.data() + at + 12, &ls, 4);
  write(path, bytes);
}

// ---- helpers

// a game as MO2 sets it up: initialized with the stand-in organizer, its folder in the
// test's own
template <class T>
struct Setup
{
  Organizer organizer;
  T game;
  QString root;
  QString dir;      // the game folder
  QString myGames;  // its My Games folder
  QString appData;  // %LOCALAPPDATA%

  explicit Setup(const QString& at, const QString& variant = {}) : root(at)
  {
    Folders::under(root + "/user");
    dir = root + "/game";
    QDir().mkpath(dir);
    organizer.prof.path = root + "/profile";
    QDir().mkpath(organizer.prof.path);
    organizer.profileFolder = organizer.prof.path;
    organizer.game          = &game;
    if (!variant.isEmpty()) {
      game.setGameVariant(variant);
    }
    CHECK(game.init(&organizer));
    game.setGamePath(dir);
    myGames = game.documentsDirectory().absolutePath();
    appData = Folders::localAppData;
  }
  template <class F>
  std::shared_ptr<F> feature()
  {
    return organizer.features.template gameFeature<F>();
  }
};

QStringList titles(const QList<ExecutableInfo>& list)
{
  QStringList out;
  for (const ExecutableInfo& e : list) {
    out.append(e.title());
  }
  return out;
}

ExecutableInfo program(const QList<ExecutableInfo>& list, const QString& title)
{
  for (const ExecutableInfo& e : list) {
    if (e.title() == title) {
      return e;
    }
  }
  ++failures;
  std::printf("FAIL: no program %s\n", qUtf8Printable(title));
  return ExecutableInfo({}, QFileInfo());
}

QString clean(const QString& path)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

// ---- identity: what instances, Nexus and Wabbajack lists know each game by

struct Identity
{
  const char* plugin;
  const char* author;
  const char* version;
  const char* game;
  const char* shortName;
  const char* nexus;
  int nexusGame;
  int nexusModOrganizer;
  const char* binary;
  const char* launcher;
  const char* mainIni;
};

template <class T>
void checkIdentity(const QString& root, const Identity& id)
{
  Folders::under(root + "/user");
  T game;
  // before init()
  CHECK(game.organizer() == nullptr);
  CHECK(game.mappings().empty());
  CHECK_EQ(game.name(), id.plugin);
  CHECK_EQ(game.author(), id.author);
  CHECK_EQ(game.version().canonicalString(), QString(id.version) + ".0");
  CHECK(game.localizedName().endsWith(" support"));
  CHECK(game.description().startsWith("Adds support for "));
  CHECK_EQ(game.gameName(), id.game);
  CHECK_EQ(game.gameShortName(), id.shortName);
  CHECK_EQ(game.gameNexusName(), id.nexus);
  CHECK(game.nexusGameID() == id.nexusGame);
  CHECK(game.nexusModOrganizerID() == id.nexusModOrganizer);
  CHECK_EQ(game.binaryName(), id.binary);
  CHECK_EQ(game.getLauncherName(), id.launcher);
  CHECK_EQ(game.iniFiles().value(0), id.mainIni);
  CHECK(!game.primaryPlugins().isEmpty());
  CHECK(game.executableForcedLoads().size() == 0 || id.nexusGame == 101 ||
        id.nexusGame == 3312);
  CHECK(!game.isInstalled());
}

void testIdentities(const QString& root)
{
  checkIdentity<EnderalGame>(root, {"Enderal Support Plugin", "AL12 & MO2 Team", "1.3.1",
                                    "Enderal", "Enderal", "enderal", 2736, 0,
                                    "skse_loader.exe", "Enderal Launcher.exe",
                                    "enderal.ini"});
  checkIdentity<EnderalSEGame>(
      root, {"Enderal Special Edition Support Plugin", "Archost, ZachHaber & MO2 Team",
             "1.2.0", "Enderal Special Edition", "EnderalSE", "enderalspecialedition", 3685,
             0, "skse64_loader.exe", "Enderal Launcher.exe", "Enderal.ini"});
  checkIdentity<Fallout3Game>(root, {"Fallout 3 Support Plugin", "Tannin", "1.4.1",
                                     "Fallout 3", "Fallout3", "fallout3", 120, 16348,
                                     "Fallout3.exe", "FalloutLauncher.exe", "fallout.ini"});
  checkIdentity<Fallout4Game>(root, {"Fallout 4 Support Plugin", "Tannin & MO2 Team",
                                     "1.8.0", "Fallout 4", "Fallout4", "fallout4", 1151,
                                     28715, "Fallout4.exe", "Fallout4Launcher.exe",
                                     "fallout4.ini"});
  checkIdentity<Fallout4VRGame>(root, {"Fallout 4 VR Support Plugin", "MO2 Contibutors",
                                       "1.6.1", "Fallout 4 VR", "Fallout4VR", "", 0, 0,
                                       "Fallout4VR.exe", "Fallout4VR.exe",
                                       "fallout4.ini"});
  checkIdentity<FalloutNVGame>(root, {"Fallout NV Support Plugin", "Tannin & MO2 Team",
                                      "1.6.0", "New Vegas", "FalloutNV", "newvegas", 130,
                                      42572, "FalloutNV.exe", "FalloutNVLauncher.exe",
                                      "fallout.ini"});
  checkIdentity<MorrowindGame>(root, {"Morrowind Support Plugin", "Schilduin & MO2 Team",
                                      "1.5.1", "Morrowind", "Morrowind", "Morrowind", 100,
                                      1334, "Morrowind.exe", "Morrowind Launcher.exe",
                                      "morrowind.ini"});
  checkIdentity<NehrimGame>(root, {"Nehrim Support Plugin", "Tannin & MO2 Team", "1.1.1",
                                   "Nehrim", "Nehrim", "Nehrim", 3312, -1,
                                   "NehrimLauncher.exe", "NehrimLauncher.exe",
                                   "oblivion.ini"});
  checkIdentity<OblivionGame>(root, {"Oblivion Support Plugin", "Tannin & MO2 Team",
                                     "1.6.1", "Oblivion", "Oblivion", "Oblivion", 101,
                                     38277, "Oblivion.exe", "OblivionLauncher.exe",
                                     "oblivion.ini"});
  checkIdentity<SkyrimGame>(root, {"Skyrim Support Plugin", "Tannin & MO2 Team", "1.6.1",
                                   "Skyrim", "Skyrim", "skyrim", 110, 0, "TESV.exe",
                                   "SkyrimLauncher.exe", "skyrim.ini"});
  checkIdentity<SkyrimSEGame>(
      root, {"Skyrim Special Edition Support Plugin", "MO2 Team, Orig: Archost & ZachHaber",
             "1.7.1", "Skyrim Special Edition", "SkyrimSE", "skyrimspecialedition", 1704,
             6194, "SkyrimSE.exe", "SkyrimSELauncher.exe", "skyrim.ini"});
  checkIdentity<SkyrimVRGame>(root, {"Skyrim VR Support Plugin", "Brixified & MO2 Team",
                                     "1.5.1", "Skyrim VR", "SkyrimVR", "", 0, 0,
                                     "SkyrimVR.exe", "SkyrimVR.exe", "skyrimvr.ini"});
  checkIdentity<StarfieldGame>(root, {"Starfield Support Plugin", "Silarn", "1.1.0",
                                      "Starfield", "Starfield", "starfield", 4187, 0,
                                      "Starfield.exe", "StarfieldLauncher.exe",
                                      "StarfieldPrefs.ini"});
  checkIdentity<TtwGame>(root, {"Fallout TTW Support Plugin", "SuperSandro2000 & MO2 Team",
                                "1.6.0", "TTW", "TTW", "", 0, 0, "FalloutNV.exe",
                                "FalloutNVLauncher.exe", "fallout.ini"});
}

// what the games say differently: the Nexus sections they take, forced loads, names
void testShortNames(const QString& root)
{
  const auto setting = [](auto& setup, const char* key, bool value) {
    setup.organizer.settings[setup.game.name() + "/" + key] = value;
  };
  {
    Setup<EnderalGame> s(root + "/enderal");
    CHECK_EQ(s.game.validShortNames().join('|'), "Skyrim");
    setting(s, "sse_downloads", true);
    CHECK_EQ(s.game.validShortNames().join('|'), "Skyrim|SkyrimSE");
    CHECK_EQ(s.game.primarySources().join('|'), "Skyrim");
    CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::PluginsTxt);
  }
  {
    Setup<OblivionGame> s(root + "/oblivion");
    CHECK(s.game.validShortNames().isEmpty());
    setting(s, "nehrim_downloads", true);
    CHECK_EQ(s.game.validShortNames().join('|'), "Nehrim");
    CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::FileTime);
    CHECK(s.game.sortMechanism() == IPluginGame::SortMechanism::LOOT);
    const auto loads = s.game.executableForcedLoads();
    CHECK(loads.size() == 2 && loads[0].process() == "Oblivion.exe" &&
          loads[0].library() == "obse_1_2_416.dll" && loads[0].enabled() &&
          loads[0].forced() && loads[1].library() == "obse_editor_1_2.dll");
  }
  {
    Setup<NehrimGame> s(root + "/nehrim");
    CHECK_EQ(s.game.primarySources().join('|'), "Oblivion");
    const auto loads = s.game.executableForcedLoads();
    CHECK(loads.size() == 2 && loads[0].process() == "Oblivion.exe" &&
          loads[1].process() == "TESConstructionSet.exe" && loads[1].forced());
  }
  {
    Setup<SkyrimGame> s(root + "/skyrim");
    CHECK(!s.game.validShortNames().contains("SkyrimSE"));
    setting(s, "sse_downloads", true);
    CHECK(s.game.validShortNames().contains("SkyrimSE"));
  }
  {
    Setup<SkyrimSEGame> s(root + "/skyrimse");
    CHECK_EQ(s.game.validShortNames().join('|'), "Skyrim");
    setting(s, "enderal_downloads", true);
    CHECK_EQ(s.game.validShortNames().join('|'), "Skyrim|Enderal|EnderalSE");
    QStringList keys;
    for (const auto& setting : s.game.settings()) {
      keys.append(setting.key);
      CHECK(!setting.description.isEmpty());
    }
    CHECK_EQ(keys.join('|'), "enderal_downloads|script_extender_checks");
  }
  {
    Setup<SkyrimVRGame> s(root + "/skyrimvr");
    const QStringList before = s.game.validShortNames();
    CHECK(!before.contains("EnderalSE"));
    setting(s, "enderal_downloads", true);
    CHECK_EQ(s.game.validShortNames().join('|'),
             (before + QStringList{"Enderal", "EnderalSE"}).join('|'));
    CHECK_EQ(s.game.primarySources().join('|'), "SkyrimSE");
  }
  {
    Setup<Fallout4VRGame> s(root + "/fallout4vr");
    CHECK(s.game.primarySources() == s.game.validShortNames());
    CHECK(s.game.executableForcedLoads().isEmpty());
  }
  {
    Setup<TtwGame> s(root + "/ttw");
    CHECK_EQ(s.game.displayGameName(), "Tale of Two Wastelands");
    CHECK_EQ(s.game.lootGameName(), "FalloutNV");
    CHECK_EQ(s.game.primarySources().join('|'), "FalloutNV");
  }
}

// the features each game gives MO2
template <class T, class Plugins_, bool Extender>
void checkFeatures(const QString& root)
{
  Setup<T> s(root);
  CHECK((s.template feature<ScriptExtender>() != nullptr) == Extender);
  CHECK(s.template feature<DataArchives>() != nullptr);
  CHECK(s.template feature<SaveGameInfo>() != nullptr);
  CHECK(s.template feature<LocalSavegames>() != nullptr);
  CHECK(s.template feature<ModDataChecker>() != nullptr);
  CHECK(s.template feature<ModDataContent>() != nullptr);
  CHECK(s.template feature<UnmanagedMods>() != nullptr);
  CHECK(std::dynamic_pointer_cast<Plugins_>(s.template feature<GamePlugins>()) != nullptr);
  CHECK(static_cast<bool>(s.organizer.aboutToRun));
}

void testFeatures(const QString& root)
{
  checkFeatures<EnderalGame, FileTimeGamePlugins, true>(root + "/1");
  checkFeatures<EnderalSEGame, AsteriskGamePlugins, true>(root + "/2");
  checkFeatures<Fallout3Game, FileTimeGamePlugins, true>(root + "/3");
  checkFeatures<Fallout4Game, AsteriskGamePlugins, true>(root + "/4");
  checkFeatures<Fallout4VRGame, AsteriskGamePlugins, false>(root + "/5");
  checkFeatures<FalloutNVGame, FileTimeGamePlugins, true>(root + "/6");
  checkFeatures<MorrowindGame, MorrowindGamePlugins, false>(root + "/7");
  checkFeatures<NehrimGame, FileTimeGamePlugins, true>(root + "/8");
  checkFeatures<OblivionGame, FileTimeGamePlugins, true>(root + "/9");
  checkFeatures<SkyrimGame, FileTimeGamePlugins, true>(root + "/10");
  checkFeatures<SkyrimSEGame, AsteriskGamePlugins, true>(root + "/11");
  checkFeatures<SkyrimVRGame, AsteriskGamePlugins, true>(root + "/12");
  checkFeatures<StarfieldGame, StarfieldGamePlugins, true>(root + "/13");
  checkFeatures<TtwGame, FileTimeGamePlugins, true>(root + "/14");

  // the script extender MO2 is given: the loader and plugin folder of the definition
  {
    Setup<FalloutNVGame> s(root + "/extender");
    const auto extender = s.feature<ScriptExtender>();
    CHECK_EQ(extender->BinaryName(), "nvse_loader.exe");
    CHECK_EQ(extender->loaderName(), "nvse_loader.exe");
    CHECK_EQ(extender->PluginPath(), "nvse/plugins");
    CHECK_EQ(extender->savegameExtension(), "nvse");
    CHECK_EQ(extender->loaderPath(), s.dir + "/nvse_loader.exe");
    CHECK(!extender->isInstalled());
    programWithVersion(s.dir + "/nvse_loader.exe", 6, 3, 8, 0);
    CHECK(extender->isInstalled());
    CHECK_EQ(extender->getExtenderVersion(), "6.3.8.0");
    CHECK(extender->getArch() == IMAGE_FILE_MACHINE_AMD64);
  }

  // the VR games take light plugins only with their ESL support's DLL in a mod
  {
    Setup<SkyrimVRGame> s(root + "/vr");
    CHECK(!s.feature<GamePlugins>()->lightPluginsAreSupported());
    CHECK_EQ(s.organizer.searched, "skse\\plugins:skyrimvresl.dll");
    s.organizer.found = {"x/skse/plugins/skyrimvresl.dll"};
    CHECK(s.feature<GamePlugins>()->lightPluginsAreSupported());
  }
  {
    Setup<Fallout4VRGame> s(root + "/f4vr");
    CHECK(!s.feature<GamePlugins>()->lightPluginsAreSupported());
    CHECK_EQ(s.organizer.searched, "f4se\\plugins:falloutvresl.dll|Daytripper4.dll");
    s.organizer.found = {"x/f4se/plugins/Daytripper4.dll"};
    CHECK(s.feature<GamePlugins>()->lightPluginsAreSupported());
  }
}

// ---- where the games are

void writeLibraries(const QString& steam, const QString& library, const QStringList& apps)
{
  QString text = "\"libraryfolders\"\n{\n \"0\"\n {\n  \"path\" \"" +
                 QDir::toNativeSeparators(library).replace("\\", "\\\\") +
                 "\"\n  \"apps\"\n  {\n";
  for (const QString& app : apps) {
    text += "   \"" + app + "\" \"1\"\n";
  }
  text += "  }\n }\n}\n";
  write(steam + "/config/libraryfolders.vdf", text.toUtf8());
}

void testDetection(const QString& root, FakeRegistry& registry)
{
  Folders::under(root + "/user");
  const QString steam   = root + "/Steam";
  const QString library = root + "/Library";
  QDir().mkpath(steam);

  // Fallout 3 looks in Bethesda's key, Epic, GOG and Steam, in that order
  Fallout3Game fallout3;
  fallout3.detectGame();
  CHECK(!fallout3.isInstalled());
  CHECK_EQ(fallout3.myGamesPath(), Folders::documents + "/My Games/Fallout3");
  const auto found = [&] {
    fallout3.detectGame();
    return clean(fallout3.gameDirectory().path());
  };
  registry.user("Software\\Valve\\Steam", "SteamPath", QDir::toNativeSeparators(steam));
  QDir().mkpath(library + "/steamapps/common/Fallout 3");
  writeLibraries(steam, library, {"22300"});
  CHECK_EQ(found(), library + "/steamapps/common/Fallout 3");
  QDir().mkpath(library + "/steamapps/common/Fallout 3 goty");
  writeLibraries(steam, library, {"22300", "22370"});
  CHECK_EQ(found(), library + "/steamapps/common/Fallout 3 goty");
  registry.machine("Software\\GOG.com\\Games\\1454315831", "path", root + "/gog");
  CHECK_EQ(found(), root + "/gog");
  const QString epic     = root + "/epic";
  const QString manifest = Folders::programData + "/Epic/EpicGamesLauncher/Data/Manifests/a.item";
  QDir().mkpath(epic);
  write(manifest, ("{\"AppName\":\"adeae8bbfc94427db57c7dfecce3f1d4\","
                   "\"InstallLocation\":\"" + epic + "\"}").toUtf8());
  CHECK_EQ(found(), epic);
  QDir().mkpath(epic + "/Fallout 3 GOTY English");
  CHECK_EQ(found(), epic + "/Fallout 3 GOTY English");
  registry.machine("Software\\Bethesda Softworks\\Fallout3", "Installed Path", root + "/bethesda");
  CHECK_EQ(found(), root + "/bethesda");
  CHECK(fallout3.isInstalled());

  // Fallout 4: a library folder with the game's master, though Steam doesn't list it
  Fallout4Game fallout4;
  fallout4.detectGame();
  CHECK(!fallout4.isInstalled());
  write(steam + "/steamapps/common/Fallout 4/Data/Fallout4.esm", "x");
  fallout4.detectGame();
  CHECK_EQ(clean(fallout4.gameDirectory().path()), steam + "/steamapps/common/Fallout 4");

  // Morrowind: Bethesda's key or a Steam folder
  MorrowindGame morrowind;
  morrowind.detectGame();
  CHECK(!morrowind.isInstalled());
  write(steam + "/steamapps/common/Morrowind/Data Files/Morrowind.esm", "x");
  morrowind.detectGame();
  CHECK_EQ(clean(morrowind.gameDirectory().path()), steam + "/steamapps/common/Morrowind");
  registry.machine("Software\\Bethesda Softworks\\Morrowind", "Installed Path", root + "/mw");
  morrowind.detectGame();
  CHECK_EQ(clean(morrowind.gameDirectory().path()), root + "/mw");

  // Enderal: SureAI's key or a Steam folder with its master
  EnderalGame enderal;
  enderal.detectGame();
  CHECK(!enderal.isInstalled());
  write(steam + "/steamapps/common/Enderal/Data/Enderal - Forgotten Stories.esm", "x");
  enderal.detectGame();
  CHECK_EQ(clean(enderal.gameDirectory().path()), steam + "/steamapps/common/Enderal");
  registry.user("Software\\SureAI\\Enderal", "Install_Path", root + "/sureai");
  enderal.detectGame();
  CHECK_EQ(clean(enderal.gameDirectory().path()), root + "/sureai");

  EnderalSEGame enderalSE;
  enderalSE.detectGame();
  CHECK(!enderalSE.isInstalled());
  write(steam + "/steamapps/common/Enderal Special Edition/Data/Enderal - Forgotten Stories.esm",
        "x");
  enderalSE.detectGame();
  CHECK_EQ(clean(enderalSE.gameDirectory().path()),
           steam + "/steamapps/common/Enderal Special Edition");
  registry.machine("Software\\Bethesda Softworks\\Enderal Special Edition", "Installed Path",
                   root + "/ese");
  enderalSE.detectGame();
  CHECK_EQ(clean(enderalSE.gameDirectory().path()), root + "/ese");

  // Nehrim: Oblivion's key, only when that folder has Nehrim
  NehrimGame nehrim;
  nehrim.detectGame();
  CHECK(!nehrim.isInstalled());
  registry.machine("Software\\Bethesda Softworks\\Oblivion", "Installed Path", root + "/obl");
  QDir().mkpath(root + "/obl");
  nehrim.detectGame();
  CHECK(!nehrim.isInstalled());
  write(root + "/obl/NehrimLauncher.exe", "x");
  nehrim.detectGame();
  CHECK_EQ(clean(nehrim.gameDirectory().path()), root + "/obl");
  CHECK(nehrim.looksValid(QDir(root + "/obl")));
  CHECK(!nehrim.looksValid(QDir(root + "/gog")));

  // LOOT: its installer's key (the user's before the machine's), then its old one
  const QString uninstall = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                            "{BF634210-A0D4-443F-A657-0DCE38040374}_is1";
  CHECK_EQ(BethesdaGame::lootPath(), "/Loot.exe");
  registry.machine("Software\\LOOT", "Installed Path", "C:/old");
  CHECK_EQ(BethesdaGame::lootPath(), "C:/old/Loot.exe");
  registry.machine(uninstall, "InstallLocation", "C:/machine");
  CHECK_EQ(BethesdaGame::lootPath(), "C:/machine/Loot.exe");
  registry.user(uninstall, "InstallLocation", "C:/user");
  CHECK_EQ(BethesdaGame::lootPath(), "C:/user/Loot.exe");
  Fallout3Game programs;
  programs.setGamePath(root + "/bethesda");
  CHECK_EQ(program(programs.executables(), "LOOT").binary().filePath(), "C:/user/Loot.exe");
}

// ---- variants: the store the game is from

void testVariants(const QString& root)
{
  {
    Setup<SkyrimSEGame> s(root + "/se");
    CHECK_EQ(s.game.selectedVariant(), "Steam");
    CHECK_EQ(s.game.variantFolder(), "Skyrim Special Edition");
    CHECK_EQ(s.game.steamAPPId(), "489830");
    CHECK(s.game.gameVariants().contains("GOG"));
    write(s.dir + "/Galaxy64.dll", "x");
    s.game.setGamePath(s.dir);
    CHECK_EQ(s.game.selectedVariant(), "GOG");
    CHECK(s.game.myGamesPath().endsWith("/My Games/Skyrim Special Edition GOG"));
    CHECK(s.game.steamAPPId().isEmpty());
  }
  {
    Setup<FalloutNVGame> s(root + "/nv");
    CHECK_EQ(s.game.steamAPPId(), "22380");
    s.game.setGamePath(root + "/nv/Fallout New Vegas enplczru");
    CHECK_EQ(s.game.steamAPPId(), "22490");
    write(s.dir + "/EOSSDK-Win32-Shipping.dll", "x");
    s.game.setGamePath(s.dir);
    CHECK_EQ(s.game.selectedVariant(), "Epic Games");
    CHECK(s.game.myGamesPath().endsWith("/My Games/FalloutNV_Epic"));
    CHECK(s.game.steamAPPId().isEmpty());
    // the lists where both editions look
    const auto mappings = s.game.mappings();
    QStringList destinations;
    for (const Mapping& m : mappings) {
      CHECK(!m.isDirectory && !m.createTarget);
      destinations.append(m.destination.mid(s.appData.size() + 1));
    }
    CHECK_EQ(destinations.join('|'),
             "FalloutNV/plugins.txt|FalloutNV_Epic/plugins.txt|"
             "FalloutNV/loadorder.txt|FalloutNV_Epic/loadorder.txt");
    CHECK_EQ(mappings[0].source, s.organizer.profileFolder + "/plugins.txt");
  }
  {
    Setup<TtwGame> s(root + "/ttw");
    CHECK_EQ(s.game.steamAPPId(), "22380");
    s.game.setGamePath(root + "/ttw/nv enplczru");
    CHECK_EQ(s.game.steamAPPId(), "22490");
    s.game.setGameVariant("GOG");
    CHECK(s.game.steamAPPId().isEmpty());
  }
  {
    // Fallout 3: the edition chosen, or the one Steam has the folder as
    const QString apps = root + "/f3/steamapps";
    Folders::under(root + "/f3/user");
    Fallout3Game game;
    game.setGamePath(apps + "/common/Fallout 3 goty");
    QDir().mkpath(apps + "/common/Fallout 3 goty");
    CHECK_EQ(game.steamAPPId(), "22300");
    CHECK_EQ(game.getLauncherName(), "FalloutLauncher.exe");
    write(apps + "/appmanifest_22370.acf", "x");
    CHECK_EQ(game.steamAPPId(), "22370");
    write(apps + "/appmanifest_22300.acf", "x");
    CHECK_EQ(game.steamAPPId(), "22300");
    game.setGameVariant("Game Of The Year");
    CHECK_EQ(game.steamAPPId(), "22370");
    write(apps + "/common/Fallout 3 goty/Fallout3Launcher.exe", "x");
    CHECK_EQ(game.getLauncherName(), "Fallout3Launcher.exe");
    CHECK_EQ(program(game.executables(), "Fallout Launcher").binary().fileName(),
             "Fallout3Launcher.exe");
    CHECK_EQ(game.myGamesPath(), Folders::documents + "/My Games/Fallout3");
  }
  {
    // no variants: the app ID, whatever the store
    Setup<OblivionGame> s(root + "/obl");
    CHECK_EQ(s.game.steamAPPId(), "22330");
    CHECK(s.game.gameVariants().isEmpty());
    const auto mappings = s.game.mappings();
    CHECK(mappings.size() == 2);
    CHECK_EQ(mappings[1].destination, s.appData + "/Oblivion/loadorder.txt");
    CHECK_EQ(s.game.dataDirectory().absolutePath(), s.dir + "/data");
    CHECK_EQ(s.game.savesDirectory().absolutePath(), s.myGames + "/Saves");
    CHECK_EQ(s.game.DLCPlugins().value(0).right(4), ".esp");
  }
  Setup<Fallout4Game> fallout4(root + "/f4");
  fallout4.game.setGameVariant("GOG");
  CHECK_EQ(fallout4.game.steamAPPId(), "377160");
  Setup<Fallout4VRGame> f4vr(root + "/f4vr");
  CHECK_EQ(f4vr.game.steamAPPId(), "611660");
  Setup<SkyrimVRGame> vr(root + "/vr");
  CHECK_EQ(vr.game.steamAPPId(), "611670");
}

// ---- the programs MO2 lists

class OwnLoader : public BethesdaScriptExtender
{
public:
  using BethesdaScriptExtender::BethesdaScriptExtender;
  QString loaderName() const override { return "my_loader.exe"; }
};

void testExecutables(const QString& root)
{
  {
    Setup<FalloutNVGame> s(root + "/nv");
    const auto steam = s.game.executables();
    CHECK(titles(steam).contains("NVSE"));
    CHECK(program(steam, "New Vegas").arguments().isEmpty());
    CHECK_EQ(program(steam, "NVSE").binary().filePath(), s.dir + "/nvse_loader.exe");
    // another plugin's extender names the loader
    s.organizer.features.registerFeature(&s.game, std::make_shared<OwnLoader>(&s.game), 1,
                                         true);
    CHECK_EQ(program(s.game.executables(), "NVSE").binary().fileName(), "my_loader.exe");
    // Epic's edition: no NVSE, and the portal argument
    s.game.setGameVariant("Epic Games");
    const auto epic = s.game.executables();
    CHECK(!titles(epic).contains("NVSE"));
    CHECK_EQ(program(epic, "New Vegas").arguments().join(' '), "-EpicPortal");
    CHECK(program(epic, "GECK").arguments().isEmpty());
    CHECK_EQ(program(epic, "LOOT").arguments().join(' '), "--game=\"FalloutNV\"");
    // LOOT sorting only when the user turns it on
    CHECK(s.game.sortMechanism() == IPluginGame::SortMechanism::NONE);
    s.organizer.settings[s.game.name() + "/enable_loot_sorting"] = true;
    CHECK(s.game.sortMechanism() == IPluginGame::SortMechanism::LOOT);
  }
  {
    Setup<SkyrimSEGame> s(root + "/se");
    CHECK_EQ(program(s.game.executables(), "Creation Kit").steamAppID(), "1946180");
    CHECK_EQ(program(s.game.executables(), "Skyrim Special Edition").binary().filePath(),
             s.dir + "/SkyrimSE.exe");
    CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::PluginsTxt);
    CHECK(s.game.executableForcedLoads().isEmpty());
  }
  // without MO2 yet: the definition's loader, and no LOOT sorting to allow
  Folders::under(root + "/user");
  FalloutNVGame alone;
  alone.setGamePath(root + "/alone");
  CHECK_EQ(program(alone.executables(), "NVSE").binary().fileName(), "nvse_loader.exe");
  CHECK(alone.sortMechanism() == IPluginGame::SortMechanism::NONE);
}

// ---- the game's files: version, icon, validity

void testGameProgram(const QString& root)
{
  {
    Setup<SkyrimSEGame> s(root + "/se");
    const QString exe = s.dir + "/SkyrimSE.exe";
    CHECK(s.game.gameVersion().isEmpty());
    CHECK(!s.game.looksValid(QDir(s.dir)));
    CHECK(s.game.executableArch("SkyrimSE.exe") == 0);
    programWithVersion(exe, 1, 6, 1170, 0);
    CHECK_EQ(s.game.gameVersion(), "1.6.1170.0");
    CHECK(s.game.looksValid(QDir(s.dir)));
    CHECK(s.game.executableArch("SkyrimSE.exe") == IMAGE_FILE_MACHINE_AMD64);
    // a placeholder file version: the product's
    programWithVersion(exe, 1, 0, 0, 0);
    setTime(exe, QDateTime(QDate(2021, 1, 1), QTime(12, 0)));
    const QString product = s.game.gameVersion();
    CHECK(!product.isEmpty() && !product.startsWith("1.0.0"));
  }
  {
    // Skyrim 2011 reads plugins.txt from 1.4.26 on
    struct Case
    {
      int a, b, c;
      IPluginGame::LoadOrderMechanism mechanism;
    };
    const auto files = IPluginGame::LoadOrderMechanism::FileTime;
    const auto lists = IPluginGame::LoadOrderMechanism::PluginsTxt;
    int n            = 0;
    for (const Case& c : {Case{1, 4, 25, files}, Case{1, 4, 26, lists}, Case{1, 4, 27, lists},
                          Case{1, 3, 99, files}, Case{1, 9, 0, lists}, Case{0, 9, 99, files}}) {
      Setup<SkyrimGame> s(root + "/skyrim" + QString::number(n++));
      CHECK(s.game.loadOrderMechanism() == files);  // no exe
      programWithVersion(s.dir + "/TESV.exe", c.a, c.b, c.c, 0);
      CHECK(s.game.loadOrderMechanism() == c.mechanism);
    }
  }
  const auto icon = [](const QIcon& i) {
    return !i.isNull() && !i.availableSizes().isEmpty();
  };
  {
    Setup<Fallout3Game> s(root + "/f3");
    CHECK(!icon(s.game.gameIcon()));
    QDir().mkpath(s.dir);
    CHECK(QFile::copy(systemFile(L"explorer.exe"), s.dir + "/Fallout3.exe"));
    CHECK(icon(s.game.gameIcon()));
  }
  // Enderal's binary is the extender's loader: its own launcher tells it apart and
  // has its icon
  const auto enderal = [&](auto& s) {
    write(s.dir + "/" + s.game.binaryName(), "x");
    CHECK(!s.game.looksValid(QDir(s.dir)));
    CHECK(!icon(s.game.gameIcon()));
    CHECK(QFile::copy(systemFile(L"explorer.exe"), s.dir + "/Enderal Launcher.exe"));
    CHECK(s.game.looksValid(QDir(s.dir)));
    CHECK(icon(s.game.gameIcon()));
    QFile::remove(s.dir + "/" + s.game.binaryName());
    CHECK(!s.game.looksValid(QDir(s.dir)));
  };
  Setup<EnderalGame> le(root + "/enderal");
  enderal(le);
  Setup<EnderalSEGame> se(root + "/enderalse");
  enderal(se);
}

// ---- a new profile's files

// every file of a profile with what it has, "name=content"
QString contents(const QString& folder)
{
  QStringList out;
  const QDir dir(folder);
  for (const QString& name : dir.entryList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
    out.append(name.toLower() + "=" + QString::fromUtf8(read(folder + "/" + name)));
  }
  return out.join(' ');
}

template <class T>
void checkProfile(const QString& root, const QStringList& gameFiles,
                  const QStringList& myGamesFiles, const QStringList& appDataFiles,
                  const QString& all, const QString& defaults, const QString& noUserIni,
                  const QString& mods)
{
  Setup<T> s(root);
  for (const QString& name : gameFiles) {
    write(s.dir + "/" + name, "default");
  }
  for (const QString& name : myGamesFiles) {
    write(s.myGames + "/" + name, "user");
  }
  for (const QString& name : appDataFiles) {
    write(s.appData + "/" + name, "list");
  }
  const auto make = [&](const QString& folder, IPluginGame::ProfileSettings settings) {
    QDir().mkpath(root + "/" + folder);
    s.game.initializeProfile(QDir(root + "/" + folder), settings);
    return contents(root + "/" + folder);
  };
  CHECK_EQ(make("all", IPluginGame::MODS | IPluginGame::CONFIGURATION), all);
  CHECK_EQ(make("defaults", IPluginGame::CONFIGURATION | IPluginGame::PREFER_DEFAULTS),
           defaults);
  CHECK_EQ(make("mods", IPluginGame::MODS), mods);
  for (const QString& name : myGamesFiles) {
    QFile::remove(s.myGames + "/" + name);
  }
  CHECK_EQ(make("fresh", IPluginGame::CONFIGURATION), noUserIni);
}

void testProfiles(const QString& root)
{
  checkProfile<Fallout3Game>(
      root + "/f3", {"fallout_default.ini"}, {"fallout.ini", "falloutprefs.ini"},
      {"Fallout3/plugins.txt", "Fallout3/loadorder.txt"},
      "custom.ini= fallout.ini=user falloutcustom.ini= falloutprefs.ini=user "
      "geckcustom.ini= geckprefs.ini= loadorder.txt=list plugins.txt=list",
      "custom.ini= fallout.ini=default falloutcustom.ini= falloutprefs.ini=user "
      "geckcustom.ini= geckprefs.ini=",
      "custom.ini= fallout.ini=default falloutcustom.ini= falloutprefs.ini= "
      "geckcustom.ini= geckprefs.ini=",
      "loadorder.txt=list plugins.txt=list");
  checkProfile<OblivionGame>(
      root + "/obl", {"oblivion_default.ini"}, {"oblivion.ini", "oblivionprefs.ini"},
      {"Oblivion/plugins.txt"}, "oblivion.ini=user oblivionprefs.ini=user plugins.txt=list",
      "oblivion.ini=default oblivionprefs.ini=user",
      "oblivion.ini=default oblivionprefs.ini=", "plugins.txt=list");
  // Nehrim starts from Oblivion's plugins.txt, with its own INIs
  checkProfile<NehrimGame>(
      root + "/nehrim", {"oblivion_default.ini"}, {"oblivion.ini", "oblivionprefs.ini"},
      {"Oblivion/plugins.txt"}, "oblivion.ini=user oblivionprefs.ini=user plugins.txt=list",
      "oblivion.ini=default oblivionprefs.ini=user",
      "oblivion.ini=default oblivionprefs.ini=", "plugins.txt=list");
  checkProfile<EnderalGame>(
      root + "/enderal", {"enderal_default.ini", "enderalprefs_default.ini"},
      {"enderal.ini", "enderalprefs.ini"}, {"Enderal/plugins.txt"},
      "enderal.ini=user enderalprefs.ini=user plugins.txt=list",
      "enderal.ini=default enderalprefs.ini=default",
      "enderal.ini=default enderalprefs.ini=default", "plugins.txt=list");
  checkProfile<EnderalSEGame>(
      root + "/enderalse", {"enderal_default.ini", "enderalprefs_default.ini"},
      {"Enderal.ini", "EnderalPrefs.ini"}, {"Enderal Special Edition/plugins.txt"},
      "enderal.ini=user enderalprefs.ini=user plugins.txt=list",
      "enderal.ini=default enderalprefs.ini=default",
      "enderal.ini=default enderalprefs.ini=default", "plugins.txt=list");
  checkProfile<MorrowindGame>(root + "/mw", {"Morrowind.ini"}, {},
                              {"Morrowind/plugins.txt"},
                              "morrowind.ini=default plugins.txt=list",
                              "morrowind.ini=default", "morrowind.ini=default",
                              "plugins.txt=list");
}

// ---- the INI before a program starts

void testPrepareIni(const QString& root)
{
  Setup<FalloutNVGame> s(root);
  const QString mine   = s.organizer.prof.path + "/fallout.ini";
  const QString theirs = s.myGames + "/fallout.ini";
  const auto launcher  = [](const QString& ini) {
    return value(ini, "bEnableFileSelection", "Launcher");
  };
  write(mine, "[Launcher]\r\nbEnableFileSelection=0\r\n[General]\r\nkept=1\r\n");
  write(theirs, "[General]\r\n");
  CHECK(s.organizer.aboutToRun("game.exe"));
  CHECK_EQ(launcher(mine), "1");
  CHECK_EQ(value(mine, "kept", "General"), "1");
  CHECK_EQ(launcher(theirs), "<none>");
  // set already: the file isn't written again
  const QByteArray set = "[Launcher]\r\nbEnableFileSelection = 1 \r\n";
  write(mine, set);
  CHECK(s.organizer.aboutToRun("game.exe"));
  CHECK(read(mine) == set);
  // without the profile's own INIs, the game's
  s.organizer.prof.localSettings = false;
  CHECK(s.organizer.aboutToRun("game.exe"));
  CHECK_EQ(launcher(theirs), "1");
  // no profile: nothing to do
  s.organizer.noProfile = true;
  write(theirs, "[General]\r\n");
  CHECK(s.organizer.aboutToRun("game.exe"));
  CHECK_EQ(launcher(theirs), "<none>");
}

// ---- the saves each game lists

template <class T>
void checkSaves(const QString& root, const QString& extension, const QByteArray& save,
                const QString& name)
{
  Setup<T> s(root);
  const QString folder = root + "/saves";
  write(folder + "/one." + extension, save);
  write(folder + "/broken." + extension, "not a save");
  write(folder + "/other.txt", save);
  const auto saves = s.game.listSaves(QDir(folder));
  CHECK(saves.size() == 1);
  if (saves.size() == 1) {
    CHECK_EQ(QFileInfo(saves[0]->getFilepath()).fileName(), "one." + extension);
    CHECK(saves[0]->getName().contains(name));
  }
}

constexpr QStringView CustomIni[] = {u"custom.ini"};
const GameDefinition CustomSaves  = [] {
  GameDefinition d = fallout();
  d.saveFormat     = SaveFormat::Custom;
  d.saveExtension  = u"sav";
  return d;
}();

class SaveReader : public Game
{
public:
  using Game::Game;
  using BethesdaGame::makeSaveGame;
};

void testListSaves(const QString& root)
{
  checkSaves<Fallout3Game>(root + "/f3", "fos", fallout3Header(false), "Courier");
  checkSaves<FalloutNVGame>(root + "/nv", "fos", fallout3Header(true), "Courier");
  checkSaves<SkyrimSEGame>(root + "/se", "ess", skyrimHeader("Whiterun"), "Whiterun");
  checkSaves<Fallout4Game>(root + "/f4", "fos", fallout4Header(), "Nora");
  checkSaves<OblivionGame>(root + "/obl", "ess", oblivionHeader(), "Hero");
  checkSaves<StarfieldGame>(root + "/sf", "sfs", starfieldSaveFile(), "Spacer");
  checkSaves<MorrowindGame>(root + "/mw", "ess", morrowindHeader(), "Nerevar");
  // Skyrim 2011 has the location in the code page, Enderal in UTF-8
  const QByteArray location = "Caf\xC3\xA9";
  if (::GetACP() == 1252) {
    checkSaves<SkyrimGame>(root + "/le", "ess", skyrimHeader(location),
                           QString::fromLatin1(location));
  }
  checkSaves<EnderalGame>(root + "/enderal", "ess", skyrimHeader(location),
                          QString::fromUtf8(location));

  // a game whose saves aren't read, and one that reads its own without saying how
  for (const GameDefinition* definition : {&Fallout, &CustomSaves}) {
    SaveReader game(*definition, root + "/none");
    write(root + "/none/saves/a.sav", fallout3Header(false));
    write(root + "/none/saves/a.", "x");
    CHECK(game.listSaves(QDir(root + "/none/saves")).empty());
    CHECK(game.makeSaveGame(root + "/none/saves/a.sav") == nullptr);
  }
}

// ---- the Creation Club list

void testCcPlugins(const QString& root)
{
  const QByteArray list = "# comment\r\nccA.esm\r\n\r\nccB.ESL\r\ncca.ESM\r\n";
  {
    Setup<SkyrimSEGame> s(root + "/se");
    CHECK(s.game.CCPlugins().isEmpty());
    write(s.dir + "/Skyrim.ccc", list);
    CHECK_EQ(s.game.CCPlugins().join('|'), "ccA.esm|ccB.ESL");
    const QStringList primary = s.game.primaryPlugins();
    CHECK_EQ(primary.mid(primary.size() - 3).join('|'), "dragonborn.esm|ccA.esm|ccB.ESL");
    // far too large to be one
    write(s.dir + "/Skyrim.ccc", QByteArray(1024 * 1024 + 1, 'a'));
    CHECK(s.game.CCPlugins().isEmpty());
  }
  const auto lower = [&](auto& s) {
    write(s.dir + "/Fallout4.ccc", list);
    write(s.dir + "/Skyrim.ccc", list);
    write(s.dir + "/SkyrimVR.ccc", list);
    CHECK_EQ(s.game.CCPlugins().join('|'),
             s.game.definition().ccFile.isEmpty() ? "" : "cca.esm|ccb.esl");
  };
  Setup<Fallout4Game> f4(root + "/f4");
  lower(f4);
  Setup<Fallout4VRGame> f4vr(root + "/f4vr");
  lower(f4vr);
  Setup<SkyrimVRGame> vr(root + "/vr");
  lower(vr);
  Setup<FalloutNVGame> none(root + "/nv");
  CHECK(none.game.CCPlugins().isEmpty());
}

// ---- Fallout 4's sTestFile lines, and the extender warnings

void testFallout4Game(const QString& root)
{
  Setup<Fallout4Game> s(root);
  const QString ini = s.organizer.prof.path + "/Fallout4Custom.ini";
  write(s.dir + "/Fallout4.ccc", "ccA.esm\r\n");
  CHECK(s.game.testFilePlugins().isEmpty());
  CHECK(s.game.primaryPlugins().contains("cca.esm"));
  CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::PluginsTxt);
  CHECK(s.game.sortMechanism() == IPluginGame::SortMechanism::LOOT);
  CHECK(s.game.mappings().size() == 2);
  CHECK(s.game.activeProblems().empty());
  write(ini, "[General]\r\nsTestFile1=One.esp\r\nsTestFile3=Two.esp\r\nsTestFile4=One.esp\r\n");
  CHECK_EQ(s.game.testFilePlugins().join('|'), "One.esp|Two.esp");
  CHECK(!s.game.primaryPlugins().contains("cca.esm"));
  CHECK(s.game.primaryPlugins().contains("Two.esp"));
  CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None);
  CHECK(s.game.sortMechanism() == IPluginGame::SortMechanism::NONE);
  CHECK(s.game.mappings().empty());
  const auto problems = s.game.activeProblems();
  CHECK(problems.size() == 1 && problems[0] == 1);
  CHECK_EQ(s.game.shortDescription(1), "sTestFile lines in Fallout4Custom.ini");
  CHECK(s.game.fullDescription(1).contains("sTestFile"));
  CHECK(!s.game.shortDescription(2).isEmpty() && !s.game.shortDescription(3).isEmpty());
  CHECK(!s.game.fullDescription(2).isEmpty());
  CHECK(s.game.shortDescription(9).isEmpty() && s.game.fullDescription(9).isEmpty());
  CHECK(!s.game.hasGuidedFix(1));
  s.game.startGuidedFix(1);
  // another game managed: nothing to say
  s.organizer.game = &s.organizer.managed;
  CHECK(s.game.activeProblems().empty());
  s.organizer.noProfile = true;
  CHECK(s.game.testFilePlugins().isEmpty());
  Folders::under(root + "/user");
  Fallout4Game alone;
  CHECK(alone.testFilePlugins().isEmpty());
  CHECK(alone.activeProblems().empty());
}

// the smallest file with the headers of a 32-bit exe, with or without the 4 GB bit
QByteArray exeHeader(bool largeAddress)
{
  QByteArray b(64, '\0');
  b[0]  = 'M';
  b[1]  = 'Z';
  b[60] = 64;
  QByteArray nt("PE\0\0\x4c\x01", 6);
  nt.append(QByteArray(16, '\0'));
  nt.append(char(largeAddress ? 0x22 : 0x02)).append('\x01');
  return b + nt;
}

void testMemoryPatch(const QString& root)
{
  QDir().mkpath(root);
  const QString probe = root + "/probe.exe";
  CHECK(!largeAddressAware(probe).has_value());
  write(probe, "not a program");
  CHECK(!largeAddressAware(probe).has_value());
  write(probe, exeHeader(true).left(80));
  CHECK(!largeAddressAware(probe).has_value());
  write(probe, exeHeader(false));
  CHECK(largeAddressAware(probe) == false);
  write(probe, exeHeader(true));
  CHECK(largeAddressAware(probe) == true);

  const auto check = [](auto& s) {
    const QString exe = s.dir + "/FalloutNV.exe";
    write(exe, exeHeader(false));
    CHECK(s.game.activeProblems().empty());  // the check is off
    s.organizer.settings[s.game.name() + "/memory_patch_check"] = true;
    CHECK(s.game.activeProblems() == std::vector<unsigned int>{1});
    CHECK_EQ(s.game.shortDescription(1), "The game can only use 2 GB of memory");
    CHECK(s.game.fullDescription(1).contains("FalloutNV.exe"));
    CHECK(s.game.shortDescription(9).isEmpty() && s.game.fullDescription(9).isEmpty());
    CHECK(!s.game.hasGuidedFix(1));
    s.game.startGuidedFix(1);
    // patched, or not readable
    write(exe, exeHeader(true));
    CHECK(s.game.activeProblems().empty());
    QFile::remove(exe);
    CHECK(s.game.activeProblems().empty());
    write(exe, exeHeader(false));
    // the older patch's own program
    write(s.dir + "/fnv4gb.exe", "x");
    CHECK(s.game.activeProblems().empty());
    QFile::remove(s.dir + "/fnv4gb.exe");
    // a patched exe in a mod's Root folder, only while the mod is on
    Mod mod;
    mod.folder = s.dir + "-mod";
    QDir().mkpath(mod.folder + "/Root");
    write(mod.folder + "/Root/FalloutNV.exe", exeHeader(true));
    s.organizer.mods.mods["4GB"] = &mod;
    s.organizer.mods.byPriority  = {"4GB", "gone"};
    s.organizer.mods.states["gone"] = IModList::STATE_ACTIVE;
    CHECK(s.game.activeProblems().size() == 1);
    s.organizer.mods.states["4GB"] = IModList::STATE_ACTIVE;
    CHECK(s.game.activeProblems().empty());
    write(mod.folder + "/Root/FalloutNV.exe", exeHeader(false));
    CHECK(s.game.activeProblems().size() == 1);
    // another game managed
    s.organizer.game = &s.organizer.managed;
    CHECK(s.game.activeProblems().empty());
  };
  Setup<FalloutNVGame> nv(root + "/nv");
  check(nv);
  Setup<TtwGame> ttw(root + "/ttw");
  check(ttw);
}

void testSkyrimSEProblems(const QString& root)
{
  Setup<SkyrimSEGame> s(root);
  // the loader without the runtime for this version
  programWithVersion(s.dir + "/SkyrimSE.exe", 1, 6, 1170, 0);
  write(s.dir + "/skse64_loader.exe", "x");
  CHECK(s.game.activeProblems().empty());  // the checks are off
  s.organizer.settings[s.game.name() + "/script_extender_checks"] = true;
  const auto problems = s.game.activeProblems();
  CHECK(problems.size() == 1 && problems[0] == 1);
  CHECK_EQ(s.game.shortDescription(1), "SKSE doesn't match the game version");
  CHECK(s.game.fullDescription(1).contains("skse64_1_6_1170.dll"));
  CHECK(!s.game.shortDescription(2).isEmpty() && !s.game.fullDescription(2).isEmpty());
  CHECK(s.game.shortDescription(9).isEmpty());
  CHECK(!s.game.hasGuidedFix(1));
  s.game.startGuidedFix(1);
}

// ---- Starfield

class Tree : public IFileTree
{
public:
  Tree(std::shared_ptr<const IFileTree> parent, QString name)
      : FileTreeEntry(parent, name), IFileTree()
  {}

protected:
  std::shared_ptr<IFileTree> makeDirectory(std::shared_ptr<const IFileTree> parent,
                                           QString name) const override
  {
    return std::make_shared<Tree>(parent, name);
  }
  bool doPopulate(std::shared_ptr<const IFileTree>,
                  std::vector<std::shared_ptr<FileTreeEntry>>&) const override
  {
    return true;
  }
  std::shared_ptr<IFileTree> doClone() const override
  {
    return std::make_shared<Tree>(nullptr, name());
  }
};

void testStarfieldCcc(const QString& root)
{
  Setup<StarfieldGame> s(root);
  const QString mine     = s.organizer.prof.path + "/Starfield.ccc";
  const QString theirs   = s.dir + "/Starfield.ccc";
  const QString setting  = s.game.name() + "/enable_loadorder_fix";
  const QByteArray list  = "# c\r\nSFBGS019.esm\r\n\r\nsfbgs019.esm\r\nStarfield.esm\r\n";
  CHECK(static_cast<bool>(s.organizer.plugins.refreshed));
  CHECK_EQ(s.game.steamAPPId(), "1716740");

  // without the fix: the game's own list, lower case, each once, no masters
  write(theirs, list);
  s.organizer.plugins.refreshed();
  CHECK(!QFile::exists(mine));
  CHECK_EQ(s.game.CCPlugins().join('|'), "sfbgs019.esm");
  auto mappings = s.game.mappings();
  CHECK(mappings.size() == 2);
  CHECK(!QFile::exists(mine));

  // with it: the profile's list, written from the game's masters
  s.organizer.settings[setting] = true;
  s.organizer.plugins.refreshed();
  CHECK_EQ(QString::fromUtf8(read(mine)),
           s.game.primaryPlugins().join('\n') + "\n");
  CHECK(s.game.CCPlugins().isEmpty());
  QFile::remove(mine);
  mappings = s.game.mappings();
  CHECK(QFile::exists(mine));
  CHECK(mappings.size() == 4);
  if (mappings.size() == 4) {
    CHECK_EQ(mappings[2].source, mine);
    CHECK_EQ(mappings[2].destination, theirs);
    CHECK_EQ(mappings[3].destination, s.myGames + "/Starfield.ccc");
  }
  // the installed Creations count, whichever list is read
  write(s.appData + "/Starfield/ContentCatalog.txt",
        "{\"TM_1\":{\"Title\":\"Ships\",\"Files\":[\"sfbta01.esm\",\"sfbta01 - Main.ba2\"]}}");
  CHECK_EQ(s.game.CCPlugins().join('|'), "sfbta01.esm");

  // part of it held by another program: nothing from it
  s.organizer.settings[setting] = false;
  write(theirs, list);
  {
    faultseam::LockedBytes locked(QDir::toNativeSeparators(theirs).toStdWString());
    CHECK(locked.locked());
    CHECK_EQ(s.game.CCPlugins().join('|'), "sfbta01.esm");
  }

  // far too large, or no profile folder: nothing from it
  write(theirs, QByteArray(1024 * 1024 + 1, 'a'));
  CHECK_EQ(s.game.CCPlugins().join('|'), "sfbta01.esm");
  s.organizer.settings[setting] = true;
  const QString profile         = s.organizer.profileFolder;
  s.organizer.profileFolder.clear();
  QFile::remove(mine);
  s.organizer.plugins.refreshed();
  CHECK(!QFile::exists(mine));
  write(theirs, list);
  CHECK(s.game.CCPlugins().contains("sfbgs019.esm"));
  s.organizer.profileFolder = profile;

  // sTestFile lines: the game ignores plugins.txt
  CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::PluginsTxt);
  write(s.organizer.prof.path + "/StarfieldCustom.ini",
        "[General]\r\nsTestFile1=Test.esm\r\nsTestFile2=Test.esm\r\n");
  CHECK_EQ(s.game.testFilePlugins().join('|'), "Test.esm");
  CHECK(s.game.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None);
  CHECK(s.game.primaryPlugins().contains("Test.esm"));
  CHECK_EQ(s.game.CCPlugins().join('|'), "sfbta01.esm");
  mappings = s.game.mappings();
  CHECK(mappings.size() == 2);  // the .ccc alone
  s.organizer.settings[setting] = false;
  CHECK(s.game.mappings().empty());
  // and the plugin list is left alone
  const auto lists = s.feature<GamePlugins>();
  write(s.organizer.prof.path + "/plugins.txt", "mine");
  lists->readPluginLists(&s.organizer.plugins);
  lists->writePluginLists(&s.organizer.plugins);
  CHECK(read(s.organizer.prof.path + "/plugins.txt") == "mine");
  s.organizer.noProfile = true;
  CHECK(s.game.testFilePlugins().isEmpty());

  // MO2 asks the game to prepare an INI: it has nothing to set
  s.organizer.noProfile = false;
  QFile::remove(s.organizer.prof.path + "/StarfieldPrefs.ini");
  CHECK(s.organizer.aboutToRun("Starfield.exe"));
  CHECK(!QFile::exists(s.organizer.prof.path + "/StarfieldPrefs.ini"));

  Folders::under(root + "/user");
  StarfieldGame alone;
  CHECK(alone.mappings().empty());
  CHECK(alone.testFilePlugins().isEmpty());
  CHECK(alone.activeProblems().empty());
  CHECK(!alone.hasGuidedFix(1));
  alone.startGuidedFix(1);
}

void testStarfieldFolders(const QString& root)
{
  Setup<StarfieldGame> s(root);
  // mods go to My Games' Data, made once the game has its folder there
  CHECK_EQ(s.game.dataDirectory().absolutePath(), s.myGames + "/Data");
  CHECK(!QDir(s.myGames).exists());
  QDir().mkpath(s.myGames);
  CHECK(s.game.dataDirectory().exists());
  const auto second = s.game.secondaryDataDirectories();
  CHECK(second.size() == 1);
  CHECK_EQ(second.value("game_data").absolutePath(), s.dir + "/Data");
}

void testStarfieldProblems(const QString& root)
{
  Setup<StarfieldGame> s(root);
  s.organizer.files = {"x/Data/B.esp", "x/Data/A.ESP", "x/Data/Off.esp", "x/Data/C.esm"};
  s.organizer.plugins.add("B.esp", IPluginList::STATE_ACTIVE);
  s.organizer.plugins.add("A.ESP", IPluginList::STATE_ACTIVE);
  s.organizer.plugins.add("Off.esp", IPluginList::STATE_INACTIVE);
  s.organizer.plugins.add("C.esm", IPluginList::STATE_ACTIVE);
  write(s.organizer.prof.path + "/StarfieldCustom.ini", "[General]\r\nsTestFile1=T.esm\r\n");
  CHECK(s.game.activeProblems().empty());  // both warnings off
  s.organizer.settings[s.game.name() + "/enable_esp_warning"]         = true;
  s.organizer.settings[s.game.name() + "/enable_management_warnings"] = true;
  const auto problems = s.game.activeProblems();
  CHECK(problems.size() == 2 && problems[0] == 1 && problems[1] == 2);
  CHECK_EQ(s.game.shortDescription(1), "ESP plugins are active");
  CHECK_EQ(s.game.shortDescription(2), "sTestFile lines in StarfieldCustom.ini");
  CHECK(s.game.fullDescription(1).contains("A.ESP, B.esp</p>"));
  CHECK(s.game.fullDescription(2).contains("sTestFile"));
  CHECK(s.game.shortDescription(9).isEmpty() && s.game.fullDescription(9).isEmpty());
  s.organizer.game = &s.organizer.managed;
  CHECK(s.game.activeProblems().empty());
}

void testStarfieldArchivesAndContent(const QString& root)
{
  Setup<StarfieldGame> s(root);
  const auto archives = s.feature<DataArchives>();
  CHECK(archives->vanillaArchives().contains("Starfield - Animations.ba2"));
  CHECK(archives->archives(&s.organizer.prof).isEmpty());
  write(s.dir + "/Starfield.ini",
        "[Archive]\r\nSResourceArchiveList=a.ba2, b.ba2\r\nsResourceIndexFileList=i.ba2\r\n"
        "SResourceArchiveMemoryCacheList=m.ba2\r\nsResourceStartUpArchiveList=s.ba2\r\n"
        "sResourceEnglishVoiceList=v.ba2\r\n");
  const QString custom = s.organizer.prof.path + "/StarfieldCustom.ini";
  const QByteArray mine = "[Archive]\r\nsResourceIndexFileList=mine.ba2 , other.ba2\r\n";
  write(custom, mine);
  CHECK_EQ(archives->archives(&s.organizer.prof).join('|'),
           "a.ba2|b.ba2|mine.ba2|other.ba2|m.ba2|s.ba2|v.ba2");
  // the list isn't MO2's to change
  archives->addArchive(&s.organizer.prof, 0, "new.ba2");
  archives->removeArchive(&s.organizer.prof, "a.ba2");
  CHECK(read(custom) == mine);

  const auto content = s.feature<ModDataContent>();
  const auto all     = content->getAllContents();
  CHECK(all.size() > 3);
  QStringList last;
  for (std::size_t i = all.size() - 3; i < all.size(); ++i) {
    last.append(QString::number(all[i].id()) + all[i].name());
  }
  CHECK_EQ(last.join('|'), "15Materials|16Geometries|17Video");
  auto tree = std::make_shared<Tree>(nullptr, "");
  tree->addDirectory("Materials");
  tree->addDirectory("geometries");
  tree->addDirectory("video");
  tree->addDirectory("meshes");
  tree->addFile("plugin.esm");
  const auto ids = content->getContentsFor(tree);
  for (const int id : {15, 16, 17}) {
    CHECK(std::count(ids.begin(), ids.end(), id) == 1);
  }
  auto bare = std::make_shared<Tree>(nullptr, "");
  bare->addFile("materials");
  const auto none = content->getContentsFor(bare);
  CHECK(std::count(none.begin(), none.end(), 15) == 0);
}

void testStarfieldCreations(const QString& root)
{
  Setup<StarfieldGame> s(root);
  const QString catalog = s.appData + "/Starfield/ContentCatalog.txt";
  CHECK(parseContentCatalog(s.appData, "Starfield").empty());
  write(catalog,
        "{\"ContentCatalog\":{\"Files\":[\"no.esm\"]},"
        "\"TM_1\":{\"Title\":\"Ships\",\"Files\":[\"sfbta01.esm\",\"sfbta01 - Main.ba2\","
        "\"extra.esp\",\"small.esl\"]},"
        "\"TM_2\":{\"Title\":\"Art\",\"Files\":[\"art - Textures.ba2\"]}}");
  const auto parsed = parseContentCatalog(s.appData, "Starfield");
  CHECK(parsed.size() == 3);
  CHECK(parsed.count("sfbta01.esm") == 1 && parsed.at("small.esl").name == "Ships" &&
        parsed.at("extra.esp").files.size() == 4);

  const auto mods = s.feature<UnmanagedMods>();
  const QString mine = s.myGames + "/Data/";
  const QString game = s.dir + "/Data/";
  for (const QString& file :
       {mine + "sfbta01.esm", mine + "sfbta01 - Main.ba2", mine + "readme.txt",
        game + "Starfield.esm", game + "Hand.esp", game + "Hand - Textures.ba2"}) {
    write(file, "x");
  }
  QStringList found = mods->mods(false);
  found.sort();
  CHECK_EQ(found.join('|'), "Hand|sfbta01");
  CHECK(mods->mods(true).isEmpty());
  CHECK_EQ(mods->displayName("sfbta01"), "Ships");
  CHECK_EQ(mods->displayName("Hand"), "Hand");
  CHECK_EQ(mods->referenceFile("Hand").absoluteFilePath(), game + "Hand.esp");
  CHECK_EQ(mods->referenceFile("sfbta01").absoluteFilePath(), mine + "sfbta01.esm");
  CHECK(mods->referenceFile("absent").filePath().isEmpty());
  CHECK_EQ(mods->secondaryFiles("Hand").join('|'), game + "Hand - Textures.ba2");
  const QStringList creation = mods->secondaryFiles("sfbta01");
  CHECK(creation.contains("extra.esp") && creation.contains(mine + "sfbta01 - Main.ba2"));

  // damaged, or far too large to be a catalog: no Creations
  write(catalog, "{\"TM_1\":");
  CHECK(parseContentCatalog(s.appData, "Starfield").empty());
  QFile big(catalog);
  CHECK(big.open(QIODevice::ReadWrite) && big.resize(65 * 1024 * 1024));
  big.close();
  CHECK(parseContentCatalog(s.appData, "Starfield").empty());
}

// ---- Morrowind

QString gameFiles(const QString& ini)
{
  QStringList out;
  for (int i = 0; i < 8; ++i) {
    const QString name = iniValue(ini, "Game Files", "GameFile" + QString::number(i), "-");
    if (name != "-") {
      out.append(QString::number(i) + ":" + name);
    }
  }
  return out.join('|');
}

struct Morrowind
{
  Setup<MorrowindGame> s;
  QString ini;
  QString plugins;
  QString loadOrder;
  std::shared_ptr<GamePlugins> lists;

  explicit Morrowind(const QString& root) : s(root)
  {
    ini       = s.organizer.prof.path + "/Morrowind.ini";
    loadOrder = s.organizer.prof.path + "/loadorder.txt";
    s.organizer.plugins.add("morrowind.esm");
    int minute = 0;
    for (const QString name : {"B.esp", "A.esp", "C.esp"}) {
      s.organizer.plugins.add(name);
      write(s.dir + "/Data Files/" + name, "x");
      setTime(s.dir + "/Data Files/" + name,
              QDateTime(QDate(2020, 1, 1), QTime(12, ++minute)));
    }
    lists = s.feature<GamePlugins>();
  }
  Plugins& list() { return s.organizer.plugins; }
};

void testMorrowindLists(const QString& root)
{
  Morrowind m(root);
  CHECK(!m.lists->lightPluginsAreSupported() && !m.lists->mediumPluginsAreSupported());
  // never read: nothing is written
  m.lists->writePluginLists(&m.list());
  CHECK(!QFile::exists(m.ini) && !QFile::exists(m.loadOrder));
  // no lists: the order from the file times, the game's master active
  CHECK_EQ(m.lists->getLoadOrder().join('|'), "morrowind.esm|B.esp|A.esp|C.esp");
  m.lists->readPluginLists(&m.list());
  CHECK_EQ(m.list().order.join('|'), "morrowind.esm|B.esp|A.esp|C.esp");
  CHECK(m.list().active("morrowind.esm") && !m.list().active("A.esp"));

  // the INI's [Game Files] are the active ones, whatever their case
  write(m.ini, "[General]\r\nkept=1\r\n[Game Files]\r\nGameFile0=Morrowind.esm\r\n"
               "GameFile1=a.ESP \r\nGameFile3=C.esp\r\n");
  m.lists->readPluginLists(&m.list());
  CHECK(m.list().active("A.esp") && !m.list().active("B.esp") && !m.list().active("C.esp"));

  // written: the section anew, the rest of the INI as it was
  write(m.ini, "[General]\r\nkept=1\r\n[Game Files]\r\nGameFile0=old.esp\r\n"
               "GameFile1=older.esp\r\nGameFile2=oldest.esp\r\n");
  m.list().setState("C.esp", IPluginList::STATE_ACTIVE);
  takeBoxes();
  m.lists->writePluginLists(&m.list());
  CHECK(takeBoxes().isEmpty());
  CHECK_EQ(gameFiles(m.ini), "0:morrowind.esm|1:A.esp|2:C.esp");
  CHECK_EQ(value(m.ini, "kept", "General"), "1");
  CHECK(read(m.loadOrder) == Header + "morrowind.esm\r\nB.esp\r\nA.esp\r\nC.esp\r\n");

  // loadorder.txt gives the order
  write(m.loadOrder, Header + "C.esp\r\nMorrowind.esm\r\nA.esp\r\nc.esp\r\n");
  touchNow(m.loadOrder);
  CHECK_EQ(m.lists->getLoadOrder().join('|'), "morrowind.esm|C.esp|A.esp");
  m.lists->readPluginLists(&m.list());
  CHECK_EQ(m.list().order.join('|'), "morrowind.esm|C.esp|A.esp");

  // only the INI changed since (a tool): the order from the file times, a mod's file
  // from the mod's folder, the same time by name
  Mod mod;
  mod.folder = root + "/mod";
  write(mod.folder + "/C.esp", "x");
  setTime(mod.folder + "/C.esp", QDateTime(QDate(2019, 1, 1), QTime(12, 0)));
  m.s.organizer.mods.mods["a mod"] = &mod;
  m.list().origins["c.esp"]        = "a mod";
  setTime(m.s.dir + "/Data Files/B.esp", QDateTime(QDate(2020, 1, 1), QTime(12, 2)));
  setTime(m.loadOrder, QDateTime(QDate(2020, 1, 1), QTime(12, 0)));
  write(m.ini, "[Game Files]\r\nGameFile0=Morrowind.esm\r\nGameFile1=B.esp\r\n");
  touchNow(m.ini);
  m.lists->readPluginLists(&m.list());
  CHECK_EQ(m.list().order.join('|'), "morrowind.esm|C.esp|A.esp|B.esp");
  CHECK(m.list().active("B.esp") && !m.list().active("C.esp"));

  // nothing at all: loadorder.txt stays, the INI's list is empty
  write(m.loadOrder, "kept");
  const Plugins empty;
  m.lists->writePluginLists(&empty);
  CHECK(read(m.loadOrder) == "kept");
  CHECK_EQ(gameFiles(m.ini), "");

  // without the profile's own INIs, the game's
  m.s.organizer.prof.localSettings = false;
  write(m.s.dir + "/Morrowind.ini", "[Game Files]\r\nGameFile0=C.esp\r\n");
  m.lists->readPluginLists(&m.list());
  CHECK(m.list().active("C.esp") && !m.list().active("B.esp"));
  m.lists->writePluginLists(&m.list());
  CHECK_EQ(gameFiles(m.s.dir + "/Morrowind.ini"), "0:morrowind.esm|1:C.esp");
}

// an INI that can't be written: said once for each file, with the advice that goes
// with where it is
void testMorrowindUnwritable(const QString& root)
{
  Morrowind m(root);
  const QByteArray original = "[Game Files]\r\nGameFile0=Morrowind.esm\r\n";
  const auto fails          = [&](const QString& ini) {
    write(ini, original);
    m.lists->readPluginLists(&m.list());
    Held held(ini, FILE_SHARE_READ);
    takeBoxes();
    m.lists->writePluginLists(&m.list());
    const QStringList first = takeBoxes();
    m.lists->writePluginLists(&m.list());
    CHECK(takeBoxes().isEmpty());
    CHECK(read(ini) == original);
    return first.join('|');
  };
  const QString profile = fails(m.ini);
  CHECK(profile.contains("read-only or open in another program"));
  CHECK(profile.contains(QDir::toNativeSeparators(m.ini)));
  m.s.organizer.prof.localSettings = false;
  const QString game               = fails(m.s.dir + "/Morrowind.ini");
  CHECK(game.contains("move the game out of Program Files"));
}

void testMorrowindArchives(const QString& root)
{
  Setup<MorrowindGame> s(root);
  const auto archives = s.feature<DataArchives>();
  CHECK_EQ(archives->vanillaArchives().join('|'), "Morrowind.bsa");
  const QString ini = s.organizer.prof.path + "/morrowind.ini";
  CHECK(archives->archives(&s.organizer.prof).isEmpty());
  write(ini, "[General]\r\nkept=1\r\n[Archives]\r\nArchive 0=one.bsa\r\nArchive 1= two.bsa \r\n"
             "Archive 3=gap.bsa\r\n");
  CHECK_EQ(archives->archives(&s.organizer.prof).join('|'), "one.bsa|two.bsa");
  archives->addArchive(&s.organizer.prof, 0, "first.bsa");
  archives->addArchive(&s.organizer.prof, INT_MAX, "last.bsa");
  archives->addArchive(&s.organizer.prof, 0, "ONE.bsa");  // there already
  CHECK_EQ(archives->archives(&s.organizer.prof).join('|'),
           "first.bsa|one.bsa|two.bsa|last.bsa");
  CHECK_EQ(value(ini, "Archive 3", "Archives"), "last.bsa");
  archives->removeArchive(&s.organizer.prof, "Two.BSA");
  archives->removeArchive(&s.organizer.prof, "absent.bsa");
  CHECK_EQ(archives->archives(&s.organizer.prof).join('|'), "first.bsa|one.bsa|last.bsa");
  CHECK_EQ(value(ini, "Archive 3", "Archives"), "<none>");
  CHECK_EQ(value(ini, "kept", "General"), "1");
  // held for writing by another program: as it was
  {
    const QByteArray before = read(ini);
    Held held(ini, FILE_SHARE_READ);
    archives->addArchive(&s.organizer.prof, 0, "held.bsa");
    CHECK(read(ini) == before);
  }
  // the game folder's without the profile's own INIs
  s.organizer.prof.localSettings = false;
  write(s.dir + "/morrowind.ini", "[Archives]\r\nArchive 0=game.bsa\r\n");
  CHECK_EQ(archives->archives(&s.organizer.prof).join('|'), "game.bsa");
}

void testMorrowindSaves(const QString& root)
{
  Setup<MorrowindGame> s(root);
  CHECK_EQ(s.game.documentsDirectory().absolutePath(), s.dir);
  CHECK_EQ(s.game.savesDirectory().absolutePath(), s.dir + "/Saves");
  const auto saves = s.feature<LocalSavegames>();
  const auto mapping = saves->mappings(QDir(s.organizer.prof.path + "/saves"));
  CHECK(mapping.size() == 1 && mapping[0].isDirectory && mapping[0].createTarget);
  CHECK_EQ(mapping[0].source, s.organizer.prof.path + "/saves");
  CHECK_EQ(mapping[0].destination, s.dir + "/Saves");

  // the game's saves move aside while the profile has its own, and back
  write(s.dir + "/Saves/mine.ess", "mine");
  CHECK(!saves->prepareProfile(&s.organizer.prof));
  s.organizer.prof.localSaves = true;
  CHECK(saves->prepareProfile(&s.organizer.prof));
  CHECK(read(s.dir + "/_Saves/mine.ess") == "mine" && !QDir(s.dir + "/Saves").exists());
  CHECK(!saves->prepareProfile(&s.organizer.prof));
  s.organizer.prof.localSaves = false;
  CHECK(saves->prepareProfile(&s.organizer.prof));
  CHECK(read(s.dir + "/Saves/mine.ess") == "mine" && !QDir(s.dir + "/_Saves").exists());

  // a folder that can't be moved stays where it is, with its saves
  const auto held = [&](const QString& file) {
    Held open(file);
    return saves->prepareProfile(&s.organizer.prof);
  };
  s.organizer.prof.localSaves = true;
  CHECK(held(s.dir + "/Saves/mine.ess"));
  CHECK(read(s.dir + "/Saves/mine.ess") == "mine");
  CHECK(saves->prepareProfile(&s.organizer.prof));
  s.organizer.prof.localSaves = false;
  CHECK(held(s.dir + "/_Saves/mine.ess"));
  CHECK(read(s.dir + "/_Saves/mine.ess") == "mine");
}
