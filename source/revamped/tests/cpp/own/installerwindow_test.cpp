// MO2 Revamped: tests for the installer's Qt window (installer/qtui/main.cpp) (not shipped): the
// pages of every task, the checks before a task, the questions it asks, the request it writes, the
// engine's events and result, the language, the theme and what happens when the window closes.
// main.cpp is part of this source (private members are reached with "#define private public";
// main() is renamed so the test can start it in a child). The setup engine is a stand-in: a copy of
// this exe that answers the engine's commands (--translations, --installations, --inspect,
// --migration-data, --backend, --launch, --open-path, --open-url) from the files of the folder
// MO2R_FAKE_HOST_DIR, and logs every call there. Nothing is installed, nothing in the registry or
// in Program Files is touched (ProgramFiles points to a temp folder), every folder is under the
// test's own temp folder. The questions the window asks are answered by a timer that clicks its
// buttons. Runs on a private desktop (coverage.ps1).
// Build and run: coverage.ps1 -Only own -OnlyTests installerwindow_test
#include "testkit.h"

#include <QAbstractButton>
#include <QApplication>
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QEasingCurve>
#include <QEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialog>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStyle>
#include <QStyleOptionButton>
#include <QTimer>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#include <cmath>
#include <functional>
#include <memory>
#include <QDesktopServices>
#include <QStyleHints>
#include <QUrl>
#include <windows.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <QVariantAnimation>
#include <QVector>
#include <QWidget>
#include <QtMath>
#include <utility>

#include <QElapsedTimer>
#include <deque>
#include <thread>

// Override only this one read in the included setup source. The desktop's
// animation setting and Qt's own calls are never changed by this test.
static int scriptedAnimations = -1;
static BOOL WINAPI setupTestParameters(UINT action, UINT param, PVOID data, UINT flags)
{
  if (action == SPI_GETCLIENTAREAANIMATION && scriptedAnimations >= 0 && data) {
    *static_cast<BOOL*>(data) = scriptedAnimations ? TRUE : FALSE;
    return TRUE;
  }
  return ::SystemParametersInfoW(action, param, data, flags);
}

#define SystemParametersInfoW setupTestParameters
#define private public
#define main qtui_main
#include "main.cpp"
#undef main
#undef private
#undef SystemParametersInfoW

