#include "winrarfallback.h"
#include "winrarbudget.h"

#include <log.h>
#include <utility.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <thread>

#include <QCoreApplication>
#include <QDir>
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUuid>
#include <QVersionNumber>
#include <QProgressDialog>
#include <QScopeGuard>
#include <QSettings>
#include <QSet>
#include <QStorageInfo>

#include <windows.h>
#include <aclapi.h>
#include <userenv.h>
#pragma comment(lib, "userenv.lib")
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#include "envmodule.h"

using namespace MOBase;

namespace
{

QString tr(const char* text)
{
  return QCoreApplication::translate("WinRARFallback", text);
}

// Include the per-extraction SID on private synchronization objects created
// by this token. Leave the parent token and existing objects untouched.
bool grantPrivateObjects(HANDLE token, PSID sid)
{
  DWORD bytes = 0;
  ::GetTokenInformation(token, TokenDefaultDacl, nullptr, 0, &bytes);
  std::vector<BYTE> storage(bytes);
  auto* original = reinterpret_cast<TOKEN_DEFAULT_DACL*>(storage.data());
  if (!bytes || !::GetTokenInformation(token, TokenDefaultDacl, original, bytes,
                                        &bytes) || !original->DefaultDacl) {
    return false;
  }
  EXPLICIT_ACCESSW access{};
  access.grfAccessMode = GRANT_ACCESS;
  access.grfAccessPermissions = GENERIC_ALL;
  ::BuildTrusteeWithSidW(&access.Trustee, sid);
  TOKEN_DEFAULT_DACL updated{};
  if (::SetEntriesInAclW(1, &access, original->DefaultDacl,
                         &updated.DefaultDacl) != ERROR_SUCCESS) {
    return false;
  }
  const auto release = qScopeGuard([&] { ::LocalFree(updated.DefaultDacl); });
  return ::SetTokenInformation(token, TokenDefaultDacl, &updated, sizeof(updated));
}

// The console extractor works with a write-restricted token. The desktop
// build needs system services that do not start with that kind of token.
env::HandlePtr restrictWrites(HANDLE source, PSID sid)
{
  DWORD size = 0;
  SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
  if (!::InitializeSid(sid, &authority, 5)) {
    return {};
  }
  *::GetSidSubAuthority(sid, 0) = SECURITY_NT_NON_UNIQUE;
  for (DWORD i = 1; i <= 4; ++i) {
    *::GetSidSubAuthority(sid, i) = QRandomGenerator::system()->generate();
  }
  // The window station is secured to the current logon, not an account
  // or group shared across sessions.
  alignas(TOKEN_GROUPS) BYTE session[sizeof(TOKEN_GROUPS) + SECURITY_MAX_SID_SIZE]{};
  auto* logon = reinterpret_cast<TOKEN_GROUPS*>(session);
  if (!::GetTokenInformation(source, TokenLogonSid, session, sizeof(session), &size) ||
      logon->GroupCount != 1 ||
      (logon->Groups[0].Attributes & SE_GROUP_LOGON_ID) != SE_GROUP_LOGON_ID) {
    return {};
  }
  PSID sessionSid = logon->Groups[0].Sid;
  SID_AND_ATTRIBUTES restrictions[] = {{sid, 0}, {sessionSid, 0}};
  HANDLE limited = nullptr;
  if (!::CreateRestrictedToken(source, DISABLE_MAX_PRIVILEGE | WRITE_RESTRICTED,
                               0, nullptr, 0, nullptr, 2, restrictions, &limited)) {
    return {};
  }
  env::HandlePtr restricted(limited);
  // A restricted parent can cause Windows to intersect the two lists.
  alignas(TOKEN_GROUPS) BYTE groups[sizeof(TOKEN_GROUPS) + sizeof(SID_AND_ATTRIBUTES) +
                                    2 * SECURITY_MAX_SID_SIZE]{};
  auto* list = reinterpret_cast<TOKEN_GROUPS*>(groups);
  if (!::GetTokenInformation(limited, TokenRestrictedSids, groups, sizeof(groups),
                             &size) ||
      list->GroupCount != 2) {
    return {};
  }
  const auto contains = [&](PSID expected) {
    return ::EqualSid(list->Groups[0].Sid, expected) ||
           ::EqualSid(list->Groups[1].Sid, expected);
  };
  if (!contains(sid) || !contains(sessionSid) || !grantPrivateObjects(limited, sid)) {
    return {};
  }

  alignas(SID) BYTE low[SECURITY_MAX_SID_SIZE]{};
  size = sizeof(low);
  TOKEN_MANDATORY_LABEL label{{low, SE_GROUP_INTEGRITY}};
  if (!::CreateWellKnownSid(WinLowLabelSid, nullptr, low, &size) ||
      !::SetTokenInformation(limited, TokenIntegrityLevel, &label,
                             sizeof(label) + ::GetLengthSid(low))) {
    return {};
  }
  return restricted;
}

// Windows checks writes against both the user's normal rights and the
// restricting SIDs. Give a fresh SID access only to a newly created tree.
// Never add an ACE to the user's archive, WinRAR installation or temp folder.
env::HandlePtr createExtractionFolder(const std::wstring& path, PSID sid,
                                      bool container, bool readOnly = false)
{
  HANDLE source = nullptr;
  constexpr DWORD access = TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY |
                           TOKEN_ADJUST_DEFAULT;
  if (!::OpenProcessToken(::GetCurrentProcess(), container ? TOKEN_QUERY : access, &source)) {
    return {};
  }
  env::HandlePtr token(source);
  alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
  DWORD size = 0;
  if (!::GetTokenInformation(source, TokenUser, user, sizeof(user), &size)) {
    return {};
  }

  if (!container) {
    token = restrictWrites(source, sid);
    if (!token) {
      return {};
    }
  }
  constexpr DWORD inherit = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  alignas(SID) BYTE low[SECURITY_MAX_SID_SIZE]{};
  size = sizeof(low);
  alignas(ACL) BYTE labelBuffer[sizeof(ACL) + sizeof(SYSTEM_MANDATORY_LABEL_ACE) +
                                SECURITY_MAX_SID_SIZE]{};
  PACL labels = reinterpret_cast<PACL>(labelBuffer);
  if (!::CreateWellKnownSid(WinLowLabelSid, nullptr, low, &size) ||
      !::InitializeAcl(labels, sizeof(labelBuffer), ACL_REVISION) ||
      !::AddMandatoryAce(labels, ACL_REVISION, inherit,
                         SYSTEM_MANDATORY_LABEL_NO_WRITE_UP, low)) {
    return {};
  }

  constexpr DWORD modify = FILE_GENERIC_READ | FILE_GENERIC_WRITE |
                           FILE_GENERIC_EXECUTE | FILE_DELETE_CHILD;
  alignas(ACL) BYTE buffer[sizeof(ACL) +
                           3 * (sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE)]{};
  PACL acl = reinterpret_cast<PACL>(buffer);
  SECURITY_DESCRIPTOR descriptor{};
  SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
  if (!::InitializeAcl(acl, sizeof(buffer), ACL_REVISION) ||
      !::AddAccessAllowedAceEx(acl, ACL_REVISION, inherit, FILE_ALL_ACCESS,
                               reinterpret_cast<TOKEN_USER*>(user)->User.Sid) ||
      !::AddAccessAllowedAceEx(acl, ACL_REVISION, inherit,
                               readOnly ? FILE_GENERIC_READ | FILE_GENERIC_EXECUTE : modify, sid) ||
      (!readOnly && !::AddAccessAllowedAceEx(acl, ACL_REVISION, inherit | INHERIT_ONLY_ACE,
                                             DELETE, sid)) ||
      !::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
      !::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
      !::SetSecurityDescriptorSacl(&descriptor, TRUE, labels, FALSE) ||
      !::SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED,
                                      SE_DACL_PROTECTED) ||
      !::CreateDirectoryW(path.c_str(), &attributes)) {
    return {};
  }
  return token;
}

