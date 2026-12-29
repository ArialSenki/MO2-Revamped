#include <filesystem>
#include <fstream>

#include <boost/interprocess/containers/string.hpp>
#include <boost/interprocess/shared_memory_object.hpp>
#include <boost/predef.h>
#include <gtest/gtest.h>
#include <shared_memory.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <wildcard.h>
#include <windows_sane.h>
#include <AclAPI.h>
#include <ShlObj.h>

#define PRIVATE public
#include <directory_tree.h>
#undef PRIVATE

#include <tree_container.h>

#include <exceptionex.h>
#include <loghelpers.h>
#include <shmlogger.h>
#include <unicodestring.h>
#include <pathnormalize.h>
#include <stringcast.h>
#include <stringutils.h>
#include <winapi.h>

using namespace usvfs::shared;

using namespace boost::interprocess;

static const char g_SHMName[] = "treetest_shm";
static const char TreeName[]  = "treetest_tree";

typedef DirectoryTree<int> TreeType;
typedef TreeContainer<TreeType> ContainerType;

typedef boost::container::scoped_allocator_adaptor<
    boost::interprocess::allocator<void, SegmentManagerT>>
    VoidAllocator;
typedef VoidAllocator::rebind<char>::other CharAllocator;
typedef basic_string<char, std::char_traits<char>, CharAllocator> SHMString;
typedef DirectoryTree<SHMString> ComplexTreeType;
typedef TreeContainer<ComplexTreeType> ComplexContainerType;

template <>
struct usvfs::shared::SHMDataCreator<int, int>
{
  static int create(int source, const VoidAllocatorT&) { return source; }
};

template <>
inline int usvfs::shared::createDataEmpty<int>(const typename VoidAllocatorT&)
{
  return 0;
}

template <>
inline void usvfs::shared::dataAssign<int>(int& destination, const int& source)
{
  destination = source;
}

template <>
inline SHMString
usvfs::shared::createDataEmpty<SHMString>(const typename VoidAllocatorT& allocator)
{
  return SHMString("", allocator);
}

template <>
inline void usvfs::shared::dataAssign<SHMString>(SHMString& destination,
                                                 const SHMString& source)
{
  destination.assign(source.c_str());
}

static std::shared_ptr<spdlog::logger> logger()
{
  std::shared_ptr<spdlog::logger> result = spdlog::get("test");
  if (result.get() == nullptr) {
    result = spdlog::stdout_logger_mt("test");
  }
  return result;
}

TEST(WildcardTest, MatchWildcard)
{
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("a*")));
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("a*c")));
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("a?c")));
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("abc")));
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("abc*")));

  EXPECT_TRUE(wildcard::Match("abc", "*.*"));
  EXPECT_TRUE(wildcard::Match("abc.def", "*"));
  EXPECT_TRUE(wildcard::Match(TEXT("abc"), TEXT("*.*")));
  EXPECT_TRUE(wildcard::Match(TEXT("abc.def"), TEXT("*")));

  EXPECT_NE(nullptr, wildcard::PartialMatch("abc", "*.*"));
  EXPECT_NE(nullptr, wildcard::PartialMatch("abc.def", "*"));
  EXPECT_EQ('\0', *wildcard::PartialMatch("abc", "*.*"));
  EXPECT_EQ('\0', *wildcard::PartialMatch("abc.def", "*"));

  EXPECT_FALSE(wildcard::Match(TEXT("abc"), TEXT("b*")));
}

TEST(DirectoryTreeTest, SimpleTreeInit)
{
  EXPECT_NO_THROW({
    ContainerType tree(g_SHMName, 4096);
    TreeType::NodePtrT p = tree.addFile(R"(C:\temp\test.txt)", 42, false);
    EXPECT_NE(TreeType::NodePtrT(), p);
  });
}

TEST(DirectoryTreeTest, FindNode)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  EXPECT_NE(nullptr, tree.addFile(R"(C:\temp\bla)", 0x42, 0, false));

  EXPECT_NE(nullptr, tree->findNode(R"(C:\temp)").get());
  EXPECT_EQ(nullptr, tree->findNode(R"(C:\temp\bla\blubb)").get());
}

// the drive path lookup walks the components as addNode stores them
TEST(DirectoryTreeTest, FindNodeSpellings)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  ASSERT_NE(nullptr, tree.addFile(R"(C:\Games\Data\meshes\a.nif)", 7, 0, true));
  ASSERT_NE(nullptr, tree.addFile(LR"(C:\Games\Data\Ünïcode\b.dds)", 9, 0, true));

  for (const char* spelling :
       {R"(C:\Games\Data\meshes\a.nif)", R"(c:\games\DATA\Meshes\A.NIF)",
        R"(C:/Games/Data/meshes/a.nif)", R"(C:\Games\\Data\.\meshes\a.nif)",
        R"(C:\Games\Data\meshes\a.nif\)"}) {
    const auto node = tree->findNode(spelling);
    ASSERT_NE(nullptr, node.get()) << spelling;
    EXPECT_EQ(7, node->data()) << spelling;
  }
  EXPECT_NE(nullptr, tree->findNode(R"(C:\Games\Data)").get());
  EXPECT_NE(nullptr, tree->findNode(R"(C:)").get());
  const auto unicode = tree->findNode(LR"(C:\Games\Data\Ünïcode\b.dds)");
  ASSERT_NE(nullptr, unicode.get());
  EXPECT_EQ(9, unicode->data());
  EXPECT_EQ(nullptr, tree->findNode(R"(C:\Games\Data\meshes\b.nif)").get());
  EXPECT_EQ(nullptr, tree->findNode(R"(D:\Games\Data)").get());
}

struct TestVisitor
{
  TreeType::NodePtrT lastNode;
  bool flag40{false};

  void operator()(const TreeType::NodePtrT& node)
  {
    lastNode = node;
    flag40   = node->hasFlag(0x40);
    logger()->debug("{0} - {1}", lastNode->name(), flag40);
    // BOOST_LOG_SEV(globalLogger::get(), LogLevel::Debug) << lastNode->name() << " - "
    // << flag40;
  }
};

TEST(DirectoryTreeTest, VisitPath)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  EXPECT_NE(nullptr, tree.addFile(R"(C:\temp\bla)", 1, 0x40, false));

  TestVisitor visitor;

  tree->visitPath(R"(C:\temp\bla\blubb)",
                  TreeType::VisitorFunction([&](const TreeType::NodePtrT& node) {
                    visitor(node);
                  }));
  EXPECT_TRUE(visitor.flag40);
  EXPECT_EQ("bla", visitor.lastNode->name());
}

