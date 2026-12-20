#pragma once

#include <string>
#include <string_view>

namespace usvfs::shared
{

// makes a path absolute and lexically normal the way the hooks look paths up in the
// virtual tree, in one pass over the string:
//
//  - `\\?\` and `\??\` are dropped (what follows is used as it is, `\\?\UNC\...`
//    included)
//  - `\\localhost\C$\...` and `\\127.0.0.1\C$\...` become `C:\...`
//  - a path with a drive letter (`C:\...`, and drive-relative `C:...`) keeps it
//  - a path starting with a separator (`\...`, UNC `\\server\share\...`, `\\.\...`)
//    goes through GetFullPathNameW
//  - any other path is relative to the current directory
//
// then `.` and empty components are dropped, `..` removes the component before it
// (never the root: `C:\..` is `C:\`), every separator becomes `\`, and there's no
// trailing separator except on a root (`C:\`)
std::wstring normalizePath(std::wstring_view path);

// the lexical part of normalizePath() alone, for a path that's already absolute
std::wstring normalizePathLexically(std::wstring_view path);

// the root a name rooted on it (`\name`) goes under, with no trailing separator:
// `C:` for `C:\dir`, `\\server\share` for `\\server\share\dir` (not `\\server`, as
// boost's and std's root_name() give), `\\?\C:` and `\\?\UNC\server\share` for the
// long forms (`\??\` and `\\.\` alike); empty for a path with no root name
std::wstring pathRootName(std::wstring_view path);

}  // namespace usvfs::shared
