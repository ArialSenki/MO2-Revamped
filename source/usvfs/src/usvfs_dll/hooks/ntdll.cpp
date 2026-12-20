#include "ntdll.h"

#include <mutex>
#include <queue>
#include <set>
#include <unordered_set>

#include <boost/filesystem.hpp>

#include <addrtools.h>
#include <loghelpers.h>
#include <stringcast.h>
#include <stringutils.h>
#include <unicodestring.h>
#include <usvfs.h>

#include "../hookcallcontext.h"
#include "../hookcontext.h"
#include "../maptracker.h"
#include "../stringcast_boost.h"

#include "closedhandles.h"
#include "dirlisting.h"

namespace ulog = usvfs::log;
namespace ush  = usvfs::shared;
namespace bfs  = boost::filesystem;

using usvfs::UnicodeString;

// flag definitions below are copied from winternl.h
#define FILE_SUPERSEDE 0x00000000
#define FILE_OPEN 0x00000001
#define FILE_CREATE 0x00000002
#define FILE_OPEN_IF 0x00000003
#define FILE_OVERWRITE 0x00000004
#define FILE_OVERWRITE_IF 0x00000005
#define FILE_MAXIMUM_DISPOSITION 0x00000005

template <typename T>
using unique_ptr_deleter = std::unique_ptr<T, void (*)(T*)>;

class RedirectionInfo
{
public:
  UnicodeString path;
  bool redirected;

  RedirectionInfo() {}
  RedirectionInfo(UnicodeString path, bool redirected)
      : path(path), redirected(redirected)
  {}
};

class HandleTracker
{
public:
  using handle_type = HANDLE;
  using info_type   = UnicodeString;

  HandleTracker() { insert_current_directory(); }

  info_type lookup(handle_type handle) const
  {
    if (valid_handle(handle) && !m_closed.contains(handle)) {
      std::shared_lock<std::shared_mutex> lock(m_mutex);
      auto find = m_map.find(handle);
      if (find != m_map.end())
        return find->second;
    }
    return info_type();
  }

  void insert(handle_type handle, const info_type& info)
  {
    if (!valid_handle(handle))
      return;  // cov-exclude: only called with the handle of an open that succeeded
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    forgetClosed();
    if (m_map.insert_or_assign(handle, info).second)
      m_present.add(handle);
    m_checkedRoots.erase(handle);
  }

  // Whether opens relative to this handle found its folder there before (see
  // ntdll_mess_NtOpenFile). Forgotten when the handle closes or its value is reused.
  bool checkedRoot(handle_type handle) const
  {
    if (!valid_handle(handle) || m_closed.contains(handle))
      return false;
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    return m_checkedRoots.contains(handle);
  }

  void setCheckedRoot(handle_type handle)
  {
    if (!valid_handle(handle) || m_closed.contains(handle))
      return;  // cov-exclude: the handle was just used by a relative open that succeeded
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    if (m_map.contains(handle))
      m_checkedRoots.insert(handle);
  }

  // called for every closed handle: it neither waits for a lock nor frees memory (see
  // ClosedHandles); the entry goes at the next insert
  void erase(handle_type handle)
  {
    if (!valid_handle(handle) || !m_present.mayHold(handle) || m_closed.contains(handle))
      return;
    if (m_closed.note(handle) && !m_closed.nearlyFull())
      return;
    // a thousand tracked closes and no open since: forget them now if nobody holds
    // the lock (this frees memory); otherwise a handle that found no slot keeps its
    // entry, which only matters if its value comes back from an open that isn't
    // tracked
    // cov-exclude: needs a thousand closes with no open between
    std::unique_lock<std::shared_mutex> lock(m_mutex, std::try_to_lock);
    if (lock.owns_lock()) {  // cov-exclude: as above
      forgetClosed();  // cov-exclude: needs a thousand closes with no open between
      m_checkedRoots.erase(handle);  // cov-exclude: as above
      if (m_map.erase(handle) != 0)  // cov-exclude: as above
        m_present.remove(handle);  // cov-exclude: as above
    }
  }

private:
  // under the lock, exclusively
  void forgetClosed()
  {
    m_closed.drain([this](handle_type closed) {
      m_checkedRoots.erase(closed);
      if (m_map.erase(closed) != 0)
        m_present.remove(closed);
    });
  }

  static bool valid_handle(handle_type handle)
  {
    return handle && handle != INVALID_HANDLE_VALUE;
  }

  void insert_current_directory()
  {
    ntdll_declarations_init();

    UNICODE_STRING p{0};
    RTL_RELATIVE_NAME r{0};
    NTSTATUS status =
        RtlDosPathNameToRelativeNtPathName_U_WithStatus(L"x", &p, nullptr, &r);
    if (status >= 0) {
      if (r.ContainingDirectory && p.Buffer) {
        size_t len  = p.Length / sizeof(WCHAR);
        size_t trim = strlen("\\x") + (p.Buffer[len - 1] ? 0 : 1);
        if (len > trim)
          insert(r.ContainingDirectory, info_type(p.Buffer, len - trim));
      }
      RtlReleaseRelativeName(&r);
      if (p.Buffer)
        HeapFree(GetProcessHeap(), 0, p.Buffer);
    }
  }

  mutable std::shared_mutex m_mutex;
  std::unordered_map<handle_type, info_type> m_map;
  std::unordered_set<handle_type> m_checkedRoots;
  usvfs::HandleCounters m_present;
  usvfs::ClosedHandles<1024> m_closed;
};

HandleTracker ntdllHandleTracker;

UnicodeString lookupHandlePath(HANDLE handle)
{
  return ntdllHandleTracker.lookup(handle);
}

