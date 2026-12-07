#pragma once

// Directory listings of virtualized folders, behind the NtQueryDirectoryFile(Ex)
// hooks.
//
// A listing is made on the first query of a directory handle: the entries on disk come
// first (read through the handle, without those that a mapping replaces), then the
// mapped ones. The mapped entries are grouped by the real folder they live in, and each
// real folder is read once per listing, with as many records per read as the system
// gives, rather than opening, querying and closing it once per entry as before. The
// caller's buffer is filled with as many records as fit.
//
// The listings, and the search paths of directory handles, are kept here rather than
// in the hook context, so that closing a handle no longer takes the context lock.

#include <dllimport.h>
#include <ntdll_declarations.h>

#include <string>

namespace usvfs::dirlisting
{

struct Query
{
  HANDLE handle;
  HANDLE event;
  PIO_APC_ROUTINE apcRoutine;
  PVOID apcContext;
  PIO_STATUS_BLOCK statusBlock;
  PVOID buffer;
  ULONG length;
  FILE_INFORMATION_CLASS informationClass;
  // SL_* flags, as NtQueryDirectoryFileEx takes them
  ULONG flags;
  PUNICODE_STRING fileName;
  // whether the caller came through NtQueryDirectoryFileEx
  bool ex;
};

// Passes a query on to ntdll as it came.
NTSTATUS queryNative(const Query& query);

// Answers a query of a hooked caller (the hook group is held by the caller).
NTSTATUS query(const Query& query);

// The path a directory handle was opened with, before any reroute, for its listing.
void rememberSearchPath(HANDLE handle, const std::wstring& path);

// Drops what is kept for a handle that is being closed. Takes no lock of the hook
// context.
void forgetHandle(HANDLE handle) noexcept;

// Drops the listing of a handle value that a new open has given out again, in case
// its previous handle was closed without NtClose.
void forgetListing(HANDLE handle) noexcept;

// Whether the calling thread is opening a folder for a listing itself, which the open
// hooks pass straight to ntdll.
bool isInternalOpen();

// Whether a name matches the pattern of a query, both upper case, as
// RtlIsNameInExpression matches them: * and ?, and the DOS wildcards FindFirstFile
// turns patterns into (< for *, > for ?, " for .). For systems without
// RtlIsNameInExpression (Wine 10).
DLLEXPORT bool matchesDosPattern(const wchar_t* pattern, const wchar_t* name);

}  // namespace usvfs::dirlisting
