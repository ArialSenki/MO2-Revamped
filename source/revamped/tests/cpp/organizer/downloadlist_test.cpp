// MO2 Revamped: tests for downloadlist.cpp (not shipped), the model of the downloads: flat and
// grouped (categories, collections and lists, Nexus, other sites), every column and role, the
// drag data, the updates and the sort order. The real DownloadGroups and Settings on folders in
// the temp folder; the download manager and the core are stand-ins (downloadlist_fakes.h,
// force-included by coverage.ps1). The model runs under QAbstractItemModelTester.
// Build and run: coverage.ps1 -Only organizer -OnlyTests downloadlist_test
#include "downloadlist.h"

#include "downloadgroups.h"
#include "modinfo_testgame.h"
#include "modlistdropinfo.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"

#include <revampedtheme.h>
#include <utility.h>

#include <QApplication>
#include <QMimeData>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QtTest/QAbstractItemModelTester>

using namespace MOBase;

void setExceptionHandlers() {}

namespace
{
QString g_root;
Settings* g_settings = nullptr;

int g_modelFailures = 0;
QtMessageHandler g_oldHandler = nullptr;

void countFailures(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
  if (msg.contains("FAIL!") || msg.contains("QAbstractItemModelTester")) {
    ++g_modelFailures;
    std::printf("MODEL %s\n", msg.toUtf8().constData());
  }
  if (g_oldHandler) {
    g_oldHandler(type, context, msg);
  }
}

using State = DownloadManager::DownloadState;

std::shared_ptr<ModRepositoryFileInfo> info(int modId, const QString& modName,
                                            const QString& version,
                                            const QString& repository = "Nexus",
                                            const QString& game = "Skyrim SE")
{
  auto result        = std::make_shared<ModRepositoryFileInfo>();
  result->modID      = modId;
  result->fileID     = modId * 10;
  result->modName    = modName;
  result->version    = VersionInfo(version);
  result->repository = repository;
  result->gameName   = game;
  result->description = "<b>about</b>";
  return result;
}

const QDateTime Base(QDate(2026, 1, 10), QTime(12, 0));

// 0 a Nexus one, 1 from a list, 2 from elsewhere, 3 added by hand, 4 from another list,
// and two links still asking Nexus
void fill(DownloadManager& manager)
{
  manager.downloads = {
      {"delta.7z", 400, DownloadManager::STATE_READY, Base.addDays(1), "", "",
       info(30, "Delta & <Mod> %2", "2.0")},
      {"Alpha.zip", 100, DownloadManager::STATE_INSTALLED, Base.addDays(3), "Zeta list", "",
       info(10, "Alpha Mod", "3.0", "", "Oblivion")},
      {"charlie.rar", 300, DownloadManager::STATE_PAUSED, Base.addDays(2), "",
       "server <said> no", info(20, "charlie mod", "1.0", "ModDB", "Fallout 4")},
      {"bravo.7z", 200, DownloadManager::STATE_ERROR, Base.addDays(4), "", "broken",
       nullptr},
      {"echo.7z", 500, DownloadManager::STATE_UNINSTALLED, Base, "Alpha list", "",
       nullptr},
  };
  manager.pending = {{"skyrimse", 1, 2}, {"fallout4", 3, 4}};
}

struct Rig
{
  DownloadManager manager;
  OrganizerCore core;
  std::unique_ptr<DownloadList> list;

  Rig()
  {
    fill(manager);
    core.manager    = &manager;
    core.m_settings = g_settings;
    list            = std::make_unique<DownloadList>(core);
  }