namespace
{
QString hostDir;   // the stand-in engine's scripts and call log
QString workDir;   // everything the tests create
QString exePath;

// ---- the stand-in engine ---------------------------------------------------------------

QByteArray scriptBytes(const QString& name)
{
  QFile f(hostDir + "/" + name);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void putFile(const QString& path, const QByteArray& data)
{
  QFile f(path);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(data);
  }
}

bool isEngineCommand(const QString& a)
{
  static const QStringList commands = {"--translations", "--installations", "--inspect",
                                       "--migration-data", "--backend", "--launch",
                                       "--open-path", "--open-url"};
  return commands.contains(a);
}

int fakeEngine(const QStringList& a)
{
  hostDir = qEnvironmentVariable("MO2R_FAKE_HOST_DIR");
  {
    QFile log(hostDir + "/calls.log");
    if (log.open(QIODevice::WriteOnly | QIODevice::Append)) {
      log.write(a.join(" | ").toUtf8() + "\n");
    }
  }
  const auto sleepFile = [&](const QString& name) {
    const int ms = scriptBytes(name).trimmed().toInt();
    if (ms > 0) {
      Sleep(static_cast<DWORD>(ms));
    }
  };
  const QString command = a.value(0);
  if (command == "--translations") {
    putFile(a.value(2), scriptBytes("translations.json"));
  } else if (command == "--installations") {
    sleepFile("sleep.installations");
    putFile(a.value(1), scriptBytes("installations.json"));
  } else if (command == "--inspect") {
    if (a.value(1).contains("hang")) {
      sleepFile("sleep.inspect");
    }
    const QJsonObject all = QJsonDocument::fromJson(scriptBytes("inspect.json")).object();
    const QString key     = QDir::toNativeSeparators(QDir::cleanPath(a.value(1))).toLower();
    QJsonObject found;
    for (auto it = all.begin(); it != all.end(); ++it) {
      if (QDir::toNativeSeparators(QDir::cleanPath(it.key())).toLower() == key) {
        found = it.value().toObject();
      }
    }
    if (found.isEmpty() && all.contains("*")) {
      found = all.value("*").toObject();
    }
    if (!found.isEmpty()) {
      putFile(a.value(2), QJsonDocument(found).toJson());
    }
  } else if (command == "--migration-data") {
    putFile(a.value(3), scriptBytes("migration.json"));
  } else if (command == "--backend") {
    const QByteArray approved = kit::read(a.value(1));
    if (approved.isEmpty() || a.size() != 6 ||
        QCryptographicHash::hash(approved, QCryptographicHash::Sha256).toHex() !=
            a.value(5).toLatin1()) {
      return 1;
    }
    putFile(hostDir + "/last-request.json", approved);
    const QJsonObject script = QJsonDocument::fromJson(scriptBytes("backend.json")).object();
    QByteArray events;
    for (const QJsonValue& line : script.value("events").toArray()) {
      events += line.toString().toUtf8() + "\n";
    }
    putFile(a.value(2), events);
    Sleep(static_cast<DWORD>(script.value("sleep").toInt(0)));
    if (script.contains("result")) {
      putFile(a.value(3), QJsonDocument(script.value("result").toObject()).toJson());
    }
    return script.value("exit").toInt(0);
  } else if (command == "--launch") {
    sleepFile("sleep.launch");
    return scriptBytes("launch.exit").trimmed().toInt();
  }
  return 0;
}

void script(const QString& name, const QJsonObject& value)
{
  putFile(hostDir + "/" + name, QJsonDocument(value).toJson());
}

void scriptText(const QString& name, const QByteArray& text)
{
  putFile(hostDir + "/" + name, text);
}

void clearScripts()
{
  for (const QFileInfo& f : QDir(hostDir).entryInfoList(QDir::Files)) {
    QFile::remove(f.absoluteFilePath());
  }
}

QString calls()
{
  return QString::fromUtf8(kit::read(hostDir + "/calls.log"));
}

QJsonObject lastRequest()
{
  return QJsonDocument::fromJson(kit::read(hostDir + "/last-request.json")).object();
}

// ---- driving the window ------------------------------------------------------------------

void pump(int ms)
{
  QElapsedTimer t;
  t.start();
  while (t.elapsed() < ms) {
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    Sleep(5);
  }
}

bool waitUntil(const std::function<bool()>& done, int ms = 10000)
{
  QElapsedTimer t;
  t.start();
  while (!done() && t.elapsed() < ms) {
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    Sleep(5);
  }
  return done();
}

struct Seen
{
  QString title;
  QString body;
};

std::vector<Seen> dialogs;
std::deque<bool> answers;
std::function<void()> beforeAnswer;
bool defaultAnswer = true;
QString folderToPick;   // what a folder dialog picks; empty: it is cancelled
int foldersShown = 0;

void pilotTick()
{
  QWidget* w = QApplication::activeModalWidget();
  if (w == nullptr) {
    return;
  }
  if (auto* folder = qobject_cast<QFileDialog*>(w)) {
    ++foldersShown;
    if (folderToPick.isEmpty()) {
      folder->reject();
    } else {
      folder->selectFile(folderToPick);
      QMetaObject::invokeMethod(folder, "accept");
    }
    return;
  }
  if (auto* box = qobject_cast<QMessageBox*>(w)) {
    box->accept();
    return;
  }
  if (w->objectName() != "contentDialog") {
    return;
  }
  Seen seen;
  seen.title = w->windowTitle();
  if (auto* text = w->findChild<QLabel*>("contentText")) {
    seen.body = text->text();
  }
  dialogs.push_back(seen);
  if (beforeAnswer) {
    auto callback = std::move(beforeAnswer);
    beforeAnswer = {};
    callback();
  }
  bool accept = defaultAnswer;
  if (!answers.empty()) {
    accept = answers.front();
    answers.pop_front();
  }
  const auto buttons = w->findChildren<QPushButton*>();
  if (buttons.isEmpty()) {
    return;
  }
  (accept || buttons.size() < 2 ? buttons.first() : buttons.at(1))->click();
}

bool asked(const QString& title)
{
  for (const Seen& d : dialogs) {
    if (d.title == title) {
      return true;
    }
  }
  return false;
}

QString bodyOf(const QString& title)
{
  for (auto it = dialogs.rbegin(); it != dialogs.rend(); ++it) {
    if (it->title == title) {
      return it->body;
    }
  }
  return QString();
}

bool bodyHas(const QString& title, const QString& text)
{
  return bodyOf(title).contains(text);
}

using Window = std::unique_ptr<SetupWindow>;

Window make(const QString& language = "es", const QString& fixedMode = QString(),
            const QString& fixedTarget = QString(), bool isolated = false,
            const QString& theme = "dark", const QString& host = QString())
{
  Window w(new SetupWindow(host.isEmpty() ? exePath : host, language, fixedMode, fixedTarget,
                           isolated, theme));
  w->show();
  pump(60);
  return w;
}

// the page's work done: nothing pending, nothing asking
bool idle(SetupWindow& w)
{
  return !w.busy_ && !w.asking_ && !w.waiting_;
}

void settle(SetupWindow& w)
{
  waitUntil([&] { return idle(w); });
  pump(30);
}

void click(SetupWindow& w, QAbstractButton* button)
{
  Q_UNUSED(w);
  button->click();
}

// the main button: validation, question, task, until the window is idle again
void run(SetupWindow& w)
{
  w.actionButton_->click();
  waitUntil([&] { return idle(w); });
  pump(30);
}

QString newFolder(const QString& name)
{
  const QString path = workDir + "/" + name;
  QDir().mkpath(path);
  return QDir::toNativeSeparators(path);
}

QString freshPath(const QString& name)
{
  const QString path = workDir + "/" + name;
  QDir(path).removeRecursively();
  return QDir::toNativeSeparators(path);
}

// a folder holding a (fake) ModOrganizer.exe
QString installation(const QString& name)
{
  const QString path = newFolder(name);
  kit::write(path + "/ModOrganizer.exe", "MZ");
  return path;
}

void setTarget(SetupWindow& w, const QString& path)
{
  w.target_->setText(path);
  w.inspectTimer_ ? w.inspectTimer_->stop() : void();
}

QJsonObject recognized(const QString& kind = "portable")
{
  return QJsonObject{{"recognized", true}, {"kind", kind}, {"compatibleVersion", true},
                     {"pendingRestore", true}, {"validBackup", true},
                     {"globalDataPath", "C:\\Users\\test\\AppData\\Local\\MO2 Revamped"}};
}

void inspectAnswers(const QJsonObject& byDefault)
{
  script("inspect.json", QJsonObject{{"*", byDefault}});
}

QJsonObject backendResult(bool success, const QString& message = "Done", const QString& launch = QString(),
                          const QString& details = QString(), bool warnings = false)
{
  return QJsonObject{{"success", success}, {"message", message}, {"launchPath", launch},
                     {"details", details}, {"warnings", warnings}, {"logPath", workDir + "/engine.log"}};
}

void backend(const QJsonObject& result, int sleepMs = 250, int exit = 0,
             const QStringList& events = {})
{
  QJsonArray lines;
  for (const QString& e : events) {
    lines.append(e);
  }
  script("backend.json", QJsonObject{{"events", lines}, {"result", result}, {"sleep", sleepMs}, {"exit", exit}});
}

const QStringList progressEvents = {
    R"({"type":"progress","percent":10,"message":"Copying files"})",
    R"({"type":"progress","percent":20,"message":"Copying files"})",
    R"({"type":"progress","percent":5,"message":""})",
    R"({"type":"note","percent":99,"message":"ignored"})",
    "not json",
    R"({"type":"progress","percent":70,"message":"Almost there"})"};

void check(SetupWindow& w, const QString& key, bool on)
{
  if (w.checks_.contains(key)) {
    w.checks_.value(key)->setChecked(on);
  }
}

void shortcuts(SetupWindow& w, Qt::Key key)
{
  for (QShortcut* s : w.findChildren<QShortcut*>()) {
    if (s->key() == QKeySequence(key)) {
      emit s->activated();
    }
  }
}

// ---- the pages and the shell -------------------------------------------------------------

void testSetupMotion()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  scriptedAnimations = 0;
  auto w = make();
  CHECK(!w->scroll_->widget()->graphicsEffect());
  w->setMode(2, true);
  CHECK(w->mode_ == 2 && !w->scroll_->widget()->graphicsEffect());
  w->languageMenu_->aboutToShow();
  CHECK(w->languageMenu_->windowOpacity() == 1.0);
  TaskCard card(2, "folder", makeTheme(true));
  card.setChecked(true);
  CHECK(card.check_ == 1.0 && card.checkAnimation_->state() == QAbstractAnimation::Stopped);
  QEnterEvent in(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
  QApplication::sendEvent(&card, &in);
  CHECK(card.hover_ == 1.0 && card.hoverAnimation_->state() == QAbstractAnimation::Stopped);
  fadeIn(w->progressCard_, 220);
  CHECK(!w->progressCard_->graphicsEffect());
  w->animateProgress(45);
  w->animateProgress(12);
  CHECK(w->progress_->value() == 450 && w->progressTarget_ == 450);
  CHECK(w->progressAnimation_->state() == QAbstractAnimation::Stopped);

  // The next normal change fades. Repeated changes immediately show the
  // requested page, even when the immediately preceding fade was skipped.
  scriptedAnimations = 1;
  pump(250);
  w->setMode(4, true);
  CHECK(w->mode_ == 4 && w->scroll_->widget()->graphicsEffect());
  w->setMode(5, true);
  CHECK(w->mode_ == 5 && !w->scroll_->widget()->graphicsEffect());
  w->setMode(0, true);
  CHECK(w->mode_ == 0 && !w->scroll_->widget()->graphicsEffect());
  w->languageMenu_->aboutToShow();
  scriptedAnimations = 0;
  w->languageMenu_->aboutToShow();
  CHECK(w->languageMenu_->windowOpacity() == 1.0);

  // A fast success must be complete before the next animation frame.
  scriptedAnimations = 1;
  w->eventsPath_ = workDir + "/motion-events.jsonl";
  w->resultPath_ = workDir + "/motion-result.json";
  putFile(w->eventsPath_, QByteArray());
  putFile(w->resultPath_, QJsonDocument(backendResult(true)).toJson());
  w->closeWhenDone_ = false;
  w->progressCard_->show();
  fadeIn(w->progressCard_, 220);
  w->animateProgress(65);
  CHECK(w->progressAnimation_->state() == QAbstractAnimation::Running);
  w->completeOperation(0, true);
  CHECK(w->hasCompleted_ && !w->progressCard_->graphicsEffect());
  CHECK(w->progressAnimation_->state() == QAbstractAnimation::Stopped);
  CHECK(w->progressTarget_ == 1000 && w->progress_->value() == 1000);
  scriptedAnimations = -1;
}

void testShell()
{
  clearScripts();
  script("translations.json", QJsonObject{{"Cerrar", "Close"}, {"Instalar", "Install"}});
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  auto w = make("en");
  CHECK(w->closeButton_->text() == "Close");
  CHECK(w->taskTiles_.size() == 5);
  CHECK(w->mode_ == 0 && w->target_ != nullptr);
  CHECK(w->target_->text() == "C:\\MO2 Revamped");
  CHECK(w->grab().width() > 100);
  // Work area of a 1366 x 768 display at 150%, allowing for the native frame.
  const QSize original = w->size();
  w->resize(871, 424);
  pump(60);
  CHECK(w->height() <= 424);
  CHECK(!w->sideHint_->isVisible());
  for (auto* control : {w->closeButton_, w->actionButton_}) {
    CHECK(w->rect().contains(QRect(control->mapTo(w.get(), QPoint()), control->size())));
  }
  // Reserve the taskbar and native frame at 175% and 200% on 1366 x 768.
  for (const QSize size : {QSize(741, 351), QSize(643, 296)}) {
    w->resize(size);
    pump(60);
    CHECK(w->size() == size);
    CHECK(w->taskButton_->isVisible() && !w->sidebar_->isVisible());
    const auto choices = w->taskButton_->menu()->actions();
    CHECK(choices.size() == w->taskTiles_.size());
    for (int i = 0; i < choices.size(); ++i) {
      choices[i]->trigger();
      pump(60);
      CHECK(choices[i]->isChecked() && w->mode_ == w->taskTiles_[i]->mode());
      for (auto* control : {w->closeButton_, w->actionButton_}) {
        CHECK(w->rect().contains(QRect(control->mapTo(w.get(), QPoint()), control->size())));
      }
    }
    choices.first()->trigger();
    pump(60);
  }
  w->resize(original.expandedTo(QSize(900, 600)));
  pump(60);
  CHECK(w->sideHint_->isVisible());
  CHECK(!w->taskButton_->isVisible() && w->sidebar_->isVisible());
  CHECK(w->mode_ == 0 && w->taskTiles_.first()->isChecked());
  w->resize(original);

  for (TaskCard* tile : w->taskTiles_) {
    QEnterEvent in(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
    QApplication::sendEvent(tile, &in);
    QEvent out(QEvent::Leave);
    QApplication::sendEvent(tile, &out);
  }
  pump(250);
  for (int mode : {2, 3, 4, 5, 0}) {
    w->taskTiles_.at(0)->setFocus();
    for (TaskCard* tile : w->taskTiles_) {
      if (tile->mode() == mode) {
        tile->click();
        tile->click();   // the card already chosen stays chosen
      }
    }
    pump(60);
    CHECK(w->mode_ == mode);
    CHECK(w->grab().width() > 100);
    CHECK(!w->actionButton_->text().isEmpty());
  }
  // the brand mark without its image, a task card, a card with a description, the
  // installations asked for before the search found them
  {
    BrandMark mark;
    mark.image_ = QPixmap();
    CHECK(mark.grab().width() == 46);
  }
  CHECK(w->taskTiles_.at(0)->grab().width() > 10);
  QFrame* described = w->card("Title", "A description");
  CHECK(described->findChildren<QLabel*>().size() == 2);
  delete described;
  const QString listed = installation("listed-install");
  script("installations.json", QJsonObject{{"paths", QJsonArray{listed}}});
  w->registeredLoaded_ = false;
  w->registered_.clear();
  CHECK(w->installCandidates().contains(listed));
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});

  // another language: the engine's translations again, the page rebuilt
  script("translations.json", QJsonObject{{"Cerrar", "Fermer"}});
  QAction* french = nullptr;
  for (QAction* a : w->languageMenu_->actions()) {
    if (a->data().toString() == "fr") {
      french = a;
    }
  }
  CHECK(french != nullptr);
  french->trigger();
  CHECK(w->waiting_);
  waitUntil([&] { return !w->waiting_; });
  CHECK(w->language_ == "fr" && w->closeButton_->text() == "Fermer");
  french->trigger();   // the same language: nothing
  for (QAction* a : w->languageMenu_->actions()) {
    if (a->data().toString() == "es") {
      w->busy_ = true;
      a->trigger();      // not while a task runs
      w->busy_ = false;
    }
  }
  CHECK(w->language_ == "fr");
  w->languageMenu_->aboutToShow();
  w->languageMenu_->popup(QPoint(0, 0));
  pump(200);
  w->languageMenu_->hide();

