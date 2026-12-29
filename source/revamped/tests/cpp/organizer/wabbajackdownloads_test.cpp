// MO2 Revamped: tests for the Wabbajack download queue (wabbajackdownloads.cpp, not shipped): the
// hash cache, the free functions (Wabbajack's hosts, local addresses, gzip, error texts), how the
// queue reads a downloads folder, hashes it, downloads from a server on this computer (ranges for
// resume, redirects, errors, odd replies, Wabbajack's parts and definitions), asks Nexus' API
// through a fake host (wabbajackdownloadhost.h) and takes in the files a user downloaded by hand.
// The waits of the queue are shortened by the host. Build and run:
// coverage.ps1 -Only organizer -OnlyTests wabbajackdownloads_test
#include "wabbajackdownloads.h"

#include "../fault_seam.h"
#include "downloadtest_net.h"
#include "testkit.h"
#include "testlog.h"
#include "wabbajackdownloadhost.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QSignalSpy>

#include <zlib.h>

#include <Windows.h>
#include <winioctl.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

namespace Wabbajack
{
// not in the header: the text of an error from its parts
QString networkErrorText(int httpStatus, QNetworkReply::NetworkError error, const QString& raw);
}  // namespace Wabbajack

using namespace Wabbajack;
using namespace dltest;
using kit::write;
using S = DownloadQueue::Status;

