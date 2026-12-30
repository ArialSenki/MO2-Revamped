// MO2 Revamped: tests for the Wabbajack installer's zEdit merges (MergedPatch)
// and the pieces they use (wabbajackfiles.cpp, wabbajackhash.cpp; not shipped).
// A merge is built as Wabbajack builds it: the sources joined end to end in
// the list's order, then an OctoDiff delta applied. The deltas here are written
// by a small OctoDiff writer of the test's own (Octopus Deploy's
// BinaryDeltaWriter format: "OCTODELTA", version 1, the hash algorithm's name,
// the basis' hash, ">>>", then copy and data commands), the copies found as
// OctoDiff finds them: the basis cut into fixed chunks, the new file searched
// for them.
// Build and run: run.ps1 in this folder, or from a Developer prompt with the
// Qt and uibase paths of run.ps1:
//   cl /nologo /std:c++20 /EHsc /permissive- /utf-8 /MD /DUNICODE /D_UNICODE /DNOMINMAX
//      /I<qt>\include /I<qt>\include\QtCore /I<src> /I<uibase>\src wabbajack_merge_test.cpp
//      <src>\wabbajackfiles.cpp <src>\wabbajackhash.cpp <src>\collectionfiles.cpp
//      /link <qt>\lib\Qt6Core.lib <uibase build>\uibase.lib
//   wabbajack_merge_test <work folder>
#include "../fault_seam.h"
#include "collectionfiles.h"
#include "wabbajackfiles.h"
#include "wabbajacklist.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

#include <windows.h>

#include "collection_fixtures.inc"

using namespace Wabbajack;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line, const QString& detail = {})
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s %s\n", line, what, qUtf8Printable(detail));
  }
}

#define CHECK(x) check((x), #x, __LINE__)
#define CHECK_MSG(x, detail) check((x), #x, __LINE__, (detail))

// ---- an OctoDiff writer ------------------------------------------------------

void putInt64(QByteArray& out, qint64 v)
{
  out.append(reinterpret_cast<const char*>(&v), 8);
}

// a delta from basis to target, as OctoDiff's BinaryDeltaWriter writes it.
// chunk: the signature's chunk size (OctoDiff's default is 2048; small here so
// the small files of the tests have several)
QByteArray octoDelta(const QByteArray& basis, const QByteArray& target, int chunk = 16)
{
  QByteArray out("OCTODELTA");
  out.append(char(1));  // version
  const QByteArray algorithm("SHA1");
  out.append(char(algorithm.size()));  // .NET's 7-bit length, short
  out.append(algorithm);
  const QByteArray basisHash = QCryptographicHash::hash(basis, QCryptographicHash::Sha1);
  const qint32 hashLength    = qint32(basisHash.size());
  out.append(reinterpret_cast<const char*>(&hashLength), 4);
  out.append(basisHash);
  out.append(">>>");

  // the basis' chunks by their content (the first offset of each)
  QHash<QByteArray, qint64> chunks;
  for (qint64 at = 0; at + chunk <= basis.size(); at += chunk) {
    const QByteArray c = basis.mid(at, chunk);
    if (!chunks.contains(c)) {
      chunks.insert(c, at);
    }
  }

  QByteArray pending;  // new data not written yet
  qint64 copyStart = -1, copyLength = 0;
  auto flushData = [&] {
    if (!pending.isEmpty()) {
      out.append(char(0x80));
      putInt64(out, pending.size());
      out.append(pending);
      pending.clear();
    }
  };
  auto flushCopy = [&] {
    if (copyLength > 0) {
      out.append(char(0x60));
      putInt64(out, copyStart);
      putInt64(out, copyLength);
      copyStart  = -1;
      copyLength = 0;
    }
  };
  qint64 i = 0;
  while (i < target.size()) {
    const auto it = i + chunk <= target.size() ? chunks.constFind(target.mid(i, chunk))
                                                : chunks.constEnd();
    if (it != chunks.constEnd()) {
      flushData();
      if (copyLength > 0 && copyStart + copyLength == it.value()) {
        copyLength += chunk;  // the next chunk of the same run
      } else {
        flushCopy();
        copyStart  = it.value();
        copyLength = chunk;
      }
      i += chunk;
    } else {
      flushCopy();
      pending.append(target.at(i));
      ++i;
    }
  }
  flushCopy();
  flushData();
  return out;
}

// ---- the files of a test -------------------------------------------------------

bool write(const QString& path, const QByteArray& data)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

