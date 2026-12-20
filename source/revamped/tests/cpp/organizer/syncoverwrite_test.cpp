// MO2 Revamped: tests for syncoverwritedialog.cpp (not shipped), the window that moves what
// Overwrite has back into the mods: real folders and a real archive in the temp folder read into
// a real directory structure. syncoverwritedialog.cpp is part of this source, so the Recycle Bin
// is a stand-in that only touches the temp folder.
// Build and run: coverage.ps1 -Only organizer -OnlyTests syncoverwrite_test
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

namespace
{
// what was sent to the "Recycle Bin"; with g_binRefuses the file stays where it is
QStringList g_binned;
bool g_binRefuses = false;
}  // namespace

namespace MOShared
{
ShellRemoveResult testRemove(const QStringList& paths, bool recycle, QWidget*)
{
  ShellRemoveResult result;
  for (const QString& path : paths) {
    if (g_binRefuses || !recycle) {
      result.remaining << path;
    } else {
      g_binned << path + "=" + QString::fromUtf8(kit::read(path));
      QFile::remove(path);
    }
  }
  return result;
}
}  // namespace MOShared

#define shellRemove MOShared::testRemove
#include "syncoverwritedialog.cpp"
#undef shellRemove

#include <bsaarchive.h>
#include <tutorialmanager.h>

#include <QApplication>
#include <QTreeWidget>

void setExceptionHandlers() {}

namespace
{
QString g_root;

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

QString modsDir()
{
  return g_root + "/mods";
}

QString mod(const QString& name)
{
  return modsDir() + "/" + name;
}

QString over(const QString& file = {})
{
  return file.isEmpty() ? g_root + "/overwrite" : g_root + "/overwrite/" + file;
}

// the structure MO2 has: the game's folder, the mods in this order and Overwrite on top
struct Rig
{
  std::unique_ptr<DirectoryEntry> root;
  std::unique_ptr<SyncOverwriteDialog> dialog;

  Rig()
  {
    g_binned.clear();
    g_binRefuses = false;
  }

  void load(const QStringList& mods, const QString& archiveMod = {})
  {
    DirectoryStats stats;
    root = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    root->addFromOrigin(L"data", W(g_root + "/game"), 0, stats);
    int priority = 1;
    for (const QString& name : mods) {
      root->addFromOrigin(name.toStdWString(), W(mod(name)), priority, stats);
      if (name == archiveMod) {
        root->addFromBSA(name.toStdWString(), W(mod(name)),
                         W(mod(name) + "/" + name + ".bsa"), priority, 0, stats);
      }
      ++priority;
    }
    root->addFromOrigin(L"overwrite", W(over()), 1000, stats);
    root->getFileRegister()->sortOrigins();
  }

  void open()
  {
    dialog = std::make_unique<SyncOverwriteDialog>(over(), root.get(), modsDir());
  }

  QTreeWidget* tree() { return dialog->findChild<QTreeWidget*>("syncTree"); }

  // the row of a path like "textures/sky.dds" below the Overwrite row
  QTreeWidgetItem* row(const QString& path)
  {
    QTreeWidgetItem* item = tree()->topLevelItem(0);
    for (const QString& part : path.split('/')) {
      QTreeWidgetItem* found = nullptr;
      for (int i = 0; item && i < item->childCount(); ++i) {
        if (item->child(i)->text(0).compare(part, Qt::CaseInsensitive) == 0) {
          found = item->child(i);
        }
      }
      item = found;
    }
    return item;
  }

  QComboBox* combo(const QString& path)
  {
    auto* item = row(path);
    return item ? qobject_cast<QComboBox*>(tree()->itemWidget(item, 1)) : nullptr;
  }

  QStringList choices(const QString& path)
  {
    QStringList result;
    if (auto* box = combo(path)) {
      for (int i = 0; i < box->count(); ++i) {
        result << box->itemText(i);
      }
    }
    return result;
  }