TEST(DirectoryTreeTest, WildCardFind)
{
  shared_memory_object::remove(g_SHMName);
  EXPECT_NO_THROW({
    ContainerType tree(g_SHMName, 64 * 1024);

    EXPECT_NE(nullptr, tree.addFile(R"(C:\temp)", 1, FLAG_DIRECTORY, false));
    EXPECT_NE(nullptr, tree.addFile(R"(C:\temp\abc)", 1, 0, false));
    EXPECT_NE(nullptr, tree.addFile(R"(C:\temp\abd)", 2, 0, false));
    EXPECT_NE(nullptr, tree.addFile(R"(C:\temp\ace)", 3, 0, false));

    EXPECT_EQ(3, tree->find(R"(C:\temp\*)").size());
    EXPECT_NE(nullptr, tree->node("C:"));
    EXPECT_EQ(1, tree->node("C:")->find("*").size());
    EXPECT_NE(nullptr, tree->node("C:")->node("temp"));
    EXPECT_EQ(3, tree->node("C:")->node("temp")->find("*").size());  // alternative
    // search on the top-level
    EXPECT_EQ(1, tree->find("*").size());
    // * should work
    EXPECT_EQ(2, tree->find(R"(C:\temp\ab*)").size());
    // * does not match directory separators
    EXPECT_EQ(0, tree->find("*ab*").size());
    // matches only the directory itself
    EXPECT_EQ(1, tree->find(R"(C:\temp*)").size());
  });
}

// paths that don't start with a drive, a tree read through a const reference, nodes
// asked for by name, patterns that reach into folders, and a node removed twice
TEST(DirectoryTreeTest, OtherPaths)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  ASSERT_NE(nullptr, tree.addFile(R"(rel\dir\a.txt)", 1, 0, true));
  ASSERT_NE(nullptr, tree.addFile(R"(rel\dir\b.txt)", 2, 0, true));
  ASSERT_NE(nullptr, tree.addFile(R"(rel\other\c.log)", 3, 0, true));
  ASSERT_NE(nullptr, tree.addFile(R"(C:\temp\d.txt)", 4, 0, true));

  EXPECT_NE(nullptr, tree->findNode(R"(rel\dir\a.txt)").get());
  EXPECT_NE(nullptr, tree->findNode(R"(rel\dir)").get());
  EXPECT_EQ(nullptr, tree->findNode(R"(rel\dir\zzz.txt)").get());
  EXPECT_EQ(nullptr, tree->findNode(R"(nothing\here)").get());
  EXPECT_EQ(nullptr, tree->findNode(R"(rel\nothing\here)").get());

  const ContainerType& constTree = tree;
  EXPECT_NE(nullptr, constTree->findNode(R"(rel\dir\a.txt)").get());
  EXPECT_NE(nullptr, constTree->findNode(R"(C:\temp\d.txt)").get());
  EXPECT_EQ(nullptr, constTree->findNode(R"(rel\nothing)").get());

  EXPECT_NE(nullptr, tree->node("rel", MissingThrow).get());
  EXPECT_THROW(tree->node("not-there", MissingThrow), node_missing_error);

  // a star that stands for one folder level, and a pattern that goes on after one
  tree->find(R"(rel\*\*)");
  EXPECT_EQ(2, tree->find(R"(rel\dir\*.txt)").size());
  tree->find(R"(*\other\*)");

  auto node = tree->findNode(R"(rel\dir\a.txt)");
  ASSERT_NE(nullptr, node.get());
  node->removeFromTree();
  node->removeFromTree();  // already gone: only a warning
  EXPECT_EQ(nullptr, tree->findNode(R"(rel\dir\a.txt)").get());
}

TEST(DirectoryTreeTest, SHMAllocation)
{
  EXPECT_NO_THROW({
    ContainerType create(g_SHMName, 64 * 1024);

    {  // creation
      create.addFile(R"(C:\temp\abc)", 1, false);
      create.addFile(R"(C:\temp\abd)", 2, false);
      create.addFile(R"(C:\temp\ace)", 3, false);
    }

    {  // access
      ContainerType access(g_SHMName, 64 * 1024);
      EXPECT_NE(nullptr, access.get());
      std::vector<TreeType::NodePtrT> res = access->find(R"(C:\temp\*)");
      EXPECT_EQ(3, res.size());  // matches the three files
      EXPECT_EQ(access->m_Self.lock().get(), access->node("C:")->parent().get());
    }
  });
}

TEST(DirectoryTreeTest, SHMAllocationError)
{
  EXPECT_NO_THROW({
    try {
      ContainerType tree(g_SHMName, 4096);
      int c = 0;
      for (char i = 'a'; i <= 'z'; ++i) {
        for (char j = 'a'; j <= 'z'; ++j) {
          std::string name = std::string(R"(C:\temp\)") + i + j;
          tree.addFile(name, ++c, false);
        }
      }

      EXPECT_EQ(1, tree->node("C:")->node("temp")->node("aa", MissingThrow)->data());
      EXPECT_EQ(26, tree->node("C:")->node("temp")->node("az", MissingThrow)->data());
    } catch (const std::exception& e) {
      logger()->error("{0}", e.what());
      // BOOST_LOG_SEV(globalLogger::get(), LogLevel::Error) << e.what();
      throw;
    }
  });
}

TEST(DirectoryTreeTest, SHMAllocationErrorComplex)
{
  EXPECT_NO_THROW({
    try {
      ComplexContainerType tree(g_SHMName, 4096);
      SHMString str = tree.create("gaga");
      for (char i = 'a'; i <= 'z'; ++i) {
        for (char j = 'a'; j <= 'z'; ++j) {
          std::string name = std::string(R"(C:\temp\)") + i + j;
          tree.addFile(name, str, false);
        }
      }
      EXPECT_STREQ(
          str.c_str(),
          tree->node("C:")->node("temp")->node("aa", MissingThrow)->data().c_str());
      EXPECT_STREQ(
          str.c_str(),
          tree->node("C:")->node("temp")->node("az", MissingThrow)->data().c_str());
    } catch (const std::exception& e) {
      logger()->error("{}", e.what());
      throw;
    }
  });
}

// adding below a directory cursor gives the same tree as full paths, also when the
// tree runs out of memory and moves to a bigger block halfway
TEST(DirectoryTreeTest, AddFileInCursor)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 4096);

  ContainerType::DirectoryCursor data;
  data.path = R"(C:\Games\Data)";
  ContainerType::DirectoryCursor meshes;
  ASSERT_TRUE(tree.addDirectoryIn(data, "meshes", 5, 0, false, meshes));
  EXPECT_EQ(R"(C:\Games\Data\meshes)", meshes.path);

  int c = 0;
  for (char i = 'a'; i <= 'z'; ++i) {
    for (char j = 'a'; j <= 'z'; ++j) {
      ASSERT_NE(nullptr, tree.addFileIn(meshes, std::string{i, j}, ++c));
    }
  }

  // the dummy parents and the directory are there, as with addFile()
  const auto dataNode = tree->findNode(R"(C:\Games\Data)");
  ASSERT_NE(nullptr, dataNode.get());
  EXPECT_TRUE(dataNode->hasFlag(FLAG_DUMMY));
  const auto meshesNode = tree->findNode(R"(c:\games\data\MESHES)");
  ASSERT_NE(nullptr, meshesNode.get());
  EXPECT_TRUE(meshesNode->isDirectory());
  EXPECT_EQ(5, meshesNode->data());
  EXPECT_EQ(26 * 26, meshesNode->numNodes());
  EXPECT_EQ(1, tree->findNode(R"(C:\Games\Data\meshes\aa)")->data());
  EXPECT_EQ(26 * 26, tree->findNode(R"(C:\Games\Data\meshes\zz)")->data());
  EXPECT_EQ(meshesNode.get(), tree->findNode(R"(C:\Games\Data\meshes\zz)")->parent().get());

  // overwrite as addFile(): a later file wins, unless overwrite is false
  EXPECT_NE(nullptr, tree.addFileIn(meshes, "AA", 1000));
  EXPECT_EQ(1000, tree->findNode(R"(C:\Games\Data\meshes\aa)")->data());
  EXPECT_EQ(nullptr, tree.addFileIn(meshes, "aa", 2000, 0, false));
  EXPECT_EQ(1000, tree->findNode(R"(C:\Games\Data\meshes\aa)")->data());

  // an existing directory is kept when overwrite is false, and the cursor points at it
  ContainerType::DirectoryCursor again;
  ASSERT_TRUE(tree.addDirectoryIn(data, "Meshes", 9, 0, false, again));
  EXPECT_EQ(5, tree->findNode(R"(C:\Games\Data\meshes)")->data());
  ASSERT_NE(nullptr, tree.addFileIn(again, "new", 77));
  EXPECT_EQ(77, tree->findNode(R"(C:\Games\Data\meshes\new)")->data());
}

