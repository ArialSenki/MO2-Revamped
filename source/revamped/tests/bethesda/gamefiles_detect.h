// MO2 Revamped: tests of how the Bethesda games' files are told from other folders (not
// shipped), included by gamefiles_test.cpp inside its namespace: the mod data checker and
// content column, the script extender and Address Library checks, the registry and
// Windows folders, the store files (Epic, Steam) and the PE header.

// ---- a mod archive: where its data goes

void testDataChecker(const QString& root)
{
  using Check = ModDataChecker::CheckReturn;
  const auto make = [](std::initializer_list<const char*> files,
                       std::initializer_list<const char*> folders) {
    auto tree = std::make_shared<Tree>(nullptr, "");
    for (const char* folder : folders) {
      tree->addDirectory(folder);
    }
    for (const char* file : files) {
      tree->addFile(file);
    }
    return tree;
  };
  {
    Setup<SkyrimSEGame> s(root + "/skyrim");
    const auto checker = s.feature<ModDataChecker>();
    CHECK(checker->dataLooksValid(make({}, {})) == Check::INVALID);
    CHECK(checker->dataLooksValid(make({"readme.txt"}, {"docs"})) == Check::INVALID);
    CHECK(checker->dataLooksValid(make({"readme.txt"}, {"Meshes"})) == Check::VALID);
    CHECK(checker->dataLooksValid(make({"mod.esp"}, {})) == Check::VALID);
    // a Root/ folder goes to the game folder (Wabbajack lists): with no Data beside it
    CHECK(checker->dataLooksValid(make({}, {"root"})) == Check::VALID);
    CHECK(checker->dataLooksValid(make({}, {"Root", "Data"})) == Check::INVALID);
    // no fixing folder: the tree comes back as it is
    const auto tree = make({"a.txt"}, {});
    CHECK(checker->fix(tree) == tree);
  }
  {
    // Oblivion: files that all start with OBSE belong in OBSE/Plugins
    Setup<OblivionGame> s(root + "/oblivion");
    const auto checker = s.feature<ModDataChecker>();
    CHECK(checker->dataLooksValid(make({}, {})) == Check::FIXABLE);  // an empty archive
    CHECK(checker->dataLooksValid(make({"OBSE_a.dll", "obse_b.dll"}, {})) == Check::FIXABLE);
    CHECK(checker->dataLooksValid(make({"OBSE_a.dll", "other.dll"}, {})) == Check::INVALID);
    CHECK(checker->dataLooksValid(make({"OBSE_a.dll"}, {"somewhere"})) == Check::INVALID);
    CHECK(checker->dataLooksValid(make({"OBSE_a.dll"}, {"textures"})) == Check::VALID);
    const auto fixed = checker->fix(make({"OBSE_a.dll", "obse_b.dll"}, {}));
    CHECK(fixed != nullptr && fixed->find("OBSE/Plugins/OBSE_a.dll") != nullptr &&
          fixed->find("OBSE/Plugins/obse_b.dll") != nullptr);
  }
}

