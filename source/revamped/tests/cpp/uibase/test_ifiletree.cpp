// MO2 Revamped: tests for uibase's IFileTree / FileTreeEntry (ifiletree.cpp/.h, not shipped).
// A small in-memory tree (MemTree) implements the three pure virtuals; its hooks can veto
// replace/insert/remove and file/directory creation by name, so every refusal path of the
// mutating operations runs. Case-insensitive names, "." and "..", merge/replace/fail policies,
// overwrites maps, lazy population (sorted and unsorted listings), the iterator types.
// Build and run: powershell -File run.ps1 -Only ifiletree   (from this folder)
#include "test_common.h"

#include <ifiletree.h>

#include <algorithm>
#include <stdexcept>

using namespace MOBase;

namespace
{

struct Policy
{
  QStringList noReplace, noInsert, noRemove, noFile, noDir;
  int populates = 0;
  bool sorted   = false;  // what doPopulate returns: "already sorted"
};

class MemTree : public IFileTree
{
public:
  MemTree(std::shared_ptr<const IFileTree> parent, QString name,
          std::shared_ptr<Policy> policy)
      : FileTreeEntry(parent, name), IFileTree(), policy(std::move(policy))
  {}

  static std::shared_ptr<MemTree> root(std::shared_ptr<Policy> p = std::make_shared<Policy>())
  {
    return std::make_shared<MemTree>(nullptr, "", p);
  }

  static std::shared_ptr<FileTreeEntry> orphanFile(const QString& name)
  {
    return createFileEntry(nullptr, name);
  }

  std::shared_ptr<Policy> policy;
  QStringList initial;  // listing made on first access, "x/" is a directory

protected:
  bool beforeReplace(IFileTree const*, FileTreeEntry const* dst, FileTreeEntry const*) override
  {
    return !policy->noReplace.contains(dst->name());
  }
  bool beforeInsert(IFileTree const*, FileTreeEntry const* e) override
  {
    return !policy->noInsert.contains(e->name());
  }
  bool beforeRemove(IFileTree const*, FileTreeEntry const* e) override
  {
    return !policy->noRemove.contains(e->name());
  }

  std::shared_ptr<FileTreeEntry> makeFile(std::shared_ptr<const IFileTree> parent,
                                          QString name) const override
  {
    if (policy->noFile.contains(name)) {
      return nullptr;
    }
    return IFileTree::makeFile(parent, name);
  }

  std::shared_ptr<IFileTree> makeDirectory(std::shared_ptr<const IFileTree> parent,
                                           QString name) const override
  {
    if (policy->noDir.contains(name)) {
      return nullptr;
    }
    return std::make_shared<MemTree>(parent, name, policy);
  }

  bool doPopulate(std::shared_ptr<const IFileTree> parent,
                  std::vector<std::shared_ptr<FileTreeEntry>>& entries) const override
  {
    ++policy->populates;
    for (const QString& n : initial) {
      if (n.endsWith("/")) {
        entries.push_back(makeDirectory(parent, n.chopped(1)));
      } else {
        entries.push_back(createFileEntry(parent, n));
      }
    }
    return policy->sorted;
  }

