// MO2 Revamped: more of createinstance_test.cpp (not shipped), which includes this file: Steam's
// libraries and the Microsoft Store folders, the games' icons and names, pages asked with
// nothing chosen, and what a creation does when files, folders, permissions or the shortcut
// get in the way.

// HKEY_CURRENT_USER of this process as a hive of its own while this lives: Steam is looked
// up there, so the user's registry is neither read nor written
class PrivateRegistry
{
public:
  explicit PrivateRegistry(const QString& file)
  {
    const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
    if (::RegLoadAppKeyW(path.c_str(), &m_hive, KEY_ALL_ACCESS, 0, 0) == ERROR_SUCCESS) {
      m_active = ::RegOverridePredefKey(HKEY_CURRENT_USER, m_hive) == ERROR_SUCCESS;
    }
  }
  ~PrivateRegistry()
  {
    if (m_active) {
      ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    }
    if (m_hive != nullptr) {
      ::RegCloseKey(m_hive);
    }
  }
  bool active() const { return m_active; }
  void set(const wchar_t* key, const wchar_t* name, const QString& value)
  {
    const std::wstring text = value.toStdWString();
    ::RegSetKeyValueW(m_hive, key, name, REG_SZ, text.c_str(),
                      static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
  }

private:
  HKEY m_hive   = nullptr;
  bool m_active = false;
};

struct SteamRing : Game
{
  SteamRing() : Game("Elden Ring") {}
  QString steamAPPId() const override { return "1245620"; }
};

QString escaped(const QString& path)
{
  return QString(native(path)).replace("\\", "\\\\");
}

void steamInstallations()
{
  resetDisk();
  const QString steam = g_games + "/steam";
  const QString lib   = g_games + "/lib two";
  QFile::remove(g_root + "/hive.dat");
  PrivateRegistry registry(g_root + "/hive.dat");
  CHECK(registry.active());
  if (!registry.active()) {
    return;
  }
  // no SteamPath: Steam's folder is the one of its program
  registry.set(L"Software\\Valve\\Steam", L"SteamExe", native(steam + "/steam.exe"));
  const QString list = steam + "/steamapps/libraryfolders.vdf";
  kit::write(list, QString("\"libraryfolders\"\n{\n  \"0\"\n  {\n    \"path\"  \"\"\n  }\n"
                           "  \"1\"\n  {\n    \"path\"  \"%1\"\n  }\n"
                           "  \"2\"  \"%2\"\n}\n")
                       .arg(escaped(lib), escaped(g_games + "/lib three"))
                       .toUtf8());
  kit::write(lib + "/steamapps/appmanifest_1245620.acf",
             "\"AppState\"\n{\n  \"installdir\"  \"ER Custom\"\n}\n");
  SteamRing ring;
  ring.m_dir = lib + "/steamapps/common/ER Custom";
  kit::write(ring.m_dir + "/eldenring.exe");
  const QString byName = steam + "/steamapps/common/Elden Ring";
  kit::write(byName + "/eldenring.exe");
  // an older list names its folders by number
  const QString third = g_games + "/lib three/steamapps/common/Elden Ring";
  kit::write(third + "/eldenring.exe");

  Answers answers;
  {
    Wizard w({&ring});
    w.toGame();
    // the folder the plugin found is in a Steam library, and says so
    CHECK(w.gameButton("Elden Ring")->description().startsWith(
        QString::fromUtf8("Steam library · ") + native(ring.m_dir)));
    // several: asked which; cancelled, nothing is chosen
    answers.items = {-1};
    w.gameButton("Elden Ring")->click();
    CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty() && !w.nextEnabled());
    CHECK(answers.offered.size() == 3);
    CHECK(answers.offered.join('\n').contains(byName) &&
          answers.offered.join('\n').contains(third) &&
          answers.offered.join('\n').contains(ring.m_dir));
    const int named = static_cast<int>(answers.offered.indexOf(
        QString::fromUtf8("Steam library — ") + byName));
    CHECK(named >= 0);
    answers.items = {named};
    w.gameButton("Elden Ring")->click();
    CHECK(w.on<cid::NamePage>());
    CHECK(w.dlg->rawCreationInfo().gameLocation == native(byName));
  }
  // without the list of libraries, Steam's own folder and the plugin's
  QFile::remove(list);
  {
    Wizard w({&ring});
    w.toGame();
    CHECK(w.gameButton("Elden Ring")->description().startsWith("MO2 detected"));
    answers.items = {-1};
    w.gameButton("Elden Ring")->click();
    CHECK(answers.offered.size() == 2);
  }
  // one of the choices is a Microsoft Store folder: asked about it, and kept or not
  ring.m_dir = g_games + "/WindowsApps/Ring";
  kit::write(ring.m_dir + "/eldenring.exe");
  {
    Wizard w({&ring});
    w.toGame();
    answers.titles.clear();
    answers.items   = {0};
    answers.buttons = {"Cancel"};
    w.gameButton("Elden Ring")->click();
    CHECK(answers.titles == QStringList{"Microsoft Store game"});
    CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());
    answers.items   = {0};
    answers.buttons = {"Use this folder"};
    w.gameButton("Elden Ring")->click();
    CHECK(w.on<cid::NamePage>() &&
          w.dlg->rawCreationInfo().gameLocation == native(ring.m_dir));
  }
}