UnicodeString CreateUnicodeString(const OBJECT_ATTRIBUTES* objectAttributes)
{
  if (objectAttributes == nullptr) {
    // no attributes at all: nothing to reroute, the system call reports the error
    return UnicodeString();
  }
  UnicodeString result = ntdllHandleTracker.lookup(objectAttributes->RootDirectory);
  if (objectAttributes->ObjectName != nullptr) {
    result.appendPath(objectAttributes->ObjectName);
  }
  return result;
}

// MO2 Revamped: the NT name of a Windows path with `\` separators. A network path
// (\\server\share, a mod folder on another computer) was turned into
// \??\\?server\share, which Windows refuses, so the program couldn't open the file;
// a \\?\ target failed the same way
static std::wstring ntPathOf(const std::wstring& path)
{
  if (path.starts_with(LR"(\??\)")) {
    return path;
  }
  if (path.starts_with(LR"(\\?\)") || path.starts_with(LR"(\\.\)")) {
    return LR"(\??\)" + path.substr(4);
  }
  if (path.starts_with(LR"(\\)")) {
    return LR"(\??\UNC\)" + path.substr(2);
  }
  return LR"(\??\)" + path;
}

RedirectionInfo applyReroute(const usvfs::HookContext::ConstPtr& context,
                             const usvfs::HookCallContext& callContext,
                             const UnicodeString& inPath)
{
  RedirectionInfo result;
  result.path       = inPath;
  result.redirected = false;

  // no longer than the \??\ prefix (an empty name, for one): skipping the prefix below
  // would read past the end of the string, or look up an empty path
  if (callContext.active() && result.path.size() > 4) {
    // see if the file exists in the redirection tree
    std::string lookupPath = ush::string_cast<std::string>(
        static_cast<LPCWSTR>(result.path) + 4, ush::CodePage::UTF8);
    auto node = context->redirectionTable()->findNodeUtf8(lookupPath);
    // not found: maybe because of a short name (see withLongNames())
    if (!usvfs::RerouteW::mapped(node)) {
      const std::wstring longPath =
          usvfs::withLongNames(static_cast<LPCWSTR>(result.path) + 4);
      if (!longPath.empty()) {
        std::string longLookup = ush::string_cast<std::string>(longPath, ush::CodePage::UTF8);
        auto longNode = context->redirectionTable()->findNodeUtf8(longLookup);
        if (usvfs::RerouteW::mapped(longNode)) {
          node       = longNode;
          lookupPath = std::move(longLookup);
        }
      }
    }
    // if so, replace the file name with the path to the mapped file
    if ((node.get() != nullptr) &&
        (!node->data().linkTarget.empty() || node->isDirectory())) {
      std::wstring reroutePath;

      if (node->data().linkTarget.length() > 0) {
        reroutePath = ush::string_cast<std::wstring>(node->data().linkTarget.c_str(),
                                                     ush::CodePage::UTF8);
      } else {
        reroutePath =
            ush::string_cast<std::wstring>(node->path().c_str(), ush::CodePage::UTF8);
      }
      if ((*reroutePath.rbegin() == L'\\') && (*lookupPath.rbegin() != '\\')) {
        reroutePath.resize(reroutePath.size() - 1);
      }
      std::replace(reroutePath.begin(), reroutePath.end(), L'/', L'\\');
      result.path       = ntPathOf(reroutePath);
      result.redirected = true;
    }
  }
  return result;
}

RedirectionInfo applyReroute(const usvfs::CreateRerouter& rerouter)
{
  RedirectionInfo result;
  result.path       = rerouter.fileName();
  result.redirected = rerouter.wasRerouted();

  std::wstring reroutePath(static_cast<LPCWSTR>(result.path));
  std::replace(reroutePath.begin(), reroutePath.end(), L'/', L'\\');
  if (!reroutePath.starts_with(LR"(\??\)")) {
    result.path = ntPathOf(reroutePath);
  }

  return result;
}

// Something is trying to create a variety of files starting with "\Device\",
// such as "\Device\DeviceApi\Dev\Query", "\Device\MMCSS\MmThread",
// "\Device\DeviceApi\CMNotify", etc.
//
// This used to create a bunch of spurious "Device" and "MMCSS" folders when
// using Explorer++. Some of these names seem to part of PnP, others from the
// "Multimedia Class Scheduler Service".
//
// There's basically zero information on this stuff online.
//
// Regardless, these files ended up being rerouted, so they became something
// like C:\game\Data\Somewhere\Device\MMCSS\MmThread, which ended up being
// rerouted to overwrite and created as a fake path
// "overwrite\Somewhere\Device\MMCSS"
//
// These paths are weird, they feel like pipes or something. It's not clear how
// they should be reliably recognized, so this is a hardcoded check for any
// path that starts with "\Device\". These paths will be forwarded directly
// to NtCreateFile/NtOpenFile
//
bool isDeviceFile(std::wstring_view name)
{
  static const std::wstring_view DevicePrefix(L"\\Device\\");

  // starts with
  if (name.size() < DevicePrefix.size()) {
    return false;
  } else {
    return (_wcsnicmp(name.data(), DevicePrefix.data(), DevicePrefix.size()) == 0);
  }
}

NTSTATUS WINAPI usvfs::hook_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    FILE_INFORMATION_CLASS FileInformationClass, BOOLEAN ReturnSingleEntry,
    PUNICODE_STRING FileName, BOOLEAN RestartScan)
{
  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  const dirlisting::Query query{FileHandle,
                                Event,
                                ApcRoutine,
                                ApcContext,
                                IoStatusBlock,
                                FileInformation,
                                Length,
                                FileInformationClass,
                                static_cast<ULONG>(
                                    (ReturnSingleEntry ? SL_RETURN_SINGLE_ENTRY : 0) |
                                    (RestartScan ? SL_RESTART_SCAN : 0)),
                                FileName,
                                false};

  NTSTATUS res = STATUS_NO_MORE_FILES;
  HOOK_START_GROUP(MutExHookGroup::FIND_FILES)
  if (!callContext.active()) {
    return dirlisting::queryNative(query);
  }
  res = dirlisting::query(query);
  HOOK_END
  return res;
}

