#include <boost/interprocess/containers/string.hpp>
#include <boost/interprocess/shared_memory_object.hpp>
#include <boost/predef.h>
#include <gtest/gtest.h>
#include <shared_memory.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <wildcard.h>
#include <windows_sane.h>

#define PRIVATE public
#include <directory_tree.h>
#undef PRIVATE

#include <tree_container.h>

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

int main(int argc, char** argv)
{
  auto logger = spdlog::stdout_logger_mt("usvfs");
  logger->set_level(spdlog::level::warn);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