  QString chosen(const QString& path)
  {
    auto* box = combo(path);
    return box ? box->currentText() : QString("(no row)");
  }

  void choose(const QString& path, const QString& what)
  {
    auto* box = combo(path);
    CHECK(box != nullptr && box->findText(what) >= 0);
    if (box) {
      box->setCurrentIndex(box->findText(what));
    }
  }

  void apply() { dialog->apply(modsDir()); }
};

using N = QStringList;

void fresh()
{
  g_root = kit::scratch("syncoverwrite");
  QDir().mkpath(g_root + "/game");
  QDir().mkpath(over());
  QDir().mkpath(modsDir());
}

// what each file offers and starts with
void testChoices()
{
  fresh();
  kit::write(g_root + "/game/textures/game.dds", "game");
  kit::write(g_root + "/game/textures/both.dds", "game");
  kit::write(mod("A") + "/textures/both.dds", "A");
  kit::write(mod("B") + "/textures/both.dds", "B");
  kit::write(mod("A") + "/a.ini", "A");
  kit::write(over("textures/game.dds"), "new game");
  kit::write(over("textures/both.dds"), "new both");
  kit::write(over("textures/mine.dds"), "mine");
  kit::write(over("a.ini"), "new a");
  kit::write(over("meta.ini"), "[General]");
  kit::write(over("later/after.txt"), "after");

  Rig r;
  r.load({"A", "B"});
  // made after the structure was read: not in it
  kit::write(over("unknown/new.txt"), "new");
  kit::write(over("unlisted.txt"), "new");
  kit::logLines().clear();
  r.open();

  CHECK(r.tree()->topLevelItemCount() == 1);
  CHECK(r.tree()->topLevelItem(0)->text(0) == "Overwrite");
  CHECK(r.row("meta.ini") == nullptr);
  CHECK(r.row("unknown") == nullptr);
  CHECK(kit::logHas("no directory structure for unknown"));

  // the mods that have the file, the one that wins last and chosen; never Overwrite
  CHECK(r.choices("textures/both.dds") == N{"Don't sync", "A", "B"});
  CHECK(r.chosen("textures/both.dds") == "B");
  CHECK(r.choices("a.ini") == N{"Don't sync", "A"});
  CHECK(r.chosen("a.ini") == "A");
  // only the game has it, or no one: nothing to move to
  CHECK(r.choices("textures/game.dds") == N{"Don't sync"});
  CHECK(r.choices("textures/mine.dds") == N{"Don't sync"});
  CHECK(r.choices("later/after.txt") == N{"Don't sync"});
  CHECK(r.choices("unlisted.txt") == N{"Don't sync"});
  CHECK(r.chosen("unlisted.txt") == "Don't sync");
  // folders have no choice of their own
  CHECK(r.combo("textures") == nullptr);
}

void testMove()
{
  fresh();
  kit::write(mod("A") + "/textures/deep/one.dds", "old one");
  kit::write(mod("A") + "/textures/two.dds", "old two");
  kit::write(mod("B") + "/textures/two.dds", "B two");
  kit::write(mod("A") + "/keep.ini", "old keep");
  kit::write(over("textures/deep/one.dds"), "new one");
  kit::write(over("textures/two.dds"), "new two");
  kit::write(over("keep.ini"), "new keep");

  Rig r;
  r.load({"A", "B"});
  r.open();
  r.choose("textures/two.dds", "A");
  r.choose("keep.ini", "Don't sync");
  kit::DialogCloser boxes;
  r.apply();

  CHECK(boxes.texts.empty());
  CHECK(kit::read(mod("A") + "/textures/deep/one.dds") == "new one");
  CHECK(kit::read(mod("A") + "/textures/two.dds") == "new two");
  CHECK(kit::read(mod("B") + "/textures/two.dds") == "B two");
  // the old copies went to the Recycle Bin, after the new files were in place
  g_binned.sort();
  CHECK(g_binned == N{mod("A") + "/textures/deep/one.dds.mo2old=old one",
                      mod("A") + "/textures/two.dds.mo2old=old two"});
  // "Don't sync" leaves both as they were
  CHECK(kit::read(over("keep.ini")) == "new keep");
  CHECK(kit::read(mod("A") + "/keep.ini") == "old keep");
  // folders left empty go, Overwrite itself stays
  CHECK(!QFileInfo::exists(over("textures")));
  CHECK(QDir(over()).exists());

  // everything moved: Overwrite is still there, empty
  fresh();
  kit::write(mod("A") + "/only/one.txt", "old");
  kit::write(over("only/one.txt"), "new");
  Rig all;
  all.load({"A"});
  all.open();
  all.apply();
  CHECK(QDir(over()).exists());
  CHECK(QDir(over()).isEmpty());
  CHECK(kit::read(mod("A") + "/only/one.txt") == "new");
}

void testFailures()
{
  // a .mo2old left from an earlier sync is left alone: the old copy takes a free name
  fresh();
  kit::write(mod("A") + "/f.txt", "old");
  kit::write(over("f.txt"), "new");
  kit::write(mod("A") + "/f.txt.mo2old", "in the way");
  kit::write(mod("A") + "/f.txt.mo2old2", "also in the way");
  {
    Rig r;
    r.load({"A"});
    r.open();
    r.choose("f.txt", "A");
    kit::DialogCloser boxes;
    r.apply();
    CHECK(boxes.texts.empty());
    CHECK(kit::read(mod("A") + "/f.txt") == "new");
    CHECK(kit::read(mod("A") + "/f.txt.mo2old") == "in the way");
    CHECK(kit::read(mod("A") + "/f.txt.mo2old2") == "also in the way");
    CHECK(!QFileInfo::exists(over("f.txt")));
    CHECK(g_binned == N{mod("A") + "/f.txt.mo2old3=old"});
  }

  // the old copy can't be set aside (every name taken): both stay where they were
  fresh();
  kit::write(mod("A") + "/f.txt", "old");
  kit::write(over("f.txt"), "new");
  {
    Rig r;
    r.load({"A"});
    r.open();
    // folders on every name: rename() fails, nothing is overwritten
    QDir().mkpath(mod("A") + "/f.txt.mo2old");
    for (int n = 2; n < 1000; ++n) {
      QDir().mkpath(mod("A") + QString("/f.txt.mo2old%1").arg(n));
    }
    kit::DialogCloser boxes;
    r.apply();
    CHECK(boxes.texts.size() == 1);
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("failed to move"));
    CHECK(kit::read(mod("A") + "/f.txt") == "old");
    CHECK(kit::read(over("f.txt")) == "new");
    CHECK(g_binned.isEmpty());
  }