void testContentColumn(const QString& root)
{
  const auto build = [](bool optionalHasFiles) {
    auto tree = std::make_shared<Tree>(nullptr, "");
    for (const char* file : {"a.esp", "b.esm", "c.esl", "d.bsa", "e.ba2", "f.ini", "meta.ini",
                             "g.modgroups", "h.txt"}) {
      tree->addFile(file);
    }
    for (const char* folder : {"textures", "icons", "bookart", "meshes", "interface", "menus",
                               "music", "sound", "scripts", "SkyProc Patchers", "MCM",
                               "materials", "skse/plugins",
                               "meshes/actors/character/facegendata"}) {
      tree->addDirectory(folder);
    }
    if (optionalHasFiles) {
      tree->addDirectory("Optional")->addFile("x.esp");
    } else {
      tree->addDirectory("Optional");
    }
    tree->addFile("skse/plugins/x.dll");
    return tree;
  };
  Setup<SkyrimSEGame> s(root + "/skyrim");
  const auto content = s.feature<ModDataContent>();
  std::set<int> all;
  for (const auto& c : content->getAllContents()) {
    all.insert(c.id());
  }
  // the folders and files of every kind, each counted once as the kind it is (the INI
  // named meta.ini is MO2's own, no content); Skyrim has no materials. The extender's
  // data is only shown without a plugin, and this one has a DLL
  const int extenderData = static_cast<int>(mo2r::bethesda::Content::ExtenderData);
  CHECK(all.erase(extenderData) == 1);
  const auto full = content->getContentsFor(build(true));
  CHECK(std::set<int>(full.begin(), full.end()) == all);
  const int optional = static_cast<int>(mo2r::bethesda::Content::Optional);
  CHECK(std::count(full.begin(), full.end(), optional) == 1);
  const auto empty = content->getContentsFor(build(false));
  CHECK(std::count(empty.begin(), empty.end(), optional) == 0);  // an empty Optional is no content
  auto plain = std::make_shared<Tree>(nullptr, "");
  plain->addFile("meta.ini");
  plain->addFile("notes.txt");
  CHECK(content->getContentsFor(plain).empty());
  // the script extender's folder without a DLL: its files and its data, no plugin
  // (Dynamic String Distributor's JSON in a folder of its own)
  const auto ids = [](std::vector<int> v) {
    return std::set<int>(v.begin(), v.end());
  };
  const int extenderFiles = static_cast<int>(mo2r::bethesda::Content::ExtenderFiles);
  auto folderOnly = std::make_shared<Tree>(nullptr, "");
  folderOnly->addDirectory("skse/plugins/DynamicStringDistributor/Skyrim.esm")
      ->addFile("strings.json");
  CHECK((ids(content->getContentsFor(folderOnly)) == std::set<int>{extenderFiles, extenderData}));
  // an empty folder is no data; a DLL in a subfolder is no plugin
  auto emptyFolder = std::make_shared<Tree>(nullptr, "");
  emptyFolder->addDirectory("skse/plugins");
  CHECK((ids(content->getContentsFor(emptyFolder)) == std::set<int>{extenderFiles}));
  auto nested = std::make_shared<Tree>(nullptr, "");
  nested->addDirectory("skse/plugins/sub")->addFile("y.dll");
  CHECK((ids(content->getContentsFor(nested)) == std::set<int>{extenderFiles, extenderData}));
  // Skyrim has SkyProc patchers; Skyrim SE doesn't
  Setup<SkyrimGame> lE(root + "/skyrim le");
  const auto skyprocs = lE.feature<ModDataContent>()->getContentsFor(build(true));
  CHECK(std::count(skyprocs.begin(), skyprocs.end(), static_cast<int>(mo2r::bethesda::Content::SkyProc)) == 1);
  // Fallout 4 has materials
  Setup<Fallout4Game> f(root + "/fallout4");
  const auto fallout = f.feature<ModDataContent>()->getContentsFor(build(true));
  CHECK(std::count(fallout.begin(), fallout.end(), static_cast<int>(mo2r::bethesda::Content::Material)) == 1);
}

// ---- the script extender and the Address Library