// another container on the same tree sees what a cursor added, and a cursor still
// works after the other container moved the tree to a bigger block
TEST(DirectoryTreeTest, AddFileInSharedTree)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType first(g_SHMName, 4096);
  ContainerType second(g_SHMName, 4096);

  ContainerType::DirectoryCursor cursor;
  cursor.path = R"(C:\temp)";
  ASSERT_NE(nullptr, first.addFileIn(cursor, "one", 1));
  ASSERT_NE(nullptr, second->findNode(R"(C:\temp\one)").get());

  int c = 0;
  for (char i = 'a'; i <= 'z'; ++i) {
    for (char j = 'a'; j <= 'z'; ++j) {
      second.addFile(std::string(R"(C:\other\)") + i + j, ++c);
    }
  }

  ASSERT_NE(nullptr, first.addFileIn(cursor, "two", 2));
  EXPECT_EQ(2, second->findNode(R"(C:\temp\two)")->data());
  EXPECT_EQ(1, first->findNode(R"(C:\temp\one)")->data());
  EXPECT_EQ(26 * 26, first->findNode(R"(C:\other\zz)")->data());
}

// reserve() moves the tree to a bigger block once, keeps what it held, does nothing
// when the block is big enough, and other containers follow it
TEST(DirectoryTreeTest, Reserve)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  ContainerType other(g_SHMName, 64 * 1024);
  ASSERT_NE(nullptr, tree.addFile(R"(C:\temp\kept)", 3));

  ContainerType::DirectoryCursor cursor;
  cursor.path = R"(C:\temp)";
  ASSERT_NE(nullptr, tree.addFileIn(cursor, "before", 4));

  EXPECT_FALSE(tree.reserve(32 * 1024));
  EXPECT_TRUE(tree.reserve(1024 * 1024));
  EXPECT_FALSE(tree.reserve(1024 * 1024));

  void* buffer = nullptr;
  size_t size  = 0;
  tree.getBuffer(buffer, size);
  EXPECT_GE(size, 1024u * 1024u);

  EXPECT_EQ(3, tree->findNode(R"(C:\temp\kept)")->data());
  // the cursor finds its node again in the new block
  ASSERT_NE(nullptr, tree.addFileIn(cursor, "after", 5));
  EXPECT_EQ(4, other->findNode(R"(C:\temp\before)")->data());
  EXPECT_EQ(5, other->findNode(R"(C:\temp\after)")->data());

  // 26 * 26 files fit without growing again
  const std::string name = tree.shmName();
  int c                  = 0;
  for (char i = 'a'; i <= 'z'; ++i) {
    for (char j = 'a'; j <= 'z'; ++j) {
      tree.addFileIn(cursor, std::string{i, j}, ++c);
    }
  }
  EXPECT_EQ(name, tree.shmName());
}

// expected results of normalizePath(), written out
TEST(PathNormalizeTest, Spellings)
{
  const std::pair<const wchar_t*, const wchar_t*> cases[] = {
      {LR"(C:\Games\Data\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(C:/Games/Data/a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(C:\Games\\Data\.\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(C:\Games\Data\meshes\..\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(C:\Games\Data\meshes\x\..\..\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(C:\Games\Data\)", LR"(C:\Games\Data)"},
      {LR"(C:\Games\Data\\\)", LR"(C:\Games\Data)"},
      {LR"(C:\Games\Data\.)", LR"(C:\Games\Data)"},
      {LR"(C:\Games\Data\..)", LR"(C:\Games)"},
      {LR"(C:\)", LR"(C:\)"},
      {LR"(C:/)", LR"(C:\)"},
      {LR"(C:\..)", LR"(C:\)"},
      {LR"(C:\..\..\Games)", LR"(C:\Games)"},
      {LR"(C:\Games\..)", LR"(C:\)"},
      {LR"(C:)", LR"(C:)"},
      {LR"(C:Games\Data)", LR"(C:Games\Data)"},
      {LR"(C:Games\..\Data)", LR"(C:Data)"},
      {LR"(C:..\Data)", LR"(C:..\Data)"},
      {LR"(\\?\C:\Games\Data\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(\\?\C:\Games\Data\..\a.esp)", LR"(C:\Games\a.esp)"},
      {LR"(\??\C:\Games\Data\a.esp)", LR"(C:\Games\Data\a.esp)"},
      {LR"(\\?\c:\games\)", LR"(c:\games)"},
      {LR"(\\?\UNC\server\share\a)", LR"(UNC\server\share\a)"},
      {LR"(\\localhost\C$\Games\Data)", LR"(C:\Games\Data)"},
      {LR"(\\127.0.0.1\d$\Games\..\Data\)", LR"(D:\Data)"},
      // the drive's share alone is the drive's root, not the drive's current folder
      {LR"(\\localhost\C$)", LR"(C:\)"},
      {LR"(\\localhost\C$\)", LR"(C:\)"},
      // a share that only starts like a drive's ("C$x", "1$") is an ordinary share
      {LR"(\\localhost\C$x\a)", LR"(\\localhost\C$x\a)"},
      {LR"(\\localhost\1$\a)", LR"(\\localhost\1$\a)"},
      {LR"(\\server\share\Games\..\Data\a.esp)", LR"(\\server\share\Data\a.esp)"},
      {LR"(\\server\share\)", LR"(\\server\share)"},
      {LR"(//server/share/x)", LR"(\\server\share\x)"},
      {LR"(\\.\C:\Games\a.esp)", LR"(\\.\C:\Games\a.esp)"},
      {LR"()", LR"()"},
      {LR"(C:\Ünïcode\Größe\..\b.dds)", LR"(C:\Ünïcode\b.dds)"},
      {LR"(C:\a.b\...\c)", LR"(C:\a.b\...\c)"},
  };

  for (const auto& [in, expected] : cases) {
    EXPECT_EQ(std::wstring(expected), normalizePath(in))
        << string_cast<std::string>(in, CodePage::UTF8);
  }
}

