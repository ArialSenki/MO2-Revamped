// MO2 Revamped: tests for moapplication.cpp (not shipped): what happens at the start (the
// instance chosen, the settings read, the theme normalized, the core and the plugins made,
// every way it can fail), the main window's run (the splash, the first-run theme question,
// links that came before the window), messages from other MO2 processes, the restart reset,
// the style sheets (Light, Dark, OLED Black, user themes, the file watcher), the proxy
// style, and what MOApplication::notify() does to every event (the wheel over tabs, the
// keyboard focus ring, dialogs, popups, exceptions, the performance log).
//
// moapplication.cpp is part of this translation unit: OrganizerCore, PluginContainer,
// NexusInterface and the main window are the stand-ins of moapplication_fakes.h, the Fluent
// helpers and the instance windows are stand-ins made here; settings.cpp, usertheme.cpp,
// multiprocess.cpp, env*.cpp and uibase are the real ones. The program's folder is the
// exe's own folder, the global settings are in a temp folder (portable marker, Qt's test
// mode), the instances in temp folders, and the single-instance lock has a name of the
// test's own. Windows are shown, so it runs on the private desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests moapplication_test
#include "moapplication_fakes.h"

#include "moapplication.cpp"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "test_fakes.h"

#include <QComboBox>
#include <QCompleter>
#include <QCryptographicHash>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QResource>
#include <QStandardPaths>
#include <QThread>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <deque>
#include <filesystem>

void setExceptionHandlers() {}

namespace
{
QString g_root;
QString g_app;     // the exe's folder
QString g_styles;  // its stylesheets folder
QString g_source;  // the repository's source folder

// ---- the instances
QString g_currentDir;  // what InstanceManager::currentInstance() is, empty: none
QString g_selectDir;   // what selectInstance() gives, empty: cancelled
bool g_portable  = false;
bool g_hasAny    = true;
bool g_logsWork  = true;
QString g_restart;
std::deque<SetupInstanceResults> g_setupResults;

class Game : public uitest::FakeGame
{
public:
  Game() : FakeGame("Test Game") {}
  QString gameShortName() const override { return "testgame"; }
  QString gameVersion() const override { return "1.2.3"; }
  QString steamAPPId() const override { return "1"; }
  QString gameNexusName() const override { return "testgame"; }
};
Game g_game;

int called(const QString& start)
{
  int n = 0;
  for (const auto& c : std::as_const(app_fakes::calls)) {
    if (c.startsWith(start)) {
      ++n;
    }
  }
  return n;
}

void pump(int ms = 50)
{
  QElapsedTimer t;
  t.start();
  do {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ::Sleep(5);
  } while (t.elapsed() < ms);
}

bool waitFor(const std::function<bool()>& done, int ms = 5000)
{
  QElapsedTimer t;
  t.start();
  while (!done() && t.elapsed() < ms) {
    pump(20);
  }
  return done();
}

// ---- what the Fluent helpers were asked
QStringList g_fluent;
std::optional<FluentChoices::Theme> g_themeAnswer;
std::optional<FluentChoices::Theme> g_themeOffered;
bool g_motion = true;
}  // namespace

// ---------------------------------------------------------------- stand-ins

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return g_root + "/instances";
}

std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  if (g_currentDir.isEmpty()) {
    return nullptr;
  }
  return std::make_unique<Instance>(g_currentDir, g_portable);
}

void InstanceManager::clearCurrentInstance()
{
  app_fakes::note("instances.clearCurrent");
}

void InstanceManager::clearOverrides()
{
  app_fakes::note("instances.clearOverrides");
}

bool InstanceManager::hasAnyInstances() const
{
  return g_hasAny;
}

Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable), m_plugin(nullptr),
      m_profile(std::move(profileName))
{}

QString Instance::directory() const
{
  return m_dir;
}

QString Instance::iniPath() const
{
  return m_dir + "/ModOrganizer.ini";
}

bool Instance::isPortable() const
{
  return m_portable;
}

MOBase::IPluginGame* Instance::gamePlugin() const
{
  return &g_game;
}

QString Instance::profileName() const
{
  return "Main";
}

QString Instance::commandLineIdentifier() const
{
  return "cli-name";
}

QString Instance::instanceIdentifier() const
{
  return "identifier-name";
}

QString Instance::displayName() const
{
  return "Shown name";
}

std::unique_ptr<Instance> selectInstance()
{
  app_fakes::note("instances.select");
  if (g_selectDir.isEmpty()) {
    return nullptr;
  }
  return std::make_unique<Instance>(g_selectDir, g_portable);
}

SetupInstanceResults setupInstance(Instance&, PluginContainer&)
{
  app_fakes::note("instances.setup");
  if (g_setupResults.empty()) {
    return SetupInstanceResults::Okay;
  }
  const auto r = g_setupResults.front();
  g_setupResults.pop_front();
  return r;
}

bool setLogDirectory(const QString& dir)
{
  app_fakes::note("log.directory " + dir);
  return g_logsWork;
}

QString RestartExecutable()
{
  return g_restart;
}

void ResetExitFlag()
{
  app_fakes::note("exit.reset");
}

namespace MOShared
{
QString getUsvfsVersionString()
{
  return "0.5.test";
}
}  // namespace MOShared

namespace sanity
{
void checkEnvironment(const env::Environment&)
{
  app_fakes::note("sanity.environment");
}

int checkIncompatibleModule(const env::Module& m)
{
  app_fakes::note("sanity.module " + m.path());
  return 0;
}

int checkPaths(MOBase::IPluginGame&, const Settings&)
{
  app_fakes::note("sanity.paths");
  return 0;
}
}  // namespace sanity

namespace Wabbajack
{
bool isListFile(const QString& path)
{
  return path.endsWith(".wabbajack", Qt::CaseInsensitive);
}
}  // namespace Wabbajack

void setStartupDiagnosticPhase(const char*) noexcept {}
void writeStartupDiagnosticEvent(const char* event) noexcept
{
  app_fakes::note(QString("diagnostic ") + event);
}

namespace TesterUiTrace
{
void install()
{
  app_fakes::note("uitrace.install");
}
}  // namespace TesterUiTrace

namespace FluentDialogs
{
bool polished(const QDialog* dialog)
{
  return dialog->property("fluentPolished").toBool();
}

void polish(QDialog* dialog)
{
  g_fluent << "polish " + dialog->objectName();
  if (qobject_cast<QMessageBox*>(dialog) == nullptr) {
    dialog->setProperty("fluentPolished", true);
  }
}

void polishMessageBox(QMessageBox* box)
{
  g_fluent << "box " + box->objectName();
  box->setProperty("fluentPolished", true);
}
}  // namespace FluentDialogs

namespace FluentIcons
{
QColor color(Tone)
{
  return Qt::blue;
}

QIcon glyph(char16_t codepoint, Tone)
{
  g_fluent << QString("glyph %1").arg(static_cast<int>(codepoint), 0, 16);
  QPixmap p(4, 4);
  p.fill(Qt::red);
  return QIcon(p);
}

void apply(QMenu* menu)
{
  g_fluent << "menuIcons " + menu->objectName();
}

void apply(QAbstractButton* button)
{
  g_fluent << "buttonIcons " + button->objectName();
}
}  // namespace FluentIcons

namespace DialogPlacement
{
void place(QDialog* dialog, bool fluentSize)
{
  g_fluent << QString("place %1 %2").arg(dialog->objectName()).arg(fluentSize);
}

void reownShownDialogs()
{
  g_fluent << "reown";
}
}  // namespace DialogPlacement

namespace FluentSwitch
{
void animate(QCheckBox* box)
{
  g_fluent << "switch " + box->objectName();
}
}  // namespace FluentSwitch

namespace FluentScrollBar
{
void attach(QScrollBar* bar)
{
  g_fluent << "scrollbar " + bar->objectName();
}
}  // namespace FluentScrollBar

namespace FluentMotion
{
bool enabled()
{
  return g_motion;
}

void popIn(QWidget* popup, int lift)
{
  g_fluent << QString("popIn %1 %2").arg(popup->objectName()).arg(lift);
}

void coverWindows()
{
  g_fluent << "cover";
}

void uncoverWindows()
{
  g_fluent << "uncover";
}

void whenRevealed(std::function<void()> what)
{
  what();
}
}  // namespace FluentMotion