void storeFolders()
{
  resetDisk();
  Game store("Store Game");
  store.m_dir = g_games + "/WindowsApps/Store Game";
  kit::write(store.m_dir + "/storegame.exe");
  Game beta("Beta Game", false);
  const QString empty = g_games + "/WindowsApps/empty";
  QDir().mkpath(empty);
  Answers answers;
  {
    // the plugin's own folder is one: asked each time it is chosen
    Wizard w({&store});
    w.toGame();
    answers.buttons = {"Cancel"};
    w.gameButton("Store Game")->click();
    CHECK(answers.titles == QStringList{"Microsoft Store game"});
    CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());
    answers.buttons = {"Use this folder"};
    w.gameButton("Store Game")->click();
    CHECK(w.on<cid::NamePage>());
  }
  {
    // a store folder without the game's program, browsed to for a game that wasn't
    // found: used when the user says so
    Wizard w({&beta});
    w.toGame();
    w.ui->showAllGames->setChecked(true);
    answers.titles.clear();
    answers.folders = {empty};
    answers.buttons = {"Use this folder", "Use this folder"};
    w.gameButton("Beta Game")->click();
    CHECK(answers.titles.size() == 2);
    CHECK(w.on<cid::NamePage>() &&
          w.dlg->rawCreationInfo().gameLocation == native(empty));
  }
}

struct Flaky : Game
{
  mutable int refusals = 0;
  Flaky() : Game("Flaky Game", false) {}
  bool looksValid(const QDir& dir) const override
  {
    if (refusals > 0) {
      --refusals;
      return false;
    }
    return Game::looksValid(dir);
  }
};

void oddFolders()
{
  resetDisk();
  QFile::remove(g_root + "/hive.dat");
  PrivateRegistry registry(g_root + "/hive.dat");
  CHECK(registry.active());
  Answers answers;
  Game alpha("Alpha Game");
  {
    // an isolated copy looks at no other game's plugin
    SteamRing ring;
    ring.m_installed = false;
    Wizard w({&alpha, &ring});
    w.toGame(Dialog::Isolated);
    answers.folders = {alpha.m_dir};
    answers.buttons = {"Cancel"};
    w.gameButton("Elden Ring")->click();
    CHECK(answers.titles == QStringList{"Unrecognized game"});
    CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());
  }
  {
    // a plugin that accepts the folder the second time it looks
    Flaky flaky;
    Wizard w({&flaky});
    w.toGame();
    w.ui->showAllGames->setChecked(true);
    answers.titles.clear();
    answers.folders = {flaky.m_dir};
    flaky.refusals  = 1;
    w.gameButton("Flaky Game")->click();
    CHECK(answers.titles.isEmpty() && w.on<cid::NamePage>());
  }
  {
    // a plugin with no name at all is left out of the list, also as the other game a
    // folder has
    Game nameless("");
    nameless.m_display.clear();
    nameless.m_short.clear();
    nameless.m_dir = g_games + "/nameless";
    kit::write(nameless.m_dir + "/.exe");
    Game beta("Beta Game", false);
    kit::logLines().clear();
    Wizard w({&beta, &nameless});
    w.toGame();
    w.ui->showAllGames->setChecked(true);
    CHECK(w.shownGames() == QStringList{"Beta Game"});
    CHECK(kit::logHas("skipped a game plugin with no display name"));
    answers.titles.clear();
    answers.folders = {nameless.m_dir};
    answers.buttons = {"Manage"};
    w.gameButton("Beta Game")->click();
    CHECK(answers.titles == QStringList{"Incorrect game"});
    CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());
  }
  {
    // a game that wasn't found gets its button when its folder is browsed to
    Game beta("Beta Game", false);
    Wizard w({&alpha, &beta});
    w.toGame();
    CHECK(w.shownGames() == QStringList{"Alpha Game"});
    answers.folders = {beta.m_dir};
    w.ui->browseGameFolderButton->click();
    CHECK(w.on<cid::NamePage>());
    w.dlg->back();
    CHECK(w.checkedGame() == "Beta Game");
  }
}

