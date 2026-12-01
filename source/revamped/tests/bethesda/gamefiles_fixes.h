// MO2 Revamped: the Bethesda game plugins' failures found by their tests (not
// shipped), included by gamefiles_test.cpp after gamefiles_games.h.

// a settings file of the game's that is there and can't be copied just then (another
// program holds it) leaves the profile without a copy, so it is tried again: an empty
// file in its place was kept for good, and the game started with empty settings
void testCopyHeld(const QString& root)
{
  Setup<Fallout3Game> s(root);
  const QString copy = s.organizer.prof.path + "/falloutprefs.ini";
  write(s.myGames + "/falloutprefs.ini", "user");
  write(s.myGames + "/fallout.ini", "main");
  {
    Held held(s.myGames + "/falloutprefs.ini");
    s.game.initializeProfile(QDir(s.organizer.prof.path), IPluginGame::CONFIGURATION);
    CHECK(!QFile::exists(copy));
    CHECK(read(s.organizer.prof.path + "/fallout.ini") == "main");
  }
  {
    // it opens, and reading it fails
    faultseam::LockedBytes locked(
        QDir::toNativeSeparators(s.myGames + "/falloutprefs.ini").toStdWString());
    CHECK(locked.locked());
    s.game.initializeProfile(QDir(s.organizer.prof.path), IPluginGame::CONFIGURATION);
    CHECK(!QFile::exists(copy));
  }
  s.game.initializeProfile(QDir(s.organizer.prof.path), IPluginGame::CONFIGURATION);
  CHECK(read(copy) == "user");
}

// a Morrowind.ini that is there and can't be read doesn't say every plugin is off, and
// nothing is saved over it
void testMorrowindIniUnreadable(const QString& root)
{
  const QByteArray order     = Header + "morrowind.esm\r\nC.esp\r\nA.esp\r\nB.esp\r\n";
  const QByteArray gameFiles = "[Game Files]\r\nGameFile0=Morrowind.esm\r\nGameFile1=A.esp\r\n";
  for (int kind = 0; kind < 3; ++kind) {
    Morrowind m(root + QString::number(kind));
    write(m.ini, gameFiles);
    write(m.loadOrder, order);
    const auto read_ = [&m] {
      m.lists->readPluginLists(&m.list());
    };
    if (kind == 0) {
      Held held(m.ini);
      read_();
    } else if (kind == 1) {
      faultseam::FailReads fail(L"Qt6Core.dll", L"Morrowind.ini");
      read_();
      CHECK(fail.failed() > 0);
    } else {
      // Windows' own INI reader never came back from a file locked like this
      faultseam::LockedBytes locked(QDir::toNativeSeparators(m.ini).toStdWString());
      CHECK(locked.locked());
      faultseam::HangGuard guard("reading a locked Morrowind.ini");
      read_();
    }
    CHECK_EQ(m.list().order.join('|'), "morrowind.esm|C.esp|A.esp|B.esp");
    takeBoxes();
    m.lists->writePluginLists(&m.list());
    m.lists->writePluginLists(&m.list());
    const QStringList boxes = takeBoxes();
    CHECK(boxes.size() == 1);  // said once
    CHECK(boxes.value(0).contains("Morrowind.ini"));
    CHECK(read(m.ini) == gameFiles);
    CHECK(read(m.loadOrder) == order);

    // read again once it can be: the INI's, and saved as usual
    m.lists->readPluginLists(&m.list());
    CHECK(m.list().active("A.esp"));
    // held while MO2 only asks for the order: the states stay
    QFile::remove(m.loadOrder);
    {
      Held held(m.ini);
      m.lists->getLoadOrder();
      CHECK(m.list().active("A.esp"));
    }
    m.list().setState("B.esp", IPluginList::STATE_ACTIVE);
    takeBoxes();
    m.lists->writePluginLists(&m.list());
    CHECK(takeBoxes().isEmpty());
    CHECK(read(m.ini).contains("B.esp") && QFile::exists(m.loadOrder));
  }
}