void testExtenderChecks(const QString& root)
{
  CHECK(joinedVersion("", 3, "_").isEmpty());
  CHECK(joinedVersion("1.0.0.0", 3, "_").isEmpty());
  CHECK(joinedVersion(".", 3, "_").isEmpty());
  CHECK_EQ(joinedVersion("1.6", 3, "_"), "1_6_0");
  CHECK_EQ(joinedVersion("1.6.1170.0", 3, "_"), "1_6_1170");
  CHECK_EQ(joinedVersion("1.6.1170.0", 4, "-"), "1-6-1170-0");

  // a game without a script extender, and one that was never set up
  Setup<Fallout3Game> noExtender(root + "/fallout3");
  CHECK(!extenderRuntimeMissing(&noExtender.game, nullptr));
  CHECK(!addressLibraryMissing(&noExtender.game, nullptr));
  SkyrimSEGame neverSetUp;
  CHECK(!extenderRuntimeMissing(&neverSetUp, nullptr));
  CHECK(!addressLibraryMissing(&neverSetUp, nullptr));

  Setup<SkyrimSEGame> s(root);
  const QString runtime = "skse64_1_6_1170.dll";
  QString expected;
  CHECK(!extenderRuntimeMissing(&s.game, &expected));  // no loader: no extender
  write(s.dir + "/skse64_loader.exe", "x");
  CHECK(!extenderRuntimeMissing(&s.game, &expected));  // no version of the game to look for
  CHECK(!addressLibraryMissing(&s.game, &expected));
  programWithVersion(s.dir + "/SkyrimSE.exe", 1, 6, 1170, 0);
  CHECK(extenderRuntimeMissing(&s.game, &expected));
  CHECK_EQ(expected, runtime);
  CHECK(extenderRuntimeMissing(&s.game, nullptr));
  // the game's script extender feature is gone: nothing to look the runtime up for
  {
    const auto features = s.organizer.features.list;
    auto& list          = s.organizer.features.list;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [](const auto& f) {
                                return f->typeInfo() == typeid(ScriptExtender);
                              }),
               list.end());
    CHECK(list.size() < features.size());
    CHECK(!extenderRuntimeMissing(&s.game, nullptr));
    list = features;
  }

  // an active mod's Root/ folder puts it there at launch; an inactive one doesn't
  Mod inactive, active, bare;
  inactive.folder = root + "/inactive";
  active.folder   = root + "/active";
  bare.folder     = root + "/bare";
  write(inactive.folder + "/Root/" + runtime, "x");
  write(bare.folder + "/readme.txt", "x");
  s.organizer.mods.mods       = {{"Inactive", &inactive}, {"Active", &active}, {"Bare", &bare}};
  s.organizer.mods.byPriority = {"Inactive", "Gone", "Bare", "Active"};
  s.organizer.mods.states     = {{"Gone", IModList::STATE_ACTIVE},
                                 {"Bare", IModList::STATE_ACTIVE},
                                 {"Active", IModList::STATE_ACTIVE}};
  CHECK(extenderRuntimeMissing(&s.game, nullptr));
  write(active.folder + "/Root/" + runtime, "x");
  CHECK(!extenderRuntimeMissing(&s.game, nullptr));
  QFile::remove(active.folder + "/Root/" + runtime);
  CHECK(extenderRuntimeMissing(&s.game, nullptr));
  // the extender installed as a mod: its loader only in an active mod's Root/
  QFile::remove(s.dir + "/skse64_loader.exe");
  CHECK(!extenderRuntimeMissing(&s.game, nullptr));
  write(inactive.folder + "/Root/skse64_loader.exe", "x");
  CHECK(!extenderRuntimeMissing(&s.game, nullptr));
  write(active.folder + "/Root/skse64_loader.exe", "x");
  CHECK(extenderRuntimeMissing(&s.game, nullptr));
  write(active.folder + "/Root/" + runtime, "x");
  CHECK(!extenderRuntimeMissing(&s.game, nullptr));
  QFile::remove(active.folder + "/Root/" + runtime);
  QFile::remove(active.folder + "/Root/skse64_loader.exe");
  write(s.dir + "/skse64_loader.exe", "x");
  write(s.dir + "/" + runtime, "x");
  CHECK(!extenderRuntimeMissing(&s.game, nullptr));
  QFile::remove(s.dir + "/" + runtime);

  // the Address Library: only when the list has DLLs and Address Library files of other versions
  QStringList dlls, bins, versions;
  s.organizer.finder = [&](const QString& folder, const QStringList& filters) {
    CHECK_EQ(folder, "SKSE/Plugins");
    if (filters == QStringList{"*.dll"}) {
      return dlls;
    }
    if (filters == QStringList{"versionlib-*.bin", "version-*.bin"}) {
      return bins;
    }
    return filters == QStringList{"versionlib-1-6-1170-0.bin", "version-1-6-1170-0.bin"} ? versions
                                                                                        : QStringList();
  };
  CHECK(!addressLibraryMissing(&s.game, &expected));  // no DLL
  dlls = {"x/SKSE/Plugins/a.dll"};
  CHECK(!addressLibraryMissing(&s.game, &expected));  // no Address Library at all
  bins = {"x/SKSE/Plugins/versionlib-1-5-97-0.bin"};
  CHECK(addressLibraryMissing(&s.game, &expected));
  CHECK_EQ(expected, "SKSE/Plugins/versionlib-1-6-1170-0.bin");
  versions = {"x/SKSE/Plugins/versionlib-1-6-1170-0.bin"};
  CHECK(!addressLibraryMissing(&s.game, nullptr));
  versions.clear();

  // both are told by the game's problems, and described
  s.organizer.settings[s.game.name() + "/script_extender_checks"] = true;
  const auto problems = s.game.activeProblems();
  CHECK(problems.size() == 2 && problems[0] == 1 && problems[1] == 2);
  CHECK(s.game.fullDescription(2).contains("versionlib-1-6-1170-0.bin"));
  CHECK(s.game.fullDescription(1).contains(runtime));

  // Fallout 4 names its own files
  Setup<Fallout4Game> f(root + "/fallout4");
  programWithVersion(f.dir + "/Fallout4.exe", 1, 10, 163, 0);
  f.organizer.finder = [](const QString& folder, const QStringList& filters) {
    CHECK_EQ(folder, "F4SE/Plugins");
    return filters == QStringList{"*.dll"} || filters == QStringList{"version-*.bin"}
               ? QStringList{"x"}
               : QStringList();
  };
  CHECK(addressLibraryMissing(&f.game, &expected));
  CHECK_EQ(expected, "F4SE/Plugins/version-1-10-163-0.bin");
}