namespace
{
std::atomic<const char*> g_current{""};
std::vector<std::string> g_allLog;

// ---- helpers

// what a scenario was told, printed with MO2R_WD_LOG=1 to read a failure by
void note(const char* tag, const QStringList& messages)
{
  if (std::getenv("MO2R_WD_LOG") != nullptr) {
    std::printf("%s: %s\n", tag, qPrintable(messages.join(" | ")));
  }
}

QByteArray blob(int size, int seed)
{
  QByteArray data(size, 0);
  for (int i = 0; i < size; ++i) {
    data[i] = static_cast<char>((i * 31 + seed) & 0xff);
  }
  return data;
}

uint64_t hashOf(const QByteArray& d)
{
  return XxHash64::of(d.constData(), std::size_t(d.size()));
}

QByteArray gzipOf(const QByteArray& data)
{
  z_stream z{};
  deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
  QByteArray out(int(deflateBound(&z, uLong(data.size()))) + 64, 0);
  z.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
  z.avail_in  = uInt(data.size());
  z.next_out  = reinterpret_cast<Bytef*>(out.data());
  z.avail_out = uInt(out.size());
  deflate(&z, Z_FINISH);
  out.resize(int(z.total_out));
  deflateEnd(&z);
  return out;
}

QString native(const QString& path)
{
  return QDir::toNativeSeparators(path);
}

// a handle that others can't share, to make a file unreadable
HANDLE lockAll(const QString& path)
{
  return ::CreateFileW(reinterpret_cast<LPCWSTR>(native(path).utf16()),
                       GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// a handle that lets others read and write the file but not delete or rename it
HANDLE lockForDelete(const QString& path)
{
  return ::CreateFileW(reinterpret_cast<LPCWSTR>(native(path).utf16()), GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

void unlock(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    ::CloseHandle(h);
  }
}

// the whole of a file as a region locked by another handle: writes to it fail
HANDLE lockRegion(const QString& path)
{
  HANDLE h = ::CreateFileW(reinterpret_cast<LPCWSTR>(native(path).utf16()),
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    OVERLAPPED overlapped = {};
    ::LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &overlapped);
  }
  return h;
}

// a file of that size that takes no room on the disk and reads as zeros
bool makeSparse(const QString& path, qint64 size)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  HANDLE h = ::CreateFileW(reinterpret_cast<LPCWSTR>(native(path).utf16()), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }
  DWORD returned = 0;
  ::DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
  LARGE_INTEGER where;
  where.QuadPart = size;
  const bool ok  = ::SetFilePointerEx(h, where, nullptr, FILE_BEGIN) && ::SetEndOfFile(h);
  ::CloseHandle(h);
  return ok;
}

void setTime(const QString& path, const QDateTime& when)
{
  QFile f(path);
  if (f.open(QIODevice::ReadWrite)) {
    f.setFileTime(when, QFileDevice::FileModificationTime);
  }
}

// ---- the host

class WjHost : public IWabbajackDownloadHost
{
public:
  FakeServer* server = nullptr;
  QNetworkAccessManager nam;
  std::deque<QNetworkReply*> scripted;  // replies the test drives, given out before the network
  std::vector<QNetworkRequest> sent;
  Account acct = Account::Premium;
  struct Api
  {
    QString path;
    QVariant user;
    QString module;
    int id;
  };
  std::vector<Api> api;
  int nextId  = 700;
  bool limit  = false;  // the request limit: requestApiPath answers -1
  QObject* context = nullptr;
  ApiResult result;
  ApiFailed failed;
  std::vector<QUrl> opened;
  qint64 free  = -1000;  // -1000: the real drive
  double scale = 0.04;
  std::function<void()> onApi;   // run when a request of the API is made
  std::function<void()> onFree;  // run when the free space is asked

  QNetworkReply* get(const QNetworkRequest& request) override
  {
    sent.push_back(request);
    if (!scripted.empty()) {
      QNetworkReply* reply = scripted.front();
      scripted.pop_front();
      return reply;
    }
    QNetworkRequest out = request;
    QUrl url            = request.url();
    if (url.host() != "127.0.0.1") {
      url.setScheme("http");
      url.setHost("127.0.0.1");
      url.setPort(server->serverPort());
      out.setUrl(url);
    }
    return nam.get(out);
  }

  void connectApi(QObject* ctx, ApiResult onResult, ApiFailed onFailed) override
  {
    context = ctx;
    result  = std::move(onResult);
    failed  = std::move(onFailed);
  }
  Account account() const override { return acct; }
  int requestApiPath(const QString& path, const QVariant& user, const QString& module) override
  {
    if (limit) {
      return -1;
    }
    api.push_back({path, user, module, nextId});
    if (onApi) {
      onApi();
    }
    return nextId++;
  }
  void openUrl(const QUrl& url) override { opened.push_back(url); }
  qint64 freeSpace(const QString& folder) const override
  {
    if (onFree) {
      onFree();
    }
    return free == -1000 ? IWabbajackDownloadHost::freeSpace(folder) : free;
  }
  double timeScale() const override { return scale; }

  // the latest request of the API, or an empty one (id -1)
  Api lastApi() const { return api.empty() ? Api{{}, {}, {}, -1} : api.back(); }
};

// ---- lists

Archive httpArchive(const QString& name, const QByteArray& data, const QString& url = {})
{
  Archive a;
  a.hash   = hashOf(data);
  a.name   = name;
  a.size   = data.size();
  a.source = Source::Http;
  a.url    = url.isEmpty() ? "https://mirror.wabbajack.org/" + name : url;
  return a;
}

Archive nexusArchive(const QString& name, const QByteArray& data, qint64 mod, qint64 file,
                     const QString& game = "SkyrimSpecialEdition")
{
  Archive a;
  a.hash      = hashOf(data);
  a.name      = name;
  a.size      = data.size();
  a.source    = Source::Nexus;
  a.nexusGame = game;
  a.modId     = mod;
  a.fileId    = file;
  return a;
}

Archive cdnArchive(const QString& name, const QByteArray& data, const QString& url)
{
  Archive a;
  a.hash   = hashOf(data);
  a.name   = name;
  a.size   = data.size();
  a.source = Source::WabbajackCdn;
  a.url    = url;
  return a;
}

Archive manualArchive(const QString& name, const QByteArray& data, Source source = Source::Mega,
                      const QString& url = "https://mega.test/file")
{
  Archive a;
  a.hash   = hashOf(data);
  a.name   = name;
  a.size   = data.size();
  a.source = source;
  a.url    = url;
  return a;
}

Archive gameArchive(const QString& file, const QByteArray& data)
{
  Archive a;
  a.hash     = hashOf(data);
  a.name     = file;
  a.size     = data.size();
  a.source   = Source::GameFile;
  a.gameFile = file;
  return a;
}

// a queue over a downloads folder of its own, a server and a host
struct Fix
{
  QString root, dl, game;
  FakeServer server;
  WjHost host;
  std::shared_ptr<ModList> list = std::make_shared<ModList>();
  std::unique_ptr<DownloadQueue> q;
  QStringList messages;
  int finished = 0;
  std::map<int, QString> seen;  // what statusText() said when a status was set, by status

  explicit Fix(const char* name)
  {
    root        = kit::scratch(name);
    dl          = root + "/dl";
    game        = root + "/game";
    host.server = &server;
    QDir().mkpath(game);
  }

  int add(const Archive& a)
  {
    list->archives.push_back(a);
    return int(list->archives.size()) - 1;
  }

  void make(const QString& gameDirectory = QString())
  {
    q = std::make_unique<DownloadQueue>(list, gameDirectory.isEmpty() ? game : gameDirectory,
                                        &host, nullptr);
    QObject::connect(q.get(), &DownloadQueue::message, [this](const QString& text) {
      messages << text;
    });
    QObject::connect(q.get(), &DownloadQueue::runFinished, [this] {
      ++finished;
    });
    QObject::connect(q.get(), &DownloadQueue::entryChanged, [this](int i) {
      seen[int(status(i))] = q->statusText(i);
    });
  }

  QString path(const QString& name) const { return dl + "/" + name; }
  S status(int i) const { return q->entry(i).status; }
  bool waitStatus(int i, S s, int ms = 20000)
  {
    return waitFor([&] {
      return status(i) == s;
    }, ms);
  }
  bool waitFinished(int n = 1, int ms = 30000)
  {
    return waitFor([&] {
      return finished >= n;
    }, ms);
  }
  // a check ended: its last message says so (a future that has run all its work isn't "checking"
  // any more, but the results come to the queue as events after that)
  bool waitHashed(int ms = 20000)
  {
    messages.clear();
    return waitFor([&] {
      return !q->isChecking() && !messages.isEmpty() &&
             (messages.last().contains("verified") || messages.last().contains("stopped"));
    }, ms);
  }
  bool said(const QString& part) const
  {
    for (const QString& m : messages) {
      if (m.contains(part)) {
        return true;
      }
    }
    return false;
  }
  QByteArray file(const QString& name) const { return kit::read(path(name)); }
  bool has(const QString& name) const { return QFileInfo::exists(path(name)); }
};

// ---- the free functions

void testFunctions()
{
  CHECK(cdnUrl("https://wabbajack.b-cdn.net/abc/def").toString() ==
        "https://authored-files.wabbajack.org/abc/def");
  CHECK(cdnUrl("https://Wabbajack-Mirror.b-cdn.net/x").host() == "mirror.wabbajack.org");
  CHECK(cdnUrl("https://example.org/x").toString() == "https://example.org/x");

  CHECK(isWabbajackCdnHost(QUrl("https://authored-files.wabbajack.org/a")));
  CHECK(isWabbajackCdnHost(QUrl("https://MIRROR.wabbajack.org/a")));
  CHECK(!isWabbajackCdnHost(QUrl("http://mirror.wabbajack.org/a")));
  CHECK(!isWabbajackCdnHost(QUrl("https://wabbajack.org/a")));

  const char* local[] = {"http://localhost/x",     "http://localhost./x",    "http://a.localhost/x",
                         "http://printer.local/x", "http:///x",              "http://127.0.0.1/x",
                         "http://127.9.9.9/x",     "http://10.1.2.3/x",      "http://172.16.0.1/x",
                         "http://172.31.255.255/x", "http://192.168.1.1/x",  "http://169.254.1.1/x",
                         "http://100.64.0.1/x",    "http://100.127.1.1/x",   "http://198.18.0.1/x",
                         "http://198.19.9.9/x",    "http://224.0.0.1/x",     "http://255.255.255.255/x",
                         "http://0.0.0.0/x",       "http://[::1]/x",         "http://[::]/x",
                         "http://[fe80::1]/x",     "http://[fc00::1]/x",     "http://[fd12::1]/x",
                         "http://[::ffff:10.0.0.1]/x", "http://127.1/x",     "http://2130706433/x",
                         "http://0x7f000001/x",    "http://0177.0.0.1/x",    "http://0x7f.1/x",
                         "http://1.2.3.4.5/x",     "http://9.9.9.9.9.9/x"};
  for (const char* u : local) {
    CHECK(isLocalNetworkAddress(QUrl(u)));
  }
  const char* publicOnes[] = {"https://example.org/x",   "http://8.8.8.8/x",      "http://172.32.0.1/x",
                              "http://172.15.0.1/x",     "http://100.128.0.1/x",  "http://100.63.0.1/x",
                              "http://198.20.0.1/x",     "http://198.17.0.1/x",   "http://[2001:db8::1]/x",
                              "http://[fec0::1]/x",      "http://cafe.be/x",      "http://1.2.3.4.example/x",
                              "http://223.255.255.255/x", "http://[2606:4700::1111]/x"};
  for (const char* u : publicOnes) {
    CHECK(!isLocalNetworkAddress(QUrl(u)));
  }

  // gzip
  const QByteArray text = blob(5000, 3);
  CHECK(gunzip(gzipOf(text)) == text);
  CHECK(gunzip(gzipOf(QByteArray())).value() == QByteArray());
  CHECK(!gunzip("this is not gzip at all"));
  CHECK(!gunzip(QByteArray()));
  const QByteArray gz = gzipOf(text);
  CHECK(!gunzip(gz.left(gz.size() / 2)));
  QByteArray flipped = gz;
  flipped[flipped.size() - 8] = char(flipped[flipped.size() - 8] ^ 0x55);  // the checksum
  CHECK(!gunzip(flipped));
  CHECK(!gunzip(gzipOf(QByteArray(65 * 1024 * 1024, '\0'))));  // more than a definition can be
  CHECK(gunzip(gzipOf(QByteArray(1024 * 1024, 'x'))).value().size() == 1024 * 1024);

  // the texts of failures
  using E = QNetworkReply::NetworkError;
  const auto text2 = [](int status, E error, const char* raw = "raw") {
    return networkErrorText(status, error, raw);
  };
  CHECK(text2(401, E::NoError).contains("refused") && text2(401, E::NoError).contains("401"));
  CHECK(text2(403, E::NoError).contains("refused"));
  CHECK(text2(404, E::NoError).contains("isn't on the server"));
  CHECK(text2(410, E::NoError).contains("410"));
  CHECK(text2(429, E::NoError).contains("too many requests"));
  CHECK(text2(500, E::NoError).contains("had a problem"));
  CHECK(text2(599, E::NoError).contains("599"));
  CHECK(text2(0, E::OperationCanceledError).contains("stopped answering"));
  CHECK(text2(0, E::TimeoutError).contains("stopped answering"));
  for (E e : {E::ConnectionRefusedError, E::RemoteHostClosedError, E::HostNotFoundError,
              E::TemporaryNetworkFailureError, E::NetworkSessionFailedError,
              E::UnknownNetworkError}) {
    CHECK(text2(0, e).contains("connection failed"));
  }
  CHECK(text2(0, E::SslHandshakeFailedError).contains("certificate"));
  CHECK(text2(418, E::ProtocolFailure).contains("418"));
  CHECK(text2(0, E::ProtocolFailure, "odd words") == "Network error: odd words");
  CHECK(text2(200, E::NoError, "fine") == "Network error: fine");

  ManualReply reply("https://files.test/x");
  reply.head(503);
  reply.finish(E::InternalServerError);
  CHECK(networkErrorText(&reply).contains("had a problem"));
}

// ---- the hash cache

void testHashCache()
{
  const QString dir = kit::scratch("wjd-cache");
  const QByteArray one = blob(1000, 1), two = blob(2000, 2);
  write(dir + "/a.bin", one);
  write(dir + "/b.bin", two);

  {
    HashCache none;  // no folder: nothing is kept
    CHECK(!none.find(dir + "/a.bin"));
    none.store(dir + "/a.bin", hashOf(one));
    CHECK(!none.find(dir + "/a.bin"));
    none.save();
    CHECK(!QFileInfo::exists(dir + "/.mo2r"));
  }
  {
    HashCache cache(dir);
    CHECK(!cache.find(dir + "/a.bin"));
    cache.save();  // nothing changed: nothing written
    CHECK(!QFileInfo::exists(dir + "/.mo2r/hashes.json"));
    cache.store(dir + "/nothing-here.bin", 5);  // not a file
    cache.store(dir + "/a.bin", hashOf(one));
    cache.store(dir + "/b.bin", hashOf(two));
    CHECK(cache.find(dir + "/a.bin") == hashOf(one));
    CHECK(cache.find(dir + "/A.BIN") == hashOf(one));  // the path in any case
    CHECK(cache.find(dir + "//a.bin") == hashOf(one));
    cache.save();
    CHECK(QFileInfo::exists(dir + "/.mo2r/hashes.json"));
  }
  {
    HashCache cache(dir);  // read back
    CHECK(cache.find(dir + "/a.bin") == hashOf(one));
    CHECK(cache.find(dir + "/b.bin") == hashOf(two));
    write(dir + "/a.bin", blob(1001, 1));  // another size
    CHECK(!cache.find(dir + "/a.bin"));
    QFile::remove(dir + "/b.bin");
    CHECK(!cache.find(dir + "/b.bin"));  // gone
    QDir().mkpath(dir + "/b.bin");       // a folder now
    CHECK(!cache.find(dir + "/b.bin"));
    cache.store(dir + "/a.bin", 77);
    cache.save();
  }
  {
    HashCache cache(dir);  // the file that is gone is left out when reading
    CHECK(cache.find(dir + "/a.bin") == 77);
    CHECK(!cache.find(dir + "/b.bin"));
  }
  // the same size but another time
  {
    HashCache cache(dir);
    setTime(dir + "/a.bin", QDateTime::currentDateTime().addDays(-3));
    CHECK(!cache.find(dir + "/a.bin"));
  }
  // damaged files
  write(dir + "/.mo2r/hashes.json", "this is not json");
  {
    HashCache cache(dir);
    CHECK(!cache.find(dir + "/a.bin"));
  }
  write(dir + "/.mo2r/hashes.json",
        QJsonDocument(QJsonObject{{(dir + "/a.bin").toLower(),
                                   QJsonObject{{"s", 1}, {"m", 2}, {"h", "not base 64 hash!"}}}})
            .toJson());
  {
    HashCache cache(dir);
    CHECK(!cache.find(dir + "/a.bin"));
    cache.store(dir + "/a.bin", 9);
    // the file is held so it can't be replaced: the save fails and the cache stays dirty
    HANDLE held = lockForDelete(dir + "/.mo2r/hashes.json");
    cache.save();
    unlock(held);
    CHECK(kit::read(dir + "/.mo2r/hashes.json").contains("not base 64"));
    cache.save();  // tried again, and done
    CHECK(!kit::read(dir + "/.mo2r/hashes.json").contains("not base 64"));
  }
  // the state folder can't be made: a file is in the way
  const QString blocked = kit::scratch("wjd-cache-blocked");
  write(blocked + "/.mo2r", "a file");
  write(blocked + "/x.bin", "x");
  {
    HashCache cache(blocked);
    cache.store(blocked + "/x.bin", 1);
    cache.save();
    CHECK(QFileInfo(blocked + "/.mo2r").isFile());
  }
}

// ---- a folder read by name and size, and its hashes

void testScan()
{
  Fix f("wjd-scan");
  const QByteArray d1 = blob(3000, 1), d2 = blob(2000, 2), d3 = blob(1500, 3), d4 = blob(900, 4);
  const int good       = f.add(httpArchive("good.7z", d1));
  const int wrong      = f.add(httpArchive("wrong.7z", d2));
  const int missing    = f.add(httpArchive("missing.7z", d3));
  const int partial    = f.add(httpArchive("partial.7z", d4));
  Archive unsized      = httpArchive("unsized.7z", d1);
  unsized.size         = 0;
  const int unsizedRow = f.add(unsized);
  Archive mo           = httpArchive("ModOrganizer.7z", d1);
  mo.isModOrganizer    = true;
  const int moRow      = f.add(mo);
  const int unknownRow = f.add(manualArchive("mystery.7z", d1, Source::Unknown));
  const int mega       = f.add(manualArchive("mega.7z", d2));
  const int lan        = f.add(httpArchive("lan.7z", d1, "http://10.0.0.1/lan.7z"));
  const int ftp        = f.add(httpArchive("ftp.7z", d1, "ftp://files.test/ftp.7z"));
  const int noHost     = f.add(httpArchive("nohost.7z", d1, "http:///nohost.7z"));
  const int noMod      = f.add(nexusArchive("nomod.7z", d1, 0, 5));
  const int noFile     = f.add(nexusArchive("nofile.7z", d1, 5, 0));
  const int badCdn     = f.add(cdnArchive("badcdn.7z", d1, "https://example.org/x"));
  const int okCdn      = f.add(cdnArchive("okcdn.7z", d2, "https://wabbajack.b-cdn.net/abc"));
  const int nexus      = f.add(nexusArchive("nexus.7z", d3, 10, 20));

  // the game's files
  write(f.game + "/Data/Skyrim.esm", d1);
  write(f.game + "/Data/Same.esm", d2);
  write(f.game + "/Data/Other.esm", blob(2000, 77));
  write(f.game + "/Data/Nosize.esm", d4);
  const int gFound  = f.add(gameArchive("Data\\Skyrim.esm", d1));
  const int gSame   = f.add(gameArchive("Data/Same.esm", d2));
  const int gOther  = f.add(gameArchive("Data\\Other.esm", d2));
  const int gSize   = f.add(gameArchive("Data\\Skyrim.esm", blob(100, 5)));
  const int gNone   = f.add(gameArchive("Data\\Nothing.esm", d1));
  const int gAbs    = f.add(gameArchive("C:\\Windows\\notepad.exe", d1));
  const int gUp     = f.add(gameArchive("..\\up.esm", d1));
  const int gColon  = f.add(gameArchive("Data\\a:b.esm", d1));
  const int gEmpty  = f.add(gameArchive("", d1));
  Archive nosizeGame = gameArchive("Data\\Nosize.esm", d4);
  nosizeGame.size    = 0;
  const int gNoSize  = f.add(nosizeGame);

  // names that can't be files, and a repeat
  const char* bad[] = {"",    ".",    "..",          "x.",  "x ",  ".MO2R", "y.mo2r-part", "con",
                       "COM1.txt", "a:b", "a*b",     "a?b", "a<b", "a>b",   "a|b",         "a\"b",
                       "a/b", "a\\b", "tab\there"};
  std::vector<int> badRows;
  for (const char* name : bad) {
    badRows.push_back(f.add(httpArchive(QString::fromLatin1(name), d1)));
  }
  const int repeat  = f.add(httpArchive("GOOD.7z", d1));
  const int moAgain = f.add(mo);  // Mod Organizer's own archives may repeat

  f.make();
  for (int i = 0; i < f.q->count(); ++i) {
    CHECK(f.q->entry(i).status == S::Unknown);
    CHECK(f.q->statusText(i).isEmpty());
  }
  CHECK(f.q->pathOf(good).isEmpty());  // no folder yet
  CHECK(f.q->freeSpace() == -1);
  CHECK(f.q->folder().isEmpty());

  write(f.path("good.7z"), d1);
  write(f.path("wrong.7z"), blob(2000, 99));
  write(f.path("partial.7z.mo2r-part"), QByteArray(400, 'p'));
  write(f.path("okcdn.7z.mo2r-part"), QByteArray(400, 'p'));
  write(f.path("unsized.7z"), blob(77, 1));
  write(f.path("ModOrganizer.7z"), d1);
  // copies a closed window left half made: the old ones go, the new stay
  write(f.dl + "/.mo2r/adopting/old", "old");
  write(f.dl + "/.mo2r/adopting/new", "new");
  setTime(f.dl + "/.mo2r/adopting/old", QDateTime::currentDateTime().addSecs(-3600));
  CHECK(f.q->setFolder("  " + native(f.dl) + "  "));
  CHECK(!QFileInfo::exists(f.dl + "/.mo2r/adopting/old"));
  CHECK(QFileInfo::exists(f.dl + "/.mo2r/adopting/new"));
  CHECK(f.q->folder() == f.dl);
  CHECK(f.q->pathOf(good) == f.dl + "/good.7z");
  CHECK(f.q->freeSpace() > 0);

  CHECK(f.status(good) == S::Present);
  CHECK(f.q->statusText(good) == "In the folder");
  CHECK(f.status(wrong) == S::Present);
  CHECK(f.status(missing) == S::Missing);
  CHECK(f.q->entry(missing).received == 0);
  CHECK(f.status(partial) == S::Missing);
  CHECK(f.q->entry(partial).received == 400);
  CHECK(f.q->statusText(partial).contains("already"));
  CHECK(f.q->statusText(missing) == "Not downloaded");
  CHECK(f.status(unsizedRow) == S::Present);
  CHECK(f.status(moRow) == S::NotNeeded);
  CHECK(f.status(moAgain) == S::NotNeeded);
  CHECK(f.q->statusText(moRow) == "Not needed");
  CHECK(f.status(unknownRow) == S::Unsupported);
  CHECK(f.q->statusText(unknownRow) == "Unknown source");
  CHECK(f.status(mega) == S::ByHand);
  CHECK(f.q->statusText(mega).contains("browser"));
  for (int i : {lan, ftp, noHost, noMod, noFile, badCdn}) {
    CHECK(f.status(i) == S::Unsupported);
    CHECK(f.q->statusText(i).contains("doesn't download from this address"));
  }
  CHECK(f.status(okCdn) == S::Missing);
  CHECK(f.q->entry(okCdn).received == 0);  // a part file of Wabbajack's servers isn't counted
  CHECK(f.status(nexus) == S::Missing);
  CHECK(f.status(gFound) == S::Unknown);
  CHECK(f.status(gSame) == S::Unknown);
  CHECK(f.status(gSize) == S::GameDiffers);
  CHECK(f.status(gNone) == S::GameMissing);
  CHECK(f.status(gAbs) == S::GameMissing);
  CHECK(f.status(gUp) == S::GameMissing);
  CHECK(f.status(gColon) == S::GameMissing);
  CHECK(f.status(gEmpty) == S::GameMissing);
  CHECK(f.q->pathOf(gAbs).isEmpty() && f.q->pathOf(gUp).isEmpty() &&
        f.q->pathOf(gColon).isEmpty() && f.q->pathOf(gEmpty).isEmpty());
  CHECK(f.q->pathOf(gFound) == f.game + "/Data/Skyrim.esm");
  for (int i : badRows) {
    CHECK(f.status(i) == S::Unsupported);
    CHECK(f.q->statusText(i).contains("can't be a file"));
    CHECK(f.q->pathOf(i).isEmpty());
  }
  CHECK(f.status(repeat) == S::Unsupported);
  CHECK(f.q->statusText(repeat).contains("same name"));

  CHECK(f.q->downloadable() == 14);  // the ones that belong in the folder
  CHECK(f.q->done() == 0);
  CHECK(f.q->countOf(S::NotNeeded) == 2);

  // the folder given again (in another spelling) changes nothing
  CHECK(f.q->setFolder(f.dl.toUpper()));
  CHECK(f.status(good) == S::Present);

  // the hashes
  f.q->checkHashes();
  CHECK(f.q->isChecking());
  f.q->checkHashes();  // already going: ignored
  CHECK(f.waitHashed());
  CHECK(f.status(good) == S::Verified);
  CHECK(f.status(wrong) == S::WrongHash);
  CHECK(f.status(unsizedRow) == S::WrongHash);
  CHECK(f.status(gFound) == S::GameFound);
  CHECK(f.status(gSame) == S::GameFound);
  CHECK(f.status(gOther) == S::GameDiffers);
  CHECK(f.status(gNoSize) == S::GameFound);
  CHECK(f.said("verified"));
  CHECK(f.said("don't match the list"));
  CHECK(f.q->statusText(good) == "In the folder, verified");
  CHECK(f.q->statusText(wrong) == "In the folder, but a different file");
  CHECK(f.q->statusText(gFound) == "In the game, verified");
  CHECK(f.q->statusText(gOther) == "In the game, but another version");
  CHECK(f.q->statusText(gNone) == "Not in the game folder");
  CHECK(f.q->done() == 1);
  CHECK(f.q->remaining() > 0);
  CHECK(f.q->spaceNeeded() <= f.q->remaining());

  // the hashes are kept: a new queue over the folder knows them without reading
  CHECK(waitFor([&] {
    return QFileInfo::exists(f.dl + "/.mo2r/hashes.json");
  }, 5000));
  f.q.reset();
  f.make();
  CHECK(f.q->setFolder(f.dl));
  CHECK(f.status(good) == S::Verified);
  CHECK(f.status(wrong) == S::WrongHash);
  CHECK(f.status(gFound) == S::GameFound);

  // nothing to check
  Fix g("wjd-scan2");
  g.add(httpArchive("a.7z", blob(100, 1)));
  g.make();
  g.q->setFolder(g.dl);
  g.q->checkHashes();
  CHECK(g.said("Nothing to check"));
  CHECK(!g.q->isChecking());
  g.q->stopCheck();  // no check going: a flag only

  // no folder: the names only, no paths
  Fix h("wjd-scan3");
  h.add(httpArchive("a.7z", blob(100, 1)));
  h.add(gameArchive("Data\\x.esm", blob(100, 2)));
  h.make();
  CHECK(h.q->setFolder(""));
  CHECK(h.status(0) == S::Missing);
  CHECK(h.status(1) == S::GameMissing);
  CHECK(h.q->pathOf(0).isEmpty());
  h.q->start();
  CHECK(h.said("Choose a downloads folder"));
}

// files held open by another program: failed until they change, and not read again meanwhile
void testUnreadable()
{
  Fix f("wjd-unreadable");
  const QByteArray d1 = blob(3000, 1), d2 = blob(2500, 2);
  const int a         = f.add(httpArchive("a.7z", d1));
  const int b         = f.add(httpArchive("b.7z", d2));
  write(f.game + "/Data/g.esm", d2);
  const int g = f.add(gameArchive("Data\\g.esm", d2));
  f.make();
  write(f.path("a.7z"), d1);
  write(f.path("b.7z"), d2);
  f.q->setFolder(f.dl);
  CHECK(f.status(a) == S::Present);

  HANDLE heldA = lockAll(f.path("a.7z"));
  HANDLE heldG = lockAll(f.game + "/Data/g.esm");
  CHECK(heldA != INVALID_HANDLE_VALUE && heldG != INVALID_HANDLE_VALUE);
  f.q->checkHashes();
  CHECK(f.waitHashed());
  CHECK(f.status(a) == S::Failed);
  CHECK(f.q->statusText(a).contains("can't be read"));
  CHECK(f.status(b) == S::Verified);
  CHECK(f.status(g) == S::GameMissing);

  // looked at again: it stays failed, and nothing reads it
  f.q->checkHashes();  // (the game's file that can't be read is tried again: it isn't in the cache)
  CHECK(f.waitHashed());
  CHECK(f.status(a) == S::Failed);
  CHECK(f.q->statusText(a).contains("can't be read"));
  // a start doesn't try it either
  f.q->start();
  note("unreadable start", f.messages);
  note("status a", {QString::number(int(f.status(a))), QString::number(int(f.status(b))), f.q->statusText(a)});
  CHECK(f.said("failed"));
  CHECK(f.status(a) == S::Failed);

  // released and changed: read again
  unlock(heldA);
  unlock(heldG);
  write(f.path("a.7z"), d1);
  setTime(f.path("a.7z"), QDateTime::currentDateTime().addSecs(-1000));
  f.q->checkHashes();
  CHECK(f.waitHashed());
  CHECK(f.status(a) == S::Verified);
  CHECK(f.status(g) == S::GameFound);

  // retryFailed reads it once more
  f.q.reset();
  write(f.dl + "/.mo2r/hashes.json", "{}");
  f.make();
  f.q->setFolder(f.dl);
  heldA = lockAll(f.path("a.7z"));
  f.q->checkHashes();
  CHECK(f.waitHashed());
  CHECK(f.status(a) == S::Failed);
  unlock(heldA);
  f.q->retryFailed();
  CHECK(waitFor([&] {
    return f.status(a) == S::Verified;
  }, 10000));
  f.q->retryFailed();  // nothing failed: it goes straight to the start
}

// ---- downloads over HTTP

// the body of a file, with a content type
void serveFile(Fix& f, const QString& path, const QByteArray& body,
               const QByteArray& type = "application/octet-stream")
{
  f.server.routes[path.toUtf8()] = [body, type](QTcpSocket* socket, const HttpRequest& request) {
    FakeServer::file(socket, request, body, {{"Content-Type", type}});
  };
}

QByteArray header(const HttpRequest* r, const char* name)
{
  return r == nullptr ? QByteArray("<none>") : r->headers.value(name, "<absent>");
}

void testDownload()
{
  Fix f("wjd-download");
  const QByteArray d1 = blob(40000, 1), d2 = blob(20000, 2), d3 = blob(5000, 3), d4 = blob(3000, 4),
                   d5 = blob(2000, 5), d6 = blob(1500, 6);
  Archive a = httpArchive("a.7z", d1);
  a.meta    = "[General]\ndirectURL=https://files.test/a.7z\n";
  a.headers = {"Referer: https://files.test/page", "Cookie: a=b",       "no colon here",
               ": no name",       "X-Fine:   value  ", "X Bad: v",     "X-Nl: a\r\nInjected: b",
               "Authorization: Bearer x", "If-Match: *", "Sec-Fetch-Mode: cors", "Proxy-Thing: 1",
               "Range: bytes=5-", "Host: evil.test", "Accept-Encoding: gzip", "X-Cr: a\rb"};
  const int ia = f.add(a);
  const int ib = f.add(httpArchive("b.7z", d2));
  Archive c    = httpArchive("c.7z", d3);
  c.meta       = "[General]\nname=c\n";
  const int ic = f.add(c);
  Archive d    = httpArchive("d.7z", d4);
  d.meta       = "[General]\nnew=1\n";
  const int id = f.add(d);
  Archive e    = httpArchive("e.7z", d5);
  e.meta       = "[General]\nname=e\n";
  const int ie = f.add(e);
  const int ig = f.add(httpArchive("noname.7z", d6, "https://mirror.wabbajack.org/dir/with%20space.bin?token=1"));
  for (const auto& [path, body] : std::vector<std::pair<QString, QByteArray>>{
           {"/a.7z", d1}, {"/b.7z", d2}, {"/c.7z", d3}, {"/d.7z", d4}, {"/e.7z", d5},
           {"/dir/with%20space.bin", d6}}) {
    serveFile(f, path, body);
  }
  f.make();
  CHECK(f.q->setFolder(f.dl));  // the folder doesn't exist yet
  write(f.path("c.7z"), blob(5000, 99));
  write(f.path("c.7z.meta"), "old meta");
  write(f.path("d.7z.meta"), "keepme");
  QDir().mkpath(f.path("e.7z.meta"));  // a meta that can't be written: skipped
  CHECK(f.host.IWabbajackDownloadHost::timeScale() == 1.0);

  f.q->start();
  CHECK(f.q->isChecking());                         // c.7z is read first
  CHECK(!f.q->setFolder(f.root + "/another"));      // the folder can't change while it does
  CHECK(waitFor([&] {
    return f.q->isRunning();
  }));
  f.q->start();                                     // a run goes: ignored
  CHECK(!f.q->setFolder(f.root + "/another"));      // nor while it runs
  f.q->checkHashes();                               // nor is it hashed again
  CHECK(f.waitFinished());
  CHECK(!f.q->isRunning());
  for (int i : {ia, ib, ic, id, ie, ig}) {
    CHECK(f.status(i) == S::Verified);
  }
  CHECK(f.q->done() == 6);
  CHECK(f.file("a.7z") == d1 && f.file("b.7z") == d2 && f.file("c.7z") == d3 &&
        f.file("d.7z") == d4 && f.file("e.7z") == d5 && f.file("noname.7z") == d6);
  CHECK(!f.has("a.7z.mo2r-part"));
  CHECK(f.file("a.7z.meta") == a.meta.toUtf8());
  CHECK(f.file("c.7z.meta") == c.meta.toUtf8());
  CHECK(f.file("d.7z.meta") == "keepme");
  CHECK(f.file(".mo2r/replaced/c.7z") == blob(5000, 99));
  CHECK(f.file(".mo2r/replaced/c.7z.meta") == "old meta");
  CHECK(!f.has("b.7z.meta"));
  CHECK(f.said("Every archive MO2 Revamped can download is here"));
  CHECK(f.q->remaining() == 0);
  CHECK(f.q->spaceNeeded() == 0);

  // what was sent
  const HttpRequest* r = f.server.last("/a.7z");
  CHECK(header(r, "user-agent") == "MO2-Revamped/9.9.9");
  CHECK(header(r, "accept-encoding") == "identity");
  CHECK(header(r, "referer") == "https://files.test/page");
  CHECK(header(r, "x-fine") == "value");
  for (const char* none : {"cookie", "authorization", "if-match", "sec-fetch-mode", "proxy-thing",
                           "range", "injected", "x-nl", "x-cr", "x bad"}) {
    CHECK(header(r, none) == "<absent>");
  }
  CHECK(header(r, "host") != "evil.test");
  CHECK(f.host.sent.size() >= 6);
  CHECK(f.host.sent[0].attribute(QNetworkRequest::CacheLoadControlAttribute).toInt() ==
        int(QNetworkRequest::AlwaysNetwork));

  // what the status said on the way
  CHECK(f.seen[int(S::Downloading)].startsWith("Downloading"));
  CHECK(f.seen[int(S::Verifying)] == "Checking its hash…");

  // a second time: another file under the same name goes aside again, with a number
  f.q.reset();
  write(f.path("c.7z"), blob(5000, 98));
  f.finished = 0;
  f.make();
  CHECK(f.q->setFolder(f.dl));
  f.q->start();
  CHECK(f.waitFinished());
  CHECK(f.file("c.7z") == d3);
  CHECK(f.file(".mo2r/replaced/c.7z (2)") == blob(5000, 98));
  // everything is there: nothing to do
  f.q->start();
  CHECK(f.said("Every archive MO2 Revamped can download is here"));
  CHECK(f.q->countOf(S::Verified) == 6);

  // a file under the name that can't be moved aside
  Fix g("wjd-download-inway");
  const QByteArray x = blob(4000, 7);
  g.add(httpArchive("x.7z", x));
  serveFile(g, "/x.7z", x);
  g.make();
  write(g.path("x.7z"), blob(4000, 8));
  g.q->setFolder(g.dl);
  HANDLE held = lockForDelete(g.path("x.7z"));
  g.q->start();
  CHECK(g.waitFinished());
  CHECK(g.status(0) == S::Failed);
  CHECK(g.q->statusText(0).contains("in the way"));
  unlock(held);
  CHECK(g.file("x.7z") == blob(4000, 8));

  // the part file can't be renamed: another program holds it
  Fix h("wjd-download-part");
  const QByteArray y = blob(4000, 9);
  h.add(httpArchive("y.7z", y));
  h.server.routes["/y.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
    static HANDLE keep = INVALID_HANDLE_VALUE;
    unlock(keep);
    keep = lockForDelete(h.path("y.7z.mo2r-part"));
    FakeServer::file(socket, request, y);
  };
  h.make();
  h.q->setFolder(h.dl);
  h.q->start();
  CHECK(h.waitFinished());
  CHECK(h.status(0) == S::Failed);
  CHECK(h.q->statusText(0).contains("can't be renamed"));
}

void testResume()
{
  const QByteArray data = blob(60000, 11);
  const auto make       = [&](const char* name, qint64 sizeOverride = -1) {
    auto f = std::make_unique<Fix>(name);
    Archive a = httpArchive("r.7z", data);
    if (sizeOverride >= 0) {
      a.size = sizeOverride;
    }
    f->add(a);
    f->make();
    f->q->setFolder(f->dl);
    return f;
  };

  // goes on from the bytes there are
  {
    auto f = make("wjd-resume1");
    write(f->path("r.7z.mo2r-part"), data.left(25000));
    serveFile(*f, "/r.7z", data);
    f->q->setFolder(f->dl);
    CHECK(f->q->entry(0).received == 25000);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("r.7z") == data);
    CHECK(header(f->server.last("/r.7z"), "range") == "bytes=25000-");
  }
  // a part longer than the file: not this file, from the start
  {
    auto f = make("wjd-resume2");
    write(f->path("r.7z.mo2r-part"), QByteArray(70000, 'z'));
    serveFile(*f, "/r.7z", data);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(header(f->server.last("/r.7z"), "range") == "<absent>");
  }
  // all there already: only its hash is read
  {
    auto f = make("wjd-resume3");
    write(f->path("r.7z.mo2r-part"), data);
    serveFile(*f, "/r.7z", data);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.seen.empty());
  }
  // all there but another file: from the start once, then it is the server's
  {
    auto f = make("wjd-resume4");
    write(f->path("r.7z.mo2r-part"), blob(60000, 12));
    serveFile(*f, "/r.7z", data);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.hits("/r.7z") == 1);
  }
  // the server sends it all again (it ignored the range)
  {
    auto f = make("wjd-resume5");
    write(f->path("r.7z.mo2r-part"), data.left(10000));
    f->server.routes["/r.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, data, {{"Content-Type", "application/x-7z-compressed"}});
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("r.7z") == data);
  }
  // it ignores the range and sends no length nor type: still the file
  {
    auto f = make("wjd-resume5b");
    write(f->path("r.7z.mo2r-part"), data.left(10000));
    f->server.routes["/r.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, data, {}, false);
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
  }
  // it ignores the range and the answer is a page, or has another length: refused, the part goes,
  // and the next try asks for all of it
  for (int kind = 0; kind < 3; ++kind) {
    auto f = make(kind == 0 ? "wjd-resume6a" : kind == 1 ? "wjd-resume6b" : "wjd-resume6c");
    write(f->path("r.7z.mo2r-part"), data.left(10000));
    auto count = std::make_shared<int>(0);
    f->server.routes["/r.7z"] = [&, count, kind](QTcpSocket* socket, const HttpRequest& request) {
      if ((*count)++ == 0) {
        if (kind == 0) {
          FakeServer::send(socket, 200, "<html>no</html>", {{"Content-Type", "text/html"}});
        } else if (kind == 1) {
          FakeServer::send(socket, 200, "{\"error\":1}", {{"Content-Type", "application/json"}});
        } else {
          FakeServer::send(socket, 200, data.left(1234), {{"Content-Type", "application/octet-stream"}});
        }
      } else {
        FakeServer::file(socket, request, data);
      }
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.hits("/r.7z") == 2);
    CHECK(f->said("Every archive"));
  }
  // the range answered from somewhere else, or without saying where
  for (int kind = 0; kind < 2; ++kind) {
    auto f = make(kind == 0 ? "wjd-resume7a" : "wjd-resume7b");
    write(f->path("r.7z.mo2r-part"), data.left(10000));
    auto count = std::make_shared<int>(0);
    f->server.routes["/r.7z"] = [&, count, kind](QTcpSocket* socket, const HttpRequest& request) {
      if ((*count)++ == 0) {
        QList<QPair<QByteArray, QByteArray>> headers;
        if (kind == 0) {
          headers.append(qMakePair(QByteArray("Content-Range"), QByteArray("bytes 5000-59999/60000")));
        }
        FakeServer::send(socket, 206, data.mid(5000), headers);
      } else {
        FakeServer::file(socket, request, data);
      }
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.hits("/r.7z") == 2);
  }
  // "range not satisfiable" on a part that is the whole file (a list that gives no size)
  {
    auto f = make("wjd-resume8", 0);
    write(f->path("r.7z.mo2r-part"), data);
    serveFile(*f, "/r.7z", data);
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("r.7z") == data);
  }
  // the same, and it isn't the list's file: from the start once, then failed for good
  {
    auto f = make("wjd-resume9", 0);
    write(f->path("r.7z.mo2r-part"), blob(60000, 14));
    f->server.routes["/r.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::file(socket, request, blob(60000, 15));
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("hash differs"));
    CHECK(!f->has("r.7z.mo2r-part"));
    CHECK(f->server.hits("/r.7z") == 2);
  }
  // a list that gives no size takes what comes; a download that fills the file is checked
  {
    auto f = make("wjd-resume10", 0);
    serveFile(*f, "/r.7z", data);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
  }
  // but not without end: past 64 GiB it stops (the part is a sparse file, which takes
  // no room on the disk)
  {
    auto f              = make("wjd-resume11", 0);
    const qint64 ceiling = qint64(64) << 30;
    CHECK(makeSparse(f->path("r.7z.mo2r-part"), ceiling));
    f->server.routes["/r.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 206, data.left(100),
                       {{"Content-Range", "bytes " + QByteArray::number(ceiling) + "-" +
                                              QByteArray::number(ceiling + 99) + "/*"}});
    };
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(header(f->server.last("/r.7z"), "range") ==
          "bytes=" + QByteArray::number(ceiling) + "-");
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("doesn't give its size"));
    CHECK(QFileInfo(f->path("r.7z.mo2r-part")).size() == ceiling);
    f->q.reset();
    CHECK(QFile::remove(f->path("r.7z.mo2r-part")));
  }
}