// a read-only Morrowind.ini (as Wabbajack lists leave them), once the user lets MO2
// write it: the lists written replace the old ones, none of whose entries stay behind
void testMorrowindReadOnly(const QString& root)
{
  Morrowind m(root);
  const auto readOnly = [](const QString& path) {
    CHECK(::SetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                               FILE_ATTRIBUTE_READONLY));
  };
  write(m.ini, "[General]\r\nkept=1\r\n[Game Files]\r\nGameFile0=Morrowind.esm\r\n"
               "GameFile1=A.esp\r\nGameFile2=B.esp\r\nGameFile3=C.esp\r\n");
  m.lists->readPluginLists(&m.list());
  m.list().setState("A.esp", IPluginList::STATE_INACTIVE);
  m.list().setState("B.esp", IPluginList::STATE_INACTIVE);
  readOnly(m.ini);
  takeBoxes();
  m.lists->writePluginLists(&m.list());
  CHECK_EQ(takeBoxes().join('|'), "read-only");
  CHECK_EQ(gameFiles(m.ini), "0:morrowind.esm|1:C.esp");
  CHECK_EQ(value(m.ini, "kept", "General"), "1");

  const auto archives = m.s.feature<DataArchives>();
  const QString ini   = m.s.organizer.prof.path + "/archives/morrowind.ini";
  m.s.organizer.prof.path += "/archives";
  write(ini, "[Archives]\r\nArchive 0=one.bsa\r\nArchive 1=two.bsa\r\nArchive 2=three.bsa\r\n");
  readOnly(ini);
  takeBoxes();
  archives->removeArchive(&m.s.organizer.prof, "two.bsa");
  CHECK_EQ(takeBoxes().join('|'), "read-only");
  CHECK_EQ(archives->archives(&m.s.organizer.prof).join('|'), "one.bsa|three.bsa");
  CHECK_EQ(value(ini, "Archive 2", "Archives"), "<none>");
}

// a plugin name Morrowind can't read leaves no hole in [Game Files]: the game and MO2
// stop at the first missing number, and the plugins after it were turned off
void testMorrowindBadName(const QString& root)
{
  const UINT page = ::GetACP();
  if (page == CP_UTF8 || page == 936 || page == 932 || page == 950) {
    return;
  }
  Morrowind m(root);
  write(m.ini, "[Game Files]\r\nGameFile0=Morrowind.esm\r\n");
  m.lists->readPluginLists(&m.list());
  const QString bad = QString::fromWCharArray(L"\x4E2D\x6587.esp");
  m.list().add(bad, IPluginList::STATE_ACTIVE);
  m.list().names.move(m.list().names.size() - 1, 1);  // loads first
  m.list().setState("A.esp", IPluginList::STATE_ACTIVE);
  m.list().setState("C.esp", IPluginList::STATE_ACTIVE);
  takeBoxes();
  m.lists->writePluginLists(&m.list());
  const QStringList boxes = takeBoxes();
  CHECK(boxes.size() == 1 && boxes.value(0).contains("rename them"));
  CHECK_EQ(gameFiles(m.ini), "0:morrowind.esm|1:A.esp|2:C.esp");
  m.lists->readPluginLists(&m.list());
  CHECK(m.list().active("A.esp") && m.list().active("C.esp"));
}

// a Creation Club list or an INI with sTestFile lines that can't be read just then
// isn't remembered as empty: it is read again once it can be
void testUnreadNotKept(const QString& root)
{
  const auto check = [](const QString& file, const std::function<QString()>& ask,
                        const QString& expected) {
    {
      Held held(file);
      CHECK_EQ(ask(), "");
    }
    {
      // it opens, and reading it fails
      faultseam::LockedBytes locked(QDir::toNativeSeparators(file).toStdWString());
      CHECK(locked.locked());
      faultseam::HangGuard guard("reading a locked file");
      CHECK_EQ(ask(), "");
    }
    CHECK_EQ(ask(), expected);
  };
  Setup<SkyrimSEGame> se(root + "/se");
  write(se.dir + "/Skyrim.ccc", "ccA.esm\r\n");
  check(
      se.dir + "/Skyrim.ccc",
      [&] {
        return se.game.CCPlugins().join('|');
      },
      "ccA.esm");
  Setup<Fallout4Game> f4(root + "/f4");
  const QString custom = f4.organizer.prof.path + "/Fallout4Custom.ini";
  write(custom, "[General]\r\nsTestFile1=One.esp\r\n");
  check(
      custom,
      [&] {
        return f4.game.testFilePlugins().join('|');
      },
      "One.esp");
  Setup<StarfieldGame> sf(root + "/sf");
  const QString starfield = sf.organizer.prof.path + "/StarfieldCustom.ini";
  write(starfield, "[General]\r\nsTestFile1=One.esm\r\n");
  check(
      starfield,
      [&] {
        return sf.game.testFilePlugins().join('|');
      },
      "One.esm");
}