// relative and rooted paths use the current directory and drive
TEST(PathNormalizeTest, RelativeAndRooted)
{
  wchar_t cwdBuffer[MAX_PATH];
  ASSERT_NE(0u, GetCurrentDirectoryW(MAX_PATH, cwdBuffer));
  const std::wstring cwd = normalizePathLexically(cwdBuffer);
  const std::wstring drive(cwd.substr(0, 2));

  EXPECT_EQ(cwd + LR"(\Data\a.esp)", normalizePath(LR"(Data\a.esp)"));
  EXPECT_EQ(cwd + LR"(\Data\a.esp)", normalizePath(LR"(.\Data\.\a.esp)"));
  EXPECT_EQ(cwd + LR"(\a.esp)", normalizePath(LR"(Data\..\a.esp)"));
  EXPECT_EQ(cwd + LR"(\Data)", normalizePath(LR"(Data\)"));
  EXPECT_EQ(cwd, normalizePath(L"."));
  EXPECT_EQ(drive + LR"(\Games\Data)", normalizePath(LR"(\Games\Data\)"));
  EXPECT_EQ(drive + LR"(\Games\Data)", normalizePath(LR"(/Games/x/../Data)"));
  const size_t last = cwd.find_last_of(L'\\');
  const std::wstring parent =
      cwd.size() <= 3 ? cwd : (last <= 2 ? cwd.substr(0, 3) : cwd.substr(0, last));
  EXPECT_EQ(parent, normalizePath(L".."));
}

// the root a name rooted on it goes under: the whole share for UNC folders, the
// long forms kept as they are
TEST(PathNormalizeTest, RootName)
{
  using usvfs::shared::pathRootName;
  EXPECT_EQ(L"C:", pathRootName(LR"(C:\Games\Skyrim)"));
  EXPECT_EQ(L"d:", pathRootName(L"d:"));
  EXPECT_EQ(LR"(\\server\share)", pathRootName(LR"(\\server\share\dir\sub)"));
  EXPECT_EQ(LR"(\\server\share)", pathRootName(LR"(\\server\share)"));
  EXPECT_EQ(LR"(//server/share)", pathRootName(LR"(//server/share/dir)"));
  EXPECT_EQ(LR"(\\server)", pathRootName(LR"(\\server)"));
  EXPECT_EQ(LR"(\\?\C:)", pathRootName(LR"(\\?\C:\Games)"));
  EXPECT_EQ(LR"(\??\C:)", pathRootName(LR"(\??\C:\Games)"));
  EXPECT_EQ(LR"(\\.\C:)", pathRootName(LR"(\\.\C:\Games)"));
  EXPECT_EQ(LR"(\\?\UNC\server\share)", pathRootName(LR"(\\?\UNC\server\share\dir)"));
  EXPECT_EQ(LR"(\\?\unc\server\share)", pathRootName(LR"(\\?\unc\server\share)"));
  EXPECT_EQ(LR"(\\?\Volume{0a1b})", pathRootName(LR"(\\?\Volume{0a1b}\dir)"));
  EXPECT_EQ(L"", pathRootName(LR"(\dir)"));
  EXPECT_EQ(L"", pathRootName(L"dir"));
  EXPECT_EQ(L"", pathRootName(L""));
}

// the same results as the boost based normalization it replaces; they differ only
// for `..` above a root, which boost kept (`C:\..`, `C:\..\..\Games`) and Windows
// drops, as normalizePath() does now
TEST(PathNormalizeTest, SameAsBoost)
{
  const auto boostNormalize = [](const wchar_t* inPath) {
    boost::filesystem::path p;
    if (startswith(inPath, LR"(\\?\)") || startswith(inPath, LR"(\??\)")) {
      p = inPath + 4;
    } else if (inPath[0] == L'\0' || inPath[1] == L':') {
      p = inPath;
    } else if (inPath[0] == L'\\' || inPath[0] == L'/') {
      p = ::winapi::wide::getFullPathName(inPath).first;
    } else {
      WCHAR currentDirectory[MAX_PATH];
      ::GetCurrentDirectoryW(MAX_PATH, currentDirectory);
      p = boost::filesystem::path(currentDirectory) / inPath;
    }
    p = p.lexically_normal();
    if (p.filename_is_dot())
      p = p.remove_filename();
    return p.make_preferred().wstring();
  };

  for (const wchar_t* in :
       {LR"(C:\Games\Data\a.esp)", LR"(C:/Games/Data/a.esp)",
        LR"(C:\Games\\Data\.\a.esp)", LR"(C:\Games\Data\meshes\..\a.esp)",
        LR"(C:\Games\Data\meshes\x\..\..\a.esp)", LR"(C:\Games\Data\)",
        LR"(C:\Games\Data\.)", LR"(C:\Games\Data\..)", LR"(C:\)", LR"(C:Games\Data)",
        LR"(C:Games\..\Data)", LR"(\\?\C:\Games\Data\a.esp)",
        LR"(\??\C:\Games\Data\..\a.esp)", LR"(\\server\share\Games\..\Data\a.esp)",
        LR"(\\.\C:\Games\a.esp)", LR"(Data\a.esp)", LR"(.\Data\.\a.esp)",
        LR"(Data\..\a.esp)", LR"(\Games\Data)", LR"(/Games/x/../Data)",
        LR"(C:\Ünïcode\Größe\..\b.dds)"}) {
    EXPECT_EQ(boostNormalize(in), normalizePath(in))
        << string_cast<std::string>(in, CodePage::UTF8);
  }
}

// ---- small helpers: strings, errors, logging

TEST(SharedHelpersTest, StringHelpers)
{
  char narrowDest[4] = "abc";
  strncpy_sz(narrowDest, "longer text", sizeof(narrowDest));
  EXPECT_STREQ("lon", narrowDest);
  strncpy_sz(narrowDest, "x", 0);
  EXPECT_STREQ("lon", narrowDest);

  wchar_t wideDest[4] = L"abc";
  wcsncpy_sz(wideDest, L"longer text", 4);
  EXPECT_STREQ(L"lon", wideDest);
  wcsncpy_sz(wideDest, L"x", 0);
  wcsncpy_sz(nullptr, L"x", 4);
  EXPECT_STREQ(L"lon", wideDest);

  EXPECT_TRUE(startswith(L"Hello World", L"hello"));
  EXPECT_TRUE(startswith(L"Hello", L"Hello"));
  EXPECT_FALSE(startswith(L"Hello", L"Help"));
  EXPECT_FALSE(startswith(L"He", L"Hello"));

  EXPECT_EQ(fs::path("sub\\x.txt").make_preferred(),
            make_relative(fs::absolute("C:\\a\\b"), fs::absolute("C:\\a\\b\\sub\\x.txt")));
  EXPECT_EQ(fs::path("..\\c"), make_relative(fs::path("C:\\a\\b"), fs::path("C:\\a\\c")));
  EXPECT_EQ(fs::path("..\\c"), make_relative(fs::path("C:\\a\\b\\."), fs::path("C:\\A\\c")));

  unsigned char bytes[20];
  for (int i = 0; i < 20; ++i)
    bytes[i] = static_cast<unsigned char>(i * 13);
  const std::string hex = to_hex(bytes, sizeof(bytes));
  EXPECT_NE(std::string::npos, hex.find('\n'));
  EXPECT_EQ("00 0d 1a", hex.substr(0, 8));

  EXPECT_EQ(std::wstring(L"\xc4") + L"BC " + L"\xc9", to_upper(std::wstring(L"\xe4") + L"bc " + L"\xe9"));
  EXPECT_EQ("0 B", byte_string(0));
  EXPECT_EQ("999 B", byte_string(999));
  EXPECT_EQ("1,000 B", byte_string(1000));
  EXPECT_EQ("1,234,567 B", byte_string(1234567));

  std::ostringstream stream;
  stream << std::hex;
  {
    FormatGuard guard(stream);
    stream << std::dec << 12;
  }
  stream << 255;
  EXPECT_EQ("12ff", stream.str());
}