  QVariant data(int row, int column, int role = Qt::DisplayRole) const
  {
    return list->data(list->index(row, column, {}), role);
  }
};

QStringList names(const DownloadList& list, const QModelIndex& parent = {})
{
  QStringList result;
  for (int row = 0; row < list.rowCount(parent); ++row) {
    result << list.index(row, 0, parent).data().toString();
  }
  return result;
}

void flat()
{
  Rig rig;
  DownloadList& list = *rig.list;
  list.groups().setGrouped(false);
  QAbstractItemModelTester tester(&list,
                                  QAbstractItemModelTester::FailureReportingMode::Warning);

  CHECK(list.rowCount() == 7);
  CHECK(list.columnCount({}) == DownloadList::COL_COUNT);
  const QModelIndex first = list.index(0, 0, {});
  CHECK(first.isValid());
  CHECK(list.rowCount(first) == 0);
  CHECK(!list.index(0, 0, first).isValid());
  CHECK(!list.index(-1, 0, {}).isValid());
  CHECK(!list.index(0, -1, {}).isValid());
  CHECK(!list.index(0, DownloadList::COL_COUNT, {}).isValid());
  CHECK(!list.index(7, 0, {}).isValid());
  CHECK(!list.parent(first).isValid());
  CHECK(!DownloadList::isGroup(first));
  CHECK(list.downloadRow(first) == 0);
  CHECK(list.downloadRow({}) == -1);
  CHECK(list.flags(first) & Qt::ItemIsDragEnabled);

  // the headers
  QStringList headers;
  for (int column = 0; column < DownloadList::COL_COUNT; ++column) {
    headers << list.headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
  }
  CHECK((headers == QStringList{"Name", "Status", "Size", "Date downloaded", "Mod name",
                                "Version", "Nexus ID", "Source Game"}));
  CHECK(!list.headerData(DownloadList::COL_COUNT, Qt::Horizontal, Qt::DisplayRole)
             .isValid());
  CHECK(list.headerData(0, Qt::Vertical, Qt::DisplayRole).toInt() == 1);

  // a download with its information
  g_settings->interface().setMetaDownloads(false);
  CHECK(rig.data(0, DownloadList::COL_NAME).toString() == "delta.7z");
  g_settings->interface().setMetaDownloads(true);
  CHECK(rig.data(0, DownloadList::COL_NAME).toString() == "shown delta.7z");
  CHECK(rig.data(0, DownloadList::COL_MODNAME).toString() == "Delta & <Mod> %2");
  CHECK(rig.data(0, DownloadList::COL_VERSION).toString() ==
        VersionInfo("2.0").canonicalString());
  CHECK(rig.data(0, DownloadList::COL_ID).toString() == "30");
  CHECK(rig.data(0, DownloadList::COL_SOURCEGAME).toString() == "Skyrim SE");
  CHECK(rig.data(0, DownloadList::COL_SIZE).toString() == localizedByteSize(400));
  CHECK(rig.data(0, DownloadList::COL_FILETIME).toDateTime() == Base.addDays(1));
  CHECK(rig.data(0, 0, DownloadList::DownloadRowRole).toInt() == 0);
  CHECK(rig.data(0, 0, Qt::TextAlignmentRole).toInt() ==
        int(Qt::AlignVCenter | Qt::AlignLeft));
  CHECK(!rig.data(0, 0, Qt::UserRole).isValid());
  // without it
  for (const int column : {DownloadList::COL_MODNAME, DownloadList::COL_VERSION,
                           DownloadList::COL_ID, DownloadList::COL_SOURCEGAME}) {
    CHECK(!rig.data(3, column).isValid());
  }

  // every state
  const std::vector<std::pair<State, QString>> states{
      {DownloadManager::STATE_STARTED, "Started"},
      {DownloadManager::STATE_DOWNLOADING, ""},
      {DownloadManager::STATE_CANCELING, "Canceling"},
      {DownloadManager::STATE_PAUSING, "Pausing"},
      {DownloadManager::STATE_CANCELED, "Canceled"},
      {DownloadManager::STATE_PAUSED, "Paused"},
      {DownloadManager::STATE_ERROR, QString::fromUtf8("Retrying\xe2\x80\xa6")},
      {DownloadManager::STATE_FETCHINGMODINFO, "Fetching Info"},
      {DownloadManager::STATE_FETCHINGFILEINFO, "Fetching Info"},
      {DownloadManager::STATE_FETCHINGMODINFO_MD5, "Fetching Info"},
      {DownloadManager::STATE_NOFETCH, "Downloaded"},
      {DownloadManager::STATE_READY, "Downloaded"},
      {DownloadManager::STATE_INSTALLED, "Installed"},
      {DownloadManager::STATE_UNINSTALLED, "Uninstalled"}};
  for (const auto& [state, text] : states) {
    rig.manager.downloads[0].state = state;
    CHECK(rig.data(0, DownloadList::COL_STATUS).toString() == text);
    const QVariant color = rig.data(0, DownloadList::COL_STATUS, Qt::ForegroundRole);
    if (state == DownloadManager::STATE_READY) {
      CHECK(color.value<QColor>() == RevampedTheme::successText());
    } else if (state == DownloadManager::STATE_UNINSTALLED ||
               state == DownloadManager::STATE_PAUSED ||
               state == DownloadManager::STATE_ERROR) {
      CHECK(color.value<QColor>() == RevampedTheme::cautionText());
    } else {
      CHECK(!color.isValid());
    }
  }
  CHECK(!rig.data(0, DownloadList::COL_NAME, Qt::ForegroundRole).isValid());

  // the tool tips: rich text with the information, the failure when there is one
  rig.manager.downloads[0].state = DownloadManager::STATE_READY;
  rig.manager.downloads[0].error = "old";
  const QString tip = rig.data(0, 0, Qt::ToolTipRole).toString();
  CHECK(tip == "Delta &amp; &lt;Mod&gt; %2 (ID 30) " +
                   VersionInfo("2.0").canonicalString() +
                   "<br><span><b>about</b></span>");
  const QString paused = rig.data(2, 0, Qt::ToolTipRole).toString();
  CHECK(paused.endsWith(
      "<br><span>Download failed: server &lt;said&gt; no</span>"));
  const QString incomplete = rig.data(3, 0, Qt::ToolTipRole).toString();
  CHECK(incomplete.startsWith("bravo.7z\nInformation missing"));
  CHECK(incomplete.endsWith("\nDownload failed: broken"));
  rig.manager.downloads[3].error.clear();
  CHECK(!rig.data(3, 0, Qt::ToolTipRole).toString().contains("Download failed"));

  // the icons: a warning for a finished one without information
  CHECK(!rig.data(0, 0, Qt::DecorationRole).value<QIcon>().isNull());
  rig.manager.downloads[4].state = DownloadManager::STATE_READY;
  CHECK(!rig.data(4, 0, Qt::DecorationRole).value<QIcon>().isNull());
  CHECK(!rig.data(5, 0, Qt::DecorationRole).value<QIcon>().isNull());
  CHECK(!rig.data(0, 1, Qt::DecorationRole).isValid());

  // a link still asking Nexus
  CHECK(rig.data(5, DownloadList::COL_NAME).toString() ==
        "Game skyrimse, mod 1, file 2");
  CHECK(rig.data(6, DownloadList::COL_SIZE).toString() == "Unknown");
  CHECK(rig.data(6, DownloadList::COL_STATUS).toString() == "Pending");
  CHECK(!rig.data(6, DownloadList::COL_ID).isValid());
  CHECK(rig.data(5, DownloadList::COL_STATUS, Qt::ForegroundRole).value<QColor>() ==
        RevampedTheme::infoText());
  CHECK(rig.data(5, 0, Qt::ToolTipRole).toString() == "Pending download");
  CHECK(!rig.data(7, 0).isValid());
  CHECK(!list.data({}, Qt::DisplayRole).isValid());

  // dragged: the downloads' own rows, names and archives; a pending one has neither
  QModelIndexList dragged{list.index(1, 0, {}), list.index(1, 1, {}),
                          list.index(5, 0, {}), QModelIndex()};
  std::unique_ptr<QMimeData> mime(list.mimeData(dragged));
  CHECK(mime->text() == ModListDropInfo::DownloadText);
  CHECK(QString::fromUtf8(mime->data(DownloadList::namesMimeType())) == "Alpha.zip");
  CHECK(QString::fromUtf8(mime->data(DownloadList::archivesMimeType())) ==
        "C:/dl/Alpha.zip");
  QByteArray encoded = mime->data("application/x-qabstractitemmodeldatalist");
  QDataStream stream(&encoded, QIODevice::ReadOnly);
  QStringList rows;
  while (!stream.atEnd()) {
    int row, column;
    QMap<int, QVariant> roles;
    stream >> row >> column >> roles;
    rows << QString("%1:%2").arg(row).arg(column);
  }
  CHECK((rows == QStringList{"1:0", "1:1", "5:0"}));
  std::unique_ptr<QMimeData> pendingOnly(list.mimeData({list.index(5, 0, {})}));
  CHECK(!pendingOnly->hasFormat(DownloadList::namesMimeType()));
  CHECK(list.mimeTypes().contains(DownloadList::namesMimeType()));

  // updates: one row, all of them, and one out of range
  QSignalSpy changed(&list, &QAbstractItemModel::dataChanged);
  QSignalSpy reset(&list, &QAbstractItemModel::modelReset);
  emit rig.manager.update(2);
  CHECK(changed.count() == 1);
  CHECK(changed[0][0].toModelIndex().row() == 2);
  CHECK(changed[0][1].toModelIndex().column() == DownloadList::COL_COUNT - 1);
  emit rig.manager.update(-1);
  CHECK(reset.count() == 1);
  // announced first: one reset, however often it is announced
  QSignalSpy about(&list, &QAbstractItemModel::modelAboutToBeReset);
  emit rig.manager.aboutToUpdate();
  emit rig.manager.aboutToUpdate();
  rig.manager.downloads.pop_back();
  emit rig.manager.update(-1);
  CHECK(about.count() == 1 && reset.count() == 2);
  CHECK(list.rowCount() == 6);
  // regrouping while one is announced ends it too
  emit rig.manager.aboutToUpdate();
  list.regroup();
  CHECK(about.count() == 2 && reset.count() == 3);
  kit::logLines().clear();
  emit rig.manager.update(6);
  CHECK(kit::logHas("invalid row 6 in download list"));
  CHECK(changed.count() == 1);

  // the origin of each one
  QString listName;
  CHECK(list.originKey(0, &listName) == "nexus" && listName.isEmpty());
  CHECK(list.originKey(1, &listName) == "list:Zeta list" && listName == "Zeta list");
  CHECK(list.originKey(2) == "other");
  CHECK(list.originKey(3) == "other");
  CHECK(list.originKey(-1) == "nexus");
  CHECK(list.originKey(20) == "nexus");
  rig.manager.downloads[0].info->repository = "nexus";
  CHECK(list.originKey(0) == "nexus");
  rig.manager.downloads[0].info->modID = 0;
  CHECK(list.originKey(0) == "other");
}

void grouped()
{
  Rig rig;
  DownloadList& list = *rig.list;
  list.groups().setGrouped(false);
  for (const QString& name : list.groups().categories()) {
    list.groups().removeCategory(name);
  }
  list.groups().setGrouped(true);
  list.groups().addCategory("Mine");
  list.groups().addCategory("Empty");
  list.groups().setCategory({"charlie.rar"}, "Mine");
  QAbstractItemModelTester tester(&list,
                                  QAbstractItemModelTester::FailureReportingMode::Warning);

  using N = QStringList;
  CHECK((names(list) == N{"Mine (1)", "Empty (0)", "Alpha list (1)", "Zeta list (1)",
                          "Nexus Mods (3)", "Other sites and manual (1)"}));
  const QModelIndex mine  = list.index(0, 0, {});
  const QModelIndex nexus = list.index(4, 0, {});
  CHECK(DownloadList::isGroup(mine));
  CHECK(list.downloadRow(mine) == -1);
  CHECK(list.flags(mine) == (Qt::ItemIsEnabled | Qt::ItemIsDropEnabled));
  CHECK(!list.parent(mine).isValid());
  CHECK(!list.parent({}).isValid());
  CHECK(list.rowCount(mine) == 1);
  CHECK(list.rowCount(list.index(0, 1, {})) == 0);
  CHECK(!list.index(6, 0, {}).isValid());
  CHECK(!list.index(1, 0, mine).isValid());
  const QModelIndex charlie = list.index(0, 0, mine);
  CHECK(list.downloadRow(charlie) == 2);
  CHECK(list.parent(charlie) == mine);
  CHECK(list.rowCount(charlie) == 0);
  CHECK(!list.index(0, 0, charlie).isValid());
  CHECK(list.downloadRow(list.index(0, 0, nexus)) == 0);
  CHECK(list.downloadRow(list.index(1, 0, nexus)) == 5);
  CHECK(list.downloadRow(list.index(2, 0, nexus)) == 6);

  // what a heading says
  CHECK(list.data(list.index(0, 1, {}), Qt::DisplayRole).isNull());
  CHECK(mine.data(DownloadList::GroupKeyRole).toString() == "cat:Mine");
  CHECK(mine.data(DownloadList::GroupKindRole).toInt() == DownloadList::GROUP_CATEGORY);
  CHECK(mine.data(DownloadList::GroupNameRole).toString() == "Mine");
  CHECK(mine.data(DownloadList::GroupSizeRole).toString() == localizedByteSize(300));
  CHECK(mine.data(DownloadList::DownloadRowRole).toInt() == -1);
  // a heading's size is that of the downloads the search left in it
  {
    struct Search : QSortFilterProxyModel
    {
      bool filterAcceptsRow(int row, const QModelIndex& parent) const override
      {
        const QModelIndex i = sourceModel()->index(row, 0, parent);
        const int download  = i.data(DownloadList::DownloadRowRole).toInt();
        return download != 2 && download != 5;  // charlie, and one from Nexus
      }
    } search;
    search.setSourceModel(&list);
    CHECK(DownloadList::shownSize(mine) == localizedByteSize(300));
    CHECK(DownloadList::shownSize(nexus) ==
          nexus.data(DownloadList::GroupSizeRole).toString());
    const QModelIndex emptied = search.index(0, 0, {});
    CHECK(search.rowCount(emptied) == 0);
    CHECK(DownloadList::shownSize(emptied.siblingAtColumn(2)) == localizedByteSize(0));
    const QModelIndex fewer = search.index(4, 0, {});
    CHECK(search.rowCount(fewer) == 2);
    CHECK(DownloadList::shownSize(fewer) ==
          localizedByteSize(
              list.index(0, 0, nexus).data(DownloadList::DownloadSizeRole).toLongLong() +
              list.index(2, 0, nexus).data(DownloadList::DownloadSizeRole).toLongLong()));
    CHECK(DownloadList::shownSize(QModelIndex()) == localizedByteSize(0));
  }
  CHECK(mine.data(Qt::FontRole).value<QFont>().weight() == QFont::DemiBold);
  CHECK(mine.data(Qt::TextAlignmentRole).toInt() ==
        int(Qt::AlignVCenter | Qt::AlignLeft));
  CHECK(!mine.data(Qt::DecorationRole).isValid());
  CHECK(mine.data(Qt::ToolTipRole).toString().startsWith("Your category."));
  CHECK(list.index(2, 0, {}).data(Qt::ToolTipRole).toString().contains("\"Alpha list\""));
  CHECK(nexus.data(Qt::ToolTipRole).toString() == "Downloaded from Nexus Mods.");
  CHECK(list.index(5, 0, {}).data(Qt::ToolTipRole).toString().contains("other sites"));

  // only the downloads are dragged
  std::unique_ptr<QMimeData> mime(list.mimeData({mine, charlie}));
  CHECK(QString::fromUtf8(mime->data(DownloadList::namesMimeType())) == "charlie.rar");

  // one download changed
  QSignalSpy changed(&list, &QAbstractItemModel::dataChanged);
  QSignalSpy reset(&list, &QAbstractItemModel::modelReset);
  emit rig.manager.update(2);
  CHECK(changed.count() == 1 && reset.count() == 0);
  CHECK(changed[0][0].toModelIndex() == charlie);
  // one the groups don't know yet: they are made again
  rig.manager.downloads.push_back({"foxtrot.7z", 1, DownloadManager::STATE_READY, Base,
                                   "", "", nullptr});
  emit rig.manager.update(7);
  CHECK(reset.count() == 1);
  CHECK(names(list).contains("Other sites and manual (2)"));

  // a category goes with its download once it is deleted, but not while another file of
  // that name is listed
  rig.manager.downloads.push_back({"CHARLIE.rar", 1, DownloadManager::STATE_PAUSED, Base,
                                   "", "", nullptr});
  emit rig.manager.downloadDeleted("charlie.rar");
  CHECK(list.groups().categoryOf("charlie.rar") == "Mine");
  rig.manager.downloads.pop_back();
  emit rig.manager.downloadDeleted("charlie.rar");
  CHECK(list.groups().categoryOf("charlie.rar").isEmpty());

  // a download in a category that is gone is grouped by its origin
  emit rig.manager.update(-1);
  CHECK(names(list).contains("Mine (0)"));

  // a collection of the instance knows its files
  const QString collections = g_settings->paths().base() + "/collections";
  kit::write(collections + "/pack.json",
             R"({"name": "Packed", "entries": [{"modId": 30, "fileId": 300}]})");
  emit rig.manager.update(-1);
  CHECK(list.originKey(0) == "list:Packed");
  CHECK(names(list).contains("Packed (1)"));

  // without categories, pending links or other sites there are no such groups
  rig.manager.pending.clear();
  rig.manager.downloads.resize(2);
  list.groups().removeCategory("Mine");
  list.groups().removeCategory("Empty");
  QDir(collections).removeRecursively();
  emit rig.manager.update(-1);
  CHECK((names(list) == N{"Zeta list (1)", "Nexus Mods (1)"}));
  // an index kept from before a download went has no parent left
  const QModelIndex stale = list.index(0, 0, list.index(0, 0, {}));
  CHECK(list.downloadRow(stale) == 1);
  rig.manager.downloads.erase(rig.manager.downloads.begin());
  emit rig.manager.update(-1);
  CHECK((names(list) == N{"Zeta list (1)"}));
  CHECK(!list.parent(stale).isValid());
  list.groups().setGrouped(false);
  CHECK(list.rowCount() == 1);
}

void sorting()
{
  Rig rig;
  DownloadList& list = *rig.list;
  list.groups().setGrouped(false);
  const auto less = [&](int column, int left, int right,
                        Qt::SortOrder order = Qt::AscendingOrder) {
    return list.lessThanPredicate(list.index(left, column, {}),
                                  list.index(right, column, {}), order);
  };
  const auto sorted = [&](int column) {
    std::vector<int> rows{0, 1, 2, 3, 4};
    std::sort(rows.begin(), rows.end(), [&](int a, int b) {
      return less(column, a, b);
    });
    QString result;
    for (int row : rows) {
      result += QString::number(row);
    }
    return result;
  };
  g_settings->interface().setMetaDownloads(false);
  CHECK(sorted(DownloadList::COL_NAME) == "13204");
  // those without information first
  CHECK(sorted(DownloadList::COL_MODNAME).endsWith("120"));
  CHECK(sorted(DownloadList::COL_VERSION).endsWith("201"));
  CHECK(sorted(DownloadList::COL_ID).endsWith("120"));
  CHECK(sorted(DownloadList::COL_SIZE) == "13204");
  CHECK(sorted(DownloadList::COL_FILETIME) == "40213");
  CHECK(sorted(DownloadList::COL_SOURCEGAME).endsWith("210"));
  // paused, error, ready, installed, uninstalled
  CHECK(sorted(DownloadList::COL_STATUS) == "23014");
  // the same state: the newest first
  rig.manager.downloads[4].state = DownloadManager::STATE_READY;
  CHECK(less(DownloadList::COL_STATUS, 0, 4));
  CHECK(!less(DownloadList::COL_STATUS, 4, 0));
  // pending ones after the downloads, in their order
  CHECK(less(DownloadList::COL_NAME, 0, 5));
  CHECK(!less(DownloadList::COL_NAME, 6, 5));

  // groups keep their order either way
  list.groups().setGrouped(true);
  const QModelIndex one = list.index(0, 0, {});
  const QModelIndex two = list.index(1, 0, {});
  CHECK(list.lessThanPredicate(one, two, Qt::AscendingOrder));
  CHECK(!list.lessThanPredicate(one, two, Qt::DescendingOrder));
  CHECK(list.lessThanPredicate(two, one, Qt::DescendingOrder));
  list.groups().setGrouped(false);

}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  g_oldHandler = qInstallMessageHandler(countFailures);
  kit::captureLog("downloadlist_test");
  g_root = kit::scratch("downloadlist");
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  QDir().mkpath(g_root + "/instance");
  g_settings = &settings;

  const std::pair<const char*, void (*)()> tests[] = {
      {"flat", flat}, {"grouped", grouped}, {"sorting", sorting}};
  for (const auto& [name, test] : tests) {
    std::printf("-- %s\n", name);
    test();
  }
  CHECK(g_modelFailures == 0);
  return kit::finish("downloadlist_test");
}