void testHttpErrors()
{
  const QByteArray data = blob(30000, 21);
  const auto make       = [&](const char* name, qint64 sizeOverride = -1) {
    auto f = std::make_unique<Fix>(name);
    Archive a = httpArchive("e.7z", data);
    if (sizeOverride >= 0) {
      a.size = sizeOverride;
    }
    f->add(a);
    f->make();
    f->q->setFolder(f->dl);
    return f;
  };

  // errors that are final, and errors that are tried again (and again, three times)
  for (int code : {401, 403, 404, 410}) {
    auto f = make("wjd-err-final");
    f->server.routes["/e.7z"] = [code](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, code, "no");
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->entry(0).retries == 0);
    CHECK(f->server.hits("/e.7z") == 1);
    CHECK(f->q->statusText(0).startsWith("Failed:"));
  }
  {
    auto f = make("wjd-err-retry");
    f->server.routes["/e.7z"] = [](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 503, "busy");
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->server.hits("/e.7z") == 4);  // the try and three more
    CHECK(f->seen[int(S::Queued)].startsWith("Waiting to try again"));
    CHECK(f->said("failed"));
    // it fails again after a manual retry, and works when the server does
    f->server.routes["/e.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::file(socket, request, data);
    };
    f->q->retryFailed();
    CHECK(f->waitFinished(2));
    CHECK(f->status(0) == S::Verified);
  }
  // the server fails once and is fine at the second try: over HTTP/1.1 then
  {
    auto f = make("wjd-err-once");
    auto count = std::make_shared<int>(0);
    f->server.routes["/e.7z"] = [&, count](QTcpSocket* socket, const HttpRequest& request) {
      if ((*count)++ == 0) {
        FakeServer::send(socket, 500, "oops");
      } else {
        FakeServer::file(socket, request, data);
      }
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->host.sent.size() == 2);
    CHECK(f->host.sent[1].attribute(QNetworkRequest::Http2AllowedAttribute).toBool() == false);
  }
  // the connection ends early without an error (a short body with its own length)
  {
    auto f = make("wjd-err-short");
    f->server.routes["/e.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      const qint64 from = request.rangeStart();
      if (from > 0) {
        FakeServer::file(socket, request, data);
      } else {
        FakeServer::send(socket, 200, data.left(12000), {{"Content-Type", "application/octet-stream"}});
      }
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(header(f->server.last("/e.7z"), "range") == "bytes=12000-");
  }
  // ... and it always ends early: the retries run out
  {
    auto f = make("wjd-err-short2");
    f->server.routes["/e.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::file(socket, request, data.left(12000));
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
  }
  // a page instead of the file, shorter than it
  {
    auto f = make("wjd-err-page");
    f->server.routes["/e.7z"] = [](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, "<html>sign in</html>", {{"Content-Type", "text/html; charset=utf-8"}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("web page"));
    CHECK(!f->has("e.7z.mo2r-part"));
    CHECK(f->server.hits("/e.7z") == 1);
  }
  // a file of another length than the list's: longer, and not cut short
  {
    auto f = make("wjd-err-long");
    f->server.routes["/e.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, data + data, {{"Content-Type", "application/octet-stream"}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("another size"));
    CHECK(f->server.hits("/e.7z") == 1);
  }
  // the right length, another file: its hash says
  {
    auto f = make("wjd-err-hash");
    f->server.routes["/e.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, blob(30000, 22), {{"Content-Type", "application/octet-stream"}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("hash differs"));
    CHECK(!f->has("e.7z.mo2r-part"));
    CHECK(f->server.hits("/e.7z") == 1);
  }
  // a list that gives no length and a page
  {
    auto f = make("wjd-err-nosize", 0);
    f->server.routes["/e.7z"] = [](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, "<html>x</html>", {{"Content-Type", "text/html"}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
  }
  // the part file is locked: the bytes can't be written
  {
    auto f = make("wjd-err-write");
    auto held = std::make_shared<HANDLE>(INVALID_HANDLE_VALUE);
    f->server.routes["/e.7z"] = [&, held](QTcpSocket* socket, const HttpRequest& request) {
      *held = lockRegion(f->path("e.7z.mo2r-part"));
      FakeServer::file(socket, request, data);
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("disk is full"));
    unlock(*held);
  }
  // the part file can't be made: a folder is there
  {
    auto f = make("wjd-err-open");
    QDir().mkpath(f->path("e.7z.mo2r-part"));
    serveFile(*f, "/e.7z", data);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("can't be written"));
  }
  // no space for what is left
  {
    auto f = make("wjd-err-space");
    f->host.free = 1000;
    serveFile(*f, "/e.7z", data);
    f->q->start();
    CHECK(f->said("Not enough free space"));
    CHECK(!f->q->isRunning());
    f->host.free = -1;  // not known: tried
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
  }
  // the downloads folder can't be made
  {
    auto f = make("wjd-err-folder");
    write(f->root + "/blocker", "x");
    f->q->setFolder(f->root + "/blocker/sub");
    serveFile(*f, "/e.7z", data);
    f->q->start();
    CHECK(f->said("can't be made"));
  }
}

// redirects are looked at before they are followed, and replies the test drives
void testRedirects()
{
  const QByteArray data = blob(20000, 31);
  const auto make       = [&](const char* name) {
    auto f = std::make_unique<Fix>(name);
    f->add(httpArchive("m.7z", data));
    f->make();
    f->q->setFolder(f->dl);
    return f;
  };

  // sent on to this computer, to the local network, from https to http
  const struct
  {
    const char* to;
    const char* reason;
  } bad[] = {{"https://127.0.0.1/x", "this computer"},
             {"https://192.168.1.5/x", "this computer"},
             {"http://cdn.test/x", "isn't secure"},
             {"https://cdn.test/x", "doesn't download"}};
  for (const auto& b : bad) {
    auto f = make("wjd-redirect-bad");
    auto* reply = new ManualReply("https://mirror.wabbajack.org/m.7z");
    f->host.scripted.push_back(reply);
    QSignalSpy allowed(reply, &QNetworkReply::redirectAllowed);
    f->q->start();
    CHECK(waitFor([&] { return f->host.sent.size() == 1; }));
    reply->head(302, {{"Location", b.to}});
    emit reply->redirected(QUrl(b.to));
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains(b.reason));
    CHECK(allowed.count() == 0);
    CHECK(reply->wasAborted);
  }
  // Redirects within the same HTTPS origin are allowed.
  {
    auto f = make("wjd-redirect-ok");
    auto* reply = new ManualReply("https://mirror.wabbajack.org/m.7z");
    f->host.scripted.push_back(reply);
    QSignalSpy allowed(reply, &QNetworkReply::redirectAllowed);
    f->q->start();
    CHECK(waitFor([&] { return f->host.sent.size() == 1; }));
    emit reply->redirected(QUrl("https://mirror.wabbajack.org/new/m.7z"));
    CHECK(allowed.count() == 1);
    reply->head(200, {{"Content-Length", QByteArray::number(data.size())},
                      {"Content-Type", "application/octet-stream"}});
    reply->push(data.left(8000));
    reply->push(data.mid(8000));
    reply->finish();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("m.7z") == data);
  }
  // Third-party links wait for an explicit click. A file saved in the
  // downloads folder goes through the normal hash check.
  for (const char* url : {"http://files.test/m.7z", "https://files.test/m.7z"}) {
    auto f = make("wjd-by-hand");
    f->list->archives[0].url = url;
    f->q->start();
    CHECK(f->status(0) == S::ByHand);
    CHECK(!f->q->isRunning());
    CHECK(f->host.sent.empty() && f->host.opened.empty());
    f->q->openPage(0);
    CHECK(f->host.opened.size() == 1 && f->host.opened.front() == QUrl(url));
    write(f->path("m.7z"), data);
    f->q->start();
    CHECK(waitFor([&] { return !f->q->isChecking(); }));
    CHECK(f->status(0) == S::Verified);
    CHECK(f->host.sent.empty());
  }
  // a real redirect to this computer (the fake server)
  {
    auto f = make("wjd-redirect-server");
    f->server.routes["/m.7z"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 302, "", {{"Location", f->server.url("/other").toUtf8()}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("this computer"));
  }
  // a reply that ends before the data (an error) and one that is cut off by the network
  {
    auto f = make("wjd-reply-error");
    auto* reply = new ManualReply("https://mirror.wabbajack.org/m.7z");
    f->host.scripted.push_back(reply);
    f->q->start();
    CHECK(waitFor([&] { return f->host.sent.size() == 1; }));
    auto* second = new ManualReply("https://mirror.wabbajack.org/m.7z");
    f->host.scripted.push_back(second);
    reply->head(200, {{"Content-Length", QByteArray::number(data.size())}});
    reply->push(data.left(5000));
    reply->finish(QNetworkReply::RemoteHostClosedError);
    CHECK(waitFor([&] { return f->q->entry(0).retries == 1; }));
    CHECK(f->q->statusText(0).contains("connection failed") || f->status(0) == S::Downloading);
    // the retry goes on from what came
    CHECK(waitFor([&] { return f->host.sent.size() == 2; }));
    CHECK(f->host.sent[1].rawHeader("Range") == "bytes=5000-");
    second->head(206, {{"Content-Range", "bytes 5000-19999/20000"},
                       {"Content-Length", "15000"}});
    second->push(data.mid(5000));
    second->finish();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("m.7z") == data);
  }
}

void testPause()
{
  const QByteArray data = blob(200000, 41);
  Fix f("wjd-pause");
  f.add(httpArchive("p.7z", data));
  for (int n = 1; n <= 4; ++n) {
    f.add(httpArchive(QString("q%1.7z").arg(n), data));
  }
  f.server.routes["/p.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
    FakeServer::dribble(socket, request, data, 20000, 120);
  };
  for (int n = 1; n <= 4; ++n) {
    f.server.routes[QString("/q%1.7z").arg(n).toUtf8()] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::dribble(socket, request, data, 20000, 120);
    };
  }
  f.make();
  f.q->setFolder(f.dl);
  f.q->pause();  // nothing runs: no message
  CHECK(!f.said("Paused"));
  f.q->start();
  CHECK(waitFor([&] {
    return f.q->entry(0).received > 0;
  }));
  // at most three at a time
  int running = 0;
  for (int i = 0; i < f.q->count(); ++i) {
    const S s = f.status(i);
    if (s == S::Downloading || s == S::Verifying || s == S::Requesting) {
      ++running;
    }
  }
  CHECK(running == 3);
  CHECK(f.q->statusText(0).startsWith("Downloading"));
  CHECK(f.q->statusText(4) == "Waiting");
  f.q->pause();
  CHECK(!f.q->isRunning());
  CHECK(f.said("Paused"));
  for (int i = 0; i < f.q->count(); ++i) {
    CHECK(f.status(i) == S::Missing);
  }
  CHECK(f.q->entry(0).received > 0);
  CHECK(f.q->entry(0).received == QFileInfo(f.path("p.7z.mo2r-part")).size());
  CHECK(f.q->statusText(0).contains("already"));
  CHECK(f.q->remaining() < 5 * data.size());
  pump(300);  // nothing goes on
  CHECK(f.status(0) == S::Missing);
  // the stopped ones go on from where they were
  f.q->start();
  CHECK(waitFor([&] {
    return f.q->entry(0).received > 0 && f.status(0) == S::Downloading;
  }));
  // a transfer that lasts: its progress is shown and its speed is measured
  CHECK(waitFor([&] {
    return f.q->statusText(0).contains("/s");
  }));
  pump(500);  // long enough for the progress to be shown
  CHECK(waitFor([&] {
    return f.server.hits("/p.7z") == 2;
  }));
  CHECK(header(f.server.last("/p.7z"), "range").startsWith("bytes="));
  f.q->pause();
  f.server.routes.clear();
  for (const QString& n : {"/p.7z", "/q1.7z", "/q2.7z", "/q3.7z", "/q4.7z"}) {
    serveFile(f, n, data);
  }
  f.q->start();
  CHECK(f.waitFinished(1, 60000));
  CHECK(f.q->done() == 5);
  CHECK(f.file("p.7z") == data);
  // paused in the middle of the check of a file: the check goes
  f.q.reset();
}
// ---- Nexus

void giveLink(Fix& f, const WjHost::Api& api, const QVariantList& list)
{
  f.host.result(api.user, QVariant(list), api.id);
}

void failApi(Fix& f, const WjHost::Api& api, int code, const QString& text = "an error")
{
  f.host.failed("game", 1, 2, api.user, api.id, code, text);
}

QVariantMap linkOf(const QString& uri, const char* key = "URI")
{
  return {{"name", "Nexus CDN"}, {"short_name", "Paris"}, {key, uri}};
}

void testNexus()
{
  const QByteArray d1 = blob(20000, 51), d2 = blob(10000, 52);

  // Premium: the link comes from the API, one request a file, three at a time
  {
    Fix f("wjd-nexus");
    f.add(nexusArchive("n1.7z", d1, 100, 200));
    f.add(nexusArchive("n2.7z", d2, 101, 201, "Fallout4"));
    f.add(nexusArchive("n3.7z", d2, 102, 202, "SomeNewGame"));
    f.add(nexusArchive("n4.7z", d2, 103, 203, "A Game/x"));
    f.make();
    f.q->setFolder(f.dl);
    serveFile(f, "/n1.7z", d1);
    f.q->claimNxm("nxm://skyrimspecialedition/mods/100/files/200");  // no run yet
    CHECK(f.host.api.empty());
    f.q->start();
    CHECK(f.host.api.size() == 3);
    CHECK(f.host.api[0].path == "/v1/games/skyrimspecialedition/mods/100/files/200/download_link.json");
    CHECK(f.host.api[1].path == "/v1/games/fallout4/mods/101/files/201/download_link.json");
    CHECK(f.host.api[2].path == "/v1/games/somenewgame/mods/102/files/202/download_link.json");
    CHECK(f.host.api[0].module == "wabbajack");
    CHECK(f.status(0) == S::Requesting);
    CHECK(f.q->statusText(0) == "Asking for the file…");
    CHECK(f.status(3) == S::Queued);
    // answers that aren't for this queue
    f.host.result(QVariant(), QVariant(), 99999);
    f.host.failed("g", 1, 1, QVariant(), 99998, 500, "no");
    // the first link has no address, the second one does (in lower case)
    giveLink(f, f.host.api[0], {linkOf(""), linkOf("https://dl.test/n1.7z", "uri")});
    giveLink(f, f.host.api[1], {linkOf("http://dl.test/n2.7z")});
    giveLink(f, f.host.api[2], {});
    CHECK(f.status(1) == S::Failed);
    CHECK(f.q->statusText(1).contains("gave no link"));
    CHECK(f.status(2) == S::Failed);
    CHECK(waitFor([&] {
      return f.host.api.size() == 4;
    }));
    note("api3", {f.host.api[3].path});
    CHECK(f.host.api[3].path == "/v1/games/a%20game%2Fx/mods/103/files/203/download_link.json");
    failApi(f, f.host.api[3], 404);
    CHECK(f.status(3) == S::Failed);
    CHECK(f.waitFinished());
    CHECK(f.status(0) == S::Verified);
    CHECK(f.file("n1.7z") == d1);
    CHECK(f.said("failed"));
  }
  // errors of the API
  for (int code : {401, 403, 404, 410}) {
    Fix f("wjd-nexus-final");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.make();
    f.q->setFolder(f.dl);
    f.q->start();
    failApi(f, f.host.api[0], code);
    CHECK(f.waitFinished());
    CHECK(f.status(0) == S::Failed);
    CHECK(f.host.api.size() == 1);
  }
  {
    // another error: asked again, three times more
    Fix f("wjd-nexus-retry");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.make();
    f.q->setFolder(f.dl);
    f.host.onApi = [&] {
      const auto api = f.host.lastApi();
      QTimer::singleShot(0, [&f, api] {
        failApi(f, api, 500);
      });
    };
    f.q->start();
    CHECK(f.waitFinished());
    CHECK(f.status(0) == S::Failed);
    CHECK(f.host.api.size() == 4);
    f.host.onApi = nullptr;
  }
  // the request limit: from the API's answer, and from the request itself
  {
    Fix f("wjd-nexus-limit");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.add(nexusArchive("m.7z", d2, 3, 4));
    f.make();
    f.q->setFolder(f.dl);
    f.q->start();
    failApi(f, f.host.api[0], 429, "slow down");
    CHECK(!f.q->isRunning());
    CHECK(f.status(0) == S::Failed);
    CHECK(f.q->statusText(0).contains("too many requests"));
    CHECK(f.said("request limit"));
    CHECK(f.status(1) == S::Missing);
    // and the same from the request
    f.messages.clear();
    f.host.limit = true;
    f.q->retryFailed();
    CHECK(!f.q->isRunning());
    CHECK(f.said("request limit"));
    CHECK(f.status(0) == S::Failed);
    CHECK(f.q->statusText(0).contains("request limit"));
  }
  // a link that never comes
  {
    Fix f("wjd-nexus-lost");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.host.scale = 0.004;
    f.make();
    f.q->setFolder(f.dl);
    f.q->start();
    CHECK(f.waitFinished(1, 60000));
    CHECK(f.status(0) == S::Failed);
    CHECK(f.q->statusText(0).contains("didn't answer"));
    CHECK(f.host.api.size() == 4);
  }
  // an answer after a pause finds nothing waiting for it
  {
    Fix f("wjd-nexus-paused");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.make();
    f.q->setFolder(f.dl);
    f.q->start();
    const auto api = f.host.api[0];
    f.q->pause();
    CHECK(f.status(0) == S::Missing);
    giveLink(f, api, {linkOf("https://dl.test/n.7z")});
    failApi(f, api, 500);
    CHECK(f.status(0) == S::Missing);
    pump(100);
    CHECK(f.host.sent.empty());
  }
  // an account that isn't known yet is tried as Premium
  {
    Fix f("wjd-nexus-unknown");
    f.add(nexusArchive("n.7z", d2, 1, 2));
    f.host.acct = IWabbajackDownloadHost::Account::Unknown;
    f.make();
    f.q->setFolder(f.dl);
    serveFile(f, "/n.7z", d2);
    f.q->start();
    CHECK(f.status(0) == S::Requesting);
    giveLink(f, f.host.api[0], {linkOf("https://dl.test/n.7z")});
    CHECK(f.waitFinished());
    CHECK(f.status(0) == S::Verified);
  }
}

void testNexusFree()
{
  const QByteArray d1 = blob(20000, 61), d2 = blob(10000, 62), d3 = blob(5000, 63);
  Fix f("wjd-free");
  f.host.acct = IWabbajackDownloadHost::Account::Free;
  const int n1 = f.add(nexusArchive("n1.7z", d1, 100, 200));
  const int n2 = f.add(nexusArchive("n2.7z", d2, 101, 201, "Fallout4"));
  const int n3 = f.add(nexusArchive("n3.7z", d3, 102, 202));
  const int h  = f.add(httpArchive("h.7z", d3));
  serveFile(f, "/n1.7z", d1);
  serveFile(f, "/n2.7z", d2);
  serveFile(f, "/h.7z", d3);
  f.make();
  f.q->setFolder(f.dl);
  CHECK(!f.q->openNext());
  f.q->start();
  CHECK(f.status(n1) == S::NeedsClick);
  CHECK(f.status(n2) == S::NeedsClick);
  CHECK(f.q->statusText(n1) == "Press Slow download on Nexus");
  CHECK(waitFor([&] {
    return f.status(h) == S::Verified;
  }));
  CHECK(f.host.api.empty());

  // the page of the first
  CHECK(f.q->openNext());
  CHECK(f.host.opened.size() == 1);
  CHECK(f.host.opened[0].toString() ==
        "https://www.nexusmods.com/skyrimspecialedition/mods/100?tab=files&file_id=200&nmm=1");
  // the link that comes back from the browser
  CHECK(!f.q->claimNxm("not a link"));
  CHECK(!f.q->claimNxm("nxm://skyrimspecialedition/mods/999/files/200?key=a&expires=1"));  // not ours
  CHECK(!f.q->claimNxm("nxm://fallout4/mods/100/files/200?key=a&expires=1"));              // another game
  CHECK(!f.q->claimNxm("nxm://skyrimspecialedition/mods/100/files/999"));
  CHECK(f.q->claimNxm("  NXM://SkyrimSpecialEdition/mods/100/files/200?key=abc%20d&expires=1700000000&user_id=5  "));
  CHECK(f.status(n1) == S::Requesting);
  CHECK(f.host.api.size() == 1);
  CHECK(f.host.api[0].path.endsWith("download_link.json?key=abc%20d&expires=1700000000"));
  CHECK(f.q->claimNxm("nxm://skyrimspecialedition/mods/100/files/200?key=abc&expires=2"));  // a second click
  CHECK(f.host.api.size() == 1);
  giveLink(f, f.host.api[0], {linkOf("https://dl.test/n1.7z")});
  CHECK(waitFor([&] {
    return f.status(n1) == S::Verified;
  }));
  CHECK(f.q->claimNxm("nxm://skyrimspecialedition/mods/100/files/200?key=abc&expires=2") == false);  // done
  // a link without a key (Premium's): the API gives the file all the same
  CHECK(f.q->claimNxm("nxm://fallout4/mods/101/files/201"));
  CHECK(f.host.api.size() == 2);
  CHECK(f.host.api[1].path.endsWith("download_link.json"));
  // the API says the free link is no good: one more click
  failApi(f, f.host.api[1], 400, "expired");
  CHECK(f.status(n2) == S::NeedsClick);
  CHECK(f.q->statusText(n2) == "Press Slow download on Nexus");
  CHECK(f.q->openNext());  // the next one waiting
  CHECK(f.host.opened.back().toString().contains("/fallout4/mods/101"));
  CHECK(f.q->claimNxm("nxm://fallout4/mods/101/files/201?key=k&expires=3"));
  giveLink(f, f.host.api[2], {linkOf("https://dl.test/n2.7z")});
  CHECK(waitFor([&] {
    return f.status(n2) == S::Verified;
  }));
  CHECK(f.q->openNext());  // n3 is still waiting
  CHECK(f.host.opened.back().toString().contains("file_id=202"));
  // a Queued file can take a link as well (a free account's, before its turn)
  f.q->pause();
  CHECK(!f.q->claimNxm("nxm://skyrimspecialedition/mods/102/files/202?key=a&expires=1"));  // paused
  CHECK(f.status(n3) == S::Missing);
}

// the page of a file for a person to download it
void testOpenPage()
{
  Fix f("wjd-open");
  const QByteArray d = blob(100, 1);
  f.add(nexusArchive("a.7z", d, 5, 6));                                         // 0
  f.add(nexusArchive("b.7z", d, 0, 6));                                         // 1: no mod
  f.add(nexusArchive("c.7z", d, 5, 6, ""));                                     // 2: no game
  f.add(manualArchive("d.7z", d, Source::GoogleDrive, "1AbC d/e"));             // 3
  f.add(manualArchive("e.7z", d, Source::GoogleDrive, ""));                     // 4
  f.add(manualArchive("f.7z", d, Source::Mega, "https://mega.test/x#key"));     // 5
  f.add(manualArchive("g.7z", d, Source::MediaFire, "ftp://mediafire.test/x"));  // 6
  f.add(manualArchive("h.7z", d, Source::ModDB, "not a url"));                  // 7
  f.add(manualArchive("i.7z", d, Source::LoversLab, "http://ll.test/files/1"));  // 8
  f.add(nexusArchive("j.7z", d, 5, 6, "SkyrimSpecialEdition"));                  // 9
  f.make();
  f.q->setFolder(f.dl);
  for (int i = 0; i < f.q->count(); ++i) {
    f.q->openPage(i);
  }
  QStringList opened;
  for (const QUrl& u : f.host.opened) {
    opened << QString::fromLatin1(u.toEncoded());
  }
  note("opened", opened);
  CHECK(opened.size() == 5);
  CHECK(opened.value(0) == "https://www.nexusmods.com/skyrimspecialedition/mods/5?tab=files&file_id=6&nmm=1");
  CHECK(opened.value(1).startsWith("https://drive.google.com/file/d/1AbC%20d%2Fe/view"));
  CHECK(opened.value(2) == "https://mega.test/x#key");
  CHECK(opened.value(3) == "http://ll.test/files/1");
}

// ---- Wabbajack's servers

// a file cut into parts, as Wabbajack's servers describe it
struct CdnFile
{
  QByteArray data;
  std::vector<QByteArray> parts;
  QByteArray definition;  // the gzip of the JSON

  CdnFile(const QByteArray& content, int partSize) : data(content)
  {
    QJsonArray list;
    for (qint64 at = 0, index = 0; at < data.size(); at += partSize, ++index) {
      parts.push_back(data.mid(at, partSize));
      list.append(QJsonObject{{"Index", int(index)},
                              {"Offset", double(at)},
                              {"Size", double(parts.back().size())},
                              {"Hash", hashToBase64(hashOf(parts.back()))}});
    }
    definition = gzipOf(QJsonDocument(QJsonObject{{"Size", double(data.size())},
                                                  {"Hash", hashToBase64(hashOf(data))},
                                                  {"Parts", list}})
                            .toJson(QJsonDocument::Compact));
  }

  void serve(Fix& f, const QString& base = "/cdn") const
  {
    f.server.routes[(base + "/definition.json.gz").toUtf8()] =
        [def = definition](QTcpSocket* socket, const HttpRequest&) {
          FakeServer::send(socket, 200, def, {{"Content-Type", "application/gzip"}});
        };
    for (std::size_t n = 0; n < parts.size(); ++n) {
      f.server.routes[(base + "/parts/" + QString::number(n)).toUtf8()] =
          [part = parts[n]](QTcpSocket* socket, const HttpRequest&) {
            FakeServer::send(socket, 200, part, {{"Content-Type", "application/octet-stream"}});
          };
    }
  }
};

std::unique_ptr<Fix> cdnFix(const char* name, const CdnFile& file, bool serve = true)
{
  auto f = std::make_unique<Fix>(name);
  f->add(cdnArchive("c.7z", file.data, "https://wabbajack.b-cdn.net/cdn"));
  f->make();
  f->q->setFolder(f->dl);
  if (serve) {
    file.serve(*f);
  }
  return f;
}

void testCdn()
{
  const CdnFile file(blob(50000, 71), 20000);  // 20000, 20000, 10000

  // the whole of it
  {
    auto f = cdnFix("wjd-cdn", file);
    f->q->start();
    CHECK(f->status(0) == S::Requesting);
    CHECK(f->q->statusText(0) == "Asking for the file…");
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("c.7z") == file.data);
    CHECK(!f->has("c.7z.mo2r-part"));
    CHECK(f->server.hits("/cdn/definition.json.gz") == 1);
    CHECK(f->server.hits("/cdn/parts/2") == 1);
    CHECK(f->host.sent[0].url().host() == "authored-files.wabbajack.org");
    CHECK(f->host.sent[0].url().path() == "/cdn/definition.json.gz");
  }
  // the part file can't be given the file's size (a full drive): said, not tried again
  {
    auto f = cdnFix("wjd-cdn-noroom", file);
    faultseam::FailResize full(L"Qt6Core.dll");
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("The disk is full, or"));
    CHECK(f->server.hits("/cdn/definition.json.gz") == 1);
    CHECK(f->server.hits("/cdn/parts/0") == 0);
  }
  // a definition that doesn't describe the list's file
  {
    Archive a = cdnArchive("c.7z", file.data, "https://wabbajack.b-cdn.net/cdn");
    const auto defOf = [&](QJsonObject o) {
      return gzipOf(QJsonDocument(o).toJson(QJsonDocument::Compact));
    };
    const QString hash = hashToBase64(a.hash);
    const QJsonArray ok = {QJsonObject{{"Index", 0}, {"Offset", 0}, {"Size", 50000},
                                       {"Hash", hash}}};
    const auto with = [&](QJsonValue size, QJsonValue h, QJsonArray parts) {
      return defOf({{"Size", size}, {"Hash", h}, {"Parts", parts}});
    };
    const QByteArray bad[] = {
        QByteArray("this isn't gzip"),
        defOf({}),
        with(0, hash, ok),
        with(49999, hash, ok),
        with(50000, hashToBase64(a.hash + 1), ok),
        with(50000, hash, {QJsonObject{{"Index", 0}, {"Offset", -1}, {"Size", 50000}, {"Hash", hash}}}),
        with(50000, hash, {QJsonObject{{"Index", 0}, {"Offset", 0}, {"Size", 0}, {"Hash", hash}}}),
        with(50000, hash, {QJsonObject{{"Index", 0}, {"Offset", 10}, {"Size", 50000}, {"Hash", hash}}}),
        with(50000, hash, {}),
        with(50000, hash, {QJsonObject{{"Index", 0}, {"Offset", 0}, {"Size", 49000}, {"Hash", hash}}}),
        with(50000, hash, {QJsonObject{{"Index", 0}, {"Offset", 0}, {"Size", 25000}, {"Hash", hash}},
                           QJsonObject{{"Index", 1}, {"Offset", 25000}, {"Size", 25001}, {"Hash", hash}}}),
        QByteArray()};
    for (const QByteArray& def : bad) {
      auto f = std::make_unique<Fix>("wjd-cdn-bad");
      f->add(a);
      f->make();
      f->q->setFolder(f->dl);
      f->server.routes["/cdn/definition.json.gz"] = [def](QTcpSocket* socket, const HttpRequest&) {
        FakeServer::send(socket, 200, def);
      };
      f->q->start();
      CHECK(f->waitFinished());
      CHECK(f->status(0) == S::Failed);
      CHECK(f->q->statusText(0).contains("describe another file"));
      CHECK(f->server.hits("/cdn/definition.json.gz") == 1);
    }
    // a part larger than any part is
    Archive big      = a;
    big.size         = 70LL << 20;
    auto f           = std::make_unique<Fix>("wjd-cdn-bigpart");
    f->add(big);
    f->make();
    f->q->setFolder(f->dl);
    f->server.routes["/cdn/definition.json.gz"] = [&, h = hashToBase64(big.hash)](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200,
                       defOf({{"Size", double(70LL << 20)},
                              {"Hash", h},
                              {"Parts", QJsonArray{QJsonObject{{"Index", 0}, {"Offset", 0},
                                                               {"Size", double(65LL << 20)},
                                                               {"Hash", h}}}}}));
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("describe another file"));
  }
  // the definition can't be had: tried again, three times
  {
    auto f = cdnFix("wjd-cdn-404", file, false);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("isn't on the server"));
    CHECK(f->server.hits("/cdn/definition.json.gz") == 4);
  }
  // a definition that is far too long
  {
    auto f = cdnFix("wjd-cdn-huge", file, false);
    f->server.routes["/cdn/definition.json.gz"] = [](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, QByteArray(18 * 1024 * 1024, 'x'));
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("describe another file"));
  }
  // a part that arrives damaged, again and again
  for (int kind = 0; kind < 4; ++kind) {
    auto f = cdnFix("wjd-cdn-damaged", file);
    f->server.routes["/cdn/parts/1"] = [&, kind](QTcpSocket* socket, const HttpRequest&) {
      if (kind == 0) {
        FakeServer::send(socket, 200, blob(20000, 5));  // the right size, another content
      } else if (kind == 1) {
        FakeServer::send(socket, 500, "oops");
      } else if (kind == 2) {
        FakeServer::send(socket, 200, QByteArray(30000, 'x'));  // longer than the part
      } else {
        FakeServer::send(socket, 200, QByteArray(100, 'x'));  // shorter
      }
    };
    f->q->start();
    CHECK(f->waitFinished(1, 60000));
    CHECK(f->status(0) == S::Failed);
    CHECK(f->server.hits("/cdn/parts/1") >= 5);
    if (kind == 1) {
      CHECK(f->q->statusText(0).contains("had a problem"));
    } else if (kind == 0 || kind == 3) {
      CHECK(f->q->statusText(0).contains("damaged"));
    }
    // the later retries over HTTP/1.1
    CHECK(f->host.sent.back().attribute(QNetworkRequest::Http2AllowedAttribute).toBool() == false);
  }
  // a part that fails twice and then comes
  {
    auto f = cdnFix("wjd-cdn-flaky", file);
    auto count = std::make_shared<int>(0);
    f->server.routes["/cdn/parts/0"] = [&, count](QTcpSocket* socket, const HttpRequest&) {
      if ((*count)++ < 2) {
        FakeServer::send(socket, 503, "busy");
      } else {
        FakeServer::send(socket, 200, file.parts[0]);
      }
    };
    f->q->start();
    CHECK(f->waitFinished(1, 60000));
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("c.7z") == file.data);
    CHECK(f->server.hits("/cdn/parts/0") == 3);
  }
  // paused while a part waits to be asked for again
  {
    auto f = cdnFix("wjd-cdn-pause", file);
    f->server.routes["/cdn/parts/0"] = [](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 503, "busy");
    };
    f->host.scale = 0.4;  // the wait is long enough to stop in
    f->q->start();
    CHECK(waitFor([&] {
      return f->server.hits("/cdn/parts/0") == 1;
    }));
    pump(100);
    f->q->pause();
    CHECK(f->status(0) == S::Missing);
    pump(1200);  // the wait ends, and finds nothing to go on with
    CHECK(f->server.hits("/cdn/parts/0") == 1);
    CHECK(f->q->entry(0).received == 0);
  }
  // goes on from the parts a stopped download wrote: only the missing ones are asked for
  {
    auto f = cdnFix("wjd-cdn-resume", file);
    QByteArray half = file.data;
    half.replace(20000, 20000, QByteArray(20000, '\0'));  // the second part isn't there
    write(f->path("c.7z.mo2r-part"), half);
    f->q->setFolder(f->dl);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->file("c.7z") == file.data);
    CHECK(f->server.hits("/cdn/parts/0") == 0);
    CHECK(f->server.hits("/cdn/parts/1") == 1);
    CHECK(f->server.hits("/cdn/parts/2") == 0);
  }
  // a part file of another size is not ours: made again
  {
    auto f = cdnFix("wjd-cdn-othersize", file);
    write(f->path("c.7z.mo2r-part"), QByteArray(100, 'x'));
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.hits("/cdn/parts/0") == 1);
  }
  // the whole size but nothing of it is right
  {
    auto f = cdnFix("wjd-cdn-allbad", file);
    write(f->path("c.7z.mo2r-part"), QByteArray(50000, 'x'));
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
    CHECK(f->server.hits("/cdn/parts/0") == 1 && f->server.hits("/cdn/parts/2") == 1);
  }
  // the part file is held by another program: it can't be read back nor written
  {
    auto f = cdnFix("wjd-cdn-held", file);
    write(f->path("c.7z.mo2r-part"), QByteArray(50000, 'x'));
    HANDLE held = lockAll(f->path("c.7z.mo2r-part"));
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("can't be written"));
    unlock(held);
  }
  // a folder where the part file goes
  {
    auto f = cdnFix("wjd-cdn-dir", file);
    QDir().mkpath(f->path("c.7z.mo2r-part"));
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("can't be written"));
  }
  // what the drive has to hold: the part file counts for its whole size
  {
    auto f = cdnFix("wjd-cdn-space", file);
    write(f->path("c.7z.mo2r-part"), QByteArray(50000, 'x'));
    f->q->setFolder(f->dl);
    CHECK(f->q->remaining() == 50000);
    CHECK(f->q->spaceNeeded() == 0);
  }
  // the file that came is not the list's (the parts are right but the list says another hash)
  {
    CdnFile other(file.data, 25000);
    auto f = std::make_unique<Fix>("wjd-cdn-final");
    Archive a = cdnArchive("c.7z", file.data, "https://wabbajack.b-cdn.net/cdn");
    f->add(a);
    f->make();
    f->q->setFolder(f->dl);
    other.serve(*f);
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Verified);
  }
}