TEST(SharedHelpersTest, Errors)
{
  // a known code, an unknown one, and the "use the last error" value
  windows_error known("opening", ERROR_FILE_NOT_FOUND);
  EXPECT_EQ(ERROR_FILE_NOT_FOUND, known.getErrorCode());
  EXPECT_NE(std::string::npos, std::string(known.what()).find("opening"));
  windows_error unknown("opening", 0x7fffff00);
  EXPECT_NE(std::string::npos, std::string(unknown.what()).find("errorcode"));
  SetLastError(ERROR_ACCESS_DENIED);
  windows_error last("opening", -1);
  EXPECT_NE(std::string::npos, std::string(last.what()).find("5"));
  EXPECT_EQ(static_cast<DWORD>(ERROR_ACCESS_DENIED), GetLastError());

  // the usvfs exceptions carry their message and code
  try {
    USVFS_THROW_EXCEPTION(usage_error() << ex_msg("a message"));
  } catch (const std::exception& e) {
    EXPECT_NE(nullptr, e.what());
    for (auto level : {LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error}) {
      logExtInfo(e, level);
    }
  }
  try {
    USVFS_THROW_EXCEPTION(data_error() << ex_win_errcode(ERROR_FILE_NOT_FOUND));
  } catch (const std::exception& e) {
    logExtInfo(e);
  }

  int ran = 0;
  {
    ON_BLOCK_EXIT([&] {
      ++ran;
    });
  }
  EXPECT_EQ(1, ran);
  {
    guard empty{nullptr};
  }
}

TEST(SharedHelpersTest, LogHelpers)
{
  using namespace usvfs::log;
  EXPECT_EQ("<null>", to_string(static_cast<LPCWSTR>(nullptr)));
  EXPECT_EQ("abc", to_string(L"abc"));
  // a lone surrogate can't be converted
  to_string(L"\xD800");

  wchar_t text[] = L"hello";
  UNICODE_STRING us{10, 10, text};
  EXPECT_EQ("hello", to_string(&us));
  wchar_t bad[] = L"\xD800";
  UNICODE_STRING ub{2, 2, bad};
  to_string(&ub);

  for (auto level : {LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error}) {
    EXPECT_EQ(level, ConvertLogLevel(ConvertLogLevel(level)));
  }
  EXPECT_EQ(spdlog::level::debug, ConvertLogLevel(static_cast<LogLevel>(77)));
  EXPECT_EQ(LogLevel::Debug, ConvertLogLevel(spdlog::level::critical));
}

TEST(ShmLoggerTest, OneInstanceAtATime)
{
  ASSERT_FALSE(SHMLogger::isInstantiated());
  SHMLogger::create("shared_test_logger");
  EXPECT_TRUE(SHMLogger::isInstantiated());
  EXPECT_THROW(SHMLogger::create("shared_test_logger_2"), std::runtime_error);
  EXPECT_THROW(SHMLogger::open("shared_test_logger"), std::runtime_error);

  // the user has rights of their own on it, not only as an administrator
  PWSTR data = nullptr;
  ASSERT_EQ(S_OK, ::SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &data));
  const std::wstring queue = std::wstring(data) + L"\\USVFS\\__shm_sink_shared_test_logger";
  ::CoTaskMemFree(data);
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  PACL access                     = nullptr;
  ASSERT_EQ(static_cast<DWORD>(ERROR_SUCCESS),
            ::GetNamedSecurityInfoW(queue.c_str(), SE_FILE_OBJECT,
                                    DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                    &access, nullptr, &descriptor));
  HANDLE token = nullptr;
  ASSERT_TRUE(::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token));
  alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
  DWORD size = 0;
  ASSERT_TRUE(::GetTokenInformation(token, TokenUser, user, sizeof(user), &size));
  ::CloseHandle(token);
  bool full = false;
  for (DWORD i = 0; i < access->AceCount; ++i) {
    ACCESS_ALLOWED_ACE* ace = nullptr;
    ASSERT_TRUE(::GetAce(access, i, reinterpret_cast<void**>(&ace)));
    full = full || (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
                    ace->Mask == FILE_ALL_ACCESS &&
                    ::EqualSid(&ace->SidStart, reinterpret_cast<TOKEN_USER*>(user)->User.Sid));
  }
  EXPECT_TRUE(full);
  ::LocalFree(descriptor);

  // a sink that sends to it, and reading what it sent
  auto sink = spdlog::create<usvfs::sinks::shm_sink>("shm_sink_test", "shared_test_logger");
  sink->info("a message through the queue");
  sink->info(std::string(600, 'a') + "\nand a second line\r\nand a third");
  sink->flush();
  char buffer[SHMLogger::MESSAGE_SIZE] = {};
  EXPECT_TRUE(SHMLogger::instance().tryGet(buffer, sizeof(buffer)));
  EXPECT_NE(std::string::npos, std::string(buffer).find("a message"));
  int lines = 0;  // the long one arrives as the lines it was made of
  while (SHMLogger::instance().tryGet(buffer, sizeof(buffer)))
    ++lines;
  EXPECT_GE(lines, 3);
  EXPECT_FALSE(SHMLogger::instance().tryGet(buffer, sizeof(buffer)));
  spdlog::drop("shm_sink_test");

  SHMLogger::free();
  EXPECT_FALSE(SHMLogger::isInstantiated());
  SHMLogger::free();  // nothing left to free
}

TEST(WildcardMoreTest, SeparatorsAndEnds)
{
  // narrow: ? and * never match a separator, * can stop at one and go on after it
  EXPECT_FALSE(wildcard::Match("a\\c", "a?c"));
  EXPECT_FALSE(wildcard::Match("a/c", "a?c"));
  EXPECT_FALSE(wildcard::Match("a\\c", "a>c"));
  EXPECT_FALSE(wildcard::Match("abc", "a?c?"));
  EXPECT_TRUE(wildcard::Match("a\\c", "a*\\c"));
  EXPECT_TRUE(wildcard::Match("a/c", "a</c"));
  EXPECT_FALSE(wildcard::Match("abc", "ab"));
  EXPECT_FALSE(wildcard::Match("ab", "abc"));
  EXPECT_FALSE(wildcard::Match("abc", "x*"));
  EXPECT_TRUE(wildcard::Match("", "*"));
  EXPECT_TRUE(wildcard::Match("abc", "ab<"));
  EXPECT_TRUE(wildcard::Match("abc", "A?C"));  // case does not matter
  // a leading dot is skipped, a trailing .* is dropped
  EXPECT_TRUE(wildcard::Match(".hidden", "hidden"));
  EXPECT_TRUE(wildcard::Match("name", "name.*"));
  EXPECT_FALSE(wildcard::Match("name.txt", "other.*"));
  EXPECT_NE(nullptr, wildcard::PartialMatch(".hidden", "hid*"));
  EXPECT_NE(nullptr, wildcard::PartialMatch("name.ext", "name.*"));
  EXPECT_NE(nullptr, wildcard::PartialMatch("name.ext", "na*.*"));
  EXPECT_EQ(nullptr, wildcard::PartialMatch("name", "zzz"));
  EXPECT_EQ(nullptr, wildcard::PartialMatch("name", "zzz.*"));

  // wide
  EXPECT_FALSE(wildcard::Match(L"ab", L"ab?"));
  EXPECT_FALSE(wildcard::Match(L"ab", L"abc"));
  EXPECT_TRUE(wildcard::Match(L"abc", L"A>C"));
  EXPECT_TRUE(wildcard::Match(L"abc", L"a<"));
  EXPECT_TRUE(wildcard::Match(L".hidden", L"hidden"));
  EXPECT_TRUE(wildcard::Match(L"name", L"name.*"));
  EXPECT_FALSE(wildcard::Match(L"name.txt", L"other.*"));
  EXPECT_FALSE(wildcard::Match(L"abc", L"x*"));
}