namespace FluentChoices
{
std::optional<Theme> chooseTheme(QWidget*, const QString&, const QString&,
                                 const QString&, const QString&, const QString&,
                                 const QString&, const QString&, Theme current)
{
  app_fakes::note("theme.ask");
  g_themeOffered = current;
  // the splash is closed once this is on screen
  QCoreApplication::processEvents();
  return g_themeAnswer;
}
}  // namespace FluentChoices

namespace
{
// ---------------------------------------------------------------- helpers

bool fluentHas(const QString& what, bool clear = true)
{
  bool found = false;
  for (const auto& l : std::as_const(g_fluent)) {
    found = found || l.startsWith(what);
  }
  if (clear) {
    g_fluent.clear();
  }
  return found;
}

const char* const DarkSheet = "/* mo2-base-style: Fusion */\n"
                              "QWidget { background-color: #202020; }\n";
const char* const LightSheet = "/* mo2-base-style: nope */\n"
                               "/* mo2-base-style: a: b */\n"
                               "\n"
                               "/* another comment */\n"
                               "QMainWindow, QDialog { background: #fafafa; }\n";
const char* const EmberSheet = "/* mo2r-theme\n"
                               "   name: Ember\n"
                               "   base: dark\n"
                               "   accent: #E0A84F\n"
                               "   window: #1C1814\n"
                               "*/\n"
                               "QLabel { color: #F1E6D2; }\n";

void writeSheets()
{
  QDir(g_styles).removeRecursively();
  kit::write(g_styles + "/dark.qss", DarkSheet);
  kit::write(g_styles + "/Light.qss", LightSheet);
  kit::write(g_styles + "/Ember.qss", EmberSheet);
}

QString sheet(const QString& name)
{
  return g_styles + "/" + name;
}

// keeps others from opening a file while it lives
struct Locked
{
  HANDLE h;
  explicit Locked(const QString& path)
      : h(::CreateFileW(path.toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
  {}
  ~Locked() { ::CloseHandle(h); }
};

void update(MOApplication& app, const QString& file)
{
  QMetaObject::invokeMethod(&app, "updateStyle", Qt::DirectConnection,
                            Q_ARG(QString, file));
}

// an instance folder with an ini holding these lines of [Settings]
QString instance(const QString& name, const QByteArray& settings = {})
{
  const QString dir = g_root + "/" + name;
  QDir(dir).removeRecursively();
  QDir().mkpath(dir + "/logs");
  // log_level 0: the debug lines of the start are checked
  kit::write(dir + "/ModOrganizer.ini", "[Settings]\nlog_level=0\n" + settings);
  return dir;
}

QString iniValue(const QString& dir, const QString& key)
{
  return QSettings(dir + "/ModOrganizer.ini", QSettings::IniFormat)
      .value(key)
      .toString();
}

// ---------------------------------------------------------------- the constructor

void construction(MOApplication& app)
{
  CHECK(app.property("revampedVersion").toString() == "1.1.0-test");
  CHECK(app.property("revampedBuild").toString() == "test");
  CHECK(QDir::currentPath().compare(g_app, Qt::CaseInsensitive) == 0);
  CHECK(QCoreApplication::libraryPaths().contains(
      QDir::toNativeSeparators(g_app + "/dlls"), Qt::CaseInsensitive));
  CHECK(env::path().startsWith(QDir::toNativeSeparators(g_app + "/dlls"),
                              Qt::CaseInsensitive));
  CHECK(app.styleSheet().isEmpty());
}

// ---------------------------------------------------------------- styles

void styleFiles(MOApplication& app)
{
  writeSheets();
  kit::logLines().clear();
  QWidget shown;
  shown.show();

  // Dark: the base style the sheet names, the dark palette
  CHECK(app.setStyleFile("dark.qss"));
  pump();
  CHECK(app.styleSheet().startsWith("file:///"));
  CHECK(app.property("revampedDark").toBool());
  CHECK(!app.property("revampedOled").toBool());
  CHECK(app.palette().color(QPalette::Window) == QColor("#202226"));
  CHECK(kit::logHas("found base style 'Fusion'"));
  CHECK(fluentHas("cover", false) && fluentHas("uncover"));

  // the same again: nothing to apply, the watch comes back when the file was replaced
  const QString applied = app.styleSheet();
  QFile::remove(sheet("dark.qss"));
  pump(100);
  kit::write(sheet("dark.qss"), DarkSheet);
  CHECK(app.setStyleFile("dark.qss"));
  CHECK(app.styleSheet() == applied);
  CHECK(!fluentHas("cover"));

  // an edit to the file reloads it
  kit::logLines().clear();
  pump(200);
  kit::write(sheet("dark.qss"), QByteArray(DarkSheet) + "QLabel { margin: 1px; }\n");
  CHECK(waitFor([] {
    return kit::logHas("changed, reloading", false);
  }));
  pump(100);

  // Light: wrong base styles named in the comments are skipped
  kit::logLines().clear();
  CHECK(app.setStyleFile("Light.qss"));
  CHECK(!app.property("revampedDark").toBool());
  CHECK(app.palette().color(QPalette::Window) == QColor("#F3F3F3"));
  CHECK(kit::logHas("found invalid top-comment", false));
  CHECK(kit::logHas("base style 'nope'"));

  // a user theme: its colors on top of Dark, both files watched
  CHECK(app.setStyleFile("Ember.qss"));
  CHECK(app.property("revampedDark").toBool());
  CHECK(app.styleSheet().contains("#F1E6D2", Qt::CaseInsensitive));
  CHECK(UserTheme::active());
  CHECK(kit::logHas("on top of dark.qss"));
  // a change of the theme under it reloads the whole theme
  pump(200);
  kit::write(sheet("dark.qss"), QByteArray(DarkSheet) + "QLabel { margin: 2px; }\n");
  CHECK(waitFor([&] {
    return app.styleSheet().contains("margin: 2px");
  }));
  pump(100);

  // a theme whose base can't be read, then one that can't be read itself
  kit::logLines().clear();
  {
    const Locked base(sheet("dark.qss"));
    update(app, sheet("Ember.qss"));
    CHECK(kit::logHas("can't read the theme", false));
    CHECK(kit::logHas("failed to open stylesheet file"));
    // neither can the plain sheet be asked for its base style
    update(app, sheet("dark.qss"));
    CHECK(kit::logHas("failed to open stylesheet file"));
  }

  // a sheet with nothing but comments, and an empty one (named as a built-in theme, so
  // that it isn't taken for a theme of the user's)
  const QString notes = g_root + "/sheets/dark.qss";
  kit::write(notes, "/* only a comment */\n\n");
  update(app, notes);
  CHECK(app.styleSheet() == "file:///" + notes);
  app.setStyleSheet("");
  kit::write(notes, "");
  update(app, notes);
  CHECK(app.styleSheet() == "file:///" + notes);

  // a style Qt has itself, a file that isn't there, and no style at all
  CHECK(app.setStyleFile("Fusion"));
  CHECK(app.styleSheet().isEmpty());
  CHECK(app.setStyleFile("Fusion"));
  kit::logLines().clear();
  CHECK(app.setStyleFile("nothing.qss"));
  CHECK(kit::logHas("invalid stylesheet: nothing.qss"));
  TesterEvents::setDirectory(g_root + "/tester-style");
  TesterEvents::setActive(true);
  CHECK(app.setStyleFile(""));
  CHECK(app.styleSheet().isEmpty());
  CHECK(!app.property("revampedOled").toBool());
  CHECK(app.setStyleFile("dark.qss"));
  CHECK(app.setStyleFile("nothing.qss"));
  app.setStyleSheet("");
  CHECK(app.setStyleFile("gone.qss"));
  TesterEvents::setActive(false);
  const QByteArray events = kit::read(TesterEvents::eventsFile());
  CHECK(events.contains("theme.change"));
  CHECK(events.contains("\"failed\""));
  CHECK(app.setStyleFile("dark.qss"));
  g_fluent.clear();
}

void helpers(MOApplication& app)
{
  writeSheets();
  CHECK(app.setStyleFile("dark.qss"));

  // dark or light, from the name
  for (const char* name : {"Dracula.qss", "x-night.qss", "Nord", "obsidian", "black.qss"}) {
    CHECK(stylePrefersDarkTitleBar(name));
  }
  for (const char* name : {"paper.qss", "Parchment", "white.qss"}) {
    CHECK(!stylePrefersDarkTitleBar(name));
  }
  // or from the background the sheet gives windows
  const QString slate = g_root + "/sheets/Slate.qss";
  const QString snow  = g_root + "/sheets/Snow.qss";
  const QString bare  = g_root + "/sheets/Bare.qss";
  kit::write(slate, "QDialog { color: red; }\nQWidget { background: #101010 }\n");
  kit::write(snow, "QWidget { background-color: #f0f0f0; }\n");
  kit::write(bare, "QLabel { background: #000000; }\n");
  CHECK(stylePrefersDarkTitleBar(slate));
  CHECK(!stylePrefersDarkTitleBar(snow));
  CHECK(!stylePrefersDarkTitleBar(bare));
  CHECK(!styleWindowBackgroundColor("").isValid());
  CHECK(styleWindowBackgroundColor(slate) == QColor("#101010"));
  // a name alone is looked up in the stylesheets folder
  CHECK(!styleWindowBackgroundColor("absent.qss").isValid());
  // a user theme: the built-in theme's background, in its colors while it is applied
  CHECK(!styleWindowBackgroundColor("Ember.qss").isValid());
  CHECK(app.setStyleFile("Ember.qss"));
  CHECK(styleWindowBackgroundColor("Ember.qss").isValid());
  CHECK(stylePrefersDarkTitleBar("Ember.qss"));
  CHECK(app.setStyleFile("dark.qss"));

  // the main window: Mica when it is translucent, its caption in the background's color
  // otherwise, Windows' own without one
  QMainWindow plain;
  plain.show();
  QMainWindow glass;
  glass.setAttribute(Qt::WA_TranslucentBackground);
  auto* child = new QLabel("x", &glass);
  Q_UNUSED(child);
  glass.show();
  applyNativeTitleBarTheme(nullptr, "dark.qss");
  applyNativeTitleBarTheme(&plain, slate);
  applyNativeTitleBarTheme(&plain, snow);
  applyNativeTitleBarTheme(&plain, "nothing.qss");
  applyNativeTitleBarTheme(&glass, "dark.qss");
  CHECK(glass.property("fluentMica").toBool());
  pump();
  // OLED Black has no Mica, and gives dialogs a black caption
  app.setProperty("revampedOled", true);
  CHECK(!applyMica(&glass));
  CHECK(!glass.property("fluentMica").toBool());
  QDialog dialog;
  dialog.show();
  applyNativeTitleBarTheme(&dialog, "dark.qss");
  app.setProperty("revampedOled", false);
  applyWindowCaptionColors(&dialog);
  applyWindowCaptionColors(nullptr);
  applyWindowCaptionColors(&plain);
  QDockWidget dock;
  dock.show();
  applyWindowCaptionColors(&dock);
  QWidget frameless(nullptr, Qt::FramelessWindowHint);
  frameless.show();
  applyWindowCaptionColors(&frameless);
  QDialog notShown;
  applyWindowCaptionColors(&notShown);
  applyNativeTitleBarThemeToVisibleMainWindows("dark.qss");

  // a window that gets a new native window gets its colors again
  int asked = 0;
  keepNativeTitleBarTheme(&plain, [&asked] {
    ++asked;
    return QString("dark.qss");
  });
  QEvent changed(QEvent::WinIdChange);
  QCoreApplication::sendEvent(&plain, &changed);
  CHECK(waitFor([&] {
    return asked > 0;
  }));

  applyPopupEffects();
  CHECK(!QApplication::isEffectEnabled(Qt::UI_AnimateCombo));
}

void proxyStyle()
{
  ProxyStyle style(QStyleFactory::create("Fusion"));
  CHECK(style.styleHint(QStyle::SH_Menu_Mask) == 0);
  CHECK(style.styleHint(QStyle::SH_ComboBox_Popup) == 0);
  CHECK(style.styleHint(QStyle::SH_UnderlineShortcut) == 0);
  style.styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick);

  g_fluent.clear();
  CHECK(!style.standardIcon(QStyle::SP_MessageBoxInformation, nullptr, nullptr).isNull());
  CHECK(fluentHas("glyph e946"));
  style.standardIcon(QStyle::SP_MessageBoxQuestion, nullptr, nullptr);
  CHECK(fluentHas("glyph e897"));
  style.standardIcon(QStyle::SP_MessageBoxWarning, nullptr, nullptr);
  CHECK(fluentHas("glyph e7ba"));
  style.standardIcon(QStyle::SP_MessageBoxCritical, nullptr, nullptr);
  CHECK(fluentHas("glyph ea39"));
  style.standardIcon(QStyle::SP_DirIcon, nullptr, nullptr);
  CHECK(!fluentHas("glyph"));

  QImage image(100, 40, QImage::Format_ARGB32);
  const auto draw = [&](const QRect& rect, const QWidget* widget) {
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QStyleOption option;
    option.rect = rect;
    option.palette.setColor(QPalette::WindowText, Qt::red);
    style.drawPrimitive(QStyle::PE_IndicatorItemViewItemDrop, &option, &painter, widget);
  };
  const auto painted = [&] {
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        if (qAlpha(image.pixel(x, y)) != 0) {
          return true;
        }
      }
    }
    return false;
  };
  // no row: nothing, instead of an indicator at the top of the list
  draw(QRect(0, 0, 0, 0), nullptr);
  CHECK(!painted());
  // between two rows, across a tree view
  QTreeView tree;
  tree.resize(90, 30);
  draw(QRect(40, 20, 10, 0), &tree);
  CHECK(painted());
  CHECK(qAlpha(image.pixel(tree.indentation() + 20, 20)) != 0);
  // on a row
  draw(QRect(10, 5, 50, 20), nullptr);
  CHECK(painted());