  // the footer's button to the releases, the folder dialog
  w->whatsNewButton_->show();
  w->whatsNewButton_->click();
  CHECK(waitUntil([] { return calls().contains("--open-url"); }));

  // shortcuts: Enter on a focused button presses it, Esc closes
  w->setMode(0, true);
  answers = {false};
  shortcuts(*w, Qt::Key_Return);
  pump(100);
  answers.clear();
  w->activateWindow();
  QApplication::setActiveWindow(w.get());
  pump(100);
  w->taskTiles_.at(0)->setFocus();
  pump(30);
  shortcuts(*w, Qt::Key_Return);   // Enter presses the card that has the focus
  pump(50);
  w->closeButton_->setFocus();
  pump(30);
  w->busy_ = true;
  shortcuts(*w, Qt::Key_Enter);
  shortcuts(*w, Qt::Key_Escape);
  w->busy_ = false;
  CHECK(w->isVisible());

  // the theme follows the system unless a theme was given; a change redraws the page
  auto themed = make("es", QString(), QString(), false, QString());
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
  pump(150);
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
  pump(150);
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
  pump(100);
  themed->busy_ = true;
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
  pump(100);
  themed->busy_ = false;
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
  auto fixedTheme = make("es", QString(), QString(), false, "light");
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
  pump(100);
  QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
  CHECK(!fixedTheme->theme_.dark);

  // Esc closes a window that has nothing running
  w->setMode(0, true);
  shortcuts(*w, Qt::Key_Escape);
  pump(60);
  CHECK(!w->isVisible());
}