NTSTATUS WINAPI usvfs::hook_NtQueryDirectoryFileEx(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    FILE_INFORMATION_CLASS FileInformationClass, ULONG QueryFlags,
    PUNICODE_STRING FileName)
{
  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  // a system without NtQueryDirectoryFileEx (Wine 10) is read with
  // NtQueryDirectoryFile, which takes the same flags apart
  const bool systemHasEx = ::NtQueryDirectoryFileEx != nullptr;
  const dirlisting::Query query{FileHandle,    Event,           ApcRoutine,
                                ApcContext,    IoStatusBlock,   FileInformation,
                                Length,        FileInformationClass, QueryFlags,
                                FileName,      systemHasEx};

  NTSTATUS res = STATUS_NO_MORE_FILES;
  HOOK_START_GROUP(MutExHookGroup::FIND_FILES)
  if (!callContext.active()) {
    return dirlisting::queryNative(query);  // cov-exclude: re-entrancy guard: a hook of the same group is already running on this thread, which the tests cannot nest (HookCallContext is not exported)
  }
  res = dirlisting::query(query);
  HOOK_END
  return res;
}

namespace
{

// Wine answers some calls otherwise than Windows. It names files by their \??\X:\...
// path where Windows gives the device (\Device\HarddiskVolume3\...); a program that
// compares the two, as Community Shaders does to find the DLSS files, has to get the
// form its system uses
bool underWine()
{
  static const bool wine =
      ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
  return wine;
}

bool isDrivePath(const std::wstring& path)
{
  return path.size() >= 6 && path.compare(0, 4, LR"(\??\)") == 0 && path[5] == L':';
}

}  // namespace

std::wstring usvfs::objectNameOf(const std::wstring& path)
{
  if (!isDrivePath(path)) {
    return path;
  }
  std::wstring name = path;
  // a subst drive may stand for a folder on another subst drive; Wine follows them
  // too, and names the file by the folder at the end, \??\C:\folder\...
  for (int hop = 0; hop < 8; ++hop) {
    WCHAR device[MAX_PATH];
    const std::wstring drive = name.substr(4, 2);
    if (::QueryDosDeviceW(drive.c_str(), device, ARRAYSIZE(device)) == 0) {
      return name;  // cov-exclude: the drive of a path the caller opened has a device
    }
    // what follows the drive and its separator
    const std::wstring rest = name.size() > 7 ? name.substr(7) : std::wstring();
    std::wstring target(device);
    if (!isDrivePath(target)) {
      return underWine() ? name : target + L'\\' + rest;
    }
    // subst: the folder the drive stands for (\??\D:\folder), then that folder's
    // own drive
    if (target.back() == L'\\') {
      target.pop_back();
    }
    name = target + L'\\' + rest;
  }
  return name;  // cov-exclude: subst drives chained more than 8 deep
}

DLLEXPORT NTSTATUS WINAPI usvfs::hook_NtQueryObject(
    HANDLE Handle, OBJECT_INFORMATION_CLASS ObjectInformationClass,
    PVOID ObjectInformation, ULONG ObjectInformationLength, PULONG ReturnLength)
{
  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START_GROUP(MutExHookGroup::FILE_ATTRIBUTES)
  if (!callContext.active()) {
    return ::NtQueryObject(Handle, ObjectInformationClass, ObjectInformation,  // cov-exclude: re-entrancy guard (see NtQueryDirectoryFile)
                           ObjectInformationLength, ReturnLength);
  }

  PRE_REALCALL
  res = ::NtQueryObject(Handle, ObjectInformationClass, ObjectInformation,
                        ObjectInformationLength, ReturnLength);
  POST_REALCALL

  // we handle both SUCCESS and BUFFER_OVERFLOW since the fixed name might be
  // smaller than the original one
  //
  // we only handle STATUS_INFO_LENGTH_MISMATCH if ReturnLength is not NULL since
  // this is only returned if the length is too small to hold the structure itself
  // (regardless of the name), in which case, we need to compute our own ReturnLength
  //
  if ((res == STATUS_SUCCESS || res == STATUS_BUFFER_OVERFLOW ||
       (res == STATUS_INFO_LENGTH_MISMATCH && ReturnLength)) &&
      (ObjectInformationClass == ObjectNameInformation)) {
    const auto trackerInfo = ntdllHandleTracker.lookup(Handle);
    const auto redir       = applyReroute(READ_CONTEXT(), callContext, trackerInfo);

    OBJECT_NAME_INFORMATION* info =
        reinterpret_cast<OBJECT_NAME_INFORMATION*>(ObjectInformation);

    if (redir.redirected) {
      // https://learn.microsoft.com/en-us/windows/win32/fileio/displaying-volume-paths
      //

      // the tracker has the path the caller opened, \??\X:\...: named the way the
      // system names the object (see objectNameOf)
      std::wstring buffer = usvfs::objectNameOf(static_cast<LPCWSTR>(trackerInfo));

      // the name is put in the buffer AFTER the struct, so the required size if
      // sizeof(OBJECT_NAME_INFORMATION) + the number of bytes for the name + 2 bytes
      // for a wide null character
      const auto requiredLength =
          sizeof(OBJECT_NAME_INFORMATION) + buffer.size() * 2 + 2;
      if (ObjectInformationLength < requiredLength) {
        // if the status was info length mismatch, we keep it, we are just going to
        // update *ReturnLength
        if (res != STATUS_INFO_LENGTH_MISMATCH) {
          res = STATUS_BUFFER_OVERFLOW;
        }

        if (ReturnLength) {
          *ReturnLength = static_cast<ULONG>(requiredLength);
        }
      } else {
        // put the unicode buffer at the end of the object
        const USHORT unicodeBufferLength = static_cast<USHORT>(std::min(
            static_cast<unsigned long long>(std::numeric_limits<USHORT>::max()),
            static_cast<unsigned long long>(ObjectInformationLength -
                                            sizeof(OBJECT_NAME_INFORMATION))));
        LPWSTR unicodeBuffer             = reinterpret_cast<LPWSTR>(
            static_cast<LPSTR>(ObjectInformation) + sizeof(OBJECT_NAME_INFORMATION));

        // copy the path into the buffer
        wmemcpy_s(unicodeBuffer, unicodeBufferLength, buffer.data(), buffer.size());

        // set the null character
        unicodeBuffer[buffer.size()] = L'\0';

        // update the actual unicode string
        info->Name.Buffer        = unicodeBuffer;
        info->Name.Length        = static_cast<USHORT>(buffer.size() * 2);
        info->Name.MaximumLength = unicodeBufferLength;

        res = STATUS_SUCCESS;
      }
    }

    auto logger = LOG_CALL()
                      .PARAMWRAP(res)
                      .PARAM(ObjectInformationLength)
                      .addParam("return_length", ReturnLength ? *ReturnLength : -1)
                      .addParam("tracker_path", trackerInfo)
                      .PARAM(ObjectInformationClass)
                      .PARAM(redir.redirected)
                      .PARAM(redir.path);

    if (res == STATUS_SUCCESS) {
      logger.addParam("name_info", info->Name);
    } else {
      logger.addParam("name_info", "");
    }
  }

  HOOK_END
  return res;
}

