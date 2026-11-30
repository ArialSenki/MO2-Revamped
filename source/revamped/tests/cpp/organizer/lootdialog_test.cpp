// MO2 Revamped: tests for the LOOT window (lootdialog.cpp) (not shipped): the report page it
// builds from resources/markdown.html (light and dark, the web channel's script inline), its
// links, the progress and the diagnostic output at each log level, stopping LOOT, the report
// of a finished run, and the window's saved layout. lootdialog.cpp is part of this source; Qt
// WebEngine, the LOOT run and the program are stand-ins (lootdialog_fakes.h). Offscreen. The
// page is written beside this exe, which has a folder of its own; "--source <folder>" gives
// the sources, whose markdown.html is the one used.
// Build and run: coverage.ps1 -Only organizer -OnlyTests lootdialog_test
#include "lootdialog.h"

#include "testkit.h"
#include "testlog.h"
#include "ui_lootdialog.h"

#include <utility.h>

#include <QApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResource>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QToolButton>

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

#define shell testshell
#include "lootdialog.cpp"
#undef shell

// the resource of the stand-in web channel script can be taken away and put back
void channelScript(bool there)
{
  if (there) {
    Q_INIT_RESOURCE(lootdialog_test);
  } else {
    Q_CLEANUP_RESOURCE(lootdialog_test);
  }
}

namespace
{
QString g_page;      // resources/markdown.html beside the exe
QByteArray g_real;   // the one MO2 ships

struct Parts
{
  QLabel* progressText;
  QProgressBar* bar;
  QPlainTextEdit* output;
  QDialogButtonBox* buttons;
  QPushButton* openJson;
  QToolButton* details;
  QWidget* detailsPanel;
  QWebEngineView* view;
  QWebChannel* channel;

  explicit Parts(LootDialog& d)
  {
    progressText = d.findChild<QLabel*>("progressText");
    bar          = d.findChild<QProgressBar*>("progressBar");
    output       = d.findChild<QPlainTextEdit*>("output");
    buttons      = d.findChild<QDialogButtonBox*>("buttons");
    openJson     = d.findChild<QPushButton*>("openJsonReport");
    details      = d.findChild<QToolButton*>("details");
    detailsPanel = d.findChild<QWidget*>("detailsPanel");
    view         = static_cast<QWebEngineView*>(d.findChild<QWidget*>("report"));
    channel      = d.findChild<QWebChannel*>();
  }

