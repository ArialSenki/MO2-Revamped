#include "pathnormalize.h"

#include "winapi.h"

namespace usvfs::shared
{

namespace
{

  bool isSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }

  // case-insensitive ASCII prefix test
  bool hasPrefix(std::wstring_view path, std::wstring_view prefix)
  {
    if (path.size() < prefix.size()) {
      return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
      if (towlower(path[i]) != towlower(prefix[i])) {
        return false;
      }
    }
    return true;
  }

  // the end of the component that starts at pos
  size_t componentEnd(std::wstring_view path, size_t pos)
  {
    while (pos < path.size() && !isSeparator(path[pos])) {
      ++pos;
    }
    return pos;
  }

  // the end of `server\share` starting at pos
  size_t shareEnd(std::wstring_view path, size_t pos)
  {
    pos = componentEnd(path, pos);
    return pos < path.size() ? componentEnd(path, pos + 1) : pos;
  }

  std::wstring currentDirectory()
  {
    std::wstring result(MAX_PATH, L'\0');
    for (;;) {
      const DWORD length =
          ::GetCurrentDirectoryW(static_cast<DWORD>(result.size()), result.data());
      if (length == 0) {
        return {};  // cov-exclude: GetCurrentDirectory fails
      }
      if (length < result.size()) {
        result.resize(length);
        return result;
      }
      // too small: `length` is the size needed, terminator included
      // cov-exclude-begin: a current folder longer than MAX_PATH, which Windows only allows with long paths switched on for the process
      result.resize(length);
    }
      // cov-exclude-end
  }

}  // namespace

std::wstring normalizePathLexically(std::wstring_view path)
{
  std::wstring result;
  result.reserve(path.size());

  size_t pos = 0;

  // the root, which `..` never removes; `absolute` when it ends with a separator
  if (path.size() >= 2 && path[1] == L':') {
    result.append(path.substr(0, 2));
    pos = 2;
    if (pos < path.size() && isSeparator(path[pos])) {
      result += L'\\';
    }
  } else if (path.size() >= 2 && isSeparator(path[0]) && isSeparator(path[1])) {
    // \\server\ (UNC) or \\.\ (devices): the server name is part of the root
    result += L"\\\\";
    pos = 2;
    while (pos < path.size() && !isSeparator(path[pos])) {
      result += path[pos++];
    }
    result += L'\\';
  } else if (!path.empty() && isSeparator(path[0])) {
    result += L'\\';
  }

  const size_t rootLength = result.size();
  const bool absolute     = rootLength > 0 && result.back() == L'\\';

  // the components after the root, each one appended with a separator before it
  // (except the first); `..` cuts the last one off again
  size_t components = 0;
  size_t keptDotDots = 0;  // leading `..` kept in a relative path

  while (pos < path.size()) {
    while (pos < path.size() && isSeparator(path[pos])) {
      ++pos;
    }
    const size_t begin = pos;
    while (pos < path.size() && !isSeparator(path[pos])) {
      ++pos;
    }
    const std::wstring_view component = path.substr(begin, pos - begin);

    if (component.empty() || component == L".") {
      continue;
    }

    if (component == L"..") {
      if (components > keptDotDots) {
        // remove the last component and the separator before it
        const size_t lastSeparator = result.find_last_of(L'\\');
        const size_t cut =
            (lastSeparator == std::wstring::npos || lastSeparator < rootLength)
                ? rootLength
                : lastSeparator;
        result.resize(cut);
        --components;
        continue;
      }
      if (absolute) {
        // nothing above the root
        continue;
      }
      ++keptDotDots;
    }

    if (components > 0) {
      result += L'\\';
    }
    result.append(component);
    ++components;
  }

  return result;
}

std::wstring pathRootName(std::wstring_view path)
{
  if (hasPrefix(path, LR"(\\?\)") || hasPrefix(path, LR"(\??\)") ||
      hasPrefix(path, LR"(\\.\)")) {
    if (hasPrefix(path.substr(4), L"UNC") && path.size() > 7 && isSeparator(path[7])) {
      return std::wstring(path.substr(0, shareEnd(path, 8)));
    }
    if (path.size() >= 6 && path[5] == L':') {
      return std::wstring(path.substr(0, 6));
    }
    // a volume or a device
    return std::wstring(path.substr(0, componentEnd(path, 4)));
  }
  if (path.size() >= 2 && path[1] == L':') {
    return std::wstring(path.substr(0, 2));
  }
  if (path.size() >= 2 && isSeparator(path[0]) && isSeparator(path[1])) {
    return std::wstring(path.substr(0, shareEnd(path, 2)));
  }
  return {};
}

std::wstring normalizePath(std::wstring_view path)
{
  if (hasPrefix(path, LR"(\\?\)") || hasPrefix(path, LR"(\??\)")) {
    return normalizePathLexically(path.substr(4));
  }

  // a drive's administrative share: a letter and "$", then a separator or the end
  // ("\\localhost\C$" is the drive's root; "C$x" or "1$" are ordinary shares)
  if ((hasPrefix(path, LR"(\\localhost\)") || hasPrefix(path, LR"(\\127.0.0.1\)")) &&
      path.size() > 13 && path[13] == L'$' &&
      ((path[12] >= L'A' && path[12] <= L'Z') || (path[12] >= L'a' && path[12] <= L'z')) &&
      (path.size() == 14 || isSeparator(path[14]))) {
    std::wstring local;
    local.reserve(path.size() - 11);
    local += towupper(path[12]);
    local += L':';
    local += L'\\';
    local.append(path.substr(14));
    return normalizePathLexically(local);
  }

  if (path.empty() || (path.size() >= 2 && path[1] == L':')) {
    return normalizePathLexically(path);
  }

  if (isSeparator(path[0])) {
    // rooted on the current drive, or UNC: Windows knows best
    const std::wstring copy(path);
    return normalizePathLexically(winapi::wide::getFullPathName(copy.c_str()).first);
  }

  std::wstring full = currentDirectory();
  if (!full.empty() && !isSeparator(full.back())) {
    full += L'\\';
  }
  full.append(path);
  return normalizePathLexically(full);
}

}  // namespace usvfs::shared
