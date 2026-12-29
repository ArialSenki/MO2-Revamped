#include "createinstancedialog.h"
#include "testerevents.h"
#include "fluenticons.h"
#include "createinstancedialogpages.h"
#include "eldenringsavesettings.h"
#include "instancemanager.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "createinstancedialogui.h"
#include "envshortcut.h"
#include "../../revamped/wine/qtstartup.h"
#include "fluentmotion.h"
#include "fluentswitch.h"
#include "gameiconutils.h"
#include <iplugingame.h>
#include <utility.h>

#include <QLayout>
#include <QBoxLayout>
#include <QComboBox>
#include <QEvent>
#include <QEventLoop>
#include <QKeyEvent>
#include <QGuiApplication>
#include <QProgressBar>
#include <QProgressDialog>
#include <QScreen>
#include <QThread>
#include <QVariantAnimation>
#include <QCheckBox>
#include <QPushButton>
#include <QShortcut>
#include <QTextEdit>
#include <QCommandLinkButton>
#include <QAbstractScrollArea>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QSet>
#include <QSize>
#include <QSizePolicy>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTextOption>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <QWindow>


using namespace MOBase;

class Failed
{};

namespace {

// whether Windows lists the folder
bool canList(const QString& folder)
{
  QString path = QDir::toNativeSeparators(folder + QStringLiteral("/*"));
  // past MAX_PATH only with the long path prefix
  path = path.startsWith(QStringLiteral("\\\\"))
             ? QStringLiteral("\\\\?\\UNC\\") + path.mid(2)
             : QStringLiteral("\\\\?\\") + path;
  WIN32_FIND_DATAW data;
  const HANDLE search = ::FindFirstFileW(path.toStdWString().c_str(), &data);
  if (search == INVALID_HANDLE_VALUE) {
    // the root of a drive with nothing on it has no entry at all
    return ::GetLastError() == ERROR_FILE_NOT_FOUND;
  }
  ::FindClose(search);
  return true;
}

bool copyIsolatedApplication(const QString& sourcePath,
                             const QString& destinationPath,
                             const std::function<void(QString)>& log,
                             const std::function<void(int, int)>& progress)
{
  // user data and leftovers, as the release builder leaves them out
  // (source/revamped/installer/Build-Release.ps1): these folders at any depth
  const QSet<QString> excludedDirectories = {
      QStringLiteral("__pycache__"),       QStringLiteral("_revampedupdatebackups"),
      QStringLiteral("crashdumps"),        QStringLiteral("crashes"),
      QStringLiteral("diagnostics"),       QStringLiteral("downloads"),
      QStringLiteral("globalinstances"),   QStringLiteral("isolatedinstances"),
      QStringLiteral("logs"),              QStringLiteral("mods"),
      QStringLiteral("overwrite"),         QStringLiteral("profiles"),
      QStringLiteral("portableinstances"), QStringLiteral("webcache")};
  // these only at the top
  const QSet<QString> excludedTopDirectories = {
      QStringLiteral(".git"), QStringLiteral("cache"),
      QStringLiteral("elden ring shared saves"),
      QStringLiteral("elden ring global save backups"),
      QStringLiteral("nightreign shared saves"),
      QStringLiteral("nightreign global save backups")};
  const QSet<QString> excludedFiles = {
      QStringLiteral("modorganizer.ini"),        QStringLiteral("portable.txt"),
      QStringLiteral("eldenring-only.portable"), QStringLiteral("unins000.exe"),
      QStringLiteral("unins000.dat"),            QStringLiteral("nxmhandler.ini"),
      QStringLiteral("mo2-revamped.ini"),        QStringLiteral("mo2-revamped.install"),
      QStringLiteral("mo2-revamped-global.ini"), QStringLiteral("eldenringonly.ini"),
      QStringLiteral("categories.dat"),          QStringLiteral("nexuscatmap.dat"),
      QStringLiteral("mo2forkuninstaller.exe")};
  const QSet<QString> excludedSuffixes = {
      QStringLiteral("log"), QStringLiteral("dmp"), QStringLiteral("mdmp"),
      QStringLiteral("tmp"), QStringLiteral("lock"), QStringLiteral("pyc"),
      QStringLiteral("pyo")};

  // folders first, so the progress knows how many files there are
  std::vector<std::pair<QString, QString>> files;

  std::function<bool(const QDir&, const QDir&, bool)> copyDirectory;
  copyDirectory = [&](const QDir& source, const QDir& destination,
                      bool topLevel) {
    // MO2 Revamped: Qt lists a folder it can't read as an empty one, and the copy
    // was reported as made without its files
    if (!canList(source.absolutePath())) {
      log(QObject::tr("Could not copy %1 to the isolated MO2 folder.")
              .arg(source.absolutePath()));
      return false;
    }
    const auto entries = source.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
        QDir::Name | QDir::IgnoreCase);

    for (const QFileInfo& entry : entries) {
      if (entry.isSymLink()) {
        continue;
      }

      const QString key = entry.fileName().toCaseFolded();
      if (entry.isDir() && (excludedDirectories.contains(key) ||
                            (topLevel && excludedTopDirectories.contains(key)))) {
        continue;
      }
      if (entry.isFile() &&
          (excludedFiles.contains(key) ||
           excludedSuffixes.contains(entry.suffix().toCaseFolded()))) {
        continue;
      }

      const QString destinationEntry = destination.filePath(entry.fileName());
      if (entry.isDir()) {
        if (!destination.mkpath(entry.fileName()) ||
            !copyDirectory(QDir(entry.absoluteFilePath()),
                           QDir(destinationEntry), false)) {
          return false;
        }
      } else {
        files.emplace_back(entry.absoluteFilePath(), destinationEntry);
      }
    }

    return true;
  };