QByteArray read(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QByteArray sourcesJson(const QList<QPair<QString, QByteArray>>& sources)
{
  QJsonArray list;
  for (const auto& [path, content] : sources) {
    QJsonObject o;
    o.insert("RelativePath", path);
    o.insert("Hash", hashToBase64(XxHash64::of(content.constData(), std::size_t(content.size()))));
    list.append(o);
  }
  QJsonObject root;
  root.insert("Sources", list);
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray plugin(const char* name, int records)
{
  // something like a plugin: a header and records, different per plugin
  QByteArray data("TES4");
  data.append(QByteArray(20, '\0'));
  for (int r = 0; r < records; ++r) {
    data.append(QStringLiteral("RECORD %1 of %2 with some data;").arg(r).arg(name).toUtf8());
  }
  return data;
}

struct Fixture
{
  QString install;
  QString patch;
  QString joined;
  QString target;
  QByteArray a, b, c;  // the sources' contents
  QByteArray merged;   // what the merge must be

  // the list's sources in the list's order: a, b, c
  QList<QPair<QString, QByteArray>> sources() const
  {
    return {{QStringLiteral("mods\\Mod A\\A.esp"), a},
            {QStringLiteral("mods\\Mod B\\B.esp"), b},
            {QStringLiteral("mods\\Mod C\\C.esm"), c}};
  }

  MergeRequest request() const
  {
    MergeRequest r;
    r.sources    = sourcesJson(sources());
    r.patchPath  = patch;
    r.joinedPath = joined;
    r.target     = target;
    r.hash       = XxHash64::of(merged.constData(), std::size_t(merged.size()));
    r.size       = merged.size();
    return r;
  }
};

Fixture makeFixture(const QString& work, const char* name)
{
  Fixture f;
  f.install = QDir(work).filePath(QString::fromLatin1(name));
  QDir(f.install).removeRecursively();
  QDir().mkpath(f.install);
  const QString state = installStateFolder(f.install);
  f.patch             = QDir(state).filePath("inline/patch-id");
  f.joined            = QDir(state).filePath("stage/1");
  QDir().mkpath(QDir(state).filePath("stage"));
  f.target = installPath(f.install, QStringLiteral("mods\\zMerge\\zMerge.esp"));

  f.a = plugin("A", 40);
  f.b = plugin("B", 25);
  f.c = plugin("C", 10);
  // the merge: most of A and B, a little of C, new records zEdit wrote
  f.merged = QByteArray("TES4") + QByteArray(20, '\x01') + f.a.mid(24, 600) +
             QByteArray("NEW RECORD written by the merge;") + f.b.mid(24) +
             f.c.mid(100, 64) + QByteArray("THE END");

  for (const auto& [path, content] : f.sources()) {
    write(installPath(f.install, path), content);
  }
  write(f.patch, octoDelta(f.a + f.b + f.c, f.merged));
  return f;
}

MergeSourcePath inInstall(const QString& install)
{
  return [install](const QString& relative, QString*) {
    return installPath(install, relative);
  };
}

// ---- tests ---------------------------------------------------------------------

void testHash()
{
  // xxHash64's own vectors (seed 0), and Wabbajack's Base64 of it
  CHECK(XxHash64::of("", 0) == 0xEF46DB3751D8E999ULL);
  CHECK(XxHash64::of("abc", 3) == 0x44BC2CF5AD770999ULL);
  bool ok = false;
  CHECK(hashFromBase64(hashToBase64(0x0123456789ABCDEFULL), &ok) == 0x0123456789ABCDEFULL);
  CHECK(ok);
}

void testPatchAlone(const QString& work)
{
  // the writer and the applier agree, whole file and with nothing in common
  const QString dir = QDir(work).filePath("patch");
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);
  const QByteArray basis  = plugin("basis", 30);
  const QByteArray target = basis.mid(50, 300) + "inserted" + basis.left(48) + basis.mid(400);
  write(dir + "/basis", basis);
  write(dir + "/delta", octoDelta(basis, target));
  QString why;
  CHECK_MSG(applyPatch(dir + "/basis", dir + "/delta", dir + "/out", target.size(), &why), why);
  CHECK(read(dir + "/out") == target);

  write(dir + "/delta2", octoDelta(QByteArray(), "only new data"));
  CHECK(applyPatch(dir + "/basis", dir + "/delta2", dir + "/out2", 0, &why));
  CHECK(read(dir + "/out2") == "only new data");

  // a damaged delta: refused, nothing written
  QByteArray bad = octoDelta(basis, target);
  bad[bad.size() - 9] = char(0x42);
  write(dir + "/bad", bad.left(bad.size() - 8));
  QFile::remove(dir + "/out3");
  CHECK(!applyPatch(dir + "/basis", dir + "/bad", dir + "/out3", 0, &why));
  CHECK(!QFileInfo::exists(dir + "/out3"));

  // a copy out of the basis
  QByteArray outside("OCTODELTA");
  outside.append(char(1)).append(char(4)).append("SHA1");
  const qint32 zero = 0;
  outside.append(reinterpret_cast<const char*>(&zero), 4).append(">>>").append(char(0x60));
  putInt64(outside, basis.size() - 4);
  putInt64(outside, 100);
  write(dir + "/outside", outside);
  CHECK(!applyPatch(dir + "/basis", dir + "/outside", dir + "/out4", 0, &why));

  // a delta whose start reads and whose rest can't be read (another program holds it,
  // a drive that stops answering) right where a command begins: refused, nothing
  // written; it used to be taken as the end of the delta and the cut file was kept
  QByteArray held("OCTODELTA");
  held.append(char(1)).append(char(4)).append("SHA1");
  held.append(reinterpret_cast<const char*>(&zero), 4).append(">>>");
  const qint64 first = 16384 - held.size() - 9;  // the second command starts at 16384
  held.append(char(0x80));
  putInt64(held, first);
  held.append(QByteArray(first, 'a'));
  held.append(char(0x80));
  putInt64(held, 100);
  held.append(QByteArray(100, 'b'));
  write(dir + "/held", held);
  QFile::remove(dir + "/out5");
  {
    faultseam::FailReads rest(L"Qt6Core.dll", L"\\patch\\held", ERROR_LOCK_VIOLATION, 16384);
    why.clear();
    CHECK(!applyPatch(dir + "/basis", dir + "/held", dir + "/out5", first + 100, &why));
    CHECK(rest.failed() > 0);
  }
  CHECK(why.contains("can't be read"));
  CHECK(!QFileInfo::exists(dir + "/out5"));
  CHECK_MSG(applyPatch(dir + "/basis", dir + "/held", dir + "/out5", first + 100, &why), why);
  CHECK(read(dir + "/out5").size() == first + 100);
}

void testMerge(const QString& work)
{
  Fixture f = makeFixture(work, "merge");
  QString why;
  CHECK_MSG(buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why), why);
  CHECK(read(f.target) == f.merged);
  CHECK(XxHash64::of(f.merged.constData(), std::size_t(f.merged.size())) ==
        *hashFile(f.target));
  // the joined sources are a temporary file
  CHECK(!QFileInfo::exists(f.joined));

  // a second install over the first (going on after a stop): built again, the
  // same; a broken file left at the target doesn't stay
  write(f.target, "a half-written merge from before");
  CHECK_MSG(buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why), why);
  CHECK(read(f.target) == f.merged);

  // forward slashes in the list's paths are the same paths
  MergeRequest slashes = f.request();
  slashes.sources      = QByteArray(slashes.sources).replace("\\\\", "/");
  CHECK_MSG(buildMergedPatch(slashes, inInstall(f.install), nullptr, &why), why);
  CHECK(read(f.target) == f.merged);
}