// Pin the directory until the extractor has exited. Require a local volume
// (network shares have no volume GUID) which enforces access control lists.
env::HandlePtr pinExtractionFolder(const std::wstring& path)
{
  env::HandlePtr folder(::CreateFileW(
      path.c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE,
      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
      nullptr));
  BY_HANDLE_FILE_INFORMATION info{};
  DWORD flags = 0;
  wchar_t volumePath[MAX_PATH]{};
  if (folder.get() == INVALID_HANDLE_VALUE ||
      !::GetFileInformationByHandle(folder.get(), &info) ||
      !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
      (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
      !::GetFinalPathNameByHandleW(folder.get(), volumePath, MAX_PATH, VOLUME_NAME_GUID) ||
      !::GetVolumeInformationByHandleW(folder.get(), nullptr, 0, nullptr, nullptr,
                                       &flags, nullptr, 0) ||
      !(flags & FILE_PERSISTENT_ACLS)) {
    return {};
  }
  PACL labels = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (::GetSecurityInfo(folder.get(), SE_FILE_OBJECT, LABEL_SECURITY_INFORMATION,
                        nullptr, nullptr, nullptr, &labels, &descriptor) != ERROR_SUCCESS) {
    return {};
  }
  const auto release = qScopeGuard([&] { ::LocalFree(descriptor); });
  void* entry = nullptr;
  if (!labels || labels->AceCount != 1 || !::GetAce(labels, 0, &entry)) {
    return {};
  }
  auto* label = static_cast<SYSTEM_MANDATORY_LABEL_ACE*>(entry);
  constexpr BYTE inherit = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  if (label->Header.AceType != SYSTEM_MANDATORY_LABEL_ACE_TYPE ||
      (label->Header.AceFlags & (inherit | INHERIT_ONLY_ACE)) != inherit ||
      !(label->Mask & SYSTEM_MANDATORY_LABEL_NO_WRITE_UP) ||
      !::IsWellKnownSid(&label->SidStart, WinLowLabelSid)) {
    return {};
  }
  return folder;
}

// A GUI executable initializes USER32 even with all prompts disabled. Give
// the worker a new desktop on our station without changing any existing
// desktop or station. No desktop switch, input, hooks or handle inheritance.
HDESK prepareDesktop(HANDLE token, PSID sid, std::wstring& fullName)
{
  wchar_t station[MAX_PATH]{};
  alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
  DWORD size = 0;
  if (!::GetUserObjectInformationW(::GetProcessWindowStation(), UOI_NAME,
                                   station, sizeof(station), &size) || !*station ||
      !::GetTokenInformation(token, TokenUser, user, sizeof(user), &size)) {
    return nullptr;
  }

  constexpr DWORD access = DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU |
                           DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS |
                           DESKTOP_ENUMERATE | READ_CONTROL;
  alignas(ACL) BYTE buffer[sizeof(ACL) +
                           2 * (sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE)]{};
  PACL acl = reinterpret_cast<PACL>(buffer);
  alignas(SID) BYTE low[SECURITY_MAX_SID_SIZE]{};
  size = sizeof(low);
  alignas(ACL) BYTE labelBuffer[sizeof(ACL) + sizeof(SYSTEM_MANDATORY_LABEL_ACE) +
                                SECURITY_MAX_SID_SIZE]{};
  PACL labels = reinterpret_cast<PACL>(labelBuffer);
  SECURITY_DESCRIPTOR descriptor{};
  SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
  if (!::CreateWellKnownSid(WinLowLabelSid, nullptr, low, &size) ||
      !::InitializeAcl(labels, sizeof(labelBuffer), ACL_REVISION) ||
      !::AddMandatoryAce(labels, ACL_REVISION, 0, SYSTEM_MANDATORY_LABEL_NO_WRITE_UP, low) ||
      !::InitializeAcl(acl, sizeof(buffer), ACL_REVISION) ||
      !::AddAccessAllowedAce(acl, ACL_REVISION, access,
                             reinterpret_cast<TOKEN_USER*>(user)->User.Sid) ||
      !::AddAccessAllowedAce(acl, ACL_REVISION, access, sid) ||
      !::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
      !::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
      !::SetSecurityDescriptorSacl(&descriptor, TRUE, labels, FALSE) ||
      !::SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) {
    return nullptr;
  }

  const auto name = L"MO2_Pruebas_" + QUuid::createUuid().toString(QUuid::Id128).toStdWString();
  fullName = std::wstring(station) + L"\\" + name;
  HDESK desktop = nullptr;
  DWORD error = ERROR_SUCCESS;
  // CreateDesktopW can attach the calling thread. Only use a fresh, short-
  // lived thread that has never owned windows or handled user input.
  std::thread create([&] {
    if (HDESK existing = ::OpenDesktopW(name.c_str(), 0, FALSE, DESKTOP_READOBJECTS)) {
      ::CloseDesktop(existing);
      error = ERROR_ALREADY_EXISTS;
      return;
    }
    error = ::GetLastError();
    if (error != ERROR_FILE_NOT_FOUND) {
      return;
    }
    desktop = ::CreateDesktopW(name.c_str(), nullptr, nullptr, 0, access, &attributes);
    error = desktop ? ERROR_SUCCESS : ::GetLastError();
  });
  create.join();
  if (!desktop) {
    log::warn("could not create private WinRAR desktop (Windows error {})", error);
    return nullptr;
  }

  // CreateDesktopW can open an existing desktop. Confirm the unique grant
  // on the returned object before handing its name to a restricted process.
  PSECURITY_DESCRIPTOR actual = nullptr;
  PACL grants = nullptr;
  error = ::GetSecurityInfo(desktop, SE_WINDOW_OBJECT, DACL_SECURITY_INFORMATION,
                            nullptr, nullptr, &grants, nullptr, &actual);
  const auto release = qScopeGuard([&] { ::LocalFree(actual); });
  if (error == ERROR_SUCCESS && grants) {
    for (DWORD i = 0; i < grants->AceCount; ++i) {
      void* entry = nullptr;
      if (::GetAce(grants, i, &entry)) {
        auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(entry);
        if (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
            (ace->Mask & access) == access && ::EqualSid(&ace->SidStart, sid)) {
          return desktop;
        }
      }
    }
  }
  ::CloseDesktop(desktop);
  log::warn("could not verify private WinRAR desktop (Windows error {})", error);
  return nullptr;
}

// Check the signer of the same file and signature that Windows just trusted.
// No network retrieval, prompts or independent certificate-store lookup.
bool winrarPublisher(HANDLE file, const std::wstring& path)
{
  WINTRUST_FILE_INFO subject{};
  subject.cbStruct = sizeof(subject);
  subject.pcwszFilePath = path.c_str();
  subject.hFile = file;
  WINTRUST_DATA trust{};
  trust.cbStruct = sizeof(trust);
  trust.dwUIChoice = WTD_UI_NONE;
  trust.dwUnionChoice = WTD_CHOICE_FILE;
  trust.pFile = &subject;
  trust.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_DISABLE_MD2_MD4;
  trust.dwStateAction = WTD_STATEACTION_VERIFY;
  GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  const auto release = qScopeGuard([&] {
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    ::WinVerifyTrust(nullptr, &policy, &trust);
  });
  if (::WinVerifyTrust(nullptr, &policy, &trust) != ERROR_SUCCESS || !trust.hWVTStateData) {
    return false;
  }
  const auto state = reinterpret_cast<decltype(&::WTHelperProvDataFromStateData)>(
      ::GetProcAddress(::GetModuleHandleW(L"wintrust.dll"), "WTHelperProvDataFromStateData"));
  const auto* provider = state ? state(trust.hWVTStateData) : nullptr;
  if (!provider || !provider->csSigners || !provider->pasSigners) {
    return false;
  }
  const auto& signer = provider->pasSigners[0];
  if (signer.dwError || !signer.csCertChain || !signer.pasCertChain ||
      !signer.pasCertChain[0].pCert) {
    return false;
  }
  char oid[] = szOID_COMMON_NAME;
  wchar_t name[256]{};
  constexpr wchar_t expected[] = L"win.rar GmbH";
  return ::CertGetNameStringW(signer.pasCertChain[0].pCert, CERT_NAME_ATTR_TYPE, 0,
                              oid, name, std::size(name)) == std::size(expected) &&
         std::wcscmp(name, expected) == 0;
}

// Keep the local directories and files pinned until CreateProcessAsUserW.
// Never accept a junction, symlink or multiply linked executable.
struct ExtractorFiles
{
  std::vector<env::HandlePtr> pins;

  HANDLE pin(const QString& path)
  {
    const auto full = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    if (full.size() < 4 || full[1] != L':' || full[2] != L'\\' ||
        full.find(L':', 2) != std::wstring::npos ||
        ::GetDriveTypeW(full.substr(0, 3).c_str()) != DRIVE_FIXED) {
      return nullptr;
    }
    for (size_t pos = 3;; ++pos) {
      pos = full.find(L'\\', pos);
      const bool dir = pos != std::wstring::npos;
      env::HandlePtr item(::CreateFileW(
          full.substr(0, pos).c_str(), dir ? FILE_READ_ATTRIBUTES : GENERIC_READ,
          FILE_SHARE_READ | (dir ? FILE_SHARE_WRITE : 0), nullptr, OPEN_EXISTING,
          FILE_FLAG_OPEN_REPARSE_POINT | (dir ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr));
      BY_HANDLE_FILE_INFORMATION info{};
      if (item.get() == INVALID_HANDLE_VALUE ||
          !::GetFileInformationByHandle(item.get(), &info) ||
          (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
          bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != dir ||
          (!dir && info.nNumberOfLinks != 1)) {
        return nullptr;
      }
      pins.push_back(std::move(item));
      if (!dir) {
        return pins.back().get();
      }
    }
  }

  bool signedFile(const QString& path, bool extractor = true)
  {
    HANDLE file = pin(path);
    const auto full = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    return file && winrarPublisher(file, full.toStdWString()) &&
           (!extractor || WinRARFallback::isPatched(path));
  }

  bool eligible(const QString& gui, const QString& console, const QString& archive)
  {
    if (QFileInfo(archive).suffix().compare("rar", Qt::CaseInsensitive) != 0 ||
        QFileInfo(gui).fileName().compare("WinRAR.exe", Qt::CaseInsensitive) != 0) {
      return false;
    }
    HANDLE input = pin(archive);
    BYTE magic[8]{};
    DWORD bytes = 0;
    if (!input || !::ReadFile(input, magic, sizeof(magic), &bytes, nullptr) ||
        bytes < 7 || std::memcmp(magic, "Rar!\x1a\x07", 6) != 0 ||
        !(magic[6] == 0 || (bytes == 8 && magic[6] == 1 && magic[7] == 0))) {
      return false;
    }
    return signedFile(gui) && signedFile(console) &&
           MOBase::getFileVersion(gui) == MOBase::getFileVersion(console);
  }
};

// No capabilities. The scoped profile is never reused across archives, and
// is removed only if this invocation successfully created it.
class ExtractionProfile
{
public:
  bool create(PSID sid)
  {
    m_name = L"MO2.WinRAR." + QUuid::createUuid().toString(QUuid::Id128).toStdWString();
    PSID identity = nullptr;
    const HRESULT hr = ::CreateAppContainerProfile(
        m_name.c_str(), m_name.c_str(), L"MO2 WinRAR", nullptr, 0, &identity);
    if (FAILED(hr)) {
      log::warn("could not create WinRAR AppContainer ({})", static_cast<long>(hr));
      return false;
    }
    m_created = true;
    const auto release = qScopeGuard([&] { ::FreeSid(identity); });
    return ::CopySid(SECURITY_MAX_SID_SIZE, sid, identity);
  }

  ~ExtractionProfile()
  {
    if (!m_created) {
      return;
    }
    HRESULT hr = E_FAIL;
    for (int attempt = 0; attempt < 10; ++attempt) {
      hr = ::DeleteAppContainerProfile(m_name.c_str());
      if (SUCCEEDED(hr)) {
        return;
      }
      ::Sleep(50);
    }
    log::warn("could not retire WinRAR AppContainer {} ({})",
              QString::fromStdWString(m_name), static_cast<long>(hr));
  }

  ExtractionProfile() = default;
  ExtractionProfile(const ExtractionProfile&) = delete;
  ExtractionProfile& operator=(const ExtractionProfile&) = delete;

private:
  std::wstring m_name;
  bool m_created = false;
};

// New files inherit the private directory's ACL. Copy in bounded chunks so
// a slow or large archive can be cancelled before the worker starts.
bool copyInput(const QString& from, const QString& to, QProgressDialog& progress,
               const std::function<qint64()>& available, bool& lowSpace)
{
  QFile input(from);
  QFile output(to);
  if (!input.open(QIODevice::ReadOnly) ||
      !output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    return false;
  }
  const auto enough = [&](qint64 bytes) {
    const auto free = available();
    lowSpace = free < qint64(Revamped::ExtractionBudget::reserve) ||
               free - qint64(Revamped::ExtractionBudget::reserve) < bytes;
    return !lowSpace;
  };
  qint64 left = input.size();
  QByteArray block(1024 * 1024, Qt::Uninitialized);
  qint64 checkIn = 0;
  while (left > 0) {
    QCoreApplication::processEvents();
    if (progress.wasCanceled()) {
      return false;
    }
    if (checkIn <= 0) {
      if (!enough(left)) {
        return false;
      }
      checkIn = 64 * 1024 * 1024;
    }
    const auto n = input.read(block.data(), qMin<qint64>(left, block.size()));
    if (n <= 0 || output.write(block.constData(), n) != n) {
      lowSpace = output.error() == QFileDevice::ResourceError;
      return false;
    }
    left -= n;
    checkIn -= n;
  }
  if (!output.flush()) {
    lowSpace = output.error() == QFileDevice::ResourceError;
    return false;
  }
  return input.atEnd() && enough(4096);
}

// Assign the job at process creation. WinRAR must not run even briefly
// outside the one-process job or outlive MO2 if the parent exits abruptly.
env::HandlePtr startExtractor(HANDLE token, PSID package, HANDLE job, bool console,
                              std::wstring desktop,
                              const QString& winrar,
                              const QString& archivePath, const std::wstring& folder)
{
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                            JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                            JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
  limits.BasicLimitInformation.ActiveProcessLimit = 1;
  if (!::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                                  sizeof(limits))) {
    return {};
  }

  SECURITY_CAPABILITIES capabilities{};
  capabilities.AppContainerSid = package;
  const DWORD count = package ? 2 : 1;
  SIZE_T size = 0;
  ::InitializeProcThreadAttributeList(nullptr, count, 0, &size);
  std::vector<BYTE> storage(size);
  auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if (!size || !::InitializeProcThreadAttributeList(attributes, count, 0, &size)) {
    return {};
  }
  const auto release = qScopeGuard([&] { ::DeleteProcThreadAttributeList(attributes); });
  if (!::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                    &job, sizeof(job), nullptr, nullptr)) {
    return {};
  }

  if (package &&
      !::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
                                    &capabilities, sizeof(capabilities), nullptr, nullptr)) {
    return {};
  }

  // Only absolute file paths, quoted as individual arguments. Leave the
  // trailing separator outside the quotes so it cannot escape the last quote.
  const auto absolute = [](const QString& name) {
    return QDir::toNativeSeparators(QFileInfo(name).absoluteFilePath()).toStdWString();
  };
  const auto program = absolute(winrar);
  const auto archive = absolute(archivePath);
  if (console) {
    log::debug("using the verified UnRAR.exe from this WinRAR installation");
  }
  std::wstring command = L"\"" + program + (console ? L"\" x " : L"\" x -cfg- -ibck ") +
                         L"-inul -y -o+ -p- -- \"" + archive + L"\" \"" + folder + L"\"\\";
  wchar_t windows[MAX_PATH]{};
  const UINT n = ::GetSystemWindowsDirectoryW(windows, MAX_PATH);
  if (!n || n >= MAX_PATH) {
    return {};
  }
  const std::wstring root(windows, n);
  std::wstring environment = L"APPDATA=" + folder + L'\0' +
                             L"LOCALAPPDATA=" + folder + L'\0' +
                             L"PATH=" + root + L"\\System32;" + root + L'\0' +
                             L"SystemDrive=" + root.substr(0, 2) + L'\0' +
                             L"SystemRoot=" + root + L'\0' +
                             L"TEMP=" + folder + L'\0' + L"TMP=" + folder + L'\0' +
                             L"USERPROFILE=" + folder + L'\0' + L"WINDIR=" + root + L'\0';
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb          = sizeof(startup);
  startup.StartupInfo.lpDesktop   = desktop.data();
  startup.StartupInfo.dwFlags     = STARTF_USESHOWWINDOW | STARTF_FORCEOFFFEEDBACK;
  startup.StartupInfo.wShowWindow = SW_HIDE;
  startup.lpAttributeList         = attributes;
  PROCESS_INFORMATION process{};
  constexpr DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
                          EXTENDED_STARTUPINFO_PRESENT;
  if (package) {
    if (!::CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
                          flags | CREATE_SUSPENDED, environment.data(), folder.c_str(),
                          &startup.StartupInfo, &process)) {
      return {};
    }
    // Fail closed before letting the worker run. Never start the desktop
    // extractor as an unrestricted process if the platform rejects the sandbox.
    HANDLE raw = nullptr;
    BOOL member = FALSE;
    DWORD tokenBytes = 0;
    DWORD isContainer = 0;
    alignas(TOKEN_APPCONTAINER_INFORMATION)
        BYTE info[sizeof(TOKEN_APPCONTAINER_INFORMATION) + SECURITY_MAX_SID_SIZE]{};
    alignas(TOKEN_GROUPS) BYTE groups[sizeof(TOKEN_GROUPS)]{};
    const auto close = qScopeGuard([&] {
      if (raw) {
        ::CloseHandle(raw);
      }
    });
    if (!::OpenProcessToken(process.hProcess, TOKEN_QUERY, &raw) ||
        !::GetTokenInformation(raw, TokenIsAppContainer, &isContainer, sizeof(isContainer),
                               &tokenBytes) || !isContainer ||
        !::GetTokenInformation(raw, TokenAppContainerSid, info, sizeof(info), &tokenBytes) ||
        !reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(info)->TokenAppContainer ||
        !::EqualSid(reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(info)->TokenAppContainer,
                    package) ||
        !::GetTokenInformation(raw, TokenCapabilities, groups, sizeof(groups), &tokenBytes) ||
        reinterpret_cast<TOKEN_GROUPS*>(groups)->GroupCount != 0 ||
        !::IsProcessInJob(process.hProcess, job, &member) || !member ||
        ::ResumeThread(process.hThread) != 1) {
      if (!::TerminateProcess(process.hProcess, ERROR_CANCELLED) ||
          ::WaitForSingleObject(process.hProcess, 10000) != WAIT_OBJECT_0) {
        ::TerminateJobObject(job, ERROR_CANCELLED);
        if (::WaitForSingleObject(process.hProcess, 10000) != WAIT_OBJECT_0) {
          log::warn("could not confirm exit of the unstarted WinRAR worker");
        }
      }
      ::CloseHandle(process.hThread);
      ::CloseHandle(process.hProcess);
      return {};
    }
  } else if (!::CreateProcessAsUserW(token, program.c_str(), command.data(), nullptr,
                                     nullptr, FALSE, flags, environment.data(), folder.c_str(),
                                     &startup.StartupInfo, &process)) {
    return {};
  }
  ::CloseHandle(process.hThread);
  return env::HandlePtr(process.hProcess);
}

