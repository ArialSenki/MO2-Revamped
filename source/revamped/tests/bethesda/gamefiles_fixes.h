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

void testFixes(const QString& root)
{
  std::printf("-- testCopyHeld\n");
  std::fflush(stdout);
  testCopyHeld(root + "/testCopyHeld");
}