void testOrder(const QString& work)
{
  // the list's order is the order joined: the same sources in another order
  // don't make the merge
  Fixture f       = makeFixture(work, "order");
  MergeRequest r  = f.request();
  auto reversed   = f.sources();
  std::swap(reversed[0], reversed[2]);
  r.sources = sourcesJson(reversed);
  QString why;
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));
  CHECK(!QFileInfo::exists(f.target));
  CHECK_MSG(!why.isEmpty(), why);
}

void testMissingSource(const QString& work)
{
  Fixture f = makeFixture(work, "missing");
  QFile::remove(installPath(f.install, QStringLiteral("mods\\Mod B\\B.esp")));
  QString why;
  CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why));
  CHECK_MSG(why.contains(QStringLiteral("mods\\Mod B\\B.esp")), why);
  CHECK_MSG(why.contains(QStringLiteral("isn't there")), why);
  CHECK(!QFileInfo::exists(f.target));
  CHECK(!QFileInfo::exists(f.joined));
}

void testWrongHash(const QString& work)
{
  // the list's hash of the merge isn't what the patch makes: nothing stays
  Fixture f      = makeFixture(work, "wronghash");
  MergeRequest r = f.request();
  r.hash ^= 1;
  QString why;
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));
  CHECK_MSG(why.contains(QStringLiteral("hash")), why);
  CHECK(!QFileInfo::exists(f.target));

  // the list's size isn't the merge's
  r      = f.request();
  r.size = f.merged.size() + 1;
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));
  CHECK_MSG(why.contains(QStringLiteral("size")), why);
  CHECK(!QFileInfo::exists(f.target));

  // a source that isn't the list's (another version of the mod): the merge
  // fails and the message names that source
  write(installPath(f.install, QStringLiteral("mods\\Mod A\\A.esp")), plugin("other A", 40));
  CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why));
  CHECK_MSG(why.contains(QStringLiteral("mods\\Mod A\\A.esp")), why);
  CHECK_MSG(!why.contains(QStringLiteral("mods\\Mod B\\B.esp")), why);
  CHECK(!QFileInfo::exists(f.target));
}