// the installer's texts by language: those built in InstallerText.cs, the others in
// texts\\*.json
QMap<QString, QJsonObject> everyLanguage()
{
  const QDir installer(QFileInfo(QString::fromUtf8(__FILE__)).path() + "/../../../installer");
  QMap<QString, QJsonObject> all;
  const QStringList builtIn{"es", "en", "fr", "de", "it", "pt-BR"};
  static const QRegularExpression literal(R"re("((?:[^"\\]|\\.)*)")re");
  const QString source = QString::fromUtf8(kit::read(installer.filePath("InstallerText.cs")));
  for (const QString& line : source.split('\n')) {
    if (!line.trimmed().startsWith("add(\"")) {
      continue;
    }
    QStringList texts;
    for (auto it = literal.globalMatch(line); it.hasNext();) {
      texts << it.next().captured(1).replace("\\n", "\n").replace("\\\"", "\"").replace("\\\\", "\\");
    }
    for (int i = 0; texts.size() == builtIn.size() && i < builtIn.size(); ++i) {
      all[builtIn[i]].insert(texts[0], texts[i]);
    }
  }
  for (const QFileInfo& f : QDir(installer.filePath("texts")).entryInfoList({"*.json"})) {
    all.insert(f.completeBaseName(), QJsonDocument::fromJson(kit::read(f.filePath())).object());
  }
  return all;
}

// the texts of the window that don't fit where they are
QStringList cutTexts(SetupWindow& w)
{
  QStringList cut;
  // the page scrolls down only: what is wider than its view can't be reached
  if (w.scroll_->widget()->width() > w.scroll_->viewport()->width()) {
    cut << "the page itself";
  }
  for (QLabel* label : w.findChildren<QLabel*>()) {
    if (!label->isVisible() || label->text().isEmpty() || label->contentsRect().isEmpty()) {
      continue;
    }
    const bool fits = label->wordWrap() ? label->heightForWidth(label->width()) <= label->height() + 1
                                        : label->sizeHint().width() <= label->width() + 1;
    if (!fits) {
      cut << label->text();
    }
  }
  for (QAbstractButton* button : w.findChildren<QAbstractButton*>()) {
    if (!button->isVisible() || button->text().isEmpty()) {
      continue;
    }
    bool fits = button->sizeHint().width() <= button->width() + 1;
    if (dynamic_cast<TaskCard*>(button) != nullptr) {
      // as its paintEvent() draws it
      QFont font = button->font();
      font.setWeight(QFont::DemiBold);
      const QRect room(0, 0, button->width() - 73, button->height() - 9);
      const QRect used = QFontMetrics(font).boundingRect(room, Qt::AlignLeft | Qt::TextWordWrap, button->text());
      fits             = used.width() <= room.width() && used.height() <= room.height();
    }
    if (!fits) {
      cut << button->text();
    }
  }
  return cut;
}

// every page in every language, at the smallest size the window can have. With
// MO2R_INSTALLER_SHOTS a picture of each is kept in that folder
void testTextsFit()
{
  const QString shots = qEnvironmentVariable("MO2R_INSTALLER_SHOTS");
  const auto all      = everyLanguage();
  CHECK(all.size() == languages().size());
  for (auto it = all.begin(); it != all.end(); ++it) {
    clearScripts();
    script("translations.json", it.value());
    script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
    CHECK(it.value().size() > 100);
    auto w = make(it.key());
    for (const QSize& size : {QSize(1080, 760), w->minimumSize()}) {
      w->resize(size);
      for (int mode : {2, 3, 4, 5, 0}) {
        w->setMode(mode, true);
        pump(60);
        CHECK(w->size() == size);
        CHECK(w->scroll_->widget()->width() <= w->scroll_->viewport()->width());
        const QStringList cut = cutTexts(*w);
        kit::check(cut.isEmpty(), (it.key() + " page " + QString::number(mode) + " at " + QString::number(size.width()) +
                                   ", cut: " + cut.join(" | ")).toUtf8().constData(), __LINE__);
        if (!shots.isEmpty()) {
          w->grab().save(QString("%1/%2-%3-%4.png").arg(shots, it.key()).arg(size.width()).arg(mode));
        }
      }
    }
  }
}

void testIsolatedAndFixed()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  {
    auto w = make("es", QString(), QString(), true);
    CHECK(w->mode_ == 1 && w->taskTiles_.size() == 4);
    CHECK(w->target_->text().contains("Elden Ring"));
    for (int mode : {2, 4, 5, 1}) {
      w->setMode(mode);
      pump(30);
      CHECK(w->mode_ == mode);
    }
    w->setMode(7, false);   // not one of the tasks: the uninstall page
    pump(30);
  }
  const QString target = installation("fixed-uninstall");
  inspectAnswers(recognized("isolated"));
  {
    auto w = make("xx", "uninstall", target, true);
    CHECK(w->language_ == "es" && w->fixedMode_ == 5);
    CHECK(w->sidebar_->isHidden());
    CHECK(w->target_->isReadOnly());
    CHECK(QDir::toNativeSeparators(w->target_->text()) == QDir::toNativeSeparators(target));
    CHECK(waitUntil([&] { return w->inspection_.contains("kind"); }));
    CHECK(w->keptNote_ != nullptr);
  }
  {
    auto w = make("es", "restore", target);
    CHECK(w->fixedMode_ == 4 && w->mode_ == 4 && w->target_->isReadOnly());
    w->resize(643, 296);
    pump(60);
    CHECK(!w->taskButton_->isVisible() && !w->sidebar_->isVisible());
    pump(100);
  }
}

void testPrefetch()
{
  clearScripts();
  const QString bad  = installation("prefetch-bad");
  const QString good = installation("prefetch-good");
  const QString other = installation("prefetch-empty");
  script("installations.json", QJsonObject{{"paths", QJsonArray{bad, "", good, other}}});
  script("inspect.json", QJsonObject{{"*", QJsonObject{{"recognized", false}}},
                                      {good, recognized("portable")}});
  auto w = make();
  CHECK(waitUntil([&] { return w->prefetchDone_; }));
  w->setMode(2);
  pump(50);
  CHECK(QDir::toNativeSeparators(w->target_->text()) == good);
  w->setMode(4);
  CHECK(QDir::toNativeSeparators(w->target_->text()) == good);
  w->setMode(5);
  CHECK(QDir::toNativeSeparators(w->target_->text()) == good);
  // a choice of the user is kept
  w->setMode(2);
  w->target_->setText("C:\\Somewhere else");
  w->setMode(0);
  w->setMode(2);
  CHECK(w->target_->text() == "C:\\Somewhere else");
  // not while a task runs, nor with the field edited
  w->busy_ = true;
  CHECK(!w->autofillTarget());
  w->busy_ = false;
  w->hasCompleted_ = true;
  CHECK(!w->autofillTarget());
  w->hasCompleted_ = false;
  // an older version is not an update candidate
  w->prefetched_[good] = QJsonObject{{"recognized", true}, {"compatibleVersion", false}};
  w->setMode(0);
  w->savedPaths_.clear();
  w->target_->setText("C:\\MO2 Revamped");
  w->setMode(2, true);
  CHECK(w->target_->text() == "C:\\MO2 Revamped");
  // the target typed: inspected after a moment; the old inspection is dropped
  w->target_->setText(good);
  CHECK(waitUntil([&] { return w->inspection_.contains("kind") || !w->inspection_.isEmpty(); }, 3000));
  w->target_->setText(good + "x");
  w->target_->setText(good);
  pump(500);
  // the source of Copy data fills the data folder when it holds an MO2 instance
  w->setMode(3);
  kit::write(good + "/ModOrganizer.ini", "[General]");
  w->sourceInstall_->setText(good);
  CHECK(w->sourceData_->text() == good);
  // the folder dialog: cancelled and picked
  QPushButton* browse = nullptr;
  for (QPushButton* b : w->locationCard_->findChildren<QPushButton*>()) {
    if (b->text().contains("Examinar")) {
      browse = b;
      break;
    }
  }
  CHECK(browse != nullptr);
  folderToPick.clear();
  browse->click();
  CHECK(foldersShown >= 1);
  folderToPick = newFolder("picked");
  w->sourceInstall_->setText(freshPath("not-there/deeper"));
  browse->click();
  w->sourceInstall_->setText("");
  browse->click();
  folderToPick.clear();
}

// ---- a window whose engine hangs or is missing ----

void testBrokenEngine()
{
  clearScripts();
  // an "engine" that is not a program: nothing starts, and the window still works
  const QString notExe = workDir + "/not-an-engine.exe";
  putFile(notExe, "this is not a program");
  {
    auto w = make("es", QString(), QString(), false, "dark", notExe);
    CHECK(w->taskTiles_.size() == 5);
    pump(300);
    w->refreshInspection();
    pump(200);
    pump(100);
    w->setMode(2);
    setTarget(*w, installation("broken-engine"));
    answers = {true};
    run(*w);
    CHECK(asked("Instalación no reconocida"));
    w->setMode(0);
    setTarget(*w, freshPath("broken-new"));
    run(*w);
    // the engine can't be started for the task
    inspectAnswers(QJsonObject{});
    CHECK(w->backend_ == nullptr);
  }
  dialogs.clear();

  // an engine that hangs: the window kills each run when its time is up
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  scriptText("sleep.installations", "11500");
  scriptText("sleep.inspect", "11500");
  const QString hang = installation("hang-install");
  script("inspect.json", QJsonObject{{"*", recognized()}});
  auto w = make();
  w->setMode(2);
  setTarget(*w, hang);
  answers = {true};
  w->actionButton_->click();   // the check of the folder never answers: dropped after ~10 s
  CHECK(waitUntil([&] { return idle(*w) && asked("Instalación no reconocida"); }, 20000));
  // the search for installations was killed too
  CHECK(waitUntil([&] { return w->registeredLoaded_; }, 20000));
  CHECK(waitUntil([&] { return w->prefetchDone_; }, 20000));
  w.reset();
  dialogs.clear();

  // the folders found are inspected by an engine that hangs
  scriptText("sleep.installations", "0");
  const QString slow = installation("hang-prefetch");
  script("installations.json", QJsonObject{{"paths", QJsonArray{slow}}});
  auto v = make();
  CHECK(waitUntil([&] { return v->prefetchDone_; }, 20000));
  v.reset();
  scriptText("sleep.inspect", "0");
}

// ---- the checks before a task and the questions ----

void testNewInstallationChecks()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  backend(backendResult(true));
  auto w = make();
  w->setMode(0);
  const auto attempt = [&](const QString& target, std::deque<bool> a = {}) {
    dialogs.clear();
    answers = std::move(a);
    setTarget(*w, target);
    run(*w);
  };

  attempt("");
  CHECK(asked("Falta la ubicación"));
  attempt("relative\\folder");
  CHECK(asked("Falta la ubicación"));
  attempt("C:\\");
  CHECK(asked("Falta la ubicación"));
  attempt("ab");
  CHECK(asked("Falta la ubicación"));

  const QString file = workDir + "/a-file.txt";
  kit::write(file);
  attempt(QDir::toNativeSeparators(file));
  CHECK(asked("Ubicación no válida"));
  attempt(installation("has-mo2"));
  CHECK(asked("La carpeta ya contiene MO2"));
  const QString full = newFolder("not-empty");
  kit::write(full + "/other.txt");
  attempt(full);
  CHECK(asked("El destino no está vacío"));

  // data an uninstall kept: installed back next to it, after asking
  inspectAnswers(QJsonObject{{"keptData", true}});
  const QString kept = newFolder("kept-data");
  kit::write(kept + "/profiles/default/modlist.txt");
  kit::write(kept + "/eldenring-only.portable");
  attempt(kept, {false});
  CHECK(asked("Reinstalar sobre los datos conservados"));
  CHECK(bodyHas("Reinstalar sobre los datos conservados", "aislada"));
  CHECK(w->reinstall_);
  const QString portableKept = newFolder("kept-portable");
  kit::write(portableKept + "/portable.txt");
  attempt(portableKept, {false});
  CHECK(bodyHas("Reinstalar sobre los datos conservados", "portable"));
  const QString standardKept = newFolder("kept-standard");
  kit::write(standardKept + "/something.txt");
  attempt(standardKept, {false});
  CHECK(bodyHas("Reinstalar sobre los datos conservados", "estándar"));

  // the engine's refusal of the folder (the user's profile, a bad name…):
  // said as it is, nothing asked after it
  inspectAnswers(QJsonObject{{"targetProblem", "Not into the user's own folder."}, {"keptData", true}});
  attempt(newFolder("a-profile"));
  CHECK(asked("Ubicación no válida") && bodyHas("Ubicación no válida", "Not into the user's own folder."));
  CHECK(!asked("Reinstalar sobre los datos conservados") && !asked("Instalación nueva"));
  // its warnings (TEMP, a network drive, a long path): in the question
  inspectAnswers(QJsonObject{{"targetWarnings", QJsonArray{"It is in TEMP.", "The path is long."}}});
  attempt(newFolder("in-temp") + "\\MO2", {false});
  CHECK(bodyHas("Instalación nueva", "It is in TEMP.") && bodyHas("Instalación nueva", "The path is long."));
  inspectAnswers(QJsonObject{{"otherAccountWarning", "Another account runs this."}});

  // the folder Windows protects: asked, and the answer taken
  const QString programFiles = newFolder("programfiles");
  qputenv("ProgramFiles", QDir::toNativeSeparators(programFiles).toLocal8Bit());
  attempt(programFiles + "\\MO2", {false, false});
  CHECK(asked("Carpeta protegida por Windows"));
  attempt(programFiles + "\\MO2", {true, false});
  CHECK(bodyHas("Instalación nueva", "Another account runs this."));
  qputenv("ProgramFiles", QByteArray("C:\\Program Files"));

  // a folder OneDrive keeps (personal or work account): asked like Program Files
  for (const char* variable : {"OneDrive", "OneDriveCommercial"}) {
    const QString cloud = newFolder(QStringLiteral("onedrive-") + QString::fromLatin1(variable));
    qputenv(variable, QDir::toNativeSeparators(cloud).toLocal8Bit());
    attempt(cloud + "\\MO2", {false, false});
    CHECK(asked("Carpeta sincronizada con OneDrive"));
    attempt(cloud + "\\MO2", {true, false});
    CHECK(bodyHas("Instalación nueva", "Another account runs this."));
    qunsetenv(variable);
  }

  // the confirmation names what will happen
  attempt(freshPath("new-standard"), {false});
  const QString body = bodyOf("Instalación nueva");
  CHECK(body.contains("estándar") && body.contains("menú Inicio"));
  check(*w, "desktop", true);
  check(*w, "launch", false);
  check(*w, "closeWhenDone", true);
  check(*w, "nxm", true);
  attempt(freshPath("new-standard-2"), {false});
  CHECK(bodyHas("Instalación nueva", "escritorio") && bodyHas("Instalación nueva", "cerrar el instalador") &&
        bodyHas("Instalación nueva", "se abrirán con este MO2"));
  CHECK(w->backend_ == nullptr);
  CHECK(!calls().contains("--backend"));

  // the isolated edition's page and its question
  w->setMode(1);
  attempt(freshPath("new-isolated"), {false});
  CHECK(asked("Instalación portable solo para Elden Ring y Nightreign"));
}

void testNxmDefault()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  auto w = make();
  const QString target = freshPath("nxm-target");
  inspectAnswers(QJsonObject{{"nxmHandler", "C:\\Other MO2\\nxmhandler.exe"}, {"nxmHandlerLive", true},
                             {"nxmHandlerHere", false}});
  w->setMode(0);
  setTarget(*w, target);
  w->refreshInspection();
  CHECK(waitUntil([&] { return !w->inspection_.isEmpty(); }));
  CHECK(!w->checks_.value("nxm")->isChecked());
  CHECK(!w->nxmNote_->isHidden());
  // the user's choice is kept, and goes into the request as the one to replace
  w->checks_.value("nxm")->click();
  CHECK(w->nxmTouched_ && w->checks_.value("nxm")->isChecked());
  w->refreshInspection();
  CHECK(waitUntil([&] { return !w->inspection_.isEmpty(); }));
  CHECK(w->checks_.value("nxm")->isChecked());
  backend(backendResult(true), 100);
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  CHECK(lastRequest().value("NxmHandlerToReplace").toString().contains("nxmhandler"));
  CHECK(lastRequest().value("RegisterNxmHandler").toBool());
  // a handler that is this one, or none: the box is on
  inspectAnswers(QJsonObject{{"nxmHandlerLive", false}});
  auto v = make();
  setTarget(*v, freshPath("nxm-free"));
  v->refreshInspection();
  CHECK(waitUntil([&] { return !v->inspection_.isEmpty(); }));
  CHECK(v->checks_.value("nxm")->isChecked() && v->nxmNote_->isHidden());
  // a saved choice is not overridden
  v->savedChecks_[0]["nxm"] = false;
  v->setMode(0, true);
  v->refreshInspection();
  pump(300);
  v->setMode(4);
  v->inspection_ = QJsonObject{{"x", 1}};
  v->applyInspection();
  v->setMode(5);
  v->uninstallNote_ = nullptr;
  v->applyInspection();
}