  image.fill(Qt::transparent);
  QPainter painter(&image);
  QStyleOption option;
  option.rect = QRect(0, 0, 20, 20);
  style.drawPrimitive(QStyle::PE_Frame, &option, &painter, nullptr);
}

// ---------------------------------------------------------------- events

class Thrower : public QObject
{
public:
  bool standard = true;
  int sleepMs   = 0;
  bool event(QEvent* e) override
  {
    if (e->type() != QEvent::User) {
      return QObject::event(e);
    }
    if (sleepMs > 0) {
      ::Sleep(sleepMs);
      return true;
    }
    if (standard) {
      throw std::runtime_error("handler broke");
    }
    throw 7;
  }
};

class Wheeled : public QWidget
{
public:
  int wheels = 0;
  void wheelEvent(QWheelEvent* e) override
  {
    ++wheels;
    e->accept();
  }
};

void wheel(QWidget* target)
{
  QWheelEvent e(QPointF(2, 2), target->mapToGlobal(QPointF(2, 2)), QPoint(),
                QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
  QCoreApplication::sendEvent(target, &e);
}

void events(MOApplication& app)
{
  // the wheel over a tab bar goes to the page, and over an idle combo box in a window
  // that asks for it
  Wheeled page;
  page.resize(300, 200);
  auto* tabs  = new QTabBar(&page);
  tabs->addTab("one");
  tabs->addTab("two");
  auto* combo = new QComboBox(&page);
  combo->addItems({"a", "b"});
  combo->move(0, 60);
  page.show();
  pump();
  wheel(tabs);
  CHECK(page.wheels == 1);
  CHECK(tabs->currentIndex() == 0);
  wheel(combo);
  CHECK(combo->currentIndex() == 1);
  page.setProperty("fluentWheelScrollsPage", true);
  combo->setCurrentIndex(0);
  combo->clearFocus();
  const int before = page.wheels;
  wheel(combo);
  CHECK(page.wheels == before + 1);
  CHECK(combo->currentIndex() == 0);
  QObject nobody;
  QWheelEvent loose(QPointF(), QPointF(), QPoint(), QPoint(0, 120), Qt::NoButton,
                    Qt::NoModifier, Qt::NoScrollPhase, false);
  QCoreApplication::sendEvent(&nobody, &loose);

  // trees animate their branches, scroll bars get the Fluent pass
  g_fluent.clear();
  g_motion = false;
  QTreeView tree;
  tree.setAnimated(true);
  tree.ensurePolished();
  CHECK(!tree.isAnimated());
  g_motion = true;
  QScrollBar bar;
  bar.setObjectName("bar");
  bar.ensurePolished();
  CHECK(fluentHas("scrollbar bar"));

  // a dialog that hides, or the main window back from minimized: dialogs are owned again
  g_fluent.clear();
  QDialog first;
  first.setObjectName("first");
  first.show();
  CHECK(fluentHas("place first 1", false));
  first.hide();
  QMainWindow main;
  main.show();
  QWindowStateChangeEvent state(Qt::WindowMinimized);
  QCoreApplication::sendEvent(&main, &state);
  CHECK(waitFor([] {
    return fluentHas("reown", false);
  }));
  CHECK(g_fluent.count("reown") == 1);
  // shown again, it keeps the size it has
  g_fluent.clear();
  first.show();
  CHECK(fluentHas("place first 0"));

  // message boxes: Tester mode notes warnings and errors, before their Fluent pass
  TesterEvents::setDirectory(g_root + "/tester-boxes");
  TesterEvents::setActive(true);
  {
    QMessageBox box(QMessageBox::Warning, "Careful", "<b>bold</b> words");
    box.setInformativeText("and more");
    box.setObjectName("warn");
    box.show();
    CHECK(fluentHas("box warn"));
    box.hide();
    QMessageBox error(QMessageBox::Critical, "Broken", "plain words");
    error.setObjectName("crit");
    error.show();
    CHECK(fluentHas("box crit"));
    error.hide();
    QMessageBox info(QMessageBox::Information, "Fine", "nothing");
    info.show();
    info.hide();
  }
  TesterEvents::setActive(false);
  const QByteArray recorded = kit::read(TesterEvents::eventsFile());
  CHECK(recorded.contains("ui.warning_dialog"));
  CHECK(recorded.contains("ui.error_dialog"));
  CHECK(recorded.contains("Careful: bold words and more"));
  CHECK(!recorded.contains("Fine"));

  // icons: menus, the buttons of a window, a button shown on its own
  g_fluent.clear();
  QMenu menu;
  menu.setObjectName("menu");
  menu.addAction("x");
  menu.show();
  CHECK(fluentHas("menuIcons menu", false));
  CHECK(fluentHas("popIn menu 6"));
  menu.hide();
  QWidget window;
  auto* hidden = new QWidget(&window);
  auto* inside = new QPushButton("in", hidden);
  inside->setObjectName("inside");
  hidden->hide();
  auto* switched = new QCheckBox("on", &window);
  switched->setObjectName("switched");
  switched->setProperty("fluentSwitch", true);
  window.show();
  CHECK(fluentHas("buttonIcons inside", false));
  CHECK(fluentHas("switch switched"));
  auto* later = new QPushButton(&window);
  later->setObjectName("later");
  QPixmap red(4, 4);
  red.fill(Qt::red);
  later->setIcon(QIcon(red));
  later->show();
  CHECK(fluentHas("buttonIcons later"));

  // popups get a square surface of their own, unless they draw their shape themselves
  QMenu popupMenu;
  popupMenu.setObjectName("popupMenu");
  popupMenu.addAction("y");
  popupMenu.show();
  CHECK(popupMenu.property("fluentNativeCorners").toBool());
  CHECK(popupMenu.styleSheet().contains("fluentNativeCorners"));
  popupMenu.hide();
  popupMenu.show();  // the rule is there once
  CHECK(popupMenu.styleSheet().count("border-radius: 0px") == 1);
  popupMenu.hide();

  QComboBox lists;
  lists.addItems({"1", "2"});
  lists.show();
  lists.showPopup();
  pump(60);
  CHECK(lists.view()->property("fluentNativeCorners").toBool());
  lists.hidePopup();

  QListView picker(nullptr);
  picker.setWindowFlags(Qt::Popup);
  picker.ensurePolished();  // polished before the mark: styled again
  picker.resize(60, 60);
  picker.show();
  CHECK(picker.property("fluentNativeCorners").toBool());
  picker.hide();

  QWidget other(nullptr, Qt::Popup);
  other.setObjectName("other");
  other.resize(40, 40);
  g_fluent.clear();
  other.show();
  CHECK(!other.property("fluentNativeCorners").isValid());
  CHECK(fluentHas("popIn other 6"));
  other.hide();

  QWidget tip(nullptr, Qt::ToolTip);
  tip.setObjectName("tip");
  tip.resize(40, 20);
  g_fluent.clear();
  tip.show();
  CHECK(fluentHas("popIn tip 0"));
  tip.hide();

  QWidget seeThrough(nullptr, Qt::Popup);
  seeThrough.setAttribute(Qt::WA_TranslucentBackground);
  seeThrough.resize(30, 30);
  seeThrough.show();
  seeThrough.hide();

  QRollEffect roll;
  roll.setObjectName("roll");
  g_fluent.clear();
  roll.show();
  CHECK(!fluentHas("popIn roll"));
  roll.hide();

  QWidget tiny(nullptr, Qt::Popup | Qt::FramelessWindowHint);
  tiny.setMinimumSize(1, 1);
  tiny.resize(1, 1);
  tiny.show();
  tiny.hide();

  // a popup whose edge is see-through keeps Windows' outline
  QWidget faded(nullptr, Qt::Popup);
  QPalette clear = faded.palette();
  clear.setColor(QPalette::Window, QColor(0, 0, 0, 0));
  faded.setPalette(clear);
  const QString sheetBefore = app.styleSheet();
  app.setStyleSheet("");
  faded.resize(30, 30);
  faded.show();
  faded.hide();
  app.setStyleSheet(sheetBefore);

  // developer and tester mode follow the properties the About plugin sets
  app.setProperty("revampedDeveloperMode", true);
  CHECK(GlobalSettings::developerMode());
  CHECK(kit::logHas("developer mode on"));
  app.setProperty("revampedDeveloperMode", true);
  app.setProperty("revampedDeveloperMode", false);
  CHECK(!GlobalSettings::developerMode());
  app.setProperty("revampedTesterMode", true);
  CHECK(GlobalSettings::testerMode() && TesterEvents::active());
  CHECK(kit::logHas("tester mode on"));
  app.setProperty("revampedTesterMode", false);
  CHECK(!GlobalSettings::testerMode() && !TesterEvents::active());

  // an exception in a handler is reported, not fatal; from another thread, on this one
  {
    kit::DialogCloser dialogs;
    Thrower thrower;
    thrower.setObjectName("thrower");
    QEvent user(QEvent::User);
    CHECK(!QCoreApplication::sendEvent(&thrower, &user));
    CHECK(kit::logHas("uncaught exception in handler (object thrower", false));
    CHECK(waitFor([&] {
      return !dialogs.texts.empty();
    }));
    CHECK(dialogs.texts.back().contains("handler broke"));
    thrower.standard = false;
    CHECK(!QCoreApplication::sendEvent(&thrower, &user));
    CHECK(kit::logHas("uncaught non-std exception"));
    CHECK(waitFor([&] {
      return dialogs.texts.size() == 2;
    }));

    QThread worker;
    worker.start();
    auto* away = new Thrower;
    away->moveToThread(&worker);
    QCoreApplication::postEvent(away, new QEvent(QEvent::User));
    CHECK(waitFor([&] {
      return dialogs.texts.size() == 3;
    }));
    away->deleteLater();
    worker.quit();
    worker.wait();
  }
}

// a change of the display (a game's fullscreen mode coming and going): the
// windows shown get a new size and their own back, at once and a moment later
void displayChange()
{
  // the heights Windows gives it: Qt may deliver two sizes in a row as none
  struct Resized : QWidget
  {
    QList<int> heights;
    bool nativeEvent(const QByteArray&, void* message, qintptr* result) override
    {
      const auto* msg = static_cast<const MSG*>(message);
      // with a single screen Windows would cut a window to little more than it
      if (msg->message == WM_GETMINMAXINFO) {
        reinterpret_cast<MINMAXINFO*>(msg->lParam)->ptMaxTrackSize = {30000, 30000};
        *result = 0;
        return true;
      }
      if (msg->message == WM_SIZE) {
        heights << HIWORD(msg->lParam);
      }
      return false;
    }
  };
  Resized window;
  window.resize(200, 100);
  window.show();
  QWidget minimized;
  minimized.showMinimized();
  QWidget hidden;
  // sized for a larger screen than the one it is on: left alone
  Resized larger;
  larger.show();
  const QSize screen = larger.screen()->geometry().size();
  larger.resize(screen.width() + 200, 300);
  pump(300);
  window.heights.clear();
  larger.heights.clear();
  const QRect before = window.geometry();
  const HWND handle  = reinterpret_cast<HWND>(window.winId());
  RECT client{};
  ::GetClientRect(handle, &client);
  const int h = client.bottom;
  // two windows hear of one change: one pass follows, not one each
  ::SendMessageW(handle, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  ::SendMessageW(handle, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  CHECK(waitFor([&] {
    return window.heights.size() >= 4;
  }));
  pump(300);
  CHECK(window.heights == (QList<int>{h + 1, h, h + 1, h}));
  for (const int height : std::as_const(window.heights)) {
    std::printf("display change: height %d (was %d)\n", height, h);
  }
  CHECK(window.geometry() == before);
  CHECK(larger.heights.isEmpty());
  CHECK(minimized.isMinimized());
  CHECK(!hidden.isVisible());
}

void focusRing()
{
  QWidget window;
  window.resize(300, 260);
  auto* panel  = new QWidget(&window);
  panel->setGeometry(0, 0, 300, 260);
  auto* button = new QPushButton("b", panel);
  button->setGeometry(10, 10, 80, 24);
  auto* box = new QCheckBox("switch", panel);
  box->setProperty("fluentSwitch", true);
  box->setGeometry(10, 40, 90, 24);
  auto* tabs = new QTabBar(panel);
  tabs->addTab("one");
  tabs->setGeometry(10, 70, 120, 30);
  auto* label = new QLabel("l", panel);
  label->setGeometry(10, 110, 20, 20);
  // the focus events below are made here: Qt moves none by itself
  for (QWidget* w : std::initializer_list<QWidget*>{button, box, tabs}) {
    w->setFocusPolicy(Qt::NoFocus);
  }
  window.show();
  pump();

  const auto ring = [&]() -> QWidget* {
    for (QWidget* w : window.findChildren<QWidget*>()) {
      if (dynamic_cast<KeyboardFocusRing*>(w) != nullptr) {
        return w;
      }
    }
    return nullptr;
  };
  const auto focus = [](QWidget* w, QEvent::Type type, Qt::FocusReason reason) {
    QFocusEvent e(type, reason);
    QCoreApplication::sendEvent(w, &e);
  };
  const auto press = [](QObject* w, int key) {
    QKeyEvent e(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
  };

  // a click, or the focus a window gives by itself: no ring
  focus(button, QEvent::FocusIn, Qt::MouseFocusReason);
  focus(button, QEvent::FocusIn, Qt::TabFocusReason);
  CHECK(ring() == nullptr);
  // (the keys go to a plain object: a widget would move the focus on Tab itself)
  QObject keys;
  press(&keys, Qt::Key_A);
  press(&keys, Qt::Key_Tab);
  focus(label, QEvent::FocusIn, Qt::TabFocusReason);
  CHECK(ring() == nullptr);

  // the keyboard: a ring around the button, which follows it
  press(&keys, Qt::Key_Tab);
  focus(button, QEvent::FocusIn, Qt::TabFocusReason);
  QWidget* r = ring();
  CHECK(r != nullptr && r->isVisible());
  CHECK(r && r->geometry() == button->geometry().adjusted(-3, -3, 3, 3));
  r->repaint();
  button->move(30, 12);
  pump(20);
  CHECK(r->geometry() == button->geometry().adjusted(-3, -3, 3, 3));
  button->hide();
  CHECK(!r->isVisible());
  button->show();
  pump(20);
  CHECK(r->isVisible());
  // another widget losing the focus leaves it, its own takes it away
  focus(box, QEvent::FocusOut, Qt::TabFocusReason);
  CHECK(r->isVisible());
  focus(button, QEvent::FocusOut, Qt::TabFocusReason);
  CHECK(!r->isVisible());

  // a switch: around the switch only; a tab bar: around the current tab
  press(&keys, Qt::Key_Backtab);
  focus(box, QEvent::FocusIn, Qt::BacktabFocusReason);
  CHECK(ring() == r && r->isVisible());
  CHECK(r->width() < box->width() + 6);
  press(&keys, Qt::Key_Tab);
  focus(tabs, QEvent::FocusIn, Qt::TabFocusReason);
  CHECK(r->geometry() ==
        tabs->tabRect(0).translated(tabs->pos()).adjusted(-3, -3, 3, 3));
  tabs->resize(130, 30);
  // the target goes away
  delete tabs;
  panel->move(1, 1);
  pump(20);
}

void selection()
{
  QWidget window;
  window.resize(500, 400);
  auto* layout = new QVBoxLayout(&window);
  auto* tree   = new QTreeWidget;
  tree->addTopLevelItem(new QTreeWidgetItem({"first"}));
  tree->addTopLevelItem(new QTreeWidgetItem({"second"}));
  auto* label = new QLabel("elsewhere");
  layout->addWidget(tree);
  layout->addWidget(label);
  auto* popupList = new QListView(&window);
  popupList->setWindowFlags(Qt::Popup);
  window.show();
  pump();

  installItemViewSelectionHighlightFilter(&window);
  installItemViewSelectionHighlightFilter(&window);
  const auto highlighted = [&] {
    return tree->palette().color(QPalette::Active, QPalette::Highlight).alpha() != 0;
  };
  CHECK(!highlighted());

  QWidget* port       = tree->viewport();
  const QPoint onItem = tree->visualItemRect(tree->topLevelItem(0)).center();
  const QPoint below(onItem.x(), port->height() - 5);
  const auto mouse = [](QObject* target, QEvent::Type type, const QPoint& at,
                        Qt::MouseButton button, Qt::MouseButtons held) {
    auto* widget = qobject_cast<QWidget*>(target);
    const QPointF global = widget ? widget->mapToGlobal(QPointF(at)) : QPointF(at);
    QMouseEvent e(type, QPointF(at), global, button, held, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &e);
  };
  const auto press = [&](QObject* t, const QPoint& at) {
    mouse(t, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
  };
  const auto release = [&](QObject* t, const QPoint& at) {
    mouse(t, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
  };
  const auto drag = [&](QObject* t, const QPoint& at) {
    mouse(t, QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
  };

  // a click on a row highlights it, one on blank space clears it
  press(port, onItem);
  release(port, onItem);
  CHECK(highlighted());
  press(port, below);
  release(port, below);
  CHECK(!highlighted());
  // a drag over rows that ends on blank space inside the view stays highlighted
  press(port, below);
  drag(port, onItem);
  release(port, below);
  CHECK(highlighted());
  // a drag that never saw a row doesn't
  press(port, below);
  drag(port, below + QPoint(3, 0));
  release(port, below);
  CHECK(!highlighted());
  // a press outside any view clears it, so does a release there
  press(port, onItem);
  press(label, QPoint(2, 2));
  CHECK(!highlighted());
  release(label, QPoint(2, 2));
  // another button ends the drag
  press(port, onItem);
  mouse(port, QEvent::MouseButtonPress, onItem, Qt::RightButton, Qt::RightButton);
  mouse(port, QEvent::MouseMove, onItem, Qt::NoButton, Qt::NoButton);
  mouse(port, QEvent::MouseButtonRelease, onItem, Qt::RightButton, Qt::NoButton);
  // a move that reaches something that isn't a widget during a drag
  press(port, onItem);
  QObject nobody;
  drag(&nobody, onItem);
  release(port, onItem);
  // the keyboard
  QKeyEvent key(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
  QCoreApplication::sendEvent(label, &key);
  CHECK(!highlighted());
  QCoreApplication::sendEvent(tree, &key);
  CHECK(highlighted());
  // popups keep the theme's own highlight
  press(popupList->viewport(), QPoint(1, 1));
  CHECK(!highlighted());
  // leaving repaints
  QEvent leave(QEvent::Leave);
  QCoreApplication::sendEvent(port, &leave);
  QCoreApplication::sendEvent(label, &leave);
  pump(20);
  // MO2 losing the focus clears it
  press(port, onItem);
  CHECK(highlighted());
  emit qApp->applicationStateChanged(Qt::ApplicationActive);
  CHECK(highlighted());
  emit qApp->applicationStateChanged(Qt::ApplicationInactive);
  CHECK(!highlighted());

  ItemViewSelectionHighlightFilter alone(nullptr);
  alone.installForWindow(nullptr);
  qApp->removeEventFilter(&alone);
}

void performanceLog()
{
  kit::logLines().clear();
  QDialog dialog;
  dialog.setObjectName("slow");
  dialog.resize(80, 60);
  QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QObject keyed;
  QCoreApplication::sendEvent(&keyed, &key);
  dialog.show();
  dialog.repaint();
  CHECK(waitFor([] {
    return kit::logHas("[perf] dialog QDialog#slow painted", false);
  }));
  // a burst of repaints is noted when the second is over
  QWidget busy;
  busy.resize(40, 40);
  busy.show();
  pump();
  CHECK(waitFor(
      [&] {
        for (int i = 0; i < 300; ++i) {
          dialog.repaint();
          busy.repaint();
        }
        return kit::logHas("paint events in one second", false);
      },
      8000));
  Thrower slow;
  slow.setObjectName("sleeper");
  slow.sleepMs = 40;
  QEvent user(QEvent::User);
  QCoreApplication::sendEvent(&slow, &user);
  CHECK(kit::logHas("ms in event 1000 for QObject#sleeper"));
}

// ---------------------------------------------------------------- the splash

void splash()
{
  const QString dir = instance("splash");
  {
    Settings settings(dir + "/ModOrganizer.ini", false);

    // nothing to show: no splash of the user's, none built in
    kit::logLines().clear();
    MOSplash none(settings, dir, nullptr);
    none.close();
    CHECK(kit::logHas("failed to load splash"));

    // a splash of the user's own
    QImage mine(60, 30, QImage::Format_ARGB32);
    mine.fill(Qt::green);
    CHECK(mine.save(dir + "/splash.png"));
    MOSplash own(settings, dir, nullptr);
    bool shown = false;
    for (QWidget* w : QApplication::topLevelWidgets()) {
      shown = shown || (qobject_cast<QSplashScreen*>(w) != nullptr && w->isVisible() &&
                        w->size() == QSize(60, 30));
    }
    CHECK(shown);
    own.close();
    CHECK(QFile::exists(dir + "/splash.png"));
  }
  {
    // the built-in one, made here; a broken one of the user's falls back to it
    QImage builtIn(40, 20, QImage::Format_ARGB32);
    builtIn.fill(Qt::blue);
    const QString res = g_root + "/res";
    QDir().mkpath(res);
    CHECK(builtIn.save(res + "/splash.png"));
    kit::write(res + "/s.qrc", "<RCC><qresource prefix=\"/MO/gui\"><file alias=\"splash\">"
                               "splash.png</file></qresource></RCC>");
    QProcess rcc;
    rcc.start("rcc",
              {"-binary", res + "/s.qrc", "-o", res + "/s.rcc"});
    CHECK(rcc.waitForFinished(30000) && rcc.exitCode() == 0);
    CHECK(QResource::registerResource(res + "/s.rcc"));

    Settings settings(dir + "/ModOrganizer.ini", false);
    kit::write(dir + "/splash.png", "not an image");
    kit::logLines().clear();
    MOSplash fallback(settings, dir, nullptr);
    CHECK(!kit::logHas("failed to load splash"));
    fallback.close();
    // an old logo that earlier versions left there is removed
    QFile::remove(dir + "/splash.png");
    CHECK(QFile::copy(g_source +
                          "/upstream/modorganizer_super/game_morrowind/src/splash.png",
                      dir + "/splash.png"));
    QFile::setPermissions(dir + "/splash.png",
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    MOSplash old(settings, dir, nullptr);
    CHECK(!QFile::exists(dir + "/splash.png"));
    old.close();
    QResource::unregisterResource(res + "/s.rcc");

    // a built-in one that can't be read: back to the (missing) path of the user's
    kit::write(res + "/splash.png", "not an image either");
    rcc.start("rcc", {"-binary", res + "/s.qrc", "-o", res + "/bad.rcc"});
    CHECK(rcc.waitForFinished(30000) && rcc.exitCode() == 0);
    CHECK(QResource::registerResource(res + "/bad.rcc"));
    kit::logLines().clear();
    MOSplash broken(settings, dir, nullptr);
    CHECK(kit::logHas("failed to load splash"));
    broken.close();
    QResource::unregisterResource(res + "/bad.rcc");
  }
  {
    const QString off = instance("nosplash", "use_splash=false\n");
    Settings settings(off + "/ModOrganizer.ini", false);
    MOSplash none(settings, off, nullptr);
    none.close();
  }
}

// ---------------------------------------------------------------- setup and run

void reset()
{
  app_fakes::calls.clear();
  app_fakes::bootstrapWorks = true;
  app_fakes::onMainWindow   = {};
  g_currentDir.clear();
  g_selectDir.clear();
  g_restart.clear();
  g_portable = false;
  g_hasAny   = true;
  g_logsWork = true;
  g_setupResults.clear();
  MOBase::log::getDefault().setLevel(MOBase::log::Debug);
  kit::logLines().clear();
}

void startFailures(MOApplication& app, MOMultiProcess& multi)
{
  kit::DialogCloser dialogs;
  app.resetForRestart();

  // a link before there is an instance waits; with no instance chosen, it is told
  reset();
  emit multi.messageSent("nxm://skyrim/mods/1/files/2?key=secret");
  emit multi.messageSent("moshortcut://:game");
  CHECK(waitFor([] {
    return kit::logHas("ignoring external message", false);
  }));
  CHECK(kit::logHas("keeping a link until the main window is open", false));
  CHECK(!kit::logHas("secret"));
  CHECK(app.setup(multi, false) == 1);
  CHECK(called("instances.select") == 1);
  CHECK(called("diagnostic application.setup.no_instance_selected") == 1);
  CHECK(dialogs.texts.size() == 1);
  CHECK(dialogs.texts[0].contains("Nexus link"));
  CHECK(app.setup(multi, false) == 1);  // told once
  CHECK(dialogs.texts.size() == 1);

  // the instance's folder is gone
  reset();
  g_currentDir = g_root + "/gone";
  CHECK(app.setup(multi, false) == 1);
  CHECK(dialogs.texts.back().contains("Choose"));
  g_hasAny = false;
  CHECK(app.setup(multi, false) == 1);
  CHECK(dialogs.texts.back().contains("Create an instance"));

  // another copy of MO2 takes over, made from the startup windows
  reset();
  g_currentDir = instance("handoff");
  g_selectDir  = g_currentDir;
  g_restart    = "C:/elsewhere/ModOrganizer.exe";
  CHECK(app.setup(multi, true) == RestartExitCode);
  CHECK(called("instances.select") == 1);
  CHECK(called("core.make") == 0);

  // no log folder
  reset();
  g_currentDir = instance("nologs");
  g_logsWork   = false;
  CHECK(app.setup(multi, false) == 1);
  CHECK(dialogs.texts.back().contains("log folder"));
  CHECK(called("instances.clearCurrent") == 1);

  // the core can't set up its folders
  app.resetForRestart();
  reset();
  g_currentDir              = instance("nofolders");
  app_fakes::bootstrapWorks = false;
  CHECK(app.setup(multi, false) == 1);
  CHECK(dialogs.texts.back().contains("data paths"));
  CHECK(called("plugins.make") == 0);

  // the instance can't be used: ask for another, or leave
  app.resetForRestart();
  reset();
  g_currentDir   = instance("another");
  g_setupResults = {SetupInstanceResults::TryAgain, SetupInstanceResults::SelectAnother};
  CHECK(app.setup(multi, false) == ReselectExitCode);
  CHECK(called("instances.setup") == 2);
  CHECK(called("instances.clearCurrent") == 1);
  app.resetForRestart();
  reset();
  g_currentDir   = instance("leave");
  g_setupResults = {SetupInstanceResults::Exit};
  CHECK(app.setup(multi, false) == 1);
  CHECK(called("core.game") == 0);
  app.resetForRestart();
}

void startThemes(MOApplication& app, MOMultiProcess& multi)
{
  writeSheets();
  const auto start = [&](const QByteArray& style, bool expectWritten = true) {
    app.resetForRestart();
    reset();
    g_currentDir =
        instance("theme", style.isEmpty() ? QByteArray() : "style=" + style + "\n");
    CHECK(app.setup(multi, false) == 0);
    return iniValue(g_currentDir, "Settings/style");
  };
  CHECK(start("") == "dark.qss");
  CHECK(kit::logHas("normalized interface style '<unset>'"));
  CHECK(start("light.QSS") == "Light.qss");
  CHECK(start("classic-refined-light.qss") == "Light.qss");
  CHECK(start("classic-refined-dark.qss") == "dark.qss");
  CHECK(start("DARK.qss") == "dark.qss");
  CHECK(start("Ember.qss") == "Ember.qss");
  CHECK(!kit::logHas("normalized interface style"));
  CHECK(app.styleSheet().contains("#F1E6D2", Qt::CaseInsensitive));
  // a missing Dark leaves Light, and the other way round
  QFile::remove(sheet("dark.qss"));
  CHECK(start("dark.qss") == "Light.qss");
  CHECK(start("Ember.qss") == "Light.qss");
  writeSheets();
  QFile::remove(sheet("Light.qss"));
  CHECK(start("Light.qss") == "dark.qss");
  QFile::remove(sheet("dark.qss"));
  CHECK(start("dark.qss") == "dark.qss");
  CHECK(kit::logHas("stylesheets are missing"));
  writeSheets();
}

void startAndRun(MOApplication& app, MOMultiProcess& multi, MOMultiProcess& second)
{
  writeSheets();
  app.resetForRestart();
  CHECK(called("log.clear") >= 1 && called("exit.reset") >= 1);
  CHECK(!app.property("revampedInstanceGame").isValid());

  // a start that works, in Tester mode, with an edition, a portable instance and more
  // usvfs logs than are kept
  reset();
  GlobalSettings::setTesterMode(true);
  const QString dir =
      instance("full", "style=dark.qss\n"
                       "[General]\ngame_edition=Steam\ngameName=Test Game\n");
  QStringList logs;
  for (int i = 0; i < 8; ++i) {
    logs << QString("%1/logs/usvfs-%2.log").arg(dir).arg(i);
    kit::write(logs.back());
  }
  g_currentDir = dir;
  g_portable   = true;
  {
    const Locked held(logs[0]);
    CHECK(app.setup(multi, false) == 0);
  }
  CHECK(QFile::exists(logs[0]));
  CHECK(!QFile::exists(logs[1]) && !QFile::exists(logs[2]));
  CHECK(QFile::exists(logs[3]) && QFile::exists(logs[7]));
  CHECK(kit::logHas("failed to remove old usvfs log", false));
  CHECK(kit::logHas("this is a portable instance", false));
  CHECK(kit::logHas("variant Steam", false));
  CHECK(app.property("dataPath").toString() == dir);
  CHECK(app.property("revampedInstanceGame").toString() == "Test Game");
  CHECK(app.property("revampedTesterMode").toBool());
  CHECK(app.property("revampedTesterDir").toString() == TesterEvents::directory());
  CHECK(kit::read(TesterEvents::eventsFile()).contains("instance.open"));
  CHECK(kit::read(TesterEvents::eventsFile()).contains("Steam, portable instance"));
  const QStringList order = {"nexus.make",     "core.make",          "core.bootstrap",
                             "plugins.make",   "plugins.load",       "instances.setup",
                             "sanity.paths",   "core.game Test Game", "core.defaultProfile",
                             "categories.load", "core.executables",  "core.mods",
                             "core.profile Main"};
  int at = -1;
  for (const auto& step : order) {
    const int found = app_fakes::calls.indexOf(step, at + 1);
    CHECK(found > at);
    at = found;
  }
  CHECK(&app.core() != nullptr);
  CHECK(called("uitrace.install") == 1);

  // a DLL loaded afterwards is checked
  CHECK(::LoadLibraryW(L"msimg32.dll") != nullptr);
  CHECK(waitFor([] {
    return called("sanity.module") > 0;
  }));

  // a second MO2 (started with --multiple) leaves the old logs, a global instance with
  // no edition
  GlobalSettings::setTesterMode(false);
  app.resetForRestart();
  reset();
  g_currentDir = instance("second", "style=dark.qss\n");
  for (int i = 0; i < 8; ++i) {
    kit::write(QString("%1/logs/usvfs-%2.log").arg(g_currentDir).arg(i));
  }
  CHECK(second.secondary());
  CHECK(app.setup(second, false) == 0);
  CHECK(kit::logHas("--multiple was given"));
  CHECK(QDir(g_currentDir + "/logs").entryList({"usvfs*"}, QDir::Files).size() == 8);
  TesterEvents::setActive(true);
  app.resetForRestart();
  reset();
  GlobalSettings::setTesterMode(true);
  TesterEvents::resetCountsForTest();
  g_currentDir = instance("shared", "style=dark.qss\n");
  CHECK(app.setup(multi, false) == 0);
  CHECK(kit::read(TesterEvents::eventsFile()).contains("global instance"));
  GlobalSettings::setTesterMode(false);
  TesterEvents::setActive(false);
}

void run(MOApplication& app, MOMultiProcess& multi)
{
  writeSheets();
  // each start: an instance with this ini, the theme question answered with `answer`
  const auto start = [&](const QByteArray& ini,
                         std::optional<FluentChoices::Theme> answer) {
    app.resetForRestart();
    reset();
    g_currentDir  = instance("run", ini);
    g_themeAnswer = answer;
    g_themeOffered.reset();
    CHECK(app.setup(multi, false) == 0);
    app_fakes::onMainWindow = [](MainWindow* w) {
      QTimer::singleShot(150, w, [] {
        QCoreApplication::exit(7);
      });
    };
    CHECK(app.run(multi) == 7);
    CHECK(called("window.destroy") == 1);
    CHECK(app_fakes::topLevel == nullptr);
  };
  using Theme = FluentChoices::Theme;

  // the first run asks for a theme; Light is taken
  start("style=dark.qss\n", Theme::Light);
  CHECK(g_themeOffered == Theme::Dark);
  CHECK(iniValue(g_currentDir, "Settings/style") == "Light.qss");
  CHECK(iniValue(g_currentDir, "Settings/revamped_theme_choice_prompt_completed") ==
        "true");
  CHECK(app.styleSheet().contains("Light.qss"));
  CHECK(called("nexus.check") == 1);

  // OLED Black from Light, then the window closed on a question: nothing changes
  start("style=Light.qss\n", Theme::OledBlack);
  CHECK(g_themeOffered == Theme::Light);
  CHECK(app.property("revampedOled").toBool());
  const QString oledSheet = app.styleSheet();
  CHECK(!oledSheet.isEmpty() && !oledSheet.startsWith("file:"));
  CHECK(kit::logHas("theme OLED Black on top of"));
  CHECK(iniValue(g_currentDir, "Settings/style") == "dark.qss");
  // the same instance asked again, with OLED Black as it is
  const QString oledIni = g_currentDir + "/ModOrganizer.ini";
  QSettings(oledIni, QSettings::IniFormat)
      .setValue("Settings/revamped_theme_choice_prompt_completed", false);
  app.resetForRestart();
  reset();
  g_currentDir  = QFileInfo(oledIni).absolutePath();
  g_themeAnswer = {};
  CHECK(app.setup(multi, false) == 0);
  {
    const Locked base(sheet("dark.qss"));
    update(app, sheet("dark.qss"));
    CHECK(kit::logHas("for OLED Black"));
  }
  app_fakes::onMainWindow = [](MainWindow* w) {
    QTimer::singleShot(100, w, [w] {
      emit w->styleChanged("Light.qss");
      QTimer::singleShot(100, w, [] {
        QCoreApplication::exit(7);
      });
    });
  };
  CHECK(app.run(multi) == 7);
  CHECK(g_themeOffered == Theme::OledBlack);
  CHECK(app.styleSheet().contains("Light.qss"));

  // an ini that can't be written is logged
  app.resetForRestart();
  reset();
  g_currentDir  = instance("readonly", "style=dark.qss\n");
  g_themeAnswer = Theme::Dark;
  CHECK(app.setup(multi, false) == 0);
  const QString ini = g_currentDir + "/ModOrganizer.ini";
  ::SetFileAttributesW(ini.toStdWString().c_str(), FILE_ATTRIBUTE_READONLY);
  app_fakes::onMainWindow = [](MainWindow* w) {
    QTimer::singleShot(100, w, [] {
      QCoreApplication::exit(7);
    });
  };
  app.setStyleFile("");  // the style isn't applied any more: run() applies it
  CHECK(app.run(multi) == 7);
  CHECK(app.styleSheet().contains("dark.qss"));
  CHECK(kit::logHas("failed to save the initial Revamped theme choice"));
  app.resetForRestart();
  ::SetFileAttributesW(ini.toStdWString().c_str(), FILE_ATTRIBUTE_NORMAL);

  // links that came before the window are taken once it is open
  reset();
  emit multi.messageSent("nxm://game/mods/5/files/6");
  pump();
  g_currentDir = instance("links", "style=dark.qss\n"
                                   "revamped_theme_choice_prompt_completed=true\n");
  CHECK(app.setup(multi, false) == 0);
  app_fakes::onMainWindow = [](MainWindow* w) {
    QTimer::singleShot(150, w, [] {
      QCoreApplication::exit(0);
    });
  };
  CHECK(app.run(multi) == 0);
  CHECK(called("core.nxm nxm://game/mods/5/files/6") == 1);
  CHECK(called("theme.ask") == 0);
}

void messages(MOApplication& app, MOMultiProcess& multi)
{
  kit::DialogCloser dialogs;
  app.resetForRestart();
  reset();
  g_currentDir = instance("messages", "style=dark.qss\n");
  CHECK(app.setup(multi, false) == 0);
  const auto send = [&](const QString& message) {
    app_fakes::calls.clear();
    emit multi.messageSent(message);
    pump(60);
  };

  send("moshortcut://:The Game");
  CHECK(called("runner.shortcut moshortcut://:The Game") == 1);
  CHECK(called("runner.wait 1") == 1 && called("runner.run") == 1);
  app_fakes::runThrows = true;
  send("moshortcut://x:Tool");
  CHECK(called("runner.run") == 1);
  CHECK(dialogs.texts.empty());
  app_fakes::runThrows = false;
  send("moshortcut://");
  CHECK(called("runner.") == 0);
  send("nxm://game/mods/1/files/2?key=secret");
  CHECK(called("core.nxm") == 1);
  send("C:/lists/List.wabbajack");
  CHECK(called("core.wabbajack C:/lists/List.wabbajack") == 1);

  // a command line
  app_fakes::processResult = 0;
  send("something --help");
  CHECK(called("cl.process") == 1 && called("cl.postOrganizer") == 0);
  app_fakes::processResult.reset();
  send("run x");
  CHECK(called("cl.postOrganizer") == 1);

  // for another instance, or profile: told, not run
  g_currentDir = {};
  app_fakes::messageInstance = "Other";
  send("-i Other");
  CHECK(called("cl.postOrganizer") == 0);
  CHECK(dialogs.texts.back().contains("instance 'Other'"));
  g_currentDir = g_root + "/messages";
  send("-i Other");
  CHECK(dialogs.texts.back().contains("Shown name"));
  for (const char* name : {"CLI-NAME", "Identifier-name", "shown NAME"}) {
    app_fakes::messageInstance = name;
    send("-i");
    CHECK(called("cl.postOrganizer") == 1);
  }
  app_fakes::messageProfile = "Other profile";
  send("-p");
  CHECK(called("cl.postOrganizer") == 0);
  CHECK(dialogs.texts.back().contains("profile 'Other profile'"));
  app_fakes::messageProfile = "Default";
  send("-p");
  CHECK(called("cl.postOrganizer") == 1);
  app_fakes::messageInstance.reset();
  app_fakes::messageProfile.reset();
  app.resetForRestart();
}
}  // namespace

// the environment report of a program Windows runs in compatibility mode: a start of
// this program under a compatibility layer, which exits with 3 when its report says so
int compatibilityChild(int argc, char** argv)
{
  GlobalSettings::setApplicationDirectory(
      QFileInfo(QString::fromLocal8Bit(argv[2])).absolutePath());
  QApplication app(argc, argv);
  kit::captureLog("compat");
  Settings settings(QString::fromLocal8Bit(argv[2]), false);
  env::Environment().dump(settings);
  return kit::logHas("MO seems to be running in compatibility mode") ? 3 : 4;
}

void compatibilityReport()
{
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("__COMPAT_LAYER", "WIN7RTM");
  kit::write(g_root + "/compat/portable.txt");
  QProcess child;
  child.setProcessEnvironment(environment);
  child.start(QCoreApplication::applicationFilePath(),
              {"--compat-dump", g_root + "/compat/ModOrganizer.ini"});
  CHECK(child.waitForFinished(60000));
  // 4 where Windows doesn't apply the layer
  CHECK(child.exitCode() == 3 || child.exitCode() == 4);
  std::printf("compatibility report: exit %d\n", child.exitCode());
}

int main(int argc, char** argv)
{
  if (argc == 3 && std::strcmp(argv[1], "--compat-dump") == 0) {
    return compatibilityChild(argc, argv);
  }
  kit::redirect(argc, argv);
  // read once, at the first event
  qputenv("MO2_REVAMPED_PERF", "1");
  QStandardPaths::setTestModeEnabled(true);
  wchar_t exe[MAX_PATH * 2] = {};
  ::GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
  g_app = QFileInfo(QString::fromWCharArray(exe)).absolutePath();
  // "--out <log> <the repository's source folder>"
  g_source = QString::fromLocal8Bit(argc > 3 ? argv[3] : "");
  g_root   = kit::scratch("moapplication");
  g_styles = g_app + "/stylesheets";
  // a user theme writes its images into the temp folder and removes older ones there: a temp
  // folder of the test's own, so a real MO2's images stay
  const QByteArray temp = QDir::toNativeSeparators(g_root + "/temp").toLocal8Bit();
  QDir().mkpath(g_root + "/temp");
  qputenv("TMP", temp);
  qputenv("TEMP", temp);
  const QString global = g_root + "/global";
  kit::write(global + "/portable.txt");
  GlobalSettings::setApplicationDirectory(global);
  QDir().mkpath(g_root + "/instances");
  writeSheets();

  MOApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("moapplication_test");

  construction(app);
  styleFiles(app);
  helpers(app);
  proxyStyle();
  events(app);
  displayChange();
  focusRing();
  selection();
  performanceLog();
  splash();
  compatibilityReport();
  {
    MOMultiProcess multi(false);
    CHECK(!multi.ephemeral());
    MOMultiProcess second(true);
    app.firstTimeSetup(multi);
    CHECK(app.property("revampedDark").toBool());
    startFailures(app, multi);
    startThemes(app, multi);
    startAndRun(app, multi, second);
    run(app, multi);
    messages(app, multi);
  }

  QDir(g_styles).removeRecursively();
  return kit::finish("moapplication_test");
}