struct IconGame : Game
{
  IconGame() : Game("Icon Game") {}
  QIcon gameIcon() const override
  {
    QPixmap pixmap(256, 256);
    pixmap.fill(Qt::red);
    return QIcon(pixmap);
  }
};

struct ShortOnly : Game
{
  ShortOnly() : Game("")
  {
    m_display.clear();
    m_short = "shortonly";
    m_dir   = g_games + "/shortonly";
    kit::write(m_dir + "/shortonly.exe");
  }
};

void iconsAndNames()
{
  resetDisk();
  IconGame icon;
  Game plain("Plain Name");
  plain.m_display.clear();
  ShortOnly shortOnly;
  const QByteArray programFiles = qgetenv("ProgramFiles");
  qputenv("ProgramFiles", QDir::toNativeSeparators(g_games).toLocal8Bit());
  Wizard w({&icon, &plain, &shortOnly});
  w.toGame();
  // the plugin's other names stand in for a display name it doesn't give
  CHECK(w.gameButton("Plain Name") && w.gameButton("shortonly"));
  // the game's icon, round, centred beside the text
  QCommandLinkButton* b = w.gameButton("Icon Game");
  CHECK(b && b->iconSize().width() == 45 && b->iconSize().height() >= 28);
  const QImage drawn = b->icon().pixmap(b->iconSize()).toImage();
  bool red = false;
  for (int y = 0; y < drawn.height(); ++y) {
    for (int x = 0; x < drawn.width(); ++x) {
      red |= drawn.pixelColor(x, y) == QColor(Qt::red);
    }
  }
  CHECK(red);
  // a resize that arrives while the icon is being centred is left to that call
  const QSize before = b->iconSize();
  b->setProperty("wizardChoiceCentring", true);
  b->resize(120, b->height());
  QCoreApplication::processEvents();
  CHECK(b->iconSize() == before);
  b->setProperty("wizardChoiceCentring", false);
  // chosen, a game in Program Files is named in the warning
  w.gameButton("Plain Name")->click();
  w.dlg->back();
  CHECK(w.ui->gameProtectedWarning->text().startsWith("Plain Name is in Program Files"));
  qputenv("ProgramFiles", programFiles);
}

struct Nightreign : Game
{
  Nightreign() : Game("ELDEN RING NIGHTREIGN")
  {
    m_short = "nightreign";
    kit::write(m_dir + "/nightreign.exe");
  }
};