// ---- files a person downloaded in a browser

// a junction (a folder that is a link) to a folder
bool makeJunction(const QString& link, const QString& target)
{
  QProcess p;
  p.start("cmd.exe", {"/c", "mklink", "/J", native(link), native(target)});
  return p.waitForFinished(20000) && p.exitCode() == 0;
}

void testAdopt()
{
  const QByteArray d1 = blob(30000, 81), d2 = blob(20000, 82), d3 = blob(10000, 83),
                   d4 = blob(8000, 84), d5 = blob(6000, 85);
  Fix f("wjd-adopt");
  const QString watch = f.root + "/Downloads";
  const int m1        = f.add(manualArchive("m1.7z", d1));
  const int m2        = f.add(manualArchive("m2.7z", d2));
  const int m3        = f.add(manualArchive("m3.7z", d3));
  const int m4        = f.add(manualArchive("m4.7z", d4));
  Archive failing     = httpArchive("h5.7z", d5);
  const int m5        = f.add(failing);
  f.add(manualArchive("nosize.7z", d5, Source::ModDB));
  f.list->archives.back().size = 0;
  f.make();
  CHECK(!f.q->isWatching());  // nothing is watched
  f.q->setWatchFolder("");
  CHECK(!f.q->isWatching());
  QDir().mkpath(watch);
  f.q->setWatchFolder(watch);  // and no downloads folder yet
  CHECK(!f.q->isWatching());
  f.q->setFolder(f.dl);
  CHECK(f.q->watchFolder() == watch);
  CHECK(f.q->isWatching());
  CHECK(f.q->byHandCount() == 5);
  CHECK(f.q->canAdopt(m1));
  f.q->setWatchFolder(f.dl);  // the same folder as the downloads: not watched
  CHECK(!f.q->isWatching());
  f.q->setWatchFolder(f.dl + "/../dl/");  // another spelling of it
  CHECK(!f.q->isWatching());
  f.q->setWatchFolder(watch);
  CHECK(f.q->isWatching());

  // what browsers are writing, and files of other sizes, are left alone
  write(watch + "/m1.7z.crdownload", d1);
  write(watch + "/other.bin", blob(12345, 1));
  write(watch + "/m2.part", d2);
  // a copy of an archive of the list but with another content (the size is right)
  write(watch + "/wrong.7z", blob(d3.size(), 99));
  write(watch + "/wrong-m1.7z", blob(d1.size(), 98));  // the size of one that is still waited for
  // the files are taken in a subfolder too, not through a link nor from the downloads folder
  write(watch + "/Compressed/m2 (1).7z", d2);
  write(watch + "/m3.7z", d3);
  write(f.root + "/Elsewhere/m4.7z", d4);
  CHECK(makeJunction(watch + "/junction", f.root + "/Elsewhere"));
  write(f.dl + "/inside.bin", blob(8000, 4));
  QDir().mkpath(f.dl + "/Sub");
  write(f.dl + "/Sub/m4-inside.7z", d4);
  // the first tick sees them, the second one (the file unchanged) takes them
  CHECK(waitFor([&] {
    return f.status(m2) == S::Verified && f.status(m3) == S::Verified;
  }, 30000));
  CHECK(f.file("m2.7z") == d2);
  CHECK(f.file("m3.7z") == d3);
  pump(500);  // the files that aren't the list's are seen again and left
  CHECK(f.status(m1) == S::ByHand);
  CHECK(f.status(m4) == S::ByHand);  // through the junction, or from the downloads folder: no
  CHECK(f.said("was taken from"));
  CHECK(QFileInfo::exists(watch + "/m3.7z"));  // copied, the user's file stays
  CHECK(f.q->byHandCount() == 3);
  CHECK(f.q->done() == 2);

  // a file the user chooses
  f.messages.clear();
  f.q->adoptFile(m1, f.root + "/not-there.7z");  // can't be read
  CHECK(waitFor([&] {
    return f.said("can't be read");
  }));
  write(f.root + "/chosen-wrong.7z", blob(d1.size(), 3));
  f.q->adoptFile(m1, f.root + "/chosen-wrong.7z");
  CHECK(waitFor([&] {
    return f.said("hash differs");
  }));
  f.messages.clear();
  f.q->adoptFile(m2, f.root + "/chosen-wrong.7z");  // that one is done: nothing
  CHECK(f.messages.isEmpty());
  // the archive's own part file, and its own place
  write(f.path("m1.7z.mo2r-part"), d1.left(100));
  f.q->adoptFile(m1, f.path("m1.7z.mo2r-part"));
  CHECK(f.said("own unfinished download"));
  write(f.path("m1.7z"), d1);
  f.q->adoptFile(m1, f.path("m1.7z"));  // already where it goes: only its hash
  CHECK(waitFor([&] {
    return f.status(m1) == S::Verified;
  }));
  f.messages.clear();
  // the same, while a hash is read
  f.q->setFolder(f.dl);
  f.q->adoptFile(m4, f.root + "/Elsewhere/m4.7z");
  CHECK(waitFor([&] {
    return f.status(m4) == S::Verified;
  }));
  CHECK(f.file("m4.7z") == d4);

  // nothing is waited for any more: the ticks that come have nothing to look for
  pump(500);
  f.q.reset();

  // the drive has no room for the copy
  {
    Fix g("wjd-adopt-space");
    g.add(manualArchive("m.7z", d1));
    g.make();
    g.q->setFolder(g.dl);
    write(g.root + "/Downloads/m.7z", d1);
    g.host.free = 100;
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    CHECK(waitFor([&] {
      return g.status(0) == S::Failed;
    }));
    CHECK(g.q->statusText(0).contains("no room"));
    CHECK(!g.has("m.7z"));
  }
  // the copy fails: something is where the copy goes
  {
    Fix g("wjd-adopt-copy");
    g.add(manualArchive("m.7z", d1));
    g.make();
    g.q->setFolder(g.dl);
    // a file where the copies' folder goes: no copy can be made
    QDir().mkpath(g.dl + "/.mo2r");
    write(g.dl + "/.mo2r/adopting", "in the way");
    write(g.root + "/Downloads/m.7z", d1);
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    CHECK(waitFor([&] {
      return g.status(0) == S::Failed;
    }));
    CHECK(g.q->statusText(0).contains("couldn't be copied"));
    CHECK(g.said("couldn't be copied"));
  }
  // another window's copy in the same folder (a second list on these
  // downloads): never removed nor written into, the copy takes another name
  {
    Fix g("wjd-adopt-other");
    g.add(manualArchive("m.7z", d1));
    g.make();
    g.q->setFolder(g.dl);
    QDir().mkpath(g.dl + "/.mo2r/adopting");
    write(g.dl + "/.mo2r/adopting/1", "another window's copy");
    write(g.root + "/Downloads/m.7z", d1);
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    CHECK(waitFor([&] {
      return g.status(0) == S::Verified;
    }));
    QFile other(g.dl + "/.mo2r/adopting/1");
    CHECK(other.open(QIODevice::ReadOnly) && other.readAll() == "another window's copy");
  }
  // every name the copy may take is someone's: it fails, and none is written into
  {
    Fix g("wjd-adopt-allnames");
    g.add(manualArchive("m.7z", d1));
    g.make();
    g.q->setFolder(g.dl);
    QDir().mkpath(g.dl + "/.mo2r/adopting");
    for (int n = 1; n <= 1000; ++n) {
      write(g.dl + "/.mo2r/adopting/" + QString::number(n), "taken");
    }
    write(g.root + "/Downloads/m.7z", d1);
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    CHECK(waitFor([&] {
      return g.status(0) == S::Failed;
    }));
    CHECK(g.q->statusText(0).contains("couldn't be copied"));
    bool untouched = true;
    for (int n = 1; n <= 1000; ++n) {
      QFile f(g.dl + "/.mo2r/adopting/" + QString::number(n));
      untouched = untouched && f.open(QIODevice::ReadOnly) && f.readAll() == "taken";
    }
    CHECK(untouched);
  }
  // the part file where the copy goes can't be replaced: the file isn't put in place
  {
    Fix g("wjd-adopt-inway");
    g.add(manualArchive("m.7z", d1));
    g.make();
    g.q->setFolder(g.dl);
    write(g.root + "/Downloads/m.7z", d1);
    QDir().mkpath(g.path("m.7z.mo2r-part/x"));
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    CHECK(waitFor([&] {
      return g.status(0) == S::Failed;
    }));
    CHECK(g.q->statusText(0).contains("can't be written"));
  }
  // a hash check goes first, the adoption waits for it
  {
    Fix g("wjd-adopt-wait");
    g.add(manualArchive("m.7z", d1));
    g.add(httpArchive("big.7z", blob(40 << 20, 1)));
    g.make();
    write(g.path("big.7z"), blob(40 << 20, 1));
    g.q->setFolder(g.dl);
    write(g.root + "/Downloads/m.7z", d1);
    g.q->checkHashes();
    CHECK(g.q->isChecking());
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");
    g.q->adoptFile(0, g.root + "/Downloads/m.7z");  // one retry timer for both
    CHECK(g.waitHashed());
    CHECK(waitFor([&] {
      return g.status(0) == S::Verified;
    }));
  }
  // a file that is read again: its hash is known
  {
    Fix g("wjd-adopt-known");
    g.add(manualArchive("m.7z", d1));
    g.add(manualArchive("n.7z", d2));
    g.make();
    g.q->setFolder(g.dl);
    write(g.root + "/Downloads/n.7z", d2);
    g.q->adoptFile(0, g.root + "/Downloads/n.7z");  // not the list's m.7z
    CHECK(waitFor([&] {
      return g.said("hash differs");
    }));
    g.messages.clear();
    g.q->adoptFile(0, g.root + "/Downloads/n.7z");  // known: no read
    CHECK(waitFor([&] {
      return g.said("hash differs");
    }));
    g.q->adoptFile(1, g.root + "/Downloads/n.7z");
    CHECK(waitFor([&] {
      return g.status(1) == S::Verified;
    }));
    // adopting for an archive that is done meanwhile: nothing left to do
    g.q->adoptFile(1, g.root + "/Downloads/n.7z");
    pump(300);
  }
}