// ---- the registry and Windows' folders

void testWinFolders(const QString& root, FakeRegistry& registry)
{
  Folders::under(root + "/user");
  registry.userRaw("Software\\MO2R-winfolders", "empty", REG_SZ, QByteArray());
  registry.userRaw("Software\\MO2R-winfolders", "expand", REG_EXPAND_SZ,
                   QByteArray("%\0T\0E\0M\0P\0%\0\0\0", 14));
  registry.user("Software\\MO2R-winfolders", "text", "a value");
  CHECK_EQ(registryString(HKEY_CURRENT_USER, "Software\\MO2R-winfolders", "text"), "a value");
  CHECK(registryString(HKEY_CURRENT_USER, "Software\\MO2R-winfolders", "empty").isEmpty());
  CHECK(registryString(HKEY_CURRENT_USER, "Software\\MO2R-winfolders", "expand").isEmpty());
  CHECK(registryString(HKEY_CURRENT_USER, "Software\\MO2R-winfolders", "absent").isEmpty());
  CHECK(registryString(HKEY_CURRENT_USER, "Software\\MO2R-nowhere", "text").isEmpty());

  // Local AppData: Windows' answer, else the registry's own, expanded
  const QString shell = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
  qputenv("MO2R_TEST_PROFILE", QDir::toNativeSeparators(root + "/profile").toUtf8());
  registry.user(shell, "Local AppData", "%MO2R_TEST_PROFILE%\\AppData\\Local");
  CHECK_EQ(localAppData(), Folders::localAppData);
  const QString real = Folders::localAppData;
  Folders::localAppData.clear();
  CHECK_EQ(QDir::fromNativeSeparators(localAppData()), root + "/profile/AppData/Local");
  Folders::localAppData = real;

  // My Games: where the folder is, in Documents, the default Documents or the registry's
  const QString documents = Folders::documents, defaults = Folders::defaultDocuments;
  CHECK_EQ(myGamesFolder("Fallout3"), documents + "/My Games/Fallout3");  // not made yet
  QDir().mkpath(defaults + "/My Games/Fallout3");
  CHECK_EQ(myGamesFolder("Fallout3"), defaults + "/My Games/Fallout3");
  QDir().mkpath(documents + "/My Games/Fallout3");
  CHECK_EQ(myGamesFolder("Fallout3"), documents + "/My Games/Fallout3");
  registry.user(shell, "Personal", QDir::toNativeSeparators(root + "/personal"));
  QDir().mkpath(root + "/personal/My Games/Morrowind");
  CHECK_EQ(QDir::fromNativeSeparators(myGamesFolder("Morrowind")), root + "/personal/My Games/Morrowind");
  Folders::documents.clear();
  CHECK(myGamesFolder("Nothing").isEmpty());
  Folders::documents = documents;
}

// ---- Epic's manifests and Steam's libraries