void testPendingInspectionDuringConfirmation()
{
  clearScripts();
  dialogs.clear();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{{"nxmHandler", "C:\\Other MO2\\nxmhandler.exe"},
                             {"nxmHandlerLive", true}, {"nxmHandlerHere", false}});
  backend(backendResult(true), 80);
  auto w = make();
  CHECK(waitUntil([&] { return w->inspectProcess_ == nullptr && w->prefetchDone_; }));
  w->target_->setText(freshPath("late-preview"));
  CHECK(w->inspectTimer_ && w->inspectTimer_->isActive());
  // Keep the 300 ms preview pending through validation, even on a slow machine.
  w->inspectTimer_->setInterval(60000);
  beforeAnswer = [&] {
    // The other program has gone away since validation. Deliver the pending
    // preview, if any, while the confirmation still displays the old choice.
    inspectAnswers(QJsonObject{{"nxmHandlerLive", false}});
    if (w->inspectTimer_->isActive()) {
      w->inspectTimer_->stop();
      w->refreshInspection();
      CHECK(w->inspectProcess_ && w->inspectProcess_->waitForFinished(5000));
    }
  };
  answers = {true};
  run(*w);
  beforeAnswer = {};
  CHECK(bodyHas("Instalación nueva", "no cambian"));
  CHECK(w->hasCompleted_);
  CHECK(lastRequest().value("RegisterNxmHandler").isBool());
  CHECK(!lastRequest().value("RegisterNxmHandler").toBool());
}

// ---- a task from the first click to the result ----

void testInstallSucceeds()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  const QString mo2 = installation("launch-me");
  const QString target = freshPath("install-ok");
  backend(backendResult(true, "Installed", mo2 + "/ModOrganizer.exe", "line one\nline two"), 500, 0, progressEvents);
  scriptText("launch.exit", "0");
  auto w = make();
  w->setMode(0);
  setTarget(*w, target);
  check(*w, "closeWhenDone", true);
  check(*w, "desktop", true);
  answers = {true};
  w->actionButton_->click();
  CHECK(waitUntil([&] { return w->busy_; }));
  // the window can't be closed or changed while the task runs
  w->close();
  CHECK(waitUntil([&] { return asked("Proceso en curso"); }));
  CHECK(w->isVisible());
  w->setMode(2);
  CHECK(w->mode_ == 0);
  shortcuts(*w, Qt::Key_Return);
  shortcuts(*w, Qt::Key_Escape);
  w->actionButton_->click();   // nothing: busy
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  w->setMode(2);
  CHECK(w->mode_ == 0);
  const QJsonObject request = lastRequest();
  CHECK(request.value("Mode").toInt() == 0 && request.value("InstanceKind").toInt() == 1);
  CHECK(!request.contains("ApprovedMigrationRoots"));
  CHECK(QDir::toNativeSeparators(request.value("TargetDirectory").toString()) == target);
  CHECK(request.value("StartMenuShortcut").toBool() && request.value("DesktopShortcut").toBool());
  CHECK(request.value("LaunchWhenDone").toBool() && !request.value("ForceCloseMo2").toBool());
  CHECK(w->progress_->value() == 1000 && w->progressTarget_ == 1000);
  CHECK(w->progressAnimation_->state() == QAbstractAnimation::Stopped);
  CHECK(w->progressStatus_->text().contains("line two"));
  // a stage reported twice in a row is one line in the details
  CHECK(w->log_->toPlainText().count("Copying files") == 1 && w->log_->toPlainText().contains("Almost there"));
  CHECK(!w->whatsNewButton_->isHidden());
  // launched through the engine, then the window closes by itself
  CHECK(waitUntil([&] { return calls().contains("--launch"); }));
  CHECK(waitUntil([&] { return !w->isVisible(); }, 5000));
  CHECK(w->closeButton_->objectName() == "primaryButton");
  w->setTaskbarProgress(2, 400);
  w->setTaskbarProgress(0);
}

void testLaunchFails()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  const QString mo2 = installation("launch-fails");
  backend(backendResult(true, "Installed", mo2 + "/ModOrganizer.exe"), 100);
  scriptText("launch.exit", "1");
  auto w = make();
  setTarget(*w, freshPath("launch-fails-target"));
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return w->hasCompleted_ && idle(*w); }));
  CHECK(waitUntil([&] { return !w->actionButton_->isHidden(); }));
  CHECK(w->actionButton_->objectName() == "secondaryButton");
  dialogs.clear();
  w->actionButton_->click();
  CHECK(waitUntil([&] { return asked("Estado"); }));
  CHECK(bodyHas("Estado", "No se pudo abrir Mod Organizer 2."));
  settle(*w);
  // while it waits, the button does nothing; later it opens MO2 and closes the window
  scriptText("launch.exit", "0");
  w->actionButton_->click();
  w->actionButton_->click();
  CHECK(waitUntil([&] { return !w->isVisible(); }, 5000));
}

void testInstallFails()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  putFile(workDir + "/engine.log", "the log");
  backend(QJsonObject{{"success", false}, {"error", "Disk full"}, {"details", "d"},
                      {"logPath", workDir + "/engine.log"}},
          100, 1, progressEvents);
  auto w = make();
  setTarget(*w, freshPath("fails"));
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return !w->failureActions_->isHidden(); }));
  CHECK(w->statusLabel_->text() == "Disk full");
  CHECK(w->actionButton_->text() == "Reintentar");
  CHECK(w->detailsButton_->isChecked() && !w->hasCompleted_);
  CHECK(w->log_->toPlainText().contains("engine.log"));
  // the log and the folder, opened by the engine
  const auto buttons = w->failureActions_->findChildren<QPushButton*>();
  CHECK(buttons.size() == 2);
  buttons.at(0)->click();
  buttons.at(1)->click();
  QFile::remove(workDir + "/engine.log");
  buttons.at(0)->click();
  w->target_->setText("");
  buttons.at(1)->click();
  w->target_->setText(installation("fails-folder"));
  buttons.at(1)->click();
  CHECK(waitUntil([&] { return calls().count("--open-path") >= 4; }));
  w->detailsButton_->setChecked(false);
  w->detailsButton_->setChecked(true);
  // a result with no message, none from the engine and a crash: the generic words
  backend(QJsonObject{}, 50, 3);
  answers = {true};
  setTarget(*w, freshPath("fails-2"));
  run(*w);
  CHECK(waitUntil([&] { return w->statusLabel_->text().contains("no pudo completarse"); }));
  // the third try works
  backend(backendResult(true, "", QString(), "", false), 50);
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  CHECK(w->progressStatus_->text().contains("Operación completada"));
}

void testWarningsAndNoLaunch()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(recognized());
  const QString target = installation("warn-target");
  // Update: a result with warnings stays open even when it should close
  backend(backendResult(true, "Updated with notes", QString(), "see notes", true), 80);
  auto w = make();
  w->setMode(2);
  setTarget(*w, target);
  check(*w, "closeWhenDone", true);
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  pump(1900);
  CHECK(w->isVisible());
  w->detailsButton_->setChecked(true);
  CHECK(w->log_->toPlainText().contains("see notes"));
  w->detailsButton_->setChecked(false);
  CHECK(w->progressStatus_->text().contains("see notes"));
  w.reset();
  // no warnings, nothing to launch: it closes after a moment
  backend(backendResult(true, "Updated"), 80);
  auto v = make();
  v->setMode(2);
  setTarget(*v, target);
  check(*v, "closeWhenDone", true);
  check(*v, "forceClose", true);
  answers = {true};
  run(*v);
  CHECK(waitUntil([&] { return !v->isVisible(); }, 6000));
  CHECK(lastRequest().value("ForceCloseMo2").toBool() && lastRequest().value("Mode").toInt() == 2);
  // launching with warnings keeps it open too
  const QString mo2 = installation("warn-launch");
  scriptText("launch.exit", "0");
  backend(backendResult(true, "Done", mo2 + "/ModOrganizer.exe", "", true), 80);
  auto u = make();
  setTarget(*u, freshPath("warn-launch-target"));
  check(*u, "closeWhenDone", true);
  answers = {true};
  run(*u);
  CHECK(waitUntil([&] { return u->hasCompleted_ && idle(*u); }));
  pump(900);
  CHECK(u->isVisible());
}

void testEngineCannotStart()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  auto w = make();
  setTarget(*w, freshPath("cannot-start"));
  w->host_ = workDir + "/no-such-engine.exe";
  answers = {true};
  dialogs.clear();
  run(*w);
  CHECK(asked("Estado"));
  CHECK(!w->busy_ && w->backend_ == nullptr && w->actionButton_->isEnabled());
}

void testWindowDestroyedWhileWorking()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  // the task running: its engine dies with the window
  backend(backendResult(true), 4000);
  {
    auto w = make();
    setTarget(*w, freshPath("destroyed-busy"));
    answers = {true};
    w->actionButton_->click();
    CHECK(waitUntil([&] { return w->busy_; }));
    pump(200);
  }
  // waiting on the engine, and with folders to clean
  {
    auto w = make();
    w->refreshInspection();
    w->setWaiting(true, "x");
    w->setWaiting(true, "again");   // already waiting
    w->jobDirectory_ = newFolder("job-left");
    w->inspectFolder_ = newFolder("inspect-left");
  }
  CHECK(!QDir(workDir + "/job-left").exists() && !QDir(workDir + "/inspect-left").exists());
  // the request that opens MO2 goes on after the window is gone
  const QString mo2 = installation("keep-on-close");
  QPointer<QProcess> launch;
  scriptText("sleep.launch", "700");
  scriptText("launch.exit", "0");
  backend(backendResult(true, "Done", mo2 + "/ModOrganizer.exe"), 80);
  {
    auto w = make();
    setTarget(*w, freshPath("destroyed-launch"));
    answers = {true};
    w->actionButton_->click();
    CHECK(waitUntil([&] { return w->hasCompleted_ && w->waiting_; }));
    CHECK(waitUntil([&] { return calls().contains("--launch"); }));
    for (auto *child : w->findChildren<QProcess*>())
      if (child->property("keepOnClose").toBool()) launch = child;
    CHECK(launch && launch->state() == QProcess::Running);
  }
  CHECK(launch && !launch->parent());
  CHECK(waitUntil([&] {
    if (launch) QCoreApplication::sendPostedEvents(launch.data(), QEvent::DeferredDelete);
    return launch.isNull();
  }, 5000));
  scriptText("sleep.launch", "0");
}