DLLEXPORT NTSTATUS WINAPI usvfs::hook_NtQueryInformationFile(
    HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation,
    ULONG Length, FILE_INFORMATION_CLASS FileInformationClass)
{
  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START_GROUP(MutExHookGroup::FILE_ATTRIBUTES)
  if (!callContext.active()) {
    // cov-exclude-begin: re-entrancy guard (see NtQueryDirectoryFile)
    return ::NtQueryInformationFile(FileHandle, IoStatusBlock, FileInformation, Length,
                                    FileInformationClass);
    // cov-exclude-end
  }

  PRE_REALCALL
  res = ::NtQueryInformationFile(FileHandle, IoStatusBlock, FileInformation, Length,
                                 FileInformationClass);
  POST_REALCALL

  // we handle both SUCCESS and BUFFER_OVERFLOW since the fixed name might be
  // smaller than the original one
  //
  // we do not handle STATUS_INFO_LENGTH_MISMATCH because this is only returned if
  // the length is too small to old the structure itself (regardless of the name)
  //
  // TODO: currently, this does not handle STATUS_BUFFER_OVERLOW for ALL information
  // because most of the structures would need to be manually filled, which is very
  // complicated - this should not pose huge issue
  //
  if (((res == STATUS_SUCCESS || res == STATUS_BUFFER_OVERFLOW) &&
       (FileInformationClass == FileNameInformation ||
        FileInformationClass == FileNormalizedNameInformation)) ||
      (res == STATUS_SUCCESS && FileInformationClass == FileAllInformation)) {

    const auto trackerInfo = ntdllHandleTracker.lookup(FileHandle);
    const auto redir       = applyReroute(READ_CONTEXT(), callContext, trackerInfo);

    // TODO: difference between FileNameInformation and FileNormalizedNameInformation

    // maximum length in bytes - the required length is
    // - for ALL, 100 + the number of bytes in the name (not account for null character)
    // - for NAME, 4 + the number of bytes in the name (not accounting for null
    // character)
    //
    // it is close to the sizeof the structure + the number of bytes in the name, except
    // for the alignment that gives us a bit more space
    //
    ULONG prefixStructLength;
    FILE_NAME_INFORMATION* info;
    if (FileInformationClass == FileAllInformation) {
      info = &reinterpret_cast<FILE_ALL_INFORMATION*>(FileInformation)->NameInformation;
      prefixStructLength = sizeof(FILE_ALL_INFORMATION) - 4;
    } else {
      info               = reinterpret_cast<FILE_NAME_INFORMATION*>(FileInformation);
      prefixStructLength = sizeof(FILE_NAME_INFORMATION) - 4;
    }

    if (redir.redirected) {
      // \??\X: for a drive, \??\UNC for a network folder (\server\share\... is its name)
      const size_t prefixLength =
          _wcsnicmp(static_cast<LPCWSTR>(trackerInfo), LR"(\??\UNC\)", 8) == 0 ? 7 : 6;
      auto requiredLength = prefixStructLength + 2 * (trackerInfo.size() - prefixLength);
      if (Length < requiredLength) {
        res = STATUS_BUFFER_OVERFLOW;
        // the length to retry with is the one of the virtual name; the real name's,
        // left here by the system, made a caller retry with a buffer that is still too
        // small when the virtual name is longer
        if (Length >= prefixStructLength) {
          info->FileNameLength = static_cast<ULONG>((trackerInfo.size() - prefixLength) * 2);
        }
      } else {
        // strip the prefix
        LPCWSTR filenameFixed = static_cast<LPCWSTR>(trackerInfo) + prefixLength;

        // not using SetInfoFilename because the length is not set and we do not need to
        // 0-out the memory here
        info->FileNameLength = static_cast<ULONG>((trackerInfo.size() - prefixLength) * 2);
        wmemcpy(info->FileName, filenameFixed, trackerInfo.size() - prefixLength);
        res = STATUS_SUCCESS;

        // update status block, Information is the number of bytes written, basically
        // the required length
        IoStatusBlock->Status      = STATUS_SUCCESS;
        IoStatusBlock->Information = static_cast<ULONG_PTR>(requiredLength);
      }
    }

    LOG_CALL()
        .PARAMWRAP(res)
        .addParam("tracker_path", trackerInfo)
        .PARAM(FileInformationClass)
        .PARAM(redir.redirected)
        .PARAM(redir.path)
        .addParam("name_info", res == STATUS_SUCCESS
                                   ? std::wstring{info->FileName,
                                                  info->FileNameLength / sizeof(WCHAR)}
                                   : std::wstring{});
  }

  HOOK_END
  return res;
}