TEST(SharedHelpersTest, StringsAndPaths)
{
  // a terminating zero inside the length is cut off, both ways
  EXPECT_EQ("abc", string_cast<std::string>(L"abc", CodePage::UTF8, 4));
  EXPECT_EQ("abc", string_cast<std::string>(L"abc", CodePage::LOCAL, 4));
  EXPECT_EQ(L"abc", string_cast<std::wstring>("abc", CodePage::UTF8, 4));
  EXPECT_EQ(L"abc", string_cast<std::wstring>("abc", CodePage::LATIN1, 4));
  EXPECT_EQ(L"", string_cast<std::wstring>("", CodePage::UTF8));
  EXPECT_THROW(string_cast<std::string>(L"x", static_cast<CodePage>(99)),
               std::runtime_error);

  // the lexical normalization of a rooted name without a drive, and of a bare server
  EXPECT_EQ(L"\\Games\\Data", normalizePathLexically(L"\\Games\\x\\..\\Data"));
  EXPECT_EQ(L"\\\\server\\", normalizePathLexically(L"\\\\server"));

  // names handed to the native calls
  usvfs::UnicodeString text(std::wstring(L"abc"));
  EXPECT_EQ(3u, text.size());
  text = std::wstring(L"abcdef");
  EXPECT_EQ(6u, text.size());
  usvfs::UnicodeString part(L"abcdef", 3);
  EXPECT_EQ(3u, part.size());
  UNICODE_STRING tail{8, 8, const_cast<PWSTR>(L"tail")};
  part.appendPath(&tail);
  EXPECT_EQ(L"abc\\tail", std::wstring(static_cast<LPCWSTR>(part)));

  // the logger asked for before there is one
  EXPECT_THROW(SHMLogger::instance(), std::runtime_error);
}

// ---- winapi.h / winapi.cpp: the small wrappers usvfs builds on

TEST(WinApiTest, PathsAndModules)
{
  EXPECT_FALSE(::winapi::wide::getModuleFileName(nullptr).empty());
  EXPECT_FALSE(::winapi::ansi::getModuleFileName(nullptr).empty());
  // a module of another process: this one, through its handle
  EXPECT_FALSE(
      ::winapi::wide::getModuleFileName(nullptr, GetCurrentProcess()).empty());
  // a bad module
  EXPECT_THROW(::winapi::wide::getModuleFileName(reinterpret_cast<HMODULE>(8)),
               std::exception);

  EXPECT_FALSE(::winapi::wide::getCurrentDirectory().empty());
  EXPECT_FALSE(::winapi::ansi::getCurrentDirectory().empty());

  auto full = ::winapi::wide::getFullPathName(L"some\\file.txt");
  EXPECT_EQ(L"file.txt", full.second);
  auto fullA = ::winapi::ansi::getFullPathName("some\\file.txt");
  EXPECT_EQ("file.txt", fullA.second);
  // a path longer than the first buffer
  const std::wstring longName = L"C:\\" + std::wstring(300, L'a') + L"\\f.txt";
  EXPECT_EQ(L"f.txt", ::winapi::wide::getFullPathName(longName.c_str()).second);
  const std::string longNameA = "C:\\" + std::string(200, 'a') + "\\f.txt";
  EXPECT_EQ("f.txt", ::winapi::ansi::getFullPathName(longNameA.c_str()).second);
  // nothing to resolve
  EXPECT_TRUE(::winapi::wide::getFullPathName(L"").second.empty());
  EXPECT_TRUE(::winapi::ansi::getFullPathName("").second.empty());

  EXPECT_FALSE(::winapi::wide::getKnownFolderPath(FOLDERID_Windows).empty());
}

TEST(WinApiTest, SectionsAndVersion)
{
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  auto range    = ::winapi::ex::getSectionRange(ntdll);
  EXPECT_LT(range.first, range.second);
  EXPECT_THROW(::winapi::ex::getSectionRange(nullptr), std::runtime_error);
  // an address inside a module: its name; one that is in none
  EXPECT_FALSE(::winapi::ex::wide::getSectionName(
                   reinterpret_cast<PVOID>(&GetModuleHandleW)).empty());
  EXPECT_FALSE(::winapi::ex::wide::getSectionName(
                   reinterpret_cast<PVOID>(&GetModuleHandleW), GetCurrentProcess())
                   .empty());
  ::winapi::ex::wide::getSectionName(reinterpret_cast<PVOID>(8));

  auto version = ::winapi::ex::getOSVersion();
  EXPECT_GE(version.major, 10u);
  EXPECT_FALSE(::winapi::ex::wide::getWindowsBuildLab(false).empty());
  ::winapi::ex::wide::getWindowsBuildLab(true);
}

// a Windows whose registry lacks the key or the value of the build's name (the
// machine's registry is a key of the test's own for these calls)
TEST(WinApiTest, BuildLabWithoutItsKeyOrValue)
{
  const wchar_t* root = L"Software\\usvfs_shared_test_machine";
  ::RegDeleteTreeW(HKEY_CURRENT_USER, root);
  HKEY machine = nullptr, current = nullptr;
  ASSERT_EQ(ERROR_SUCCESS,
            ::RegCreateKeyExW(HKEY_CURRENT_USER, root, 0, nullptr,
                              REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &machine,
                              nullptr));
  ASSERT_EQ(ERROR_SUCCESS, ::RegOverridePredefKey(HKEY_LOCAL_MACHINE, machine));
  const std::wstring noKey = ::winapi::ex::wide::getWindowsBuildLab(false);
  const LSTATUS made       = ::RegCreateKeyExW(
      machine, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, nullptr,
      REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &current, nullptr);
  const std::wstring noValue = ::winapi::ex::wide::getWindowsBuildLab(false);
  const std::wstring noEx    = ::winapi::ex::wide::getWindowsBuildLab(true);
  ::RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr);
  if (current != nullptr) {
    ::RegCloseKey(current);
  }
  ::RegCloseKey(machine);
  ::RegDeleteTreeW(HKEY_CURRENT_USER, root);

  EXPECT_EQ(ERROR_SUCCESS, made);
  EXPECT_EQ(L"Opening HKLM Windows NT\\CurrentVersion failed?!", noKey);
  EXPECT_EQ(L"BuildLab reg value not found?!", noValue);
  EXPECT_EQ(L"BuildLabEx reg value not found?!", noEx);
}

