/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "util.h"
#include "../env.h"
#include "appconfig.h"
#include "windows_error.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QTranslator>
#include <QWidget>
#include <log.h>

#include <Windows.h>
#include <shellapi.h>

using namespace MOBase;

namespace MOShared
{

bool FileExists(const std::string& filename)
{
  DWORD dwAttrib = ::GetFileAttributesA(filename.c_str());

  return (dwAttrib != INVALID_FILE_ATTRIBUTES);
}

bool FileExists(const std::wstring& filename)
{
  DWORD dwAttrib = ::GetFileAttributesW(filename.c_str());

  return (dwAttrib != INVALID_FILE_ATTRIBUTES);
}

bool FileExists(const std::wstring& searchPath, const std::wstring& filename)
{
  std::wstringstream stream;
  stream << searchPath << "\\" << filename;
  return FileExists(stream.str());
}

std::string ToString(const std::wstring& source, bool utf8)
{
  std::string result;
  if (source.length() > 0) {
    UINT codepage = CP_UTF8;
    if (!utf8) {
      codepage = AreFileApisANSI() ? GetACP() : GetOEMCP();
    }
    int sizeRequired = ::WideCharToMultiByte(codepage, 0, &source[0], -1, nullptr, 0,
                                             nullptr, nullptr);
    if (sizeRequired == 0) {
      throw windows_error("failed to convert string to multibyte");  // cov-exclude: the conversion only fails for a string larger than 2 GB
    }
    // the size returned by WideCharToMultiByte contains zero termination IF -1 is
    // specified for the length. we don't want that \0 in the string because then the
    // length field would be wrong. Because madness
    result.resize(sizeRequired - 1, '\0');
    ::WideCharToMultiByte(codepage, 0, &source[0], (int)source.size(), &result[0],
                          sizeRequired, nullptr, nullptr);
  }

  return result;
}

std::wstring ToWString(const std::string& source, bool utf8)
{
  std::wstring result;
  if (source.length() > 0) {
    UINT codepage = CP_UTF8;
    if (!utf8) {
      codepage = AreFileApisANSI() ? GetACP() : GetOEMCP();
    }
    int sizeRequired = ::MultiByteToWideChar(
        codepage, 0, source.c_str(), static_cast<int>(source.length()), nullptr, 0);
    if (sizeRequired == 0) {
      throw windows_error("failed to convert string to wide character");  // cov-exclude: the conversion only fails for a string larger than 2 GB
    }
    result.resize(sizeRequired, L'\0');
    ::MultiByteToWideChar(codepage, 0, source.c_str(),
                          static_cast<int>(source.length()), &result[0], sizeRequired);
  }

  return result;
}

static std::locale loc("");
static auto locToLowerW = [](wchar_t in) -> wchar_t {
  return std::tolower(in, loc);
};

static auto locToLower = [](char in) -> char {
  return std::tolower(in, loc);
};

std::string& ToLowerInPlace(std::string& text)
{
  CharLowerBuffA(const_cast<CHAR*>(text.c_str()), static_cast<DWORD>(text.size()));
  return text;
}

std::string ToLowerCopy(const std::string& text)
{
  std::string result(text);
  CharLowerBuffA(const_cast<CHAR*>(result.c_str()), static_cast<DWORD>(result.size()));
  return result;
}

std::wstring& ToLowerInPlace(std::wstring& text)
{
  CharLowerBuffW(const_cast<WCHAR*>(text.c_str()), static_cast<DWORD>(text.size()));
  return text;
}

std::wstring ToLowerCopy(const std::wstring& text)
{
  std::wstring result(text);
  CharLowerBuffW(const_cast<WCHAR*>(result.c_str()), static_cast<DWORD>(result.size()));
  return result;
}

std::wstring ToLowerCopy(std::wstring_view text)
{
  std::wstring result(text.begin(), text.end());
  ToLowerInPlace(result);
  return result;
}

bool CaseInsensitiveEqual(const std::wstring& lhs, const std::wstring& rhs)
{
  return (lhs.length() == rhs.length()) &&
         std::equal(lhs.begin(), lhs.end(), rhs.begin(),
                    [](wchar_t lhs, wchar_t rhs) -> bool {
                      return std::tolower(lhs, loc) == std::tolower(rhs, loc);
                    });
}

VS_FIXEDFILEINFO GetFileVersion(const std::wstring& fileName)
{
  DWORD handle = 0UL;
  DWORD size   = ::GetFileVersionInfoSizeW(fileName.c_str(), &handle);
  if (size == 0) {
    throw windows_error("failed to determine file version info size");
  }

  boost::scoped_array<char> buffer(new char[size]);
  handle = 0UL;
  if (!::GetFileVersionInfoW(fileName.c_str(), handle, size, buffer.get())) {
    throw windows_error("failed to determine file version info");  // cov-exclude: the size just came back, the read fails only if the file changes in between
  }

  void* versionInfoPtr   = nullptr;
  UINT versionInfoLength = 0;
  if (!::VerQueryValue(buffer.get(), L"\\", &versionInfoPtr, &versionInfoLength)) {
    throw windows_error("failed to determine file version");  // cov-exclude: GetFileVersionInfoSize already refuses a block with no fixed part
  }

  VS_FIXEDFILEINFO result = *(VS_FIXEDFILEINFO*)versionInfoPtr;
  return result;
}

std::wstring GetFileVersionString(const std::wstring& fileName)
{
  DWORD handle = 0UL;
  DWORD size   = ::GetFileVersionInfoSizeW(fileName.c_str(), &handle);
  if (size == 0) {
    throw windows_error("failed to determine file version info size");
  }

  boost::scoped_array<char> buffer(new char[size]);
  handle = 0UL;
  if (!::GetFileVersionInfoW(fileName.c_str(), handle, size, buffer.get())) {
    throw windows_error("failed to determine file version info");  // cov-exclude: the size just came back, the read fails only if the file changes in between
  }

  LPVOID strBuffer = nullptr;
  UINT strLength   = 0;
  if (!::VerQueryValue(buffer.get(), L"\\StringFileInfo\\040904B0\\ProductVersion",
                       &strBuffer, &strLength)) {
    throw windows_error("failed to determine file version");
  }

  return std::wstring((LPCTSTR)strBuffer);
}

VersionInfo createVersionInfo()
{
  VS_FIXEDFILEINFO version = GetFileVersion(env::thisProcessPath().native());

  if (version.dwFileFlags & VS_FF_PRERELEASE) {
    // Pre-release builds need annotating
    QString versionString =
        QString::fromStdWString(GetFileVersionString(env::thisProcessPath().native()));

    // The pre-release flag can be set without the string specifying what type of
    // pre-release
    bool noLetters = true;
    for (QChar character : versionString) {
      if (character.isLetter()) {
        noLetters = false;
        break;
      }
    }

    if (noLetters) {
      // Default to pre-alpha when release type is unspecified
      return VersionInfo(
          version.dwFileVersionMS >> 16, version.dwFileVersionMS & 0xFFFF,
          version.dwFileVersionLS >> 16, version.dwFileVersionLS & 0xFFFF,
          VersionInfo::RELEASE_PREALPHA);
    } else {
      // Trust the string to make sense
      return VersionInfo(versionString);
    }
  } else {
    // Non-pre-release builds just need their version numbers reading
    return VersionInfo(version.dwFileVersionMS >> 16, version.dwFileVersionMS & 0xFFFF,
                       version.dwFileVersionLS >> 16, version.dwFileVersionLS & 0xFFFF);
  }
}

ShellRemoveResult shellRemove(const QStringList& paths, bool recycle, QWidget* parent)
{
  ShellRemoveResult result;
  if (paths.isEmpty()) {
    return result;
  }

  std::wstring from;
  for (const QString& path : paths) {
    from += QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    from.push_back(L'\0');
  }

  SHFILEOPSTRUCTW operation{};
  operation.hwnd   = parent != nullptr ? reinterpret_cast<HWND>(parent->winId()) : nullptr;
  operation.wFunc  = FO_DELETE;
  operation.pFrom  = from.c_str();
  operation.fFlags = FOF_NOCONFIRMATION;
  if (recycle) {
    operation.fFlags |= FOF_ALLOWUNDO | FOF_WANTNUKEWARNING;
  }
  result.error   = ::SHFileOperationW(&operation);
  result.aborted = operation.fAnyOperationsAborted;

  for (const QString& path : paths) {
    if (QFileInfo::exists(path)) {
      result.remaining.append(path);  // cov-exclude: a path survives only when another program holds it open, and the shell then asks in a dialog of its own that a test can't answer
    }
  }
  return result;
}

void SetThisThreadName(const QString& s)
{
  using SetThreadDescriptionType = HRESULT(HANDLE hThread, PCWSTR lpThreadDescription);

  static SetThreadDescriptionType* SetThreadDescription = [] {
    SetThreadDescriptionType* p = nullptr;

    env::LibraryPtr kernel32(LoadLibraryW(L"kernel32.dll"));
    if (!kernel32) {
      return p;  // cov-exclude: kernel32.dll is always loaded
    }

    p = reinterpret_cast<SetThreadDescriptionType*>(
        GetProcAddress(kernel32.get(), "SetThreadDescription"));

    return p;
  }();

  if (SetThreadDescription) {
    SetThreadDescription(GetCurrentThread(), s.toStdWString().c_str());
  }
}

}  // namespace MOShared

