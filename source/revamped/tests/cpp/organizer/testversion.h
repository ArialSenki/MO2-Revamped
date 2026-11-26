// MO2 Revamped: builds a version resource (VS_VERSIONINFO) and writes it into a copy of a
// PE file with UpdateResource, so a test can read version information of exactly the
// shape it needs (not shipped).
#pragma once

#include <Windows.h>

#include <QDir>
#include <QFile>
#include <QString>

#include <string>
#include <utility>
#include <vector>

namespace kit
{
using Bytes = std::vector<BYTE>;

inline void put16(Bytes& b, WORD v)
{
  b.push_back(static_cast<BYTE>(v & 0xff));
  b.push_back(static_cast<BYTE>(v >> 8));
}

inline void put32(Bytes& b, DWORD v)
{
  put16(b, static_cast<WORD>(v & 0xffff));
  put16(b, static_cast<WORD>(v >> 16));
}

inline void align4(Bytes& b)
{
  while (b.size() % 4 != 0) {
    b.push_back(0);
  }
}

// a version block: length, value length, type, key, value, children; the length
// leaves out the padding after the block and the next block starts aligned
inline Bytes verBlock(const std::wstring& key, WORD type, WORD valueLength, const Bytes& value,
                      const std::vector<Bytes>& kids)
{
  Bytes b;
  put16(b, 0);
  put16(b, valueLength);
  put16(b, type);
  for (wchar_t c : key) {
    put16(b, c);
  }
  put16(b, 0);
  align4(b);
  b.insert(b.end(), value.begin(), value.end());
  for (const auto& k : kids) {
    align4(b);
    b.insert(b.end(), k.begin(), k.end());
  }
  b[0] = static_cast<BYTE>(b.size() & 0xff);
  b[1] = static_cast<BYTE>(b.size() >> 8);
  return b;
}

inline Bytes verString(const std::wstring& key, const std::wstring& value)
{
  Bytes v;
  for (wchar_t c : value) {
    put16(v, c);
  }
  put16(v, 0);
  return verBlock(key, 1, static_cast<WORD>(value.size() + 1), v, {});
}

struct VersionOptions
{
  DWORD signature = 0xFEEF04BD;
  DWORD fileFlags = 0;
  WORD major = 1, minor = 2, patch = 3, build = 4;
  DWORD dateMS = 0, dateLS = 0;
  // the string table: its key, and its strings
  std::wstring language = L"040904B0";
  std::vector<std::pair<std::wstring, std::wstring>> strings;
  // a VarFileInfo\Translation of this language and code page
  bool translation = false;
  // ... with a value too short to hold a language and a code page
  bool shortTranslation = false;
  WORD transLanguage = 0x0409, transCodePage = 0x04B0;
};

inline Bytes versionBlob(const VersionOptions& o)
{
  Bytes value;
  put32(value, o.signature);
  put32(value, 0x00010000);
  put32(value, (DWORD(o.major) << 16) | o.minor);
  put32(value, (DWORD(o.patch) << 16) | o.build);
  put32(value, (DWORD(o.major) << 16) | o.minor);
  put32(value, (DWORD(o.patch) << 16) | o.build);
  put32(value, 0x3f);
  put32(value, o.fileFlags);
  put32(value, VOS_NT_WINDOWS32);
  put32(value, VFT_APP);
  put32(value, 0);
  put32(value, o.dateMS);
  put32(value, o.dateLS);

  std::vector<Bytes> tables;
  std::vector<Bytes> strings;
  for (const auto& s : o.strings) {
    strings.push_back(verString(s.first, s.second));
  }
  std::vector<Bytes> kids;
  kids.push_back(verBlock(L"StringFileInfo", 1, 0, {}, {verBlock(o.language, 1, 0, {}, strings)}));
  if (o.translation) {
    Bytes t;
    put16(t, o.transLanguage);
    if (!o.shortTranslation) {
      put16(t, o.transCodePage);
    }
    kids.push_back(verBlock(L"VarFileInfo", 1, 0, {},
                            {verBlock(L"Translation", 0, static_cast<WORD>(t.size()), t, {})}));
  }
  return verBlock(L"VS_VERSION_INFO", 0, static_cast<WORD>(value.size()), value, kids);
}

// a copy of `source` named `name` in `dir` with the resource written into it; empty when
// that failed
inline QString withVersion(const QString& source, const QString& dir, const QString& name,
                           const Bytes& blob)
{
  const QString target = dir + "/" + name;
  QFile::remove(target);
  if (!QFile::copy(source, target)) {
    return {};
  }
  const auto wtarget = QDir::toNativeSeparators(target).toStdWString();
  HANDLE h           = ::BeginUpdateResourceW(wtarget.c_str(), FALSE);
  if (!h) {
    return {};
  }
  const bool ok = ::UpdateResourceW(h, RT_VERSION, MAKEINTRESOURCEW(1),
                                    MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                    const_cast<BYTE*>(blob.data()), static_cast<DWORD>(blob.size()));
  const bool ended = ::EndUpdateResourceW(h, ok ? FALSE : TRUE);
  return (ok && ended) ? target : QString();
}

// this exe's own path
inline QString selfPath()
{
  wchar_t self[MAX_PATH * 2] = {};
  ::GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
  return QString::fromWCharArray(self);
}
}  // namespace kit