  // the new file can't be moved (gone meanwhile): the mod's copy is put back
  fresh();
  kit::write(mod("A") + "/f.txt", "old");
  kit::write(over("f.txt"), "new");
  {
    Rig r;
    r.load({"A"});
    r.open();
    QFile::remove(over("f.txt"));
    kit::DialogCloser boxes;
    r.apply();
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(mod("A") + "/f.txt") == "old");
    CHECK(!QFileInfo::exists(mod("A") + "/f.txt.mo2old"));
    CHECK(g_binned.isEmpty());
  }

  // the old copy can't be removed: the new file is in place and the user is told
  fresh();
  kit::write(mod("A") + "/f.txt", "old");
  kit::write(over("f.txt"), "new");
  {
    Rig r;
    r.load({"A"});
    r.open();
    g_binRefuses = true;
    kit::DialogCloser boxes;
    r.apply();
    CHECK(boxes.texts.size() == 1);
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("failed to remove"));
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("f.txt.mo2old"));
    CHECK(kit::read(mod("A") + "/f.txt") == "new");
    CHECK(kit::read(mod("A") + "/f.txt.mo2old") == "old");
  }
}
// a mod that has the file only inside its archive: no folder of its own to move into yet
void testArchiveOnly()
{
  fresh();
  kit::write(g_root + "/source.bin", QByteArray(300, 'q'));
  QDir().mkpath(mod("A"));
  BSA::Archive archive;
  archive.setType(TYPE_FALLOUT3);
  archive.getRoot()->addFolder("textures")->addFile(
      archive.createFile("x.dds", W(g_root + "/source.bin"), false));
  CHECK(archive.write(std::filesystem::path(W(mod("A") + "/A.bsa"))) ==
        BSA::ERROR_NONE);
  kit::write(over("textures/x.dds"), "new x");

  Rig r;
  r.load({"A"}, "A");
  r.open();
  CHECK(r.chosen("textures/x.dds") == "A");
  kit::DialogCloser boxes;
  r.apply();
  CHECK(boxes.texts.empty());
  CHECK(kit::read(mod("A") + "/textures/x.dds") == "new x");
  CHECK(!QFileInfo::exists(over("textures/x.dds")));
}

