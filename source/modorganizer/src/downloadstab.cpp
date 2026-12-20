#include "downloadstab.h"
#include "downloadlist.h"
#include "downloadlistview.h"
#include "fluenticons.h"
#include "organizercore.h"
#include "startupdiagnostics.h"
#include "ui_mainwindow.h"

DownloadsTab::DownloadsTab(OrganizerCore& core, Ui::MainWindow* mwui)
    : m_core(core), ui{mwui->btnRefreshDownloads, mwui->downloadView,
                       mwui->showHiddenBox, mwui->downloadFilterEdit}
{
  setStartupDiagnosticPhase("downloads_tab.construct.create_model");
  DownloadList* sourceModel = new DownloadList(m_core, ui.list);

  setStartupDiagnosticPhase("downloads_tab.construct.set_model");
  ui.list->setModel(sourceModel);
  setStartupDiagnosticPhase("downloads_tab.construct.set_manager");
  ui.list->setManager(m_core.downloadManager());
  setStartupDiagnosticPhase("downloads_tab.construct.set_delegate");
  ui.list->setItemDelegate(
      new DownloadProgressDelegate(m_core.downloadManager(), ui.list));

  setStartupDiagnosticPhase("downloads_tab.update.begin");
  update();
  setStartupDiagnosticPhase("downloads_tab.update.complete");

  m_filter.setEdit(ui.filter);
  // it brings its own text; the Fluent window names what's searched
    ui.filter->setPlaceholderText(
      QCoreApplication::translate("FluentDashboard", "Search downloads"));

  m_filter.setList(ui.list);
  DownloadListView* list = ui.list;
  m_filter.setSortPredicate([sourceModel, list](auto&& left, auto&& right) {
    return sourceModel->lessThanPredicate(left, right,
                                          list->header()->sortIndicatorOrder());
  });
  // the list is shown through the search's proxy from here on: the view keeps
  // the groups' open state and opens them all while searching
  list->setGroupsModel(sourceModel);
  connect(&m_filter, &MOBase::FilterWidget::changed, list,
          [list](const QString&, const QString& text) {
            list->setSearching(!text.isEmpty());
          });

  connect(ui.refresh, &QPushButton::clicked, [&] {
    refresh();
  });
  // MO2 Revamped: one download goes through the same check as several: during
  // a collection it went in midway, its notice hidden by the quiet mode
  connect(ui.list, &DownloadListView::installDownload, &m_core,
          [&core = m_core](int index) {
            if (!core.refuseUserInstall()) {
              core.installDownload(index);
            }
          });
  // MO2 Revamped: several, one after another (after the menu or the click
  // that asked for it has closed)
  connect(
      ui.list, &DownloadListView::installDownloads, &m_core,
      [this](const QStringList& names) {
        m_core.installDownloads(names);
      },
      Qt::QueuedConnection);
  connect(ui.list, SIGNAL(queryInfoMd5(int)), m_core.downloadManager(),
          SLOT(queryInfoMd5(int)));
  connect(ui.list, SIGNAL(visitOnNexus(int)), m_core.downloadManager(),
          SLOT(visitOnNexus(int)));
  connect(ui.list, SIGNAL(openFile(int)), m_core.downloadManager(),
          SLOT(openFile(int)));
  connect(ui.list, SIGNAL(openMetaFile(int)), m_core.downloadManager(),
          SLOT(openMetaFile(int)));
  connect(ui.list, SIGNAL(openInDownloadsFolder(int)), m_core.downloadManager(),
          SLOT(openInDownloadsFolder(int)));
  connect(ui.list, SIGNAL(removeDownload(int, bool)), m_core.downloadManager(),
          SLOT(removeDownload(int, bool)));
  connect(ui.list, SIGNAL(restoreDownload(int)), m_core.downloadManager(),
          SLOT(restoreDownload(int)));
  connect(ui.list, SIGNAL(cancelDownload(int)), m_core.downloadManager(),
          SLOT(cancelDownload(int)));
  connect(ui.list, SIGNAL(pauseDownload(int)), m_core.downloadManager(),
          SLOT(pauseDownload(int)));
  connect(ui.list, &DownloadListView::resumeDownload, [&](int i) {
    resumeDownload(i);
  });
}

void DownloadsTab::update()
{
  // this means downloadTab initialization hasn't happened yet
  if (ui.list->model() == nullptr) {
    return;  // cov-exclude: the constructor gives the list its model before any update
  }

  // set the view attribute and default row sizes
  if (m_core.settings().interface().compactDownloads()) {
    ui.list->setProperty("downloadView", "compact");
    ui.list->setStyleSheet("DownloadListView::item { padding: 4px 2px; }");
  } else {
    ui.list->setProperty("downloadView", "standard");
    // the same row height as the Saves and Data lists next to it
    ui.list->setStyleSheet("DownloadListView::item { padding: 3px 6px; }");
  }

  setStartupDiagnosticPhase("downloads_tab.update.style_unpolish");
  ui.list->style()->unpolish(ui.list);
  setStartupDiagnosticPhase("downloads_tab.update.style_polish");
  ui.list->style()->polish(ui.list);
  setStartupDiagnosticPhase("downloads_tab.update.resize_sections");
  auto* downloadHeader = qobject_cast<DownloadListHeader*>(ui.list->header());
  // only until the list had its first real layout, then the user's widths stay
  if (!downloadHeader->m_readableChecked) {
    downloadHeader->ensureReadableSections();
  }
  setStartupDiagnosticPhase("downloads_tab.update.resize_sections.complete");

  m_core.downloadManager()->refreshList();
}

void DownloadsTab::refresh()
{
  m_core.downloadManager()->refreshList();
}

void DownloadsTab::resumeDownload(int downloadIndex)
{
  m_core.loggedInAction(ui.list, [this, downloadIndex] {
    m_core.downloadManager()->resumeDownload(downloadIndex);
  });
}
