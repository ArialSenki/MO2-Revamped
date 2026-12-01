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

void testFixes(const QString& root)
{
  std::printf("-- testCopyHeld\n");
  std::fflush(stdout);
  testCopyHeld(root + "/testCopyHeld");
  std::printf("-- testMorrowindIniUnreadable\n");
  std::fflush(stdout);
  testMorrowindIniUnreadable(root + "/testMorrowindIniUnreadable");
}
