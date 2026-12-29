#pragma once

#include <pathnormalize.h>

#include "hookcallcontext.h"
#include "hookcontext.h"
#include "stringcast.h"

namespace usvfs
{

// returns true iff the path exists (checks only real paths)
static inline bool pathExists(LPCWSTR fileName)
{
  FunctionGroupLock lock(MutExHookGroup::FILE_ATTRIBUTES);
  DWORD attrib = GetFileAttributesW(fileName);
  return attrib != INVALID_FILE_ATTRIBUTES;
}

// returns true iff the path exists and is a file (checks only real paths)
static inline bool pathIsFile(LPCWSTR fileName)
{
  FunctionGroupLock lock(MutExHookGroup::FILE_ATTRIBUTES);
  DWORD attrib = GetFileAttributesW(fileName);
  return attrib != INVALID_FILE_ATTRIBUTES && (attrib & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

// returns true iff the path exists and is a file (checks only real paths)
static inline bool pathIsDirectory(LPCWSTR fileName)
{
  FunctionGroupLock lock(MutExHookGroup::FILE_ATTRIBUTES);
  DWORD attrib = GetFileAttributesW(fileName);
  return attrib != INVALID_FILE_ATTRIBUTES && (attrib & FILE_ATTRIBUTE_DIRECTORY);
}

// returns true iff the path does not exist but it parent directory does (checks only
// real paths)
static inline bool pathDirectlyAvailable(LPCWSTR pathName)
{
  FunctionGroupLock lock(MutExHookGroup::FILE_ATTRIBUTES);
  DWORD attrib = GetFileAttributesW(pathName);
  return attrib == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

// `path` with the 8.3 short names of its folders on disk given as their long names
// (C:\PROGRA~2\x for C:\Program Files (x86)\x), up to its last component with a `~` in
// it (what follows needn't exist: a file only the mods have); empty when there is no
// `~` or Windows expands nothing. The redirection tree has the long names, so a path
// with a short one missed it (usvfs issue 105: a program that loads its modules through
// the short name of its folder, as those made with Nuitka do, couldn't start). Only
// for a lookup that failed: no other path pays for it
static inline std::wstring withLongNames(const std::wstring& path)
{
  const std::size_t tilde = path.rfind(L'~');
  if (tilde == std::wstring::npos) {
    return {};
  }
  const std::size_t end   = path.find_first_of(L"\\/", tilde);
  const std::wstring head = path.substr(0, end);
  // the folders on disk, which none of the hooks the lookup calls reroutes
  FunctionGroupLock onDisk(MutExHookGroup::ALL_GROUPS);
  const DWORD size = ::GetLongPathNameW(head.c_str(), nullptr, 0);
  if (size == 0) {
    return {};
  }
  std::wstring longHead(size, L'\0');
  const DWORD written = ::GetLongPathNameW(head.c_str(), longHead.data(), size);
  if (written == 0 || written >= size) {
    return {};  // cov-exclude: the folders were renamed between the two calls
  }
  longHead.resize(written);
  if (longHead == head) {
    return {};
  }
  return end == std::wstring::npos ? longHead : longHead + path.substr(end);
}

class MapTracker
{
public:
  std::wstring lookup(const std::wstring& fromPath) const
  {
    if (!fromPath.empty()) {
      std::shared_lock<std::shared_mutex> lock(m_mutex);
      auto find = m_map.find(fromPath);
      if (find != m_map.end())
        return find->second;
    }
    return std::wstring();
  }

  bool contains(const std::wstring& fromPath) const
  {
    if (!fromPath.empty()) {
      std::shared_lock<std::shared_mutex> lock(m_mutex);
      auto find = m_map.find(fromPath);
      if (find != m_map.end())
        return true;
    }
    return false;
  }

  void insert(const std::wstring& fromPath, const std::wstring& toPath)
  {
    if (fromPath.empty())
      return;
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    m_map[fromPath] = toPath;
  }

  bool erase(const std::wstring& fromPath)
  {
    if (fromPath.empty())
      return false;
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    return m_map.erase(fromPath);
  }

private:
  mutable std::shared_mutex m_mutex;
  std::unordered_map<std::wstring, std::wstring> m_map;
};

extern MapTracker k32DeleteTracker;
extern MapTracker k32FakeDirTracker;

class RerouteW
{
  std::wstring m_Buffer{};
  std::wstring m_RealPath{};
  bool m_Rerouted{false};
  LPCWSTR m_FileName{nullptr};
  bool m_PathCreated{false};
  bool m_NewReroute{false};

  // the path is a file in the tree. No node is kept: the tree may move to another
  // shared memory block while the object lives, which unmaps the one it was in
  bool m_FoundFile{false};

public:
  RerouteW() = default;

  RerouteW(RerouteW&& reference)
      : m_Buffer(std::move(reference.m_Buffer)),
        m_RealPath(std::move(reference.m_RealPath)), m_Rerouted(reference.m_Rerouted),
        m_PathCreated(reference.m_PathCreated), m_NewReroute(reference.m_NewReroute),
        m_FoundFile(reference.m_FoundFile)
  {
    m_FileName           = reference.m_FileName != nullptr ? m_Buffer.c_str() : nullptr;
    reference.m_FileName = nullptr;
  }

  RerouteW& operator=(RerouteW&& reference)
  {
    m_Buffer      = std::move(reference.m_Buffer);
    m_RealPath    = std::move(reference.m_RealPath);
    m_Rerouted    = reference.m_Rerouted;
    m_PathCreated = reference.m_PathCreated;
    m_NewReroute  = reference.m_NewReroute;
    m_FileName    = reference.m_FileName != nullptr ? m_Buffer.c_str() : nullptr;
    m_FoundFile   = reference.m_FoundFile;
    return *this;
  }

  RerouteW(const RerouteW& reference)  = delete;
  RerouteW& operator=(const RerouteW&) = delete;

  LPCWSTR fileName() const { return m_FileName; }

  const std::wstring& buffer() const { return m_Buffer; }

  bool wasRerouted() const { return m_Rerouted; }

  bool newReroute() const { return m_NewReroute; }

  /// whether the path was found in the tree as a file rather than a directory
  bool foundFileNode() const { return m_FoundFile; }

  void insertMapping(const HookContext::Ptr& context, bool directory = false)
  {
    if (directory) {
      addDirectoryMapping(context, m_RealPath, m_FileName);

      // In case we have just created a "fake" directory, it is no longer fake and need
      // to remove it and all its parent folders from the fake map:
      std::wstring dir = m_FileName;
      while (k32FakeDirTracker.erase(dir))
        dir = fs::path(dir).parent_path().wstring();
    } else {
      // if (m_PathCreated)
      // addDirectoryMapping(context, fs::path(m_RealPath).parent_path(),
      // fs::path(m_FileName).parent_path());

      spdlog::get("hooks")->info(
          "mapping file in vfs: {}, {}",
          shared::string_cast<std::string>(m_RealPath, shared::CodePage::UTF8),
          shared::string_cast<std::string>(m_FileName, shared::CodePage::UTF8));
      context->redirectionTable().addFile(
          m_RealPath, RedirectionDataLocal(shared::string_cast<std::string>(
                          m_FileName, shared::CodePage::UTF8)));

      k32DeleteTracker.erase(m_RealPath);
    }
  }

  void removeMapping(const HookContext::ConstPtr& readContext, bool directory = false)
  {
    bool addToDelete     = false;
    bool dontAddToDelete = false;

    // We need to track deleted files even if they were not rerouted (i.e. files deleted
    // from the real folder which there is a virtualized mapped folder on top of it).
    // Since we don't want to add, *every* file which is deleted we check this:
    bool found = wasRerouted();
    if (!found) {
      FindCreateTarget visitor;
      RedirectionTree::VisitorFunction visitorWrapper =
          [&](const RedirectionTree::NodePtrT& node) {
            visitor(node);
          };
      readContext->redirectionTable()->visitPath(m_RealPath, visitorWrapper);
      if (visitor.target.get())
        found = true;
    }
    if (found)
      addToDelete = true;

    if (wasRerouted()) {
      const auto node = readContext->redirectionTable()->findNodeUtf8(
          shared::string_cast<std::string>(m_RealPath, shared::CodePage::UTF8));
      if (node.get())
        node->removeFromTree();
      else
        spdlog::get("usvfs")->warn("Node not removed: {}",
                                   shared::string_cast<std::string>(m_FileName));

      if (!directory) {
        // check if this file was the last file inside a "fake" directory then remove it
        // and possibly also its fake empty parent folders:
        std::wstring parent = m_FileName;
        while (true) {
          parent = fs::path(parent).parent_path().wstring();
          if (k32FakeDirTracker.contains(parent)) {
            dontAddToDelete = true;
            if (RemoveDirectoryW(parent.c_str())) {
              k32FakeDirTracker.erase(parent);
              spdlog::get("usvfs")->info("removed empty fake directory: {}",
                                         shared::string_cast<std::string>(parent));
            } else if (GetLastError() != ERROR_DIR_NOT_EMPTY) {
              auto error = GetLastError();
              spdlog::get("usvfs")->warn("removing fake directory failed: {}, error={}",
                                         shared::string_cast<std::string>(parent),
                                         error);
              break;
            }
          } else
            break;
        }
      }
    }
    if (addToDelete && !dontAddToDelete) {
      k32DeleteTracker.insert(m_RealPath, m_FileName);
    }
  }

  static bool createFakePath(fs::path path, LPSECURITY_ATTRIBUTES securityAttributes)
  {
    // sanity and guaranteed recursion end:
    if (!path.has_relative_path())
      throw shared::windows_error(
          "createFakePath() refusing to create non-existing top level path: " +
          path.string());

    DWORD attr = GetFileAttributesW(path.c_str());
    DWORD err  = GetLastError();
    if (attr != INVALID_FILE_ATTRIBUTES) {
      if (attr & FILE_ATTRIBUTE_DIRECTORY)
        return false;  // if directory already exists all is good
      else
        throw shared::windows_error("createFakePath() called on a file: " +
                                    path.string());
    }
    if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
      throw shared::windows_error(
          "createFakePath() GetFileAttributesW failed on: " + path.string(), err);

    if (err != ERROR_FILE_NOT_FOUND)  // ERROR_FILE_NOT_FOUND means parent directory
                                      // already exists
      createFakePath(
          path.parent_path(),
          securityAttributes);  // otherwise create parent directory (recursively)

    BOOL res = CreateDirectoryW(path.c_str(), securityAttributes);
    if (res)
      k32FakeDirTracker.insert(path.wstring(), std::wstring());
    else {
      err = GetLastError();
      throw shared::windows_error(
          "createFakePath() CreateDirectoryW failed on: " + path.string(), err);
    }
    return true;
  }

  static bool addDirectoryMapping(const HookContext::Ptr& context,
                                  const fs::path& originalPath,
                                  const fs::path& reroutedPath)
  {
    if (originalPath.empty() || reroutedPath.empty()) {
      spdlog::get("hooks")->error("RerouteW::addDirectoryMapping failed: {}, {}",
                                  shared::string_cast<std::string>(
                                      originalPath.wstring(), shared::CodePage::UTF8)
                                      .c_str(),
                                  shared::string_cast<std::string>(
                                      reroutedPath.wstring(), shared::CodePage::UTF8)
                                      .c_str());
      return false;
    }

    // the node is gone again before anything is added, which may move the tree
    const auto parentMapped = [&] {
      const auto parent =
          context->redirectionTable()->findNode(originalPath.parent_path());
      return parent.get() && !parent->data().linkTarget.empty();
    };
    if (!parentMapped()) {
      if (!addDirectoryMapping(context, originalPath.parent_path(),
                               reroutedPath.parent_path())) {
        spdlog::get("hooks")->error("RerouteW::addDirectoryMapping failed: {}, {}",
                                    shared::string_cast<std::string>(
                                        originalPath.wstring(), shared::CodePage::UTF8)
                                        .c_str(),
                                    shared::string_cast<std::string>(
                                        reroutedPath.wstring(), shared::CodePage::UTF8)
                                        .c_str());
        return false;
      }
    }

    std::string reroutedU8 = shared::string_cast<std::string>(reroutedPath.wstring(),
                                                              shared::CodePage::UTF8);
    if (reroutedU8.empty() || reroutedU8[reroutedU8.size() - 1] != '\\')
      reroutedU8 += "\\";

    spdlog::get("hooks")->info("mapping directory in vfs: {}, {}",
                               shared::string_cast<std::string>(originalPath.wstring(),
                                                                shared::CodePage::UTF8),
                               reroutedU8.c_str());

    context->redirectionTable().addDirectory(
        originalPath, RedirectionDataLocal(reroutedU8),
        shared::FLAG_DIRECTORY | shared::FLAG_CREATETARGET);

    fs::directory_iterator end_itr;

    // cycle through the directory
    for (fs::directory_iterator itr(reroutedPath); itr != end_itr; ++itr) {
      // If it's not a directory, add it to the VFS, if it is recurse into it
      if (is_regular_file(itr->path())) {
        std::string fileReroutedU8 = shared::string_cast<std::string>(
            itr->path().wstring(), shared::CodePage::UTF8);
        spdlog::get("hooks")->info(
            "mapping file in vfs: {}, {}",
            shared::string_cast<std::string>(
                (originalPath / itr->path().filename()).wstring(),
                shared::CodePage::UTF8),
            fileReroutedU8.c_str());
        context->redirectionTable().addFile(
            fs::path(originalPath / itr->path().filename()),
            RedirectionDataLocal(fileReroutedU8));
      } else {
        addDirectoryMapping(context, originalPath / itr->path().filename(),
                            reroutedPath / itr->path().filename());
      }
    }

    return true;
  }

  template <class char_t>
  static bool interestingPathImpl(const char_t* inPath)
  {
    if (!inPath || !inPath[0])
      return false;
    // ignore \\.\ unless its a \\.\?:
    if (inPath[0] == '\\' && inPath[1] == '\\' && inPath[2] == '.' &&
        inPath[3] == '\\' && (!inPath[4] || inPath[5] != ':'))
      return false;
    // ignore L"hid#":
    if ((inPath[0] == 'h' || inPath[0] == 'H') &&
        ((inPath[1] == 'i' || inPath[1] == 'I')) &&
        ((inPath[2] == 'd' || inPath[2] == 'D')) && inPath[3] == '#')
      return false;
    return true;
  }

  static bool interestingPath(const char* inPath)
  {
    return interestingPathImpl(inPath);
  }
  static bool interestingPath(const wchar_t* inPath)
  {
    return interestingPathImpl(inPath);
  }

  // a node the tree maps somewhere: a file with a target, or a directory
  template <class NodePtr>
  static bool mapped(const NodePtr& node)
  {
    return node.get() != nullptr &&
           (!node->data().linkTarget.empty() || node->isDirectory());
  }

  // the path as the tree is looked up: absolute, lexically normal, `\` separators,
  // no trailing separator (see shared::normalizePath())
  static std::wstring normalizePath(const wchar_t* inPath)
  {
    return shared::normalizePath(inPath != nullptr ? inPath : L"");
  }

  // `canonical`, when the caller has it already, is normalizePath(inPath)
  static RerouteW create(const HookContext::ConstPtr& context,
                         const HookCallContext& callContext, const wchar_t* inPath,
                         bool inverse = false, const std::wstring* canonical = nullptr)
  {
    RerouteW result;

    if (interestingPath(inPath) && callContext.active()) {
      if (canonical != nullptr) {
        result.m_RealPath = *canonical;
      } else {
        result.m_RealPath = normalizePath(inPath);
      }

      result.m_Buffer = k32DeleteTracker.lookup(result.m_RealPath);
      bool found      = !result.m_Buffer.empty();
      if (found) {
        spdlog::get("hooks")->info(
            "Rerouting file open to location of deleted file: {}",
            shared::string_cast<std::string>(result.m_Buffer));
        result.m_NewReroute = true;
      } else {
        const RedirectionTreeContainer& table =
            inverse ? context->inverseTable() : context->redirectionTable();
        auto fileNode = table->findNodeUtf8(shared::string_cast<std::string>(
            result.m_RealPath, shared::CodePage::UTF8));
        // not found: maybe because of a short name (see withLongNames())
        if (!mapped(fileNode)) {
          std::wstring longPath = withLongNames(result.m_RealPath);
          if (!longPath.empty()) {
            auto node = table->findNodeUtf8(
                shared::string_cast<std::string>(longPath, shared::CodePage::UTF8));
            if (mapped(node)) {
              fileNode          = node;
              result.m_RealPath = std::move(longPath);
            }
          }
        }

        result.m_FoundFile = fileNode.get() != nullptr && !fileNode->isDirectory();

        if (mapped(fileNode)) {
          if (!fileNode->data().linkTarget.empty()) {
            result.m_Buffer = shared::string_cast<std::wstring>(
                fileNode->data().linkTarget.c_str(), shared::CodePage::UTF8);
          } else {
            result.m_Buffer = fileNode->path().wstring();
          }
          found = true;
        }
      }
      if (found) {
        result.m_Rerouted = true;

        wchar_t inIt                 = inPath[wcslen(inPath) - 1];
        std::wstring::iterator outIt = result.m_Buffer.end() - 1;
        if ((*outIt == L'\\' || *outIt == L'/') && !(inIt == L'\\' || inIt == L'/'))
          result.m_Buffer.erase(outIt);
        std::replace(result.m_Buffer.begin(), result.m_Buffer.end(), L'/', L'\\');
      } else
        result.m_Buffer = inPath;
    } else if (inPath)
      result.m_Buffer = inPath;

    if (inPath)
      result.m_FileName = result.m_Buffer.c_str();
    return result;
  }

  // `underFileResult`, when given, makes a path that would go to a create target but
  // lies under a file (see underFile()) fail instead: it is set to true and nothing is
  // created or rerouted
  static RerouteW createNew(const HookContext::ConstPtr& context,
                            const HookCallContext& callContext, LPCWSTR inPath,
                            bool createPath                          = true,
                            LPSECURITY_ATTRIBUTES securityAttributes = nullptr,
                            bool* underFileResult                    = nullptr)
  {
    RerouteW result;

    if (interestingPath(inPath) && callContext.active()) {
      result.m_RealPath = normalizePath(inPath);
      const fs::path lookupPath(result.m_RealPath);

      result.m_Buffer = k32DeleteTracker.lookup(result.m_RealPath);
      bool found      = !result.m_Buffer.empty();
      if (found)
        spdlog::get("hooks")->info(
            "Rerouting file creation to original location of deleted file: {}",
            shared::string_cast<std::string>(result.m_Buffer));
      else {
        FindCreateTarget visitor;
        RedirectionTree::VisitorFunction visitorWrapper =
            [&](const RedirectionTree::NodePtrT& node) {
              visitor(node);
            };
        context->redirectionTable()->visitPath(lookupPath, visitorWrapper);
        if (visitor.target.get()) {
          // the visitor has found the last (deepest in the directory hierarchy)
          // create-target
          fs::path relativePath =
              shared::make_relative(visitor.target->path(), lookupPath);
          result.m_Buffer =
              (fs::path(visitor.target->data().linkTarget.c_str()) / relativePath)
                  .wstring();
          found = true;
        }
      }

      if (found && underFileResult != nullptr &&
          underFile(context, result.m_RealPath)) {
        *underFileResult = true;
        return noReroute(inPath);
      }

      if (found) {
        if (createPath) {
          try {
            FunctionGroupLock lock(MutExHookGroup::ALL_GROUPS);
            result.m_PathCreated = createFakePath(
                fs::path(result.m_Buffer).parent_path(), securityAttributes);
          } catch (const std::exception& e) {
            spdlog::get("hooks")->error(
                "failed to create {}: {}",
                shared::string_cast<std::string>(result.m_Buffer), e.what());
          }
        }

        wchar_t inIt                 = inPath[wcslen(inPath) - 1];
        std::wstring::iterator outIt = result.m_Buffer.end() - 1;
        if ((*outIt == L'\\' || *outIt == L'/') && !(inIt == L'\\' || inIt == L'/'))
          result.m_Buffer.erase(outIt);
        std::replace(result.m_Buffer.begin(), result.m_Buffer.end(), L'/', L'\\');
        result.m_Rerouted   = true;
        result.m_NewReroute = true;
      } else
        result.m_Buffer = inPath;
    } else if (inPath)
      result.m_Buffer = inPath;

    if (inPath)
      result.m_FileName = result.m_Buffer.c_str();
    return result;
  }

  // true when the nearest ancestor of `normalizedPath` that exists, in the virtual tree
  // or else on disk, is a file: Windows refuses to create anything under it
  static bool underFile(const HookContext::ConstPtr& context,
                        const std::wstring& normalizedPath)
  {
    fs::path ancestor = fs::path(normalizedPath).parent_path();
    while (ancestor.has_relative_path()) {
      const auto node = context->redirectionTable()->findNode(ancestor);
      if (node.get()) {
        return !node->isDirectory();
      }
      FunctionGroupLock lock(MutExHookGroup::FILE_ATTRIBUTES);
      const DWORD attrib = GetFileAttributesW(ancestor.c_str());
      if (attrib != INVALID_FILE_ATTRIBUTES) {
        return (attrib & FILE_ATTRIBUTE_DIRECTORY) == 0;
      }
      ancestor = ancestor.parent_path();
    }
    return false;
  }

  // `underFileResult`, when given, makes a path that would be newly created under a
  // file fail instead: it is set to true and nothing is created or rerouted
  static RerouteW createOrNew(const HookContext::ConstPtr& context,
                              const HookCallContext& callContext, LPCWSTR inPath,
                              bool createPath                          = true,
                              LPSECURITY_ATTRIBUTES securityAttributes = nullptr,
                              bool* underFileResult                    = nullptr)
  {
    {
      auto res = create(context, callContext, inPath);
      if (res.wasRerouted() || !interestingPath(inPath) || !callContext.active() ||
          pathExists(inPath))
        return std::move(res);
    }
    if (underFileResult != nullptr && underFile(context, normalizePath(inPath))) {
      *underFileResult = true;
      return noReroute(inPath);
    }
    return createNew(context, callContext, inPath, createPath, securityAttributes);
  }

  static RerouteW noReroute(LPCWSTR inPath)
  {
    RerouteW result;
    if (inPath)
      result.m_Buffer = inPath;
    if (inPath && inPath[0] && !shared::startswith(inPath, L"hid#"))
      std::replace(result.m_Buffer.begin(), result.m_Buffer.end(), L'/', L'\\');
    result.m_FileName = result.m_Buffer.c_str();
    return result;
  }

private:
  struct FindCreateTarget
  {
    RedirectionTree::NodePtrT target;
    void operator()(RedirectionTree::NodePtrT node)
    {
      if (node->hasFlag(shared::FLAG_CREATETARGET)) {
        target = node;
      }
    }
  };
};

// the path of a reroute as Windows takes it: where the mod or Overwrite is, a path of
// MAX_PATH characters or more needs the \\?\ prefix, since the program asked for a short
// one. What the program asked for itself stays as it is, and a short path is not copied
class CallPath
{
public:
  template <class Reroute>
  explicit CallPath(const Reroute& reroute)
      : CallPath(reroute.fileName(), reroute.wasRerouted())
  {}

  CallPath(LPCWSTR path, bool rerouted) : m_Path(path)
  {
    if (!rerouted || path == nullptr || wcsnlen(path, MAX_PATH) < MAX_PATH) {
      return;
    }
    if (iswalpha(path[0]) && path[1] == L':' && path[2] == L'\\') {
      m_Long = std::wstring(LR"(\\?\)") + path;
    } else if (path[0] == L'\\' && path[1] == L'\\' && path[2] != L'?' && path[2] != L'.') {
      m_Long = std::wstring(LR"(\\?\UNC)") + (path + 1);
    } else {
      return;
    }
    m_Path = m_Long.c_str();
  }

  CallPath(const CallPath&)            = delete;
  CallPath& operator=(const CallPath&) = delete;

  operator LPCWSTR() const { return m_Path; }

  // whether a program asked for the path to be taken as it is
  static bool verbatim(LPCWSTR path)
  {
    return path != nullptr && wcsncmp(path, LR"(\\?\)", 4) == 0;
  }

private:
  std::wstring m_Long;
  LPCWSTR m_Path;
};

class CreateRerouter
{
public:
  // refuseUnderFile: a new file under a file (data\mod.txt\x) returns false with
  // underFile() set, instead of making folders named like the files in the create
  // target (only NtCreateFile asks for it)
  bool rerouteCreate(const HookContext::ConstPtr& context,
                     const HookCallContext& callContext, LPCWSTR lpFileName,
                     DWORD& dwCreationDisposition, DWORD dwDesiredAccess,
                     LPSECURITY_ATTRIBUTES lpSecurityAttributes,
                     bool refuseUnderFile = false)
  {
    enum class Open
    {
      existing,
      create,
      empty
    };
    Open open = Open::existing;

    // Opening what exists, as most opens do: the attributes probed below only change
    // the outcome for a directory (left on disk if it is there, see below) and for the
    // other dispositions. So when the tree has the path as a file, or not at all, the
    // reroute is all that is needed, without the extra query through the hooks.
    if (dwCreationDisposition == OPEN_EXISTING) {
      RerouteW reroute = RerouteW::create(context, callContext, lpFileName);
      if (!reroute.wasRerouted() ||
          (reroute.foundFileNode() && !reroute.newReroute())) {
        m_isDir   = false;
        m_reroute = std::move(reroute);
        return true;
      }
    }

    // Notice since we are calling our patched GetFileAttributesW here this will also
    // check virtualized paths
    DWORD virtAttr = GetFileAttributesW(lpFileName);
    bool isFile    = virtAttr != INVALID_FILE_ATTRIBUTES &&
                  (virtAttr & FILE_ATTRIBUTE_DIRECTORY) == 0;
    m_isDir =
        virtAttr != INVALID_FILE_ATTRIBUTES && (virtAttr & FILE_ATTRIBUTE_DIRECTORY);

    switch (dwCreationDisposition) {
    case CREATE_ALWAYS:
      open = Open::create;
      if (isFile || m_isDir) {
        m_error = ERROR_ALREADY_EXISTS;
      }
      break;

    case CREATE_NEW:
      if (isFile || m_isDir) {
        m_error = ERROR_FILE_EXISTS;
        return false;
      } else {
        open = Open::create;
      }
      break;

    case OPEN_ALWAYS:
      if (isFile || m_isDir) {
        m_error = ERROR_ALREADY_EXISTS;
      } else {
        open = Open::create;
      }
      break;

    case TRUNCATE_EXISTING:
      if ((dwDesiredAccess & GENERIC_WRITE) == 0) {
        m_error = ERROR_INVALID_PARAMETER;
        return false;
      }
      if (isFile || m_isDir)
        open = Open::empty;
      break;
    }

    if (m_isDir && pathIsDirectory(lpFileName))
      m_reroute = RerouteW::noReroute(lpFileName);
    else
      m_reroute = RerouteW::create(context, callContext, lpFileName);

    if (m_reroute.wasRerouted() && open == Open::create &&
        pathIsDirectory(m_reroute.fileName()))
      m_reroute = RerouteW::createNew(context, callContext, lpFileName, true,
                                      lpSecurityAttributes);

    if (!m_isDir && !isFile && !m_reroute.wasRerouted() &&
        (open == Open::create || open == Open::empty)) {
      m_reroute = RerouteW::createNew(context, callContext, lpFileName, true,
                                      lpSecurityAttributes,
                                      refuseUnderFile ? &m_underFile : nullptr);
      if (m_underFile) {
        m_error = ERROR_PATH_NOT_FOUND;
        return false;
      }

      bool newFile =
          !m_reroute.wasRerouted() && pathDirectlyAvailable(m_reroute.fileName());
      if (newFile && open == Open::empty)
        // TRUNCATE_EXISTING will fail since the new file doesn't exist, so change
        // disposition:
        dwCreationDisposition = CREATE_ALWAYS;  // cov-exclude: Open::empty is set only for a path that exists, and this branch is for one that does not
    }

    return true;
  }

  // rerouteNew is used for rerouting the destination of copy/move operations. Assumes
  // that the call will be skipped if false is returned.
  bool rerouteNew(const HookContext::ConstPtr& context, HookCallContext& callContext,
                  LPCWSTR lpFileName, bool replaceExisting, const char* hookName)
  {
    DWORD disposition = replaceExisting ? CREATE_ALWAYS : CREATE_NEW;
    if (!rerouteCreate(context, callContext, lpFileName, disposition, GENERIC_WRITE,
                       nullptr)) {
      spdlog::get("hooks")->info(
          "{} guaranteed failure, skipping original call: {}, replaceExisting={}, "
          "error={}",
          hookName,
          shared::string_cast<std::string>(lpFileName, shared::CodePage::UTF8),
          replaceExisting ? "true" : "false", error());

      callContext.updateLastError(error());
      return false;
    }
    return true;
  }

  void updateResult(HookCallContext& callContext, bool success)
  {
    m_originalError = callContext.lastError();
    if (success) {
      // m_error != ERROR_SUCCESS means we are overriding the error on success
      if (m_error == ERROR_SUCCESS)
        m_error = m_originalError;
    } else
      m_error = m_originalError;
    if (m_error != m_originalError)
      callContext.updateLastError(m_error);
  }

  DWORD error() const { return m_error; }
  DWORD originalError() const { return m_originalError; }
  bool changedError() const { return m_error != m_originalError; }

  bool isDir() const { return m_isDir; }
  // see rerouteCreate()'s refuseUnderFile
  bool underFile() const { return m_underFile; }
  bool newReroute() const { return m_reroute.newReroute(); }
  bool wasRerouted() const { return m_reroute.wasRerouted(); }
  LPCWSTR fileName() const { return m_reroute.fileName(); }

  void insertMapping(const HookContext::Ptr& context, bool directory = false)
  {
    m_reroute.insertMapping(context, directory);
  }

private:
  DWORD m_error            = ERROR_SUCCESS;
  DWORD m_originalError    = ERROR_SUCCESS;
  bool m_isDir             = false;
  bool m_underFile         = false;
  RerouteW m_reroute;
};

}  // namespace usvfs