// origins with no folder in the mods folder (content the game manages, a second data folder
// of the game) can't receive files, so they aren't offered
void testNoModFolder()
{
  fresh();
  kit::write(g_root + "/elsewhere/textures/dlc.dds", "dlc");
  kit::write(g_root + "/elsewhere/textures/both.dds", "dlc");
  kit::write(g_root + "/second/textures/second.dds", "second");
  kit::write(mod("A") + "/textures/both.dds", "A");
  kit::write(over("textures/dlc.dds"), "new dlc");
  kit::write(over("textures/both.dds"), "new both");
  kit::write(over("textures/second.dds"), "new second");

  Rig r;
  DirectoryStats stats;
  r.load({"A"});
  r.root->addFromOrigin(L"game_data", W(g_root + "/second"), 0, stats);
  // above the mod, so that it would be the one chosen
  r.root->addFromOrigin(L"DLC: Pack", W(g_root + "/elsewhere"), 5, stats);
  r.root->getFileRegister()->sortOrigins();
  r.open();
  CHECK(r.choices("textures/dlc.dds") == N{"Don't sync"});
  CHECK(r.chosen("textures/dlc.dds") == "Don't sync");
  CHECK(r.choices("textures/second.dds") == N{"Don't sync"});
  // the mod below it is the one chosen
  CHECK(r.choices("textures/both.dds") == N{"Don't sync", "A"});
  CHECK(r.chosen("textures/both.dds") == "A");
  kit::DialogCloser boxes;
  r.apply();
  CHECK(boxes.texts.empty());
  CHECK(kit::read(mod("A") + "/textures/both.dds") == "new both");
  CHECK(kit::read(over("textures/dlc.dds")) == "new dlc");
  CHECK(kit::read(over("textures/second.dds")) == "new second");
  CHECK(kit::read(g_root + "/elsewhere/textures/both.dds") == "dlc");
}

// a mod whose folder is gone by the time the window applies: the move fails and the folder
// isn't made again
void testModGone()
{
  fresh();
  kit::write(mod("A") + "/textures/f.dds", "A");
  kit::write(over("textures/f.dds"), "new f");

  Rig r;
  r.load({"A"});
  r.open();
  CHECK(r.chosen("textures/f.dds") == "A");
  CHECK(QDir(mod("A")).removeRecursively());
  kit::DialogCloser boxes;
  r.apply();
  CHECK(boxes.texts.size() == 1);
  CHECK(!boxes.texts.empty() && boxes.texts[0].contains("failed to move"));
  CHECK(!QFileInfo::exists(mod("A")));
  CHECK(kit::read(over("textures/f.dds")) == "new f");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("syncoverwrite_test");
  // the dialog is a tutorable one
  MOBase::TutorialManager::init(QString(), nullptr);

  testChoices();
  testMove();
  testFailures();
  testArchiveOnly();
  testNoModFolder();
  testModGone();

  return kit::finish("syncoverwrite_test");
}