unique_ptr_deleter<OBJECT_ATTRIBUTES>
makeObjectAttributes(RedirectionInfo& redirInfo, POBJECT_ATTRIBUTES attributeTemplate)
{
  if (redirInfo.redirected) {
    unique_ptr_deleter<OBJECT_ATTRIBUTES> result(new OBJECT_ATTRIBUTES,
                                                 [](OBJECT_ATTRIBUTES* ptr) {
                                                   delete ptr;
                                                 });
    memcpy(result.get(), attributeTemplate, sizeof(OBJECT_ATTRIBUTES));
    result->RootDirectory = nullptr;
    result->ObjectName    = static_cast<PUNICODE_STRING>(redirInfo.path);
    return result;
  } else {
    // just reuse the template with a dummy deleter
    return unique_ptr_deleter<OBJECT_ATTRIBUTES>(attributeTemplate,
                                                 [](OBJECT_ATTRIBUTES*) {});
  }
}

DLLEXPORT NTSTATUS WINAPI usvfs::hook_NtQueryInformationByName(
    POBJECT_ATTRIBUTES ObjectAttributes, PIO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, FILE_INFORMATION_CLASS FileInformationClass)
{
  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START_GROUP(MutExHookGroup::FILE_ATTRIBUTES)

  if (!callContext.active()) {
    // cov-exclude-begin: re-entrancy guard (see NtQueryDirectoryFile)
    res = ::NtQueryInformationByName(ObjectAttributes, IoStatusBlock, FileInformation,
                                     Length, FileInformationClass);
    callContext.updateLastError();
    return res;
    // cov-exclude-end
  }

  const UnicodeString inPath = CreateUnicodeString(ObjectAttributes);
  RedirectionInfo redir      = applyReroute(READ_CONTEXT(), callContext, inPath);

  if (redir.redirected) {
    auto newObjectAttributes = makeObjectAttributes(redir, ObjectAttributes);

    PRE_REALCALL
    res = ::NtQueryInformationByName(newObjectAttributes.get(), IoStatusBlock,
                                     FileInformation, Length, FileInformationClass);
    POST_REALCALL

    // the full path, not ObjectName: a query relative to a handle may come without a
    // name, and reading it crashed the program
    LOG_CALL()
        .PARAMWRAP(res)
        .addParam("input_path", inPath)
        .addParam("reroute_path", redir.path);
  } else {
    PRE_REALCALL
    res = ::NtQueryInformationByName(ObjectAttributes, IoStatusBlock, FileInformation,
                                     Length, FileInformationClass);
    POST_REALCALL
  }

  HOOK_END
  return res;
}

// Remembers the path a handle was opened with, for opens relative to it and the
// listings. Every handle but those of devices, without asking the system for its type
// on every open; closing forgets it again.
void trackOpenedHandle(HANDLE handle, POBJECT_ATTRIBUTES attributes)
{
  UnicodeString path = CreateUnicodeString(attributes);
  if (!isDeviceFile(static_cast<LPCWSTR>(path))) {
    ntdllHandleTracker.insert(handle, path);
  } else {
    // the value may have been a file's, closed without passing by hook_NtClose
    ntdllHandleTracker.erase(handle);
  }
}