static std::vector<QTranslator*> g_translators;
static QString g_language;

void InstallLanguageTranslator(const QString& name)
{
  auto* translator     = new QTranslator(qApp);
  const QString file   = name + "_" + g_language;
  if (!translator->load(file, qApp->applicationDirPath() + "/translations")) {
    // English needs no translation files
    if (!g_language.contains(QRegularExpression("^(EN|en)([_-].*)?$"))) {
      log::debug("localization file {} not found", file);
    }
  }

  qApp->installTranslator(translator);
  g_translators.push_back(translator);
}

void InstallLanguageTranslators(const QString& language)
{
  // Translators left from a previous language would still answer for strings
  // the new language does not translate, so remove every one first.
  for (QTranslator* translator : g_translators) {
    qApp->removeTranslator(translator);
    translator->deleteLater();
  }
  g_translators.clear();

  g_language = language;
  qApp->setProperty("mo2Language", language);
  // numbers, sizes and dates in the interface's language too, so a count's
  // grouping and a size's decimal separator agree ("1.530.879" with "54,48 GB")
  QLocale::setDefault(language.isEmpty() ? QLocale::system() : QLocale(language));

  // Qt searches the most recently installed translator first, so the Revamped
  // file can supply strings that MO2's own files do not translate.
  InstallLanguageTranslator("qt");
  InstallLanguageTranslator("qtbase");
  InstallLanguageTranslator(QString::fromStdWString(AppConfig::translationPrefix()));
  InstallLanguageTranslator("revamped");
}

bool isNxmLink(const QString& link)
{
  return link.startsWith("nxm://", Qt::CaseInsensitive);
}