class FolderFileData : public FileData
{
public:
  FolderFileData(std::wstring path, uint64_t size, bool directory)
      : m_Path(std::move(path)), m_Size(size), m_Directory(directory)
  {}

  std::wstring getArchiveFilePath() const override { return m_Path; }
  uint64_t getSize() const override { return m_Size; }
  void addOutputFilePath(std::wstring const& filepath) override
  {
    m_Outputs.push_back(filepath);
  }
  const std::vector<std::wstring>& getOutputFilePaths() const override
  {
    return m_Outputs;
  }
  void clearOutputFilePaths() override { m_Outputs.clear(); }
  uint64_t getCRC() const override { return 0; }
  bool isDirectory() const override { return m_Directory; }

private:
  std::wstring m_Path;
  uint64_t m_Size;
  bool m_Directory;
  std::vector<std::wstring> m_Outputs;
};

// an output path the installers chose must stay inside the output folder
bool insideFolder(const QString& folder, const QString& path)
{
  const QString root = QDir::cleanPath(QDir(folder).absolutePath());
  const QString full = QDir::cleanPath(QDir(folder).absoluteFilePath(path));
  return full.compare(root, Qt::CaseInsensitive) == 0 ||
         full.startsWith(root + "/", Qt::CaseInsensitive);
}

}  // namespace