  if (!copyDirectory(QDir(sourcePath), QDir(destinationPath), true)) {
    return false;
  }

  const int total = static_cast<int>(files.size());
  for (int i = 0; i < total; ++i) {
    if (!QFile::copy(files[i].first, files[i].second)) {
      log(QObject::tr("Could not copy %1 to the isolated MO2 folder.")
              .arg(files[i].first));
      return false;
    }
    progress(i + 1, total);
  }

  return true;
}

// the copy can't be stopped halfway: its window stays until it ends, and with it
// the block on the wizard behind it
class KeepOpenFilter : public QObject
{
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (event->type() == QEvent::Close) {
      event->ignore();
      return true;
    }
    if (event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      return true;
    }
    return QObject::eventFilter(watched, event);
  }
};

bool createMarkerFile(const QString& directory, const QString& name)
{
  QFile marker(QDir(directory).filePath(name));
  return marker.open(QIODevice::WriteOnly | QIODevice::Truncate);
}

}  // namespace

// create() will create all the directories in `target`; if any path component
// fails to create, it will throw Failed
//
// unless commit() is called, all the created directories will be deleted in
// the destructor
//
class DirectoryCreator
{
public:
  DirectoryCreator(const DirectoryCreator&)            = delete;
  DirectoryCreator& operator=(const DirectoryCreator&) = delete;

  static std::unique_ptr<DirectoryCreator> create(const QDir& target,
                                                  std::function<void(QString)> log)
  {
    return std::unique_ptr<DirectoryCreator>(new DirectoryCreator(target, log));
  }

  ~DirectoryCreator() { rollback(); }

  void commit() { m_created.clear(); }

  void rollback() noexcept
  {
    try {
      // delete each directory starting from the end
      for (auto itor = m_created.rbegin(); itor != m_created.rend(); ++itor) {
        const auto r = shell::DeleteDirectoryRecursive(*itor);
        if (!r) {
          m_logger(r.toString());
        }
      }

      m_created.clear();
    } catch (...) {
      // eat it
    }
  }

private:
  std::function<void(QString)> m_logger;