void pagesAsked()
{
  resetDisk();
  QFile::remove(g_root + "/hive.dat");
  PrivateRegistry registry(g_root + "/hive.dat");
  CHECK(registry.active());
  {
    Game variants("Alpha Game");
    variants.m_variants = {"Steam", "GOG"};
    Wizard w({&variants});
    // pages asked about with nothing chosen change nothing
    CHECK(!w.dlg->getPage<cid::TypePage>()->action(Dialog::Actions::Find));
    w.dlg->getPage<cid::NamePage>()->activated();
    CHECK(w.ui->instanceName->text().isEmpty());
    w.toGame();
    CHECK(!w.dlg->getPage<cid::GamePage>()->action(static_cast<Dialog::Actions>(0)));
    w.gameButton("Alpha Game")->click();
    CHECK(w.on<cid::VariantsPage>() && !w.ui->editions->buttons().isEmpty());
    w.dlg->back();
    w.dlg->back();
    // an isolated copy offers no such game: none chosen, no editions
    w.toGame(Dialog::Isolated);
    CHECK(w.checkedGame().isEmpty());
    w.dlg->getPage<cid::VariantsPage>()->activated();
    CHECK(w.ui->editions->buttons().isEmpty());
    // and a page the wizard doesn't have
    CHECK(w.dlg->getPage<QObject>() == nullptr);
    CHECK(cid::toLocalizedString(Dialog::NoType) == "Instance type: ?");
  }
  {
    Nightreign night;
    Wizard w({&night});
    w.toGame();
    w.gameButton("ELDEN RING NIGHTREIGN")->click();
    CHECK(w.on<cid::NamePage>() &&
          w.ui->instanceNameLabel->text().contains("Nightreign"));
    // a name that starts with a dot is a folder name like any other
    w.type(w.ui->instanceName, ".hidden");
    CHECK(w.nextEnabled() && w.ui->instanceNameInvalid->isHidden());
  }
  {
    // a folder of its own other than the instance's shows in the review
    Game alpha("Alpha Game");
    Wizard w({&alpha});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    w.type(w.ui->instanceName, "Elsewhere");
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::PathsPage>());
    w.type(w.ui->location, native(g_root + "/own base"));
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::ConfirmationPage>());
    CHECK(w.reviewValue("Base directory") == native(g_root + "/own base"));
  }
  {
    // the single portable setup warns about another folder that is there already
    kit::write(g_app + "/eldenring-only.portable", "x");
    SteamRing ring;
    Wizard w({&ring});
    w.dlg->next();
    w.gameButton("Elden Ring")->click();
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::PathsPage>() && w.ui->locationExists->isHidden());
    QDir().mkpath(g_root + "/there already");
    w.type(w.ui->location, native(g_root + "/there already"));
    CHECK(!w.ui->locationExists->isHidden());
    QFile::remove(g_app + "/eldenring-only.portable");
  }
}

void keys()
{
  resetDisk();
  Game alpha("Alpha Game");
  Wizard w({&alpha}, false);
  const auto press = [&](const QKeySequence& sequence) {
    for (auto* shortcut : w.dlg->findChildren<QShortcut*>()) {
      if (shortcut->key() == sequence) {
        emit shortcut->activated();
      }
    }
  };
  // back from the first page stays there
  w.dlg->back();
  CHECK(w.on<cid::IntroPage>());
  press(QKeySequence(Qt::CTRL | Qt::Key_Return));
  CHECK(w.on<cid::TypePage>());
  // a page of someone else's in the stack takes no actions
  w.ui->pages->addWidget(new QWidget);
  w.ui->pages->setCurrentIndex(w.ui->pages->count() - 1);
  press(QKeySequence(QKeySequence::Find));
  CHECK(w.page() == w.ui->pages->count() - 1);
  // where Windows keeps the access keys' underlines until Alt is pressed, a choice
  // draws none
  struct NoUnderline : QProxyStyle
  {
    int asked = 0;
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* data) const override
    {
      if (hint == SH_UnderlineShortcut) {
        ++const_cast<NoUnderline*>(this)->asked;
        return 0;
      }
      return QProxyStyle::styleHint(hint, option, widget, data);
    }
  } style;
  w.ui->createGlobal->setStyle(&style);
  w.ui->createGlobal->grab();
  CHECK(style.asked > 0);
  w.ui->createGlobal->setStyle(nullptr);
  // the folders' stack is as tall as the page it shows, not as its tallest one
  auto* stack = w.dlg->findChild<QStackedWidget*>("pathPages");
  CHECK(stack && stack->heightForWidth(500) == stack->currentWidget()->heightForWidth(500));
}

// whether the wizard's connection to Nexus goes with the wizard
void nexusPageGoes()
{
  resetDisk();
  Game alpha("Alpha Game");
  const int made = NexusConnectionUI::made, gone = NexusConnectionUI::destroyed;
  {
    Wizard w({&alpha});
  }
  CHECK(NexusConnectionUI::made == made + 1);
  CHECK(NexusConnectionUI::destroyed == gone + 1);
}