void testOutside(const QString& work)
{
  Fixture f = makeFixture(work, "outside");
  // a file next to the install folder, which a source mustn't reach
  write(QDir(work).filePath("secret.esp"), f.a);

  const char* bad[] = {"..\\secret.esp",
                       "mods\\..\\..\\secret.esp",
                       "C:\\Windows\\win.ini",
                       "\\\\server\\share\\a.esp",
                       "/secret.esp",
                       ".mo2r-install\\inline\\patch-id",
                       "mods\\NUL.esp"};
  for (const char* path : bad) {
    MergeRequest r = f.request();
    QJsonObject root = QJsonDocument::fromJson(r.sources).object();
    QJsonArray list  = root.value("Sources").toArray();
    QJsonObject first = list.at(0).toObject();
    first.insert("RelativePath", QString::fromLatin1(path));
    list.replace(0, first);
    root.insert("Sources", list);
    r.sources = QJsonDocument(root).toJson(QJsonDocument::Compact);
    QString why;
    CHECK_MSG(!buildMergedPatch(r, inInstall(f.install), nullptr, &why), QString::fromLatin1(path));
    CHECK_MSG(why.contains(QStringLiteral("leads out of the install folder")), why);
    CHECK(!QFileInfo::exists(f.target));
  }

  // a resolver's own reason is kept (Mod Organizer's own files, say)
  QString why;
  auto refuse = [](const QString& relative, QString* reason) {
    *reason = QStringLiteral("refused %1").arg(relative);
    return QString();
  };
  CHECK(!buildMergedPatch(f.request(), refuse, nullptr, &why));
  CHECK_MSG(why == QStringLiteral("refused mods\\Mod A\\A.esp"), why);

  // the merge's own place: the installer's paths refuse leading out, too
  CHECK(installPath(f.install, QStringLiteral("..\\zMerge.esp")).isEmpty());
  CHECK(installPath(f.install, QStringLiteral("D:\\zMerge.esp")).isEmpty());
  CHECK(installPath(f.install, QStringLiteral(".mo2r-install\\zMerge.esp")).isEmpty());
  CHECK(!installPath(f.install, QStringLiteral("mods\\zMerge\\zMerge.esp")).isEmpty());
}

void testListData(const QString& work)
{
  Fixture f = makeFixture(work, "listdata");
  QString why;
  std::vector<MergeSource> sources;

  CHECK(readMergeSources(f.request().sources, &sources, &why));
  CHECK(sources.size() == 3);
  CHECK(sources.size() == 3 && sources[1].relativePath == QStringLiteral("mods\\Mod B\\B.esp"));
  CHECK(sources.size() == 3 &&
        sources[1].hash == XxHash64::of(f.b.constData(), std::size_t(f.b.size())));

  // no sources, or one without a path: refused
  CHECK(!readMergeSources(QByteArray(R"({"Sources":[]})"), &sources, &why));
  CHECK(!readMergeSources(QByteArray(), &sources, &why));
  CHECK(!readMergeSources(QByteArray(R"({"Sources":[{"Hash":"AAAAAAAAAAA="}]})"), &sources,
                          &why));
  MergeRequest r = f.request();
  r.sources      = QByteArray(R"({"Sources":[]})");
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));
  CHECK(!QFileInfo::exists(f.target));

  // a source without a hash is joined all the same
  r         = f.request();
  r.sources = QByteArray(R"({"Sources":[{"RelativePath":"mods\\Mod A\\A.esp"},)"
                         R"({"RelativePath":"mods\\Mod B\\B.esp","Hash":null},)"
                         R"({"RelativePath":"mods\\Mod C\\C.esm","Hash":"not a hash"}]})");
  CHECK_MSG(buildMergedPatch(r, inInstall(f.install), nullptr, &why), why);
  CHECK(read(f.target) == f.merged);

  // the list's patch isn't there
  r           = f.request();
  r.patchPath = QDir(f.install).filePath("no-such-patch");
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));
  CHECK(!QFileInfo::exists(f.target));

  // an old list's BSDiff isn't an OctoDiff: still a patch format it knows; a
  // file that is neither is refused
  write(f.patch, "NOTAPATCH at all");
  CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why));
  CHECK_MSG(why.contains(QStringLiteral("format")), why);
}

void testCancel(const QString& work)
{
  Fixture f = makeFixture(work, "cancel");
  std::atomic_bool cancel{true};
  QString why;
  CHECK(!buildMergedPatch(f.request(), inInstall(f.install), &cancel, &why));
  CHECK(!QFileInfo::exists(f.target));
  CHECK(!QFileInfo::exists(f.joined));
}

// ---- files another program holds, and the other edges of the helpers -----------------

std::wstring wnative(const QString& path)
{
  return QDir::toNativeSeparators(path).toStdWString();
}