namespace WinRARFallback
{

// Keep the names of split archives. Only include consecutive members from
// the same directory, never a wildcard or contents from a child directory.
QStringList detail::archiveInputs(const QString& archive)
{
  const QFileInfo original(archive);
  const auto name = original.fileName();
  QStringList files{original.absoluteFilePath()};
  const auto append = [&](const QString& prefix, int first, int width, const QString& suffix) {
    for (int i = first; i <= 9999; ++i) {
      const auto number = QString::number(i).rightJustified(width, '0');
      const auto next = original.absoluteDir().absoluteFilePath(prefix + number + suffix);
      if (!QFileInfo::exists(next)) {
        return;
      }
      files.push_back(next);
    }
  };
  if (name.endsWith(".001", Qt::CaseInsensitive)) {
    append(name.chopped(3), 2, 3, {});
  } else if (name.endsWith(".zip", Qt::CaseInsensitive)) {
    append(name.chopped(3) + "z", 1, 2, {});
  } else if (name.endsWith(".rar", Qt::CaseInsensitive)) {
    static const QRegularExpression firstPart(R"((\.part)(0*1)\.rar$)",
                                               QRegularExpression::CaseInsensitiveOption);
    const auto m = firstPart.match(name);
    if (m.hasMatch()) {
      append(name.left(m.capturedStart(2)), 2, int(m.capturedLength(2)), ".rar");
    } else {
      append(name.chopped(3) + "r", 0, 2, {});
    }
  }
  return files;
}

static QStringList g_testKeys;

void setRegistryKeysForTest(const QStringList& keys)
{
  g_testKeys = keys;
}

QString findWinRAR()
{
  // WinRAR's own key, then the App Paths entry its setup registers
  const QStringList keys =
      !g_testKeys.isEmpty()
          ? g_testKeys
          : QStringList{"HKEY_LOCAL_MACHINE\\SOFTWARE\\WinRAR",
                        "HKEY_CURRENT_USER\\SOFTWARE\\WinRAR",
                        "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App "
                        "Paths\\WinRAR.exe"};
  for (const QString& key : keys) {
    for (QSettings::Format format :
         {QSettings::Registry64Format, QSettings::Registry32Format}) {
      QSettings settings(key, format);
      for (const QString& value : {QString("exe64"), QString("exe32"), QString(".")}) {
        const QString path = settings.value(value).toString();
        if (!path.isEmpty() &&
            QFileInfo(path).fileName().compare("WinRAR.exe", Qt::CaseInsensitive) == 0 &&
            QFileInfo(path).isFile()) {
          return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
        }
      }
    }
  }
  return {};
}

QString version(const QString& winrar)
{
  const QString v = MOBase::getFileVersion(winrar).trimmed();
  if (v.isEmpty()) {
    return {};
  }
  const QVersionNumber n = QVersionNumber::fromString(v);
  // WinRAR numbers its releases 7.13 as file version 7.13.0
  return n.segmentCount() >= 2 ? QStringLiteral("%1.%2").arg(n.majorVersion()).arg(n.minorVersion(), 2, 10, QChar(u'0'))
                               : v;
}

bool isPatched(const QString& winrar)
{
  const QVersionNumber n = QVersionNumber::fromString(MOBase::getFileVersion(winrar).trimmed());
  return !n.isNull() && QVersionNumber(n.majorVersion(), n.minorVersion()) >= QVersionNumber(7, 13);
}

bool canHandle(const QString& archivePath)
{
  // what MO2 lets the user install as an archive (and WinRAR extracts)
  static const QSet<QString> extensions = {"rar", "zip", "7z", "001"};
  return extensions.contains(QFileInfo(archivePath).suffix().toLower());
}

QString folderPrefix()
{
  return QStringLiteral("MO2 WinRAR ");
}

void removeLeftovers()
{
  QDir temp = QDir::temp();
  const auto old = temp.entryInfoList({folderPrefix() + "*"}, QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QFileInfo& folder : old) {
    if (folder.lastModified().secsTo(QDateTime::currentDateTime()) > 24 * 60 * 60) {
      QDir(folder.absoluteFilePath()).removeRecursively();
    }
  }
}

bool extract(QWidget* parent, const QString& winrar, const QString& archivePath,
             const QString& destination, QString& error, bool& incomplete)
{
  return detail::extractWithSpaceLimit(parent, winrar, archivePath, destination,
                                       error, incomplete, {});
}

bool detail::extractWithSpaceLimit(QWidget* parent, const QString& winrar,
                                   const QString& archivePath, const QString& destination,
                                   QString& error, bool& incomplete,
                                   const std::function<qint64()>& spaceLimit)
{
  error.clear();
  incomplete = false;
  // Keep the version requirement at the process boundary as well as in the
  // installation flow so no caller can launch a known-vulnerable extractor.
  if (!isPatched(winrar)) {
    error = tr("WinRAR 7.13 or newer is required to extract archives safely.");
    return false;
  }
  const QString manual = tr("MO2 could not isolate WinRAR. Ask the mod author for a "
                            "ZIP or 7z file and install it from disk in MO2.");
  for (const QString& name : {winrar, archivePath, destination}) {
    if (name.isEmpty() || name.contains('"') || name.contains(QChar::Null)) {
      error = manual;
      return false;
    }
  }
  const QFileInfo target(QDir(destination).absolutePath());
  const auto folder = QDir::toNativeSeparators(target.absoluteFilePath()).toStdWString();
  if (!QDir().mkpath(target.absolutePath())) {
    error = tr("The folder to extract to could not be created.") + "\n\n" + manual;
    return false;
  }
  alignas(SID) BYTE sid[SECURITY_MAX_SID_SIZE]{};
  const auto sibling = QFileInfo(winrar).absoluteDir().filePath("UnRAR.exe");
  ExtractorFiles installed;
  const bool console = installed.eligible(winrar, sibling, archivePath);
  // Only copy an authenticated, locally installed WinRAR. Leave older
  // deployments on the original restricted route if verification is unavailable.
  const bool container = !console && installed.signedFile(winrar);
  ExtractionProfile profile;
  if (container && !profile.create(sid)) {
    error = manual;
    return false;
  }
  const auto token = createExtractionFolder(folder, sid, container);
  if (!token) {
    log::warn("could not create restricted WinRAR folder (Windows error {})",
              ::GetLastError());
    error = tr("The folder to extract to could not be created.") + "\n\n" + manual;
    return false;
  }
  bool started = false;
  auto cleanup = qScopeGuard([&] {
    // Nothing was extracted before launch. Never recurse into an unverified root.
    const bool removed = started ? QDir(destination).removeRecursively()
                                 : ::RemoveDirectoryW(folder.c_str()) != FALSE;
    if (!removed) {
      log::warn("could not remove the WinRAR folder {}", destination);
    }
  });
  const auto pinned = pinExtractionFolder(folder);
  if (!pinned) {
    error = manual;
    return false;
  }

  using Budget = Revamped::ExtractionBudget;
  const auto spaceError = tr("Not enough free space or extraction limit exceeded "
                             "(128 GiB, with 512 MiB left free).");
  QStorageInfo volume(destination);
  const auto available = [&]() -> qint64 {
    volume.refresh();
    const qint64 bytes = volume.isValid() && volume.isReady() ? volume.bytesAvailable() : -1;
    return spaceLimit ? qMin(bytes, spaceLimit()) : bytes;
  };
  Budget budget(available());
  auto preflight = budget;
  if (!preflight.admit(0, 1)) {
    error = spaceError;
    return false;
  }

  QProgressDialog progress(tr("Extracting %1 with WinRAR…")
                               .arg(QFileInfo(archivePath).fileName()),
                           tr("Cancel"), 0, 0, parent);
  progress.setWindowTitle(tr("WinRAR"));
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(500);

  QString program = console ? sibling : winrar;
  QString input = archivePath;
  QString scratch;
  const auto retireInput = qScopeGuard([&] {
    if (!scratch.isEmpty() && !QDir(scratch).removeRecursively()) {
      log::warn("could not remove private WinRAR inputs {}", scratch);
    }
  });
  env::HandlePtr pinnedInput;
  ExtractorFiles copies;
  if (container) {
    // WinRAR's Explorer integration helper is not needed for extraction and
    // would require starting a second process. Stage only the signed program.
    const auto name = folderPrefix() + QUuid::createUuid().toString(QUuid::Id128);
    const auto path = target.absoluteDir().absoluteFilePath(name);
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    if (!canHandle(archivePath) ||
        !createExtractionFolder(nativePath, sid, true, true)) {
      error = manual;
      return false;
    }
    scratch = path;
    pinnedInput = pinExtractionFolder(nativePath);
    if (!pinnedInput) {
      scratch.clear();
      ::RemoveDirectoryW(nativePath.c_str());
      error = manual;
      return false;
    }
    // WinRAR ships a separate decoder for 7z. Never stage shell extensions
    // or an arbitrary DLL from the mod's directory.
    const auto decoder = QFileInfo(winrar).absoluteDir().filePath("7zxa.dll");
    const auto localDecoder = QDir(path).filePath("7zxa.dll");
    const bool needDecoder = archivePath.endsWith(".7z", Qt::CaseInsensitive) ||
                             archivePath.endsWith(".001", Qt::CaseInsensitive);
    const bool withDecoder = needDecoder && QFileInfo::exists(decoder);
    if (withDecoder && !installed.signedFile(decoder, false)) {
      error = manual;
      return false;
    }
    const auto parts = detail::archiveInputs(archivePath);
    // Staging needs disk space of its own. Preserve the independent 128 GiB
    // output limit and re-evaluate free space once the input files are closed.
    auto room = available();
    const auto reserve = [&](const QString& file) {
      const qint64 size = QFileInfo(file).size();
      const auto cost = qMax<qint64>(size, 4096);
      if (size < 0 || room < cost) {
        return false;
      }
      room -= cost;
      return room >= qint64(Budget::reserve) + 4096;
    };
    if (!reserve(winrar) || (withDecoder && !reserve(decoder))) {
      error = spaceError;
      return false;
    }
    for (const auto& file : parts) {
      if (!installed.pin(file)) {
        error = manual;
        return false;
      }
      if (!reserve(file)) {
        error = spaceError;
        return false;
      }
    }

    bool lowSpace = false;
    const auto copy = [&](const QString& from, const QString& to) {
      return copyInput(from, to, progress, available, lowSpace);
    };
    const auto stagingError = [&] {
      return progress.wasCanceled() ? QString() : (lowSpace ? spaceError : manual);
    };
    program = QDir(path).filePath("WinRAR.exe");
    input = QDir(path).filePath(QFileInfo(archivePath).fileName());
    if (!copy(winrar, program) || !copies.signedFile(program) ||
        MOBase::getFileVersion(program) != MOBase::getFileVersion(winrar) ||
        (withDecoder && (!copy(decoder, localDecoder) ||
                         !copies.signedFile(localDecoder, false)))) {
      error = stagingError();
      return false;
    }
    for (const auto& file : parts) {
      const auto local = QDir(path).filePath(QFileInfo(file).fileName());
      if (!copy(file, local) || !copies.pin(local) ||
          QFileInfo(local).size() != QFileInfo(file).size()) {
        error = stagingError();
        return false;
      }
    }
    budget = Budget(available());
    if (budget.remaining < 4096) {
      error = spaceError;
      return false;
    }
    QCoreApplication::processEvents();
    if (progress.wasCanceled()) {
      return false;
    }
    log::debug("using the verified WinRAR.exe in a private AppContainer");
  }

  std::wstring desktop;
  const HDESK workerDesktop = prepareDesktop(token.get(), sid, desktop);
  if (!workerDesktop) {
    error = manual;
    return false;
  }
  const auto releaseDesktop = qScopeGuard([&] { ::CloseDesktop(workerDesktop); });
  env::HandlePtr job(::CreateJobObjectW(nullptr, nullptr));
  if (!job) {
    error = manual;
    return false;
  }
  const auto child = startExtractor(token.get(), container ? sid : nullptr, job.get(),
                                    console, desktop, program, input, folder);
  if (!child) {
    log::warn("could not start restricted WinRAR (Windows error {})", ::GetLastError());
    error = tr("WinRAR could not be started.") + "\n\n" + manual;
    return false;
  }
  started = true;

  // Use the original process handle even for the final I/O sample. Process I/O
  // counts writes while the extractor still holds a file open.
  const auto stop = [&] {
    if (::WaitForSingleObject(child.get(), 0) != WAIT_OBJECT_0 &&
        (!::TerminateJobObject(job.get(), ERROR_CANCELLED) ||
         ::WaitForSingleObject(child.get(), 10000) != WAIT_OBJECT_0)) {
      job.reset();  // KILL_ON_JOB_CLOSE
      if (::WaitForSingleObject(child.get(), 10000) != WAIT_OBJECT_0) {
        log::warn("could not confirm exit of the cancelled WinRAR worker");
        error = manual;
      }
    }
    return false;
  };

  for (;;) {
    const DWORD wait = ::WaitForSingleObject(child.get(), 50);
    IO_COUNTERS io{};
    if ((wait != WAIT_TIMEOUT && wait != WAIT_OBJECT_0) ||
        !::GetProcessIoCounters(child.get(), &io)) {
      error = tr("MO2 could not monitor the amount of data written by WinRAR.");
      return stop();
    }
    if (io.WriteTransferCount > budget.remaining || available() < qint64(Budget::reserve)) {
      error = spaceError;
      return stop();
    }
    QCoreApplication::processEvents();
    if (progress.wasCanceled()) {
      return stop();
    }
    if (wait == WAIT_OBJECT_0) {
      break;
    }
  }
  progress.close();

  // 0: done; 1: done, with non-fatal errors (some files may be missing)
  DWORD exitCode = 0;
  if (!::GetExitCodeProcess(child.get(), &exitCode)) {
    error = manual;
    return false;
  }
  if (exitCode != 0 && exitCode != 1) {
    error = tr("WinRAR stopped with code %1.").arg(exitCode);
    if (exitCode == 0xc0000142) {  // Windows could not initialize the application
      error += "\n\n" + manual;
    }
    return false;
  }
  if (QDir(destination).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden |
                                QDir::System)) {
    error = tr("WinRAR extracted nothing.");
    return false;
  }
  if (!detail::fits(destination, budget) || available() < qint64(Budget::reserve)) {
    error = spaceError;
    return false;
  }
  if (exitCode == 1) {
    log::warn("WinRAR extracted {} with non-fatal errors", archivePath);
    incomplete = true;
  }
  cleanup.dismiss();
  return true;
}

}  // namespace WinRARFallback