TEST(WinApiTest, Strings)
{
  EXPECT_FALSE(::winapi::ex::wide::errorString().empty());
  EXPECT_FALSE(::winapi::ex::wide::errorString(ERROR_FILE_NOT_FOUND).empty());
  EXPECT_FALSE(::winapi::ex::ansi::errorString().empty());
  EXPECT_FALSE(::winapi::ex::ansi::errorString(ERROR_ACCESS_DENIED).empty());
  // a code with no message at all
  ::winapi::ex::wide::errorString(0x7fffff00);
  ::winapi::ex::ansi::errorString(0x7fffff00);

  FILETIME t{};
  GetSystemTimeAsFileTime(&t);
  EXPECT_FALSE(::winapi::ex::wide::toString(t).empty());
  EXPECT_FALSE(::winapi::ex::ansi::toString(t).empty());
  FILETIME bad{0xffffffff, 0xffffffff};
  ::winapi::ex::wide::toString(bad);
  ::winapi::ex::ansi::toString(bad);

  EXPECT_STREQ("file.txt", ::winapi::ex::ansi::GetBaseName("C:\\dir\\file.txt"));
  EXPECT_STREQ("file.txt", ::winapi::ex::ansi::GetBaseName("C:/dir/file.txt"));
  EXPECT_STREQ("file.txt", ::winapi::ex::ansi::GetBaseName("file.txt"));
  EXPECT_STREQ(L"file.txt", ::winapi::ex::wide::GetBaseName(L"C:\\dir\\file.txt"));
  EXPECT_STREQ(L"file.txt", ::winapi::ex::wide::GetBaseName(L"C:/dir/file.txt"));
  EXPECT_STREQ(L"file.txt", ::winapi::ex::wide::GetBaseName(L"file.txt"));
  // nothing in it: given back as it is
  EXPECT_STREQ(L"", ::winapi::ex::wide::GetBaseName(L""));
  EXPECT_EQ(nullptr, ::winapi::ex::wide::GetBaseName(static_cast<LPCWSTR>(nullptr)));
  wchar_t mutablePath[] = L"C:\\dir\\file.txt";
  EXPECT_STREQ(L"file.txt", ::winapi::ex::wide::GetBaseName(mutablePath));
}

TEST(WinApiTest, Files)
{
  const auto dir = std::filesystem::temp_directory_path() / "usvfs-winapi-test";
  std::filesystem::remove_all(dir);

  // createPath: nested, again (exists), over a file, a name that can't exist
  EXPECT_TRUE(::winapi::ex::wide::createPath((dir / "a" / "b" / "c").c_str()));
  EXPECT_FALSE(::winapi::ex::wide::createPath((dir / "a" / "b").c_str()));  // exists: false
  {
    std::ofstream(dir / "file.txt") << "x";
  }
  EXPECT_THROW(::winapi::ex::wide::createPath((dir / "file.txt" / "sub").c_str()), std::exception);
  EXPECT_ANY_THROW(::winapi::ex::wide::createPath(L"?:\\*<>"));
  EXPECT_THROW(::winapi::ex::wide::createPath(L"C:\\"), std::exception);
  // names that can't be looked up, or can't be created
  EXPECT_ANY_THROW(::winapi::ex::wide::createPath((dir / "bad|name").c_str()));
  try {
    ::winapi::ex::wide::createPath((dir / std::wstring(300, L'n')).c_str());
  } catch (const std::exception&) {
  }
  EXPECT_THROW(::winapi::ex::wide::createPath((dir / "file.txt").c_str()), std::exception);

  bool isDirectory = false;
  EXPECT_TRUE(::winapi::ex::wide::fileExists((dir / "file.txt").c_str(), &isDirectory));
  EXPECT_FALSE(isDirectory);
  EXPECT_TRUE(::winapi::ex::wide::fileExists((dir / "a").c_str(), &isDirectory));
  EXPECT_TRUE(isDirectory);
  EXPECT_TRUE(::winapi::ex::wide::fileExists((dir / "a").c_str()));
  EXPECT_FALSE(::winapi::ex::wide::fileExists((dir / "nope").c_str(), &isDirectory));

  auto found = ::winapi::ex::wide::quickFindFiles(dir.c_str(), L"*");
  EXPECT_EQ(4u, found.size());  // ., .., a, file.txt
  EXPECT_EQ(1u, ::winapi::ex::wide::quickFindFiles(dir.c_str(), L"file*").size());
  EXPECT_TRUE(::winapi::ex::wide::quickFindFiles(dir.c_str(), L"zzz*").empty());
  EXPECT_TRUE(::winapi::ex::wide::quickFindFiles((dir / "nope").c_str(), L"*").empty());

  // named-parameter file opening, wide and ANSI
  HANDLE h = ::winapi::wide::createFile((dir / "w.txt").wstring())
                 .createAlways()
                 .access(GENERIC_WRITE)
                 .share(FILE_SHARE_READ)();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  CloseHandle(h);
  h = ::winapi::wide::createFile((dir / "w.txt").wstring())();  // CREATE_NEW: exists
  EXPECT_EQ(INVALID_HANDLE_VALUE, h);
  h = ::winapi::wide::openFile((dir / "w.txt").wstring())
          .access(GENERIC_READ)
          .share(FILE_SHARE_READ | FILE_SHARE_WRITE)
          .openAlways()
          .security(nullptr)
          .templateFile(nullptr)();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  CloseHandle(h);
  h = ::winapi::ansi::createFile((dir / "x.txt").string()).createAlways()();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  CloseHandle(h);
  h = ::winapi::ansi::openFile((dir / "x.txt").string()).access(GENERIC_READ)();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  CloseHandle(h);

  std::filesystem::remove_all(dir);
}

TEST(WinApiTest, Processes)
{
  const std::wstring cmd  = L"C:\\Windows\\System32\\cmd.exe";
  const std::string cmdA  = "C:\\Windows\\System32\\cmd.exe";

  // a name that is too long
  EXPECT_THROW(::winapi::wide::createProcess(std::wstring(300, L'a')),
               ::winapi::parameter_error);

  // wide: arguments, working directory, the output of the child through a pipe
  {
    auto result = ::winapi::wide::createProcess(cmd)
                      .argument(L"/c")
                      .arg(L"echo hello")
                      .workingDirectory(L"C:\\Windows")
                      .inheritHandles()
                      .stdoutPipe()();
    ASSERT_TRUE(result.valid);
    WaitForSingleObject(result.processInfo.hProcess, 30000);
    std::vector<uint8_t> buffer(256);
    bool eof     = false;
    size_t count = result.readStdout(buffer, eof);
    EXPECT_GE(count, 5u);
    // the output ends: the parent's copy of the write end is closed
    for (int i = 0; i < 10 && !eof; ++i) {
      result.readStdout(buffer, eof);
    }
    EXPECT_TRUE(eof);

    // a builder moved into another one keeps the arguments
    ::winapi::wide::createProcess moved(
        std::move(::winapi::wide::createProcess(cmd).arg(L"/c").arg(L"exit 0")));
    auto again = moved();
    EXPECT_TRUE(again.valid);
    WaitForSingleObject(again.processInfo.hProcess, 30000);
  }

  // ANSI, with a list of arguments and the attributes, started suspended
  {
    std::vector<std::string> args{"/c", "exit", "0"};
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, FALSE};
    auto result = ::winapi::ansi::createProcess(cmdA)
                      .arguments(args.begin(), args.end())
                      .workingDirectory("C:\\Windows")
                      .processAttributes(&sa)
                      .threadAttributes(&sa)
                      .suspended()();
    ASSERT_TRUE(result.valid);
    ResumeThread(result.processInfo.hThread);
    WaitForSingleObject(result.processInfo.hProcess, 30000);

    // moved into another result, which then owns the handles
    ::winapi::process::Result moved(std::move(result));
    EXPECT_TRUE(moved.valid);
    EXPECT_FALSE(result.valid);
    // no pipe: nothing to read
    std::vector<uint8_t> buffer(16);
    bool eof = false;
    EXPECT_EQ(0u, moved.readStdout(buffer, eof));
    EXPECT_TRUE(eof);
  }

  // a program that does not exist: invalid, with the error
  {
    auto result = ::winapi::wide::createProcess(L"C:\\no\\such\\program.exe")();
    EXPECT_FALSE(result.valid);
    EXPECT_NE(static_cast<DWORD>(NOERROR), result.errorCode);
  }
}