  DirectoryCreator(const QDir& target, std::function<void(QString)> log) : m_logger(log)
  {
    try {
      // split on separators
      const QString s      = QDir::toNativeSeparators(target.absolutePath());
      const QStringList cs = s.split("\\");

      // root directory: the drive, or a network path's \\server\share (split
      // on "\", it starts "", "", "server", "share", and its root was "")
      int first = 1;
      QDir d(cs[0]);
      if (s.startsWith(QStringLiteral("\\\\")) && cs.size() >= 4) {
        d     = QDir(QStringLiteral("\\\\%1\\%2").arg(cs[2], cs[3]));
        first = 4;
      }

      // for each directory after the root
      for (int i = first; i < cs.size(); ++i) {
        d = d.filePath(cs[i]);

        if (!d.exists()) {
          m_logger(QObject::tr("Creating %1").arg(d.path()));
          const auto r = shell::CreateDirectories(d);

          if (!r) {
            m_logger(r.toString());
            throw Failed();
          }

          m_created.push_back(d);
        }
      }
    } catch (...) {
      rollback();
      throw;
    }  // cov-exclude: nothing runs past the rethrow
  }

private:
  std::vector<QDir> m_created;
};

CreateInstanceDialog::CreateInstanceDialog(const PluginContainer& pc, Settings* s,
                                           QWidget* parent)
    : QDialog(parent), ui(new Ui::CreateInstanceDialog), m_pc(pc), m_settings(s),
      m_switching(false), m_singlePage(false)
{
  using namespace cid;

  ui->setupUi(this);
  // DialogPlacement fits the initial size to the owner's work area and
  // native frame. Leave it resizable when moving to a smaller monitor.
  // Only the page scrolls, so navigation stays in the layout.
  if (mo2r::wine::nativeWine()) {
    // Tiling compositors can assign a different client area via XWayland.
    // Keep the initial size but let the layout follow subsequent resizes.
    setMinimumSize(420, 320);
    setStyleSheet(styleSheet() + mo2r::wine::wizardText(
        palette().color(QPalette::Window).lightness() < 128));
  }
  resize(804, 640);
  // the Elden Ring plugin leaves the size to the wizard
  setProperty("mo2RevampedFitsPages", true);
  m_originalNext = ui->next->text();

  m_pages.push_back(std::make_unique<IntroPage>(*this));
  m_pages.push_back(std::make_unique<TypePage>(*this));
  m_pages.push_back(std::make_unique<GamePage>(*this));
  m_pages.push_back(std::make_unique<VariantsPage>(*this));
  m_pages.push_back(std::make_unique<NamePage>(*this));
  m_pages.push_back(std::make_unique<ProfilePage>(*this));
  m_pages.push_back(std::make_unique<PathsPage>(*this));
  m_pages.push_back(std::make_unique<NexusPage>(*this));
  m_pages.push_back(std::make_unique<ConfirmationPage>(*this));
  m_ready = true;

  ui->pages->setCurrentIndex(0);
  ui->launch->setChecked(true);

  if (!InstanceManager::singleton().hasAnyInstances()) {
    // first run of MO, there are no instances yet, force launch
    ui->launch->setEnabled(false);
  }

  if (m_pages[0]->skip()) {
    next();
  }

  ui->next->setFocus();

  updateNavigation();

  addShortcutAction(QKeySequence::Find, Actions::Find);

  addShortcut(Qt::ALT + Qt::Key_Left, [&] {
    back();
  });
  addShortcut(Qt::ALT + Qt::Key_Right, [&] {
    next(false);
  });
  addShortcut(Qt::CTRL + Qt::Key_Return, [&] {
    next();
  });

  connect(ui->next, &QPushButton::clicked, [&] {
    next();
  });
  connect(ui->back, &QPushButton::clicked, [&] {
    back();
  });
  connect(ui->cancel, &QPushButton::clicked, [&] {
    reject();
  });
}

CreateInstanceDialog::~CreateInstanceDialog() = default;

void CreateInstanceDialog::showEvent(QShowEvent* e)
{
  QDialog::showEvent(e);

  // MO2 Revamped: MOApplication centres it over the window that opened it,
  // at its themed size, before its first frame; centring it again here, a
  // moment later, made it jump
  m_shownOnce = true;
}

Ui::CreateInstanceDialog* CreateInstanceDialog::getUI()
{
  return ui.get();
}

const PluginContainer& CreateInstanceDialog::pluginContainer()
{
  return m_pc;
}

Settings* CreateInstanceDialog::settings()
{
  return m_settings;
}