NTSTATUS ntdll_mess_NtOpenFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
                               POBJECT_ATTRIBUTES ObjectAttributes,
                               PIO_STATUS_BLOCK IoStatusBlock, ULONG ShareAccess,
                               ULONG OpenOptions)
{
  using namespace usvfs;

  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  NTSTATUS res = STATUS_NO_SUCH_FILE;

  HOOK_START_GROUP(MutExHookGroup::OPEN_FILE)
  // Why is the usual if (!callContext.active()... check missing?

  bool storePath = false;
  if (((OpenOptions & FILE_DIRECTORY_FILE) != 0UL) &&
      ((OpenOptions & FILE_OPEN_FOR_BACKUP_INTENT) != 0UL)) {
    // this may be an attempt to open a directory handle for iterating.
    // If so we need to treat it a little bit differently
    /*    usvfs::FunctionGroupLock lock(usvfs::MutExHookGroup::FILE_ATTRIBUTES);
        FILE_BASIC_INFORMATION dummy;
        storePath = FAILED(NtQueryAttributesFile(ObjectAttributes, &dummy));*/
    storePath = true;
  }

  UnicodeString fullName = CreateUnicodeString(ObjectAttributes);

  if (isDeviceFile(static_cast<LPCWSTR>(fullName))) {
    return ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                        ShareAccess, OpenOptions);
  }

  if (fullName.size() == 0) {
    return ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                        ShareAccess, OpenOptions);
  }

  // An open relative to a folder handle (RootDirectory) is left to ntdll when that
  // folder is not found under the path the handle was opened with. MO2 Revamped: this
  // is checked once per handle, not on every open: a program whose current folder is
  // the game's opens every file of Data relative to that folder's handle, and each open
  // paid a GetFileSize and a hooked GetFileAttributesW of the game's folder. Without a
  // RootDirectory GetFileSize always failed, so nothing was checked.
  const HANDLE root = ObjectAttributes->RootDirectory;
  if (root != nullptr && !ntdllHandleTracker.checkedRoot(root) &&
      GetFileSize(root, nullptr) != INVALID_FILE_SIZE) {
    const UnicodeString rootPath = ntdllHandleTracker.lookup(root);
    if ((rootPath.size() == 0) ||
        (GetFileAttributesW(static_cast<LPCWSTR>(rootPath)) == INVALID_FILE_ATTRIBUTES)) {
      return ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                          ShareAccess, OpenOptions);
    }
    ntdllHandleTracker.setCheckedRoot(root);
  }

  try {
    // nothing is rerouted while another open hook runs on this thread, so the context
    // lock is only taken when it may be
    RedirectionInfo redir = callContext.active()
                                ? applyReroute(READ_CONTEXT(), callContext, fullName)
                                : RedirectionInfo(fullName, false);
    unique_ptr_deleter<OBJECT_ATTRIBUTES> adjustedAttributes =
        makeObjectAttributes(redir, ObjectAttributes);

    PRE_REALCALL
    res = ::NtOpenFile(FileHandle, DesiredAccess, adjustedAttributes.get(),
                       IoStatusBlock, ShareAccess, OpenOptions);
    POST_REALCALL
    if (SUCCEEDED(res) && storePath) {
      // the original search path, for the listing of this handle
      dirlisting::rememberSearchPath(*FileHandle, static_cast<LPCWSTR>(fullName));
    }

    if (redir.redirected) {
      LOG_CALL()
          .addParam("source", ObjectAttributes)
          .addParam("rerouted", adjustedAttributes.get())
          .PARAM(*FileHandle)
          .PARAM(OpenOptions)
          .PARAMWRAP(res);
    }
  } catch (const std::exception&) {
    // cov-exclude-begin: an exception while mapping the name (out of memory)
    PRE_REALCALL
    res = ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                       ShareAccess, OpenOptions);
    POST_REALCALL
  }
    // cov-exclude-end
  HOOK_END

  return res;
}

// MO2 Revamped: CreatePipe() opens the second end of a pipe with no name, relative to
// the first. Pipes aren't tracked, and the first end's handle can have the value of a
// file closed in a way no hook sees (DuplicateHandle with DUPLICATE_CLOSE_SOURCE):
// that file was opened instead, so the program got "access denied" or the wrong file
static bool opensPipeEnd(const OBJECT_ATTRIBUTES* attributes)
{
  if (attributes == nullptr || attributes->RootDirectory == nullptr ||
      (attributes->ObjectName != nullptr && attributes->ObjectName->Length != 0)) {
    return false;
  }
  PreserveGetLastError keepLastError;
  return ::GetFileType(attributes->RootDirectory) == FILE_TYPE_PIPE;
}

NTSTATUS WINAPI usvfs::hook_NtOpenFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
                                       POBJECT_ATTRIBUTES ObjectAttributes,
                                       PIO_STATUS_BLOCK IoStatusBlock,
                                       ULONG ShareAccess, ULONG OpenOptions)
{
  if (dirlisting::isInternalOpen()) {
    // a folder a listing reads, which is neither rerouted nor tracked
    return ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                        ShareAccess, OpenOptions);
  }
  if (opensPipeEnd(ObjectAttributes)) {
    const NTSTATUS pipe = ::NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes,
                                       IoStatusBlock, ShareAccess, OpenOptions);
    if (pipe >= 0) {
      ntdllHandleTracker.erase(ObjectAttributes->RootDirectory);
      ntdllHandleTracker.erase(*FileHandle);
      dirlisting::forgetListing(*FileHandle);
    }
    return pipe;
  }
  NTSTATUS res = ntdll_mess_NtOpenFile(FileHandle, DesiredAccess, ObjectAttributes,
                                       IoStatusBlock, ShareAccess, OpenOptions);
  if (res >= 0 && FileHandle)
    dirlisting::forgetListing(*FileHandle);
  if (res >= 0 && ObjectAttributes && FileHandle)
    trackOpenedHandle(*FileHandle, ObjectAttributes);
  return res;
}

