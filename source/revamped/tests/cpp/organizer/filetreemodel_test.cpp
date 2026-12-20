// MO2 Revamped: tests for filetreemodel.cpp and filetreeitem.cpp (not shipped), the Data tab's
// model: real folders and a real archive in the temp folder read into a real directory
// structure, refreshed as mods come and go, with its filters, sorting, texts, icons and tool
// tips. The core is a stand-in (filetreemodel_fakes.h, force-included by coverage.ps1). The
// model runs under QAbstractItemModelTester.
// Build and run: coverage.ps1 -Only organizer -OnlyTests filetreemodel_test
#include "filetreemodel.h"

#include "modinfo.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "testkit.h"
#include "testlog.h"

#include <bsaarchive.h>
#include <utility.h>

#include <QApplication>
#include <QLocale>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QTest>
#include <QtTest/QAbstractItemModelTester>

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

// ---- what the sources ask of the rest of the program

QString ModInfo::s_HiddenExt = ".mohidden";

QString UnmanagedModName()
{
  return "<Unmanaged>";
}

namespace
{
QString g_root;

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

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

QString dir(const QString& mod)
{
  return g_root + "/" + mod;
}

// a general BA2 with one file: the kind of archive that tells a file's unpacked size
void makeBa2(const QString& path, const QByteArray& name, quint32 packed,
             quint32 unpacked)
{
  QByteArray b;
  QDataStream out(&b, QIODevice::WriteOnly);
  out.setByteOrder(QDataStream::LittleEndian);
  const auto text = [&](const char* s) {
    out.writeRawData(s, static_cast<int>(std::strlen(s)));
  };
  const quint32 dataStart = 24 + 36;
  text("BTDX");
  out << quint32(1);
  text("GNRL");
  out << quint32(1) << quint32(dataStart + 16) << quint32(0);
  out << quint32(0x11111111);
  text("nif");
  out << quint8(0) << quint32(0x22222222) << quint32(0x00100100) << dataStart
      << quint32(0) << packed << unpacked << quint32(0xBAADF00D);
  for (int i = 0; i < 16; ++i) {
    out << quint8(0);
  }
  out << quint16(name.size());
  out.writeRawData(name.constData(), static_cast<int>(name.size()));
  kit::write(path, b);
}

void makeFiles()
{
  QDir().mkpath(dir("Zip"));
  makeBa2(g_root + "/Zip.ba2", "props\\zip.nif", 50, 400);
  kit::write(dir("data") + "/base.txt", "base");
  kit::write(dir("data") + "/textures/sky.dds", "sky");
  kit::write(dir("A") + "/textures/sky.dds", "sky A");
  kit::write(dir("A") + "/textures/a.dds", "a");
  kit::write(dir("A") + "/docs/readme.md", "readme");
  kit::write(dir("A") + "/old.mohidden/c.txt", "c");
  kit::write(dir("A") + "/zz.txt.mohidden", "z");
  kit::write(dir("A") + "/noext", "n");
  QDir().mkpath(dir("A") + "/empty");
  QDir().mkpath(dir("B & Co") + "/textures");
  kit::write(dir("B & Co") + "/textures/sky.dds", "sky B, longer");
  kit::write(dir("B & Co") + "/meshes/b.nif", "b");
  kit::write(dir("B & Co") + "/old.mohidden/c.txt", "c B");
  kit::write(dir("B & Co") + "/zz.txt.mohidden", "z B");
  kit::write(dir("C") + "/aaa/first.txt", "1");
  kit::write(dir("C") + "/zzz/last.txt", "2");
  kit::write(dir("C") + "/0.txt", "0");
  kit::write(dir("C") + "/c.txt", "c");
  kit::write(dir("C") + "/zz9.txt", "9");

  BSA::Archive archive;
  archive.setType(TYPE_FALLOUT3);
  kit::write(g_root + "/source.bin", QByteArray(3000, 'q'));
  archive.getRoot()->addFolder("sounds")->addFile(
      archive.createFile("x.wav", W(g_root + "/source.bin"), true));
  archive.getRoot()->addFolder("textures")->addFile(
      archive.createFile("a.dds", W(g_root + "/source.bin"), false));
  CHECK(archive.write(std::filesystem::path(W(dir("B & Co") + "/B.bsa"))) ==
        BSA::ERROR_NONE);
}

const QString ModB = "B & Co";

// the structure of the game's folder and these mods, in this order
std::unique_ptr<DirectoryEntry> structure(const QStringList& mods, bool withArchive)
{
  DirectoryStats stats;
  auto root = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
  root->addFromOrigin(L"data", W(dir("data")), 0, stats);
  int priority = 1;
  for (const QString& mod : mods) {
    root->addFromOrigin(mod.toStdWString(), W(dir(mod)), priority, stats);
    if (withArchive && mod == ModB) {
      root->addFromBSA(mod.toStdWString(), W(dir(mod)), W(dir(mod) + "/B.bsa"), priority,
                       0, stats);
    }
    if (withArchive && mod == "Zip") {
      root->addFromBSA(mod.toStdWString(), W(dir(mod)), W(g_root + "/Zip.ba2"), priority,
                       1, stats);
    }
    ++priority;
  }
  root->getFileRegister()->sortOrigins();
  return root;
}

class Model : public FileTreeModel
{
public:
  using FileTreeModel::createIndex;
  using FileTreeModel::FileTreeModel;
};

struct Rig
{
  OrganizerCore core;
  std::unique_ptr<DirectoryEntry> root;
  std::unique_ptr<Model> model;