// a handle another program would hold: nobody else can open the file
HANDLE holdNoShare(const QString& path)
{
  return ::CreateFileW(wnative(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

// others may open the file, but its bytes are locked: reading or writing them fails
HANDLE holdLocked(const QString& path)
{
  HANDLE h = ::CreateFileW(wnative(path).c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    ::LockFile(h, 0, 0, 0xFFFFFFFFu, 0x7FFFFFFFu);
  }
  return h;
}

// others may open it and read it, never rename or delete it
HANDLE holdNoDelete(const QString& path)
{
  return ::CreateFileW(wnative(path).c_str(), GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

void release(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    ::CloseHandle(h);
  }
}

void testHashStreaming()
{
  // the hash of a stream is the hash of the whole, however it is cut
  QByteArray data;
  for (int i = 0; i < 300; ++i) {
    data.append(char((i * 31 + 7) & 0xFF));
  }
  const uint64_t whole = XxHash64::of(data.constData(), std::size_t(data.size()));
  for (int piece : {1, 5, 7, 31, 32, 33, 64, 100, 299}) {
    XxHash64 h;
    for (qsizetype at = 0; at < data.size(); at += piece) {
      const QByteArray part = data.mid(at, piece);
      h.update(part.constData(), std::size_t(part.size()));
    }
    CHECK(h.digest() == whole);
  }
  // text that isn't a hash
  bool ok = true;
  CHECK(hashFromBase64(QStringLiteral("AAAA"), &ok) == 0 && !ok);
  CHECK(hashFromBase64(QStringLiteral("AAAA"), nullptr) == 0);
  ok = false;
  CHECK(hashFromBase64(hashToBase64(42), &ok) == 42 && ok);
  CHECK(hashFromBase64(hashToBase64(42), nullptr) == 42);
}

void testLowPriority(const QString&)
{
  const int before = ::GetThreadPriority(::GetCurrentThread());
  {
    LowPriority below(LowPriority::Mode::BelowNormal);
    CHECK(::GetThreadPriority(::GetCurrentThread()) <= before);
  }
  CHECK(::GetThreadPriority(::GetCurrentThread()) == before);
  {
    LowPriority background(LowPriority::Mode::Background);
    // a second one in the same thread: the system refuses, so it leaves nothing to undo
    LowPriority again(LowPriority::Mode::Background);
  }
  CHECK(::GetThreadPriority(::GetCurrentThread()) == before);
}

void testCopyAndHash(const QString& work)
{
  const QString dir = QDir(work).filePath("copyhash");
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);

  // more than one buffer of 4 MB
  QByteArray big(5 * 1024 * 1024 + 123, Qt::Uninitialized);
  for (qsizetype i = 0; i < big.size(); ++i) {
    big[i] = char((i * 13 + i / 4099) & 0xFF);
  }
  const uint64_t hash = XxHash64::of(big.constData(), std::size_t(big.size()));
  const QString src   = dir + "/src.bin";
  write(src, big);

  const auto copied = copyFile(src, dir + "/copy.bin");
  CHECK(copied && *copied == hash);
  CHECK(read(dir + "/copy.bin") == big);
  CHECK(hashFile(src) == std::optional<uint64_t>(hash));
  qint64 lastProgress = 0;
  int calls           = 0;
  CHECK(hashFile(src, nullptr, [&](qint64 done) {
          lastProgress = done;
          ++calls;
        }) == std::optional<uint64_t>(hash));
  CHECK(calls == 2 && lastProgress == big.size());

  // a missing source, an unwritable target
  CHECK(!copyFile(dir + "/none.bin", dir + "/x.bin"));
  CHECK(!copyFile(src, dir + "/no/such/folder/x.bin"));
  CHECK(!hashFile(dir + "/none.bin"));
  // canceled before the first piece
  std::atomic_bool cancel{true};
  CHECK(!copyFile(src, dir + "/c.bin", &cancel));
  CHECK(!hashFile(src, &cancel));
  cancel = false;
  CHECK(copyFile(src, dir + "/c.bin", &cancel).has_value());
  CHECK(hashFile(src, &cancel).has_value());

  // a source whose bytes are locked can't be read
  {
    HANDLE h = holdLocked(src);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!copyFile(src, dir + "/locked-copy.bin"));
    CHECK(!hashFile(src));
    release(h);
  }
  // a target whose bytes are locked can't be written
  {
    write(dir + "/target.bin", "old");
    HANDLE h = holdLocked(dir + "/target.bin");
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!copyFile(src, dir + "/target.bin"));
    release(h);
  }
}

// a patch that starts like an OctoDiff one, then ends or goes wrong
QByteArray octoHead(const QByteArray& algorithmBytes = QByteArray("\x04SHA1", 5), int hashLength = 20,
                    char version = 1)
{
  QByteArray out("OCTODELTA");
  out.append(version);
  out.append(algorithmBytes);
  const qint32 length = hashLength;
  out.append(reinterpret_cast<const char*>(&length), 4);
  out.append(QByteArray(qMax(0, hashLength), 'h'));
  return out;
}

void testExactPatchSize(const QString& work)
{
  const QString dir = QDir(work).filePath("exact-patch-size");
  QDir().mkpath(dir);
  const QString basis = dir + "/basis.bin";
  const QString patch = dir + "/patch.bin";
  const QString out   = dir + "/out.bin";
  QString error;
  auto exact = [&](qint64 size) {
    error.clear();
    return applyPatch(basis, patch, out, size, &error, PatchSize::Exact);
  };
  write(basis, "basis");
  write(patch, octoHead() + ">>>");
  write(out, "previous");
  CHECK(!exact(1) && read(out) == "previous");
  CHECK(exact(0) && QFileInfo(out).isFile() && read(out).isEmpty());

  QByteArray one = octoHead() + ">>>";
  one.append(char(0x80));
  const qint64 length = 1;
  one.append(reinterpret_cast<const char*>(&length), 8);
  one.append('x');
  write(patch, one);
  write(out, "previous");
  CHECK(!exact(0) && read(out) == "previous");
  CHECK(!exact(2) && read(out) == "previous");
  CHECK(!exact(-1) && read(out) == "previous");
  CHECK(exact(1) && read(out) == "x");
  // The legacy caller uses 0 to mean that no size was supplied.
  CHECK(applyPatch(basis, patch, out, 0, &error) && read(out) == "x");

  QByteArray old(1024, Qt::Uninitialized);
  for (int i = 0; i < old.size(); ++i) {
    old[i] = static_cast<char>((i * 7 + 3) & 0xFF);
  }
  write(basis, old);
  write(patch, QByteArray::fromHex(kPatch_ok));
  CHECK(applyPatch(basis, patch, out, 0, &error));
  const auto expected = read(out);
  CHECK(!expected.isEmpty() && Collections::crc32(expected) == kPatch_ok_crc);
  write(out, "previous");
  CHECK(!exact(0) && read(out) == "previous");
  CHECK(!exact(expected.size() + 1) && read(out) == "previous");
  CHECK(exact(expected.size()) && read(out) == expected);
}

void testPatchErrors(const QString& work)
{
  const QString dir = QDir(work).filePath("patcherrors");
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);
  const QString basis = dir + "/basis.bin";
  const QString patch = dir + "/patch.bin";
  const QString out   = dir + "/out.bin";
  write(basis, QByteArray(200, 'b'));
  QString error;
  auto apply = [&](const QByteArray& delta, qint64 expected = 0) {
    write(patch, delta);
    error.clear();
    QFile::remove(out);
    return applyPatch(basis, patch, out, expected, &error);
  };

  // no patch at all
  CHECK(!applyPatch(basis, dir + "/none", out, 0, &error));

  // a header that isn't right
  CHECK(!apply(QByteArray("OCTODELTA")));                                  // ends after the magic
  CHECK(!apply(QByteArray("OCTODELTA\x01")));                              // no algorithm
  CHECK(!apply(octoHead(QByteArray("\xAC\x02", 2))));                      // an algorithm of 300 bytes
  CHECK(!apply(octoHead(QByteArray("\xFF\xFF\xFF\xFF\xFF", 5))));          // a length that never ends
  CHECK(!apply(octoHead(QByteArray("\x04SHA1", 5), 20, 2)));               // another version
  CHECK(!apply(octoHead(QByteArray("\x04SHA1", 5), 2000)));                // a hash length that is absurd
  CHECK(!apply(octoHead() + "xx"));                                        // no ">>>"
  CHECK(error.contains("damaged"));

  // an output that can't be written
  {
    const QByteArray ok = octoHead() + ">>>";
    write(patch, ok);
    CHECK(!applyPatch(basis, patch, dir + "/no/such/folder/out.bin", 0, &error));
    // an empty patch is a valid one: an empty file
    CHECK(apply(ok) && read(out).isEmpty());
  }
  // the basis can't be read
  CHECK(!applyPatch(dir + "/nobasis", patch, out, 0, &error) && !error.isEmpty());

  // a copy from a basis whose bytes are locked
  {
    QByteArray copy = octoHead() + ">>>";
    copy.append(char(0x60));
    const qint64 start = 0, length = 50;
    copy.append(reinterpret_cast<const char*>(&start), 8);
    copy.append(reinterpret_cast<const char*>(&length), 8);
    write(patch, copy);
    HANDLE h = holdLocked(basis);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!applyPatch(basis, patch, out, 0, &error) && error.contains("written"));
    release(h);
    CHECK(applyPatch(basis, patch, out, 0, &error) && read(out) == QByteArray(50, 'b'));
  }
  // data past what the list's file may hold; a command that doesn't exist
  {
    QByteArray data = octoHead() + ">>>";
    data.append(char(0x80));
    const qint64 length = 1000;
    data.append(reinterpret_cast<const char*>(&length), 8);
    data.append(QByteArray(1000, 'd'));
    CHECK(!apply(data, 10) && error.contains("damaged"));
    CHECK(apply(data, 2000) && read(out).size() == 1000);
    QByteArray cut = octoHead() + ">>>";
    cut.append(char(0x80));
    cut.append(reinterpret_cast<const char*>(&length), 8);
    cut.append(QByteArray(10, 'd'));  // says 1000, has 10
    CHECK(!apply(cut) && error.contains("damaged"));
    CHECK(!apply(octoHead() + ">>>" + QByteArray("\x01", 1)) && error.contains("damaged"));
  }
  // the result can't be put in its place: another program has the old one open
  {
    const QByteArray ok = octoHead() + ">>>";
    write(patch, ok);
    write(out, "in use");
    HANDLE h = holdNoDelete(out);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!applyPatch(basis, patch, out, 0, &error) && error.contains("written"));
    release(h);
  }

  // the old lists' BSDIFF40 patches
  const QByteArray old = [] {
    QByteArray b(1024, Qt::Uninitialized);
    for (int i = 0; i < 1024; ++i) {
      b[i] = static_cast<char>((i * 7 + 3) & 0xFF);
    }
    return b;
  }();
  write(basis, old);
  const QByteArray bsdiff = QByteArray::fromHex(kPatch_ok);
  CHECK(apply(bsdiff) && Collections::crc32(read(out)) == kPatch_ok_crc);
  CHECK(!applyPatch(dir + "/nobasis", patch, out, 0, &error) && error.contains("can't be read"));
  CHECK(!applyPatch(basis, patch, dir + "/no/such/folder/out.bin", 0, &error) &&
        error.contains("written"));
  CHECK(!apply(QByteArray("BSDIFF40") + QByteArray(100, 'x')));  // a patch that isn't one
  // the size limits: files over 1 GB (sparse as far as the disk goes)
  {
    write(patch, "BSDIFF40");
    QFile f(patch);
    CHECK(f.open(QIODevice::ReadWrite) && f.resize((qint64(1) << 30) + 1));
    f.close();
    CHECK(!applyPatch(basis, patch, out, 0, &error) && error.contains("damaged"));
    QFile::remove(patch);
    write(patch, bsdiff);
    QFile big(dir + "/bigbasis.bin");
    CHECK(big.open(QIODevice::WriteOnly) && big.resize((qint64(1) << 30) + 1));
    big.close();
    CHECK(!applyPatch(dir + "/bigbasis.bin", patch, out, 0, &error) && error.contains("can't be read"));
    QFile::remove(dir + "/bigbasis.bin");
  }
}