// ---- what is left: runs that meet what can't be downloaded, checks stopped, queues closed

void testStartMix()
{
  const QByteArray d = blob(5000, 91);
  Fix f("wjd-mix");
  Archive mo        = httpArchive("ModOrganizer.7z", d);
  mo.isModOrganizer = true;
  const int moRow   = f.add(mo);
  const int badRow  = f.add(httpArchive("a:b.7z", d));
  const int unknown = f.add(manualArchive("u.7z", d, Source::Unknown));
  const int game    = f.add(gameArchive("Data\\x.esm", d));
  const int mega    = f.add(manualArchive("mega.7z", d));
  const int ok      = f.add(httpArchive("ok.7z", d));
  serveFile(f, "/ok.7z", d);
  f.make();
  f.q->setFolder(f.dl);
  CHECK(f.q->byHandCount() == 1);  // the Mega one only
  f.q->start();
  CHECK(f.waitFinished());
  CHECK(f.status(ok) == S::Verified);
  CHECK(f.status(moRow) == S::NotNeeded);
  CHECK(f.status(badRow) == S::Unsupported);
  CHECK(f.status(unknown) == S::Unsupported);
  CHECK(f.status(game) == S::GameMissing);
  CHECK(f.status(mega) == S::ByHand);
  CHECK(f.q->canAdopt(mega));
  CHECK(!f.q->canAdopt(ok));
  CHECK(!f.q->canAdopt(moRow));
}