NTSTATUS ntdll_mess_NtCreateFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
                                 POBJECT_ATTRIBUTES ObjectAttributes,
                                 PIO_STATUS_BLOCK IoStatusBlock,
                                 PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
                                 ULONG ShareAccess, ULONG CreateDisposition,
                                 ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength)
{
  using namespace usvfs;

  NTSTATUS res = STATUS_NO_SUCH_FILE;

  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  HOOK_START_GROUP(MutExHookGroup::OPEN_FILE)
  if (!callContext.active()) {
    return ::NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                          AllocationSize, FileAttributes, ShareAccess,
                          CreateDisposition, CreateOptions, EaBuffer, EaLength);
  }

  UnicodeString inPath = CreateUnicodeString(ObjectAttributes);
  LPCWSTR inPathW      = static_cast<LPCWSTR>(inPath);

  if (inPath.size() == 0) {
    // not the name: it is empty here and may be missing altogether (a handle opened
    // again), which crashed the program as this line read it
    spdlog::get("hooks")->info(
        "failed to set from handle: {0}",
        static_cast<const void*>(ObjectAttributes->RootDirectory));
    return ::NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                          AllocationSize, FileAttributes, ShareAccess,
                          CreateDisposition, CreateOptions, EaBuffer, EaLength);
  }

  if (isDeviceFile(inPathW)) {
    return ::NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                          AllocationSize, FileAttributes, ShareAccess,
                          CreateDisposition, CreateOptions, EaBuffer, EaLength);
  }

  DWORD convertedDisposition = OPEN_EXISTING;
  switch (CreateDisposition) {
  case FILE_SUPERSEDE:
    convertedDisposition = CREATE_ALWAYS;
    break;
  case FILE_OPEN:
    convertedDisposition = OPEN_EXISTING;
    break;
  case FILE_CREATE:
    convertedDisposition = CREATE_NEW;
    break;
  case FILE_OPEN_IF:
    convertedDisposition = OPEN_ALWAYS;
    break;
  case FILE_OVERWRITE:
    convertedDisposition = TRUNCATE_EXISTING;
    break;
  case FILE_OVERWRITE_IF:
    convertedDisposition = CREATE_ALWAYS;
    break;
  default:
    spdlog::get("hooks")->error("invalid disposition: {0}", CreateDisposition);
    break;
  }

  // the rights asked for, generic (Wine's CreateFile passes GENERIC_WRITE on as it is)
  // or already mapped to the file rights
  const auto asked = [&](ACCESS_MASK generic, ACCESS_MASK mapped) {
    return (DesiredAccess & generic) != 0 || (DesiredAccess & mapped) == mapped;
  };
  DWORD convertedAccess = 0;
  if (asked(GENERIC_READ, FILE_GENERIC_READ))
    convertedAccess |= GENERIC_READ;
  if (asked(GENERIC_WRITE, FILE_GENERIC_WRITE))
    convertedAccess |= GENERIC_WRITE;
  if (asked(GENERIC_EXECUTE, FILE_GENERIC_EXECUTE))
    convertedAccess |= GENERIC_EXECUTE;
  if (asked(GENERIC_ALL, FILE_ALL_ACCESS))
    convertedAccess |= GENERIC_ALL;

  ULONG originalDisposition = CreateDisposition;
  CreateRerouter rerouter;
  // the folders made in overwrite on the way get the default security (nullptr): the
  // file's security descriptor was passed as SECURITY_ATTRIBUTES, a different structure,
  // which made those folders fail (and the file with them) for a descriptor with an
  // owner
  if (rerouter.rerouteCreate(READ_CONTEXT(), callContext, inPathW, convertedDisposition,
                             convertedAccess, nullptr, true)) {
    switch (convertedDisposition) {
    case CREATE_NEW:
      CreateDisposition = FILE_CREATE;
      break;
    case CREATE_ALWAYS:
      if (CreateDisposition != FILE_SUPERSEDE)
        CreateDisposition = FILE_OVERWRITE_IF;
      break;
    case OPEN_EXISTING:
      CreateDisposition = FILE_OPEN;
      break;
    case OPEN_ALWAYS:
      CreateDisposition = FILE_OPEN_IF;
      break;
    case TRUNCATE_EXISTING:
      CreateDisposition = FILE_OVERWRITE;
      break;
    }

    RedirectionInfo redir = applyReroute(rerouter);

    unique_ptr_deleter<OBJECT_ATTRIBUTES> adjustedAttributes =
        makeObjectAttributes(redir, ObjectAttributes);

    PRE_REALCALL
    res = ::NtCreateFile(FileHandle, DesiredAccess, adjustedAttributes.get(),
                         IoStatusBlock, AllocationSize, FileAttributes, ShareAccess,
                         CreateDisposition, CreateOptions, EaBuffer, EaLength);
    POST_REALCALL
    rerouter.updateResult(callContext, res == STATUS_SUCCESS);

    if (res == STATUS_SUCCESS) {
      if (rerouter.newReroute())
        rerouter.insertMapping(WRITE_CONTEXT());

      if (rerouter.isDir() && rerouter.wasRerouted() &&
          ((CreateOptions & FILE_OPEN_FOR_BACKUP_INTENT) ==
           FILE_OPEN_FOR_BACKUP_INTENT)) {  // an option of the call, not an attribute
        // store the original search path for use during iteration
        dirlisting::rememberSearchPath(*FileHandle, inPathW);
      }
    }

    if (rerouter.wasRerouted() || rerouter.changedError() ||
        originalDisposition != CreateDisposition) {
      LOG_CALL()
          .PARAM(inPathW)
          .PARAM(rerouter.fileName())
          .PARAMHEX(DesiredAccess)
          .PARAMHEX(originalDisposition)
          .PARAMHEX(CreateDisposition)
          .PARAMHEX(FileAttributes)
          .PARAMHEX(res)
          .PARAMHEX(*FileHandle)
          .PARAM(rerouter.originalError())
          .PARAM(rerouter.error());
    }
  } else if (rerouter.error() == ERROR_FILE_EXISTS) {
    // creating a file that exists in the virtual tree: the call fails here. The
    // original call below would have created the file in the real folder (where only
    // the mods have it), outside every mod and the overwrite, and succeeded.
    res = static_cast<NTSTATUS>(0xC0000035L);  // STATUS_OBJECT_NAME_COLLISION
  } else if (rerouter.underFile()) {
    // a new file under a file (data\mod.txt\x): the create target got folders named
    // like the files and the call succeeded. The system's answer on a real folder
    // (measured): Windows refuses a folder with supersede or overwrite first, Wine 10
    // only one with overwrite
    const bool folderCall = (CreateOptions & FILE_DIRECTORY_FILE) != 0;
    const bool badFolderCall =
        folderCall &&
        (CreateDisposition == FILE_OVERWRITE ||
         (!underWine() &&
          (CreateDisposition == FILE_SUPERSEDE || CreateDisposition == FILE_OVERWRITE_IF)));
    res = static_cast<NTSTATUS>(badFolderCall ? 0xC000000DL    // STATUS_INVALID_PARAMETER
                                              : 0xC000003AL);  // STATUS_OBJECT_PATH_NOT_FOUND
  } else {
    // make the original call to set up the proper errors and return statuses
    PRE_REALCALL
    res = ::NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                         AllocationSize, FileAttributes, ShareAccess, CreateDisposition,
                         CreateOptions, EaBuffer, EaLength);
    POST_REALCALL
  }

  HOOK_END

  return res;
}