void testMergeFailures(const QString& work)
{
  QString error;
  // a source another program has open
  {
    Fixture f = makeFixture(work, "held");
    HANDLE h  = holdNoShare(installPath(f.install, "mods\\Mod B\\B.esp"));
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &error));
    CHECK(error.contains("can't be read") && !QFileInfo::exists(f.joined));
    release(h);
  }
  // a source whose bytes are locked
  {
    Fixture f = makeFixture(work, "locked");
    HANDLE h  = holdLocked(installPath(f.install, "mods\\Mod C\\C.esm"));
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &error));
    CHECK(error.contains("can't be read") && !QFileInfo::exists(f.joined));
    release(h);
  }
  // the temporary file can't be created, or is locked
  {
    Fixture f      = makeFixture(work, "nojoin");
    auto req       = f.request();
    req.joinedPath = f.install + "/no/such/folder/joined";
    CHECK(!buildMergedPatch(req, inInstall(f.install), nullptr, &error));
    CHECK(error.contains("temporary"));
  }
  {
    Fixture f = makeFixture(work, "lockjoin");
    write(f.joined, "stale");
    HANDLE h = holdLocked(f.joined);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &error));
    CHECK(error.contains("temporary"));
    release(h);
  }
  // the disk fills up while a source goes into the temporary file: said, and the
  // half-written file goes
  {
    Fixture f = makeFixture(work, "joinfull");
    f.a       = plugin("A", 2000);  // more than Qt holds back before it writes
    write(installPath(f.install, "mods\\Mod A\\A.esp"), f.a);
    error.clear();
    faultseam::FailWrites full(L"Qt6Core.dll", L"stage\\1");
    CHECK(!buildMergedPatch(f.request(), inInstall(f.install), nullptr, &error));
    CHECK(full.failed() > 0);
    CHECK(error.contains("temporary") && !QFileInfo::exists(f.joined));
    CHECK(!QFileInfo::exists(f.target));
  }
}

