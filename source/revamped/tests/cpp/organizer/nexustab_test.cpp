// MO2 Revamped: tests for the Nexus tab of the mod information window (modinfodialognexus.cpp)
// (not shipped): the fields and buttons for a mod, the questions to Nexus and its answers, the
// edits (Nexus ID, source game, version, category, custom web page), Endorse and Track, and the
// description window with its links. modinfodialognexus.cpp is part of this source (the browser
// is a stand-in) over the real form and tab base; nexustab_fakes.h stands in for Qt WebEngine,
// the mod, the core and the games. No web engine starts and no address is opened. Offscreen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests nexustab_test
#include "modinfodialognexus.h"

#include "modinfodialogimages.h"
#include "revampedtheme.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_modinfodialog.h"

#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QStyle>
#include <QWhatsThisClickedEvent>

// ---- the stand-in for the browser

namespace
{
QStringList g_opened;
}

namespace MOBase::testshell
{
void Open(const QString& path)
{
  g_opened << path;
}
void Open(const QUrl& url)
{
  g_opened << url.toString();
}
}  // namespace MOBase::testshell

// the form holds the Images page's widgets, which this test never shows
namespace ImagesTabHelpers
{
void Scrollbar::wheelEvent(QWheelEvent*) {}
void ThumbnailsWidget::paintEvent(QPaintEvent*) {}
void ThumbnailsWidget::mousePressEvent(QMouseEvent*) {}
void ThumbnailsWidget::wheelEvent(QWheelEvent*) {}
void ThumbnailsWidget::resizeEvent(QResizeEvent*) {}
void ThumbnailsWidget::keyPressEvent(QKeyEvent*) {}
bool ThumbnailsWidget::event(QEvent* e)
{
  return QWidget::event(e);
}
const QMetaObject* ThumbnailsWidget::metaObject() const
{
  return &QWidget::staticMetaObject;
}
void* ThumbnailsWidget::qt_metacast(const char* name)
{
  return QWidget::qt_metacast(name);
}
int ThumbnailsWidget::qt_metacall(QMetaObject::Call call, int id, void** args)
{
  return QWidget::qt_metacall(call, id, args);
}
}  // namespace ImagesTabHelpers

#define shell testshell
#include "modinfodialognexus.cpp"
#undef shell

namespace
{
using MOBase::EndorsedState;
using MOBase::TrackedState;

// the tab in its form, as the mod information window holds it
struct Rig
{
  MOBase::IPluginGame skyrimSE{"Skyrim Special Edition", "SkyrimSE",
                               {"Skyrim", "Enderal"}};
  MOBase::IPluginGame skyrim{"Skyrim", "Skyrim"};
  MOBase::IPluginGame fallout{"Fallout 4", "Fallout4"};
  PluginContainer plugins;
  OrganizerCore core;
  QDialog dialog;
  Ui::ModInfoDialog ui;
  std::unique_ptr<NexusTab> tab;

  Rig()
  {
    ui.setupUi(&dialog);
    plugins.games = {&fallout, &skyrim, &skyrimSE};
    core.game     = &skyrimSE;
  }

  void make()
  {
    tab = std::make_unique<NexusTab>(ModInfoDialogTabContext(
        core, plugins, &dialog, &ui, ModInfoTabIDs::Nexus, ModInfo::Ptr(), nullptr));
  }

  // as the window does when the mod changes; activate: the tab is the one shown
  void show(const ModInfo::Ptr& mod, bool activate = true)
  {
    if (!tab) {
      make();
    }
    tab->resetFirstActivation();
    tab->setMod(mod, nullptr);
    tab->clear();
    tab->update();
    if (activate) {
      tab->activated();
    }
    fake::calls.clear();
    g_opened.clear();
  }