NTSTATUS WINAPI usvfs::hook_NtCreateFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
                                         POBJECT_ATTRIBUTES ObjectAttributes,
                                         PIO_STATUS_BLOCK IoStatusBlock,
                                         PLARGE_INTEGER AllocationSize,
                                         ULONG FileAttributes, ULONG ShareAccess,
                                         ULONG CreateDisposition, ULONG CreateOptions,
                                         PVOID EaBuffer, ULONG EaLength)
{
  NTSTATUS res = ntdll_mess_NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes,
                                         IoStatusBlock, AllocationSize, FileAttributes,
                                         ShareAccess, CreateDisposition, CreateOptions,
                                         EaBuffer, EaLength);
  if (res >= 0 && FileHandle)
    dirlisting::forgetListing(*FileHandle);
  if (res >= 0 && ObjectAttributes && FileHandle)
    trackOpenedHandle(*FileHandle, ObjectAttributes);
  return res;
}

NTSTATUS WINAPI usvfs::hook_NtClose(HANDLE Handle)
{
  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  NTSTATUS res = STATUS_NO_SUCH_FILE;

  HOOK_START_GROUP(MutExHookGroup::ALL_GROUPS)
  // the listing and search path of the handle live outside the hook context, so
  // closing takes no context lock
  dirlisting::forgetHandle(Handle);

  ntdllHandleTracker.erase(Handle);

  PRE_REALCALL
  res = ::NtClose(Handle);
  POST_REALCALL

  HOOK_END

  return res;
}

NTSTATUS WINAPI usvfs::hook_NtQueryAttributesFile(
    POBJECT_ATTRIBUTES ObjectAttributes, PFILE_BASIC_INFORMATION FileInformation)
{
  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START_GROUP(MutExHookGroup::FILE_ATTRIBUTES)
  if (!callContext.active()) {
    // called from another attribute hook (GetFileAttributesW and the like): nothing
    // would be rerouted here, so the path is neither rebuilt nor looked up under the
    // context lock
    return ::NtQueryAttributesFile(ObjectAttributes, FileInformation);
  }

  UnicodeString inPath = CreateUnicodeString(ObjectAttributes);

  RedirectionInfo redir = applyReroute(READ_CONTEXT(), callContext, inPath);
  unique_ptr_deleter<OBJECT_ATTRIBUTES> adjustedAttributes =
      makeObjectAttributes(redir, ObjectAttributes);

  PRE_REALCALL
  res = ::NtQueryAttributesFile(adjustedAttributes.get(), FileInformation);
  POST_REALCALL

  if (redir.redirected) {
    LOG_CALL()
        .addParam("source", ObjectAttributes)
        .addParam("rerouted", adjustedAttributes.get())
        .PARAMWRAP(res);
  }

  HOOK_END

  return res;
}

NTSTATUS WINAPI usvfs::hook_NtQueryFullAttributesFile(
    POBJECT_ATTRIBUTES ObjectAttributes, PFILE_NETWORK_OPEN_INFORMATION FileInformation)
{
  PreserveGetLastError ntFunctionsDoNotChangeGetLastError;

  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START_GROUP(MutExHookGroup::FILE_ATTRIBUTES)

  if (!callContext.active()) {
    return ::NtQueryFullAttributesFile(ObjectAttributes, FileInformation);
  }

  UnicodeString inPath;
  try {
    inPath = CreateUnicodeString(ObjectAttributes);
  // cov-exclude-begin: an exception while building the name (out of memory)
  } catch (const std::exception&) {
    return ::NtQueryFullAttributesFile(ObjectAttributes, FileInformation);
  }
  // cov-exclude-end

  RedirectionInfo redir = applyReroute(READ_CONTEXT(), callContext, inPath);
  unique_ptr_deleter<OBJECT_ATTRIBUTES> adjustedAttributes =
      makeObjectAttributes(redir, ObjectAttributes);

  PRE_REALCALL
  res = ::NtQueryFullAttributesFile(adjustedAttributes.get(), FileInformation);
  POST_REALCALL

  if (redir.redirected) {
    LOG_CALL()
        .addParam("source", ObjectAttributes)
        .addParam("rerouted", adjustedAttributes.get())
        .PARAMWRAP(res);
  }

  HOOK_END

  return res;
}

NTSTATUS WINAPI usvfs::hook_NtTerminateProcess(HANDLE ProcessHandle,
                                               NTSTATUS ExitStatus)
{
  // this hook is normally called when terminating another process, in which
  // case there's nothing to do
  //
  // if the current process exits normally, the ExitProcess() hook is called
  // and disconnects from the vfs; if the current process crashes, this hook
  // is not called, the process just dies
  //
  // but a process can also terminate itself, bypassing ExitProcess(), and
  // ending up here, in which case the vfs should be disconnected
  //
  // NtTerminateProcess() can be called two different ways to terminate the
  // current process:
  //   - with a valid handle for the current process, or
  //   - with -1, because that's what GetCurrentProcess() returns
  //
  // it's unclear what a NULL handle represents, the behaviour is not
  // documented anywhere, but looking at ReactOS, it's also interpreted as the
  // current process

  NTSTATUS res = STATUS_SUCCESS;

  HOOK_START

  const bool isCurrentProcess = ProcessHandle == (HANDLE)-1 || ProcessHandle == 0 ||
                                GetProcessId(ProcessHandle) == GetCurrentProcessId();

  if (isCurrentProcess) {
    usvfsDisconnectForProcessExit();
  }

  res = ::NtTerminateProcess(ProcessHandle, ExitStatus);

  HOOK_END

  return res;
}