void testSourcesTooBig(const QString& work)
{
  // a list naming one installed file thousands of times: more than any merge
  // joins, refused before the joined file is written at all
  Fixture f = makeFixture(work, "toobig");
  const QString big = installPath(f.install, QStringLiteral("mods\\Big\\Big.bsa"));
  write(big, QByteArray(1024 * 1024, 'x'));
  const int copies = int(MaxMergeSourcesSize / (1024 * 1024)) + 1000;
  QJsonArray list;
  for (int i = 0; i < copies; ++i) {
    QJsonObject o;
    o.insert("RelativePath", QStringLiteral("mods\\Big\\Big.bsa"));
    list.append(o);
  }
  QJsonObject root;
  root.insert("Sources", list);
  MergeRequest r = f.request();
  r.sources      = QJsonDocument(root).toJson(QJsonDocument::Compact);

  // the joined file appearing at all is the failure; the watcher then stops the
  // build, so the old code doesn't write gigabytes before the test can tell
  std::atomic_bool cancel{false};
  std::atomic_bool done{false};
  std::atomic_bool joinedSeen{false};
  std::thread watcher([&] {
    while (!done) {
      if (QFileInfo::exists(f.joined)) {
        joinedSeen = true;
        cancel     = true;
        return;
      }
    }
  });
  QString why;
  const bool ok = buildMergedPatch(r, inInstall(f.install), &cancel, &why);
  done          = true;
  watcher.join();
  CHECK(!ok);
  CHECK(!joinedSeen.load());
  CHECK_MSG(why.contains(QStringLiteral("damaged")), why);
  CHECK(!QFileInfo::exists(f.joined));
  CHECK(!QFileInfo::exists(f.target));

  // the same file a few times, well under the limit: joined as usual
  QJsonArray few;
  for (int i = 0; i < 3; ++i) {
    QJsonObject o;
    o.insert("RelativePath", QStringLiteral("mods\\Big\\Big.bsa"));
    few.append(o);
  }
  root.insert("Sources", few);
  r.sources = QJsonDocument(root).toJson(QJsonDocument::Compact);
  why.clear();
  CHECK(!buildMergedPatch(r, inInstall(f.install), nullptr, &why));  // not the list's patch
  CHECK_MSG(!why.isEmpty(), why);
  CHECK(!QFileInfo::exists(f.joined));
}

