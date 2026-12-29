// MO2 Revamped: tests for the update notice (updatenoticedialog.cpp) (not shipped): the list of
// newer releases and yours, the shown release's facts, its notes as a changelog (the Markdown
// release notes use), the links, and the buttons to GitHub, to Nexus, to skip the version and
// to be reminded later. updatenoticedialog.cpp is part of this source (the browser is a
// stand-in) with a stand-in for the settings; no address is opened. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests updatenotice_test
#include "fluenticons.h"
#include "fluentpanels.h"
#include "selfupdater.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QDialog>
#include <QFrame>
#include <QLabel>
#include <QLayout>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTest>
#include <QTimer>

// ---- the stand-ins for the browser and the settings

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

#define SETTINGS_H
#undef interface  // Windows, as settings.h does

class InterfaceSettings
{
public:
  QString m_language = "en_US";
  QString language() const { return m_language; }
};

class Settings
{
public:
  InterfaceSettings m_interface;
  QStringList skipped;
  InterfaceSettings& interface() { return m_interface; }
  void setSkippedUpdate(const QString& tag) { skipped << tag; }
};

#define shell testshell
#include "updatenoticedialog.cpp"
#undef shell

namespace
{
using Release = SelfUpdater::ReleaseInfo;

Release release(const QString& tag, const QString& notes = "Notes.",
                UpdateChannel channel = UpdateChannel::Beta)
{
  Release r;
  r.tag       = tag;
  r.name      = "Name of " + tag;
  r.notes     = notes;
  r.url       = "https://example.invalid/releases/" + tag;
  r.channel   = channel;
  r.published = QDateTime(QDate(2026, 3, 14), QTime(12, 0), QTimeZone::UTC);
  return r;
}

QLabel* label(QWidget& w, const char* name)
{
  return w.findChild<QLabel*>(name);
}

QPushButton* button(QWidget& w, const char* name)
{
  return w.findChild<QPushButton*>(name);
}

QListWidget* list(QWidget& w)
{
  return w.findChild<QListWidget*>("instanceList");
}

// the labels of the notes on screen, in the order they are read
void collect(QLayout* layout, QList<QLabel*>& out)
{
  for (int i = 0; i < layout->count(); ++i) {
    QLayoutItem* item = layout->itemAt(i);
    if (auto* l = qobject_cast<QLabel*>(item->widget())) {
      out << l;
    } else if (item->layout() != nullptr) {
      collect(item->layout(), out);
    }
  }
}

QList<QLabel*> noteLabels(QWidget& w)
{
  QList<QLabel*> out;
  collect(w.findChild<QWidget*>("updateNotes")->layout(), out);
  return out;
}

QStringList noteTexts(QWidget& w)
{
  QStringList out;
  for (QLabel* l : noteLabels(w)) {
    out << l->text();
  }
  return out;
}

// the notes of one release, as the window shows them
QStringList shown(const QString& notes)
{
  Settings settings;
  UpdateNoticeDialog dialog(nullptr, settings, "1.0", {release("v2.0", notes)});
  return noteTexts(dialog);
}

void testList()
{
  Settings settings;
  auto newest   = release("v1.3.0-dev.1", "x", UpdateChannel::Dev);
  auto beta     = release("V1.2.0-beta.2", "x");
  auto stable   = release("1.1.0", "x", UpdateChannel::Stable);
  newest.name   = "<img src=x> & co";
  stable.published = {};
  UpdateNoticeDialog dialog(nullptr, settings, "1.0.0 installed", {newest, beta, stable});

  CHECK(dialog.objectName() == "UpdateNoticeDialog");
  CHECK(dialog.windowTitle() == "MO2 Revamped 1.3.0-dev.1 is out");
  CHECK(dialog.minimumSize() == QSize(820, 520));
  CHECK(UpdateNoticeDialog::nexusPageUrl().startsWith("https://www.nexusmods.com/"));
  CHECK(label(dialog, "fluentStatCaption")->text() == "3");

  QListWidget* l = list(dialog);
  CHECK(l->count() == 6);
  CHECK(l->item(0)->text() == "Newer than yours" &&
        l->item(0)->data(FluentPanels::HeaderRole).toBool());
  CHECK(l->item(1)->text() == "1.3.0-dev.1");
  CHECK(l->item(2)->text() == "1.2.0-beta.2");
  CHECK(l->item(3)->text() == "1.1.0");
  CHECK(l->item(4)->text() == "Yours" &&
        l->item(4)->data(FluentPanels::HeaderRole).toBool());
  CHECK(l->item(5)->text() == "1.0.0 installed" && l->item(5)->flags() == Qt::NoItemFlags);
  CHECK(l->item(5)->data(FluentPanels::CaptionRole).toString() == "Installed");

  const QLocale english("en_US");
  const QDate day = beta.published.toLocalTime().date();
  CHECK(l->item(1)->data(FluentPanels::CaptionRole).toString() ==
        "Development build \u00b7 " + english.toString(day, QLocale::ShortFormat));
  CHECK(l->item(2)->data(FluentPanels::CaptionRole).toString() ==
        "Beta \u00b7 " + english.toString(day, QLocale::ShortFormat));
  // without a date, the channel alone
  CHECK(l->item(3)->data(FluentPanels::CaptionRole).toString() == "Stable release");
  // GitHub's text is shown as text, not read as HTML
  CHECK(l->item(1)->toolTip() ==
        "<p style='white-space:pre'>&lt;img src=x&gt; &amp; co</p>");

  // the newest release is shown first
  CHECK(l->currentRow() == 1);
  CHECK(label(dialog, "instanceDetailName")->text() == newest.name);
  CHECK(label(dialog, "instanceDetailName")->textFormat() == Qt::PlainText);
  CHECK(label(dialog, "instanceDetailCaption")->text() ==
        "Development build \u00b7 published " +
            english.toString(day, QLocale::LongFormat) + " \u00b7 newest");

  l->setCurrentRow(3);
  CHECK(label(dialog, "instanceDetailName")->text() == stable.name);
  CHECK(label(dialog, "instanceDetailCaption")->text() == "Stable release");

  // in the interface's language
  Settings spanish;
  spanish.m_interface.m_language = "es_ES";
  auto unnamed                   = release("v2.0");
  unnamed.name.clear();
  UpdateNoticeDialog other(nullptr, spanish, "1.0", {unnamed});
  CHECK(label(other, "instanceDetailName")->text() == "MO2 Revamped 2.0");
  bool inSpanish = false;
  for (auto* each : other.findChildren<QLabel*>("instanceDetailCaption")) {
    inSpanish = inSpanish || each->text().contains(QLocale("es_ES").toString(
                                 day, QLocale::LongFormat));
  }
  CHECK(inSpanish);
}

void testSelection()
{
  Settings settings;
  const QString long1 = QString("- point of the first release\n").repeated(80);
  UpdateNoticeDialog dialog(nullptr, settings, "1.0",
                            {release("v1.2", long1), release("v1.1", "Second notes.")});
  dialog.show();
  QCoreApplication::processEvents();
  QListWidget* l = list(dialog);
  auto* scroll   = dialog.findChild<QScrollArea*>("instanceDetailsScroll");
  QScrollBar* bar = scroll->verticalScrollBar();
  CHECK(bar->maximum() > 0 && bar->value() == 0);

  // a heading or yours keeps the release shown, where it was read up to
  bar->setValue(bar->maximum() / 2);
  const int read = bar->value();
  for (int row : {0, 3}) {
    l->setCurrentRow(row);
    QTest::qWait(20);
    CHECK(l->currentRow() == 1);
    CHECK(label(dialog, "instanceDetailName")->text() == "Name of v1.2");
    CHECK(bar->value() == read);
  }

  // another release from its top
  l->setCurrentRow(2);
  QTest::qWait(20);
  CHECK(label(dialog, "instanceDetailName")->text() == "Name of v1.1");
  CHECK(!label(dialog, "instanceDetailCaption")->text().contains("newest"));
  CHECK(noteTexts(dialog) == QStringList{"Second notes."});
  CHECK(bar->value() == 0);
  l->setCurrentRow(1);
  CHECK(noteTexts(dialog).size() == 160 && bar->value() == 0);
}

void testButtons()
{
  Settings settings;
  auto odd = release("v1.1");
  odd.url  = "file:///C:/Windows/notepad.exe";
  auto plain = release("v1.0.5");
  plain.url  = "http://example.invalid/plain";
  UpdateNoticeDialog dialog(nullptr, settings, "1.0", {release("v1.2"), odd, plain});
  dialog.show();
  QPushButton* github = button(dialog, "updateGitHubButton");
  g_opened.clear();
  CHECK(github->toolTip().contains("https://example.invalid/releases/v1.2"));
  dialog.setMinimumSize(747, 419);
  dialog.resize(747, 419);
  github->setText("Abrir en GitHub");
  button(dialog, "updateNexusButton")->setText("Abrir en Nexus");
  button(dialog, "updateSkipButton")->setText("Omitir esta versión");
  QApplication::processEvents();
  CHECK(dialog.findChild<QFrame*>("updateListCard")->width() < 280);
  for (auto* action : {github, button(dialog, "updateNexusButton"),
                       button(dialog, "updateSkipButton")}) {
    CHECK(action->width() >= action->minimumSizeHint().width());
  }
  github->click();
  CHECK(g_opened == QStringList{"https://example.invalid/releases/v1.2"});

  // the shown release's page, and only a web page
  list(dialog)->setCurrentRow(2);
  g_opened.clear();
  kit::logLines().clear();
  github->click();
  CHECK(g_opened.isEmpty() && kit::logHas("only web links open"));
  list(dialog)->setCurrentRow(3);
  github->click();
  CHECK(g_opened == QStringList{"http://example.invalid/plain"});

  g_opened.clear();
  button(dialog, "updateNexusButton")->click();
  CHECK(g_opened == QStringList{UpdateNoticeDialog::nexusPageUrl()});
  CHECK(button(dialog, "updateNexusButton")
            ->toolTip()
            .contains(UpdateNoticeDialog::nexusPageUrl()));

  CHECK(button(dialog, "updateSkipButton")->toolTip().contains("1.2 no longer opens"));
  CHECK(settings.skipped.isEmpty());
  button(dialog, "updateSkipButton")->click();
  // the newest, whichever release was shown
  CHECK(settings.skipped == QStringList{"v1.2"} && !dialog.isVisible());

  dialog.show();
  button(dialog, "close")->click();
  CHECK(!dialog.isVisible() && settings.skipped.size() == 1);
  dialog.show();
  QTest::keyClick(&dialog, Qt::Key_Escape);
  CHECK(!dialog.isVisible() && settings.skipped.size() == 1);
  // Enter presses none of them
  for (auto* b : dialog.findChildren<QPushButton*>()) {
    CHECK(!b->autoDefault());
  }
}

void testNotes()
{
  Settings settings;
  const QString notes =
      "The summary,\r\nin two lines.\r\n"
      "\r\n"
      "## Fixes ##\r\n"
      "- first point\r\n"
      "  going on\r\n"
      "\r\n"
      "\tand on after a blank line\r\n"
      "* second\r\n"
      "lazy line\r\n"
      "+ third\r\n"
      "   - a deeper one\r\n"
      "1. numbered\r\n"
      "12) other number\r\n"
      "\r\n"
      "A remark after the points.\r\n"
      "### Notes for **C#**\r\n"
      "Plain text of a section.\r\n"
      "## `Download`\r\n"
      "- the setup\r\n"
      "## Thanks\r\n"
      "MO2 Revamped is an independent project.\r\n"
      "##\r\n"
      "after an empty heading\r\n";
  UpdateNoticeDialog dialog(nullptr, settings, "1.0", {release("v2.0", notes)});
  const QList<QLabel*> labels = noteLabels(dialog);
  const QStringList expected{"The summary, in two lines.",
                             "Fixes",
                             "\u2022",
                             "first point going on and on after a blank line",
                             "\u2022",
                             "second lazy line",
                             "\u2022",
                             "third",
                             "\u2022",
                             "a deeper one",
                             "1.",
                             "numbered",
                             "12)",
                             "other number",
                             "A remark after the points.",
                             "Notes for C#",
                             "Plain text of a section.",
                             "Thanks",
                             "after an empty heading"};
  const QStringList texts = noteTexts(dialog);
  if (texts != expected) {
    std::printf("notes:\n%s\n", qPrintable(texts.join("\n")));
  }
  CHECK(texts == expected);
  if (texts.size() == expected.size()) {
    // the summary, a point, a remark after points and a section's own text
    CHECK(labels[0]->objectName() == "instanceDetailCaption");
    CHECK(labels[1]->objectName() == "updateNotesSection" &&
          labels[1]->textFormat() == Qt::PlainText);
    CHECK(labels[3]->objectName().isEmpty() &&
          (labels[3]->textInteractionFlags() & Qt::LinksAccessibleByMouse));
    CHECK(!labels[3]->openExternalLinks());
    CHECK(labels[14]->objectName() == "fluentSettingDescription");
    CHECK(labels[16]->objectName().isEmpty());
  }

  // a heading first: no summary
  Settings other;
  UpdateNoticeDialog titled(nullptr, other, "1.0", {release("v2.0", "# New\ntext")});
  CHECK(noteTexts(titled) == QStringList({"New", "text"}));
  CHECK(noteLabels(titled)[1]->objectName().isEmpty());

  // no notes, or only what the window says another way
  const QStringList none{"This release has no notes on GitHub."};
  CHECK(shown("") == none);
  CHECK(shown("## Downloads\n- the setup\n") == none);
  // any section whose title starts so is left out, also one about MO2's downloads:
  // release notes need another title for that
  CHECK(shown("## Downloads\n- the downloads list is faster\n## Fixes\ntext") ==
        QStringList({"Fixes", "text"}));
}

void testInline()
{
  const auto html = [](const QString& markdown) {
    return shown(markdown).value(0);
  };
  CHECK(html("a **bold** word") == "a <b>bold</b> word");
  CHECK(html("`a <b> **c**` & <i>") ==
        "<code>a &lt;b&gt; **c**</code> &amp; &lt;i&gt;");
  CHECK(html("**use `x` now**") == "<b>use <code>x</code> now</b>");
  CHECK(html("see [the **page**](https://a.invalid/x?y=1&z=2 \"title\").") ==
        "see <a href=\"https://a.invalid/x?y=1&amp;z=2\">the <b>page</b></a>.");
  CHECK(html("[<x>]( <https://a.invalid/> )") ==
        "<a href=\"https://a.invalid/\">&lt;x&gt;</a>");
  CHECK(html("at https://a.invalid/p_q.") ==
        "at <a href=\"https://a.invalid/p_q\">https://a.invalid/p_q</a>.");
  CHECK(html("(<http://a.invalid/>)") ==
        "(<a href=\"http://a.invalid/\">http://a.invalid/</a>)");
  // a bare address in bold
  CHECK(html("**https://a.invalid/page**") ==
        "<b><a href=\"https://a.invalid/page\">https://a.invalid/page</a></b>");
  // an image is its text: nothing is loaded
  CHECK(html("![a picture](https://a.invalid/x.png) here") == "a picture here");
  CHECK(html("<img src=\"file:///x\">") == "&lt;img src=&quot;file:///x&quot;&gt;");
}

void testLinks()
{
  Settings settings;
  UpdateNoticeDialog dialog(
      nullptr, settings, "1.0",
      {release("v2.0", "[web](https://a.invalid/) and [file](file:///C:/x.exe)")});
  QLabel* l = noteLabels(dialog).value(0);
  g_opened.clear();
  emit l->linkActivated("https://a.invalid/");
  CHECK(g_opened == QStringList{"https://a.invalid/"});
  g_opened.clear();
  for (const char* link : {"file:///C:/x.exe", "//server/share", "ftp://a.invalid/"}) {
    emit l->linkActivated(link);
  }
  CHECK(g_opened.isEmpty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("updatenotice_test");

  testList();
  testSelection();
  testButtons();
  testNotes();
  testInline();
  testLinks();

  return kit::finish("updatenotice_test");
}