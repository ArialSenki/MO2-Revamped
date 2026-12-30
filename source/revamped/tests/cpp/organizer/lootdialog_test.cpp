// Native LOOT report, links, progress, diagnostic output and cancellation.
#include <QTextBrowser>
// Build and run: coverage.ps1 -Only organizer -OnlyTests lootdialog_test
#include "lootdialog.h"
#include "lootreporttext_checks.h"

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

namespace
{
struct Parts
{
  QLabel* progressText;
  QProgressBar* bar;
  QPlainTextEdit* output;
  QDialogButtonBox* buttons;
  QPushButton* openJson;
  QToolButton* details;
  QWidget* detailsPanel;
  QTextBrowser* view;


  explicit Parts(LootDialog& d)
  {
    progressText = d.findChild<QLabel*>("progressText");
    bar          = d.findChild<QProgressBar*>("progressBar");
    output       = d.findChild<QPlainTextEdit*>("output");
    buttons      = d.findChild<QDialogButtonBox*>("buttons");
    openJson     = d.findChild<QPushButton*>("openJsonReport");
    details      = d.findChild<QToolButton*>("details");
    detailsPanel = d.findChild<QWidget*>("detailsPanel");
    view         = static_cast<QTextBrowser*>(d.findChild<QWidget*>("report"));

  }

  // the report the page shows
  QString report() const
  {
    return view->toPlainText();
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
  OrganizerCore core;
  Loot loot;
  LootDialog dialog(nullptr, core, loot);
  Parts p(dialog);
  CHECK(p.view != nullptr);
  CHECK(!p.view->openLinks() && !p.view->openExternalLinks());
  g_opened.clear();
  for (auto address : {"file:///C:/x.txt", "data:text/plain,x", "qrc:/page.html",
                       "https://user@example.org", "mailto:test@example.org"})
    emit p.view->anchorClicked(QUrl(address));
  CHECK(g_opened.isEmpty());
  emit p.view->anchorClicked(QUrl("https://loot.github.io/"));
  CHECK(g_opened == QStringList{"https://loot.github.io/"});
  g_opened.clear();

  // Rendering a report alone must not open anything. Only a visible web
  // address in the message is a link. The filename remains plain text.
  const QString plugin = "Patch [AE] **optional** https://example.org/mod";
  const QString link = "http://example.org/guide";
  loot.lootReport.markdown = "#### " + LootReportText::escape(plugin) +
                             "\n\n" + LootReportText::message("See " + link);
  emit loot.finished();
  QCoreApplication::processEvents();
  CHECK(p.report().contains(plugin));
  CHECK(p.report().contains("See " + link));
  CHECK(loot_test::anchors(*p.view->document()) == QStringList{link});
  CHECK(g_opened.isEmpty());
  emit p.view->anchorClicked(QUrl(link));
  CHECK(g_opened == QStringList{link});
  g_opened.clear();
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
  CHECK(p.report() == "Sorted");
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
  CHECK(q.report() == "Loot failed.");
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

  testProgressNames();
  loot_test::checkReportText();
  testDocumentAndLinks();

  testOutput();
  testStopping();
  testFinished();
  testLayout();


  return kit::finish("lootdialog_test");
}