// a queue closed while it works: the transfers are stopped, the checks are waited for
void testDestroy()
{
  const QByteArray data = blob(100000, 92);
  {
    Fix f("wjd-destroy-dl");
    f.add(httpArchive("a.7z", data));
    f.add(cdnArchive("c.7z", data, "https://wabbajack.b-cdn.net/hold"));
    f.server.routes["/a.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::dribble(socket, request, data, 5000, 100);
    };
    f.server.routes["/hold/definition.json.gz"] = [](QTcpSocket*, const HttpRequest&) {
      // no answer
    };
    f.make();
    f.q->setFolder(f.dl);
    f.q->start();
    CHECK(waitFor([&] {
      return f.q->entry(0).received > 0 && f.status(1) == S::Requesting;
    }));
    f.q.reset();
    pump(200);
  }
  {
    Fix f("wjd-destroy-hash");
    const qint64 size = 3LL << 30;
    CHECK(makeSparse(f.dl + "/big.7z", size));
    Archive a = httpArchive("big.7z", data);
    a.size    = size;
    f.add(a);
    f.make();
    f.q->setFolder(f.dl);
    f.q->checkHashes();
    CHECK(f.q->isChecking());
    pump(50);
    f.q.reset();  // waits for the read to stop
  }
}

void testStopCheck()
{
  const QByteArray data = blob(1000, 93);
  const qint64 size     = 3LL << 30;
  Fix f("wjd-stopcheck");
  CHECK(makeSparse(f.dl + "/big.7z", size));
  Archive a = httpArchive("big.7z", data);
  a.size    = size;
  f.add(a);
  f.add(httpArchive("small.7z", data));
  write(f.dl + "/small.7z", data);
  f.make();
  f.q->setFolder(f.dl);
  // stopped while it reads
  f.q->checkHashes();
  pump(100);
  f.q->stopCheck();
  CHECK(waitFor([&] {
    return f.said("Check stopped");
  }));
  CHECK(!f.q->isChecking());
  // stopped before it begins, again and again
  for (int n = 0; n < 20; ++n) {
    f.messages.clear();
    f.q->checkHashes();
    f.q->stopCheck();
    CHECK(waitFor([&] {
      return f.said("Check stopped");
    }));
  }
  // a start stops it too, by pausing
  f.q->checkHashes();
  f.q->pause();
  CHECK(waitFor([&] {
    return f.said("Check stopped");
  }));

  // the results of a check that ends are taken by the queue that began it: a check begun again
  // before the first one was told about its end
  Fix g("wjd-stopcheck2");
  g.add(httpArchive("s.7z", data));
  write(g.dl + "/s.7z", data);
  g.make();
  g.q->setFolder(g.dl);
  g.q->checkHashes();
  while (g.q->isChecking()) {
    QThread::msleep(1);
  }
  g.q->checkHashes();  // the first one's end isn't known yet
  CHECK(g.waitHashed());
  CHECK(g.status(0) == S::Verified);
}

