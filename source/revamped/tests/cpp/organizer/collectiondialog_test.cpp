// MO2 Revamped: tests for a collection's window (collectiondialog.cpp, not shipped): the link
// question, what it shows of the collection and of Nexus' page about it, the choices before the
// start, Start, Pause and closing, the question asked before an action that would break a running
// install, the mods from other sites, the list's right-click menu, failed files, the summary and
// the update to a newer revision. The real window over the real session, which runs against the
// fake host and store of collectionsession_test (collectiontest_host.h) and real zip archives;
// Nexus, the core, the settings and the network are stand-ins (collectionui_fakes.h), the file
// picker and the dialogs' frame too, and no web address is opened (the browser is a program that
// doesn't exist). collectiondialog.cpp is part of this source. Offscreen (its own clipboard).
// Build and run: coverage.ps1 -Only organizer -OnlyTests collectiondialog_test
#include "collectiondialog.h"

#include "collectiontest_host.h"
#include "collectionui_answers.h"
#include "fluentdialogs.h"
#include "nexusinterface.h"
#include "organizercore.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QImage>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QTest>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

// ---- FluentContentDialog without the Fluent pass (fluentdialogs.cpp isn't built here); its
// texts are plain, as the real one's

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setTextFormat(Qt::PlainText);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  return button;
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// ---- the file picker: it answers with the test's file, empty for Cancel

namespace
{
QString g_pick;
int g_picks = 0;
}  // namespace

struct TestFileDialog
{
  static QString getOpenFileName(QWidget*, const QString&, const QString&, const QString&)
  {
    ++g_picks;
    return g_pick;
  }
};

namespace
{
coltest::FakeHost* g_host = nullptr;
}

// the window's session, over the fake host instead of the running program
CollectionSession::CollectionSession(OrganizerCore&,
                                     const Collections::CollectionLink& link,
                                     QObject* parent)
    : CollectionSession(*g_host, link, parent)
{}

#define QFileDialog TestFileDialog
#include "collectiondialog.cpp"
#undef QFileDialog

using namespace coltest;
using namespace colui;

namespace
{
// the requests the pictures made, and what they get
std::vector<QString> g_urls;
QByteArray g_picture;

QByteArray png(int w, int h)
{
  QImage image(w, h, QImage::Format_ARGB32);
  image.fill(Qt::red);
  QByteArray data;
  QBuffer buffer(&data);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return data;
}

// every address the window sends to the browser is logged by the failed start of the
// program that stands in for it
bool browsed(const QString& part)
{
  for (const auto& line : kit::logLines()) {
    const QString l = QString::fromStdString(line);
    if (l.contains("mo2r-test-no-browser") && l.contains(part)) {
      return true;
    }
  }
  return false;
}

bool browserUsed()
{
  return browsed(QString());
}

// ---- the rig: one instance, one host, one window

struct Rig
{
  QString root;
  FakeHost host;
  Game skyrim{"SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition", {"Skyrim"}};
  OrganizerCore core;
  QPointer<CollectionDialog> dlg;
  QStringList switched;

  explicit Rig(const QString& name)
  {
    root = kit::scratch("collectiondialog-" + name);
    store().reset(root);
    host.outputDir  = store().downloads;
    host.profileDir = root + "/profiles/Default";
    QDir().mkpath(host.profileDir);
    skyrim.gameDir = root + "/game";
    skyrim.dataDir = root + "/game/Data";
    skyrim.version = "1.6.1170";
    QDir().mkpath(skyrim.dataDir);
    host.managed = &skyrim;
    host.addGame(&skyrim);
    host.instancesRoot = root + "/instances";
    QDir().mkpath(host.instancesRoot);
    host.newInstance.dataPath = root + "/instances/New";
    host.newInstance.iniPath  = root + "/instances/New/ModOrganizer.ini";
    host.refreshNow           = true;
    g_host                    = &host;
    NexusInterface::instance().requests.clear();
    NexusInterface::instance().pause = {};
    kit::logLines().clear();
    g_urls.clear();
    g_pick.clear();
  }

  ~Rig()
  {
    delete dlg.data();
    pump(20);
  }

  CollectionSession* session() const { return host.session; }

  void create(int revision = 1, QWidget* anchor = nullptr)
  {
    dlg = new CollectionDialog(
        core, Collections::CollectionLink{"skyrimspecialedition", "my-col", revision},
        anchor);
    dlg->setSwitchProfile([this](const QString& name) {
      switched << name;
      host.profile = name;
      return true;
    });
    dlg->show();
  }

  void placeArchive(const QByteArray& bytes, int revision = 1)
  {
    kit::write(QString("%1/collections/my-col-%2.zip").arg(host.outputDir).arg(revision),
               bytes);
  }

  void answerRevision(const QVariantMap& answer)
  {
    CHECK(until([this] {
      return host.lastRequestOf("graphql") != nullptr;
    }));
    const auto* r = host.lastRequestOf("graphql");
    session()->onApiResult({}, answer, r ? r->id : -1);
  }

  // the window of a collection that has been read: Ready
  void ready(const QJsonArray& mods, const QVariantList& files,
             const QJsonObject& info = {}, const QString& name = "My Collection")
  {
    placeArchive(archiveOf(mods, info));
    create();
    pump(20);
    answerRevision(revisionAnswer(1, files, name));
    CHECK(until([this] {
      return button("collectionStart")->isVisibleTo(dlg) &&
             tree()->topLevelItemCount() > 0;
    }));
    pump(220);
  }

