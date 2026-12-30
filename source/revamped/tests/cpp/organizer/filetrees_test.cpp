// MO2 Revamped: tests for the three IFileTree views of the organizer (not shipped):
// qdirfiletree.cpp (a folder on disk), virtualfiletree.cpp (the virtual directory
// structure) and archivefiletree.cpp (an archive's entries and where they are extracted
// to). The first two refuse every change; an archive's entries are made up here.
// Build and run: coverage.ps1 -Only organizer -OnlyTests filetrees_test
#include "archivebudget.h"
#include "archivefiletree.h"
#include "qdirfiletree.h"
#include "shared/directoryentry.h"
#include "testkit.h"
#include "testlog.h"
#include "virtualfiletree.h"

#include <QApplication>

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

namespace
{

struct Data : FileData
{
  std::wstring path;
  bool directory;
  std::vector<std::wstring> outputs;
  Data(std::wstring p, bool d = false) : path(std::move(p)), directory(d) {}
  std::wstring getArchiveFilePath() const override { return path; }
  uint64_t getSize() const override { return 1; }
  void addOutputFilePath(std::wstring const& p) override { outputs.push_back(p); }
  const std::vector<std::wstring>& getOutputFilePaths() const override { return outputs; }
  void clearOutputFilePaths() override { outputs.clear(); }
  uint64_t getCRC() const override { return 0; }
  bool isDirectory() const override { return directory; }
};

struct Entries : Archive
{
  std::vector<std::unique_ptr<Data>> data;
  std::vector<FileData*> list;
  Data* add(const wchar_t* path, bool directory = false)
  {
    data.push_back(std::make_unique<Data>(path, directory));
    list.push_back(data.back().get());
    return data.back().get();
  }
  bool isValid() const override { return true; }
  Error getLastError() const override { return Error::ERROR_NONE; }
  void setLogCallback(LogCallback) override {}
  bool open(std::wstring const&, PasswordCallback) override { return true; }
  void close() override {}
  const std::vector<FileData*>& getFileList() const override { return list; }
  bool extract(std::wstring const&, ProgressCallback, FileChangeCallback,
               ErrorCallback) override
  {
    return true;
  }
  void cancel() override {}
};

QStringList names(const IFileTree& tree)
{
  QStringList result;
  for (const auto& entry : tree) {
    result << entry->name() + (entry->isDir() ? "/" : "");
  }
  return result;
}

// an entry of a tree that lets go of it, to put into another one
std::shared_ptr<FileTreeEntry> loose(const char* name)
{
  static std::vector<std::unique_ptr<Entries>> archives;
  static std::vector<std::shared_ptr<IFileTree>> trees;
  archives.push_back(std::make_unique<Entries>());
  trees.push_back(ArchiveFileTree::makeTree(*archives.back()));
  return trees.back()->addFile(name);
}

// every way of changing a tree that only shows something: nothing happens
void refusesChanges(std::shared_ptr<const IFileTree> shown)
{
  auto tree            = std::const_pointer_cast<IFileTree>(shown);
  const QStringList was = names(*tree);
  auto folder           = tree->findDirectory("sub");
  CHECK(folder != nullptr);
  if (!folder) {
    return;
  }
  auto inner = folder->find("inner.txt");
  CHECK(inner != nullptr);
  CHECK(tree->addFile("new.txt") == nullptr);
  CHECK(tree->addDirectory("new") == nullptr);
  CHECK(tree->insert(inner) == tree->end());
  auto file = tree->find("file.txt");
  CHECK(file != nullptr);
  CHECK(tree->erase(file) == tree->end());
  // a file of the same name already there: replacing it is refused too
  auto same = folder->find("file.txt");
  CHECK(same != nullptr);
  CHECK(tree->insert(same, IFileTree::InsertPolicy::REPLACE) == tree->end());
  // and entries another tree gives up: a new name, and one to replace
  CHECK(tree->insert(loose("other.txt")) == tree->end());
  CHECK(tree->insert(loose("file.txt"), IFileTree::InsertPolicy::REPLACE) ==
        tree->end());
  CHECK(names(*tree) == was);
}

// a copy of the tree holds what it shows
QStringList copiedNames(std::shared_ptr<const IFileTree> tree)
{
  Entries archive;
  auto target = ArchiveFileTree::makeTree(archive);
  auto copy   = target->copy(tree, "copy");
  CHECK(copy != nullptr && copy->isDir());
  return copy && copy->isDir() ? names(*copy->astree()) : QStringList();
}

void folderTrees(const QString& dir)
{
  kit::write(dir + "/disk/file.txt");
  kit::write(dir + "/disk/meta.ini");
  kit::write(dir + "/disk/sub/inner.txt");
  kit::write(dir + "/disk/sub/file.txt");
  kit::write(dir + "/disk/sub/meta.ini");

  // the root's meta.ini is the mod's own and not shown; others are
  auto root = QDirFileTree::makeTree(QDir(dir + "/disk"));
  CHECK(names(*root) == QStringList({"sub/", "file.txt"}));
  CHECK(names(*root->findDirectory("sub")) ==
        QStringList({"file.txt", "inner.txt", "meta.ini"}));
  refusesChanges(root);
  CHECK(copiedNames(root) == QStringList({"sub/", "file.txt"}));
  CHECK(copiedNames(root->findDirectory("sub")) ==
        QStringList({"file.txt", "inner.txt", "meta.ini"}));

  auto all = QDirFileTree::makeTree(QDir(dir + "/disk"), false);
  CHECK(names(*all) == QStringList({"sub/", "file.txt", "meta.ini"}));
}

void virtualTrees(const QString& dir)
{
  DirectoryEntry root(L"data", nullptr, 0);
  DirectoryStats stats;
  root.addFromOrigin(L"Mod",
                     QDir::toNativeSeparators(dir + "/disk").toStdWString(), 1, stats);
  auto valid = std::make_shared<std::atomic<bool>>(true);
  auto tree  = VirtualFileTree::makeTree(&root, valid);
  CHECK(names(*tree) == QStringList({"sub/", "file.txt", "meta.ini"}));
  refusesChanges(tree);
  CHECK(copiedNames(tree->findDirectory("sub")) ==
        QStringList({"file.txt", "inner.txt", "meta.ini"}));

  // the structure went away: what wasn't read yet is empty
  auto late = VirtualFileTree::makeTree(&root, valid);
  *valid    = false;
  CHECK(names(*late).isEmpty());
}

void archiveTrees()
{
  // Check real tree admission at the depth limit. Reduce the remaining
  // counters to exercise the other limits with only a few small strings.
  Revamped::ArchiveBudget budget;
  budget.remaining = 2;
  budget.space = 5;
  CHECK(budget.admit(QString::fromUtf8("\xc3\xa9")));
  CHECK(budget.space == 3 && budget.remaining == 1);
  CHECK(!budget.admit("abcd"));
  CHECK(budget.admit("abc"));
  CHECK(budget.space == 0 && budget.remaining == 0);
  budget.space = 5;
  CHECK(!budget.admit("a"));
  Revamped::ArchiveBudget namesBudget;
  CHECK(namesBudget.admit(QString(4096, QLatin1Char('a'))));
  CHECK(!namesBudget.admit(QString(4097, QLatin1Char('a'))));
  std::wstring depthPath = L"file";
  for (int i = 1; i < 64; ++i)
    depthPath = L"x/" + depthPath;
  Entries atLimit, over;
  atLimit.add(depthPath.c_str());
  over.add((L"x/" + depthPath).c_str());
  CHECK(ArchiveFileTree::makeTree(atLimit) != nullptr);
  CHECK(ArchiveFileTree::makeTree(over) == nullptr);

  // The installer rejects the entire selection on an invalid path. Test each
  // rejection independently so the valid tree below can still be exercised.
  for (const wchar_t* name : {L".", L"..", L"/", L"./a.txt", L"x/../../outside.txt",
                              L"C:\\folder\\file.txt", L"bad<name>. \\what?.txt",
                              L"... \\b.txt"}) {
    Entries invalid;
    invalid.add(name);
    CHECK(ArchiveFileTree::makeTree(invalid) == nullptr);
  }

  Entries archive;
  Data* leading = archive.add(L"a.txt");
  Data* folder  = archive.add(L"dir", true);
  Data* inside  = archive.add(L"dir\\sub\\f.txt");
  auto tree     = ArchiveFileTree::makeTree(archive);
  CHECK(tree != nullptr);
  if (!tree) return;
  CHECK(tree->exists("a.txt"));
  CHECK(tree->exists("dir/sub/f.txt"));

  tree->mapToArchive(archive);
  CHECK(leading->outputs == std::vector<std::wstring>{L"a.txt"});
  CHECK(folder->outputs == std::vector<std::wstring>{L"dir"});
  CHECK(inside->outputs == std::vector<std::wstring>{L"dir\\sub\\f.txt"});

  // Repeated wizard selections must not open the same output twice.
  const auto nested = tree->find("dir/sub/f.txt");
  inside->outputs.clear();
  ArchiveFileTree::mapToArchive(archive, {nested, nested});
  CHECK(inside->outputs == std::vector<std::wstring>{L"dir\\sub\\f.txt"});
  folder->outputs.clear();
  inside->outputs.clear();
  ArchiveFileTree::mapToArchive(archive, {nested, tree->find("dir")});
  CHECK(folder->outputs.size() == 1);
  CHECK(inside->outputs == std::vector<std::wstring>{L"dir\\sub\\f.txt"});

  Entries one;
  Data* moved = one.add(L"moved.txt");
  auto single  = ArchiveFileTree::makeTree(one);
  auto entry  = single->find("moved.txt");
  CHECK(entry != nullptr);
  ArchiveFileTree::mapToArchive(one, {entry});
  CHECK(moved->outputs == std::vector<std::wstring>{L"moved.txt"});

  // a copy of a file and of a folder keeps their places in the archive
  auto copyOfFile = single->copy(entry, "copied.txt");
  CHECK(copyOfFile != nullptr);
  moved->outputs.clear();
  ArchiveFileTree::mapToArchive(one, {entry, copyOfFile, entry});
  CHECK(moved->outputs.size() == 2);
  auto copyOfFolder = tree->copy(tree->find("dir"), "dir2");
  CHECK(copyOfFolder != nullptr);
  moved->outputs.clear();
  single->mapToArchive(one);
  CHECK(moved->outputs.size() == 2);
  folder->outputs.clear();
  inside->outputs.clear();
  ArchiveFileTree::mapToArchive(archive, {tree->find("dir2")});
  CHECK(folder->outputs == std::vector<std::wstring>{L"dir2"});
  CHECK(inside->outputs == std::vector<std::wstring>{L"dir2\\sub\\f.txt"});

  // A renamed entry with a drive prefix stops the wizard before extraction.
  moved->outputs.clear();
  auto drived = single->copy(entry, "D:");
  CHECK(drived != nullptr);
  bool rejected = false;
  try {
    ArchiveFileTree::mapToArchive(one, {drived});
  } catch (const std::runtime_error&) {
    rejected = true;
  }
  CHECK(rejected && moved->outputs.empty());
  if (drived) {
    drived->detach();
  }

  // an entry the installer made itself has no place in the archive
  auto made = single->addFile("made.txt");
  CHECK(made != nullptr);
  auto newFolder = single->addDirectory("newfolder");
  CHECK(newFolder != nullptr);
  moved->outputs.clear();
  single->mapToArchive(one);
  CHECK(moved->outputs.size() == 2);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("filetrees");
  const QString dir = kit::scratch("filetrees");

  folderTrees(dir);
  virtualTrees(dir);
  archiveTrees();

  QDir(dir).removeRecursively();
  return kit::finish("filetrees_test");
}