void testStoreFiles(const QString& root, FakeRegistry& registry)
{
  Folders::under(root + "/user");
  const QString epic = root + "/epic";
  registry.machine("Software\\Epic Games\\EpicGamesLauncher", "AppDataPath",
                   QDir::toNativeSeparators(epic + "/"));
  CHECK(findEpicInstall({"wanted"}).isEmpty());  // no manifests folder
  write(epic + "/Manifests/a.item", "[1, 2]");
  write(epic + "/Manifests/b.item", "{\"AppName\":\"other\",\"InstallLocation\":\"X\"}");
  write(epic + "/Manifests/c.item", "not json");
  {
    QFile huge(epic + "/Manifests/d.item");
    CHECK(huge.open(QIODevice::WriteOnly));
    CHECK(huge.resize(17 * 1024 * 1024));  // too big to be a manifest: not read
  }
  CHECK(findEpicInstall({"wanted"}).isEmpty());
  write(epic + "/Manifests/e.item", "{\"AppName\":\"wanted\",\"InstallLocation\":\"Y\"}");
  CHECK_EQ(findEpicInstall({"nobody", "wanted"}), "Y");

  const QString steam = root + "/steam", library = root + "/lib";
  registry.user("Software\\Valve\\Steam", "SteamPath", QDir::toNativeSeparators(steam));
  writeLibraries(steam, library, {"111"});
  CHECK(findSteamInstall("222", "Game").isEmpty());  // no library lists it
  CHECK(findSteamInstall("111", "Game").isEmpty());  // listed, but not there
  QDir().mkpath(library + "/steamapps/common/Game");
  CHECK_EQ(clean(findSteamInstall("111", "Game")), library + "/steamapps/common/Game");
  write(steam + "/config/libraryfolders.vdf", QByteArray(17 * 1024 * 1024, ' '));
  CHECK(findSteamInstall("111", "Game").isEmpty());  // too big to be the list
}

// ---- a program's machine type

QByteArray peFile(qint32 lfanew, quint16 machine, int size)
{
  QByteArray b(std::max<int>(size, lfanew + 6), '\0');
  b[0] = 'M';
  b[1] = 'Z';
  std::memcpy(b.data() + 0x3C, &lfanew, 4);
  if (lfanew >= 0 && lfanew + 6 <= b.size()) {
    std::memcpy(b.data() + lfanew, "PE\0\0", 4);
    std::memcpy(b.data() + lfanew + 4, &machine, 2);
  }
  return b;
}

std::uint16_t machineOf(const QByteArray& b, std::int64_t* offset = nullptr)
{
  return peMachine(std::as_bytes(std::span(b.constData(), b.size())), offset);
}

void testPeHeader(const QString& root)
{
  std::int64_t offset = -1;
  CHECK(machineOf(peFile(128, 0x8664, 256), &offset) == 0x8664 && offset == 128);
  CHECK(machineOf(peFile(128, 0x14C, 256)) == 0x14C);
  CHECK(machineOf(QByteArray("MZ")) == 0);                   // cut short
  CHECK(machineOf(QByteArray("ZM") + QByteArray(100, '\0')) == 0);  // not a program
  CHECK(machineOf(peFile(-1, 0x8664, 256)) == 0);            // a negative offset
  CHECK(machineOf(peFile(0x7FFFFF00, 0x8664, 256).left(256)) == 0);  // beyond the file
  QByteArray noSignature = peFile(128, 0x8664, 256);
  noSignature[128] = 'X';
  CHECK(machineOf(noSignature) == 0);
  CHECK(peMachineOfFile(root + "/nothing.exe") == 0);
  write(root + "/near.exe", peFile(128, 0x8664, 256));
  CHECK(peMachineOfFile(root + "/near.exe") == 0x8664);
  // a DOS stub longer than the part read first: the headers are read from where they are
  write(root + "/far.exe", peFile(9000, 0x14C, 9100));
  CHECK(peMachineOfFile(root + "/far.exe") == 0x14C);
  write(root + "/cut.exe", peFile(9000, 0x14C, 9100).left(9003));
  CHECK(peMachineOfFile(root + "/cut.exe") == 0);
}