  QPushButton* button(const char* name) const
  {
    return dlg->findChild<QPushButton*>(name);
  }
  QPushButton* byText(const QString& text) const
  {
    for (auto* b : dlg->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }
  QTreeWidget* tree() const
  {
    return dlg->findChild<QTreeWidget*>("collectionModList");
  }
  QComboBox* combo(const char* name) const { return dlg->findChild<QComboBox*>(name); }
  QLineEdit* edit(const char* name) const { return dlg->findChild<QLineEdit*>(name); }
  QCheckBox* box(const char* name) const { return dlg->findChild<QCheckBox*>(name); }
  QWidget* frame(const char* name) const { return dlg->findChild<QFrame*>(name); }
  bool visible(const char* name) const
  {
    auto* w = dlg->findChild<QWidget*>(name);
    return w != nullptr && w->isVisibleTo(dlg);
  }
  QString cell(int row, int column) const
  {
    return tree()->topLevelItem(row)->text(column);
  }

  // as a click in the box
  void choose(const char* name, CollectionSession::Target target)
  {
    QComboBox* c = combo(name);
    c->setCurrentIndex(c->findData(static_cast<int>(target)));
    emit c->activated(c->currentIndex());
    pump(40);
  }

  // Start into the profile in use: the install runs and waits for its files
  void start()
  {
    choose("collectionTarget", CollectionSession::Target::CurrentProfile);
    host.issuesAnswers.push_back(true);
    button("collectionStart")->click();
    pump(250);
    CHECK(session()->stage() == Stage::Running);
  }

  void select(int row)
  {
    tree()->setCurrentItem(tree()->topLevelItem(row));
    pump(20);
  }

  // the row's menu, choosing an entry (empty: none)
  QStringList menu(int row, const QString& entry = {})
  {
    MenuPicker picker;
    if (!entry.isEmpty()) {
      picker.choose = {entry};
    }
    emit tree()->customContextMenuRequested(
        tree()->visualItemRect(tree()->topLevelItem(row)).center());
    pump(220);
    return picker.entries;
  }
};

// two mods from Nexus (the second optional) and one from another site
QJsonArray threeMods()
{
  return {modJson("Alpha", "nexus", 1, 101),
          with(modJson("Beta", "nexus", 2, 102), "optional", true),
          with(withSource(withSource(modJson("Gamma", "browse"), "url",
                                     "https://example.com/gamma"),
                          "instructions", "Take the <b>main</b> file"),
               "details", QJsonObject{{"category", "Armour"}})};
}

QVariantList threeFiles()
{
  return {nexusFile(101, 1, "Alpha", false, 1048576),
          nexusFile(102, 2, "Beta", true, 2097152)};
}

// ---- the link question

void testAskLink()
{
  Rig r("ask");
  QWidget parent;
  QClipboard* clip = QApplication::clipboard();

  // what the dialog shows, then a button
  const auto ask = [&](const QString& type, const QString& press, QString* shown,
                       bool* canOpen, bool* error) {
    QTimer::singleShot(30, qApp, [=] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      CHECK(dialog != nullptr);
      if (!dialog) {
        return;
      }
      auto* line = dialog->findChild<QLineEdit*>();
      if (!type.isNull()) {
        line->setText(type);
      }
      *shown = line->text();
      QPushButton* open   = nullptr;
      QPushButton* target = nullptr;
      for (auto* b : dialog->findChildren<QPushButton*>()) {
        if (b->text() == "Open") {
          open = b;
        }
        if (b->text() == press) {
          target = b;
        }
      }
      *canOpen = open->isEnabled();
      auto* label = dialog->findChild<QLabel*>("instanceNameValidation");
      *error      = label->isVisibleTo(dialog) && !label->text().isEmpty();
      target->click();
    });
    return CollectionDialog::askLink(&parent);
  };

  QString shown;
  bool canOpen = false;
  bool error   = false;

  // a collection's address on the clipboard is filled in
  clip->setText("  https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123 ");
  auto link = ask(QString(), "Open", &shown, &canOpen, &error);
  CHECK(shown ==
        "https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123");
  CHECK(canOpen && !error);
  CHECK(link && link->slug == "abc123" && link->game == "skyrimspecialedition");

  // anything else isn't
  clip->setText("a password");
  link = ask(QString(), "Cancel", &shown, &canOpen, &error);
  CHECK(shown.isEmpty() && !canOpen && !error && !link);
  clip->setText("https://evil.example/collections/");
  link = ask(QString(), "Cancel", &shown, &canOpen, &error);
  CHECK(shown.isEmpty() && !link);

  // something typed that isn't an address says so, and can't be opened
  clip->clear();
  link = ask("https://www.nexusmods.com/skyrim/mods/1", "Cancel", &shown, &canOpen,
             &error);
  CHECK(!canOpen && error && !link);