// ---- Copy data ----

void testCopyData()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  backend(backendResult(true), 100);
  auto w = make();
  w->setMode(3);
  const QString source = installation("copy-source");
  const QString data   = newFolder("copy-data");
  const auto attempt = [&](const QString& src, const QString& dat, const QString& dst, std::deque<bool> a = {}) {
    dialogs.clear();
    answers = std::move(a);
    w->sourceInstall_->setText(src);
    w->sourceData_->setText(dat);
    setTarget(*w, dst);
    run(*w);
  };
  attempt("", data, freshPath("copy-1"));
  CHECK(asked("Origen no encontrado"));
  attempt("relative", data, freshPath("copy-1"));
  CHECK(asked("Origen no encontrado"));
  attempt(newFolder("copy-no-exe"), data, freshPath("copy-1"));
  CHECK(asked("Origen no encontrado"));
  attempt(source, "", freshPath("copy-1"));
  CHECK(asked("Datos de origen no válidos"));
  attempt(source, freshPath("copy-missing-data"), freshPath("copy-1"));
  CHECK(asked("Datos de origen no válidos"));
  attempt(source, "relative-data", freshPath("copy-1"));
  CHECK(asked("Datos de origen no válidos"));
  attempt(source, data, "");
  CHECK(asked("Falta la ubicación"));
  // the engine says there is nothing to copy
  script("migration.json", QJsonObject{{"hasData", false}});
  attempt(source, data, freshPath("copy-2"));
  CHECK(asked("Datos de origen no válidos"));
  script("migration.json", QJsonObject{{"hasData", true}, {"externalRoots", QJsonArray{}}});
  attempt(source, data, source + "\\inside");
  CHECK(asked("Carpetas solapadas"));
  attempt(source, data, data);
  CHECK(asked("Carpetas solapadas"));
  // fine: asked, and the answer taken
  check(*w, "mods", false);
  attempt(source, data, freshPath("copy-3"), {false});
  CHECK(asked("Copiar datos") && bodyHas("Copiar datos", "perfiles") && !bodyOf("Copiar datos").contains("mods,"));
  check(*w, "profiles", false);
  check(*w, "downloads", false);
  check(*w, "overwrite", false);
  check(*w, "settings", false);
  check(*w, "categories", false);
  attempt(source, data, freshPath("copy-4"), {false});
  CHECK(bodyHas("Copiar datos", "ninguna"));
  for (const char* key : {"profiles", "mods", "downloads", "overwrite", "settings", "categories"}) {
    check(*w, key, true);
  }
  check(*w, "forceClose", true);
  attempt(source, data, freshPath("copy-5"), {true});
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  const QJsonObject r = lastRequest();
  CHECK(r.value("Mode").toInt() == 3 && r.value("InstanceKind").toInt() == 0);
  CHECK(!asked("Carpetas externas"));
  CHECK(r.value("ApprovedMigrationRoots").isArray() && r.value("ApprovedMigrationRoots").toArray().isEmpty());
  CHECK(r.value("CopyMods").toBool() && r.value("CopyCategories").toBool() && r.value("ForceCloseMo2").toBool());
  CHECK(QDir::toNativeSeparators(r.value("SourceInstallDirectory").toString()) == QDir::toNativeSeparators(source));
}

void testMigrationConsent()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(QJsonObject{});
  backend(backendResult(true), 100);
  auto w = make();
  w->setMode(3);
  w->sourceInstall_->setText(installation("consent-source"));
  w->sourceData_->setText(newFolder("consent-data"));
  const QString target = freshPath("consent-target");
  setTarget(*w, target);
  const QString mods = newFolder(QStringLiteral("Mods & texturas de montaña"));
  const QString downloads = newFolder("Downloads A");
  const QString other = newFolder("Downloads B");
  const auto attempt = [&](const QJsonObject& response, std::deque<bool> actions) {
    dialogs.clear();
    answers = std::move(actions);
    script("migration.json", response);
    run(*w);
    CHECK(idle(*w));
    CHECK(answers.empty());
  };
  const auto locations = [](const QJsonArray& roots) {
    return QJsonObject{{"hasData", true}, {"externalRoots", roots}};
  };
  // Only fully reported, local, non-overlapping sources are eligible.
  attempt(QJsonObject{{"hasData", true}}, {false});
  CHECK(asked("Datos de origen no válidos"));
  attempt(QJsonObject{{"error", "Folder unavailable"}}, {false});
  CHECK(bodyHas("Datos de origen no válidos", "Folder unavailable"));
  attempt(locations(QJsonArray{"relative"}), {false});
  CHECK(asked("Datos de origen no válidos"));
  attempt(locations(QJsonArray{target}), {false});
  CHECK(asked("Carpetas solapadas"));
  CHECK(!calls().contains("--backend"));

  check(*w, "mods", true);
  check(*w, "downloads", true);
  bool reviewed = false;
  beforeAnswer = [&] {
    auto* modal = QApplication::activeModalWidget();
    auto* paths = modal->findChild<QPlainTextEdit*>("externalMigrationRoots");
    CHECK(paths && paths->isReadOnly() && !paths->accessibleName().isEmpty());
    CHECK(paths && paths->toPlainText() == mods + "\n" + downloads);
    const auto buttons = modal->findChildren<QPushButton*>();
    CHECK(buttons.size() == 2 && buttons.last()->text() == "Volver" && buttons.last()->isDefault());
    reviewed = true;
  };
  const auto original = locations(QJsonArray{mods, downloads});
  attempt(original, {false});
  CHECK(reviewed && asked("Carpetas externas") && !asked("Copiar datos"));
  CHECK(!calls().contains("--backend"));

  // Cancelling the final confirmation discards the approval as well.
  attempt(original, {true, false});
  CHECK(asked("Carpetas externas") && asked("Copiar datos") && !calls().contains("--backend"));
  attempt(original, {false});
  CHECK(asked("Carpetas externas") && !asked("Copiar datos") && !calls().contains("--backend"));

  // The user edits the selection and the source has a different downloads path.
  check(*w, "mods", false);
  check(*w, "settings", false);
  const QJsonArray selected{other};
  beforeAnswer = [&] {
    auto* paths = QApplication::activeModalWidget()->findChild<QPlainTextEdit*>("externalMigrationRoots");
    CHECK(paths && paths->toPlainText() == other);
  };
  attempt(locations(selected), {true, true});
  CHECK(asked("Carpetas externas") && asked("Copiar datos") && w->hasCompleted_);
  const auto request = lastRequest();
  CHECK(request.value("Mode").toInt() == 3 && !request.value("CopyMods").toBool());
  CHECK(request.value("CopyDownloads").toBool());
  CHECK(request.value("ApprovedMigrationRoots").toArray() == selected);
}

// ---- Update, Restore and Uninstall ----

void testUpdateAndRestoreChecks()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  auto w = make();
  const QString target = installation("update-target");
  const auto attempt = [&](int mode, const QJsonObject& answer, std::deque<bool> a = {}, bool force = false) {
    inspectAnswers(answer);
    dialogs.clear();
    answers = std::move(a);
    w->setMode(mode);
    if (mode == 4) check(*w, "forceClose", force);
    setTarget(*w, target);
    run(*w);
  };
  attempt(2, QJsonObject{{"recognized", false}});
  CHECK(asked("Instalación no reconocida"));
  attempt(2, QJsonObject{{"recognized", true}, {"retryUninstall", true}});
  CHECK(asked("Desinstalación sin terminar"));
  attempt(2, QJsonObject{{"recognized", true}, {"downgrade", true}, {"installedVersion", "2.0.0"}, {"setupVersion", "1.0.0"}},
          {false});
  CHECK(asked("Versión anterior") && bodyHas("Versión anterior", "2.0.0") && bodyHas("Versión anterior", "1.0.0"));
  CHECK(!asked("Actualizar MO2 Revamped"));
  attempt(2, QJsonObject{{"recognized", true}, {"downgrade", true}, {"installedVersion", "2.0.0"}, {"setupVersion", "1.0.0"}},
          {true, false});
  CHECK(asked("Actualizar MO2 Revamped"));
  attempt(2, QJsonObject{{"recognized", true}, {"sameVersion", true}, {"setupVersion", "1.1.0"}, {"kind", "isolated"}}, {false});
  CHECK(bodyHas("Actualizar MO2 Revamped", "la misma") && bodyHas("Actualizar MO2 Revamped", "aislada"));
  attempt(2, QJsonObject{{"recognized", true}, {"installedVersion", "1.0.0"}, {"setupVersion", "1.1.0"}, {"kind", "portable"}},
          {false});
  CHECK(bodyHas("Actualizar MO2 Revamped", "1.0.0 → 1.1.0") && bodyHas("Actualizar MO2 Revamped", "portable"));

  attempt(4, QJsonObject{{"recognized", false}});
  CHECK(asked("Instalación no reconocida"));
  attempt(4, QJsonObject{{"recognized", true}, {"pendingRestore", true}, {"validBackup", false}});
  CHECK(asked("Copia previa no encontrada"));
  attempt(4, QJsonObject{{"recognized", true}, {"pendingRestore", false}, {"validBackup", true}});
  CHECK(asked("Copia previa no encontrada"));
  attempt(4, QJsonObject{{"recognized", true}, {"retryUninstall", true}});
  CHECK(asked("Desinstalación sin terminar"));
  attempt(4, recognized(), {false});
  CHECK(asked("Restaurar copia anterior"));
  CHECK(!bodyHas("Restaurar copia anterior", "forzará"));
  // restored
  backend(backendResult(true, "Restored"), 80);
  attempt(4, recognized(), {true}, true);
  CHECK(bodyHas("Restaurar copia anterior", "forzará") && bodyHas("Restaurar copia anterior", "cambios sin guardar"));
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  CHECK(lastRequest().value("Mode").toInt() == 4);
  CHECK(lastRequest().value("ForceCloseMo2").toBool());
  CHECK(w->whatsNewButton_->isHidden());
}