  QDialog* description()
  {
    for (auto* d : dialog.findChildren<QDialog*>("nexusDescriptionDialog")) {
      return d;
    }
    return nullptr;
  }
  QWebEngineView* browser()
  {
    auto* d = description();
    if (d != nullptr) {
      for (auto* w : d->findChildren<QWidget*>()) {
        if (auto* view = dynamic_cast<QWebEngineView*>(w)) {
          return view;
        }
      }
    }
    return nullptr;
  }
  QString html()
  {
    auto* view = browser();
    return view != nullptr && view->page() != nullptr ? view->page()->html : QString();
  }
  QPushButton* windowButton(const QString& text)
  {
    for (auto* b : description()->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }
  void closeDescription()
  {
    if (auto* d = description()) {
      d->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
  }
};

// a mod with a page on Nexus that was asked about a moment ago
ModInfo::Ptr mod(const QString& name, int id = 100)
{
  auto m         = ModInfo::Ptr::create();
  m->m_name      = name;
  m->m_nexus     = id;
  m->m_version   = "1.0";
  m->m_lastQuery = QDateTime::currentDateTimeUtc();
  return m;
}

void edit(QLineEdit* field, const QString& text)
{
  field->setText(text);
  emit field->editingFinished();
}

// a version as the tool tip writes it
QString shownAs(const char* version)
{
  return MOBase::VersionInfo(version).canonicalString();
}

QString state(const Rig& r)
{
  return r.ui.version->property("versionState").toString();
}

void testConstruction()
{
  {
    Rig r;
    r.make();
    CHECK(!r.ui.endorse->isHidden() && !r.ui.track->isHidden());
    CHECK(!r.tab->usesOriginFiles());
    const auto* validator = r.ui.modID->validator();
    QString text;
    int pos = 0;
    CHECK(validator->validate(text, pos) == QValidator::Acceptable);
    text = "12";
    CHECK(validator->validate(text, pos) == QValidator::Acceptable);
    text = "abc";
    CHECK(validator->validate(text, pos) == QValidator::Invalid);
  }
  {
    Rig r;
    r.core.m_settings.m_nexus.endorsement = false;
    r.core.m_settings.m_nexus.tracked     = false;
    r.make();
    CHECK(r.ui.endorse->isHidden() && r.ui.track->isHidden());
  }
}

void testFields()
{
  Rig r;
  auto a        = mod("A", 100);
  a->m_category = 7;
  a->m_game     = "Skyrim";
  r.show(a, false);

  CHECK(r.ui.modID->text() == "100");
  CHECK(r.ui.category->text() == "7");
  CHECK(r.ui.sourceGame->isEnabled());
  // the managed game and the games it takes mods from, nothing else
  CHECK(r.ui.sourceGame->count() == 2);
  CHECK(r.ui.sourceGame->itemText(0) == "Skyrim Special Edition");
  CHECK(r.ui.sourceGame->itemText(1) == "Skyrim");
  CHECK(r.ui.sourceGame->currentText() == "Skyrim");
  CHECK(r.tab->hasData());
  CHECK(r.ui.showDescription->isEnabled() && r.ui.visitNexus->isEnabled());
  CHECK(r.ui.refresh->isEnabled() && r.ui.track->isEnabled() && r.ui.endorse->isEnabled());
  CHECK(r.ui.visitNexus->toolTip() == "https://nexus.invalid/skyrim/mods/100");
  CHECK(r.ui.showDescription->toolTip().contains("in its own window"));
  // filled when the page is first shown
  CHECK(r.ui.version->text().isEmpty());

  // a mod without a page
  auto b = mod("B", -1);
  r.show(b, false);
  CHECK(r.ui.modID->text().isEmpty());
  CHECK(!r.tab->hasData());
  for (QPushButton* button : {r.ui.showDescription, r.ui.visitNexus, r.ui.refresh,
                              r.ui.track, r.ui.endorse}) {
    CHECK(!button->isEnabled());
  }
  CHECK(r.ui.visitNexus->toolTip() == "This mod has no Nexus ID.");
  CHECK(r.ui.showDescription->toolTip() == "This mod has no Nexus ID.");

  // a web page of its own is data too
  auto c      = mod("C", 0);
  c->m_hasUrl = true;
  c->m_url    = "https://example.invalid/c";
  r.show(c, false);
  CHECK(r.tab->hasData());

  // endorsing is offered until it is done
  const std::pair<EndorsedState, bool> states[] = {
      {EndorsedState::ENDORSED_FALSE, true},
      {EndorsedState::ENDORSED_NEVER, true},
      {EndorsedState::ENDORSED_TRUE, false},
      {EndorsedState::ENDORSED_UNKNOWN, false}};
  for (const auto& [endorsed, offered] : states) {
    auto d        = mod("D");
    d->m_endorsed = endorsed;
    r.show(d, false);
    CHECK(r.ui.endorse->isEnabled() == offered);
  }

  // showing a mod changes nothing in it
  auto e      = mod("E");
  e->m_hasUrl = true;
  fake::calls.clear();
  r.tab->setMod(e, nullptr);
  r.tab->clear();
  r.tab->update();
  CHECK(fake::calls.isEmpty());

  // a game that takes only its own mods has nothing to choose
  Rig own;
  own.core.game = &own.fallout;
  auto f        = mod("F");
  f->m_game     = "Fallout4";
  own.show(f, false);
  CHECK(!own.ui.sourceGame->isEnabled());
  CHECK(own.ui.sourceGame->count() == 1);
  CHECK(own.ui.sourceGame->currentText() == "Fallout 4");
}

void testActivation()
{
  Rig r;
  r.make();
  auto a      = mod("A");
  a->m_url    = "example.invalid/page";
  a->m_hasUrl = true;
  a->m_tracked = TrackedState::TRACKED_TRUE;
  r.tab->setMod(a, nullptr);
  r.tab->clear();
  r.tab->update();
  fake::calls.clear();
  r.tab->activated();
  // asked a moment ago: nothing to ask
  CHECK(fake::calls.filter("request").isEmpty());
  CHECK(r.ui.version->text() == "1.0");
  CHECK(r.ui.hasCustomURL->isChecked() && r.ui.customURL->isEnabled() &&
        r.ui.visitCustomURL->isEnabled());
  CHECK(r.ui.customURL->text() == "example.invalid/page");
  CHECK(r.ui.visitCustomURL->toolTip() == "http://example.invalid/page");
  CHECK(r.ui.track->isChecked() && r.ui.track->text() == "Tracked");

  // once for each time the mod is shown
  fake::calls.clear();
  r.tab->activated();
  CHECK(fake::calls.isEmpty());

  auto b         = mod("B");
  b->m_lastQuery = QDateTime::currentDateTimeUtc().addDays(-2);
  r.tab->setMod(b, nullptr);
  r.tab->resetFirstActivation();
  r.tab->clear();
  r.tab->update();
  fake::calls.clear();
  r.tab->activated();
  CHECK(fake::calls.filter("request") == QStringList{"B: request SkyrimSE 100"});
  CHECK(!r.ui.hasCustomURL->isChecked() && !r.ui.customURL->isEnabled() &&
        !r.ui.visitCustomURL->isEnabled());
  CHECK(!r.ui.track->isChecked() && r.ui.track->text() == "Untracked");

  // one question at a time
  r.tab->resetFirstActivation();
  fake::calls.clear();
  r.tab->activated();
  CHECK(fake::calls.filter("request").isEmpty());
}

void testVersion()
{
  Rig r;
  auto a      = mod("A");
  a->m_newest = "2.0";
  r.show(a);
  CHECK(state(r) == "update");
  CHECK(r.ui.version->toolTip() == "Current version: " + shownAs("2.0"));

  a->m_newest = "0.5";
  emit a->modDetailsUpdated(true);
  CHECK(state(r) == "older");
  CHECK(r.ui.version->toolTip() == "Older on Nexus: " + shownAs("0.5"));

  a->m_newest = "1.0";
  emit a->modDetailsUpdated(true);
  CHECK(state(r) == "current");
  CHECK(r.ui.version->toolTip() == "No update available");

  a->m_newest.clear();
  emit a->modDetailsUpdated(true);
  CHECK(state(r).isEmpty() && r.ui.version->toolTip().isEmpty());

  // typed by the user
  fake::calls.clear();
  edit(r.ui.version, "1.0");
  CHECK(fake::calls.isEmpty());
  a->m_newest = "2.0";
  edit(r.ui.version, "3.0");
  CHECK(fake::calls == QStringList{"A: version 3.0"});
  CHECK(state(r) == "older");

  fake::calls.clear();
  edit(r.ui.category, "12");
  CHECK(fake::calls == QStringList{"A: category 12"});
}

// nothing of the mod shown before stays while Nexus is asked about the next
void testNoLeftovers()
{
  Rig r;
  auto a       = mod("A");
  a->m_newest  = "2.0";
  a->m_tracked = TrackedState::TRACKED_TRUE;
  r.show(a);
  CHECK(state(r) == "update" && r.ui.track->isChecked());

  auto b         = mod("B", 200);
  b->m_lastQuery = {};
  r.show(b);
  CHECK(state(r).isEmpty());
  CHECK(r.ui.version->toolTip().isEmpty());
  CHECK(!r.ui.track->isChecked());

  // nor of the old page when the ID changes
  auto c        = mod("C", 300);
  c->m_newest   = "2.0";
  c->m_tracked  = TrackedState::TRACKED_TRUE;
  c->m_endorsed = EndorsedState::ENDORSED_TRUE;
  r.show(c);
  CHECK(state(r) == "update" && r.ui.track->isChecked() && !r.ui.endorse->isEnabled());
  edit(r.ui.modID, "301");
  CHECK(state(r).isEmpty() && r.ui.version->toolTip().isEmpty());
  CHECK(!r.ui.track->isChecked() && r.ui.track->text() == "Untracked");
}

void testModID()
{
  Rig r;
  auto a = mod("A", -1);
  r.show(a);

  // the same, and no ID either way
  edit(r.ui.modID, "");
  edit(r.ui.modID, "0");
  CHECK(fake::calls.isEmpty());

  edit(r.ui.modID, "55");
  CHECK(fake::calls ==
        QStringList({"A: id 55", "A: query time", "A: request SkyrimSE 55"}));
  CHECK(a->m_lastQuery == QDateTime::fromSecsSinceEpoch(0));
  CHECK(r.tab->hasData() && r.ui.visitNexus->isEnabled());
  CHECK(r.ui.visitNexus->toolTip() == "https://nexus.invalid/skyrimse/mods/55");

  // a new ID is asked about although the last question has no answer yet
  fake::calls.clear();
  edit(r.ui.modID, "56");
  CHECK(fake::calls.filter("request") == QStringList{"A: request SkyrimSE 56"});

  // removed
  fake::calls.clear();
  edit(r.ui.modID, "");
  CHECK(fake::calls == QStringList({"A: id 0", "A: query time"}));
  CHECK(!r.tab->hasData() && !r.ui.visitNexus->isEnabled());

  fake::calls.clear();
  edit(r.ui.modID, "56");
  edit(r.ui.modID, "56");
  CHECK(fake::calls.filter("id") == QStringList{"A: id 56"});
}

void testSourceGame()
{
  Rig r;
  auto a = mod("A");
  r.show(a);
  CHECK(r.ui.sourceGame->currentText() == "Skyrim Special Edition");

  r.ui.sourceGame->setCurrentIndex(1);
  CHECK(fake::calls ==
        QStringList({"A: game Skyrim", "A: query time", "A: request Skyrim 100"}));
  CHECK(r.ui.visitNexus->toolTip() == "https://nexus.invalid/skyrim/mods/100");

  // changed again before the answer: the new game is asked about
  fake::calls.clear();
  r.ui.sourceGame->setCurrentIndex(0);
  CHECK(fake::calls.filter("request") == QStringList{"A: request SkyrimSE 100"});
  CHECK(r.ui.visitNexus->toolTip() == "https://nexus.invalid/skyrimse/mods/100");

  // a name no game has is nobody's
  fake::calls.clear();
  r.ui.sourceGame->addItem("Unknown game", "Unknown");
  r.ui.sourceGame->setCurrentIndex(r.ui.sourceGame->count() - 1);
  CHECK(fake::calls.isEmpty());

  // a mod without a page only changes its game
  auto b = mod("B", -1);
  r.show(b);
  r.ui.sourceGame->setCurrentIndex(1);
  CHECK(fake::calls == QStringList({"B: game Skyrim", "B: query time"}));
}

void testCustomPage()
{
  Rig r;
  auto a   = mod("A", -1);
  a->m_url = "https://example.invalid/a";
  r.show(a);
  CHECK(!r.ui.customURL->isEnabled() && !r.ui.visitCustomURL->isEnabled());
  CHECK(!r.tab->hasData());

  r.ui.hasCustomURL->setChecked(true);
  CHECK(fake::calls == QStringList{"A: custom on"});
  CHECK(r.ui.customURL->isEnabled() && r.ui.visitCustomURL->isEnabled());
  CHECK(r.tab->hasData());
  // the button says where it goes
  CHECK(r.ui.visitCustomURL->toolTip() == "https://example.invalid/a");
  r.ui.visitCustomURL->click();
  CHECK(g_opened == QStringList{"https://example.invalid/a"});

  fake::calls.clear();
  edit(r.ui.customURL, "https://example.invalid/b");
  CHECK(fake::calls == QStringList{"A: url https://example.invalid/b"});
  CHECK(r.ui.visitCustomURL->toolTip() == "https://example.invalid/b");

  // not a web page: nothing opens
  edit(r.ui.customURL, "file:///C:/Windows/notepad.exe");
  g_opened.clear();
  r.ui.visitCustomURL->click();
  CHECK(g_opened.isEmpty());

  r.ui.hasCustomURL->setChecked(false);
  CHECK(!r.ui.customURL->isEnabled() && !r.ui.visitCustomURL->isEnabled());
  CHECK(r.ui.visitCustomURL->toolTip().isEmpty());
  CHECK(!r.tab->hasData());
}

void testButtons()
{
  Rig r;
  auto a      = mod("A");
  a->m_newest = "2.0";
  r.show(a);

  r.ui.visitNexus->click();
  CHECK(g_opened == QStringList{"https://nexus.invalid/skyrimse/mods/100"});

  fake::calls.clear();
  r.ui.refresh->click();
  CHECK(fake::calls == QStringList({"A: query time", "A: request SkyrimSE 100"}));
  emit a->modDetailsUpdated(true);

  fake::calls.clear();
  r.ui.endorse->click();
  CHECK(fake::calls == QStringList{"A: endorse"});
  CHECK(r.core.askedFrom == &r.dialog);

  fake::calls.clear();
  r.ui.track->click();
  CHECK(fake::calls == QStringList{"A: track"});
  // tracked once Nexus says so
  CHECK(!r.ui.track->isChecked() && r.ui.track->text() == "Untracked");
  a->m_tracked = TrackedState::TRACKED_TRUE;
  emit a->modDetailsUpdated(true);
  CHECK(r.ui.track->isChecked() && r.ui.track->text() == "Tracked");
  fake::calls.clear();
  r.ui.track->click();
  CHECK(fake::calls == QStringList{"A: untrack"});
  CHECK(r.ui.track->isChecked() && r.ui.track->text() == "Tracked");

  // not signed in: the buttons stay as the mod is, and act after the sign-in, even with
  // the window closed
  r.core.loggedIn = false;
  a->m_tracked    = TrackedState::TRACKED_FALSE;
  emit a->modDetailsUpdated(true);
  fake::calls.clear();
  r.ui.track->click();
  CHECK(!r.ui.track->isChecked() && r.ui.track->text() == "Untracked");
  r.ui.endorse->click();
  CHECK(fake::calls.isEmpty() && r.core.waiting.size() == 2);
  r.tab.reset();
  a.reset();
  for (auto& f : r.core.waiting) {
    f();
  }
  CHECK(fake::calls == QStringList({"A: track", "A: endorse"}));
}

// no ID: the buttons are off, and their actions do nothing even so
void testNoID()
{
  Rig r;
  auto a = mod("A", -1);
  r.show(a);
  r.ui.visitNexus->setEnabled(true);
  r.ui.refresh->setEnabled(true);
  kit::logLines().clear();
  r.ui.visitNexus->click();
  r.ui.refresh->click();
  CHECK(g_opened.isEmpty() && fake::calls.isEmpty());
  CHECK(kit::logHas("no valid Nexus ID"));
}

void testDescription()
{
  Rig r;
  auto a           = mod("First <mod>");
  a->m_description = "[b]Bold[/b] words";
  r.show(a);
  CHECK(r.description() == nullptr);
  CHECK(fake::webEnginePrepared == 0);

  qApp->setProperty("revampedDark", false);
  r.ui.showDescription->click();
  CHECK(fake::webEnginePrepared == 1);
  QDialog* window = r.description();
  CHECK(window != nullptr && window->isVisible());
  CHECK(fake::rhiKeptIn == window);
  CHECK(window->parentWidget() == &r.dialog);
  CHECK(window->testAttribute(Qt::WA_DeleteOnClose));
  CHECK(window->windowFlags() & Qt::WindowMaximizeButtonHint);
  CHECK(window->windowTitle() == "First <mod>");
  CHECK(window->findChild<QLabel*>("fluentDialogTitle")->textFormat() == Qt::PlainText);
  const QString html = r.html();
  CHECK(html.contains("<b>Bold</b> words"));
  CHECK(!r.browser()->page()->settings()->javascriptEnabled);
  CHECK(html.contains("Content-Security-Policy") && html.contains("script-src 'none'"));
  // the Fluent cards' colors instead of Nexus' grey
  CHECK(html.contains("background: #fbfbfb;") && !html.contains("#404040"));
  CHECK(html.contains("color: #1a1a1a;") && html.contains("color-scheme: light"));
  CHECK(html.contains("Segoe UI Variable Text") && html.contains("font-size: 13px;"));
  CHECK(r.browser()->page()->background == QColor(0xFB, 0xFB, 0xFB));

  // asked again, the same window
  r.ui.showDescription->click();
  CHECK(r.dialog.findChildren<QDialog*>("nexusDescriptionDialog").size() == 1);
  CHECK(fake::webEnginePrepared == 1);

  // its buttons
  r.windowButton("Open in browser")->click();
  CHECK(g_opened == QStringList{"https://nexus.invalid/skyrimse/mods/100"});
  const int pages = r.browser()->pagesSet;
  fake::calls.clear();
  r.windowButton("Refresh")->click();
  CHECK(fake::calls == QStringList({"First <mod>: query time",
                                    "First <mod>: request SkyrimSE 100"}));
  // blank while Nexus is asked, on the same page
  CHECK(r.html().isEmpty() && r.browser()->pagesSet == pages);
  a->m_description = "new text <sample> [b]A & B[/b] [code]font-size: 14px;[/code]";
  emit a->modDetailsUpdated(true);
  CHECK(r.html().contains("new text &lt;sample&gt; <b>A &amp; B</b>"));
  CHECK(r.html().contains("<code>font-size: 14px;</code>"));

  // another mod: its text, its name, a page of its own
  qApp->setProperty("revampedDark", true);
  auto b = mod("Second", 200);
  r.show(b);
  CHECK(r.description() == window && window->windowTitle() == "Second");
  CHECK(window->findChild<QLabel*>("fluentDialogTitle")->text() == "Second");
  CHECK(r.browser()->pagesSet == pages + 1);
  CHECK(!r.browser()->page()->settings()->javascriptEnabled);
  CHECK(r.html().contains("Nexus has no description for this mod"));
  CHECK(r.html().contains("background: #2b2b2b;") && r.html().contains("color-scheme: dark"));
  CHECK(r.browser()->page()->background == QColor(0x2B, 0x2B, 0x2B));
  qApp->setProperty("revampedDark", false);

  // the last mod's answer is no news here
  a->m_description = "late answer";
  emit a->modDetailsUpdated(true);
  CHECK(!r.html().contains("late answer") && window->windowTitle() == "Second");

  // a mod without an ID
  auto c           = mod("Third", -1);
  c->m_description = "of no page";
  r.show(c);
  CHECK(r.html().contains("This mod has no valid Nexus ID"));
  CHECK(!r.html().contains("of no page"));

  // closed, it goes; opened again, it is made again
  r.show(b);
  r.closeDescription();
  CHECK(r.description() == nullptr);
  emit b->modDetailsUpdated(true);
  b->m_lastQuery = {};
  r.ui.refresh->click();
  CHECK(fake::calls.filter("request") == QStringList{"Second: request SkyrimSE 200"});
  emit b->modDetailsUpdated(true);
  r.ui.showDescription->click();
  CHECK(r.description() != nullptr && r.browser()->pagesSet == 1);
  r.windowButton("Close")->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(r.description() == nullptr);
}

void testLinks()
{
  Rig r;
  r.show(mod("A"));
  r.ui.showDescription->click();
  QWebEnginePage* page = r.browser()->page();

  for (const char* url : {"https://example.invalid/page", "http://example.invalid/",
                          "nxm://skyrimse/mods/1/files/2", "mailto:someone@example.invalid"}) {
    g_opened.clear();
    CHECK(!page->navigate(QUrl(url)));
    CHECK(g_opened == QStringList{url});
  }
  for (const char* url :
       {"file:///C:/Windows/notepad.exe", "//server/share/program.exe",
        "search-ms:query=x", "relative/page", "https:nohost", "nxm:nohost", "mailto:"}) {
    g_opened.clear();
    kit::logLines().clear();
    CHECK(!page->navigate(QUrl(url)));
    CHECK(g_opened.isEmpty());
    CHECK(kit::logHas("not a web page"));
  }
  // anything that isn't a click is the page loading
  CHECK(page->navigate(QUrl("https://example.invalid/"), QWebEnginePage::NavigationTypeTyped));
  r.closeDescription();
}

// the field for the mod's ID: a text to start with, and the links of its "What's this?"
void testIDField()
{
  ModIDLineEdit field(QString("42"));
  CHECK(field.text() == "42");
  QSignalSpy clicked(&field, &ModIDLineEdit::linkClicked);
  QWhatsThisClickedEvent event(" https://example.invalid/help ");
  QApplication::sendEvent(&field, &event);
  CHECK(clicked.size() == 1 &&
        clicked[0][0].toString() == "https://example.invalid/help");
}

void testClosing()
{
  auto a = mod("A");
  {
    Rig r;
    r.show(a);
  }
  // nobody listens once the window is gone
  fake::calls.clear();
  emit a->modDetailsUpdated(true);
  CHECK(fake::calls.isEmpty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("nexustab_test");

  testConstruction();
  testFields();
  testActivation();
  testVersion();
  testNoLeftovers();
  testModID();
  testSourceGame();
  testCustomPage();
  testButtons();
  testNoID();
  testDescription();
  testLinks();
  testClosing();
  testIDField();

  return kit::finish("nexustab_test");
}