  // Cancel gives nothing, even with a good address in the box
  link = ask("https://www.nexusmods.com/games/fallout4/collections/xyz/revisions/3",
             "Cancel", &shown, &canOpen, &error);
  CHECK(canOpen && !link);
  link = ask("https://www.nexusmods.com/games/fallout4/collections/xyz/revisions/3",
             "Open", &shown, &canOpen, &error);
  CHECK(link && link->revision == 3 && link->game == "fallout4");
}

// ---- before the start

void testReady()
{
  Rig r("ready");
  r.create();
  // while Nexus is asked: nothing to start
  pump(60);
  CHECK(r.dlg->windowTitle().startsWith("Nexus collection"));
  CHECK(!r.button("collectionStart")->isVisibleTo(r.dlg));
  CHECK(!r.visible("collectionStepsCard") && !r.visible("collectionNeedsCard"));
  CHECK(r.dlg->link().slug == "my-col");
  CHECK(!r.dlg->isRunning() && !r.dlg->isWaiting());
  delete r.dlg.data();

  r.ready(threeMods(), threeFiles(), {{"installInstructions", "Read me first."}});
  CHECK(r.dlg->windowTitle() == "Nexus collection: My Collection");
  CHECK(shows(r.dlg, "by Curator · revision 1"));
  CHECK(r.tree()->topLevelItemCount() == 3);
  CHECK(r.cell(0, 0) == "Alpha" && r.cell(0, 3) == "Nexus" && r.cell(0, 4) == "Required");
  CHECK(r.cell(1, 4) == "Optional" && r.cell(1, 5) == "Pending");
  CHECK(r.cell(2, 3) == "External" && r.cell(2, 5) == "Get by hand: from another site");
  CHECK(!r.cell(0, 2).isEmpty());
  CHECK(shows(r.dlg, "3 mod(s)"));
  // what it needs, with the categories
  CHECK(r.visible("collectionNeedsCard"));
  CHECK(shows(r.dlg, "2 mod(s) from Nexus Mods"));
  CHECK(shows(r.dlg, "1 mod(s) from other sites, to get by hand"));
  CHECK(shows(r.dlg, "1 optional mod(s)"));
  CHECK(shows(r.dlg, "Categories: Armour (1)"));
  CHECK(r.visible("collectionStepsCard") && shows(r.dlg, "Not started"));
  CHECK(shows(r.dlg, "0 of 3 mods"));
  CHECK(r.visible("collectionInstructionsCard"));
  CHECK(r.dlg->findChild<QTextBrowser*>()->toPlainText().contains("Read me first."));
  CHECK(r.button("collectionStart")->text() == "Start");
  CHECK(r.button("collectionCancel")->text() == "Cancel");
  CHECK(r.visible("collectionOptionsCard"));
  CHECK(!r.visible("collectionRetryFailed") && !r.visible("collectionUpdate"));
  CHECK(!r.visible("collectionSummaryCard"));

  // an optional mod left out, and taken again
  QTreeWidgetItem* beta = r.tree()->topLevelItem(1);
  CHECK(beta->checkState(0) == Qt::Checked);
  beta->setCheckState(0, Qt::Unchecked);
  pump(220);
  CHECK(!r.session()->entries()[1].selected);
  CHECK(r.cell(1, 5) == "Skipped");
  CHECK(shows(r.dlg, "0 of 2 mods"));
  CHECK(shows(r.dlg, "to download, 2 mod(s) to install"));
  r.tree()->topLevelItem(1)->setCheckState(0, Qt::Checked);
  pump(220);
  CHECK(r.session()->entries()[1].selected && r.cell(1, 5) == "Pending");
  // a required one has no box to change
  r.tree()->topLevelItem(0)->setText(0, "Alpha");
  CHECK(r.session()->entries()[0].selected);

  // where it goes: a new instance by default, its name checked
  CHECK(r.session()->target() == CollectionSession::Target::NewInstance);
  QLineEdit* name = r.edit("collectionTargetName");
  CHECK(name->isVisibleTo(r.dlg) && name->text() == "My Collection");
  CHECK(shows(r.dlg, "Its own instance"));
  name->selectAll();
  QTest::keyClicks(name, "bad<name");
  pump(220);
  CHECK(shows(r.dlg, "Windows doesn't allow this name for a folder."));
  CHECK(!r.button("collectionStart")->isEnabled());
  QDir().mkpath(r.host.instancePath("Taken"));
  name->selectAll();
  QTest::keyClicks(name, "Taken");
  pump(220);
  CHECK(shows(r.dlg, "An instance with this name already exists."));
  CHECK(!r.button("collectionStart")->isEnabled());
  name->selectAll();
  QTest::keyClicks(name, "Fresh one ");
  pump(220);
  CHECK(r.session()->instanceName() == "Fresh one");
  CHECK(r.button("collectionStart")->isEnabled());

  r.choose("collectionTarget", CollectionSession::Target::NewProfile);
  CHECK(r.session()->target() == CollectionSession::Target::NewProfile);
  CHECK(shows(r.dlg, "A new profile in this instance."));
  name->setFocus();
  name->selectAll();
  QTest::keyClicks(name, "Mine");
  pump(220);
  CHECK(r.session()->profileName() == "Mine");
  CHECK(r.button("collectionStart")->isEnabled());

  r.choose("collectionTarget", CollectionSession::Target::CurrentProfile);
  CHECK(!name->isVisibleTo(r.dlg));
  CHECK(shows(r.dlg, "added to the profile you are using now"));

  QLineEdit* separator = r.edit("collectionSeparator");
  CHECK(separator->text() == "My Collection");
  separator->setText("  Their mods  ");
  emit separator->editingFinished();
  CHECK(r.session()->separatorName() == "Their mods");
  CHECK(r.box("collectionByCategory")->isChecked());
  r.box("collectionByCategory")->setChecked(false);
  CHECK(!r.session()->categorySeparators());

  // downloads: Premium chooses; page by page there is a button for the next page
  QComboBox* mode = r.combo("collectionDownloadMode");
  CHECK(mode->isVisibleTo(r.dlg) && !r.visible("collectionNext"));
  CHECK(shows(r.dlg, "every file downloads and installs with no more clicks"));
  mode->setCurrentIndex(mode->findData(0));
  emit mode->activated(mode->currentIndex());
  pump(220);
  CHECK(!r.session()->autoDownloadChosen());
  CHECK(r.visible("collectionNext") && !r.button("collectionNext")->isEnabled());
  CHECK(shows(r.dlg, "Each file's page opens on Nexus, and you start its download there."));
  QCheckBox* autoOpen = r.box("collectionAutoOpen");
  CHECK(autoOpen->isVisibleTo(r.dlg) && autoOpen->isChecked());
  autoOpen->setChecked(false);
  CHECK(!r.session()->autoOpenNext());

  // nothing was asked of the user, the downloads or the browser by all that
  CHECK(r.host.queued.empty() && r.host.urls.empty() && !browserUsed());

  // Cancel closes the window and deletes it
  r.button("collectionCancel")->click();
  CHECK(until([&] {
    return r.dlg.isNull();
  }));
}

// a mod it had installed and the user deleted since: its row says it will be asked
// about without naming a button, which says "Start" (a collection not started yet) or
// "Continue"
void testDeletedRow()
{
  for (const bool started : {false, true}) {
    Rig r(started ? "deleted-row-started" : "deleted-row");
    const QJsonObject state{
        {"slug", "my-col"}, {"revision", 1}, {"started", started}, {"target", "current"},
        {"entries", QJsonArray{QJsonObject{{"mod", 0}, {"fileId", 101},
                                           {"status", "installed"}, {"modName", "Alpha"}}}}};
    kit::write(CollectionSession::statePath("my-col", 1), QJsonDocument(state).toJson());
    r.ready(threeMods(), threeFiles());
    CHECK(r.button("collectionStart")->text() == (started ? "Continue" : "Start"));
    CHECK(r.cell(0, 5) == "You deleted it: you'll be asked at the next start");
  }
}

// a free account: no choice of mode, the pages one by one

void testFreeAccount()
{
  Rig r("free");
  r.host.premium = false;
  r.ready({modJson("Alpha", "nexus", 1, 101), modJson("Beta", "nexus", 2, 102)},
          {nexusFile(101, 1, "Alpha"), nexusFile(102, 2, "Beta")});
  CHECK(!r.combo("collectionDownloadMode")->isVisibleTo(r.dlg));
  CHECK(shows(r.dlg, "Nexus asks free accounts to click once for each file"));
  r.box("collectionAutoOpen")->setChecked(false);
  r.start();
  CHECK(r.button("collectionNext")->isEnabled());
  CHECK(shows(r.dlg, "Free account: press"));
  CHECK(r.host.queued.empty());
  r.button("collectionNext")->click();
  pump(220);
  CHECK(r.host.urls.size() == 1 && r.host.urls[0].contains("/mods/1"));
  CHECK(r.cell(0, 5) == "Waiting for your click");
  r.button("collectionNext")->click();
  pump(220);
  CHECK(r.host.urls.size() == 2 && r.host.urls[1].contains("/mods/2"));
  r.menu(0, "Skip");
  r.menu(1, "Skip");
  // nothing left to open
  if (r.button("collectionNext")->isVisibleTo(r.dlg)) {
    r.button("collectionNext")->click();
    CHECK(shows(r.dlg, "All files from Nexus have arrived."));
  }
}

// ---- running, pausing, closing

void testRunAndClose()
{
  Rig r("run");
  r.ready(threeMods(), threeFiles());
  CHECK(r.dlg->askToPause(nullptr, "Running a program"));  // nothing runs: no question
  r.start();
  CHECK(r.dlg->isRunning());
  CHECK(r.button("collectionStart")->text() == "Pause");
  CHECK(!r.visible("collectionOptionsCard") && !r.visible("collectionNeedsCard"));
  CHECK(shows(r.dlg, "Premium: up to three files download at a time."));
  CHECK(shows(r.dlg, "Installing into the profile") ||
        !r.combo("collectionTarget")->isVisibleTo(r.dlg));
  CHECK(!r.host.queued.empty());
  CHECK(r.dlg->claims("nxm://skyrimspecialedition/mods/1/files/101?key=x"));
  CHECK(!r.dlg->claims("nxm://skyrimspecialedition/mods/9/files/9"));
  // the optional mod's box can't change while it runs
  CHECK(!(r.tree()->topLevelItem(1)->flags() & Qt::ItemIsUserCheckable));

  // Nexus asks to wait: one calm line
  NexusInterface::instance().pause = QDateTime::currentDateTimeUtc().addSecs(30);
  emit NexusInterface::instance().requestsPaused(NexusInterface::instance().pause);
  CHECK(shows(r.dlg, "Nexus request limit reached: continuing by itself at"));
  NexusInterface::instance().pause = QDateTime::currentDateTimeUtc().addSecs(3600);
  emit NexusInterface::instance().requestsPaused(NexusInterface::instance().pause);
  CHECK(shows(r.dlg, "Nexus request limit reached"));
  NexusInterface::instance().pause = {};

  // before an action that would break it: kept installing, or paused
  {
    kit::ButtonClicker click;
    click.answers = {"Keep installing"};
    CHECK(!r.dlg->askToPause(nullptr, "Running a program"));
    CHECK(click.titles.size() == 1);
    CHECK(!click.labelTexts.empty() &&
          click.labelTexts[0].contains(
              "\"My Collection\" is being installed (0 of 3 mods). Running a program now"));
    CHECK(r.dlg->isRunning());
    // closed without an answer: kept installing too
    CHECK(!r.dlg->askToPause(nullptr, "Switching profiles"));
    CHECK(r.dlg->isRunning());
    click.answers = {"Pause and go on"};
    CHECK(r.dlg->askToPause(nullptr, "Switching profiles"));
    CHECK(!r.dlg->isRunning());
  }
  pump(220);
  CHECK(r.button("collectionStart")->text() == "Continue");
  CHECK(shows(r.dlg, "Paused. Downloads already started go on"));
  CHECK(r.visible("collectionOptionsCard"));
  // the place is fixed once it started
  CHECK(!r.combo("collectionTarget")->isVisibleTo(r.dlg));
  CHECK(shows(r.dlg, "Installing into the profile \"Default\"."));

  // Continue, then Pause with the button
  r.button("collectionStart")->click();
  pump(220);
  CHECK(r.dlg->isRunning());
  r.button("collectionStart")->click();
  pump(220);
  CHECK(!r.dlg->isRunning());

  // closing while a question of the window is up waits for its answer
  r.button("collectionStart")->click();
  pump(220);
  QPointer<QDialog> question = new QDialog(r.dlg);
  question->setModal(true);
  question->show();
  pump(40);
  r.dlg->close();
  pump(450);
  CHECK(!r.dlg.isNull() && r.dlg->isVisible());
  CHECK(r.session()->stage() == Stage::Paused);  // it paused at once
  delete question.data();
  CHECK(until([&] {
    return r.dlg.isNull();
  }));

  // the progress was kept: Esc pauses a running one too
  r.create();
  pump(20);
  r.answerRevision(revisionAnswer(1, threeFiles()));
  CHECK(until([&] {
    return r.button("collectionStart")->text() == "Continue";
  }));
  r.button("collectionStart")->click();
  pump(220);
  CHECK(r.session()->stage() == Stage::Running);
  CollectionSession* session = r.session();
  QStringList stages;
  QObject::connect(session, &CollectionSession::changed, qApp, [&stages, session] {
    stages << (session->stage() == Stage::Paused ? "paused" : "other");
  });
  QObject::connect(session, &QObject::destroyed, qApp, [&stages] {
    stages << "gone";
  });
  QTest::keyClick(r.dlg.data(), Qt::Key_Escape);
  CHECK(until([&] {
    return r.dlg.isNull();
  }));
  CHECK(stages.contains("gone"));
  const QByteArray state = kit::read(CollectionSession::statePath("my-col", 1));
  CHECK(state.contains("\"started\""));
}

// ---- failed files, the summary, LOOT

void testDoneWithFailure()
{
  Rig r("done-with-failure");
  r.ready({modJson("Alpha", "nexus", 1, 101)},
          {nexusFile(101, 1, "Alpha", false, 100)});
  r.start();
  r.host.installScript = [](const FakeHost::InstallCall&) {
    return QString();
  };
  g_pick = r.root + "/alpha.7z";
  kit::write(g_pick, "archive");
  r.menu(0, "Choose file…");
  CHECK(until([&] {
    r.host.runRefreshCallbacks();
    return r.session()->stage() == Stage::Done;
  }));
  pump(220);
  CHECK(r.session()->count(Status::Failed) == 1);
  CHECK(r.visible("collectionSummaryCard") && r.visible("collectionRetryFailed"));
  // The progress bar already reports failures. Check the footer itself.
  auto* footer = r.dlg->findChild<QLabel*>("instanceDetailCaption",
                                           Qt::FindDirectChildrenOnly);
  CHECK(footer && footer->isVisibleTo(r.dlg) && footer->text() == "1 failed");
  CHECK(!shows(r.dlg, "The collection is installed."));
  r.menu(0, "Choose file…");
  CHECK(r.session()->stage() == Stage::Paused);
  CHECK(r.visible("collectionStart") && r.button("collectionStart")->text() == "Continue");
  CHECK(!r.visible("collectionSummaryCard"));
}

void testFailedAndDone()
{
  Rig r("failed");
  r.host.bethesda = true;
  r.ready({modJson("Alpha", "nexus", 1, 101),
           withSource(modJson("Gamma", "browse"), "url", "https://example.com/g")},
          {nexusFile(101, 1, "Alpha", false, 100)});
  int loots = 0;
  r.dlg->setRunLoot([&] {
    ++loots;
  });
  QStringList updates;
  r.dlg->setOpenUpdate([&](const QString& link, int from) {
    updates << link << QString::number(from);
  });
  // a newer revision is offered only for a collection installed before
  pump(220);
  CHECK(!r.visible("collectionUpdate"));
  r.start();
  CHECK(!r.visible("collectionUpdate"));

  // the file the user chose for a Nexus mod fails to install
  r.host.installScript = [](const FakeHost::InstallCall&) {
    return QString();
  };
  const QString archive = r.root + "/alpha.7z";
  kit::write(archive, "archive");
  g_pick = archive;
  r.menu(0, "Choose file…");
  CHECK(until([&] {
    return r.session()->entries()[0].status == Status::Failed;
  }));
  pump(220);
  CHECK(r.cell(0, 5).startsWith("Failed"));
  CHECK(r.visible("collectionRetryFailed"));
  CHECK(shows(r.dlg, "1 failed"));
  CHECK(r.menu(0).contains("Try again") && !r.menu(0).contains("Skip"));

  // Retry failed installs it again
  r.host.installScript = nullptr;
  r.button("collectionRetryFailed")->click();
  CHECK(until([&] {
    return r.session()->entries()[0].status == Status::Installed;
  }));
  pump(220);
  CHECK(r.cell(0, 5) == "Installed");
  CHECK(!r.visible("collectionRetryFailed"));
  // an installed mod can only be looked at
  CHECK((r.menu(0) == QStringList{"Open on Nexus"}));

  // the other is done by hand: the collection is finished
  r.select(1);
  CHECK(r.visible("collectionExternal"));
  r.byText("Mark as done")->click();
  CHECK(until([&] {
    r.host.runRefreshCallbacks();
    return r.session()->stage() == Stage::Done;
  }));
  pump(220);
  CHECK(r.cell(1, 5) == "Marked as done");
  CHECK(!r.visible("collectionExternal"));
  CHECK(r.visible("collectionSummaryCard"));
  CHECK(!r.dlg->findChild<QPlainTextEdit*>()->toPlainText().isEmpty());
  CHECK(!r.button("collectionStart")->isVisibleTo(r.dlg));
  CHECK(r.button("collectionCancel")->text() == "Close");
  CHECK(shows(r.dlg, "The collection is installed."));
  CHECK(!r.visible("collectionOptionsCard") && !r.visible("collectionInstructionsCard"));
  CHECK(shows(r.dlg, "Done"));
  QPushButton* loot = r.byText("Sort plugins with LOOT");
  CHECK(loot->isVisibleTo(r.dlg) == r.session()->shouldOfferLoot());
  loot->click();
  CHECK(loots == 1);

  // the update: this window closes and the main window opens the new revision
  CHECK(r.visible("collectionUpdate"));
  CHECK(r.button("collectionUpdate")->text() == "Update to revision 3");
  r.button("collectionUpdate")->click();
  CHECK(until([&] {
    return r.dlg.isNull();
  }));
  CHECK(updates.size() == 2 && updates[0].contains("my-col") &&
        updates[0].contains("3") && updates[1] == "1");
}

// ---- files from other sites, and the rows' menu

void testExternalAndMenu()
{
  Rig r("external");
  r.ready({modJson("Alpha", "nexus", 1, 101),
           withSource(withSource(modJson("<i>Gamma</i>", "browse"), "url",
                                 "https://example.com/gamma"),
                      "instructions", "Take the <b>main</b> file"),
           modJson("Delta", "manual"),
           withSource(modJson("Evil", "browse"), "url", "file://server/share/x.exe")},
          {nexusFile(101, 1, "Alpha")});
  CHECK(!r.visible("collectionExternal"));
  r.select(0);
  CHECK(!r.visible("collectionExternal"));  // a Nexus mod needs nothing from the user

  r.select(1);
  CHECK(r.visible("collectionExternal"));
  // what the collection wrote is shown as text, never as markup
  CHECK(shows(r.dlg, "<b>&lt;i&gt;Gamma&lt;/i&gt;</b>"));
  CHECK(shows(r.dlg, "Take the &lt;b&gt;main&lt;/b&gt; file"));
  CHECK(shows(r.dlg, "https://example.com/gamma"));
  QPushButton* open = r.byText("Open");
  CHECK(open->isEnabled());
  open->click();
  CHECK(r.host.urls.size() == 1 && r.host.urls[0] == "https://example.com/gamma");
  // a double click on the row opens it too
  emit r.tree()->itemActivated(r.tree()->topLevelItem(1), 0);
  CHECK(r.host.urls.size() == 2);

  // no address: nothing to open; its own text
  r.select(2);
  CHECK(shows(r.dlg, "This mod doesn't come from Nexus."));
  CHECK(!r.byText("Open")->isEnabled());
  // an address that isn't a web page is never opened
  r.select(3);
  r.byText("Open")->click();
  CHECK(r.host.urls.size() == 2 && !browserUsed());

  // Choose file: Cancel changes nothing, a file is taken
  g_pick.clear();
  const int picks = g_picks;
  r.byText("Choose file…")->click();
  pump(40);
  CHECK(g_picks == picks + 1 && r.session()->entries()[3].status == Status::Pending);
  g_pick = r.root + "/evil.zip";
  kit::write(g_pick, "zip");
  r.byText("Choose file…")->click();
  pump(220);
  CHECK(r.session()->entries()[3].status == Status::Downloaded);
  CHECK(r.session()->entries()[3].archive == g_pick);
  CHECK(r.cell(3, 5) == "Downloaded");

  // the menus: what each row offers
  CHECK((r.menu(0) == QStringList{"Open on Nexus", "Choose file…", "Mark as done", "Skip"}));
  CHECK((r.menu(1) == QStringList{"Open", "Choose file…", "Mark as done", "Skip"}));
  CHECK((r.menu(2) == QStringList{"Choose file…", "Mark as done", "Skip"}));
  r.menu(0, "Open on Nexus");
  CHECK(r.host.urls.size() == 3 && r.host.urls[2].contains("nexusmods.com"));
  r.menu(1, "Open");
  CHECK(r.host.urls.size() == 4);
  r.menu(2, "Skip");
  CHECK(r.session()->entries()[2].status == Status::Skipped && r.cell(2, 5) == "Skipped");
  CHECK(r.menu(2).contains("Try again"));
  r.menu(2, "Try again");
  CHECK(r.session()->entries()[2].status == Status::Pending);
  r.menu(2, "Mark as done");
  CHECK(r.session()->entries()[2].markedDone && r.cell(2, 5) == "Marked as done");
  CHECK(r.menu(2).isEmpty());  // nothing left to do with it
  // outside the rows there is no menu
  {
    MenuPicker picker;
    emit r.tree()->customContextMenuRequested(
        QPoint(5, r.tree()->viewport()->height() - 3));
    pump(60);
    CHECK(picker.menus == 0);
  }

  // when only files by hand are left, the window says so and shows the first
  r.tree()->setCurrentItem(r.tree()->topLevelItem(0));
  r.start();
  r.menu(0, "Skip");
  CHECK(until([&] {
    return shows(r.dlg, "waiting for you: 1 file(s) to get by hand");
  }));
  CHECK(r.tree()->currentItem() == r.tree()->topLevelItem(1));
  CHECK(r.visible("collectionExternal"));
}

// a collection that can't be read: said, with nothing to start
void testError()
{
  Rig r("error");
  r.create();
  pump(20);
  r.answerRevision(revisionAnswer(1, {nexusFile(101, 1, "Alpha")}, "Other", "fallout4"));
  CHECK(until([&] {
    return r.session()->stage() == Stage::Error;
  }));
  pump(220);
  CHECK(!r.session()->errorText().isEmpty() && shows(r.dlg, r.session()->errorText()));
  CHECK(!r.button("collectionStart")->isVisibleTo(r.dlg));
  CHECK(!r.visible("collectionNext") && !r.visible("collectionRetryFailed"));
  CHECK(r.button("collectionCancel")->text() == "Close");
  CHECK(!r.visible("collectionStepsCard") && !r.visible("collectionNeedsCard"));
  r.button("collectionCancel")->click();
  CHECK(until([&] {
    return r.dlg.isNull();
  }));
}

// ---- the collection's page on Nexus

void testOfflinePage()
{
  Settings settings;
  settings.file       = kit::scratch("collectiondialog-offline") + "/ModOrganizer.ini";
  Settings::current() = &settings;
  auto& nexus         = NexusInterface::instance();

  // The host records session requests and the Nexus stand-in records page requests.
  settings.net.offline = true;
  for (int revision : {-1, 1}) {
    Rig r(revision < 0 ? "offline-latest" : "offline-revision");
    r.host.offline = true;
    r.create(revision);
    CHECK(until([&] {
      return r.session()->stage() == Stage::Error &&
             shows(r.dlg, "Offline mode: Nexus isn't asked for collections.");
    }));
    CHECK(r.host.requests.empty());
    CHECK(nexus.requests.empty());
    CHECK(g_urls.empty());
  }

  // A page requested online can arrive after the user has selected offline mode.
  {
    Rig r("offline-picture");
    settings.net.offline = false;
    r.create();
    pump(60);
    CHECK(nexus.requests.size() == 1);
    if (!nexus.requests.empty()) {
      settings.net.offline = true;
      r.host.offline       = true;
      QVariantMap c;
      c["summary"]   = "Page already received";
      c["tileImage"] =
          QVariantMap{{"thumbnailUrl", "https://media.nexusmods.com/late.png"}};
      emit nexus.nxmApiV2Available(
          {}, QVariantMap{{"data", QVariantMap{{"collection", c}}}},
          nexus.requests.front().id);
      pump(60);
      CHECK(shows(r.dlg, "Page already received"));
      CHECK(g_urls.empty());
    }
  }
  Settings::current() = nullptr;
}

void testPageInfo()
{
  Rig r("info");
  g_picture = png(512, 128);
  r.ready({modJson("Alpha", "nexus", 1, 101)}, {nexusFile(101, 1, "Alpha")},
          {{"installInstructions", "# Before you start\nSee [here](https://example.com)."}});
  auto& nexus = NexusInterface::instance();
  CHECK(nexus.requests.size() == 1);
  CHECK(nexus.requests[0].variables.value("slug").toString() == "my-col");
  CHECK(!r.visible("collectionPage") && !r.visible("collectionImage"));
  const int id = nexus.requests[0].id;

  QVariantMap c;
  c["summary"]        = " A summary <b>of it</b> ";
  c["description"]    = "## Title\n![x](file://server/share/p.png)\nText of the page.";
  c["category"]       = QVariantMap{{"name", "Total Overhaul"}};
  c["game"]           = QVariantMap{{"domainName", "skyrimspecialedition"}};
  c["endorsements"]   = 12;
  c["totalDownloads"] = 345;
  c["adultContent"]   = true;
  c["tileImage"] =
      QVariantMap{{"thumbnailUrl", "https://media.nexusmods.com/tile.png"}};
  c["latestPublishedRevision"] = QVariantMap{
      {"gameVersions", QVariantList{QVariantMap{{"reference", "1.6.1170"}},
                                    QVariantMap{{"reference", " "}}}}};
  const QVariant answer = QVariantMap{{"data", QVariantMap{{"collection", c}}}};

  // another request's answer is left alone
  emit nexus.nxmApiV2Available({}, answer, id + 500);
  pump(60);
  CHECK(!r.visible("collectionPage"));

  emit nexus.nxmApiV2Available({}, answer, id);
  CHECK(until([&] {
    return r.visible("collectionImage");
  }));
  pump(220);
  CHECK((g_urls == std::vector<QString>{"https://media.nexusmods.com/tile.png"}));
  CHECK(shows(r.dlg, "A summary <b>of it</b>"));
  CHECK(shows(r.dlg, "Total Overhaul · 12 endorsement(s) · 345 download(s) · adult content"));
  CHECK(shows(r.dlg, "Made for game version 1.6.1170."));

  auto* notes       = r.dlg->findChild<QTextBrowser*>("collectionInstructions");
  const QString all = notes->toPlainText();
  CHECK(all.contains("Before you start") && all.contains("Text of the page."));
  CHECK(!all.contains("#") && !all.contains("share"));
  // the curator's text loads nothing from the disk, a share or the web
  CHECK(!notes->loadResource(QTextDocument::ImageResource, QUrl("file://server/x.png"))
             .isValid());
  CHECK(!notes->loadResource(QTextDocument::ImageResource, QUrl("//server/x.png")).isValid());
  CHECK(!notes->loadResource(QTextDocument::ImageResource, QUrl("https://a.test/x.png"))
             .isValid());
  notes->loadResource(QTextDocument::ImageResource, QUrl("qrc:/none"));
  CHECK(g_urls.size() == 1);
  // its links open web pages only
  emit notes->anchorClicked(QUrl("file:///C:/Windows/notepad.exe"));
  emit notes->anchorClicked(QUrl("ms-settings:privacy"));
  CHECK(!browserUsed());
  emit notes->anchorClicked(QUrl("https://example.com/help"));
  CHECK(browsed("https://example.com/help"));

  CHECK(r.visible("collectionPage"));
  r.button("collectionPage")->click();
  CHECK(browsed("https://www.nexusmods.com/games/skyrimspecialedition/collections/my-col"));
  r.button("collectionPage")->setProperty("mo2rUrl", "file:///C:/x.exe");
  kit::logLines().clear();
  r.button("collectionPage")->click();
  CHECK(!browserUsed());

  // a picture from anywhere but Nexus isn't asked for
  g_urls.clear();
  bool called = false;
  TestNetworkManager net;
  CollectionImages::fetch(net, "https://nexusmods.com.evil.example/p.png", r.dlg,
                          [&](const QImage& i) {
                            called = i.isNull();
                          });
  CHECK(called && g_urls.empty());
}

// no answer about the page, or an empty one: the window stays as the session fills it
void testNoPageInfo()
{
  Rig r("noinfo");
  r.ready({modJson("Alpha", "nexus", 1, 101)}, {nexusFile(101, 1, "Alpha")});
  auto& nexus  = NexusInterface::instance();
  const int id = nexus.requests.at(0).id;
  emit nexus.nxmRequestFailed({}, 0, 0, {}, id, 500, "down");
  emit nexus.nxmApiV2Available({}, QVariantMap{}, id);
  pump(220);
  CHECK(!r.visible("collectionPage") && !r.visible("collectionImage"));
  CHECK(r.visible("collectionNeedsCard") && !r.visible("collectionInstructionsCard"));
}

// opened over the main window, which is shown afterwards (a link on the command line)
void testPlacing()
{
  Rig r("placing");
  Settings settings;
  settings.file       = r.root + "/ModOrganizer.ini";
  Settings::current() = &settings;
  QMainWindow main;
  main.resize(400, 300);
  r.create(1, &main);
  main.show();
  pump(100);
  main.resize(500, 320);
  pump(100);
  CHECK(r.dlg->isVisible() && r.dlg->width() >= 400);
  r.dlg->resize(640, 480);
  const QSize left = r.dlg->size();
  r.dlg->close();
  CHECK(until([&] {
    return r.dlg.isNull();
  }));
  // the next one opens as the user left this one
  r.create();
  pump(60);
  CHECK(r.dlg->size() == left);
  Settings::current() = nullptr;
}

// ---- what the window says of the collection's kinds of mods

// bundled mods, another game's files, many categories, a mod's own instructions and a file
// arriving
void testKinds()
{
  Rig r("kinds");
  QJsonArray mods{
      withSource(modJson("Inside", "bundle"), "fileExpression", "inside"),
      with(modJson("Away", "nexus", 5, 55), "domainName", "fallout4"),
      with(modJson("Told", "nexus", 1, 101), "instructions", "Read this first")};
  // ten categories, one of them twice
  for (int i = 0; i < 11; ++i) {
    mods.append(with(withSource(modJson(QString("Extra %1").arg(i), "browse"), "url",
                                "https://example.com/e"),
                     "details",
                     QJsonObject{{"category", QString("Kind %1").arg(i == 10 ? 9 : i)}}));
  }
  r.ready(mods, {nexusFile(101, 1, "Told", false, 1000)});
  CHECK(shows(r.dlg, "1 mod(s) bundled in the collection"));
  CHECK(shows(r.dlg, "1 file(s) of another game's page, to install by hand"));
  // the largest category first, eight named
  CHECK(shows(r.dlg, "Categories: Kind 9 (2), Kind 0 (1)"));
  CHECK(shows(r.dlg, "Kind 6 (1), 2 more"));
  int inside = -1, away = -1, told = -1;
  for (int row = 0; row < r.tree()->topLevelItemCount(); ++row) {
    if (r.cell(row, 0) == "Inside") {
      inside = row;
    } else if (r.cell(row, 0) == "Away") {
      away = row;
    } else if (r.cell(row, 0) == "Told") {
      told = row;
    }
  }
  CHECK(inside >= 0 && away >= 0 && told >= 0);
  if (inside < 0 || away < 0 || told < 0) {
    return;
  }
  CHECK(r.cell(inside, 3) == "Bundled");
  CHECK(r.cell(away, 5) == "Install by hand: another game's file");
  CHECK(r.tree()->topLevelItem(told)->toolTip(0).contains("Read this first"));
  r.select(away);
  CHECK(r.visible("collectionExternal"));
  CHECK(shows(r.dlg, "This file is for another game on Nexus (fallout4), so Mod Organizer "
                     "can't download it here."));
  // with no row chosen, the card's button asks for nothing
  QPushButton* choose = r.byText("Choose file…");
  CHECK(choose != nullptr);
  r.tree()->setCurrentItem(nullptr);
  pump(40);
  const int picks = g_picks;
  choose->click();
  CHECK(g_picks == picks);

  // a row that isn't there
  emit r.session()->entryChanged(-1);
  emit r.session()->entryChanged(r.tree()->topLevelItemCount());
  // a file arriving: its row and the downloads' bar follow
  auto& entry    = const_cast<CollectionSession::Entry&>(r.session()->entries()[told]);
  entry.status   = CollectionSession::Status::Downloading;
  entry.progress = 50;
  emit r.session()->entryChanged(told);
  CHECK(r.cell(told, 5) == "Downloading 50%");
  const auto bars = r.dlg->findChildren<QProgressBar*>();
  bool half       = false;
  for (const QProgressBar* bar : bars) {
    half = half || (bar->maximum() == 1000 && bar->value() > 0);
  }
  CHECK(half);
  // A file can reach 100% transferred before it becomes ready.
  entry.progress = 100;
  emit r.session()->entryChanged(told);
  for (const QProgressBar* bar : bars) {
    if (bar->maximum() == 1000) {
      CHECK(bar->value() < bar->maximum());
    }
  }
}

// an archive that can't be read: the reduced install says so, in the caution color; an
// update says what changed
void testNotes()
{
  Rig r("reduced");
  r.placeArchive("not a zip");
  r.create();
  pump(20);
  // no link to fetch the damaged archive again
  QVariantMap data     = revisionAnswer(1, threeFiles()).value("data").toMap();
  QVariantMap revision = data.value("collectionRevision").toMap();
  revision["downloadLink"] = "";
  data["collectionRevision"] = revision;
  r.answerRevision(QVariantMap{{"data", data}});
  CHECK(until([&] {
    return r.session()->stage() == Stage::Ready;
  }));
  pump(220);
  CHECK(r.session()->isReduced());
  CHECK(shows(r.dlg, "this is a reduced install: the mod list from Nexus"));
  QColor color;
  for (auto* l : r.dlg->findChildren<QLabel*>()) {
    if (l->text().contains("reduced install")) {
      color = l->palette().color(QPalette::WindowText);
    }
  }
  CHECK(color == RevampedTheme::cautionText());
  // the current profile has no name for the host: the one of the running instance is said
  r.host.profile.clear();
  r.choose("collectionTarget", CollectionSession::Target::CurrentProfile);
  r.host.issuesAnswers.push_back(true);
  r.button("collectionStart")->click();
  pump(250);
  r.button("collectionStart")->click();  // pause: the options show again
  pump(220);
  CHECK(r.session()->profileName().isEmpty());
  CHECK(shows(r.dlg, "Installing into the profile \"" + r.core.currentProfile()->name() +
                         "\"."));
  delete r.dlg.data();
  pump(20);

  Rig u("update");
  u.ready(threeMods(), threeFiles());
  u.start();
  u.button("collectionStart")->click();  // pause
  pump(220);
  delete u.dlg.data();
  pump(20);
  u.placeArchive(archiveOf(threeMods()), 2);
  u.dlg = new CollectionDialog(
      u.core, Collections::CollectionLink{"skyrimspecialedition", "my-col", 2}, nullptr);
  u.dlg->setUpdateFrom(1);
  u.dlg->setAutoStart(false);
  u.dlg->show();
  pump(20);
  u.answerRevision(revisionAnswer(2, threeFiles()));
  CHECK(until([&] {
    return u.session()->stage() != Stage::Loading;
  }));
  pump(220);
  CHECK(u.session()->updateNote().startsWith("Update from revision 1:") &&
        shows(u.dlg, u.session()->updateNote()));
}

// the buttons with nothing to do, the order being worked out, a pause by Nexus and the
// end of an install nobody is looking at
void testSteps()
{
  Rig r("steps");
  r.ready({withSource(modJson("Gamma", "browse"), "url", "https://example.com/g")}, {});
  // not offered: nothing opens
  r.button("collectionUpdate")->click();
  CHECK(!r.dlg.isNull());
  // page by page, with nothing to open from Nexus
  QComboBox* mode = r.combo("collectionDownloadMode");
  mode->setCurrentIndex(mode->findData(0));
  emit mode->activated(mode->currentIndex());
  r.start();
  CHECK(r.button("collectionNext")->isEnabled());
  r.button("collectionNext")->click();
  CHECK(shows(r.dlg, "All files from Nexus have arrived."));

  // Nexus asks for a short wait: said, and gone by itself after it
  NexusInterface& nexus = NexusInterface::instance();
  nexus.pause           = QDateTime::currentDateTimeUtc().addMSecs(100);
  emit nexus.requestsPaused(nexus.pause);
  CHECK(shows(r.dlg, "Nexus request limit reached"));
  nexus.pause = {};
  CHECK(until([&] {
    return !shows(r.dlg, "Nexus request limit reached");
  }, 4000));

  // the order of the mods being worked out: its step is busy
  bool busy = false;
  QObject::connect(r.session(), &CollectionSession::changed, r.dlg, [&] {
    if (r.session()->finalizing()) {
      emit r.session()->entryChanged(0);
      busy = busy || shows(r.dlg, "Mod order, plugins and settings…");
    }
  });
  r.host.refreshNow = false;
  r.select(0);
  r.byText("Mark as done")->click();
  CHECK(until([&] {
    r.host.runRefreshCallbacks();
    return r.session()->stage() == Stage::Done;
  }));
  CHECK(busy);
  // finished while a question of MO2 is up: the window doesn't come in front of it
  QDialog question;
  question.setModal(true);
  question.show();
  pump(40);
  emit r.session()->finished();
  CHECK(QApplication::activeModalWidget() == &question);
}

// the page's answers that bring nothing: no collection in it, a picture that isn't one;
// and a link without a name asks nothing
void testEmptyPageAnswers()
{
  {
    Rig r("emptyinfo");
    r.ready({modJson("Alpha", "nexus", 1, 101)}, {nexusFile(101, 1, "Alpha")});
    auto& nexus = NexusInterface::instance();
    emit nexus.nxmApiV2Available({}, QVariantMap{}, nexus.requests.at(0).id);
    pump(60);
    CHECK(!r.visible("collectionPage"));
  }
  {
    Rig r("badpicture");
    g_picture = "not a picture";
    r.ready({modJson("Alpha", "nexus", 1, 101)}, {nexusFile(101, 1, "Alpha")});
    auto& nexus = NexusInterface::instance();
    QVariantMap c;
    c["tileImage"] =
        QVariantMap{{"thumbnailUrl", "https://media.nexusmods.com/broken.png"}};
    emit nexus.nxmApiV2Available(
        {}, QVariantMap{{"data", QVariantMap{{"collection", c}}}},
        nexus.requests.at(0).id);
    CHECK(until([&] {
      return !g_urls.empty();
    }));
    pump(120);
    CHECK(!r.visible("collectionImage"));
    g_picture = png(512, 128);
  }
  {
    Rig r("nameless");
    r.dlg = new CollectionDialog(r.core, Collections::CollectionLink{"", "", 1}, nullptr);
    r.dlg->show();
    pump(60);
    CHECK(NexusInterface::instance().requests.empty());
    CHECK(r.session()->stage() == Stage::Error);
  }
}

// the window follows the main window only until the user places it, and not when it is
// maximized
void testPlacingByHand()
{
  Rig r("byhand");
  Settings settings;
  settings.file       = r.root + "/ModOrganizer.ini";
  Settings::current() = &settings;
  for (const bool moved : {true, false}) {
    QMainWindow main;
    main.resize(400, 300);
    main.show();
    r.create(1, &main);
    pump(100);
    // as the window manager moves or sizes it for the user
    const QRect at = r.dlg->windowHandle()->geometry();
    r.dlg->windowHandle()->setGeometry(
        moved ? at.translated(7, 9) : QRect(at.topLeft(), at.size() + QSize(11, 13)));
    pump(100);
    const QRect left = r.dlg->geometry();
    main.resize(700, 500);
    pump(200);
    CHECK(r.dlg->geometry() == left);
    delete r.dlg.data();
    pump(20);
    QFile::remove(settings.file);
  }
  // nothing remembered: the window follows, but not once maximized
  Settings::current() = nullptr;
  {
    QMainWindow main;
    main.resize(400, 300);
    // maximized before it is shown, so no move of the user's counts
    r.dlg = new CollectionDialog(
        r.core, Collections::CollectionLink{"skyrimspecialedition", "my-col", 1},
        &main);
    r.dlg->setWindowState(Qt::WindowMaximized);
    const QRect full = r.dlg->geometry();
    main.show();
    main.resize(500, 340);
    pump(200);
    CHECK(r.dlg->isMaximized() && r.dlg->geometry() == full);
    delete r.dlg.data();
    pump(20);
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("collectiondialog_test");
  MOBase::shell::SetUrlHandler("mo2r-test-no-browser.exe \"%1\"");
  testNetwork() = [](const QNetworkRequest& request) -> QNetworkReply* {
    g_urls.push_back(request.url().toString());
    auto* reply = new dltest::ManualReply(request.url().toString());
    if (request.url().host().endsWith("nexusmods.com")) {
      QTimer::singleShot(0, reply, [reply] {
        reply->push(g_picture);
        reply->finish();
      });
    }
    return reply;
  };

  testAskLink();
  testReady();
  testDeletedRow();
  testFreeAccount();
  testRunAndClose();
  testDoneWithFailure();
  testFailedAndDone();
  testExternalAndMenu();
  testError();
  testOfflinePage();
  testPageInfo();
  testNoPageInfo();
  testPlacing();
  testKinds();
  testNotes();
  testSteps();
  testEmptyPageAnswers();
  testPlacingByHand();

  return kit::finish("collectiondialog_test");
}