void testUninstall()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  auto w = make();
  w->setMode(5);
  const QString target = installation("uninstall-target");
  const auto page = [&](const QJsonObject& answer) {
    inspectAnswers(answer);
    setTarget(*w, target);
    w->refreshInspection();
    waitUntil([&] { return w->inspection_ == answer || (answer.isEmpty() && w->inspection_.isEmpty()); }, 3000);
    pump(80);
  };
  const auto attempt = [&](const QJsonObject& answer, std::deque<bool> a = {false}) {
    inspectAnswers(answer);
    dialogs.clear();
    answers = std::move(a);
    setTarget(*w, target);
    run(*w);
  };

  // what the page shows for each kind of folder
  page(QJsonObject{});
  CHECK(w->uninstallNote_->text().contains("Comprobando"));
  page(QJsonObject{{"recognized", false}});
  CHECK(w->uninstallNote_->text().contains("no contiene"));
  CHECK(w->dataChoice_->isHidden() && w->dataGroupLabel_->isHidden());
  page(recognized("portable"));
  CHECK(w->uninstallNote_->text().contains("portable") && !w->dataChoice_->isHidden());
  page(QJsonObject{{"recognized", true}, {"kind", "isolated"}, {"hasBackupDirectory", true}});
  CHECK(w->uninstallNote_->text().contains("aislada") && w->removeAllRadio_->text().contains("copia previa"));
  QJsonObject standard = recognized("standard");
  standard["otherStandardInstalls"] = QJsonArray{"C:\\Other MO2", ""};
  standard["instanceFoldersInside"] = QJsonArray{target + "\\instance"};
  page(standard);
  CHECK(w->uninstallNote_->text().contains("estándar") && !w->appDataCheck_->isEnabled());
  CHECK(w->keptNote_->text().contains("Other MO2") && w->keptNote_->text().contains("instance"));
  standard["otherStandardInstalls"] = QJsonArray{};
  standard["globalDataOtherAccount"] = true;
  page(standard);
  CHECK(w->keptNote_->text().contains("otra cuenta"));
  standard["globalDataOtherAccount"] = false;
  standard["instanceFoldersInside"] = QJsonArray{};
  page(standard);
  CHECK(w->appDataCheck_->isEnabled() && w->keptNote_->isHidden());

  // the questions
  attempt(QJsonObject{{"recognized", false}});
  CHECK(asked("Instalación no reconocida"));
  attempt(standard);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "Instalación") || asked("Desinstalar MO2 Revamped"));
  CHECK(bodyHas("Desinstalar MO2 Revamped", "Se conservan tus instancias"));
  standard["instanceFoldersInside"] = QJsonArray{target + "\\one", target + "\\two"};
  standard["unknownEntries"] = QJsonArray{"a.txt", "b.txt"};
  attempt(standard);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "one") && bodyHas("Desinstalar MO2 Revamped", "a.txt"));
  w->appDataCheck_->setChecked(true);
  CHECK(!w->uninstallNote_->text().contains("y se conservan"));
  CHECK(w->uninstallNote_->text().contains(w->appDataCheck_->text()));
  attempt(standard);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "one") && bodyHas("Desinstalar MO2 Revamped", "Se borrará la carpeta global"));
  standard["instanceFoldersInside"] = QJsonArray{};
  standard["externalFolders"] = QJsonArray{"E:\\1", "E:\\2", "E:\\3", "E:\\4", "E:\\5", "E:\\6", "E:\\7"};
  standard["otherAccountWarning"] = "A warning.";
  check(*w, "forceClose", true);
  attempt(standard);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "Se borrará la carpeta global") && bodyHas("Desinstalar MO2 Revamped", "…") &&
        bodyHas("Desinstalar MO2 Revamped", "A warning.") && bodyHas("Desinstalar MO2 Revamped", "forzará"));
  check(*w, "forceClose", false);

  QJsonObject portable = recognized("portable");
  portable["targetWasEmpty"] = true;
  QJsonArray many;
  for (int i = 0; i < 14; ++i) {
    many.append(QString("file%1.txt").arg(i));
  }
  portable["unknownEntries"] = many;
  w->keepDataRadio_->setChecked(true);
  attempt(portable);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "Se quitarán los archivos del programa") &&
        bodyHas("Desinstalar MO2 Revamped", "Se conservan porque no son de MO2"));
  w->removeAllRadio_->setChecked(true);
  attempt(portable);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "Se borrará todo") && bodyHas("Desinstalar MO2 Revamped", "También se borrará esto"));
  portable["targetWasEmpty"] = false;
  portable["unknownEntries"] = QJsonArray{"x.txt"};
  attempt(portable);
  CHECK(bodyHas("Desinstalar MO2 Revamped", "no estaba vacía"));
  w->keepDataRadio_->setChecked(true);

  // done: the folder, the kind and the request
  backend(backendResult(true, "Removed"), 80);
  attempt(portable, {true});
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  CHECK(lastRequest().value("Mode").toInt() == 5 && !lastRequest().value("RemoveAllRemainingContents").toBool());
  CHECK(w->whatsNewButton_->isHidden());

  auto v = make();
  v->setMode(5);
  setTarget(*v, target);
  v->removeAllRadio_->setChecked(true);
  backend(backendResult(true, "Removed all"), 80);
  inspectAnswers(portable);
  answers = {true};
  run(*v);
  CHECK(waitUntil([&] { return v->hasCompleted_; }));
  CHECK(lastRequest().value("RemoveAllRemainingContents").toBool() && !lastRequest().value("RemoveRevampedAppData").toBool());
  auto s = make();
  s->setMode(5);
  setTarget(*s, target);
  inspectAnswers(standard);
  backend(backendResult(true, "Removed data"), 80);
  s->refreshInspection();
  waitUntil([&] { return s->inspection_.contains("kind"); });
  s->appDataCheck_->setChecked(true);
  answers = {true};
  run(*s);
  CHECK(waitUntil([&] { return s->hasCompleted_; }));
  CHECK(lastRequest().value("RemoveRevampedAppData").toBool());
  // an isolated installation's title
  auto f = make("es", "uninstall", target, true);
  CHECK(f->windowTitle().size() > 0);
  CHECK(f->taskTiles_.size() == 4);
}

// an uninstall that kept program files changed after the installation: no "Try again",
// which can't change them, but the offer to remove them too, asked with how many
// "Remove changed files" promises that profiles and mods will be left alone.
// A choice made before or after a failed uninstall must not ride along with it.
void testUninstallRetryDataChoices()
{
  const auto attempt = [](const QString& kind, bool removeFromStart, bool changeAfterFailure,
                          int modified) {
    clearScripts();
    dialogs.clear();
    script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
    const bool standard = kind == "standard";
    QJsonObject inspection = recognized(kind);
    inspection["targetWasEmpty"] = true;
    inspection["otherStandardInstalls"] = QJsonArray{};
    inspectAnswers(inspection);
    const QString target = installation("retry-data-" + kind + "-" + QString::number(modified));
    auto w = make();
    w->setMode(5);
    setTarget(*w, target);
    w->refreshInspection();
    CHECK(waitUntil([&] { return w->inspection_ == inspection && !w->inspectProcess_; }));
    QAbstractButton* removal = standard ? static_cast<QAbstractButton*>(w->appDataCheck_)
                                        : static_cast<QAbstractButton*>(w->removeAllRadio_);
    CHECK(removal->isVisible() && removal->isEnabled() && !removal->isChecked());
    if (removeFromStart) removal->click();
    CHECK(removal->isChecked() == removeFromStart);
    auto kept = backendResult(false, "Kept", QString(), "plugins/fake.dll");
    kept["modifiedProgramFiles"] = modified;
    backend(kept, 80);
    answers = {true};
    run(*w);
    CHECK(waitUntil([&] { return !w->failureActions_->isHidden(); }));
    CHECK(calls().count("--backend") == 1);
    const auto first = lastRequest();
    CHECK(first.value("Mode").toInt() == 5 && !first.value("RemoveModifiedProgramFiles").toBool());
    CHECK(first.value("RemoveRevampedAppData").toBool() == (standard && removeFromStart));
    CHECK(first.value("RemoveAllRemainingContents").toBool() == (!standard && removeFromStart));
    if (standard && removeFromStart)
      CHECK(bodyHas("Desinstalar MO2 Revamped", "Se borrará la carpeta global"));

    // The failed task may leave the data options available. Exercise them by
    // clicking, not by forcing a disabled checkbox to change programmatically.
    CHECK(!removal->isEnabled() && !removal->isChecked());
    if (!standard) CHECK(w->keepDataRadio_->isChecked());
    if (changeAfterFailure && removal->isVisible() && removal->isEnabled()) {
      removal->click();
      CHECK(removal->isChecked());
    }
    check(*w, "forceClose", changeAfterFailure);
    inspection["retryUninstall"] = true;
    inspectAnswers(inspection);
    backend(backendResult(true, "Removed changed files"), 80);
    dialogs.clear();
    answers = {false};
    run(*w);
    CHECK(asked("Archivos del programa modificados"));
    CHECK(bodyHas("Archivos del programa modificados", QDir::toNativeSeparators(target)));
    CHECK(bodyHas("Archivos del programa modificados", "forzará") == changeAfterFailure);
    CHECK(calls().count("--backend") == 1 && lastRequest() == first);
    CHECK(!w->hasCompleted_ && idle(*w));

    dialogs.clear();
    // A stale UI state must not change the limited scope of this confirmation.
    if (changeAfterFailure) removal->setChecked(true);
    answers = {true};
    run(*w);
    CHECK(w->hasCompleted_ && calls().count("--backend") == 2);
    CHECK(asked("Archivos del programa modificados") && !asked("Desinstalar MO2 Revamped"));
    const auto retry = lastRequest();
    CHECK(retry.value("ForceCloseMo2").toBool() == changeAfterFailure);
    CHECK(retry.value("Mode").toInt() == 5 && retry.value("RemoveModifiedProgramFiles").toBool());
    CHECK(retry.value("TargetDirectory").toString() == target);
    CHECK(retry.value("RemoveAllRemainingContents").isBool() &&
          !retry.value("RemoveAllRemainingContents").toBool());
    CHECK(retry.value("RemoveRevampedAppData").isBool() &&
          !retry.value("RemoveRevampedAppData").toBool());
  };
  attempt("portable", false, true, 1);
  attempt("isolated", false, true, 2);
  attempt("standard", false, true, 3);
  attempt("standard", true, false, 4);
  attempt("standard", false, false, 5);  // unchanged keep-data control
}

