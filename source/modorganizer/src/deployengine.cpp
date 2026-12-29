#include "deployengine.h"
#include "rootcopy.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QHash>
#include <QSaveFile>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <set>

#include <windows.h>

#include <winioctl.h>

// MO2 Revamped: see deployengine.h. The journal (<stateDir>/journal.jsonl) is
// a list of steps, one JSON object per line, each written and flushed before
// its step is taken; an "undone" line marks a step given back. Giving back is
// the same for a crash and for a normal end: every step not marked undone is
// undone, newest first, and each undo looks at what is on disk, so a step the
// crash came before, or one undone twice, does nothing. A step is marked
// undone before the older ones are undone, so a deployed copy is never taken
// for the user's file once that is back under its name.
namespace Deploy
{

qint64 processCreated(void* process)
{
  FILETIME c = {}, e = {}, k = {}, u = {};
  if (!::GetProcessTimes(process, &c, &e, &k, &u)) {
    return 0;
  }
  return (qint64(c.dwHighDateTime) << 32) | c.dwLowDateTime;
}

namespace
{

StepHook g_hook;
std::function<void()> g_flushHook;

void step(const QString& what)
{
  if (g_hook) {
    g_hook(what);
  }
}

QString tr(const char* text)
{
  return QCoreApplication::translate("Deploy", text);
}

QString native(const QString& path)
{
  return QDir::toNativeSeparators(path);
}

QString clean(const QString& path)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

// for the Win32 calls: long paths and no further parsing (the paths are clean)
std::wstring w(const QString& path)
{
  const QString n = native(clean(path));
  if (n.startsWith(QStringLiteral("\\\\"))) {
    if (n.startsWith(QStringLiteral("\\\\?\\"))) {
      return n.toStdWString();  // cov-exclude: Qt takes the prefix off a clean path
    }
    return (QStringLiteral("\\\\?\\UNC\\") + n.mid(2)).toStdWString();
  }
  return (QStringLiteral("\\\\?\\") + n).toStdWString();
}

QString join(const QString& dir, const QString& rel)
{
  return RootCopy::under(clean(dir), rel);
}

bool same(const QString& a, const QString& b)
{
  return clean(a).compare(clean(b), Qt::CaseInsensitive) == 0;
}

// path is root or inside it
bool within(const QString& path, const QString& root)
{
  const QString p = clean(path), r = clean(root);
  if (p.compare(r, Qt::CaseInsensitive) == 0) {
    return true;
  }
  return p.startsWith(r.endsWith('/') ? r : r + '/', Qt::CaseInsensitive);
}

QString parentOf(const QString& path)
{
  return QFileInfo(clean(path)).path();
}

struct Info
{
  bool exists   = false;
  bool dir      = false;
  bool reparse  = false;
  bool readOnly = false;
  qint64 size   = 0;
  qint64 time   = 0;
  quint32 vol   = 0;
  quint64 index = 0;
  quint32 links = 0;
  // it is there, and Windows didn't let it be looked at: its size, time and number
  // aren't known
  bool unread = false;
  // cache.json only: the file a kept copy was made from (0 when unknown)
  quint32 srcVol    = 0;
  quint64 srcIndex  = 0;
};

// the entry itself, never what a link points to
Info info(const QString& path)
{
  Info i;
  HANDLE h = ::CreateFileW(w(path).c_str(), FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                           nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD a = ::GetFileAttributesW(w(path).c_str());
    if (a != INVALID_FILE_ATTRIBUTES) {
      i.exists   = true;
      i.unread   = true;
      i.dir      = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
      i.reparse  = (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
      i.readOnly = (a & FILE_ATTRIBUTE_READONLY) != 0;
    }
    return i;
  }
  BY_HANDLE_FILE_INFORMATION bh = {};
  if (::GetFileInformationByHandle(h, &bh)) {
    i.exists   = true;
    i.dir      = (bh.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    i.reparse  = (bh.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    i.readOnly = (bh.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    i.size     = (qint64(bh.nFileSizeHigh) << 32) | bh.nFileSizeLow;
    i.time  = (qint64(bh.ftLastWriteTime.dwHighDateTime) << 32) | bh.ftLastWriteTime.dwLowDateTime;
    i.vol   = bh.dwVolumeSerialNumber;
    i.index = (quint64(bh.nFileIndexHigh) << 32) | bh.nFileIndexLow;
    i.links = bh.nNumberOfLinks;
  }
  ::CloseHandle(h);
  return i;
}

// a copy keeps its source's time as the drive can hold it: FAT32 keeps 2 s,
// exFAT 10 ms, NTFS 100 ns. Within 2 s it is the same time (FILETIME ticks)
bool sameTime(qint64 a, qint64 b)
{
  const qint64 diff = a > b ? a - b : b - a;
  return diff <= 20000000;
}

// where path really is, through every link; empty when it can't be opened
QString finalPath(const QString& path)
{
  HANDLE h = ::CreateFileW(w(path).c_str(), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return {};
  }
  std::wstring buffer(32768, L'\0');
  const DWORD n = ::GetFinalPathNameByHandleW(h, buffer.data(), DWORD(buffer.size()),
                                              FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  ::CloseHandle(h);
  if (n == 0 || n >= buffer.size()) {
    return {};
  }
  QString p = QString::fromWCharArray(buffer.data(), int(n));
  if (p.startsWith(QStringLiteral("\\\\?\\UNC\\"))) {
    p = QStringLiteral("\\\\") + p.mid(8);
  } else if (p.startsWith(QStringLiteral("\\\\?\\"))) {
    p = p.mid(4);
  }
  return clean(p);
}

// 64-bit numbers (file times, sizes) as text: a JSON number is a double and
// loses their last digits
QString big(qint64 n)
{
  return QString::number(n);
}

qint64 big(const QJsonValue& v)
{
  return v.toString().toLongLong();
}

DWORD lastError(bool ok)
{
  return ok ? ERROR_SUCCESS : ::GetLastError();
}

bool inUse(DWORD error)
{
  return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION ||
         error == ERROR_USER_MAPPED_FILE;
}

bool removeName(const QString& path, DWORD* error = nullptr)
{
  const Info i = info(path);
  if (!i.exists) {
    return true;
  }
  if (i.readOnly) {
    const DWORD a = ::GetFileAttributesW(w(path).c_str());
    ::SetFileAttributesW(w(path).c_str(), a & ~FILE_ATTRIBUTE_READONLY);
  }
  const bool ok = ::DeleteFileW(w(path).c_str()) != FALSE;
  if (error) {
    *error = lastError(ok);
  }
  return ok;
}

bool moveTo(const QString& from, const QString& to, bool otherVolume, DWORD* error)
{
  const DWORD flags = MOVEFILE_WRITE_THROUGH | (otherVolume ? MOVEFILE_COPY_ALLOWED : 0);
  const bool ok     = ::MoveFileExW(w(from).c_str(), w(to).c_str(), flags) != FALSE;
  *error            = lastError(ok);
  const DWORD left = ok && otherVolume ? ::GetFileAttributesW(w(from).c_str())
                                       : INVALID_FILE_ATTRIBUTES;
  if (left != INVALID_FILE_ATTRIBUTES) {
    if ((left & FILE_ATTRIBUTE_READONLY) != 0) {
      // a read-only original isn't deleted by the move; the copy keeps the attribute
      ::SetFileAttributesW(w(from).c_str(), left & ~FILE_ATTRIBUTE_READONLY);
      if (::DeleteFileW(w(from).c_str())) {
        return true;
      }
      ::SetFileAttributesW(w(from).c_str(), left);
      ::SetFileAttributesW(w(to).c_str(), left & ~FILE_ATTRIBUTE_READONLY);
    }
    // to another drive Windows copies, and when the original can't be
    // deleted (still open) it still says it moved: the copy goes and the
    // file waits like any other in use, instead of being in both places
    ::DeleteFileW(w(to).c_str());
    *error = ERROR_SHARING_VIOLATION;
    return false;
  }
  return ok;
}

bool mkpath(const QString& dir)
{
  return QDir().mkpath(clean(dir));
}

// the same name with a suffix nothing has
QString freeName(const QString& path, const QString& suffix)
{
  QString name = path + suffix;
  for (int n = 2; info(name).exists; ++n) {
    name = path + suffix + QString::number(n);
  }
  return name;
}

const QString AsideSuffix   = QStringLiteral(".mo2r-original");
const QString PartSuffix    = QStringLiteral(".mo2r-part");
const QString JunctionTemp  = QStringLiteral(".mo2r-junction");
const QString JournalName   = QStringLiteral("journal.jsonl");

QString partPath(const QString& dest)
{
  const QFileInfo fi(dest);
  return fi.path() + QStringLiteral("/.") + fi.fileName() + PartSuffix;
}

// ---- junctions

struct MountPointHeader
{
  DWORD tag;
  WORD dataLength;
  WORD reserved;
  WORD substituteOffset;
  WORD substituteLength;
  WORD printOffset;
  WORD printLength;
};

bool makeJunction(const QString& at, const QString& to)
{
  if (!::CreateDirectoryW(w(at).c_str(), nullptr)) {
    return false;
  }
  const std::wstring print      = native(clean(to)).toStdWString();
  const std::wstring substitute = L"\\??\\" + print;
  const size_t pathBytes = (substitute.size() + 1 + print.size() + 1) * sizeof(wchar_t);
  std::vector<char> buffer(sizeof(MountPointHeader) + pathBytes, 0);
  auto* h             = reinterpret_cast<MountPointHeader*>(buffer.data());
  h->tag              = IO_REPARSE_TAG_MOUNT_POINT;
  h->dataLength       = WORD(8 + pathBytes);
  h->substituteOffset = 0;
  h->substituteLength = WORD(substitute.size() * sizeof(wchar_t));
  h->printOffset      = WORD((substitute.size() + 1) * sizeof(wchar_t));
  h->printLength      = WORD(print.size() * sizeof(wchar_t));
  auto* paths         = reinterpret_cast<wchar_t*>(buffer.data() + sizeof(MountPointHeader));
  std::copy(substitute.begin(), substitute.end(), paths);
  std::copy(print.begin(), print.end(), paths + substitute.size() + 1);

  HANDLE dir = ::CreateFileW(w(at).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                             nullptr);
  bool ok = false;
  if (dir != INVALID_HANDLE_VALUE) {
    DWORD done = 0;
    ok = ::DeviceIoControl(dir, FSCTL_SET_REPARSE_POINT, buffer.data(),
                           DWORD(buffer.size()), nullptr, 0, &done, nullptr) != FALSE;
    ::CloseHandle(dir);
  }
  if (!ok) {
    const DWORD error = ::GetLastError();
    // the empty folder made just above
    ::RemoveDirectoryW(w(at).c_str());
    ::SetLastError(error);
  }
  return ok;
}

// tests: junctions refused as Wine without reparse points refuses them
bool g_noJunctions = false;

// a folder link: a junction, or where the file system has none (Wine, as
// Proton runs MO2 on Linux) a directory symbolic link, which Wine makes a
// Unix one
bool makeFolderLink(const QString& at, const QString& to)
{
  if (!g_noJunctions && makeJunction(at, to)) {
    return true;
  }
  const DWORD error = g_noJunctions ? ERROR_NOT_SUPPORTED : ::GetLastError();
  if (error != ERROR_NOT_SUPPORTED && error != ERROR_INVALID_FUNCTION &&
      error != ERROR_INVALID_PARAMETER) {
    return false;
  }
  if (::CreateSymbolicLinkW(w(at).c_str(), w(native(clean(to))).c_str(),
                            SYMBOLIC_LINK_FLAG_DIRECTORY |
                                SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    return true;
  }
  ::SetLastError(error);
  return false;
}

// whether this runs under Wine (Proton on Linux)
bool underWine()
{
  static const bool wine = [] {
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    return ntdll != nullptr && ::GetProcAddress(ntdll, "wine_get_version") != nullptr;
  }();
  return wine;
}

// what stands at a path, as a link to a folder
enum class Link
{
  None,        // not a link, or nothing
  Unreadable,  // it may be one: Windows didn't let it be read
  Yes
};

Link readLink(const QString& path, QString* target)
{
  HANDLE h = ::CreateFileW(w(path).c_str(), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                           nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD a = ::GetFileAttributesW(w(path).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0
               ? Link::Unreadable
               : Link::None;
  }
  std::vector<char> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE, 0);
  DWORD done    = 0;
  const bool ok = ::DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, nullptr, 0, buffer.data(),
                                    DWORD(buffer.size()), &done, nullptr) != FALSE;
  ::CloseHandle(h);
  const auto* m = reinterpret_cast<const MountPointHeader*>(buffer.data());
  if (!ok) {
    // Wine may not give a symbolic link's data: a folder link all the same
    const Info i = info(path);
    if (!underWine() || !i.dir || !i.reparse) {
      return i.reparse ? Link::Unreadable : Link::None;
    }
    if (target) {  // cov-exclude: only under Wine
      *target = finalPath(path);  // cov-exclude: only under Wine
    }
    return Link::Yes;  // cov-exclude: only under Wine
  }
  if (m->tag != IO_REPARSE_TAG_MOUNT_POINT && m->tag != IO_REPARSE_TAG_SYMLINK) {
    return Link::None;
  }
  if (target) {
    // a symbolic link's paths come after its flags
    const size_t at = sizeof(MountPointHeader) + (m->tag == IO_REPARSE_TAG_SYMLINK ? 4 : 0);
    const auto* paths = reinterpret_cast<const wchar_t*>(buffer.data() + at);
    QString t = QString::fromWCharArray(paths + m->substituteOffset / sizeof(wchar_t),
                                        m->substituteLength / sizeof(wchar_t));
    if (t.startsWith(QStringLiteral("\\??\\"))) {
      t = t.mid(4);
    }
    *target = clean(t);
  }
  return Link::Yes;
}

// ---- the journal

class Journal
{
public:
  explicit Journal(QString stateDir) : m_path(journalPath(stateDir)) {}
  ~Journal() { close(); }

  Journal(const Journal&)            = delete;
  Journal& operator=(const Journal&) = delete;

  bool exists() const { return info(m_path).exists; }

  // the records; a last line cut by a crash is dropped (its step wasn't taken)
  bool load()
  {
    m_records.clear();
    m_undone.clear();
    if (!open(OPEN_EXISTING)) {
      return false;
    }
    LARGE_INTEGER size = {};
    ::GetFileSizeEx(m_file, &size);
    QByteArray bytes(int(size.QuadPart), '\0');
    DWORD read = 0;
    LARGE_INTEGER zero = {};
    ::SetFilePointerEx(m_file, zero, nullptr, FILE_BEGIN);
    if (!bytes.isEmpty() && !::ReadFile(m_file, bytes.data(), DWORD(bytes.size()), &read, nullptr)) {
      return false;
    }
    const qsizetype whole = bytes.lastIndexOf('\n') + 1;
    if (whole != bytes.size()) {
      LARGE_INTEGER at;
      at.QuadPart = whole;
      ::SetFilePointerEx(m_file, at, nullptr, FILE_BEGIN);
      ::SetEndOfFile(m_file);
      ::FlushFileBuffers(m_file);
    }
    for (const QByteArray& line : bytes.left(whole).split('\n')) {
      if (line.isEmpty()) {
        continue;
      }
      const QJsonObject r = QJsonDocument::fromJson(line).object();
      if (r.isEmpty() || !r.contains("seq")) {
        // a damaged line (a write cut short that couldn't be taken back):
        // its step wasn't taken; the records keep their own numbers
        continue;
      }
      // by the record's number, not its line: the "undone" marks refer to it
      const int seq = r.value("seq").toInt();
      if (seq < 0) {
        continue;
      }
      while (int(m_records.size()) < seq) {
        m_records.push_back(QJsonObject{{"op", "lost"}, {"seq", int(m_records.size())}});
      }
      if (seq < int(m_records.size())) {
        m_records[size_t(seq)] = r;
      } else {
        m_records.push_back(r);
      }
      if (r.value("op").toString() == "undone") {
        m_undone.insert(r.value("ref").toInt());
      }
    }
    return true;
  }

  bool create()
  {
    mkpath(parentOf(m_path));
    m_records.clear();
    m_undone.clear();
    return open(CREATE_NEW);
  }

  // the record's number; -1 when it couldn't be written (then the step isn't
  // taken)
  int append(QJsonObject r, bool flush = true)
  {
    const int seq = int(m_records.size());
    r.insert("seq", seq);
    QByteArray line = QJsonDocument(r).toJson(QJsonDocument::Compact) + '\n';
    DWORD written   = 0;
    LARGE_INTEGER zero = {}, before = {};
    const bool where =
        m_file != INVALID_HANDLE_VALUE &&
        ::SetFilePointerEx(m_file, zero, &before, FILE_CURRENT) != FALSE;
    if (m_file == INVALID_HANDLE_VALUE ||
        !::WriteFile(m_file, line.constData(), DWORD(line.size()), &written, nullptr) ||
        written != DWORD(line.size()) || (flush && !::FlushFileBuffers(m_file))) {
      RootCopy::warn(QStringLiteral("deploy: can't write %1").arg(native(m_path)));
      // what got written of it goes: a later record never follows half a line
      if (where) {
        ::SetFilePointerEx(m_file, before, nullptr, FILE_BEGIN);
        ::SetEndOfFile(m_file);
      }
      return -1;
    }
    if (flush && g_flushHook) {
      g_flushHook();
    }
    m_records.push_back(r);
    if (r.value("op").toString() == "undone") {
      m_undone.insert(r.value("ref").toInt());
    }
    return seq;
  }

  bool flush()
  {
    if (m_file == INVALID_HANDLE_VALUE || !::FlushFileBuffers(m_file)) {
      return false;
    }
    if (g_flushHook) {
      g_flushHook();
    }
    return true;
  }

  bool markUndone(int seq, bool flush = true)
  {
    return append(QJsonObject{{"op", "undone"}, {"ref", seq}}, flush) >= 0;
  }

  const std::vector<QJsonObject>& records() const { return m_records; }
  const QJsonObject& at(int seq) const { return m_records[size_t(seq)]; }
  bool undone(int seq) const { return m_undone.count(seq) > 0; }

  void close()
  {
    if (m_file != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_file);
      m_file = INVALID_HANDLE_VALUE;
    }
  }

  bool remove()
  {
    close();
    return ::DeleteFileW(w(m_path).c_str()) != FALSE || !info(m_path).exists;
  }

private:
  bool open(DWORD how)
  {
    close();
    m_file = ::CreateFileW(w(m_path).c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ, nullptr, how, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (m_file == INVALID_HANDLE_VALUE) {
      return false;
    }
    LARGE_INTEGER zero = {};
    ::SetFilePointerEx(m_file, zero, nullptr, FILE_END);
    return true;
  }

  QString m_path;
  HANDLE m_file = INVALID_HANDLE_VALUE;
  std::vector<QJsonObject> m_records;
  std::set<int> m_undone;
};

// the steps that are undone; the others only describe
bool undoable(const QString& op)
{
  static const QStringList ops = {"lock",    "target", "mkdir", "snapshot",
                                  "prepare", "item",   "aside", "junction"};
  return ops.contains(op);
}

// ---- processes

bool alive(quint32 pid, qint64 createdAt)
{
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
  if (h == nullptr) {
    return false;
  }
  const bool running = ::WaitForSingleObject(h, 0) == WAIT_TIMEOUT &&
                       (createdAt == 0 || processCreated(h) == createdAt);
  ::CloseHandle(h);
  return running;
}

bool recordedRunning(const Journal& j)
{
  const quint32 self = ::GetCurrentProcessId();
  for (const QJsonObject& r : j.records()) {
    const QString op = r.value("op").toString();
    if (op != "begin" && op != "process") {
      continue;
    }
    const quint32 pid = quint32(r.value("pid").toDouble());
    const qint64 at   = big(r.value("created"));
    if (op == "begin" && pid == self && at == processCreated(::GetCurrentProcess())) {
      continue;
    }
    if (alive(pid, at)) {
      return true;
    }
  }
  return false;
}

// ---- rules

NewFile ruleFor(const QJsonArray& rules, const QString& rel)
{
  for (const QJsonValue& v : rules) {
    const QJsonArray rule = v.toArray();
    const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(
                                    rule.at(0).toString(),
                                    QRegularExpression::NonPathWildcardConversion),
                                QRegularExpression::CaseInsensitiveOption);
    if (re.match(rel).hasMatch()) {
      return NewFile(rule.at(1).toInt());
    }
  }
  return NewFile::Capture;
}

// ---- walking a folder without following links

struct Entry
{
  QString rel;
  QString path;
  bool reparse = false;
};

// unread: the folders that couldn't be listed whole, by their path from root
void walk(const QString& root, const QString& rel, std::vector<Entry>& out,
          QStringList* unread = nullptr)
{
  WIN32_FIND_DATAW fd = {};
  const QString dir   = rel.isEmpty() ? root : join(root, rel);
  HANDLE h = ::FindFirstFileExW((w(dir) + L"\\*").c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD e = ::GetLastError();
    if (unread != nullptr && e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) {
      unread->append(rel);
    }
    return;
  }
  do {
    const QString name = QString::fromWCharArray(fd.cFileName);
    if (name == "." || name == "..") {
      continue;
    }
    const QString r       = rel.isEmpty() ? name : rel + '/' + name;
    const bool reparse    = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    const bool directory  = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (directory && !reparse) {
      walk(root, r, out, unread);
    } else {
      out.push_back({r, join(root, r), reparse});
    }
  } while (::FindNextFileW(h, &fd));
  if (unread != nullptr && ::GetLastError() != ERROR_NO_MORE_FILES) {
    unread->append(rel);  // cov-exclude: the disk failed halfway through the folder
  }
  ::FindClose(h);
}

// the folders below root (not through links), by their path from root
void walkDirs(const QString& root, const QString& rel, QStringList& out)
{
  WIN32_FIND_DATAW fd = {};
  const QString dir   = rel.isEmpty() ? root : join(root, rel);
  HANDLE h = ::FindFirstFileExW((w(dir) + L"\\*").c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, 0);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  do {
    const QString name = QString::fromWCharArray(fd.cFileName);
    if (name != "." && name != ".." && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
      const QString r = rel.isEmpty() ? name : rel + '/' + name;
      out.append(r);
      walkDirs(root, r, out);
    }
  } while (::FindNextFileW(h, &fd));
  ::FindClose(h);
}

// whether two files hold the same bytes
bool sameBytes(const QString& a, const QString& b)
{
  QFile fa(a), fb(b);
  if (fa.size() != fb.size() || !fa.open(QIODevice::ReadOnly) || !fb.open(QIODevice::ReadOnly)) {
    return false;
  }
  while (!fa.atEnd()) {
    if (fa.read(1 << 20) != fb.read(1 << 20)) {
      return false;
    }
  }
  return true;
}

// the empty folders below root, deepest first, and root
void removeEmptyDirs(const QString& root, bool andRoot)
{
  WIN32_FIND_DATAW fd = {};
  HANDLE h = ::FindFirstFileExW((w(root) + L"\\*").c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, 0);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      const QString name = QString::fromWCharArray(fd.cFileName);
      if (name != "." && name != ".." && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        removeEmptyDirs(join(root, name), true);
      }
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
  }
  if (andRoot) {
    ::RemoveDirectoryW(w(root).c_str());
  }
}

// ---- checking a plan

bool validRelative(const QString& rel)
{
  static const QRegularExpression badChars(QStringLiteral("[<>:\"|?*\\x00-\\x1f\\\\]"));
  static const QRegularExpression device(
      QStringLiteral("^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³]|conin\\$|conout\\$)$"),
      QRegularExpression::CaseInsensitiveOption);
  if (rel.isEmpty() || rel.startsWith('/') || rel.contains(badChars)) {
    return false;
  }
  for (const QString& part : rel.split('/')) {
    if (part.isEmpty() || part == "." || part == ".." || part.endsWith('.') ||
        part.endsWith(' ') || part.contains(device) ||
        part.section('.', 0, 0).trimmed().contains(device) ||
        part.endsWith(PartSuffix, Qt::CaseInsensitive) ||
        part.contains(AsideSuffix, Qt::CaseInsensitive) ||
        part.contains(JunctionTemp, Qt::CaseInsensitive)) {
      return false;
    }
  }
  return true;
}

bool validAbsolute(const QString& path)
{
  const QString p = clean(path);
  return !path.isEmpty() && QDir::isAbsolutePath(p) && !QDir(p).isRoot() &&
         !p.contains(QStringLiteral("/../")) && !p.endsWith(QStringLiteral("/.."));
}

struct Checked
{
  QString rel;
  QString source;
  Info src;
  // a hard link whatever the target's technique (Item::link)
  bool link = false;
};

QJsonArray rulesJson(const std::vector<Rule>& rules)
{
  QJsonArray a;
  for (const Rule& r : rules) {
    a.append(QJsonArray{r.pattern, int(r.action)});
  }
  return a;
}

QString techniqueName(Technique t)
{
  switch (t) {
  case Technique::Junction:
    return "junction";
  case Technique::Link:
    return "link";
  default:
    return "copy";
  }
}

// ---- deploying and giving back

enum class Outcome
{
  Done,
  Pending
};

class Engine
{
public:
  explicit Engine(const QString& stateDir)
      : m_state(clean(stateDir)), m_j(m_state),
        m_stamp(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz"))
  {}

  Result result;

  // ---- the plan, checked: errors stop it, refused files are listed
  bool check(const Plan& plan, std::map<QString, std::vector<Checked>>& files)
  {
    if (!validAbsolute(m_state)) {
      return fail(tr("The deployment's state folder isn't a full path: %1").arg(native(m_state)));
    }
    if (!validAbsolute(plan.lockFile)) {
      return fail(tr("The deployment has no lock file"));
    }
    QStringList roots;
    for (const QString& root : plan.sourceRoots) {
      const QString f = finalPath(root);
      if (!f.isEmpty()) {
        roots.append(f);
      }
    }
    QStringList ids;
    for (size_t i = 0; i < plan.targets.size(); ++i) {
      const Target& t = plan.targets[i];
      static const QRegularExpression idChars(QStringLiteral("^[A-Za-z0-9_.-]+$"));
      if (!t.id.contains(idChars) || ids.contains(t.id, Qt::CaseInsensitive)) {
        return fail(tr("Deployment target \"%1\": its name is missing, repeated or has "
                       "other characters")
                        .arg(t.id));
      }
      ids.append(t.id);
      if (!validAbsolute(t.path)) {
        return fail(tr("Deployment target \"%1\": not a full folder path: %2")
                        .arg(t.id, native(t.path)));
      }
      const QString p = clean(t.path);
      auto overlaps   = [&](const QString& other) {
        return !other.isEmpty() && (within(p, other) || within(other, p));
      };
      if (overlaps(m_state) || overlaps(clean(t.captureDir)) || within(plan.lockFile, p)) {
        return fail(tr("Deployment target \"%1\" overlaps MO2's own folders: %2")
                        .arg(t.id, native(p)));
      }
      for (const QString& root : plan.sourceRoots) {
        if (overlaps(clean(root)) || (!finalPath(root).isEmpty() && overlaps(finalPath(root)))) {
          return fail(tr("Deployment target \"%1\" overlaps the mods: %2")
                          .arg(t.id, native(p)));
        }
      }
      for (size_t k = 0; k < i; ++k) {
        const Target& o = plan.targets[k];
        if (overlaps(clean(o.path)) && !nestable(o, t) && !nestable(t, o)) {
          return fail(tr("Deployment targets \"%1\" and \"%2\" overlap")
                          .arg(o.id, t.id));
        }
      }
      m_planTargets.push_back({t.id, p});
      if (!t.linkTo.isEmpty()) {
        // a junction straight to a folder of MO2's (a profile's saves)
        const QString to = clean(t.linkTo);
        if (t.technique != Technique::Junction || !t.files.empty() || !validAbsolute(to)) {
          return fail(tr("Deployment target \"%1\": a junction to a folder takes no files "
                         "and a full path")
                          .arg(t.id));
        }
        mkpath(to);
        const QString real = finalPath(to);
        const bool inside  = std::any_of(roots.begin(), roots.end(), [&](const QString& r) {
          return within(real, r);
        });
        if (real.isEmpty() || !inside || info(to).reparse) {
          return fail(tr("Deployment target \"%1\": %2 isn't a folder of MO2's")
                          .arg(t.id, native(to)));
        }
      }

      std::vector<Checked>& out = files[t.id];
      QSet<QString> seen;
      for (const Item& item : t.files) {
        const QString rel = QDir::fromNativeSeparators(item.relativePath);
        auto refuse       = [&](const QString& why) {
          result.failed.append(QStringLiteral("%1: %2 (%3)").arg(t.id, rel, why));
          RootCopy::warn(QStringLiteral("deploy: %1: %2 refused: %3")
                             .arg(t.id, rel, why));
        };
        if (!validRelative(rel)) {
          refuse(tr("not a plain path inside the target"));
          continue;
        }
        if (seen.contains(rel.toLower())) {
          refuse(tr("given twice"));
          continue;
        }
        const Info s = info(item.source);
        if (!s.exists || s.dir) {
          refuse(tr("the source is missing"));
          continue;
        }
        if (s.reparse) {
          refuse(tr("the source is a link"));
          continue;
        }
        const QString real = finalPath(item.source);
        const bool inside  = std::any_of(roots.begin(), roots.end(), [&](const QString& r) {
          return within(real, r);
        });
        if (real.isEmpty() || !inside) {
          refuse(tr("the source is outside the mods (through a link?)"));
          continue;
        }
        seen.insert(rel.toLower());
        out.push_back({rel, clean(item.source), s, item.link});
      }
    }
    // an outer target's file can't go into a target inside it
    for (const Target& t : plan.targets) {
      const QStringList nested = nestedIn(t.id, clean(t.path));
      if (nested.isEmpty()) {
        continue;
      }
      std::vector<Checked>& out = files[t.id];
      for (auto c = out.begin(); c != out.end();) {
        if (underNested(join(clean(t.path), c->rel), nested)) {
          result.failed.append(
              QStringLiteral("%1: %2 (%3)").arg(t.id, c->rel, tr("inside another target")));
          RootCopy::warn(QStringLiteral("deploy: %1: %2 refused: inside another target")
                             .arg(t.id, c->rel));
          c = out.erase(c);
        } else {
          ++c;
        }
      }
    }
    return true;
  }

  // ---- a new deployment
  bool deployFresh(const Plan& plan, const std::map<QString, std::vector<Checked>>& files)
  {
    if (!lockFree(plan)) {
      return false;
    }
    if (!m_j.create()) {
      return fail(tr("Can't write the deployment's journal in %1").arg(native(m_state)));
    }
    QJsonArray markers;
    for (const QString& m : plan.updateMarkers) {
      const Info i = info(m);
      if (i.exists && !i.dir) {
        markers.append(QJsonObject{{"path", clean(m)}, {"size", big(i.size)}, {"time", big(i.time)}});
      }
    }
    if (m_j.append({{"op", "begin"},
                    {"owner", plan.owner},
                    {"pid", double(::GetCurrentProcessId())},
                    {"created", big(processCreated(::GetCurrentProcess()))},
                    {"markers", markers}}) < 0) {
      m_j.remove();
      return fail(tr("Can't write the deployment's journal in %1").arg(native(m_state)));
    }
    bool ok = takeLock(plan);
    for (size_t i = 0; ok && i < plan.targets.size(); ++i) {
      ok = deployTarget(plan.targets[i], files.at(plan.targets[i].id));
    }
    if (ok && m_j.append({{"op", "deployed"}}) >= 0) {
      result.ok = true;
      return true;
    }
    rollBack();
    return false;
  }

  // ---- a deployment already there: only the differences
  bool deployChanges(const Plan& plan, const std::map<QString, std::vector<Checked>>& files)
  {
    struct Current
    {
      int seq = -1;
      std::map<QString, int> items;  // rel (lower case) -> seq
    };
    std::map<QString, Current> current;
    for (int seq : liveOps()) {
      const QJsonObject& r = m_j.at(seq);
      const QString op     = r.value("op").toString();
      if (op == "target") {
        current[r.value("id").toString()].seq = seq;
      } else if (op == "item") {
        current[r.value("id").toString()].items[r.value("rel").toString().toLower()] = seq;
      }
    }

    std::vector<QString> dropTargets, newTargets;
    std::map<QString, std::vector<int>> dropItems;
    std::map<QString, std::vector<const Checked*>> newItems;
    for (const auto& [id, cur] : current) {
      const auto t = std::find_if(plan.targets.begin(), plan.targets.end(),
                                  [&](const Target& x) { return x.id == id; });
      const QJsonObject& r = m_j.at(cur.seq);
      if (t == plan.targets.end() || !same(r.value("path").toString(), t->path) ||
          r.value("technique").toString() != techniqueName(t->technique) ||
          r.value("rules").toArray() != rulesJson(t->rules) ||
          r.value("capture").toString() != clean(t->captureDir) ||
          r.value("linkTo").toString() != clean(t->linkTo)) {
        dropTargets.push_back(id);
        if (t != plan.targets.end()) {
          newTargets.push_back(id);
        }
        continue;
      }
      const std::vector<Checked>& want = files.at(id);
      std::map<QString, const Checked*> wanted;
      for (const Checked& c : want) {
        wanted[c.rel.toLower()] = &c;
      }
      for (const auto& [rel, seq] : cur.items) {
        const QJsonObject& item = m_j.at(seq);
        const auto found        = wanted.find(rel);
        if (found == wanted.end() || !sameSource(item, *found->second)) {
          dropItems[id].push_back(seq);
        }
      }
      for (const Checked& c : want) {
        const auto found = cur.items.find(c.rel.toLower());
        if (found == cur.items.end() || !sameSource(m_j.at(found->second), c)) {
          newItems[id].push_back(&c);
        }
      }
    }
    for (const Target& t : plan.targets) {
      if (current.count(t.id) == 0) {
        newTargets.push_back(t.id);
      }
    }

    size_t itemChanges = 0;
    for (const auto& [id, v] : dropItems) {
      itemChanges += v.size();
    }
    for (const auto& [id, v] : newItems) {
      itemChanges += v.size();
    }
    if (dropTargets.empty() && newTargets.empty() && itemChanges == 0) {
      result.unchanged = true;
      result.ok        = true;
      return true;
    }
    if (recordedRunning(m_j)) {
      result.busy = true;
      return fail(tr("A program started with the deployment still runs; it can't "
                     "change until that program closes"));
    }

    if (m_j.append({{"op", "change"}}) < 0) {
      return fail(tr("Can't write the deployment's journal in %1").arg(native(m_state)));
    }
    // targets that changed shape are given back whole and done again
    for (const QString& id : dropTargets) {
      std::vector<int> ops;
      for (int seq : liveOps()) {
        if (m_j.at(seq).value("id").toString() == id) {
          ops.push_back(seq);
        }
      }
      if (!undoAll(ops)) {
        return fail(tr("Files of the deployment are in use; it will be given back "
                       "when they are free"));
      }
    }
    // files that went or changed, then the new ones
    for (const auto& [id, seqs] : dropItems) {
      for (int seq : seqs) {
        std::vector<int> ops = {seq};
        const int aside      = m_j.at(seq).value("aside").toInt(-1);
        if (aside >= 0) {
          ops.insert(ops.begin(), aside);
        }
        if (!undoAll(ops)) {
          return fail(tr("Files of the deployment are in use; it will be given back "
                         "when they are free"));
        }
      }
    }
    for (const auto& [id, list] : newItems) {
      const auto t = std::find_if(plan.targets.begin(), plan.targets.end(),
                                  [&](const Target& x) { return x.id == id; });
      for (const Checked* c : list) {
        if (t->technique == Technique::Junction) {
          placePrepared(*t, preparedFor(id), *c, true);
        } else if (!placeInPlace(*t, *c)) {
          rollBack();
          return false;
        }
        ++result.changes;
      }
    }
    for (const QString& id : newTargets) {
      const auto t = std::find_if(plan.targets.begin(), plan.targets.end(),
                                  [&](const Target& x) { return x.id == id; });
      if (!deployTarget(*t, files.at(id))) {
        rollBack();
        return false;
      }
    }
    result.changes += int(dropTargets.size() + newTargets.size());
    if (m_j.append({{"op", "deployed"}}) < 0) {
      rollBack();
      return false;
    }
    result.ok = true;
    return true;
  }

  Journal& journal() { return m_j; }

  // whether the last thing the journal did was finishing a deployment
  bool complete() const
  {
    for (auto r = m_j.records().rbegin(); r != m_j.records().rend(); ++r) {
      const QString op = r->value("op").toString();
      if (op == "deployed") {
        return true;
      }
      if (op == "begin" || op == "change" || op == "restoring") {
        return false;
      }
    }
    return false;
  }

  // ---- giving everything back
  bool restoreAll()
  {
    m_gameUpdated = gameUpdated();
    if (m_gameUpdated) {
      RootCopy::warn(QStringLiteral("deploy: the game's files changed while deployed (an "
                                    "update): what appeared in its folders stays"));
      // an earlier try that had to wait may have gone past the files the update put
      // there: they stay, and the originals set aside for them are still to be kept
      for (int seq = 0; seq < int(m_j.records().size()); ++seq) {
        const QJsonObject& r = m_j.at(seq);
        const QString dest   = r.value("dest").toString();
        if (r.value("op").toString() != "item" || !m_j.undone(seq) || inPrepared(dest)) {
          continue;
        }
        const Info i = info(dest);
        if (i.exists && !i.dir && !i.reparse) {
          m_updatedDests.insert(clean(dest).toLower());
        }
      }
    }
    if (m_j.append({{"op", "restoring"}}) < 0) {
      return fail(tr("Can't write the deployment's journal in %1").arg(native(m_state)));
    }
    std::vector<int> ops = liveOps();
    // the prepared folders' files stay for the next run
    m_keepCache = true;
    const bool undone = undoAll(ops);
    m_keepCache = false;
    if (!undone) {
      return false;
    }
    writeCache();
    m_j.remove();
    removeEmptyDirs(m_state + "/prepared", true);
    ::RemoveDirectoryW(w(m_state).c_str());
    result.ok = true;
    return true;
  }

private:
  // a game executable recorded at the start isn't the same any more
  bool gameUpdated() const
  {
    for (const QJsonObject& r : m_j.records()) {
      if (r.value("op").toString() != "begin") {
        continue;
      }
      for (const QJsonValue& v : r.value("markers").toArray()) {
        const QJsonObject m = v.toObject();
        const Info i        = info(m.value("path").toString());
        if (i.unread) {
          continue;  // it is there, and nothing says it changed
        }
        if (!i.exists || i.size != big(m.value("size")) || !sameTime(i.time, big(m.value("time")))) {
          return true;
        }
      }
    }
    return false;
  }

  bool fail(const QString& error)
  {
    result.error = error;
    RootCopy::warn(QStringLiteral("deploy: %1").arg(error));
    return false;
  }

  void rollBack()
  {
    RootCopy::warn(QStringLiteral("deploy: giving back what was done"));
    if (m_j.append({{"op", "restoring"}}) >= 0 && undoAll(liveOps())) {
      m_j.remove();
      removeEmptyDirs(m_state + "/prepared", true);
    }
    result.ok = false;
  }

  bool sameSource(const QJsonObject& item, const Checked& c) const
  {
    return same(item.value("src").toString(), c.source) &&
           big(item.value("size")) == c.src.size && big(item.value("time")) == c.src.time &&
           quint32(item.value("vol").toDouble()) == c.src.vol &&
           item.value("index").toString().toULongLong() == c.src.index;
  }

  QString preparedFor(const QString& id) const { return m_state + "/prepared/" + id; }

  // ---- the prepared folders kept between runs: what a give back leaves
  // there is listed in cache.json, so the next deploy only adds and removes
  // what changed

  QString cachePath() const { return m_state + "/cache.json"; }

  bool inPrepared(const QString& path) const
  {
    return clean(path).startsWith(m_state + "/prepared/", Qt::CaseInsensitive);
  }

  void keep(const QString& path, const Info& d)
  {
    const QString key = clean(path).toLower();
    if (!m_keptPaths.contains(key)) {
      m_keptPaths.insert(key);
      m_kept.push_back({clean(path), d});
      ++result.kept;
    }
  }

  static bool cached(const QHash<QString, Info>& cache, const QString& key, const Info& d)
  {
    const auto c = cache.constFind(key);
    return c != cache.constEnd() && c->vol == d.vol && c->index == d.index &&
           c->size == d.size && c->time == d.time;
  }

  QHash<QString, Info> readCache() const
  {
    QHash<QString, Info> cache;
    QFile f(cachePath());
    if (!f.open(QIODevice::ReadOnly)) {
      return cache;
    }
    const QJsonArray files =
        QJsonDocument::fromJson(f.readAll()).object().value("files").toArray();
    for (const QJsonValue& v : files) {
      const QJsonObject o = v.toObject();
      cache.insert(clean(o.value("path").toString()).toLower(), readCacheEntry(o));
    }
    return cache;
  }

  // the files kept now, and those listed before that are still the same
  // files (a target a crash left out of the journal)
  void writeCache()
  {
    QJsonArray files;
    auto add = [&](const QString& path, const Info& d) {
      QJsonObject o{{"path", path},
                    {"size", big(d.size)},
                    {"time", big(d.time)},
                    {"vol", double(d.vol)},
                    {"index", QString::number(d.index)}};
      if (d.srcIndex != 0) {
        o.insert("srcVol", double(d.srcVol));
        o.insert("srcIndex", QString::number(d.srcIndex));
      }
      files.append(o);
    };
    QFile old(cachePath());
    if (old.open(QIODevice::ReadOnly)) {
      const QJsonArray before =
          QJsonDocument::fromJson(old.readAll()).object().value("files").toArray();
      old.close();
      for (const QJsonValue& v : before) {
        const QString path = clean(v.toObject().value("path").toString());
        const QString key  = path.toLower();
        if (m_keptPaths.contains(key)) {
          continue;
        }
        const QHash<QString, Info> one{{key, readCacheEntry(v.toObject())}};
        Info d = info(path);
        if (d.exists && cached(one, key, d)) {
          d.srcVol   = one.value(key).srcVol;
          d.srcIndex = one.value(key).srcIndex;
          add(path, d);
        }
      }
    }
    for (const Kept& k : m_kept) {
      if (info(k.path).exists) {
        add(k.path, k.d);
      }
    }
    if (files.isEmpty()) {
      QFile::remove(cachePath());
      return;
    }
    QSaveFile f(cachePath());
    if (f.open(QIODevice::WriteOnly)) {
      f.write(QJsonDocument(QJsonObject{{"files", files}}).toJson(QJsonDocument::Compact));
      f.commit();
    }
  }

  static Info readCacheEntry(const QJsonObject& o)
  {
    Info i;
    i.exists = true;
    i.size   = big(o.value("size"));
    i.time   = big(o.value("time"));
    i.vol    = quint32(o.value("vol").toDouble());
    i.index  = o.value("index").toString().toULongLong();
    i.srcVol   = quint32(o.value("srcVol").toDouble());
    i.srcIndex = o.value("srcIndex").toString().toULongLong();
    return i;
  }

  // before a junction target's folder is prepared: what is there and still
  // wanted stays (have), what MO2 kept and isn't wanted goes, anything else
  // is moved to stale/
  void syncPrepared(const Target& t, const std::vector<Checked>& files, std::vector<bool>& have)
  {
    have.assign(files.size(), false);
    const QString prepared = preparedFor(t.id);
    if (!info(prepared).exists) {
      return;
    }
    const QHash<QString, Info> cache = readCache();
    QHash<QString, size_t> wanted;
    for (size_t n = 0; n < files.size(); ++n) {
      wanted.insert(files[n].rel.toLower(), n);
    }
    std::vector<Entry> found;
    walk(prepared, QString(), found);
    for (const Entry& e : found) {
      const Info d    = info(e.path);
      const bool ours = !e.reparse && d.exists && !d.dir && cached(cache, e.path.toLower(), d);
      const auto want = wanted.constFind(e.rel.toLower());
      if (want != wanted.constEnd() && !e.reparse && d.exists && !d.dir) {
        const Checked& c = files[*want];
        const bool link  = d.vol == c.src.vol && d.index == c.src.index;
        // a copy of the same file: a mod reinstalled with another file of
        // the same size and time is copied again
        const Info was  = cache.value(e.path.toLower());
        const bool from = was.srcIndex == 0 || (was.srcVol == c.src.vol && was.srcIndex == c.src.index);
        const bool copy = ours && from && d.links <= 1 && d.size == c.src.size && d.time == c.src.time;
        if ((link || copy) && e.rel == c.rel) {
          have[*want] = true;
          ++result.reused;
          continue;
        }
      }
      if (ours && removeName(e.path)) {
        continue;
      }
      // not known to be MO2's (or can't be removed): kept aside
      const QString stale = join(m_state + "/stale/" + m_stamp + "-" + t.id, e.rel);
      DWORD error         = 0;
      mkpath(parentOf(stale));
      if (!moveTo(e.path, stale, false, &error)) {
        RootCopy::warn(QStringLiteral("deploy: %1 can't be cleared").arg(native(e.path)));
      }
    }
    removeEmptyDirs(prepared, false);
  }

  std::vector<int> liveOps() const
  {
    std::vector<int> ops;
    for (const QJsonObject& r : m_j.records()) {
      const int seq = r.value("seq").toInt();
      if (undoable(r.value("op").toString()) && !m_j.undone(seq)) {
        ops.push_back(seq);
      }
    }
    return ops;
  }

  // newest first; stops at the first one still in use
  bool undoAll(std::vector<int> ops)
  {
    std::sort(ops.begin(), ops.end(), std::greater<int>());
    // a file or folder MO2 placed (an item, a folder it made) is undone the
    // same way twice: its "undone" line needn't reach the disk at once. Every
    // other step gives back something of the user's, and before it the lines
    // so far are flushed: a deployed file is never taken for the user's
    for (int seq : ops) {
      if (m_j.undone(seq)) {
        continue;  // cov-exclude: the lists are made of steps still in place
      }
      const QString op = m_j.at(seq).value("op").toString();
      const bool cheap = op == QLatin1String("item") || op == QLatin1String("mkdir");
      if (!cheap && !m_j.flush()) {
        return false;
      }
      step(QStringLiteral("undo %1").arg(op));
      if (undo(seq) == Outcome::Pending) {
        ++result.pending;
        m_j.flush();
        return false;
      }
      if (!m_j.markUndone(seq, !cheap)) {
        return false;
      }
      step(QStringLiteral("undone"));
    }
    return m_j.flush();
  }

  // ---- the lock

  bool lockFree(const Plan& plan)
  {
    QString heldBy;
    const QString owner = lockOwner(plan.lockFile, &heldBy);
    if (owner.isEmpty() && !info(plan.lockFile).exists) {
      return true;
    }
    if (!heldBy.isEmpty() && !same(heldBy, m_state) && hasJournal(heldBy)) {
      result.busy = true;
      return fail(tr("%1 has its files deployed for this game (%2). Close what runs "
                     "from it, or start it with --restore-deploy")
                      .arg(owner, native(heldBy)));
    }
    // left by a deployment that was given back, or by this one
    DWORD error = 0;
    if (!removeName(plan.lockFile, &error)) {
      return fail(tr("Can't take the lock %1").arg(native(plan.lockFile)));
    }
    return true;
  }

  bool takeLock(const Plan& plan)
  {
    if (!ensureDirs(QString(), parentOf(plan.lockFile))) {
      return false;
    }
    if (m_j.append({{"op", "lock"}, {"id", ""}, {"path", clean(plan.lockFile)}}) < 0) {
      return false;
    }
    step(QStringLiteral("lock"));
    HANDLE h = ::CreateFileW(w(plan.lockFile).c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      result.busy = true;
      return fail(tr("Another instance is deploying to this game right now (%1)")
                      .arg(native(plan.lockFile)));
    }
    const QByteArray bytes =
        QJsonDocument(QJsonObject{{"owner", plan.owner},
                                  {"stateDir", m_state},
                                  {"pid", double(::GetCurrentProcessId())}})
            .toJson(QJsonDocument::Compact);
    DWORD written = 0;
    const bool signedIt =
        ::WriteFile(h, bytes.constData(), DWORD(bytes.size()), &written, nullptr) &&
        written == DWORD(bytes.size());
    ::FlushFileBuffers(h);
    ::CloseHandle(h);
    if (!signedIt) {
      // without a name on it, another instance would take it for a leftover
      removeName(plan.lockFile);
      return fail(tr("Can't take the lock %1").arg(native(plan.lockFile)));
    }
    step(QStringLiteral("locked"));
    return true;
  }

  // ---- placing

  // the missing folders down to dir, each journaled before it is made
  bool ensureDirs(const QString& id, const QString& dir)
  {
    QStringList missing;
    for (QString d = clean(dir); !info(d).exists; d = parentOf(d)) {
      if (QDir(d).isRoot() || d == parentOf(d)) {
        return fail(tr("The folder %1 can't be made").arg(native(dir)));
      }
      missing.prepend(d);
    }
    for (const QString& d : missing) {
      if (m_j.append({{"op", "mkdir"}, {"id", id}, {"path", d}}) < 0) {
        return false;
      }
      step(QStringLiteral("mkdir"));
      if (!::CreateDirectoryW(w(d).c_str(), nullptr) && !info(d).dir) {
        return fail(tr("The folder %1 can't be made").arg(native(d)));
      }
    }
    return true;
  }

  QJsonObject targetRecord(const Target& t) const
  {
    return {{"op", "target"},
            {"id", t.id},
            {"path", clean(t.path)},
            {"technique", techniqueName(t.technique)},
            {"rules", rulesJson(t.rules)},
            {"capture", clean(t.captureDir)},
            {"linkTo", clean(t.linkTo)}};
  }

  QJsonObject itemRecord(const Target& t, const Checked& c, const QString& dest,
                         int aside = -1) const
  {
    QJsonObject r{{"op", "item"},
                  {"id", t.id},
                  {"rel", c.rel},
                  {"src", c.source},
                  {"dest", dest},
                  {"size", big(c.src.size)},
                  {"time", big(c.src.time)},
                  {"vol", double(c.src.vol)},
                  {"index", QString::number(c.src.index)}};
    if (aside >= 0) {
      r.insert("aside", aside);
    }
    return r;
  }

  // a hard link, or a copy where the volume has none (or the source is
  // elsewhere); never over something
  bool place(const QString& source, const QString& dest, bool link)
  {
    bool instead = false;
    if (link) {
      if (::CreateHardLinkW(w(dest).c_str(), w(source).c_str(), nullptr)) {
        ++result.linked;
        return true;
      }
      const DWORD e = ::GetLastError();
      if (e != ERROR_NOT_SAME_DEVICE && e != ERROR_INVALID_FUNCTION &&
          e != ERROR_NOT_SUPPORTED && e != ERROR_TOO_MANY_LINKS && e != ERROR_ACCESS_DENIED) {
        return false;
      }
      // the volume has no hard links (FAT, exFAT, a network share) or the
      // source is on another one
      instead = e == ERROR_NOT_SAME_DEVICE || e == ERROR_INVALID_FUNCTION ||
                e == ERROR_NOT_SUPPORTED;
    }
    const QString part = partPath(dest);
    removeName(part);
    if (!::CopyFileW(w(source).c_str(), w(part).c_str(), FALSE)) {
      return false;
    }
    const DWORD a = ::GetFileAttributesW(w(part).c_str());
    ::SetFileAttributesW(w(part).c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    // no write-through: a copy is MO2's file, recorded in the journal before
    // it was made (and CopyFile doesn't flush its data either)
    if (!::MoveFileExW(w(part).c_str(), w(dest).c_str(), 0)) {
      removeName(part);
      return false;
    }
    ++result.copied;
    if (instead) {
      ++result.copiedForLinks;
    }
    return true;
  }

  // the user's folder set aside and a junction to `to` in its place
  bool placeJunction(const Target& t, const QString& path, const QString& to)
  {
    const QString prepared = to;
    if (info(path).exists) {
      const QString aside = freeName(path, AsideSuffix);
      if (m_j.append({{"op", "aside"}, {"id", t.id}, {"from", path}, {"to", aside}}) < 0) {
        return false;
      }
      step(QStringLiteral("aside"));
      DWORD e = 0;
      if (!moveTo(path, aside, false, &e)) {
        return fail(
            inUse(e) || e == ERROR_ACCESS_DENIED
                ? tr("%1 is in use by another program; close it and try again")
                      .arg(native(path))
                : tr("Can't rename %1 (error %2)").arg(native(path)).arg(e));
      }
      ++result.setAside;
      step(QStringLiteral("set aside"));
    }
    const QString temp = freeName(path, JunctionTemp);
    if (m_j.append({{"op", "junction"},
                    {"id", t.id},
                    {"path", path},
                    {"temp", temp},
                    {"to", prepared}}) < 0) {
      return false;
    }
    step(QStringLiteral("junction"));
    DWORD e = 0;
    if (!makeFolderLink(temp, prepared)) {
      return fail(tr("Can't make a junction at %1 (error %2)")
                      .arg(native(path))
                      .arg(::GetLastError()));
    }
    step(QStringLiteral("junction made"));
    if (!moveTo(temp, path, false, &e)) {
      return fail(tr("Can't put the junction at %1 (error %2)").arg(native(path)).arg(e));
    }
    ++result.junctions;
    step(QStringLiteral("junction placed"));
    return true;
  }

  bool deployTarget(const Target& t, const std::vector<Checked>& files)
  {
    if (m_j.append(targetRecord(t)) < 0) {
      return false;
    }
    if (t.technique == Technique::Junction) {
      const QString path = clean(t.path);
      if (!ensureDirs(t.id, parentOf(path))) {
        return false;
      }
      const QString prepared = t.linkTo.isEmpty() ? preparedFor(t.id) : clean(t.linkTo);
      if (!t.linkTo.isEmpty()) {
        return placeJunction(t, path, prepared);
      }
      if (m_j.append({{"op", "prepare"}, {"id", t.id}, {"path", prepared}}) < 0) {
        return false;
      }
      step(QStringLiteral("prepare"));
      // what the last run left there and is still wanted stays
      std::vector<bool> have;
      syncPrepared(t, files, have);
      step(QStringLiteral("synced"));
      if (!mkpath(prepared)) {
        return fail(tr("Can't make %1").arg(native(prepared)));
      }
      // the prepared folder is MO2's alone until the junction points to it:
      // all of its files are journaled at once
      for (const Checked& c : files) {
        m_j.append(itemRecord(t, c, join(prepared, c.rel)), false);
      }
      if (!m_j.flush()) {
        return false;
      }
      step(QStringLiteral("items"));
      for (size_t n = 0; n < files.size(); ++n) {
        const Checked& c = files[n];
        if (have[n]) {
          continue;
        }
        const QString dest = join(prepared, c.rel);
        mkpath(parentOf(dest));
        if (!place(c.source, dest, true)) {
          result.failed.append(QStringLiteral("%1: %2").arg(t.id, c.rel));
          RootCopy::warn(QStringLiteral("deploy: %1: %2 can't be placed").arg(t.id, c.rel));
        }
        step(QStringLiteral("placed"));
      }

      return placeJunction(t, path, prepared);
    }

    // in place: what is there before is listed, so what appears can be told
    const QString root = clean(t.path);
    if (!ensureDirs(t.id, root)) {
      return false;
    }
    const Info r = info(root);
    if (!r.dir) {
      return fail(tr("Deployment target %1 isn't a folder").arg(native(root)));
    }
    std::vector<Entry> before;
    QStringList unread;
    walk(root, QString(), before, &unread);
    // what is in them isn't known: nothing there is taken for new afterwards
    for (const QString& d : unread) {
      RootCopy::warn(
          QStringLiteral("deploy: %1 can't be listed; its files are left alone")
              .arg(native(d.isEmpty() ? root : join(root, d))));
    }
    const QStringList nested = nestedIn(t.id, root);
    QJsonArray names;
    for (const Entry& e : before) {
      if (!underNested(e.path, nested)) {
        names.append(e.rel);
      }
    }
    // and its folders: one the game makes is taken away with what it holds
    QStringList beforeDirs;
    walkDirs(root, QString(), beforeDirs);
    QJsonArray dirs;
    for (const QString& d : beforeDirs) {
      if (!underNested(join(root, d), nested)) {
        dirs.append(d);
      }
    }
    // what is about to be placed, and the folders it will make: their own
    // records reach the disk only with the target's flush, so after a power
    // cut these tell MO2's files from anyone else's
    QJsonArray planned, newDirs;
    QSet<QString> seenDirs;
    for (const Checked& c : files) {
      planned.append(QJsonObject{{"rel", c.rel},
                                 {"size", big(c.src.size)},
                                 {"time", big(c.src.time)},
                                 {"vol", double(c.src.vol)},
                                 {"index", QString::number(c.src.index)}});
      QString d = root;
      const QStringList parts = c.rel.split('/');
      for (int i = 0; i + 1 < parts.size(); ++i) {
        d = join(d, parts[i]);
        if (!seenDirs.contains(d.toLower())) {
          seenDirs.insert(d.toLower());
          if (!info(d).exists) {
            newDirs.append(d);
          }
        }
      }
    }
    if (m_j.append({{"op", "snapshot"},
                    {"id", t.id},
                    {"path", root},
                    {"files", names},
                    {"dirs", dirs},
                    {"planned", planned},
                    {"newDirs", newDirs},
                    {"unread", QJsonArray::fromStringList(unread)}}) < 0) {
      return false;
    }
    step(QStringLiteral("snapshot"));
    for (const Checked& c : files) {
      if (!placeInPlace(t, c)) {
        return false;
      }
    }
    return m_j.flush();
  }

  // one file into a prepared folder that may already be in use (a change)
  void placePrepared(const Target& t, const QString& prepared, const Checked& c, bool live)
  {
    const QString dest = join(prepared, c.rel);
    if (live && info(dest).exists) {
      // written there while deployed: dealt with as the rules say first
      if (dispose(targetRecordOf(t.id), c.rel, dest, false) == Outcome::Pending) {
        result.failed.append(QStringLiteral("%1: %2 (in use)").arg(t.id, c.rel));
        return;
      }
    }
    if (m_j.append(itemRecord(t, c, dest)) < 0) {
      return;
    }
    step(QStringLiteral("item"));
    mkpath(parentOf(dest));
    if (!place(c.source, dest, true)) {
      result.failed.append(QStringLiteral("%1: %2").arg(t.id, c.rel));
    }
    step(QStringLiteral("placed"));
  }

  // false only when the journal can't be written
  bool placeInPlace(const Target& t, const Checked& c)
  {
    const QString root = clean(t.path);
    const QString dest = join(root, c.rel);
    auto refuse        = [&](const QString& why) {
      result.failed.append(QStringLiteral("%1: %2 (%3)").arg(t.id, c.rel, why));
      RootCopy::warn(QStringLiteral("deploy: %1: %2 not placed: %3").arg(t.id, c.rel, why));
      return true;
    };
    // nothing goes through a link in the target, or into a file's place
    QString d = root;
    const QStringList parts = c.rel.split('/');
    for (int i = 0; i + 1 < parts.size(); ++i) {
      d            = join(d, parts[i]);
      const Info f = info(d);
      if (f.exists && (f.reparse || !f.dir)) {
        return refuse(tr("a link or a file is in the way"));
      }
      if (!f.exists) {
        // a folder or file MO2 adds where nothing was: its line reaches the
        // disk with the next flush (a step on the user's files, the target's
        // end); a process crash keeps it anyway, only a power cut before
        // that flush could leave it unrecorded
        if (m_j.append({{"op", "mkdir"}, {"id", t.id}, {"path", d}}, false) < 0) {
          return false;
        }
        step(QStringLiteral("mkdir"));
        if (!::CreateDirectoryW(w(d).c_str(), nullptr)) {
          return refuse(tr("its folder can't be made"));
        }
      }
    }
    const Info there = info(dest);
    int aside        = -1;
    if (there.exists) {
      if (there.dir) {
        return refuse(tr("a folder is in the way"));
      }
      const QString to = freeName(dest, AsideSuffix);
      aside = m_j.append({{"op", "aside"}, {"id", t.id}, {"from", dest}, {"to", to}});
      if (aside < 0) {
        return false;
      }
      step(QStringLiteral("aside"));
      DWORD e = 0;
      if (!moveTo(dest, to, false, &e)) {
        m_j.markUndone(aside);
        return refuse(inUse(e) ? tr("the file there is in use")
                               : tr("the file there can't be renamed"));
      }
      ++result.setAside;
      step(QStringLiteral("set aside"));
    }
    const int seq = m_j.append(itemRecord(t, c, dest, aside), aside >= 0);
    if (seq < 0) {
      return false;
    }
    step(QStringLiteral("item"));
    if (!place(c.source, dest, c.link || t.technique == Technique::Link)) {
      // the user's file goes back at once
      if (undoAll(aside >= 0 ? std::vector<int>{aside, seq} : std::vector<int>{seq})) {
        return refuse(tr("it can't be linked or copied"));
      }
      return false;
    }
    step(QStringLiteral("placed"));
    return true;
  }

  // ---- undoing

  QJsonObject targetRecordOf(const QString& id) const
  {
    for (auto r = m_j.records().rbegin(); r != m_j.records().rend(); ++r) {
      if (r->value("op").toString() == "target" && r->value("id").toString() == id) {
        return *r;
      }
    }
    return {};
  }

  Outcome undo(int seq)
  {
    const QJsonObject& r = m_j.at(seq);
    const QString op     = r.value("op").toString();
    if (op == "lock") {
      QString heldBy;
      lockOwner(r.value("path").toString(), &heldBy);
      if (!heldBy.isEmpty() && same(heldBy, m_state)) {
        removeName(r.value("path").toString());
      }
    } else if (op == "mkdir") {
      const Info i = info(r.value("path").toString());
      if (i.dir && !i.reparse) {
        ::RemoveDirectoryW(w(r.value("path").toString()).c_str());
      }
    } else if (op == "junction") {
      return undoJunction(r);
    } else if (op == "aside") {
      return undoAside(r);
    } else if (op == "item") {
      return undoItem(r);
    } else if (op == "prepare") {
      return sweepPrepared(r);
    } else if (op == "snapshot") {
      return sweepInPlace(r);
    }
    return Outcome::Done;
  }

  Outcome undoJunction(const QJsonObject& r)
  {
    for (const QString& p : {r.value("path").toString(), r.value("temp").toString()}) {
      QString to;
      const Link link = readLink(p, &to);
      if (link == Link::Unreadable) {
        // something holds it for a moment (an antivirus): whose it is isn't
        // known, and the user's folder can't come back while it is there
        RootCopy::warn(QStringLiteral("deploy: can't read the junction %1").arg(native(p)));
        return Outcome::Pending;
      }
      if (link == Link::Yes && same(to, r.value("to").toString())) {
        // removes the junction only, never what it points to (a symbolic
        // link Wine made may go as a file)
        if (!::RemoveDirectoryW(w(p).c_str()) && !::DeleteFileW(w(p).c_str())) {
          RootCopy::warn(QStringLiteral("deploy: can't remove the junction %1 (error %2)")
                             .arg(native(p))
                             .arg(::GetLastError()));
          return Outcome::Pending;
        }
      }
    }
    return Outcome::Done;
  }

  Outcome undoAside(const QJsonObject& r)
  {
    const QString from = r.value("from").toString(), to = r.value("to").toString();
    if (!info(to).exists) {
      return Outcome::Done;
    }
    if (info(from).exists && m_updatedDests.contains(clean(from).toLower())) {
      const QString root = targetRecordOf(r.value("id").toString()).value("path").toString();
      const QString rel  = root.isEmpty() ? QFileInfo(from).fileName()
                                          : QDir(root).relativeFilePath(from);
      const QString dest = freeName(
          join(m_state + "/collected/" + m_stamp + "/" + r.value("id").toString(), rel), QString());
      mkpath(parentOf(dest));
      DWORD e = 0;
      if (!moveTo(to, dest, true, &e)) {
        return inUse(e) ? Outcome::Pending : keepWhereItIs(to, e);
      }
      ++result.collected;
      RootCopy::info(QStringLiteral("deploy: %1 (from before the game's update) moved to %2")
                         .arg(native(to), native(dest)));
      return Outcome::Done;
    }
    if (info(from).exists) {
      // something took the name meanwhile: both stay, the user is told
      result.conflicts.append(native(to));
      RootCopy::warn(QStringLiteral("deploy: %1 is back as %2: %1 is taken by something "
                                    "else; both are kept")
                         .arg(native(from), native(to)));
      return Outcome::Done;
    }
    DWORD e = 0;
    if (!moveTo(to, from, false, &e)) {
      RootCopy::warn(QStringLiteral("deploy: can't give back %1 (error %2)").arg(native(from)).arg(e));
      return Outcome::Pending;
    }
    ++result.returned;
    return Outcome::Done;
  }

  Outcome undoItem(const QJsonObject& r)
  {
    const QString dest = r.value("dest").toString();
    removeName(partPath(dest));
    const Info d = info(dest);
    if (!d.exists) {
      return Outcome::Done;
    }
    if (d.dir || d.reparse) {
      result.conflicts.append(native(dest));
      return Outcome::Done;
    }
    if (d.unread) {
      return Outcome::Pending;  // whose it is isn't known yet
    }
    const bool sameFile  = d.vol == quint32(r.value("vol").toDouble()) &&
                          d.index == r.value("index").toString().toULongLong();
    const bool sameAttrs = d.size == big(r.value("size")) && sameTime(d.time, big(r.value("time")));
    if (sameFile || sameAttrs) {
      if (sameFile && !sameAttrs) {
        // written through the hard link: the mod's own file changed
        result.modified.append(native(r.value("src").toString()));
        RootCopy::warn(QStringLiteral("deploy: %1 was changed while deployed")
                           .arg(native(r.value("src").toString())));
      }
      if (m_keepCache && inPrepared(dest) && (sameFile || d.links <= 1)) {
        Info k     = d;
        k.srcVol   = quint32(r.value("vol").toDouble());
        k.srcIndex = r.value("index").toString().toULongLong();
        keep(dest, k);
        return Outcome::Done;
      }
      DWORD e = 0;
      if (!removeName(dest, &e)) {
        return Outcome::Pending;
      }
      ++result.removed;
      return Outcome::Done;
    }
    if (m_gameUpdated && !inPrepared(dest)) {
      // the game's update put its own file where a mod's was: it stays, and
      // the original set aside (the game's file before the update) is
      // collected instead of put back over it
      m_updatedDests.insert(clean(dest).toLower());
      ++result.left;
      RootCopy::warn(QStringLiteral("deploy: %1 stays: the game's update replaced the mod's "
                                    "file there").arg(native(dest)));
      return Outcome::Done;
    }
    // a copy the program changed, or another file in its place
    return dispose(targetRecordOf(r.value("id").toString()), r.value("rel").toString(),
                   dest, true);
  }

  // a file that wasn't deployed: as the rules say (always captured when
  // changed is true: a deployed copy that was written to)
  Outcome dispose(const QJsonObject& target, const QString& rel, const QString& path,
                  bool changed)
  {
    const QString id      = target.value("id").toString();
    const QString capture = target.value("capture").toString();
    const bool junction   = target.value("technique").toString() == "junction";
    NewFile action        = changed ? NewFile::Capture : ruleFor(target.value("rules").toArray(), rel);
    if (action == NewFile::Capture && capture.isEmpty()) {
      action = NewFile::Collect;
    }
    if (info(path).reparse) {
      action = NewFile::Collect;
    }
    QString dest;
    if (action == NewFile::Leave) {
      if (!junction) {
        ++result.left;
        return Outcome::Done;
      }
      const QString real = target.value("path").toString();
      dest               = join(real, rel);
      bool ok            = readLink(real, nullptr) == Link::None && !info(dest).exists;
      for (QString d = parentOf(dest); ok && within(d, real); d = parentOf(d)) {
        const Info i = info(d);
        ok           = !i.exists || (i.dir && !i.reparse);
        if (same(d, real)) {
          break;
        }
      }
      if (!ok) {
        action = NewFile::Collect;
      }
    }
    if (action == NewFile::Capture) {
      dest = join(capture, rel);
      if (info(dest).exists && sameBytes(path, dest)) {
        // the same file again (a mod's settings the game wrote back as
        // they were): nothing to keep aside
        DWORD e = 0;
        if (!removeName(dest, &e)) {
          return inUse(e) ? Outcome::Pending : keepWhereItIs(path, e);
        }
      }
      if (info(dest).exists) {
        // what Overwrite had is kept aside, never written over
        const QString old = join(m_state + "/replaced/" + m_stamp + "/" + id, rel);
        DWORD e           = 0;
        mkpath(parentOf(old));
        if (!moveTo(dest, old, true, &e)) {
          return inUse(e) ? Outcome::Pending : keepWhereItIs(path, e);
        }
      }
    }
    if (action == NewFile::Collect) {
      dest = freeName(join(m_state + "/collected/" + m_stamp + "/" + id, rel), QString());
    }
    mkpath(parentOf(dest));
    DWORD e = 0;
    if (!moveTo(path, dest, true, &e)) {
      return inUse(e) ? Outcome::Pending : keepWhereItIs(path, e);
    }
    if (action == NewFile::Capture) {
      ++result.captured;
    } else if (action == NewFile::Collect) {
      ++result.collected;
    } else {
      ++result.left;
    }
    // MO2 Revamped: a game that writes dozens of settings files filled the log with a
    // line for each; the rest go to the debug log, and the line at the end has the count
    const QString line = QStringLiteral("deploy: %1 moved to %2").arg(native(path), native(dest));
    if (action == NewFile::Collect || ++m_movedTold <= MovedLines) {
      RootCopy::info(line);
    } else {
      qDebug().noquote() << line;
    }
    return Outcome::Done;
  }

  Outcome keepWhereItIs(const QString& path, DWORD error)
  {
    result.conflicts.append(native(path));
    RootCopy::warn(QStringLiteral("deploy: %1 can't be moved (error %2); it stays")
                       .arg(native(path))
                       .arg(error));
    return Outcome::Done;
  }

  // what is left in a prepared folder appeared while it was deployed
  Outcome sweepPrepared(const QJsonObject& r)
  {
    const QString root = r.value("path").toString();
    if (!info(root).exists) {
      return Outcome::Done;
    }
    const QString id         = r.value("id").toString();
    const QJsonObject target = targetRecordOf(id);
    // the files placed there (a crash may have come before their item was
    // undone) and those kept from an earlier run are MO2's
    QHash<QString, QJsonObject> items;
    for (const QJsonObject& x : m_j.records()) {
      if (x.value("op").toString() == "item" && x.value("id").toString() == id) {
        items.insert(x.value("dest").toString().toLower(), x);
      }
    }
    const QHash<QString, Info> cache = readCache();
    std::vector<Entry> found;
    walk(root, QString(), found);
    for (const Entry& e : found) {
      const QString key = e.path.toLower();
      if (m_keptPaths.contains(key)) {
        continue;
      }
      const Info d = info(e.path);
      if (d.unread) {
        return Outcome::Pending;  // whose it is isn't known yet
      }
      bool ours = false;
      if (!e.reparse && d.exists && !d.dir) {
        const auto item = items.constFind(key);
        if (item != items.constEnd()) {
          const bool sameFile = d.vol == quint32(item->value("vol").toDouble()) &&
                                d.index == item->value("index").toString().toULongLong();
          const bool sameAttrs =
              d.size == big(item->value("size")) && sameTime(d.time, big(item->value("time")));
          ours = sameFile || (sameAttrs && d.links <= 1);
        }
        ours = ours || cached(cache, key, d);
      }
      if (ours) {
        if (m_keepCache) {
          keep(e.path, d);
          // cov-exclude-begin: a file the journal has no line for, in a change or a start undone
        } else if (!removeName(e.path)) {
          return Outcome::Pending;
        }
        // cov-exclude-end
        continue;
      }
      if (dispose(target, e.rel, e.path, false) == Outcome::Pending) {
        return Outcome::Pending;
      }
    }
    removeEmptyDirs(root, true);
    std::vector<Entry> left;
    walk(root, QString(), left);
    for (const Entry& e : left) {
      if (!m_keptPaths.contains(e.path.toLower())) {
        RootCopy::warn(QStringLiteral("deploy: %1 isn't empty; it stays").arg(native(root)));
        break;
      }
    }
    return Outcome::Done;
  }

  // what is in an in-place target and wasn't there before nor deployed
  Outcome sweepInPlace(const QJsonObject& r)
  {
    const QString root = r.value("path").toString();
    const QString id   = r.value("id").toString();
    QSet<QString> known;
    for (const QJsonValue& v : r.value("files").toArray()) {
      known.insert(v.toString().toLower());
    }
    QStringList made;
    for (const QJsonObject& x : m_j.records()) {
      if (x.value("id").toString() != id) {
        continue;
      }
      const QString op = x.value("op").toString();
      if (op == "item") {
        known.insert(x.value("rel").toString().toLower());
      } else if (op == "aside") {
        known.insert(QDir(root).relativeFilePath(x.value("to").toString()).toLower());
      } else if (op == "mkdir") {
        made.append(x.value("path").toString());
      }
    }
    const QJsonObject target = targetRecordOf(id);
    std::vector<Entry> found;
    if (info(root).dir) {
      walk(root, QString(), found);
    }
    QHash<QString, QJsonObject> planned;
    for (const QJsonValue& v : r.value("planned").toArray()) {
      planned.insert(v.toObject().value("rel").toString().toLower(), v.toObject());
    }
    for (const QJsonValue& v : r.value("newDirs").toArray()) {
      made.append(v.toString());
    }
    const QStringList nested = nestedIn(id, root);
    // in a folder that couldn't be listed before: it may have been there already
    const QJsonArray unread = r.value("unread").toArray();
    const auto unlisted     = [&](const QString& rel) {
      return std::any_of(unread.begin(), unread.end(), [&](const QJsonValue& v) {
        const QString d = v.toString();
        return d.isEmpty() || rel.startsWith(d + '/', Qt::CaseInsensitive);
      });
    };
    for (const Entry& e : found) {
      if (known.contains(e.rel.toLower()) || e.rel.endsWith(PartSuffix) ||
          underNested(e.path, nested)) {
        continue;
      }
      // a file MO2 placed whose record a power cut lost: still the mod's
      // file (the same one, or a copy of the same size and time)
      const auto p = planned.constFind(e.rel.toLower());
      if (p != planned.constEnd() && !e.reparse) {
        const Info d = info(e.path);
        if (d.unread) {
          return Outcome::Pending;  // whose it is isn't known yet
        }
        const bool sameFile = d.vol == quint32(p->value("vol").toDouble()) &&
                              d.index == p->value("index").toString().toULongLong();
        const bool sameAttrs = d.size == big(p->value("size")) && sameTime(d.time, big(p->value("time")));
        if (d.exists && !d.dir && (sameFile || (sameAttrs && d.links <= 1))) {
          if (removeName(e.path)) {
            ++result.removed;
            continue;
          }
          return Outcome::Pending;
        }
      }
      if (unlisted(e.rel)) {
        continue;
      }
      if (m_gameUpdated) {
        // the game's update put it there
        ++result.left;
        RootCopy::info(QStringLiteral("deploy: %1 stays (the game was updated)").arg(native(e.path)));
        continue;
      }
      if (dispose(target, e.rel, e.path, false) == Outcome::Pending) {
        return Outcome::Pending;
      }
    }
    if (r.contains("dirs")) {
      // the folders the game made while it ran, emptied by the give back
      QSet<QString> had;
      for (const QJsonValue& v : r.value("dirs").toArray()) {
        had.insert(v.toString().toLower());
      }
      QStringList now;
      if (info(root).dir) {
        walkDirs(root, QString(), now);
      }
      for (const QString& d : now) {
        if (!had.contains(d.toLower()) && !unlisted(d) &&
            !underNested(join(root, d), nested)) {
          made.append(join(root, d));
        }
      }
    }
    std::sort(made.begin(), made.end(), [](const QString& a, const QString& b) {
      return a.size() > b.size();
    });
    for (const QString& d : made) {
      const Info i = info(d);
      if (i.dir && !i.reparse) {
        ::RemoveDirectoryW(w(d).c_str());
      }
    }
    return Outcome::Done;
  }

  // an in-place target (Link, Copy) may hold other targets, each strictly
  // inside it (a game's profile folder and its saves, a game folder and its
  // bin and Data): the outer target's snapshot and sweep pass over them, their
  // set-aside originals and temp names, and its files can't go into them
  static bool nestable(const Target& outer, const Target& inner)
  {
    const QString o = clean(outer.path), i = clean(inner.path);
    return outer.technique != Technique::Junction && within(i, o) &&
           i.compare(o, Qt::CaseInsensitive) != 0;
  }

  // the other targets strictly inside root: the plan's being deployed and the
  // journal's
  QStringList nestedIn(const QString& id, const QString& root)
  {
    QStringList out;
    auto add = [&](const QString& otherId, const QString& path) {
      if (otherId != id && within(path, root) && path.compare(root, Qt::CaseInsensitive) != 0 &&
          !out.contains(path, Qt::CaseInsensitive)) {
        out.append(path);
      }
    };
    for (const auto& [otherId, path] : m_planTargets) {
      add(otherId, path);
    }
    for (const QJsonObject& x : m_j.records()) {
      if (x.value("op").toString() == "target") {
        add(x.value("id").toString(), clean(x.value("path").toString()));
      }
    }
    return out;
  }

  static bool underNested(const QString& path, const QStringList& nested)
  {
    for (const QString& n : nested) {
      if (within(path, n) || clean(path).startsWith(n + QStringLiteral(".mo2r-"),
                                                    Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;
  }

  QString m_state;
  Journal m_j;
  QString m_stamp;
  struct Kept
  {
    QString path;
    Info d;
  };
  bool m_keepCache = false;
  // restoreAll: the game was updated while deployed (Plan::updateMarkers)
  bool m_gameUpdated = false;
  QSet<QString> m_updatedDests;
  std::vector<Kept> m_kept;
  // files moved at the end of a game that got a line of their own in the log
  static constexpr int MovedLines = 5;
  int m_movedTold                 = 0;
  QSet<QString> m_keptPaths;
  std::vector<std::pair<QString, QString>> m_planTargets;
};

}  // namespace

// ---- the interface

QString journalPath(const QString& stateDir)
{
  return clean(stateDir) + "/" + JournalName;
}

bool hasJournal(const QString& stateDir)
{
  return info(journalPath(stateDir)).exists;
}

QStringList pendingStates(const QString& base)
{
  QStringList states;
  for (const QString& dir : QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (hasJournal(clean(base) + "/" + dir)) {
      states.append(clean(base) + "/" + dir);
    }
  }
  return states;
}

QString lockOwner(const QString& lockFile, QString* stateDir)
{
  QFile f(clean(lockFile));
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  if (stateDir) {
    *stateDir = o.value("stateDir").toString();
  }
  const QString owner = o.value("owner").toString();
  return owner.isEmpty() ? QStringLiteral("?") : owner;
}

bool isJunction(const QString& path, QString* target)
{
  return readLink(path, target) == Link::Yes;
}

bool programsRunning(const QString& stateDir)
{
  Journal j(stateDir);
  return j.exists() && j.load() && recordedRunning(j);
}

static bool appendProcess(Journal& journal, unsigned long pid, qint64 at)
{
  return journal.append({{"op", "process"}, {"pid", double(pid)}, {"created", big(at)}}) >= 0;
}

bool addProcess(const QString& stateDir, unsigned long pid)
{
  Journal j(stateDir);
  if (!j.load()) {
    return false;
  }
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (h == nullptr) {
    // gone already (a short-lived child): a record without its start time
    // would take any later process with that number for it
    return true;
  }
  const qint64 at = processCreated(h);
  ::CloseHandle(h);
  return at == 0 || appendProcess(j, pid, at);
}

bool addProcess(const QString& stateDir, unsigned long pid, qint64 createdAt)
{
  Journal j(stateDir);
  return pid != 0 && createdAt > 0 && j.load() && appendProcess(j, pid, createdAt);
}

Result deploy(const Plan& plan, const QString& stateDir)
{
  Engine e(stateDir);
  std::map<QString, std::vector<Checked>> files;
  if (!e.check(plan, files)) {
    return e.result;
  }
  if (e.journal().exists()) {
    if (!e.journal().load()) {
      e.result.error = tr("Can't read the deployment's journal in %1").arg(native(stateDir));
      return e.result;
    }
    if (e.complete()) {
      e.deployChanges(plan, files);
      return e.result;
    }
    // a deployment cut short: given back first
    if (recordedRunning(e.journal())) {
      e.result.busy  = true;
      e.result.error = tr("A program started with the deployment still runs");
      return e.result;
    }
    if (!e.restoreAll()) {
      return e.result;
    }
    e.result.ok = false;
  }
  e.deployFresh(plan, files);
  return e.result;
}

Result restore(const QString& stateDir, bool ignorePrograms)
{
  Engine e(stateDir);
  if (!e.journal().exists()) {
    e.result.ok = true;
    return e.result;
  }
  if (!e.journal().load()) {
    e.result.error = tr("Can't read the deployment's journal in %1").arg(native(stateDir));
    return e.result;
  }
  if (!ignorePrograms && recordedRunning(e.journal())) {
    e.result.busy  = true;
    e.result.error = tr("A program started with the deployment still runs");
    return e.result;
  }
  e.restoreAll();
  return e.result;
}

void setStepHook(StepHook hook)
{
  g_hook = std::move(hook);
}

void setNoJunctions(bool refused)
{
  g_noJunctions = refused;
}

void setFlushHook(std::function<void()> hook)
{
  g_flushHook = std::move(hook);
}

}  // namespace Deploy