bool CreateInstanceDialog::isOnLastPage() const
{
  for (int i = ui->pages->currentIndex() + 1; i < ui->pages->count(); ++i) {
    if (!m_pages[i]->skip()) {
      return false;
    }
  }

  return true;
}

void CreateInstanceDialog::next(bool allowFinish)
{
  if (!canNext()) {
    return;
  }

  const auto i    = ui->pages->currentIndex();
  const auto last = isOnLastPage();

  if (last) {
    if (allowFinish) {
      if (m_singlePage) {
        // just close the dialog
        accept();
      } else {
        finish();
      }
    }
  } else {
    changePage(+1);
  }
}

void CreateInstanceDialog::back()
{
  if (!canBack()) {
    return;
  }

  changePage(-1);
}

void CreateInstanceDialog::addShortcut(QKeySequence seq, std::function<void()> f)
{
  auto* sc = new QShortcut(seq, this);

  sc->setAutoRepeat(false);
  sc->setContext(Qt::WidgetWithChildrenShortcut);

  QObject::connect(sc, &QShortcut::activated, f);
}

void CreateInstanceDialog::addShortcutAction(QKeySequence seq, Actions a)
{
  addShortcut(seq, [this, a] {
    doAction(a);
  });
}

void CreateInstanceDialog::doAction(Actions a)
{
  std::size_t i = static_cast<std::size_t>(ui->pages->currentIndex());

  if (i >= m_pages.size()) {
    return;
  }

  m_pages[i]->action(a);
}

void CreateInstanceDialog::setSinglePageImpl(const QString& instanceName)
{
  m_singlePage = true;

  if (m_pages[ui->pages->currentIndex()]->skip()) {
    next();
  }

  // don't show the "create a new instance" title for single pages, this is
  // when the instance already exists but some info is missing
  ui->title->setText(tr("Set up %1").arg(instanceName));
  setWindowTitle(tr("Set up %1").arg(instanceName));
}

void CreateInstanceDialog::changePage(int d)
{
  std::size_t i = static_cast<std::size_t>(ui->pages->currentIndex());

  // goes back or forwards until an unskippable page is reached, or the
  // first/last page

  if (d > 0) {
    // forwards
    do {
      ++i;
    } while (i < m_pages.size() && m_pages[i]->skip());
  } else {
    // backwards
    while (i > 0 && m_pages[--i]->skip()) {
    }
  }

  // past the last page there is none to select
  selectPage(i);
}