void testUninstallChangedFiles()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  inspectAnswers(recognized("portable"));
  const QString target = installation("changed-target");
  QJsonObject kept = backendResult(false, "Kept", QString(), "the list");
  kept["modifiedProgramFiles"] = 101;
  backend(kept, 80);
  auto w = make();
  w->setMode(5);
  setTarget(*w, target);
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return !w->failureActions_->isHidden(); }));
  CHECK(w->actionButton_->text() == "Quitar también los archivos modificados…");
  CHECK(!lastRequest().value("RemoveModifiedProgramFiles").toBool());
  // declined: nothing runs
  dialogs.clear();
  answers = {false};
  const int before = calls().count("--backend");
  run(*w);
  CHECK(bodyHas("Archivos del programa modificados", "101"));
  CHECK(!asked("Desinstalar MO2 Revamped"));
  CHECK(calls().count("--backend") == before);
  // accepted: the same uninstall, with them
  backend(backendResult(true, "Removed"), 80);
  answers = {true};
  run(*w);
  CHECK(waitUntil([&] { return w->hasCompleted_; }));
  CHECK(lastRequest().value("RemoveModifiedProgramFiles").toBool() && lastRequest().value("Mode").toInt() == 5);

  // something else left (a file in use): "Try again", and that run doesn't remove changed files
  auto v = make();
  v->setMode(5);
  setTarget(*v, target);
  QJsonObject held = kept;
  held["modifiedProgramFiles"] = 0;
  backend(held, 80);
  answers = {true};
  run(*v);
  CHECK(waitUntil([&] { return !v->failureActions_->isHidden(); }));
  CHECK(v->actionButton_->text() == "Reintentar");
  // the offer belongs to that folder and task: another task drops it
  backend(kept, 80);
  answers = {true};
  run(*v);
  CHECK(waitUntil([&] { return v->actionButton_->text() == "Quitar también los archivos modificados…"; }));
  v->setMode(4);
  v->setMode(5);
  CHECK(v->actionButton_->text() == "Desinstalar");
  backend(backendResult(true, "Removed"), 80);
  answers = {true};
  run(*v);
  CHECK(waitUntil([&] { return v->hasCompleted_; }));
  CHECK(!lastRequest().value("RemoveModifiedProgramFiles").toBool());

  // one changed file: asked in the singular
  auto u = make();
  u->setMode(5);
  setTarget(*u, target);
  QJsonObject one = kept;
  one["modifiedProgramFiles"] = 1;
  backend(one, 80);
  answers = {true};
  run(*u);
  CHECK(waitUntil([&] { return u->actionButton_->text() == "Quitar también los archivos modificados…"; }));
  dialogs.clear();
  answers = {false};
  run(*u);
  CHECK(bodyHas("Archivos del programa modificados", "1 archivo del programa de esta instalación cambió"));
  CHECK(!bodyHas("Archivos del programa modificados", "1 archivos"));
}

// ---- main(): its arguments, started in a child ----

int runMain(const QStringList& args, int closeAfterMs = 2500)
{
  QProcess child;
  child.setProgram(exePath);
  child.setArguments(QStringList{"--run-main", QString::number(closeAfterMs)} + args);
  child.start();
  if (!child.waitForStarted(5000) || !child.waitForFinished(60000)) {
    child.kill();
    child.waitForFinished(2000);
    return -999;
  }
  return child.exitStatus() == QProcess::NormalExit ? child.exitCode() : -1;
}

void testMain()
{
  clearScripts();
  script("installations.json", QJsonObject{{"paths", QJsonArray{}}});
  script("translations.json", QJsonObject{});
  const QString shot = workDir + "/snapshot.png";
  const auto produced = [&] {
    const bool ok = QFileInfo(shot).size() > 0;
    QFile::remove(shot);
    return ok;
  };
  // no engine: the message box, in Spanish and in English
  CHECK(runMain({"--language", "es"}, 3000) == 2);
  CHECK(runMain({"--language", "en", "--host", workDir + "/no-engine.exe"}, 3000) == 2);
  // the snapshots
  const QStringList base = {"--host", exePath, "--language", "es", "--theme", "dark"};
  CHECK(runMain(base + QStringList{"--snapshot", shot}) == 0 && produced());
  CHECK(runMain(base + QStringList{"--snapshot", shot, "--snapshot-mode", "3"}) == 0 && produced());
  CHECK(runMain(base + QStringList{"--snapshot", shot, "--snapshot-language-menu"}) == 0 && produced());
  // the window left to itself until it is closed from outside; the odd arguments
  CHECK(runMain(QStringList{"--host", exePath, "--language", "en", "--theme", "light", "--elden-ring-only",
                            "--icon", workDir + "/no-icon.png", "--host-lock", "0", "--host-lock", "12345",
                            "--host-lock", "abc", "--unknown", "--fixed-mode", "restore", "--target",
                            installation("main-restore")}, 1800) == 0);
  const QString icon = workDir + "/icon.png";
  QPixmap pixmap(16, 16);
  pixmap.fill(Qt::red);
  pixmap.save(icon, "PNG");
  CHECK(runMain(QStringList{"--host", exePath, "--icon", icon, "--fixed-mode", "uninstall", "--target",
                            installation("main-uninstall")}, 1800) == 0);
}

int runMainChild(int argc, char** argv)
{
  // a thread closes whatever window is open after a while: the message box or the window
  const int after = QString::fromLocal8Bit(argv[2]).toInt();
  std::thread([after] {
    Sleep(static_cast<DWORD>(after));
    const DWORD pid = GetCurrentProcessId();
    EnumWindows(
        [](HWND window, LPARAM l) -> BOOL {
          DWORD owner = 0;
          GetWindowThreadProcessId(window, &owner);
          if (owner == static_cast<DWORD>(l) && IsWindowVisible(window)) {
            PostMessageW(window, WM_CLOSE, 0, 0);
          }
          return TRUE;
        },
        static_cast<LPARAM>(pid));
  }).detach();
  std::vector<char*> args;
  args.push_back(argv[0]);
  for (int i = 3; i < argc; ++i) {
    args.push_back(argv[i]);
  }
  return qtui_main(static_cast<int>(args.size()), args.data());
}
}  // namespace

int main(int argc, char** argv)
{
  if (argc > 1 && isEngineCommand(QString::fromLocal8Bit(argv[1]))) {
    QStringList a;
    for (int i = 1; i < argc; ++i) {
      a << QString::fromLocal8Bit(argv[i]);
    }
    return fakeEngine(a);
  }
  if (argc > 3 && std::strcmp(argv[1], "--run-main") == 0) {
    return runMainChild(argc, argv);
  }

  kit::redirect(argc, argv);
  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  Q_INIT_RESOURCE(resources);
  exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
  workDir = QDir::fromNativeSeparators(kit::scratch("installerwindow"));
  hostDir = workDir + "/engine";
  QDir().mkpath(hostDir);
  qputenv("MO2R_FAKE_HOST_DIR", hostDir.toLocal8Bit());
  // Program Files is somewhere else for these tests; the engine never runs for real
  qputenv("ProgramFiles", QByteArray("C:\\Program Files"));
  // nor OneDrive's folders: the test's own folders are never in them
  for (const char* variable : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) qunsetenv(variable);

  QTimer pilot;
  pilot.setInterval(20);
  QObject::connect(&pilot, &QTimer::timeout, &pilotTick);
  pilot.start();

  testShell();
  testSetupMotion();
  testTextsFit();
  testIsolatedAndFixed();
  testPrefetch();
  testNewInstallationChecks();
  testNxmDefault();
  testPendingInspectionDuringConfirmation();
  testInstallSucceeds();
  testLaunchFails();
  testInstallFails();
  testWarningsAndNoLaunch();
  testEngineCannotStart();
  testWindowDestroyedWhileWorking();
  testCopyData();
  testMigrationConsent();
  testUpdateAndRestoreChecks();
  testUninstall();
  testUninstallChangedFiles();
  testUninstallRetryDataChoices();
  testBrokenEngine();
  testMain();

  pilot.stop();
  QDir(workDir).removeRecursively();
  return kit::finish("installerwindow_test");
}