FolderArchive::FolderArchive() = default;

FolderArchive::~FolderArchive()
{
  close();
}

bool FolderArchive::open(std::wstring const& folderPath, PasswordCallback)
{
  close();
  const QString root = QString::fromStdWString(folderPath);
  if (!QFileInfo(root).isDir()) {
    m_LastError = Error::ERROR_ARCHIVE_NOT_FOUND;
    return false;
  }
  m_Root   = folderPath;
  m_Cancel = false;
  QDir rootDir(root);
  const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
  QDirIterator it(root,
                  QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System |
                      QDir::NoDotAndDotDot,
                  QDirIterator::Subdirectories);
  // the links found so far: the iterator walks into a junction, and Qt's
  // canonicalFilePath() doesn't resolve it for what is below, so nothing below
  // a link is taken
  QStringList links;
  while (it.hasNext()) {
    it.next();
    const QFileInfo info = it.fileInfo();
    const QString path   = info.absoluteFilePath();
    const bool belowLink = std::any_of(links.begin(), links.end(), [&](const QString& link) {
      return path.startsWith(link + "/", Qt::CaseInsensitive);
    });
    if (belowLink) {
      continue;
    }
    // links could point outside the extracted folder: only what really is
    // below the folder
    const QString canonical = info.canonicalFilePath();
    if (info.isSymLink() || info.isJunction()) {
      links.push_back(path);
      continue;
    }
    if (canonical.isEmpty() ||
        !canonical.startsWith(canonicalRoot + "/", Qt::CaseInsensitive)) {
      continue;  // cov-exclude: links and what is below them are left out above; a real entry is below the folder
    }
    const QString relative =
        QDir::toNativeSeparators(rootDir.relativeFilePath(info.absoluteFilePath()));
    m_Files.push_back(new FolderFileData(relative.toStdWString(),
                                         info.isDir() ? 0 : info.size(), info.isDir()));
  }
  m_LastError = Error::ERROR_NONE;
  return true;
}