void testInstallPath(const QString& work)
{
  const QString install = QDir(work).filePath("paths");
  CHECK(installPath(install, "mods\\..\\x").isEmpty());
  CHECK(installPath(install, "mods\\ok\\a.esp") == QDir::cleanPath(install + "/mods/ok/a.esp"));
  CHECK(installPath(install, "SKYUI~1\\a.esp").isEmpty());          // an 8.3 name
  CHECK(installPath(install, "mods\\MO2R-I~1\\a.esp").isEmpty());
  CHECK(installPath(install, "mods\\con\\a.esp").isEmpty());      // a device
  CHECK(installPath(install, "mods\\nul.txt").isEmpty());
  CHECK(installPath(install, "./.mo2r-install/x").isEmpty());         // the install's own folder
  CHECK(installPath(install, ".MO2R-INSTALL/x").isEmpty());
  CHECK(installPath(install, "C:\\x").isEmpty());
  CHECK(installPath(install, "\\\\server\\share\\x").isEmpty());
  CHECK(installPath(install, "").isEmpty());
}

void testCancelLate(const QString& work)
{
  // the cancel comes when the merged file appears: the caller then drops it, whichever of the
  // last steps it is in
  for (int attempt = 0; attempt < 40; ++attempt) {
    Fixture f = makeFixture(work, "cancel-late");
    std::atomic_bool cancel{false};
    std::atomic_bool done{false};
    const int delay = attempt * 7;
    std::thread watcher([&] {
      while (!done && !QFileInfo::exists(f.target)) {
      }
      for (volatile int spin = 0; spin < delay * 40; spin = spin + 1) {
      }
      cancel = true;
    });
    QString why;
    const bool ok = buildMergedPatch(f.request(), inInstall(f.install), &cancel, &why);
    done          = true;
    watcher.join();
    if (cancel.load()) {
      // the cancel came before the end of the build: nothing may be left; or it came after it
      CHECK(!ok == !QFileInfo::exists(f.target));
    }
  }
}

void testHashFailsLate(const QString& work)
{
  // the merged file is locked the moment it appears: it can't be read to be hashed
  for (int attempt = 0; attempt < 40; ++attempt) {
    Fixture f = makeFixture(work, "hash-fails");
    std::atomic_bool done{false};
    std::atomic<HANDLE> held{INVALID_HANDLE_VALUE};
    std::thread watcher([&] {
      while (!done && held == INVALID_HANDLE_VALUE) {
        if (QFileInfo::exists(f.target)) {
          HANDLE h = ::CreateFileW(wnative(f.target).c_str(), GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
          if (h != INVALID_HANDLE_VALUE) {
            ::LockFile(h, 0, 0, 0xFFFFFFFFu, 0x7FFFFFFFu);
            held = h;
          }
        }
      }
    });
    QString why;
    const bool ok = buildMergedPatch(f.request(), inInstall(f.install), nullptr, &why);
    done          = true;
    watcher.join();
    release(held);
    CHECK(ok || !why.isEmpty());
  }
}

}  // namespace

int main(int argc, char** argv)
{
  const QString work = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                : QDir::temp().filePath(QStringLiteral("mo2r-wabbajack-merge"));
  QDir(work).removeRecursively();
  QDir().mkpath(work);

  testHash();
  testPatchAlone(work);
  testMerge(work);
  testOrder(work);
  testMissingSource(work);
  testWrongHash(work);
  testOutside(work);
  testListData(work);
  testCancel(work);

  testHashStreaming();
  testLowPriority(work);
  testCopyAndHash(work);
  testExactPatchSize(work);
  testPatchErrors(work);
  testMergeFailures(work);
  testSourcesTooBig(work);
  testInstallPath(work);
  testCancelLate(work);
  testHashFailsLate(work);
  std::printf("wabbajack_merge_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