// MO2 Revamped: the instance's folders and its ini, for the wizard and for
// CreateInstanceDialog::createInstance(); throws Failed, the folders it made
// are removed unless the caller commits them
static void writeInstanceFiles(const CreateInstanceDialog::CreationInfo& ci,
                               std::vector<std::unique_ptr<DirectoryCreator>>& dirs,
                               const std::function<void(QString)>& log)
{
  // The name was checked on an earlier page. A different instance may
  // have been created there while the user was reviewing the settings.
  const QFileInfo ini(ci.iniPath);
  if (ini.isFile() || ini.isSymLink()) {
    log(QObject::tr("An instance with this name already exists.") +
        QStringLiteral(" ") + QDir::toNativeSeparators(ci.iniPath));
    throw Failed();
  }

  auto createDir = [&](QString path) {
    return DirectoryCreator::create(path, log);
  };

  dirs.push_back(createDir(ci.paths.base));
  dirs.push_back(createDir(PathSettings::resolve(ci.paths.downloads, ci.paths.base)));
  dirs.push_back(createDir(PathSettings::resolve(ci.paths.mods, ci.paths.base)));
  dirs.push_back(createDir(PathSettings::resolve(ci.paths.profiles, ci.paths.base)));
  dirs.push_back(createDir(PathSettings::resolve(ci.paths.overwrite, ci.paths.base)));

  // creating ini
  Settings s(ci.iniPath);
  s.game().setName(ci.game->gameName());
  s.game().setDirectory(ci.gameLocation);

  // Instance settings are independent, but a newly created instance should
  // start with the active MO2 appearance. Use the fork's light theme when
  // there is no loaded instance to inherit from yet.
  const auto* activeSettings = Settings::maybeInstance();
  const auto activeStyle = activeSettings
                               ? activeSettings->interface().styleName()
                               : std::optional<QString>{};
  s.interface().setStyleName(
      activeStyle.value_or(Settings::defaultInterfaceStyleName()));

  if (!ci.gameVariant.isEmpty()) {
    s.game().setEdition(ci.gameVariant);
  }

  if (ci.paths.base != ci.dataPath) {
    s.paths().setBase(ci.paths.base);
  }

  if (ci.paths.downloads != cid::makeDefaultPath(AppConfig::downloadPath())) {
    s.paths().setDownloads(ci.paths.downloads);
  }

  if (ci.paths.mods != cid::makeDefaultPath(AppConfig::modsPath())) {
    s.paths().setMods(ci.paths.mods);
  }

  if (ci.paths.profiles != cid::makeDefaultPath(AppConfig::profilesPath())) {
    s.paths().setProfiles(ci.paths.profiles);
  }

  if (ci.paths.overwrite != cid::makeDefaultPath(AppConfig::overwritePath())) {
    s.paths().setOverwrite(ci.paths.overwrite);
  }

  s.setProfileLocalInis(ci.profileSettings.localInis);
  s.setProfileLocalSaves(ci.profileSettings.localSaves);
  s.setProfileArchiveInvalidation(ci.profileSettings.archiveInvalidation);

  if (EldenRingSaveSettings::supports(ci.game)) {
    s.setEldenRingDefaultSaveMode(ci.profileSettings.eldenRingSaveMode);
  }

  log(CreateInstanceDialog::tr("Writing %1...").arg(ci.iniPath));

  // writing ini
  const auto r = s.sync();

  // Settings::sync() reports a format error, which comes from reading, as no error:
  // what is left is a file that can't be written
  if (r != QSettings::NoError) {
    log(QString::fromStdWString(formatSystemMessage(ERROR_ACCESS_DENIED)));
    throw Failed();
  }
}

bool CreateInstanceDialog::createInstance(const CreationInfo& ci,
                                          const std::function<void(QString)>& log)
{
  // global and portable instances; an isolated copy takes the wizard
  if (ci.type == Isolated) {
    return false;
  }

  try {
    std::vector<std::unique_ptr<DirectoryCreator>> dirs;
    dirs.push_back(DirectoryCreator::create(ci.dataPath, log));
    writeInstanceFiles(ci, dirs, log);
    for (auto& d : dirs) {
      d->commit();
    }
    return true;
  } catch (Failed&) {
    // the folders made are gone
    return false;
  }
}

CreateInstanceDialog::CreationInfo
CreateInstanceDialog::globalCreationInfo(const QString& instanceName,
                                         MOBase::IPluginGame* game,
                                         const QString& gameLocation,
                                         const QString& gameVariant,
                                         const ProfileSettings& profileSettings)
{
  CreationInfo ci;
  ci.type            = Global;
  ci.game            = game;
  ci.gameLocation    = gameLocation;
  ci.gameVariant     = gameVariant;
  ci.instanceName    = instanceName;
  ci.profileSettings = profileSettings;
  ci.dataPath =
      QDir::toNativeSeparators(InstanceManager::singleton().instancePath(instanceName));
  ci.iniPath =
      ci.dataPath + "/" + QString::fromStdWString(AppConfig::iniFileName());

  // the wizard's defaults: everything in the instance's folder
  ci.paths.base      = ci.dataPath;
  ci.paths.ini       = ci.iniPath;
  ci.paths.downloads = QDir::toNativeSeparators(cid::makeDefaultPath(AppConfig::downloadPath()));
  ci.paths.mods      = QDir::toNativeSeparators(cid::makeDefaultPath(AppConfig::modsPath()));
  ci.paths.profiles  = QDir::toNativeSeparators(cid::makeDefaultPath(AppConfig::profilesPath()));
  ci.paths.overwrite = QDir::toNativeSeparators(cid::makeDefaultPath(AppConfig::overwritePath()));
  return ci;
}