  Rig()
  {
    model = std::make_unique<Model>(core);
  }

  void use(const QStringList& mods, bool archive = true)
  {
    auto next      = structure(mods, archive);
    core.directory = next.get();
    root           = std::move(next);
  }

  void show(const QStringList& mods, bool archive = true)
  {
    use(mods, archive);
    model->refresh();
  }

  // the index of a path like "textures/sky.dds", loading the folders on the way
  QModelIndex find(const QString& path, int column = 0)
  {
    QModelIndex parent;
    const QStringList parts = path.split('/');
    for (int i = 0; i < parts.size(); ++i) {
      if (model->canFetchMore(parent)) {
        model->fetchMore(parent);
      }
      QModelIndex found;
      for (int row = 0; row < model->rowCount(parent); ++row) {
        const QModelIndex index = model->index(row, 0, parent);
        if (index.data().toString() == parts[i]) {
          found = index;
        }
      }
      if (!found.isValid()) {
        return {};
      }
      if (i + 1 == parts.size()) {
        return found.siblingAtColumn(column);
      }
      parent = found;
    }
    return {};
  }

  QStringList names(const QModelIndex& parent = {})
  {
    QStringList result;
    for (int row = 0; row < model->rowCount(parent); ++row) {
      result << model->index(row, 0, parent).data().toString();
    }
    return result;
  }

  FileTreeItem* item(const QString& path)
  {
    return model->itemFromIndex(find(path));
  }