// this user may not do `rights` to the folders under `dir` (or to it, without inherit)
void deny(const QString& dir, DWORD rights, DWORD inheritance)
{
  PSID everyone = nullptr;
  ::ConvertStringSidToSidW(L"S-1-1-0", &everyone);
  EXPLICIT_ACCESSW entry     = {};
  entry.grfAccessPermissions = rights;
  entry.grfAccessMode        = DENY_ACCESS;
  entry.grfInheritance       = inheritance;
  entry.Trustee.TrusteeForm  = TRUSTEE_IS_SID;
  entry.Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
  entry.Trustee.ptstrName    = reinterpret_cast<LPWSTR>(everyone);
  std::wstring path          = native(dir).toStdWString();
  PACL old = nullptr, acl = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  ::GetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                          nullptr, &old, nullptr, &descriptor);
  ::SetEntriesInAclW(1, &entry, old, &acl);
  CHECK(::SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                nullptr, nullptr, acl, nullptr) == ERROR_SUCCESS);
  ::LocalFree(acl);
  ::LocalFree(descriptor);
  ::LocalFree(everyone);
}

// the folder's permissions as its parent gives them again
void allow(const QString& dir)
{
  std::wstring path = native(dir).toStdWString();
  ACL empty;
  ::InitializeAcl(&empty, sizeof(empty), ACL_REVISION);
  ::SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT,
                          DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                          nullptr, nullptr, &empty, nullptr);
}

void copyTroubles()
{
  resetDisk();
  instance("Old", "Alpha Game");
  QFile::remove(g_root + "/hive.dat");
  PrivateRegistry registry(g_root + "/hive.dat");
  CHECK(registry.active());
  SteamRing ring;
  const QString app  = QCoreApplication::applicationDirPath();
  const QString root = InstanceManager::singleton().isolatedInstancesRootPath();
  kit::write(app + "/copytest/keep.dll");
  kit::write(app + "/copytest/inner/file.txt");
  Answers answers;
  const auto create = [&](const QString& name) {
    auto w = std::make_unique<Wizard>(std::initializer_list<Game*>{&ring});
    isolatedReview(*w, name);
    CHECK(w->on<cid::ConfirmationPage>());
    answers.buttons = {"OK"};
    g_canExit       = true;
    w->ui->next->click();
    return w;
  };
  {
    // a shortcut in the program's folder isn't followed or copied, and the copy's
    // window can't be closed while it works
    CHECK(QFile::link(app + "/copytest/keep.dll", app + "/copytest/shortcut.lnk"));
    struct Closer : QObject
    {
      int tried = 0;
      bool stayed = true;
      bool eventFilter(QObject* watched, QEvent* event) override
      {
        auto* progress = qobject_cast<QProgressDialog*>(watched);
        if (progress && event->type() == QEvent::Show && tried == 0) {
          ++tried;
          QCloseEvent close;
          QCoreApplication::sendEvent(progress, &close);
          stayed = !close.isAccepted();
          QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
          QCoreApplication::sendEvent(progress, &escape);
          stayed = stayed && progress->isVisible();
        }
        return false;
      }
    } closer;
    qApp->installEventFilter(&closer);
    auto w = create("With shortcut");
    qApp->removeEventFilter(&closer);
    CHECK(closer.tried == 1 && closer.stayed);
    CHECK(QFile::exists(root + "/With shortcut/copytest/keep.dll"));
    CHECK(!QFileInfo::exists(root + "/With shortcut/copytest/shortcut.lnk"));
    QFile::remove(app + "/copytest/shortcut.lnk");
  }
  {
    // a folder of the program's that can't be listed isn't copied as an empty one
    deny(app + "/copytest/inner", FILE_LIST_DIRECTORY, NO_INHERITANCE);
    auto w = create("Unlisted");
    allow(app + "/copytest/inner");
    CHECK(w->dlg->isVisible() && !QDir(root + "/Unlisted").exists());
    const QString log = w->ui->creationLog->toPlainText();
    CHECK(log.contains("Could not copy") && log.contains("copytest/inner") &&
          log.contains("The isolated copy could not be completed."));
  }
  {
    // folders that can't be made in the copy
    QDir().mkpath(root);
    deny(root, FILE_ADD_SUBDIRECTORY,
         CONTAINER_INHERIT_ACE | INHERIT_ONLY_ACE | NO_PROPAGATE_INHERIT_ACE);
    auto w = create("No folders");
    allow(root);
    CHECK(w->dlg->isVisible() &&
          w->ui->creationLog->toPlainText().contains(
              "The isolated copy could not be completed."));
    QDir(root + "/No folders").removeRecursively();
  }
  {
    // a folder where a marker file of the copy goes
    kit::write(app + "/eldenring-only.portable/in the way.txt");
    auto w = create("No marker");
    CHECK(w->dlg->isVisible() &&
          w->ui->creationLog->toPlainText().contains(
              "Could not initialize the isolated MO2 copy."));
    CHECK(!QDir(root + "/No marker").exists());
    QDir(app + "/eldenring-only.portable").removeRecursively();
  }
  QDir(app + "/copytest").removeRecursively();
}