void CreateInstanceDialog::finish()
{
  ui->creationLog->clear();
  logCreation(tr("Creating instance..."));

  const auto& m = InstanceManager::singleton();
  const auto ci = creationInfo();

  auto logger = [&](QString s) {
    logCreation(s);
  };

  auto createDir = [&](QString path) {
    return DirectoryCreator::create(path, logger);
  };

  // don't restart if this is the first instance, it'll be selected and opened
  const bool mustRestart = InstanceManager::singleton().hasAnyInstances();

  try {
    std::vector<std::unique_ptr<DirectoryCreator>> dirs;

    // creating all these directories; if any of them fail, this throws and
    // any newly created directory will be deleted in DirectoryCreator's dtor
    if (ci.type == Isolated && QFileInfo::exists(ci.dataPath)) {
      logCreation(tr("The isolated MO2 folder already exists: %1")
                      .arg(ci.dataPath));
      throw Failed();
    }

    dirs.push_back(createDir(ci.dataPath));
    if (ci.type == Isolated) {
      const QString copying =
          tr("Copying MO2 application files into %1…").arg(ci.dataPath);
      logCreation(copying);

      // on its own thread: it takes a while and the window has to keep painting
      QProgressDialog progress(copying, QString(), 0, 0, this);
      progress.setWindowTitle(windowTitle());
      progress.setWindowModality(Qt::WindowModal);
      progress.setCancelButton(nullptr);
      progress.setAutoClose(false);
      progress.setAutoReset(false);
      progress.setMinimumDuration(0);
      KeepOpenFilter keepOpen;
      progress.installEventFilter(&keepOpen);
      progress.show();

      bool copied = false;
      QEventLoop waiting;
      std::unique_ptr<QThread> worker(QThread::create([&] {
        copied = copyIsolatedApplication(
            QCoreApplication::applicationDirPath(), ci.dataPath,
            [&](QString s) {
              QMetaObject::invokeMethod(
                  this, [this, s] { logCreation(s); }, Qt::QueuedConnection);
            },
            [&](int done, int total) {
              QMetaObject::invokeMethod(
                  &progress,
                  [&progress, done, total] {
                    progress.setMaximum(total);
                    progress.setValue(done);
                  },
                  Qt::QueuedConnection);
            });
      }));
      connect(worker.get(), &QThread::finished, &waiting, &QEventLoop::quit);
      worker->start();
      waiting.exec(QEventLoop::ExcludeUserInputEvents);
      worker->wait();
      progress.removeEventFilter(&keepOpen);
      progress.close();

      if (!copied) {
        logCreation(tr("The isolated copy could not be completed."));
        throw Failed();
      }
      if (!createMarkerFile(ci.dataPath, QStringLiteral("portable.txt")) ||
          !createMarkerFile(ci.dataPath,
                            QStringLiteral("eldenring-only.portable"))) {
        logCreation(tr("Could not initialize the isolated MO2 copy."));
        throw Failed();
      }
      logCreation(tr("MO2 application files copied."));
    }
    writeInstanceFiles(ci, dirs, logger);

    // committing all the directories so they don't get deleted
    for (auto& d : dirs) {
      d->commit();
    }

    logCreation(tr("Done."));
    // MO2 Revamped: Tester mode: the game found and the instance made
    TesterEvents::record(
        QStringLiteral("instance.create"), TesterEvents::Result::Ok,
        QStringLiteral("%1 %2 instance%3")
            .arg(ci.game != nullptr ? ci.game->gameName() : QString())
            .arg(ci.type == Isolated ? "isolated" : ci.type == Portable ? "portable"
                                                                         : "global")
            .arg(ci.gameVariant.isEmpty() ? QString() : ", " + ci.gameVariant),
        -1, ci.game != nullptr ? ci.game->gameShortName() : QString());

    // what the user wrote on the name page, and the shortcut; an isolated
    // copy keeps its own settings, so they don't apply to it
    if (ci.type != Isolated) {
      const Instance created(ci.dataPath, ci.type == Portable);
      GlobalSettings::setInstanceValue(QStringLiteral("InstanceGroups"),
                                       created.instanceIdentifier(),
                                       ui->instanceGroup->currentText());
      GlobalSettings::setInstanceValue(QStringLiteral("InstanceNotes"),
                                       created.instanceIdentifier(),
                                       ui->instanceNotes->text());
      if (ui->desktopShortcut->isChecked() &&
          !env::instanceShortcut(created).add(env::Shortcut::Desktop)) {
        // the dialog closes right after this: the log would not be seen
        logCreation(tr("The desktop shortcut could not be added."));
        QMessageBox::warning(this, tr("New instance"),
                             tr("The desktop shortcut could not be added."));
      }
    }

    // launch the new instance
    if (ui->launch->isChecked()) {
      if (ci.type == Isolated) {
        // The copy cannot start while this MO2 holds the single-instance
        // lock, so close this one and start the copy's own executable.
        const QString executable =
            QDir(ci.dataPath).filePath(QStringLiteral("ModOrganizer.exe"));
        SetRestartExecutable(executable);
        if (ExitModOrganizer(Exit::Restart)) {
          m_switching = true;
        } else {
          SetRestartExecutable(QString());
          // as above: said in a message, the dialog closes at once
          const QString text = tr("Close Mod Organizer, then start the isolated copy: %1")
                                   .arg(QDir::toNativeSeparators(executable));
          logCreation(text);
          QMessageBox::information(this, tr("Isolated copy created"), text);
        }
      } else if (!mustRestart) {
        InstanceManager::singleton().setCurrentInstance(
            Instance(ci.dataPath, ci.type == Portable));
      } else if (ExitModOrganizer(Exit::Restart)) {
        // only once closing is certain; a cancelled exit keeps the current
        // instance for the next start too
        InstanceManager::singleton().setCurrentInstance(
            Instance(ci.dataPath, ci.type == Portable));
        m_switching = true;
      }
    } else if (ci.type == Isolated) {
      // no list of this Mod Organizer shows an isolated copy
      QMessageBox::information(
          this, tr("Isolated copy created"),
          tr("The copy is in this folder. Start it with its ModOrganizer.exe:\n%1")
              .arg(QDir::toNativeSeparators(ci.dataPath)));
    }

    // close the dialog
    accept();
  } catch (Failed&) {
    // if Failed was thrown, all the directories have been deleted
    TesterEvents::record(QStringLiteral("instance.create"), TesterEvents::Result::Failed,
                         QStringLiteral("the instance could not be created"), -1,
                         ci.game != nullptr ? ci.game->gameShortName() : QString());
  }
}

