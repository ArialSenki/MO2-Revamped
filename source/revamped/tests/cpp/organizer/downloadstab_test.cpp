// MO2 Revamped: tests for the Downloads panel's wiring (downloadstab.cpp) (not shipped): the
// list with its model and search, sorting through the search, the Refresh button, the compact
// rows, and every request of the list reaching the download manager or the core. It runs over the
// real list view, model and groups, with stand-ins for the download manager and the core
// (downloadlist_fakes.h) and the main window's controls (fixtures/downloadstab). Nothing is
// opened or deleted: the requests are only recorded. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests downloadstab_test
#include "downloadstab.h"

#include "downloadgroups.h"
#include "downloadlist.h"
#include "downloadlistview.h"
// stand-ins for what settings.cpp asks of the rest of the program
#include "modinfo_testgame.h"
#include "settings.h"
#include "startupdiagnostics.h"
#include "testkit.h"
#include "ui_mainwindow.h"

#include <QApplication>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QTest>

void setExceptionHandlers() {}

namespace
{
QStringList g_phases;
}

void setStartupDiagnosticPhase(const char* phase) noexcept
{
  g_phases << phase;
}

namespace
{
Settings* g_settings = nullptr;

struct Rig
{
  DownloadManager manager;
  OrganizerCore core;
  QWidget window;
  QPushButton refresh{&window};
  DownloadListView view{&window};
  QCheckBox hidden{&window};
  QLineEdit filter{&window};
  Ui::MainWindow ui;
  std::unique_ptr<DownloadsTab> tab;

  Rig()
  {
    core.manager    = &manager;
    core.m_settings = g_settings;
    const std::pair<const char*, qint64> files[] = {
        {"beta.7z", 900}, {"alpha.7z", 10000}, {"gamma.zip", 50}};
    for (const auto& [name, size] : files) {
      DownloadManager::Download d;
      d.fileName = name;
      d.size     = size;
      d.time     = QDateTime(QDate(2026, 1, 1), QTime(12, 0));
      manager.downloads.push_back(d);
    }
    // the list as the main window's form makes it
    view.setHeader(new DownloadListHeader(Qt::Horizontal, &view));
    view.setSortingEnabled(true);
    window.resize(900, 500);
    view.setGeometry(0, 0, 900, 400);
    ui = {&refresh, &view, &hidden, &filter};
    tab = std::make_unique<DownloadsTab>(core, &ui);
  }