  // the report the page shows
  QString report() const
  {
    return channel->objects.value("content")->property("text").toString();
  }
  QStringList lines() const
  {
    return output->toPlainText().split('\n', Qt::SkipEmptyParts);
  }
};

void testProgressNames()
{
  using P = lootcli::Progress;
  CHECK(progressToString(P::CheckingMasterlistExistence) ==
        "Checking masterlist existence");
  CHECK(progressToString(P::UpdatingMasterlist) == "Updating masterlist");
  CHECK(progressToString(P::LoadingLists) == "Loading lists");
  CHECK(progressToString(P::ReadingPlugins) == "Reading plugins");
  CHECK(progressToString(P::SortingPlugins) == "Sorting plugins");
  CHECK(progressToString(P::WritingLoadorder) == "Writing the load order");
  CHECK(progressToString(P::ParsingLootMessages) == "Reading LOOT's messages");
  CHECK(progressToString(P::Done) == "Done");
  CHECK(progressToString(static_cast<P>(42)) == "unknown progress 42");
}

void testDocumentAndLinks()
{
  MarkdownDocument document;
  QSignalSpy changed(&document, &MarkdownDocument::textChanged);
  document.setText("# a");
  document.setText("# a");
  CHECK(changed.count() == 1 && changed.last().at(0).toString() == "# a");
  CHECK(document.property("text").toString() == "# a");

  // the page itself loads; every other address opens outside
  MarkdownPage page;
  g_opened.clear();
  CHECK(page.navigate(QUrl("qrc:/page.html")));
  CHECK(page.navigate(QUrl("data:text/html,x")));
  CHECK(g_opened.isEmpty());
  CHECK(!page.navigate(QUrl("https://loot.github.io/")));
  CHECK(!page.navigate(QUrl("file:///C:/x.txt")));
  CHECK(g_opened == QStringList{"https://loot.github.io/", "file:///C:/x.txt"});
}

void testPage()
{
  OrganizerCore core;
  Loot loot;
  kit::write(g_page, g_real);

  qApp->setProperty("revampedDark", true);
  {
    fake::webEnginePrepared = 0;
    fake::rhiKeptIn         = nullptr;
    kit::logLines().clear();
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    CHECK(fake::webEnginePrepared == 1);
    CHECK(fake::rhiKeptIn == &dialog);
    CHECK(p.view->htmlSet == 1);
    CHECK(p.view->shownPage != nullptr && p.view->shownPage->channel == p.channel);
    CHECK(p.view->html.count("<style>html{color-scheme:dark}</style></head>") == 1);
    CHECK(!p.view->html.contains("color-scheme:light"));
    CHECK(!p.view->shownPage->background.isValid());
    // the web channel's script is part of the page: a qrc: address doesn't load there
    CHECK(p.view->html.contains("function StandInWebChannel()"));
    CHECK(!p.view->html.contains("qrc:/qtwebchannel"));
    CHECK(!kit::logHas("some other way", false));
    CHECK(!kit::logHas("qwebchannel.js is missing"));

    // as the window opens
    CHECK(p.report() == "Running LOOT...");
    CHECK(p.bar->minimum() == 0 && p.bar->maximum() == 0);
    CHECK(!p.openJson->isEnabled());
    CHECK(p.buttons->standardButtons() == QDialogButtonBox::Cancel);
    CHECK(p.detailsPanel->isHidden());
    CHECK(!dialog.result());
    loot.succeeded = true;
    CHECK(dialog.result());
  }

  qApp->setProperty("revampedDark", false);
  {
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    CHECK(p.view->html.contains("<style>html{color-scheme:light}"));
    CHECK(p.view->html.contains("body{background:#FBFBFB;color:#1B1B1B}"));
    CHECK(!p.view->html.contains("color-scheme:dark"));
    CHECK(p.view->shownPage->background == QColor(0xFB, 0xFB, 0xFB));
  }

  // a page that asks for the script some other way is said in the log
  kit::write(g_page,
             "<html><head><script src='qrc:/qtwebchannel/qwebchannel.js'></script></head>"
             "</html>");
  {
    kit::logLines().clear();
    LootDialog dialog(nullptr, core, loot);
    CHECK(kit::logHas("some other way"));
  }

  // no script in Qt's resources
  kit::write(g_page, g_real);
  channelScript(false);
  {
    kit::logLines().clear();
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    CHECK(kit::logHas("qwebchannel.js is missing"));
    CHECK(p.view->htmlSet == 1);
  }
  channelScript(true);

  // an empty page, and none at all
  kit::write(g_page, "");
  {
    kit::logLines().clear();
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    CHECK(kit::logHas("failed to read"));
    CHECK(p.view->htmlSet == 0);
  }
  QFile::remove(g_page);
  {
    kit::logLines().clear();
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    CHECK(kit::logHas("can't open"));
    CHECK(p.view->htmlSet == 0);
  }
  kit::write(g_page, g_real);
}

void testOutput()
{
  OrganizerCore core;
  Loot loot;
  LootDialog dialog(nullptr, core, loot);
  Parts p(dialog);

  // at the debug level, lootcli's raw output; its messages are in it already
  core.settings().diagnostics().level = lootcli::LogLevels::Debug;
  emit loot.output("first\r\nsecond\n\nthird\r");
  emit loot.log(MOBase::log::Info, "a message");
  // queued, as the signals come from the LOOT thread
  CHECK(p.lines().isEmpty());
  QCoreApplication::processEvents();
  CHECK(p.lines() == QStringList{"first", "second", "third"});

  // above it, the messages alone; warnings go to MO2's log too
  p.output->clear();
  core.settings().diagnostics().level = lootcli::LogLevels::Info;
  kit::logLines().clear();
  emit loot.output("raw");
  emit loot.log(MOBase::log::Info, "quiet {message}");
  emit loot.log(MOBase::log::Warning, "careful {0}");
  QCoreApplication::processEvents();
  CHECK(p.lines() == QStringList{"[info] quiet {message}", "[warning] careful {0}"});
  CHECK(kit::logHas("careful {0}", false));
  CHECK(!kit::logHas("quiet"));

  emit loot.progress(lootcli::Progress::SortingPlugins);
  QCoreApplication::processEvents();
  CHECK(p.progressText->text() == "Sorting plugins");
  CHECK(p.bar->maximum() == 0);

  dialog.setText("something else");
  CHECK(p.progressText->text() == "something else");

  emit loot.progress(lootcli::Progress::Done);
  QCoreApplication::processEvents();
  CHECK(p.progressText->text() == "Done");
  CHECK(p.bar->maximum() == 1 && p.bar->value() == 1);
}

void testStopping()
{
  OrganizerCore core;
  Loot loot;
  loot.lootReport.markdown = "# not shown";
  loot.succeeded           = true;
  loot.lootReport.plugins  = {{"a.esp"}};
  LootDialog dialog(nullptr, core, loot);
  Parts p(dialog);
  dialog.show();
  fake::calls.clear();

  // neither OK nor accept() closes a window LOOT is still working in
  dialog.accept();
  CHECK(dialog.isVisible());

  p.buttons->button(QDialogButtonBox::Cancel)->click();
  CHECK(dialog.isVisible());
  CHECK(loot.cancels == 1);
  CHECK(p.progressText->text() == "Stopping LOOT...");
  CHECK(p.lines() == QStringList{"stopping loot"});
  CHECK(!p.buttons->isEnabled());

  // asked once only, by Escape or the close button too
  QTest::keyClick(&dialog, Qt::Key_Escape);
  CHECK(!dialog.close());
  dialog.cancel();
  CHECK(loot.cancels == 1);
  CHECK(dialog.isVisible());

  // later progress doesn't hide that it is stopping
  emit loot.progress(lootcli::Progress::SortingPlugins);
  QCoreApplication::processEvents();
  CHECK(p.progressText->text() == "Stopping LOOT...");

  // LOOT stopped: the window goes, the plugin list is left alone
  emit loot.finished();
  QCoreApplication::processEvents();
  CHECK(!dialog.isVisible());
  CHECK(static_cast<QDialog&>(dialog).result() == QDialog::Rejected);
  CHECK(p.report() == "Running LOOT...");
  CHECK(fake::calls.isEmpty());

  // the close button of a running window stops LOOT as well
  Loot other;
  LootDialog second(nullptr, core, other);
  second.show();
  CHECK(!second.close());
  CHECK(other.cancels == 1 && second.isVisible());
}

void testFinished()
{
  OrganizerCore core;
  Loot loot;
  loot.succeeded           = true;
  loot.reportPath          = "C:/temp/lootreport.json";
  loot.lootReport.markdown = "# Sorted";
  loot.lootReport.plugins  = {{"a.esp"}, {"b.esm"}};
  LootDialog dialog(nullptr, core, loot);
  Parts p(dialog);
  dialog.show();
  fake::calls.clear();

  emit loot.finished();
  QCoreApplication::processEvents();
  CHECK(dialog.isVisible());
  CHECK(p.report() == "# Sorted");
  CHECK(fake::calls == QStringList{"clear information", "report a.esp a.esp",
                                   "report b.esm b.esm"});
  CHECK(p.openJson->isEnabled());
  CHECK(p.buttons->standardButtons() == QDialogButtonBox::Close);
  CHECK(p.progressText->text() == "Done");
  CHECK(p.bar->maximum() == 1 && p.bar->value() == 1);

  g_opened.clear();
  p.openJson->click();
  CHECK(g_opened == QStringList{"C:/temp/lootreport.json"});

  p.buttons->button(QDialogButtonBox::Close)->click();
  CHECK(!dialog.isVisible());
  CHECK(loot.cancels == 0);

  // the close button closes a finished window at once
  dialog.show();
  CHECK(dialog.close());
  CHECK(!dialog.isVisible() && loot.cancels == 0);

  // a run that failed shows its report and changes no plugin information
  Loot failed;
  failed.lootReport.markdown = "**Loot failed.**";
  failed.lootReport.plugins  = {{"a.esp"}};
  LootDialog second(nullptr, core, failed);
  Parts q(second);
  fake::calls.clear();
  emit failed.finished();
  QCoreApplication::processEvents();
  CHECK(q.report() == "**Loot failed.**");
  CHECK(fake::calls.isEmpty());
  CHECK(q.bar->maximum() == 1);
}

void testLayout()
{
  OrganizerCore core;
  Loot loot;
  loot.succeeded = true;

  // the technical details stay open the next time
  {
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    fake::calls.clear();
    QTimer::singleShot(0, &dialog, [&] {
      CHECK(p.detailsPanel->isHidden());
      p.details->click();
      emit loot.finished();
      QTimer::singleShot(50, &dialog, [&] {
        dialog.reject();
      });
    });
    CHECK(dialog.exec() == QDialog::Rejected);
    CHECK(fake::calls.filter("expander") ==
          QStringList{"restore expander", "save expander"});
    CHECK(fake::calls.first() == "restore window");
    CHECK(fake::calls.last() == "save window");
  }
  {
    LootDialog dialog(nullptr, core, loot);
    Parts p(dialog);
    QTimer::singleShot(0, &dialog, [&] {
      CHECK(!p.detailsPanel->isHidden());
      emit loot.finished();
      QTimer::singleShot(50, &dialog, [&] {
        dialog.reject();
      });
    });
    dialog.exec();
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("lootdialog_test");

  QString source;
  const QStringList arguments = app.arguments();
  const int at                = arguments.indexOf("--source");
  if (at >= 0 && at + 1 < arguments.size()) {
    source = arguments[at + 1];
  }
  g_real = kit::read(source + "/modorganizer/src/resources/markdown.html");
  CHECK(g_real.contains("qrc:/qtwebchannel/qwebchannel.js"));
  g_page = QCoreApplication::applicationDirPath() + "/resources/markdown.html";
  channelScript(true);

  testProgressNames();
  testDocumentAndLinks();
  testPage();
  testOutput();
  testStopping();
  testFinished();
  testLayout();

  QDir(QCoreApplication::applicationDirPath() + "/resources").removeRecursively();
  return kit::finish("lootdialog_test");
}