void CreateInstanceDialog::logCreation(const QString& s)
{
  if (ui->creationLog->isHidden()) {
    ui->creationLog->show();
    ui->creationLog->parentWidget()->show();
    ui->widget_19->updateGeometry();
  }
  ui->creationLog->insertPlainText(s + "\n");
}

void CreateInstanceDialog::selectPage(std::size_t i)
{
  if (i >= m_pages.size()) {
    return;
  }

  // the page is set up before it is painted: it never shows the state it had
  // from another path through the wizard
  const bool animate = FluentMotion::enabled() && ui->pages->isVisible() &&
                       ui->pages->currentIndex() != static_cast<int>(i);
  const QPixmap before = animate ? ui->pages->grab() : QPixmap();
  setUpdatesEnabled(false);

  ui->pages->setCurrentIndex(static_cast<int>(i));
  m_pages[i]->activated();

  // switches a plugin added to the page (the Elden Ring save options) slide
  // like the wizard's own ones
    for (QCheckBox* box : ui->pages->currentWidget()->findChildren<QCheckBox*>()) {
    if (box->property("fluentSwitch").toBool()) {
      FluentSwitch::animate(box);
    }
  }


  updateNavigation();

  setUpdatesEnabled(true);
  FluentMotion::crossFade(ui->pages, before);
}

void CreateInstanceDialog::selectPageOf(const cid::Page* page)
{
  for (std::size_t i = 0; i < m_pages.size(); ++i) {
    if (m_pages[i].get() == page) {
      selectPage(i);
      return;
    }
  }
}