void testVerifyEdges()
{
  const QByteArray data = blob(30000, 94);
  // the part file is all there but can't be read: the hash can't be had
  {
    Fix f("wjd-verify-unreadable");
    f.add(httpArchive("v.7z", data));
    f.make();
    f.q->setFolder(f.dl);
    write(f.path("v.7z.mo2r-part"), data);
    HANDLE held = ::CreateFileW(reinterpret_cast<LPCWSTR>(native(f.path("v.7z.mo2r-part")).utf16()),
                                GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    f.q->start();
    CHECK(f.waitFinished(1, 30000));
    CHECK(f.status(0) == S::Failed);
    CHECK(f.q->statusText(0).contains("can't be read"));
    unlock(held);
  }
  // paused while the hash of a file that came is read
  {
    Fix f("wjd-verify-pause");
    const qint64 size = 3LL << 30;
    Archive a         = httpArchive("v.7z", data);
    a.size            = size;
    f.add(a);
    f.make();
    f.q->setFolder(f.dl);
    CHECK(makeSparse(f.path("v.7z.mo2r-part"), size));
    f.q->setFolder(f.dl);
    f.q->start();
    CHECK(waitFor([&] {
      return f.status(0) == S::Verifying;
    }));
    f.q->pause();
    pump(300);
    CHECK(f.status(0) == S::Missing);
    CHECK(f.q->entry(0).received == size);
  }
}

void testCdnEdges()
{
  const CdnFile file(blob(60000, 95), 20000);
  // parts that take their time: their progress is shown and their speed measured
  {
    auto f = cdnFix("wjd-cdn-slow", file, false);
    f->server.routes["/cdn/definition.json.gz"] = [&](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, file.definition);
    };
    for (std::size_t n = 0; n < file.parts.size(); ++n) {
      f->server.routes[("/cdn/parts/" + QString::number(n)).toUtf8()] =
          [&, n](QTcpSocket* socket, const HttpRequest& request) {
            FakeServer::dribble(socket, request, file.parts[n], 5000, 150);
          };
    }
    f->q->start();
    CHECK(waitFor([&] {
      return f->q->statusText(0).contains("/s");
    }, 30000));
    CHECK(f->waitFinished(1, 60000));
    CHECK(f->status(0) == S::Verified);
  }
  // a part that can't be written: the file is locked while it arrives
  {
    auto f = cdnFix("wjd-cdn-lock", file);
    auto held = std::make_shared<HANDLE>(INVALID_HANDLE_VALUE);
    f->server.routes["/cdn/parts/1"] = [&, held](QTcpSocket* socket, const HttpRequest&) {
      *held = lockRegion(f->path("c.7z.mo2r-part"));
      FakeServer::send(socket, 200, file.parts[1], {{"Content-Type", "application/octet-stream"}});
    };
    f->q->start();
    CHECK(f->waitFinished());
    CHECK(f->status(0) == S::Failed);
    CHECK(f->q->statusText(0).contains("disk is full"));
    unlock(*held);
  }
  // paused while the parts a stopped download wrote are read back
  {
    const qint64 partSize = 64LL << 20;
    const int parts       = 48;
    const qint64 size     = partSize * parts;
    Archive a             = cdnArchive("c.7z", blob(10, 1), "https://wabbajack.b-cdn.net/cdn");
    a.size                = size;
    const QString hash    = hashToBase64(a.hash);
    QJsonArray list;
    for (int n = 0; n < parts; ++n) {
      list.append(QJsonObject{{"Index", n}, {"Offset", double(n * partSize)}, {"Size", double(partSize)}, {"Hash", hash}});
    }
    const QByteArray def = gzipOf(
        QJsonDocument(QJsonObject{{"Size", double(size)}, {"Hash", hash}, {"Parts", list}}).toJson(QJsonDocument::Compact));
    Fix f("wjd-cdn-readback");
    f.add(a);
    f.make();
    f.q->setFolder(f.dl);
    CHECK(makeSparse(f.path("c.7z.mo2r-part"), size));
    f.server.routes["/cdn/definition.json.gz"] = [def](QTcpSocket* socket, const HttpRequest&) {
      FakeServer::send(socket, 200, def);
    };
    f.q->start();
    CHECK(waitFor([&] {
      return f.status(0) == S::Downloading;
    }));
    f.q->pause();
    pump(300);
    CHECK(f.status(0) == S::Missing);
  }
}