void writingTroubles()
{
  resetDisk();
  Game alpha("Alpha Game");
  {
    // a desktop that can't take the shortcut: said, the instance is made all the same
    kit::write(g_root + "/shortcuts/blocked", "x");
    env::setShortcutFolders(
        [] {
          return g_root + "/shortcuts/blocked/desktop";
        },
        [] {
          return g_root + "/shortcuts/start";
        });
    Wizard w({&alpha});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    w.type(w.ui->instanceName, "No shortcut");
    w.dlg->next();
    CHECK(w.on<cid::ProfilePage>());
    w.dlg->back();
    w.ui->desktopShortcut->setChecked(true);
    for (int i = 0; i < 6 && !w.on<cid::ConfirmationPage>(); ++i) {
      w.dlg->next(false);
    }
    Answers answers;
    answers.buttons = {"OK"};
    w.ui->next->click();
    CHECK(answers.texts.join('\n').contains("The desktop shortcut could not be added."));
    CHECK(w.dlg->result() == QDialog::Accepted &&
          QDir(globalRoot() + "/No shortcut").exists());
    env::setShortcutFolders(
        [] {
          return g_root + "/shortcuts/desktop";
        },
        [] {
          return g_root + "/shortcuts/start";
        });
  }
  {
    // settings that can't be written: said, and nothing stays
    auto ci    = Dialog::globalCreationInfo("No ini", &alpha, native(alpha.m_dir), "", {});
    ci.iniPath = native(g_root + "/a folder");
    QDir().mkpath(g_root + "/a folder");
    QStringList log;
    CHECK(!Dialog::createInstance(ci, [&](QString s) {
      log << s;
    }));
    CHECK(!QDir(ci.dataPath).exists());
    CHECK(log.join('\n').contains(
        QString::fromStdWString(formatSystemMessage(ERROR_ACCESS_DENIED))));
  }
  {
    // removing what was made fails and so does saying it: the program goes on
    auto ci = Dialog::globalCreationInfo("Throws", &alpha, native(alpha.m_dir), "", {});
    static int deletes;
    deletes = 0;
    shellseam::setFileOperation([](SHFILEOPSTRUCTW*) -> int {
      ++deletes;
      return ERROR_SHARING_VIOLATION;
    });
    int said    = 0;
    bool thrown = false;
    try {
      Dialog::createInstance(ci, [&](QString) {
        if (++said > 1) {
          throw std::runtime_error("the log is gone");
        }
      });
    } catch (const std::runtime_error&) {
      thrown = true;
    }
    shellseam::setFileOperation(nullptr);
    CHECK(thrown && deletes == 1 && said == 3);
    QDir(ci.dataPath).removeRecursively();
  }
  {
    // a folder written as a device path (\\.\C:\...) is split after its first two
    // parts, as a network share is, and found
    auto ci = Dialog::globalCreationInfo("Device", &alpha, native(alpha.m_dir), "", {});
    QDir().mkpath(g_root + "/prefixed/mods");
    ci.paths.mods = "\\\\.\\" + native(g_root + "/prefixed/mods");
    QStringList log;
    CHECK(Dialog::createInstance(ci, [&](QString s) {
      log << s;
    }));
    CHECK(!log.join('\n').contains("prefixed"));
  }
}