  // the downloads the list shows, in its order
  QStringList shown(const QModelIndex& parent = {}) const
  {
    QStringList out;
    const auto* model = view.model();
    for (int row = 0; row < model->rowCount(parent); ++row) {
      const QModelIndex index = model->index(row, DownloadList::COL_NAME, parent);
      const QVariant download = index.data(DownloadList::DownloadRowRole);
      if (download.toInt() >= 0) {
        out << manager.getFileName(download.toInt());
      }
      out << shown(index);
    }
    return out;
  }
};

void testSetup()
{
  g_phases.clear();
  Rig r;
  auto* proxy = qobject_cast<QSortFilterProxyModel*>(r.view.model());
  CHECK(proxy != nullptr);
  auto* model = proxy != nullptr ? qobject_cast<DownloadList*>(proxy->sourceModel())
                                 : nullptr;
  CHECK(model != nullptr && model->QObject::parent() == &r.view);
  CHECK(qobject_cast<DownloadProgressDelegate*>(r.view.itemDelegate()) != nullptr);
  CHECK(r.view.itemDelegate()->parent() == &r.view);
  CHECK(r.manager.asked == QStringList{"refresh"});
  CHECK(r.filter.placeholderText() == "Search downloads");
  // the list's own columns hidden
  CHECK(r.view.isColumnHidden(DownloadList::COL_MODNAME));
  CHECK(r.view.isColumnHidden(DownloadList::COL_ID));
  // each step is named for the report of a start that fails
  CHECK(g_phases.first() == "downloads_tab.construct.create_model" &&
        g_phases.last() == "downloads_tab.update.complete");

  r.manager.asked.clear();
  r.refresh.click();
  CHECK(r.manager.asked == QStringList{"refresh"});
}

void testSearchAndSort()
{
  Rig r;
  r.view.sortByColumn(DownloadList::COL_NAME, Qt::AscendingOrder);
  CHECK(r.shown() == QStringList({"alpha.7z", "beta.7z", "gamma.zip"}));
  // by the number, not by its text
  r.view.sortByColumn(DownloadList::COL_SIZE, Qt::AscendingOrder);
  CHECK(r.shown() == QStringList({"gamma.zip", "beta.7z", "alpha.7z"}));
  r.view.sortByColumn(DownloadList::COL_SIZE, Qt::DescendingOrder);
  CHECK(r.shown() == QStringList({"alpha.7z", "beta.7z", "gamma.zip"}));

  QTest::keyClicks(&r.filter, "7z");
  QTest::qWait(400);
  CHECK(r.shown() == QStringList({"alpha.7z", "beta.7z"}));
  r.filter.clear();
  QTest::qWait(400);
  CHECK(r.shown().size() == 3);
}

// while searching, closed groups open; they close again afterwards
void testSearchOpensGroups()
{
  Rig r;
  auto* proxy = qobject_cast<QSortFilterProxyModel*>(r.view.model());
  auto* model = qobject_cast<DownloadList*>(proxy->sourceModel());
  model->groups().setGrouped(true);
  QCoreApplication::processEvents();
  const QModelIndex group = r.view.model()->index(0, 0);
  CHECK(r.view.model()->rowCount(group) == 3);
  r.view.collapse(group);
  CHECK(!r.view.isExpanded(group));

  QTest::keyClicks(&r.filter, "alpha");
  QTest::qWait(400);
  CHECK(r.view.isExpanded(r.view.model()->index(0, 0)));
  r.filter.clear();
  QTest::qWait(400);
  CHECK(!r.view.isExpanded(r.view.model()->index(0, 0)));
  model->groups().setGrouped(false);
}

void testRows()
{
  g_settings->interface().setCompactDownloads(true);
  Rig r;
  CHECK(r.view.property("downloadView") == "compact");
  CHECK(r.view.styleSheet() == "DownloadListView::item { padding: 4px 2px; }");

  g_settings->interface().setCompactDownloads(false);
  r.manager.asked.clear();
  r.tab->update();
  CHECK(r.view.property("downloadView") == "standard");
  CHECK(r.view.styleSheet() == "DownloadListView::item { padding: 3px 6px; }");
  CHECK(r.manager.asked == QStringList{"refresh"});

  // columns are fitted until the list has had its first real layout, then the user's
  // widths stay
  auto* header = qobject_cast<DownloadListHeader*>(r.view.header());
  const auto narrow = [header] {
    header->resizeSection(DownloadList::COL_NAME, 600);
    header->resizeSection(DownloadList::COL_STATUS, 30);
  };
  header->m_readableChecked = false;
  narrow();
  r.tab->update();
  CHECK(header->sectionSize(DownloadList::COL_STATUS) > 30);
  header->m_readableChecked = true;
  narrow();
  r.tab->update();
  CHECK(header->sectionSize(DownloadList::COL_STATUS) == 30);
}

void testRequests()
{
  Rig r;
  r.manager.asked.clear();
  emit r.view.queryInfoMd5(1);
  emit r.view.visitOnNexus(2);
  emit r.view.openFile(0);
  emit r.view.openMetaFile(1);
  emit r.view.openInDownloadsFolder(2);
  emit r.view.removeDownload(0, true);
  emit r.view.removeDownload(1, false);
  emit r.view.restoreDownload(2);
  emit r.view.cancelDownload(0);
  emit r.view.pauseDownload(1);
  CHECK(r.manager.asked ==
        QStringList({"md5 1", "nexus 2", "open 0", "meta 1", "folder 2", "delete 0",
                     "hide 1", "restore 2", "cancel 0", "pause 1"}));

  // resuming signs in first
  r.manager.asked.clear();
  emit r.view.resumeDownload(2);
  CHECK(r.manager.asked == QStringList{"resume 2"});
  CHECK(r.core.askedFrom == &r.view);
  r.core.loggedIn = false;
  r.manager.asked.clear();
  emit r.view.resumeDownload(1);
  CHECK(r.manager.asked.isEmpty() && r.core.waiting.size() == 1);
  r.core.waiting.front()();
  CHECK(r.manager.asked == QStringList{"resume 1"});
}

void testInstall()
{
  Rig r;
  emit r.view.installDownload(2);
  CHECK(r.core.installs == QStringList{"2"});
  // not during a collection
  r.core.refusing = true;
  emit r.view.installDownload(1);
  CHECK(r.core.installs == QStringList{"2"});

  // several at once, after the menu that asked has closed
  r.core.installs.clear();
  emit r.view.installDownloads({"a.7z", "b.7z"});
  CHECK(r.core.installs.isEmpty());
  QCoreApplication::processEvents();
  CHECK(r.core.installs == QStringList{"a.7z+b.7z"});
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  const QString root = kit::scratch("downloadstab");
  Settings settings(root + "/settings/ModOrganizer.ini", true);
  g_settings = &settings;

  testSetup();
  testSearchAndSort();
  testSearchOpensGroups();
  testRows();
  testRequests();
  testInstall();

  QDir(root).removeRecursively();
  return kit::finish("downloadstab_test");
}