  // what the view does when a folder is opened
  void open(const QString& path)
  {
    const QModelIndex index = find(path);
    if (model->canFetchMore(index)) {
      model->fetchMore(index);
    }
    model->itemFromIndex(index)->setExpanded(true);
  }
};

using N = QStringList;

// ---------------------------------------------------------------------------------

void showing()
{
  Rig rig;
  CHECK(rig.model->enabled());
  CHECK(!rig.model->fullyLoaded());
  rig.show({"A", ModB});
  CHECK(rig.model->columnCount() == FileTreeModel::ColumnCount);
  QStringList headers;
  for (int column = 0; column < FileTreeModel::ColumnCount; ++column) {
    headers << rig.model->headerData(column, Qt::Horizontal).toString();
  }
  CHECK((headers == N{"Name", "Origin", "Type", "Size", "Date modified"}));
  CHECK(!rig.model->headerData(-1, Qt::Horizontal).isValid());
  CHECK(!rig.model->headerData(FileTreeModel::ColumnCount, Qt::Horizontal).isValid());
  CHECK(!rig.model->headerData(0, Qt::Horizontal, Qt::ToolTipRole).isValid());

  // folders first, then files; archives aren't shown unless asked for
  CHECK((rig.names() == N{"docs", "empty", "meshes", "old.mohidden", "sounds",
                          "textures", "B.bsa", "base.txt", "noext", "zz.txt.mohidden"}));
  const QModelIndex textures = rig.find("textures");
  CHECK(rig.model->hasChildren(textures));
  CHECK(!rig.model->hasChildren(textures.siblingAtColumn(1)));
  CHECK(!rig.model->hasChildren(rig.find("base.txt")));
  CHECK(!rig.model->hasChildren(rig.find("empty")));  // known to be empty
  CHECK(rig.model->flags(rig.find("base.txt")) & Qt::ItemNeverHasChildren);
  CHECK(!(rig.model->flags(textures) & Qt::ItemNeverHasChildren));
  CHECK(rig.model->rowCount(textures.siblingAtColumn(1)) == 0);
  CHECK(!rig.model->index(0, 0, textures.siblingAtColumn(1)).isValid());
  CHECK((rig.names(textures) == N{}));
  CHECK(rig.model->canFetchMore(textures));
  auto tester = std::make_unique<QAbstractItemModelTester>(
      rig.model.get(), QAbstractItemModelTester::FailureReportingMode::Warning);
  tester->setUseFetchMore(false);
  rig.model->fetchMore(textures);
  CHECK((rig.names(textures) == N{"a.dds", "sky.dds"}));
  CHECK(rig.model->parent(rig.model->index(0, 0, textures)) == textures);
  CHECK(!rig.model->parent(textures).isValid());
  CHECK(!rig.model->parent({}).isValid());

  // disabled: nothing opens
  rig.model->setEnabled(false);
  CHECK(!rig.model->enabled());
  CHECK(!rig.model->hasChildren(textures));
  CHECK(!rig.model->canFetchMore(rig.find("docs")));
  rig.model->setEnabled(true);

  // everything, for a search
  rig.model->ensureFullyLoaded();
  CHECK(rig.model->fullyLoaded());
  rig.model->ensureFullyLoaded();
  CHECK(!rig.model->canFetchMore(rig.find("docs")));
  CHECK((rig.names(rig.find("docs")) == N{"readme.md"}));

  // the texts
  const auto text = [&](const QString& path, int column) {
    return rig.find(path, column).data().toString();
  };
  CHECK(text("textures/sky.dds", FileTreeModel::ModName) == ModB);
  CHECK(text("textures/a.dds", FileTreeModel::ModName) == "A");
  CHECK(text("base.txt", FileTreeModel::ModName) == "<Unmanaged>");
  CHECK(!text("base.txt", FileTreeModel::FileType).isEmpty());
  CHECK(!text("noext", FileTreeModel::FileType).isEmpty());
  CHECK(!text("textures", FileTreeModel::FileType).isEmpty());
  CHECK(text("textures/sky.dds", FileTreeModel::FileSize) == localizedByteSize(13));
  CHECK(!rig.find("textures", FileTreeModel::FileSize).data().isValid());
  CHECK(text("base.txt", FileTreeModel::LastModified) ==
        QLocale::system().toString(
            QFileInfo(dir("data") + "/base.txt").lastModified(), QLocale::ShortFormat));
  CHECK(!rig.find("textures", FileTreeModel::LastModified).data().isValid());
  CHECK(!rig.model->data(rig.find("base.txt").siblingAtColumn(7)).isValid());

  // conflicts in the origin column, icons, fonts and other roles
  CHECK(rig.find("textures/sky.dds", FileTreeModel::ModName)
            .data(Qt::ForegroundRole)
            .isValid());
  CHECK(!rig.find("base.txt", FileTreeModel::ModName).data(Qt::ForegroundRole).isValid());
  CHECK(!rig.find("textures/sky.dds").data(Qt::ForegroundRole).isValid());
  CHECK(!rig.find("base.txt").data(Qt::DecorationRole).value<QIcon>().isNull());
  CHECK(!rig.find("base.txt", 1).data(Qt::DecorationRole).isValid());
  CHECK(rig.find("zz.txt.mohidden").data(Qt::FontRole).value<QFont>().strikeOut());
  CHECK(!rig.find("base.txt").data(Qt::FontRole).value<QFont>().italic());
  CHECK(!rig.find("base.txt").data(Qt::UserRole).isValid());

  // tool tips: a folder; a file with its other places, escaped
  const QString folder = textures.data(Qt::ToolTipRole).toString();
  CHECK(folder.contains("<b>Directory:</b> textures</p>"));
  CHECK(folder.contains("Data\\textures"));
  const QString sky = rig.find("textures/sky.dds").data(Qt::ToolTipRole).toString();
  CHECK(sky.contains("<b>Virtual path:</b> Data\\textures\\sky.dds"));
  CHECK(sky.contains("<b>From:</b> B &amp; Co"));
  CHECK(sky.contains("<b>Also in:</b>\n"));
  CHECK(sky.contains("<li>data</li><li>A</li></ul>"));
  const QString mesh = rig.find("meshes/b.nif").data(Qt::ToolTipRole).toString();
  CHECK(!mesh.contains("Also in"));
  const QString once = rig.find("old.mohidden/c.txt").data(Qt::ToolTipRole).toString();
  CHECK(once.contains("<b>Also in:</b> A</p>"));
  // the file went since the tree was made
  rig.use({ModB});
  CHECK(!rig.find("docs/readme.md").data(Qt::ToolTipRole).toString().contains("Also in"));

  tester.reset();
  rig.model->clear();
  CHECK(rig.model->rowCount() == 0);
  CHECK(!rig.model->fullyLoaded());
}

// ---------------------------------------------------------------------------------

void archivesShown()
{
  Rig rig;
  rig.core.m_settings.parsing = true;
  // parsed but not shown: a folder that only holds archived files is left out
  rig.show({"A", ModB});
  CHECK(!rig.names().contains("sounds"));
  CHECK(rig.names().contains("textures"));
  rig.model->setFlags(FileTreeModel::Archives);
  rig.model->clear();
  rig.show({ModB});
  CHECK(rig.names().contains("sounds"));
  rig.model->ensureFullyLoaded();
  const QModelIndex wav = rig.find("sounds/x.wav");
  CHECK(wav.siblingAtColumn(FileTreeModel::ModName).data().toString() ==
        ModB + " (B.bsa)");
  CHECK(wav.data(Qt::FontRole).value<QFont>().italic());
  CHECK(wav.siblingAtColumn(FileTreeModel::FileSize).data().toString() ==
        localizedByteSize(
            rig.core.directory->searchFile(L"sounds\\x.wav")->getFileSize()));
  CHECK(!wav.siblingAtColumn(FileTreeModel::LastModified).data().isValid());
  CHECK(!wav.siblingAtColumn(FileTreeModel::FileType).data().toString().isEmpty());
  // stored in the archive as it is
  const QModelIndex packed = rig.find("textures/a.dds");
  CHECK(packed.siblingAtColumn(FileTreeModel::FileSize).data().toString() ==
        localizedByteSize(3000));
  // an archive that says the unpacked size too shows both
  rig.show({ModB, "Zip"});
  rig.model->ensureFullyLoaded();
  CHECK(rig.find("props/zip.nif", FileTreeModel::FileSize).data().toString() ==
        localizedByteSize(50) + " (" + localizedByteSize(400) + ")");
  rig.model->clear();
  rig.show({ModB});
  rig.model->ensureFullyLoaded();

  // a loose file takes the archived one's place: its own size, not the archive's
  rig.open("textures");
  rig.open("sounds");
  rig.show({ModB, "A"});
  CHECK(rig.find("textures/a.dds", FileTreeModel::ModName).data().toString() == "A");
  CHECK(rig.find("textures/a.dds", FileTreeModel::FileSize).data().toString() ==
        localizedByteSize(1));
  // and back
  rig.show({"A", ModB});
  CHECK(rig.find("textures/a.dds", FileTreeModel::ModName).data().toString() == "A");
  rig.show({ModB});
  CHECK(rig.find("textures/a.dds", FileTreeModel::ModName).data().toString() ==
        ModB + " (B.bsa)");
  CHECK(rig.find("textures/a.dds", FileTreeModel::FileSize).data().toString() ==
        localizedByteSize(3000));

  // folders inside folders are updated in place, and shown when something is in them
  kit::write(dir("Deep") + "/deep/er/still/x.txt", "x");
  QDir().mkpath(dir("Deep") + "/hollow/inner");
  rig.model->clear();
  rig.model->setFlags(FileTreeModel::PruneDirectories);
  rig.show({"Deep"});
  rig.open("deep");
  rig.open("deep/er");
  rig.open("deep/er/still");
  kit::write(dir("Deep") + "/deep/er/still/y.txt", "y");
  rig.show({"Deep"});
  CHECK((rig.names(rig.find("deep/er/still")) == N{"x.txt", "y.txt"}));
  CHECK(rig.item("deep/er/still")->virtualPath() == "Data\\deep\\er\\still");
  CHECK(!rig.names().contains("hollow"));
  rig.model->setFlags(FileTreeModel::Archives);

  // archive parsing off hides them whatever the tree asks
  rig.core.m_settings.parsing = false;
  rig.show({ModB});
  CHECK(!rig.names(rig.find("sounds")).contains("x.wav"));
}

// ---------------------------------------------------------------------------------

void refreshing()
{
  Rig rig;
  rig.show({"A"}, false);
  QAbstractItemModelTester tester(rig.model.get(),
                                  QAbstractItemModelTester::FailureReportingMode::Warning);
  tester.setUseFetchMore(false);
  rig.open("textures");
  rig.open("docs");
  rig.item("docs")->setExpanded(false);  // closed again, still loaded
  CHECK(rig.names(rig.find("textures")) == N({"a.dds", "sky.dds"}));
  const QPersistentModelIndex sky = rig.find("textures/sky.dds");

  // a mod comes: new folders and files between the others
  rig.show({"A", ModB, "C"}, false);
  CHECK((rig.names() == N{"aaa", "docs", "empty", "meshes", "old.mohidden", "textures",
                          "zzz", "0.txt", "B.bsa", "base.txt", "c.txt", "noext",
                          "zz.txt.mohidden", "zz9.txt"}));
  CHECK(sky.isValid() && sky.sibling(sky.row(), 1).data().toString() == ModB);
  CHECK(sky.sibling(sky.row(), 1).data(Qt::ForegroundRole).isValid());
  // the closed folder is read again when next opened
  CHECK(rig.model->canFetchMore(rig.find("docs")));
  CHECK(rig.model->rowCount(rig.find("docs")) == 0);

  // and goes: the others stay
  rig.show({"A"}, false);
  CHECK((rig.names() == N{"docs", "empty", "old.mohidden", "textures", "base.txt",
                          "noext", "zz.txt.mohidden"}));
  CHECK(sky.isValid() && sky.sibling(sky.row(), 1).data().toString() == "A");
  // another mod with the same file, without winning: only the conflict mark changes
  rig.show({ModB, "A"}, false);
  CHECK(sky.sibling(sky.row(), 1).data().toString() == "A");
  rig.show({"A"}, false);
  rig.show({}, false);
  CHECK((rig.names() == N{"textures", "base.txt"}));
  CHECK(!sky.sibling(sky.row(), 1).data(Qt::ForegroundRole).isValid());

  // opening a folder doesn't remove rows during the layout: it is queued
  rig.show({"A"}, false);
  rig.open("docs");
  rig.item("docs")->setExpanded(false);
  const QModelIndex docs = rig.find("docs");
  CHECK(rig.model->rowCount(docs) == 1);
  rig.use({"A", ModB}, false);
  rig.model->fetchMore({});
  CHECK(QTest::qWaitFor(
      [&] {
        return rig.model->rowCount(rig.find("docs")) == 0;
      },
      5000));

  // a folder gone since the tree was made can't be opened
  rig.show({ModB}, false);
  rig.use({}, false);
  kit::logLines().clear();
  rig.model->fetchMore(rig.model->index(0, 0, {}));
  CHECK(kit::logHas("directory 'meshes' not found"));
}

void filters()
{
  Rig rig;
  rig.show({"A", ModB, "C"}, false);
  rig.model->ensureFullyLoaded();
  rig.open("textures");

  // empty folders pruned
  rig.model->setFlags(FileTreeModel::PruneDirectories);
  rig.model->refresh();
  CHECK(!rig.names().contains("empty"));
  CHECK(rig.names().contains("docs"));
  rig.model->clear();
  rig.model->refresh();
  CHECK(!rig.names().contains("empty"));

  // conflicts only; hidden files and folders don't count
  rig.model->setFlags(FileTreeModel::ConflictsOnly | FileTreeModel::PruneDirectories);
  rig.model->refresh();
  CHECK((rig.names() == N{"textures"}));
  rig.model->ensureFullyLoaded();
  CHECK((rig.names(rig.find("textures")) == N{"sky.dds"}));
  // a loaded folder left with nothing is pruned
  rig.open("textures");
  rig.show({"C"}, false);
  CHECK((rig.names() == N{"textures"}) || rig.names().isEmpty());
  rig.model->refresh();
  CHECK(rig.names().isEmpty());
  // and new ones without conflicts stay out
  rig.show({"A", "C"}, false);
  CHECK((rig.names() == N{"textures"}));
  // without pruning, folders stay but hidden ones
  rig.model->clear();
  rig.model->setFlags(FileTreeModel::ConflictsOnly);
  rig.show({"A", ModB}, false);
  CHECK(rig.names().contains("docs"));
  CHECK(!rig.names().contains("old.mohidden"));
  CHECK(!rig.names().contains("base.txt"));
}

// ---------------------------------------------------------------------------------

void sorting()
{
  Rig rig;
  rig.show({"A", ModB}, false);
  rig.model->ensureFullyLoaded();
  QSortFilterProxyModel proxy;
  proxy.setSourceModel(rig.model.get());

  const QPersistentModelIndex base = rig.find("base.txt");
  rig.open("textures");
  const QPersistentModelIndex sky = rig.find("textures/sky.dds", 1);
  const auto files = [&] {
    return rig.names().mid(5);
  };
  rig.model->sort(FileTreeModel::FileName, Qt::DescendingOrder);
  CHECK((files() == N{"zz.txt.mohidden", "noext", "base.txt", "B.bsa"}));
  CHECK(rig.names().first() == "textures");  // folders stay first
  CHECK(base.data().toString() == "base.txt");
  CHECK(sky.data().toString() == ModB);
  CHECK((rig.names(rig.find("textures")) == N{"sky.dds", "a.dds"}));
  rig.model->sort(FileTreeModel::ModName);
  CHECK(files().first() == "base.txt" || files().last() == "base.txt");
  rig.model->sort(FileTreeModel::FileType);
  CHECK(base.data().toString() == "base.txt");
  rig.model->sort(FileTreeModel::FileSize);
  CHECK(files().last() == "B.bsa");
  CHECK(rig.names().first() == "docs" || rig.names().indexOf("B.bsa") > 4);
  rig.model->sort(FileTreeModel::FileSize, Qt::DescendingOrder);
  CHECK(files().first() == "B.bsa");
  CHECK(rig.names().indexOf("textures") < 5);
  QFile newest(dir("data") + "/base.txt");
  CHECK(newest.open(QIODevice::ReadWrite) &&
        newest.setFileTime(QDateTime::currentDateTime().addDays(1),
                           QFileDevice::FileModificationTime));
  newest.close();
  rig.model->clear();
  rig.show({"A", ModB}, false);
  rig.model->sort(FileTreeModel::LastModified, Qt::DescendingOrder);
  CHECK(files().first() == "base.txt");
  rig.model->sort(FileTreeModel::ColumnCount);  // no such column
  CHECK(rig.names().size() == 9);

  // opening folders one after the other sorts them a moment later
  rig.model->sort(FileTreeModel::FileName);
  rig.model->clear();
  rig.show({"A", ModB}, false);
  kit::logLines().clear();
  const QModelIndex textures = rig.find("textures");
  rig.model->fetchMore(textures);
  rig.item("textures")->setExpanded(true);
  rig.item("textures")->setExpanded(true);
  CHECK(QTest::qWaitFor(
      [&] {
        return kit::logHas("sort item timer: sorting 1 items", false);
      },
      5000));
  // without one in particular, everything
  rig.model->fetchMore(rig.find("docs"));
  QTest::qWait(30);
  CHECK((rig.names(rig.find("textures")) == N{"a.dds", "sky.dds"}));

  // not while everything is being opened
  rig.model->aboutToExpandAll();
  QSignalSpy sorted(rig.model.get(), &QAbstractItemModel::layoutChanged);
  rig.model->queueSortItem(rig.item("textures"));
  QTest::qWait(30);
  CHECK(sorted.isEmpty());
  rig.model->expandedAll();
  CHECK(sorted.count() == 1);
}

// ---------------------------------------------------------------------------------

void brokenIndexes()
{
  Rig rig;
  rig.show({"A"}, false);
  FileTreeItem* root = rig.model->itemFromIndex({});
  kit::logLines().clear();
  CHECK(!rig.model->index(99, 0).isValid());
  CHECK(!rig.model->index(-1, 0).isValid());
  CHECK(kit::logHas("row -1 out of range"));
  // an index of nothing
  const QModelIndex none = rig.model->createIndex(0, 0, static_cast<void*>(nullptr));
  CHECK(!rig.model->index(0, 0, none).isValid());
  CHECK(kit::logHas("parentIndex has no internal pointer"));
  CHECK(!rig.model->parent(none).isValid());
  CHECK(kit::logHas("parent(): no internal pointer"));
  CHECK(rig.model->itemFromIndex(none) == nullptr);
  CHECK(kit::logHas("itemFromIndex(): no internal pointer"));
  CHECK(rig.model->rowCount(none) == 0);
  CHECK(!rig.model->hasChildren(none));
  CHECK(!rig.model->canFetchMore(none));
  rig.model->fetchMore(none);
  CHECK(!rig.model->data(none, Qt::DisplayRole).isValid());
  CHECK(!rig.model->data(none, Qt::FontRole).isValid());
  CHECK(!rig.model->data(none, Qt::ToolTipRole).isValid());
  CHECK(!rig.model->data(none.siblingAtColumn(1), Qt::ForegroundRole).isValid());
  CHECK(!rig.model->data(none, Qt::DecorationRole).isValid());
  // a row past the end
  const QModelIndex past = rig.model->createIndex(99, 0, root);
  kit::logLines().clear();
  CHECK(rig.model->itemFromIndex(past) == nullptr);
  CHECK(kit::logHas("row 99 is out of range"));
  // a folder its parent doesn't know
  auto stray = FileTreeItem::createDirectory(rig.model.get(), root, L"", L"stray");
  const QModelIndex orphan = rig.model->createIndex(0, 0, stray.get());
  CHECK(!rig.model->parent(orphan).isValid());
  CHECK(kit::logHas("not found in parent"));
}

// ---------------------------------------------------------------------------------
// the items themselves
// ---------------------------------------------------------------------------------
void items()
{
  auto root = FileTreeItem::createDirectory(nullptr, nullptr, L"", L"");
  auto add  = [&](const wchar_t* name) {
    auto item = FileTreeItem::createFile(nullptr, root.get(), L"sub", name);
    FileTreeItem* raw = item.get();
    root->add(std::move(item));
    return raw;
  };
  FileTreeItem* one = add(L"one.txt");
  FileTreeItem* two = add(L"two.txt");
  CHECK(one->virtualPath() == "Data\\sub\\one.txt");
  CHECK(one->dataRelativeFilePath() == "sub\\one.txt");
  CHECK(root->dataRelativeFilePath().isEmpty());
  CHECK(one->parent() == root.get());
  CHECK(one->icon() == QFileIconProvider::File);
  CHECK(root->icon() == QFileIconProvider::Folder);
  CHECK(root->childIndex(*two) == 1);

  kit::logLines().clear();
  root->insert(FileTreeItem::createFile(nullptr, root.get(), L"", L"x"), 9);
  CHECK(kit::logHas("can't insert child"));
  root->remove(9);
  CHECK(kit::logHas("can't remove child at 9"));
  root->remove(1, 5);
  CHECK(kit::logHas("can't remove children from 1 n=5"));
  CHECK(root->children().size() == 2);
  root->insert(FileTreeItem::createFile(nullptr, root.get(), L"", L"zero"), 0);
  CHECK(root->childIndex(*one) == 1);  // moved from where it was
  CHECK(root->childIndex(*one) == 1);
  CHECK(root->childIndex(*root) == -1);
  root->remove(0);
  CHECK(root->childIndex(*two) == 1);

  // a file that isn't there
  one->setOrigin(1, L"C:\\no\\such\\file.mo2rtest", FileTreeItem::NoFlags, L"mod");
  kit::logLines().clear();
  CHECK(!one->fileSize());
  CHECK(kit::logHas("can't get file size", false));
  CHECK(!one->fileSize());
  CHECK(!one->lastModified());
  CHECK(kit::logHas("can't get last modified date"));
  CHECK(!one->lastModified());
  CHECK(one->fileType().has_value());
  CHECK(kit::logHas("SHGetFileInfoW failed"));
  // the same ending asked once
  two->setOrigin(1, L"C:\\other\\file.mo2rtest", FileTreeItem::NoFlags, L"mod");
  CHECK(two->fileType() == one->fileType());
  CHECK(!kit::logHas("SHGetFileInfoW failed"));
  // sizes given are kept until the origin changes
  one->setFileSize(7);
  one->setCompressedFileSize(3);
  CHECK(one->fileSize() == 7u);
  CHECK(one->compressedFileSize() == 3u);
  one->setOrigin(2, L"", FileTreeItem::NoFlags, L"other");
  CHECK(!one->compressedFileSize());
  CHECK(!one->lastModified()->isValid());

  // folders go first when sorted by size or date too
  {
    auto top = FileTreeItem::createDirectory(nullptr, nullptr, L"", L"");
    top->setLoaded(true);
    top->setExpanded(true);  // while empty: there is no model to queue a sort with
    top->add(FileTreeItem::createFile(nullptr, top.get(), L"", L"file"));
    top->add(FileTreeItem::createDirectory(nullptr, top.get(), L"", L"folder"));
    top->sort(FileTreeModel::FileSize, Qt::AscendingOrder, true);
    CHECK(top->children().front()->isDirectory());
  }

  // visibility follows the parents; unloading drops the children
  auto folder = FileTreeItem::createDirectory(nullptr, root.get(), L"", L"folder");
  FileTreeItem* sub = folder.get();
  root->add(std::move(folder));
  CHECK(!sub->areChildrenVisible());
  sub->setLoaded(false);
  sub->unload();
  sub->setLoaded(true);
  sub->unload();
  CHECK(!sub->isLoaded());
  CHECK(sub->debugName() == "Data\\folder(ld=0,cs=0)");
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  g_oldHandler = qInstallMessageHandler(countFailures);
  kit::captureLog("filetreemodel_test");
  g_root = kit::scratch("filetree");
  makeFiles();

  const std::pair<const char*, void (*)()> tests[] = {
      {"showing", showing},     {"archivesShown", archivesShown},
      {"refreshing", refreshing}, {"filters", filters},
      {"sorting", sorting},     {"brokenIndexes", brokenIndexes},
      {"items", items}};
  for (const auto& [name, test] : tests) {
    std::printf("-- %s\n", name);
    test();
  }
  CHECK(g_modelFailures == 0);
  return kit::finish("filetreemodel_test");
}