// adoptions that meet a change: the file changes while it is copied, a check or a download begins
void testAdoptRaces()
{
  const QByteArray d1 = blob(30000, 101), d2 = blob(20000, 102);
  const qint64 bigSize = 1LL << 30;
  const auto make      = [&](const char* name, bool withBig = false) {
    auto f = std::make_unique<Fix>(name);
    f->add(manualArchive("m.7z", d1));
    f->add(httpArchive("h.7z", d2));
    if (withBig) {
      Archive big = httpArchive("big.7z", d1);
      big.size    = bigSize;
      f->add(big);
    }
    f->make();
    f->q->setFolder(f->dl);
    write(f->root + "/Downloads/m.7z", d1);
    write(f->root + "/Downloads/h.7z", d2);
    if (withBig) {
      makeSparse(f->path("big.7z"), bigSize);
      f->q->setFolder(f->dl);
    }
    return f;
  };
  const auto source = [&](Fix& f, const char* name) {
    return f.root + "/Downloads/" + name;
  };

  // the file changes while it is copied: what was copied isn't the list's
  {
    auto f = make("wjd-race-changed");
    f->host.onFree = [&] {
      f->host.onFree = nullptr;
      write(source(*f, "m.7z"), blob(30000, 7));
    };
    f->q->adoptFile(0, source(*f, "m.7z"));
    CHECK(waitFor([&] {
      return f->said("hash differs");
    }));
    CHECK(f->status(0) == S::ByHand);
    CHECK(!f->has("m.7z"));
  }
  // it grows and is held while it is copied: it can't be read
  {
    auto f = make("wjd-race-held");
    HANDLE held = INVALID_HANDLE_VALUE;
    f->host.onFree = [&] {
      f->host.onFree = nullptr;
      write(source(*f, "m.7z"), d1 + "x");
      held = lockAll(source(*f, "m.7z"));
    };
    f->q->adoptFile(0, source(*f, "m.7z"));
    CHECK(waitFor([&] {
      return f->said("can't be read");
    }));
    unlock(held);
    CHECK(f->status(0) == S::ByHand);
  }
  // a check begins while it is copied
  {
    auto f = make("wjd-race-check", true);
    f->host.onFree = [&] {
      f->host.onFree = nullptr;
      f->q->checkHashes();
    };
    f->q->adoptFile(0, source(*f, "m.7z"));
    CHECK(waitFor([&] {
      return f->q->isChecking();
    }));
    pump(200);
    CHECK(f->status(0) == S::ByHand);  // taken later
    f->q->stopCheck();
    CHECK(waitFor([&] {
      return !f->q->isChecking() && f->said("Check stopped");
    }));
  }
  // a download of the archive begins while its file is copied
  {
    auto f = make("wjd-race-download");
    f->server.routes["/h.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::dribble(socket, request, d2, 2000, 200);
    };
    f->host.onFree = [&] {
      f->host.onFree = nullptr;
      f->q->start();
    };
    f->q->adoptFile(1, source(*f, "h.7z"));
    CHECK(waitFor([&] {
      return f->status(1) == S::Downloading;
    }));
    pump(300);
    f->q->pause();
    CHECK(f->status(1) == S::Missing);
  }
  // the hash of a file is known: a download of its archive begins before the adoption goes on
  {
    auto f = make("wjd-race-known", true);
    f->server.routes["/h.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::dribble(socket, request, d2, 2000, 200);
    };
    // the file's hash is read while a check goes, so it is kept, and the file isn't taken then
    f->q->adoptFile(1, source(*f, "h.7z"));  // its hash is read at once
    f->q->checkHashes();
    CHECK(f->q->isChecking());
    CHECK(waitFor([&] {
      return !f->q->isChecking() && f->said("verified");
    }, 60000));
    pump(100);
    CHECK(f->status(1) == S::Missing);
    // now its hash is known: the adoption goes on in the next turn of the event loop, and the
    // download begins before
    f->q->adoptFile(1, source(*f, "h.7z"));
    f->q->start();
    pump(300);
    CHECK(f->status(1) == S::Downloading);
    f->q->pause();
    CHECK(f->status(1) == S::Missing);
  }
  {
    auto f = make("wjd-race-known2");
    f->server.routes["/h.7z"] = [&](QTcpSocket* socket, const HttpRequest& request) {
      FakeServer::dribble(socket, request, d2, 2000, 200);
    };
    // the hash of the file is read and kept: the entry was held by a download at the end
    f->q->start();  // the download of h.7z (m.7z can't be downloaded)
    CHECK(waitFor([&] {
      return f->status(1) == S::Downloading;
    }));
    f->q->adoptFile(1, source(*f, "h.7z"));  // can't: it is being downloaded
    pump(100);
    f->q->pause();
    CHECK(f->status(1) == S::Missing);
    f->q->adoptFile(1, source(*f, "h.7z"));  // reads it
    CHECK(waitFor([&] {
      return f->status(1) == S::Verified;
    }));
  }
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  QCoreApplication::setApplicationVersion("9.9.9");
  kit::captureLog("wabbajackdownloads_test");
  MOBase::log::getDefault().setCallback([](MOBase::log::Entry e) {
    kit::onLog(e);
    g_allLog.push_back(e.message);
  });

  // a scenario that hangs ends the run, saying which
  std::thread([] {
    const char* seconds = std::getenv("MO2R_WD_TIMEOUT");
    std::this_thread::sleep_for(std::chrono::seconds(seconds != nullptr ? std::atoi(seconds) : 900));
    std::printf("TIMEOUT in %s\n", g_current.load());
    std::fflush(stdout);
    std::_Exit(3);
  }).detach();

  const QStringList only =
      QString::fromLocal8Bit(qgetenv("MO2R_WD_ONLY")).split(",", Qt::SkipEmptyParts);
  const auto run = [&](const char* name, void (*scenario)()) {
    if (!only.isEmpty() && !only.contains(name)) {
      return;
    }
    g_current = name;
    QElapsedTimer took;
    took.start();
    std::printf("running %s\n", name);
    try {
      scenario();
      std::printf("%s took %lld ms\n", name, took.elapsed());
    } catch (const std::exception& e) {
      kit::check(false, name, __LINE__);
      std::printf("exception in %s: %s\n", name, e.what());
    } catch (...) {
      kit::check(false, name, __LINE__);
      std::printf("unknown exception in %s\n", name);
    }
  };
  run("testFunctions", testFunctions);
  run("testHashCache", testHashCache);
  run("testScan", testScan);
  run("testUnreadable", testUnreadable);
  run("testDownload", testDownload);
  run("testResume", testResume);
  run("testHttpErrors", testHttpErrors);
  run("testRedirects", testRedirects);
  run("testPause", testPause);
  run("testNexus", testNexus);
  run("testNexusFree", testNexusFree);
  run("testOpenPage", testOpenPage);
  run("testCdn", testCdn);
  run("testAdopt", testAdopt);
  run("testStartMix", testStartMix);
  run("testDestroy", testDestroy);
  run("testStopCheck", testStopCheck);
  run("testVerifyEdges", testVerifyEdges);
  run("testCdnEdges", testCdnEdges);
  run("testAdoptRaces", testAdoptRaces);
  if (kit::failed != 0 || std::getenv("MO2R_WD_LOG") != nullptr) {
    for (const auto& line : g_allLog) {
      std::printf("log: %s\n", line.c_str());
    }
  }
  return kit::finish("wabbajackdownloads_test");
}