// Starfield's unmanaged mods: a name with [ ] is a name, and a plugin added by hand
// doesn't take a Creation's name and files because that one's name starts like its own
void testStarfieldModNames(const QString& root)
{
  Setup<StarfieldGame> s(root);
  const QString game = s.dir + "/Data/";
  write(s.appData + "/Starfield/ContentCatalog.txt",
        "{\"TM_1\":{\"Title\":\"Bar Creation\",\"Files\":[\"FooBar.esm\","
        "\"FooBar - Main.ba2\"]}}");
  for (const char* name : {"Foo.esp", "FooBar.esm", "Hand [made].esp", "Hand [made] - Main.ba2"}) {
    write(game + name, "x");
  }
  const auto mods = s.feature<UnmanagedMods>();
  CHECK_EQ(mods->displayName("Foo"), "Foo");
  CHECK_EQ(mods->displayName("foobar"), "Bar Creation");
  CHECK(!mods->secondaryFiles("Foo").contains("FooBar.esm"));
  CHECK(mods->secondaryFiles("FooBar").contains("FooBar.esm"));
  CHECK_EQ(mods->referenceFile("Hand [made]").fileName(), "Hand [made].esp");
  CHECK_EQ(mods->secondaryFiles("Hand [made]").join('|'), game + "Hand [made] - Main.ba2");
  CHECK_EQ(mods->referenceFile("Foo").fileName(), "Foo.esp");
}

// a full drive leaves the profile's Starfield.ccc as it was, not cut short: the game
// reads it through the mapping
void testStarfieldCccFullDrive(const QString& root)
{
  Setup<StarfieldGame> s(root);
  s.organizer.settings[s.game.name() + "/enable_loadorder_fix"] = true;
  const QString ccc = s.organizer.prof.path + "/Starfield.ccc";
  s.organizer.plugins.refreshed();
  const QByteArray whole = read(ccc);
  CHECK(whole.startsWith("Starfield.esm\n"));
  {
    faultseam::FailWrites full(L"Qt6Core.dll", L"Starfield.ccc");
    s.organizer.plugins.refreshed();
    CHECK(full.failed() > 0);
    CHECK(read(ccc) == whole);
  }
  CHECK(QDir(s.organizer.prof.path).entryList(QDir::Files).join('|') == "Starfield.ccc");
  QFile::remove(ccc);
  // nowhere to write it: the call comes back
  QDir().mkpath(ccc);
  s.organizer.plugins.refreshed();
  CHECK(QFileInfo(ccc).isDir());
}

void testFixes(const QString& root)
{
  std::printf("-- testCopyHeld\n");
  std::fflush(stdout);
  testCopyHeld(root + "/testCopyHeld");
  std::printf("-- testMorrowindIniUnreadable\n");
  std::fflush(stdout);
  testMorrowindIniUnreadable(root + "/testMorrowindIniUnreadable");
  std::printf("-- testMorrowindReadOnly\n");
  std::fflush(stdout);
  testMorrowindReadOnly(root + "/testMorrowindReadOnly");
  std::printf("-- testMorrowindBadName\n");
  std::fflush(stdout);
  testMorrowindBadName(root + "/testMorrowindBadName");
  std::printf("-- testUnreadNotKept\n");
  std::fflush(stdout);
  testUnreadNotKept(root + "/testUnreadNotKept");
  std::printf("-- testStarfieldModNames\n");
  std::fflush(stdout);
  testStarfieldModNames(root + "/testStarfieldModNames");
  std::printf("-- testStarfieldCccFullDrive\n");
  std::fflush(stdout);
  testStarfieldCccFullDrive(root + "/testStarfieldCccFullDrive");
}