  std::shared_ptr<IFileTree> doClone() const override
  {
    auto c     = std::make_shared<MemTree>(nullptr, name(), policy);
    c->initial = initial;
    return c;
  }
};

// a tree that overrides nothing but the pure virtuals: the hooks' defaults say yes to everything
class PlainTree : public IFileTree
{
public:
  PlainTree(std::shared_ptr<const IFileTree> parent, QString name)
      : FileTreeEntry(parent, name), IFileTree()
  {}

protected:
  std::shared_ptr<IFileTree> makeDirectory(std::shared_ptr<const IFileTree> parent,
                                           QString name) const override
  {
    return std::make_shared<PlainTree>(parent, name);
  }
  bool doPopulate(std::shared_ptr<const IFileTree>,
                  std::vector<std::shared_ptr<FileTreeEntry>>&) const override
  {
    return true;
  }
  std::shared_ptr<IFileTree> doClone() const override
  {
    return std::make_shared<PlainTree>(nullptr, name());
  }
};

// "a/,b/,c.txt": directories first, then files, each in tree order
QString list(const IFileTree& t)
{
  QStringList names;
  for (auto it = t.begin(); it != t.end(); ++it) {
    names << ((*it)->isDir() ? (*it)->name() + "/" : (*it)->name());
  }
  return names.join(",");
}

QString list(const std::shared_ptr<IFileTree>& t)
{
  return t ? list(*t) : QString("<null>");
}

std::shared_ptr<MemTree> sample()
{
  auto r = MemTree::root();
  r->addFile("readme.txt");
  r->addFile("Data/meshes/a.nif");
  r->addFile("Data/meshes/B.nif");
  r->addFile("Data/textures/t.dds");
  r->addFile("Data/plugin.esp");
  r->addDirectory("empty");
  return r;
}

void entries()
{
  auto r = sample();
  CHECK_STR(list(*r), "Data/,empty/,readme.txt");

  auto file = r->find("Data/plugin.esp");
  CHECK(file && file->isFile() && !file->isDir());
  CHECK(file->astree() == nullptr);
  CHECK(file->fileType() == FileTreeEntry::FILE);
  CHECK_STR(file->name(), "plugin.esp");
  CHECK(file->compare("PLUGIN.ESP") == 0);
  CHECK(file->compare("zzz") < 0);
  CHECK(file->compare("aaa") > 0);

  auto dir = r->find("Data");
  CHECK(dir && dir->isDir() && !dir->isFile());
  CHECK(dir->astree() != nullptr);
  CHECK(dir->fileType() == FileTreeEntry::DIRECTORY);
  const FileTreeEntry& cdir = *dir;
  CHECK(cdir.astree() != nullptr);
  const FileTreeEntry& cfile = *file;
  CHECK(cfile.astree() == nullptr);

  // suffix
  CHECK_STR(file->suffix(), "esp");
  CHECK_STR(r->find("readme.txt")->suffix(), "txt");
  CHECK_STR(dir->suffix(), "");
  auto none = r->addFile("LICENSE");
  CHECK_STR(none->suffix(), "");
  CHECK_STR(r->addFile("a.tar.gz")->suffix(), "gz");
  CHECK_STR(r->addFile(".gitignore")->suffix(), "gitignore");
  CHECK_STR(r->addFile("end.")->suffix(), "");
  // a directory with a dot is still a directory
  CHECK_STR(r->addDirectory("v1.2")->suffix(), "");

  // hasSuffix: case-insensitive, a single suffix or any of a list
  CHECK(file->hasSuffix("esp"));
  CHECK(file->hasSuffix("ESP"));
  CHECK(!file->hasSuffix("esm"));
  CHECK(file->hasSuffix(QStringList{"esm", "ESP"}));
  CHECK(!file->hasSuffix(QStringList{"esm", "esl"}));
  CHECK(!file->hasSuffix(QStringList{}));
  CHECK(!dir->hasSuffix("esp"));
  CHECK(none->hasSuffix(QString("")));

  // the const view of the parent
  CHECK(cfile.parent() == dir->astree());
  CHECK(file->parent() == dir->astree());
  CHECK(r->parent() == nullptr);
}

void paths()
{
  auto r = sample();
  auto nif = r->find("data/MESHES/a.nif");
  CHECK(nif != nullptr);
  CHECK_STR(nif->path(), "Data\\meshes\\a.nif");
  CHECK_STR(nif->path("/"), "Data/meshes/a.nif");
  CHECK_STR(r->pathTo(nif), "Data\\meshes\\a.nif");
  // pathTo took a separator and dropped it
  CHECK_STR(r->pathTo(nif, "/"), "Data/meshes/a.nif");

  auto data = r->findDirectory("Data");
  CHECK_STR(nif->pathFrom(data), "meshes\\a.nif");
  CHECK_STR(nif->pathFrom(data, "/"), "meshes/a.nif");
  CHECK_STR(nif->pathFrom(r), "Data\\meshes\\a.nif");
  CHECK_STR(r->find("readme.txt")->pathFrom(r), "readme.txt");

  // a tree that doesn't contain the entry
  auto other = MemTree::root();
  CHECK_STR(nif->pathFrom(other), "");
  CHECK(nif->pathFrom(other).isNull());
  // a root with a name never adds it to the path
  auto named = std::make_shared<MemTree>(nullptr, "Named", std::make_shared<Policy>());
  auto f     = named->addFile("x/y.txt");
  CHECK_STR(f->path(), "x\\y.txt");
  CHECK_STR(named->pathTo(f), "x\\y.txt");
  CHECK_STR(named->name(), "Named");
}

void finding()
{
  auto r = sample();
  const IFileTree& c = *r;

  CHECK(r->exists("Data"));
  CHECK(r->exists("DATA/Meshes/A.NIF"));
  CHECK(r->exists("Data\\meshes\\a.nif"));
  CHECK(r->exists("/Data//meshes/a.nif"));
  CHECK(!r->exists("Data/meshes/zzz.nif"));
  CHECK(!r->exists("Data/nodir/a.nif"));
  // through a file
  CHECK(!r->exists("readme.txt/x"));
  // types
  CHECK(r->exists("Data", FileTreeEntry::DIRECTORY));
  CHECK(!r->exists("Data", FileTreeEntry::FILE));
  CHECK(r->exists("readme.txt", FileTreeEntry::FILE));
  CHECK(!r->exists("readme.txt", FileTreeEntry::DIRECTORY));
  CHECK(r->exists("Data", FileTreeEntry::FILE_OR_DIRECTORY));
  // empty and wildcard paths
  CHECK(!r->exists(""));
  CHECK(!r->exists("/"));
  CHECK(!r->exists("*"));
  CHECK(!r->exists("Data/*"));
  CHECK(!r->exists("*.txt"));

  // . and ..
  CHECK(r->find("./readme.txt") != nullptr);
  CHECK(r->find("Data/./plugin.esp") != nullptr);
  CHECK(r->find("Data/../readme.txt") != nullptr);
  CHECK(r->find("Data/meshes/../textures/t.dds") != nullptr);
  CHECK(r->find("../readme.txt") == nullptr);  // the root has no parent
  CHECK(r->find("Data/../../readme.txt") == nullptr);
  auto data = r->findDirectory("Data");
  CHECK(data->find("../readme.txt") != nullptr);
  CHECK(data->find("../Data/plugin.esp") != nullptr);

  // const overloads
  CHECK(c.find("Data/plugin.esp") != nullptr);
  CHECK(c.find("Data/plugin.esp", FileTreeEntry::FILE) != nullptr);
  CHECK(c.find("Data/plugin.esp", FileTreeEntry::DIRECTORY) == nullptr);
  CHECK(c.findDirectory("Data") != nullptr);
  CHECK(c.findDirectory("readme.txt") == nullptr);
  CHECK(c.findDirectory("nothing") == nullptr);
  CHECK(c.exists("Data"));

  CHECK(r->findDirectory("Data/meshes") != nullptr);
  CHECK(r->findDirectory("Data/plugin.esp") == nullptr);
  CHECK(r->findDirectory("nope") == nullptr);
  CHECK_STR(r->findDirectory("data/MESHES")->name(), "meshes");
}

void walking()
{
  auto r = sample();
  QStringList seen;
  r->walk([&](QString const& path, std::shared_ptr<const FileTreeEntry> e) {
    seen << path + "|" + e->name();
    return IFileTree::WalkReturn::CONTINUE;
  });
  CHECK_STR(seen.join(";"),
            "|Data;Data\\|meshes;Data\\meshes\\|a.nif;Data\\meshes\\|B.nif;Data\\|textures;"
            "Data\\textures\\|t.dds;Data\\|plugin.esp;|empty;|readme.txt");

  seen.clear();
  r->walk(
      [&](QString const& path, std::shared_ptr<const FileTreeEntry> e) {
        seen << path + e->name();
        return IFileTree::WalkReturn::CONTINUE;
      },
      "/");
  CHECK(seen.contains("Data/meshes/a.nif"));
  CHECK(!seen.contains("Data\\meshes\\a.nif"));

  // SKIP doesn't go into a directory
  seen.clear();
  r->walk([&](QString const&, std::shared_ptr<const FileTreeEntry> e) {
    seen << e->name();
    return e->name() == "meshes" ? IFileTree::WalkReturn::SKIP
                                 : IFileTree::WalkReturn::CONTINUE;
  });
  CHECK(seen.contains("meshes"));
  CHECK(!seen.contains("a.nif"));
  CHECK(seen.contains("t.dds"));

  // STOP ends it
  seen.clear();
  r->walk([&](QString const&, std::shared_ptr<const FileTreeEntry> e) {
    seen << e->name();
    return e->name() == "a.nif" ? IFileTree::WalkReturn::STOP
                                : IFileTree::WalkReturn::CONTINUE;
  });
  CHECK_STR(seen.join(","), "Data,meshes,a.nif");

  // an empty tree never calls back
  int calls = 0;
  MemTree::root()->walk([&](QString const&, std::shared_ptr<const FileTreeEntry>) {
    ++calls;
    return IFileTree::WalkReturn::CONTINUE;
  });
  CHECK(calls == 0);
}

void iterators()
{
  auto r             = sample();
  const IFileTree& c = *r;

  CHECK(r->size() == 3);
  CHECK(!r->empty());
  CHECK(MemTree::root()->empty());

  // forward, const forward, reverse, const reverse give the same entries
  QStringList f, cf, rf, crf;
  for (auto it = r->begin(); it != r->end(); ++it) {
    f << (*it)->name();
  }
  for (auto it = c.begin(); it != c.end(); ++it) {
    cf << (*it)->name() + (it->isDir() ? "/" : "");
  }
  for (auto it = r->rbegin(); it != r->rend(); ++it) {
    rf << (*it)->name();
  }
  for (auto it = c.rbegin(); it != c.rend(); ++it) {
    crf << (*it)->name();
  }
  CHECK_STR(f.join(","), "Data,empty,readme.txt");
  CHECK_STR(cf.join(","), "Data/,empty/,readme.txt");
  CHECK_STR(rf.join(","), "readme.txt,empty,Data");
  CHECK_STR(crf.join(","), "readme.txt,empty,Data");

  // the c* functions
  CHECK(c.cbegin() == c.begin());
  CHECK(c.cend() == c.end());
  CHECK(c.crbegin() == c.rbegin());
  CHECK(c.crend() == c.rend());
  CHECK(c.cbegin() != c.cend());
  CHECK(c.crbegin() != c.crend());

  // post-increment returns the position it had
  auto it  = c.begin();
  auto old = it++;
  CHECK_STR((*old)->name(), "Data");
  CHECK_STR((*it)->name(), "empty");
  auto rit  = c.rbegin();
  auto rold = rit++;
  CHECK_STR((*rold)->name(), "readme.txt");
  CHECK_STR((*rit)->name(), "empty");

  // a default constructed one, copies and assignments
  IFileTree::const_iterator d1, d2;
  d1 = c.begin();
  d2 = d1;
  CHECK(d1 == d2);
  IFileTree::const_iterator moved(std::move(d2));
  CHECK(moved == d1);
  IFileTree::const_iterator assigned;
  assigned = std::move(moved);
  CHECK(assigned == d1);

  // at(), with and without const
  CHECK_STR(r->at(0)->name(), "Data");
  CHECK_STR(c.at(2)->name(), "readme.txt");
  bool threw = false;
  try {
    r->at(3);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  CHECK(threw);
  threw = false;
  try {
    c.at(99);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  CHECK(threw);
  threw = false;
  try {
    MemTree::root()->at(0);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  CHECK(threw);
}

void addingFiles()
{
  auto r = MemTree::root();
  auto a = r->addFile("b.txt");
  CHECK(a && a->isFile() && a->parent() == r);
  CHECK(r->addFile("A.txt") != nullptr);
  CHECK(r->addFile("c.txt") != nullptr);
  CHECK_STR(list(*r), "A.txt,b.txt,c.txt");

  // the same name, whatever the case, is refused unless replacing
  CHECK(r->addFile("B.TXT") == nullptr);
  CHECK(r->addFile("b.txt", false) == nullptr);
  CHECK_STR(list(*r), "A.txt,b.txt,c.txt");
  auto b2 = r->addFile("B.TXT", true);
  CHECK(b2 != nullptr);
  CHECK(b2 != a);
  CHECK_STR(b2->name(), "B.TXT");
  CHECK(a->parent() == nullptr);  // the old one is detached
  CHECK_STR(list(*r), "A.txt,B.TXT,c.txt");

  // folders are created on the way, both separators, repeated ones skipped
  auto deep = r->addFile("x\\y//z/file.bin");
  CHECK(deep != nullptr);
  CHECK_STR(deep->path("/"), "x/y/z/file.bin");
  CHECK_STR(list(*r), "x/,A.txt,B.TXT,c.txt");
  // an existing folder is reused, in any case
  auto deep2 = r->addFile("X/Y/other.bin");
  CHECK(deep2 != nullptr && deep2->parent() == deep->parent()->parent());
  CHECK(r->findDirectory("x/y")->size() == 2);  // z/ and other.bin

  // a file where a folder would be needed
  CHECK(r->addFile("A.txt/inner.txt") == nullptr);
  CHECK(r->addFile("x/y/z/file.bin/inner.txt") == nullptr);

  // replacing a folder with a file
  auto asFile = r->addFile("x/y/z", true);
  CHECK(asFile != nullptr && asFile->isFile());
  CHECK(r->findDirectory("x/y/z") == nullptr);
  CHECK(r->find("x/y/z/file.bin") == nullptr);

  // "." and ".." inside the path
  CHECK(r->addFile("x/./y/dot.txt") != nullptr);
  CHECK(r->exists("x/y/dot.txt"));
  auto up = r->addFile("x/y/../up.txt");
  CHECK(up != nullptr);
  CHECK_STR(up->path("/"), "x/up.txt");
  CHECK(r->exists("x/up.txt"));
  CHECK(!r->exists("up.txt"));

  // nothing to add
  CHECK(r->addFile("") == nullptr);
  CHECK(r->addFile("/") == nullptr);
  CHECK(r->addFile("\\") == nullptr);
  // a file can't be called "." or ".."
  CHECK(r->addFile(".") == nullptr);
  CHECK(r->addFile("x/..") == nullptr);
  CHECK(r->addFile("..") == nullptr);
  CHECK(r->addFile("x/y/.") == nullptr);

  // a tree that refuses a file or a directory
  auto p = std::make_shared<Policy>();
  p->noFile << "bad.txt";
  p->noDir << "baddir";
  auto g = MemTree::root(p);
  CHECK(g->addFile("bad.txt") == nullptr);
  CHECK(g->addFile("sub/bad.txt") == nullptr);
  CHECK(g->addFile("baddir/ok.txt") == nullptr);
  CHECK(g->addFile("ok/baddir/ok.txt") == nullptr);
  CHECK(g->addDirectory("baddir") == nullptr);
  CHECK(g->exists("ok"));  // made before the refusal
  CHECK(g->addFile("good.txt") != nullptr);
  // a refused file doesn't remove the file it would replace
  CHECK(g->addFile("good.txt", true) != nullptr);
  p->noFile << "good.txt";
  auto before = g->find("good.txt");
  CHECK(g->addFile("good.txt", true) == nullptr);
  CHECK(g->find("good.txt") == before);

  // a replaced file that can't be removed stops the replacement
  auto q = std::make_shared<Policy>();
  auto h = MemTree::root(q);
  auto kept = h->addFile("keep.txt");
  q->noRemove << "keep.txt";
  CHECK(h->addFile("keep.txt", true) == nullptr);
  CHECK(h->size() == 1 && h->find("keep.txt") == kept);
}

void addingDirectories()
{
  auto r = MemTree::root();
  auto d = r->addDirectory("a/b/c");
  CHECK(d != nullptr && d->isDir());
  CHECK_STR(d->path("/"), "a/b/c");
  CHECK(r->addDirectory("A/B/C") == d);  // already there
  CHECK(r->addDirectory("a/b") == r->findDirectory("a/b"));
  CHECK(r->addDirectory("") == r);
  CHECK(r->addDirectory("/") == r);
  CHECK(r->addDirectory(".") == r);
  CHECK(d->empty());

  r->addFile("file");
  CHECK(r->addDirectory("file") == nullptr);
  CHECK(r->addDirectory("file/sub") == nullptr);

  // "..": back up from where it is created
  auto e = r->addDirectory("a/../z");
  CHECK(e != nullptr);
  CHECK_STR(e->path("/"), "z");
  CHECK(r->exists("z", FileTreeEntry::DIRECTORY));
  auto in = r->findDirectory("a");
  auto f  = in->addDirectory("../q");
  CHECK(f != nullptr);
  CHECK_STR(f->path("/"), "q");
  // above the root: nothing
  CHECK(r->addDirectory("..") == nullptr);
  CHECK(r->addDirectory("a/../..") == nullptr);
  CHECK_STR(list(*r), "a/,q/,z/,file");
}

void inserting()
{
  using P = IFileTree::InsertPolicy;
  auto r = MemTree::root();
  auto e = MemTree::orphanFile("n.txt");
  CHECK(e->parent() == nullptr);

  auto it = r->insert(e);
  CHECK(it != r->end() && *it == e);
  CHECK(e->parent() == r);
  // inserting what's already there gives it back
  CHECK(r->insert(e) == it);
  CHECK(r->insert(e, P::REPLACE) == it);
  CHECK(r->insert(e, P::MERGE) == it);

  // a different file of the same name
  auto e2 = MemTree::orphanFile("N.TXT");
  CHECK(r->insert(e2) == r->end());
  CHECK(e2->parent() == nullptr);
  CHECK(e->parent() == r);
  // replace: the old one is detached, the new one takes its place
  auto it2 = r->insert(e2, P::REPLACE);
  CHECK(it2 != r->end() && *it2 == e2);
  CHECK(e->parent() == nullptr);
  CHECK(e2->parent() == r);
  CHECK(r->size() == 1);
  // two files under MERGE are replaced too
  auto e3 = MemTree::orphanFile("n.txt");
  auto it3 = r->insert(e3, P::MERGE);
  CHECK(it3 != r->end() && *it3 == e3);
  CHECK(e2->parent() == nullptr);

  // entries are kept in order: directories first, names without case
  auto tree = MemTree::root();
  tree->insert(MemTree::orphanFile("m.txt"));
  tree->insert(MemTree::orphanFile("A.txt"));
  tree->insert(MemTree::orphanFile("z.txt"));
  tree->insert(tree->createOrphanTree("Dir2"));
  tree->insert(tree->createOrphanTree("dir1"));
  CHECK_STR(list(*tree), "dir1/,Dir2/,A.txt,m.txt,z.txt");

  // a file against a folder
  auto fx = MemTree::root();
  fx->addDirectory("thing");
  fx->addFile("stuff");
  auto file = MemTree::orphanFile("thing");
  CHECK(fx->insert(file) == fx->end());
  CHECK(fx->insert(file, P::MERGE) == fx->end());
  CHECK(file->parent() == nullptr);
  auto replaced = fx->insert(file, P::REPLACE);
  CHECK(replaced != fx->end() && (*replaced)->isFile());
  CHECK_STR(list(*fx), "stuff,thing");
  auto folder = fx->createOrphanTree("stuff");
  CHECK(fx->insert(folder, P::MERGE) == fx->end());
  CHECK(fx->insert(folder) == fx->end());
  CHECK(fx->insert(folder, P::REPLACE) != fx->end());
  CHECK_STR(list(*fx), "stuff/,thing");

  // merging two folders
  auto m = MemTree::root();
  m->addFile("d/a.txt");
  m->addFile("d/sub/x.txt");
  auto other = MemTree::root();
  other->addFile("d/b.txt");
  other->addFile("d/sub/y.txt");
  other->addFile("d/a.txt");
  auto od = other->findDirectory("d");
  CHECK(m->insert(od, P::FAIL_IF_EXISTS) == m->end());
  CHECK(od->parent() == other);
  auto mit = m->insert(od, P::MERGE);
  CHECK(mit != m->end());
  CHECK_STR(list(m->findDirectory("d")), "sub/,a.txt,b.txt");
  CHECK_STR(list(m->findDirectory("d/sub")), "x.txt,y.txt");
  CHECK(other->empty());  // the folder left its old parent
  CHECK(od->parent() == nullptr);
  CHECK(od->empty());

  // a folder into itself or one of its parents
  auto s = sample();
  auto data = s->findDirectory("Data");
  auto meshes = s->findDirectory("Data/meshes");
  CHECK(data->insert(data) == data->end());
  CHECK(meshes->insert(data) == meshes->end());
  CHECK(s->insert(s) == s->end());
  CHECK(meshes->insert(s) == meshes->end());
  CHECK(data->parent() == s);

  // a move from another tree takes it out of there
  auto src = MemTree::root();
  auto moved = src->addFile("mv.txt");
  auto dst = MemTree::root();
  CHECK(dst->insert(moved) != dst->end());
  CHECK(src->empty());
  CHECK(moved->parent() == dst);

  // a tree that refuses things: the entry stays where it was
  auto p = std::make_shared<Policy>();
  p->noInsert << "noin.txt";
  p->noReplace << "norep.txt";
  auto g = MemTree::root(p);
  auto srcTree = MemTree::root();
  auto noin = srcTree->addFile("noin.txt");
  CHECK(g->insert(noin) == g->end());
  CHECK(noin->parent() == srcTree);
  CHECK(srcTree->size() == 1);
  CHECK(g->empty());
  auto norep = g->addFile("norep.txt");
  auto norep2 = MemTree::orphanFile("norep.txt");
  CHECK(g->insert(norep2, P::REPLACE) == g->end());
  CHECK(g->insert(norep2, P::MERGE) == g->end());
  CHECK(g->find("norep.txt") == norep);
  CHECK(norep->parent() == g);
  CHECK(norep2->parent() == nullptr);

  // a source tree that can't let go of the entry
  auto p2 = std::make_shared<Policy>();
  auto fromTree = MemTree::root(p2);
  auto stuck = fromTree->addFile("stuck.txt");
  p2->noRemove << "stuck.txt";
  auto into = MemTree::root();
  CHECK(into->insert(stuck) == into->end());
  CHECK(into->empty());
  CHECK(stuck->parent() == fromTree);
  CHECK(fromTree->size() == 1);

  // a merge a hook refuses: nothing changes in the source
  auto p3 = std::make_shared<Policy>();
  auto base = MemTree::root(p3);
  base->addFile("d/keep.txt");
  p3->noReplace << "same.txt";
  base->addFile("d/same.txt");
  auto add = MemTree::root();
  add->addFile("d/same.txt");
  auto ad = add->findDirectory("d");
  CHECK(base->insert(ad, P::MERGE) == base->end());
  CHECK(ad->parent() == add);
  CHECK(add->size() == 1);
}

void moving()
{
  using P = IFileTree::InsertPolicy;
  auto r = sample();
  auto plugin = r->find("Data/plugin.esp");

  // into a folder (empty path or a trailing separator)
  CHECK(r->move(plugin, "empty/"));
  CHECK(r->exists("empty/plugin.esp"));
  CHECK(!r->exists("Data/plugin.esp"));
  CHECK(r->move(plugin, "Data\\"));
  CHECK(r->exists("Data/plugin.esp"));
  CHECK(r->move(plugin, ""));  // into r itself
  CHECK(r->exists("plugin.esp"));

  // renamed
  CHECK(r->move(plugin, "Data/new.esp"));
  CHECK(r->exists("Data/new.esp"));
  CHECK_STR(plugin->name(), "new.esp");
  CHECK(r->move(plugin, "renamed.esp"));
  CHECK_STR(plugin->name(), "renamed.esp");
  CHECK(r->exists("renamed.esp"));
  // new folders on the way
  CHECK(r->move(plugin, "x/y/z.esp"));
  CHECK(r->exists("x/y/z.esp"));
  CHECK(r->move(plugin, "q/w/"));
  CHECK(r->exists("q/w/z.esp"));

  // a refusal gives the name back
  auto other = r->addFile("other.esp");
  CHECK(!r->move(plugin, "other.esp"));
  CHECK_STR(plugin->name(), "z.esp");
  CHECK(plugin->parent() == r->findDirectory("q/w"));
  CHECK(r->move(plugin, "other.esp", P::REPLACE));
  CHECK(other->parent() == nullptr);
  CHECK_STR(plugin->name(), "other.esp");

  // through a file
  auto f = r->find("readme.txt");
  CHECK(!r->move(plugin, "readme.txt/inner.esp"));
  CHECK_STR(plugin->name(), "other.esp");
  CHECK(!r->move(plugin, "readme.txt/"));
  CHECK(r->exists("readme.txt", FileTreeEntry::FILE));
  CHECK(f != nullptr);

  // a folder can't go inside itself or a parent
  auto data = r->findDirectory("Data");
  auto meshes = r->findDirectory("Data/meshes");
  CHECK(!meshes->move(data, "sub/"));
  CHECK(!meshes->move(data, ""));
  CHECK(!data->move(data, ""));
  CHECK(!data->move(data, "inner/"));
  CHECK(!meshes->move(r, ""));
  CHECK(data->parent() == r);
  // a folder somewhere else is fine
  CHECK(r->move(meshes, "empty/"));
  CHECK(r->exists("empty/meshes/a.nif"));
  // renaming a folder, and merging into one with the name
  CHECK(r->move(meshes, "Data/meshes2"));
  CHECK_STR(meshes->name(), "meshes2");
  CHECK(r->exists("Data/meshes2/B.nif"));

  // "..": from inside a folder
  auto in = r->findDirectory("Data");
  auto up = in->addFile("up.txt");
  CHECK(in->move(up, "../"));
  CHECK(r->exists("up.txt"));
  CHECK(in->move(up, "../x/up2.txt"));
  CHECK(r->exists("x/up2.txt"));
  CHECK(!r->move(up, "../here.txt"));  // above the root
  CHECK_STR(up->name(), "up2.txt");
  CHECK(!r->move(up, "../"));

  // the name can't be "." or ".."
  CHECK(!r->move(up, "."));
  CHECK(!r->move(up, "x/.."));
  CHECK_STR(up->name(), "up2.txt");

  // a tree that refuses the entry
  auto p = std::make_shared<Policy>();
  p->noInsert << "no.txt";
  auto g = MemTree::root(p);
  auto fresh = MemTree::orphanFile("no.txt");
  CHECK(!g->move(fresh, "sub/"));
  CHECK(!g->move(fresh, "sub/no.txt"));
  CHECK(g->move(fresh, "other.txt"));
  CHECK_STR(fresh->name(), "other.txt");
}

void copying()
{
  using P = IFileTree::InsertPolicy;
  auto r = sample();
  auto plugin = r->find("Data/plugin.esp");

  auto c = r->copy(plugin, "copies/");
  CHECK(c != nullptr && c != plugin);
  CHECK(r->exists("copies/plugin.esp"));
  CHECK(r->exists("Data/plugin.esp"));  // the original stays
  CHECK(plugin->parent() == r->findDirectory("Data"));
  CHECK(c->parent() == r->findDirectory("copies"));
  CHECK_STR(c->name(), "plugin.esp");

  auto renamed = r->copy(plugin, "copies/other.esp");
  CHECK(renamed != nullptr);
  CHECK_STR(renamed->name(), "other.esp");
  CHECK_STR(plugin->name(), "plugin.esp");

  // conflicts follow the policy
  CHECK(r->copy(plugin, "copies/") == nullptr);
  CHECK(r->copy(plugin, "copies/", P::REPLACE) != nullptr);
  CHECK(r->copy(plugin, "", P::FAIL_IF_EXISTS) != nullptr);
  CHECK(r->copy(plugin, "", P::FAIL_IF_EXISTS) == nullptr);

  // a folder is copied with everything in it
  auto data = r->findDirectory("Data");
  auto dc = r->copy(data, "backup");
  CHECK(dc != nullptr && dc->isDir());
  CHECK(dc != data);
  CHECK(r->exists("backup/meshes/a.nif"));
  CHECK(r->exists("backup/textures/t.dds"));
  CHECK(r->exists("Data/meshes/a.nif"));
  CHECK(r->find("backup/meshes/a.nif") != r->find("Data/meshes/a.nif"));
  CHECK_STR(list(dc->astree()), list(data));

  // copying into its own parent chain is fine for a copy (the clone is new)
  auto inside = r->copy(data, "Data/inner");
  CHECK(inside != nullptr);
  CHECK(r->exists("Data/inner/plugin.esp"));

  // a copy that can't be placed
  CHECK(r->copy(plugin, "readme.txt/x.esp") == nullptr);

  // a folder not read yet: the copy doesn't read it either, it reads its own listing
  auto p = std::make_shared<Policy>();
  auto lazy = std::make_shared<MemTree>(nullptr, "lazy", p);
  lazy->initial << "a.txt" << "sub/";
  CHECK(p->populates == 0);
  auto host = MemTree::root();
  auto lc = host->copy(lazy, "");
  CHECK(lc != nullptr);
  CHECK(p->populates == 0);  // neither was read
  CHECK_STR(list(lc->astree()), "sub/,a.txt");
  CHECK(p->populates == 1);
  CHECK_STR(list(*lazy), "sub/,a.txt");
  CHECK(p->populates == 2);
  // once read, a clone carries the entries (as clones, not the same objects)
  auto lc2 = host->copy(lazy, "again");
  CHECK_STR(list(lc2->astree()), "sub/,a.txt");
  CHECK(lc2->astree()->find("a.txt") != lazy->find("a.txt"));
  CHECK(p->populates == 2);
}

void merging()
{
  auto a = MemTree::root();
  a->addFile("x.txt");
  a->addFile("d/in.txt");
  a->addFile("d/over.txt");
  a->addFile("e/file");
  a->addDirectory("clash");
  a->addFile("fclash");

  auto b = MemTree::root();
  b->addFile("y.txt");
  b->addFile("d/over.txt");
  b->addFile("d/new.txt");
  b->addFile("d/sub/deep.txt");
  b->addFile("clash");   // a file where a is a folder
  b->addDirectory("fclash");  // a folder where a is a file
  b->addFile("X.TXT");   // same name as a file in a

  auto oldOver  = a->find("d/over.txt");
  auto oldX     = a->find("x.txt");
  auto newOver  = b->find("d/over.txt");
  auto newX     = b->find("X.TXT");
  auto oldClash = a->find("clash");
  auto newClash = b->find("clash");
  auto newF     = b->find("fclash");
  auto oldF     = a->find("fclash");

  IFileTree::OverwritesType overwrites;
  const auto n = a->merge(b, &overwrites);
  CHECK(n == 4);
  CHECK(overwrites.size() == 4);
  CHECK(overwrites.at(oldOver) == newOver);
  CHECK(overwrites.at(oldX) == newX);
  CHECK(overwrites.at(oldClash) == newClash);
  CHECK(overwrites.at(oldF) == newF);
  CHECK(b->empty());
  CHECK(a->find("d/over.txt") == newOver);
  CHECK(newOver->parent() == a->findDirectory("d"));
  CHECK(oldOver->parent() == nullptr);
  CHECK(a->exists("d/in.txt"));
  CHECK(a->exists("d/new.txt"));
  CHECK(a->exists("d/sub/deep.txt"));
  CHECK(a->exists("y.txt"));
  CHECK(a->exists("clash", FileTreeEntry::FILE));
  CHECK(a->exists("fclash", FileTreeEntry::DIRECTORY));
  CHECK_STR(list(*a), "d/,e/,fclash/,clash,X.TXT,y.txt");

  // without an overwrites map
  auto c = MemTree::root();
  c->addFile("x.txt");
  auto d = MemTree::root();
  d->addFile("X.txt");
  d->addFile("n.txt");
  CHECK(c->merge(d) == 1);
  CHECK_STR(list(*c), "n.txt,X.txt");

  // merging nothing, and merging into nothing
  CHECK(c->merge(MemTree::root()) == 0);
  auto empty = MemTree::root();
  auto src = MemTree::root();
  src->addFile("one");
  src->addFile("dir/two");
  CHECK(empty->merge(src) == 0);
  CHECK_STR(list(*empty), "dir/,one");

  // a tree can't be merged into itself, nor a parent into its child
  auto s = sample();
  auto data = s->findDirectory("Data");
  CHECK(s->merge(s) == IFileTree::MERGE_FAILED);
  CHECK(data->merge(s) == IFileTree::MERGE_FAILED);
  CHECK(data->merge(data) == IFileTree::MERGE_FAILED);
  CHECK(list(*s) == "Data/,empty/,readme.txt");
  // a child into a parent is allowed
  auto child = std::make_shared<MemTree>(nullptr, "c", std::make_shared<Policy>());
  child->addFile("moved.txt");
  CHECK(s->merge(child) == 0);
  CHECK(s->exists("moved.txt"));

  // refusals: a replace, a conflict of types, an insert
  auto p = std::make_shared<Policy>();
  p->noReplace << "r.txt" << "t";
  p->noInsert << "i.txt";
  auto g = MemTree::root(p);
  g->addFile("r.txt");
  g->addFile("t");
  auto h = MemTree::root();
  h->addFile("r.txt");
  CHECK(g->merge(h) == IFileTree::MERGE_FAILED);
  auto h2 = MemTree::root();
  h2->addDirectory("t");  // a folder against the file t
  CHECK(g->merge(h2) == IFileTree::MERGE_FAILED);
  auto h3 = MemTree::root();
  h3->addFile("i.txt");
  CHECK(g->merge(h3) == IFileTree::MERGE_FAILED);
  // inside a nested folder, after a folder that merged (one overwrite) the failure still shows
  auto h4 = MemTree::root();
  h4->addFile("a/ok.txt");
  h4->addFile("sub/r.txt");
  g->addFile("a/ok.txt");
  g->addFile("sub/r.txt");
  CHECK(g->merge(h4) == IFileTree::MERGE_FAILED);
}

void erasing()
{
  auto p = std::make_shared<Policy>();
  auto r = MemTree::root(p);
  auto a = r->addFile("a.txt");
  auto b = r->addFile("b.txt");
  auto d = r->addDirectory("dir");

  // by entry
  auto it = r->erase(a);
  CHECK(it != r->end());
  CHECK(a->parent() == nullptr);
  CHECK_STR(list(*r), "dir/,b.txt");
  // not in this tree
  CHECK(r->erase(a) == r->end());
  CHECK(r->erase(MemTree::orphanFile("zzz")) == r->end());
  CHECK(r->size() == 2);
  // refused
  p->noRemove << "b.txt";
  CHECK(r->erase(b) == r->end());
  CHECK(b->parent() == r);
  CHECK(r->size() == 2);
  p->noRemove.clear();

  // by name, in any case
  auto [it2, removed] = r->erase("B.TXT");
  CHECK(removed == b);
  CHECK(it2 == r->end());  // it was the last one
  CHECK(b->parent() == nullptr);
  auto [it3, none] = r->erase("nothing");
  CHECK(none == nullptr);
  CHECK(it3 == r->end());
  p->noRemove << "dir";
  auto [it4, refused] = r->erase("dir");
  CHECK(refused == nullptr);
  CHECK(it4 == r->end());
  CHECK(r->size() == 1);
  CHECK(d->parent() == r);
  p->noRemove.clear();
  auto [it5, dr] = r->erase("DIR");
  CHECK(dr == d);
  CHECK(r->empty());
  (void)it5;
}

void clearing()
{
  auto p = std::make_shared<Policy>();
  auto r = MemTree::root(p);
  auto a = r->addFile("a");
  r->addFile("b");
  r->addFile("c");
  r->addDirectory("d");
  CHECK_STR(list(*r), "d/,a,b,c");

  // the first refusal stops it; what came before it is gone
  p->noRemove << "b";
  CHECK(!r->clear());
  CHECK_STR(list(*r), "b,c");
  CHECK(a->parent() == nullptr);
  p->noRemove.clear();
  CHECK(r->clear());
  CHECK(r->empty());
  CHECK(r->clear());  // nothing left

  // a first entry that refuses
  auto q = std::make_shared<Policy>();
  auto s = MemTree::root(q);
  auto k = s->addFile("k");
  q->noRemove << "k";
  CHECK(!s->clear());
  CHECK(s->size() == 1 && k->parent() == s);
}

void removing()
{
  auto p = std::make_shared<Policy>();
  auto r = MemTree::root(p);
  auto a = r->addFile("a.txt");
  r->addFile("B.txt");
  r->addFile("c.txt");
  r->addDirectory("d");
  r->addDirectory("E");

  CHECK(r->removeAll({"A.TXT", "e", "nothing"}) == 2);
  CHECK_STR(list(*r), "d/,B.txt,c.txt");
  CHECK(r->removeAll({}) == 0);
  CHECK(r->removeAll({"zzz"}) == 0);

  // a predicate
  r->addFile("x.esp");
  r->addFile("y.esp");
  CHECK(r->removeIf([](auto const& e) { return e->hasSuffix("esp"); }) == 2);
  CHECK_STR(list(*r), "d/,B.txt,c.txt");
  CHECK(r->removeIf([](auto const&) { return false; }) == 0);

  // the hook decides before the predicate
  p->noRemove << "B.txt";
  int asked = 0;
  CHECK(r->removeIf([&](auto const&) {
          ++asked;
          return true;
        }) == 2);
  CHECK(asked == 2);  // B.txt wasn't offered to the predicate
  CHECK_STR(list(*r), "B.txt");
  CHECK(r->removeAll({"b.txt"}) == 0);
  CHECK_STR(list(*r), "B.txt");
  (void)a;
}

void entryOperations()
{
  auto r = sample();
  auto plugin = r->find("Data/plugin.esp");
  auto dir    = r->findDirectory("empty");

  // moveTo
  CHECK(plugin->moveTo(dir));
  CHECK(r->exists("empty/plugin.esp"));
  CHECK(!r->exists("Data/plugin.esp"));
  auto clash = r->addFile("Data/plugin.esp");
  CHECK(!plugin->moveTo(r->findDirectory("Data")));
  CHECK(plugin->parent() == dir);
  CHECK(clash->parent() == r->findDirectory("Data"));

  // detach
  CHECK(plugin->detach());
  CHECK(plugin->parent() == nullptr);
  CHECK(!plugin->detach());  // no parent
  CHECK(!r->exists("empty/plugin.esp"));
  CHECK(r->findDirectory("empty")->empty());
  // a refusing parent
  auto p = std::make_shared<Policy>();
  auto g = MemTree::root(p);
  auto f = g->addFile("f");
  p->noRemove << "f";
  CHECK(!f->detach());
  CHECK(f->parent() == g);
  // a detached entry can go to another tree
  CHECK(plugin->moveTo(g));
  CHECK(plugin->parent() == g);

  // the tree itself is an entry
  auto data = r->findDirectory("Data");
  CHECK(data->detach());
  CHECK(!r->exists("Data"));
  CHECK(data->moveTo(r));
  CHECK(r->exists("Data/meshes/a.nif"));
  // an entry made from nothing
  auto orphan = MemTree::orphanFile("o.txt");
  CHECK(orphan->isFile() && orphan->parent() == nullptr);
  CHECK_STR(orphan->path(), "o.txt");
  CHECK_STR(orphan->path("/"), "o.txt");
}

void population()
{
  // listed by the tree, not sorted: sorted for it, directories first
  auto p = std::make_shared<Policy>();
  auto t = std::make_shared<MemTree>(nullptr, "", p);
  t->initial << "z.txt" << "b/" << "a.txt" << "A/";
  CHECK(p->populates == 0);
  CHECK_STR(list(*t), "A/,b/,a.txt,z.txt");
  CHECK(p->populates == 1);
  CHECK(t->size() == 4);
  CHECK(t->find("a.txt") != nullptr);
  CHECK(p->populates == 1);  // once

  // listed as sorted: kept in the order it gave
  auto q = std::make_shared<Policy>();
  q->sorted = true;
  auto u = std::make_shared<MemTree>(nullptr, "", q);
  u->initial << "z.txt" << "a.txt";
  CHECK_STR(list(*u), "z.txt,a.txt");
  CHECK(q->populates == 1);

  // mutating a tree that hasn't been read reads it first
  auto p2 = std::make_shared<Policy>();
  auto v = std::make_shared<MemTree>(nullptr, "", p2);
  v->initial << "old.txt";
  CHECK(v->addFile("new.txt") != nullptr);
  CHECK(p2->populates == 1);
  CHECK_STR(list(*v), "new.txt,old.txt");

  // a child listed lazily; its parent is the tree it came from
  auto p3 = std::make_shared<Policy>();
  auto w = std::make_shared<MemTree>(nullptr, "", p3);
  w->initial << "sub/";
  auto sub = std::dynamic_pointer_cast<MemTree>(w->findDirectory("sub"));
  CHECK(sub != nullptr);
  sub->initial << "child.txt";
  CHECK(sub->parent() == w);
  CHECK(w->exists("sub/child.txt"));
  CHECK(p3->populates == 2);

  // an orphan tree is already read: it never calls doPopulate
  auto p4 = std::make_shared<Policy>();
  auto x = std::make_shared<MemTree>(nullptr, "", p4);
  x->initial << "ghost.txt";
  auto orphan = x->createOrphanTree("orphan");
  CHECK(orphan != nullptr && orphan->empty());
  CHECK_STR(orphan->name(), "orphan");
  CHECK(orphan->parent() == nullptr);
  CHECK(p4->populates == 0);
  CHECK(x->createOrphanTree()->name().isEmpty());
  // makeDirectory says no
  p4->noDir << "nope";
  CHECK(x->createOrphanTree("nope") == nullptr);
}

void defaultHooks()
{
  using P = IFileTree::InsertPolicy;
  auto r = std::make_shared<PlainTree>(nullptr, "");
  auto a = r->addFile("a.txt");
  auto b = r->addFile("dir/b.txt");
  CHECK(a != nullptr && b != nullptr);
  // insert, replace, merge, erase, clear, removeAll: the defaults let them all happen
  auto other = std::make_shared<PlainTree>(nullptr, "");
  other->addFile("a.txt");
  other->addFile("dir/c.txt");
  CHECK(r->merge(other) == 1);
  CHECK(r->exists("dir/c.txt") && r->exists("dir/b.txt"));
  auto f = r->createOrphanTree("x");
  f->addFile("y.txt");
  CHECK(r->insert(f, P::REPLACE) != r->end());
  CHECK(r->erase("x").second == f);
  CHECK(r->removeAll({"a.txt"}) == 1);
  CHECK(r->clear());
  CHECK(r->empty());
}

void createdTreesBehave()
{
  // a few operations that go through the exported base
  auto r = MemTree::root();
  auto d = r->createOrphanTree("d");
  d->addFile("f.txt");
  CHECK(r->insert(d) != r->end());
  CHECK(r->exists("d/f.txt"));
  CHECK_STR(r->find("d/f.txt")->path("/"), "d/f.txt");
  // a copy of the whole tree is equal in content and shares nothing
  auto c = r->copy(d, "d2");
  CHECK(c != nullptr);
  CHECK(r->find("d2/f.txt") != r->find("d/f.txt"));
  CHECK(r->find("d2/f.txt")->parent() == c->astree());
}

}  // namespace

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  entries();
  paths();
  finding();
  walking();
  iterators();
  addingFiles();
  addingDirectories();
  inserting();
  moving();
  copying();
  merging();
  erasing();
  clearing();
  removing();
  entryOperations();
  population();
  defaultHooks();
  createdTreesBehave();
  return uitest::finish("test_ifiletree");
}