void FolderArchive::close()
{
  for (FileData* file : m_Files) {
    delete file;
  }
  m_Files.clear();
  m_Root.clear();
}

bool FolderArchive::extract(std::wstring const& outputDirectory,
                            ProgressCallback progressCallback,
                            FileChangeCallback fileChangeCallback,
                            ErrorCallback errorCallback)
{
  const QString root   = QString::fromStdWString(m_Root);
  const QString output = QString::fromStdWString(outputDirectory);
  // a cancel is of this extraction (a failed one is cancelled too), not of the next one
  const auto ended = qScopeGuard([this] { m_Cancel = false; });

  uint64_t total = 0;
  for (FileData* file : m_Files) {
    if (!file->isDirectory()) {
      total += file->getSize() * file->getOutputFilePaths().size();
    }
  }
  uint64_t done = 0;

  auto fail = [&](const QString& message) {
    m_LastError = Error::ERROR_LIBRARY_ERROR;
    log::error("{}", message);
    if (errorCallback) {
      errorCallback(message.toStdWString());
    }
    return false;
  };

  for (FileData* file : m_Files) {
    for (const std::wstring& outputPath : file->getOutputFilePaths()) {
      if (m_Cancel) {
        m_LastError = Error::ERROR_EXTRACT_CANCELLED;
        return false;
      }
      const QString relative = QString::fromStdWString(outputPath);
      if (!insideFolder(output, relative)) {
        return fail(QString("refusing to write outside %1: %2").arg(output, relative));
      }
      const QString target = QDir(output).absoluteFilePath(relative);
      if (fileChangeCallback) {
        fileChangeCallback(FileChangeType::EXTRACTION_START, outputPath);
      }
      if (file->isDirectory()) {
        if (!QDir().mkpath(target)) {
          return fail(QString("could not create %1").arg(target));
        }
      } else {
        const QString source =
            QDir(root).absoluteFilePath(QString::fromStdWString(file->getArchiveFilePath()));
        QDir().mkpath(QFileInfo(target).absolutePath());
        if (QFileInfo::exists(target)) {
          QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
          QFile::remove(target);
        }
        if (!QFile::copy(source, target)) {
          return fail(QString("could not copy %1 to %2").arg(source, target));
        }
        done += file->getSize();
        // MO2 divides by the total: nothing to report for empty files only
        if (progressCallback && total > 0) {
          progressCallback(ProgressType::EXTRACTION, done, total);
        }
      }
      if (fileChangeCallback) {
        fileChangeCallback(FileChangeType::EXTRACTION_END, outputPath);
      }
    }
    // as 7-Zip does: an entry is extracted once; the installers extract
    // previews first (FOMOD's images and XML) and map the final files later
    file->clearOutputFilePaths();
  }
  m_LastError = Error::ERROR_NONE;
  return true;
}