// a container whose block another one replaced finds the new block when it is read or
// asked to reserve room
TEST(DirectoryTreeTest, AnOutdatedContainerFollows)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  ContainerType reader(g_SHMName, 64 * 1024);
  ContainerType reserver(g_SHMName, 64 * 1024);
  ASSERT_NE(nullptr, tree.addFile(R"(C:\kept)", 3));
  ASSERT_TRUE(tree.reserve(256 * 1024));
  const ContainerType& constReader = reader;
  EXPECT_NE(nullptr, constReader.get());
  EXPECT_EQ(tree.shmName(), reader.shmName());
  EXPECT_FALSE(reserver.reserve(1024));
  EXPECT_EQ(tree.shmName(), reserver.shmName());
}

// directories added one by one until the block is full move the tree to a bigger one,
// by path and below a cursor
TEST(DirectoryTreeTest, DirectoriesGrowTheTree)
{
  shared_memory_object::remove(g_SHMName);
  ContainerType tree(g_SHMName, 64 * 1024);
  const std::string first = tree.shmName();
  for (int i = 0; i < 2000; ++i) {
    ASSERT_NE(nullptr, tree.addDirectory(R"(C:\by-path\d)" + std::to_string(i), i));
  }
  EXPECT_NE(first, tree.shmName());

  const std::string second = tree.shmName();
  ContainerType::DirectoryCursor parent;
  parent.path = R"(C:\by-cursor)";
  for (int i = 0; i < 20000; ++i) {
    ContainerType::DirectoryCursor child;
    ASSERT_TRUE(tree.addDirectoryIn(parent, "d" + std::to_string(i), i, 0, true, child));
  }
  EXPECT_NE(second, tree.shmName());
  EXPECT_EQ(1999, tree->findNode(R"(C:\by-path\d1999)")->data());
  EXPECT_EQ(19999, tree->findNode(R"(C:\by-cursor\d19999)")->data());
}

TEST(WildcardTest, SeparatorsAndPartialPatterns)
{
  // the * cannot take the separator, and nothing else fits there
  EXPECT_FALSE(wildcard::Match("a/b", "*x"));
  // the name ends before the pattern before the dropped .* does
  const char* pattern = "ab.*";
  const char* rest    = wildcard::PartialMatch("a", pattern);
  ASSERT_NE(nullptr, rest);
  EXPECT_EQ(pattern + 1, rest);
}

TEST(WinApiTest, ModuleNameOfAProcessThatHasNoneYet)
{
  // a program that ended before it ran: Windows can't read its modules any more
  // The program is of the other bitness than this test, which is what the answer
  // then says.
#ifdef _WIN64
  wchar_t system[MAX_PATH];
  ASSERT_NE(0u, ::GetSystemWow64DirectoryW(system, MAX_PATH));
  std::wstring command              = std::wstring(system) + L"\\cmd.exe";
  const wchar_t* const otherBitness = L"unknown (32-bit process)";
#else
  // "Sysnative" is the 64-bit system folder as a 32-bit program reaches it
  wchar_t windows[MAX_PATH];
  ASSERT_NE(0u, ::GetWindowsDirectoryW(windows, MAX_PATH));
  std::wstring command              = std::wstring(windows) + L"\\Sysnative\\cmd.exe";
  const wchar_t* const otherBitness = L"unknown (64-bit process)";
#endif
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  ASSERT_TRUE(::CreateProcessW(command.c_str(), nullptr, nullptr, nullptr, FALSE,
                               CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr,
                               &startup, &process));
  ::TerminateProcess(process.hProcess, 0);
  ::WaitForSingleObject(process.hProcess, 10000);
  const std::wstring name = ::winapi::wide::getModuleFileName(
      reinterpret_cast<HMODULE>(0x10000), process.hProcess);
  ::CloseHandle(process.hThread);
  ::CloseHandle(process.hProcess);
  EXPECT_EQ(otherBitness, name);
}

TEST(WinApiTest, SectionRangeOfAModuleWithoutCode)
{
  // the headers of a module with two sections, neither of them .text
  struct Image
  {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS nt;
    IMAGE_SECTION_HEADER sections[2];
  } image{};
  image.dos.e_lfanew                       = offsetof(Image, nt);
  image.nt.FileHeader.NumberOfSections     = 2;
  std::memcpy(image.sections[0].Name, ".rdata", 6);
  image.sections[0].VirtualAddress   = 0x2000;
  image.sections[0].Misc.VirtualSize = 0x100;
  std::memcpy(image.sections[1].Name, ".data", 5);
  image.sections[1].VirtualAddress   = 0x1000;
  image.sections[1].Misc.VirtualSize = 0x2000;
  const auto range = ::winapi::ex::getSectionRange(reinterpret_cast<HMODULE>(&image));
  const auto base  = reinterpret_cast<uintptr_t>(&image);
  // from the lowest section to the end of the highest
  EXPECT_EQ(base + 0x1000, range.first);
  EXPECT_EQ(base + 0x3000, range.second);
}

// what one process adds after another one moved the tree to a bigger block goes to the
// new block, not to the abandoned one
TEST(DirectoryTreeTest, AddingAfterAnotherProcessMovedTheTree)
{
  ContainerType first("treetest_moved", 64 * 1024);
  ContainerType second(first.shmName(), 64 * 1024);
  const std::string block = first.shmName();
  for (int i = 0; first.shmName() == block && i < 100000; ++i) {
    first.addFile(LR"(C:\grow\)" + std::to_wstring(i), i);
  }
  ASSERT_NE(block, first.shmName());
  ASSERT_EQ(block, second.shmName());
  second.addFile(LR"(C:\late\file)", 7);
  EXPECT_EQ(first.shmName(), second.shmName());
  EXPECT_NE(nullptr, first->findNode(LR"(C:\late\file)").get());

  const std::string next = first.shmName();
  for (int i = 0; first.shmName() == next && i < 100000; ++i) {
    first.addFile(LR"(C:\more\)" + std::to_wstring(i), i);
  }
  second.addDirectory(LR"(C:\late\folder)", 8);
  EXPECT_NE(nullptr, first->findNode(LR"(C:\late\folder)").get());
}

int main(int argc, char** argv)
{
  auto logger = spdlog::stdout_logger_mt("usvfs");
  logger->set_level(spdlog::level::warn);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