void CreateInstanceDialog::updateNavigation()
{
  if (!m_ready) {
    // a page asked before all of them were created
    return;  // cov-exclude: no page asks while it is made today; this keeps one that would from reading pages not made yet
  }

  const auto i    = ui->pages->currentIndex();
  const auto last = isOnLastPage();

  // the steps that aren't skipped, and which one this is
  int step  = 0;
  int steps = 0;
  for (std::size_t page = 0; page < m_pages.size(); ++page) {
    if (m_pages[page]->skip()) {
      continue;
    }
    ++steps;
    if (static_cast<int>(page) <= i) {
      ++step;
    }
  }
  ui->progress->setRange(0, qMax(steps, 1));
  ui->progress->setValue(step);
  // the track around it too, so a single page keeps no gap above its title
  ui->progress->parentWidget()->setVisible(!m_singlePage);
  if (!m_singlePage) {
    ui->title->setText(tr("Step %1 of %2").arg(step).arg(steps));
  }

  ui->next->setEnabled(canNext());
  ui->back->setEnabled(canBack());
  ui->back->setVisible(!m_singlePage);

  if (last) {
    ui->next->setText(m_singlePage ? tr("Finish") : tr("Create instance"));
  } else {
    ui->next->setText(m_originalNext);
  }
}

bool CreateInstanceDialog::canNext() const
{
  const auto i = ui->pages->currentIndex();
  return m_pages[i]->skip() || m_pages[i]->ready();
}

bool CreateInstanceDialog::canBack() const
{
  auto i = ui->pages->currentIndex();

  for (;;) {
    if (i == 0) {
      break;
    }

    --i;

    if (!m_pages[i]->skip()) {
      return true;
    }
  }

  return false;
}

bool CreateInstanceDialog::switching() const
{
  return m_switching;
}

CreateInstanceDialog::CreationInfo CreateInstanceDialog::rawCreationInfo() const
{
  const auto iniFilename = QString::fromStdWString(AppConfig::iniFileName());

  CreationInfo ci;

  ci.type            = getSelected(&cid::Page::selectedInstanceType);
  ci.game            = getSelected(&cid::Page::selectedGame);
  ci.gameLocation    = getSelected(&cid::Page::selectedGameLocation);
  ci.gameVariant     = getSelected(&cid::Page::selectedGameVariant, ci.game);
  ci.instanceName    = getSelected(&cid::Page::selectedInstanceName);
  ci.profileSettings = getSelected(&cid::Page::profileSettings);
  ci.paths           = getSelected(&cid::Page::selectedPaths);

  if (ci.type == Portable) {
    const auto& instances = InstanceManager::singleton();
    ci.dataPath = ci.instanceName.isEmpty()
                      ? instances.portablePath()
                      : instances.portableInstancePath(ci.instanceName);
  } else if (ci.type == Isolated) {
    ci.dataPath =
        InstanceManager::singleton().isolatedInstancePath(ci.instanceName);
  } else {
    ci.dataPath = InstanceManager::singleton().instancePath(ci.instanceName);
  }

  ci.dataPath = QDir::toNativeSeparators(ci.dataPath);
  ci.iniPath  = ci.dataPath + "/" + iniFilename;

  return ci;
}

CreateInstanceDialog::CreationInfo CreateInstanceDialog::creationInfo() const
{
  auto fixVarDir = [](QString& path, const std::wstring& defaultDir) {
    // if the path is empty, it wasn't filled by the user, probably because
    // the "Advanced" checkbox wasn't checked, so use the base dir variable
    // with the default dir

    if (path.isEmpty()) {
      path = cid::makeDefaultPath(defaultDir);
    } else if (!path.contains(PathSettings::BaseDirVariable, Qt::CaseInsensitive)) {
      path = QDir(path).absolutePath();
    }

    path = QDir::toNativeSeparators(path);
  };

  auto fixDirPath = [](QString& path) {
    path = QDir::toNativeSeparators(QDir(path).absolutePath());
  };

  auto fixFilePath = [](QString& path) {
    path = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
  };

  auto ci = rawCreationInfo();

  fixDirPath(ci.paths.base);
  fixFilePath(ci.paths.ini);

  fixVarDir(ci.paths.downloads, AppConfig::downloadPath());
  fixVarDir(ci.paths.mods, AppConfig::modsPath());
  fixVarDir(ci.paths.profiles, AppConfig::profilesPath());
  fixVarDir(ci.paths.overwrite, AppConfig::overwritePath());

  return ci;
}
