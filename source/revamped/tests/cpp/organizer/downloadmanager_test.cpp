// MO2 Revamped: tests for the download manager itself (downloadmanager.cpp, with the real
// downloadlogic.cpp under it): its network and request flow, run against a fake HTTP
// server on 127.0.0.1 (ranges for resume, slow, stalled and cut-off replies, errors,
// redirects, pages) and a fake host (downloadhost.h) standing in for OrganizerCore and
// Nexus' interface. Build and run: coverage.ps1 -Only organizer -OnlyTests downloadmanager_test
#include "downloadmanager.h"

#include "../fault_seam.h"

#include "downloadlogic.h"
#include "downloadtest_net.h"
#include "reachprivate.h"
#include "testdialogs.h"
#include "testerevents.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QDir>
#include <QSettings>
#include <QTextDocument>

#include <atomic>
#include <chrono>
#include <cwchar>
#include <memory>
#include <thread>

// downloadmanager.cpp reads the names Nexus gives as HTML through texteditor.cpp (a widget
// file): a plain document stands in for it here
QString htmlToPlainText(const QString& html)
{
  QTextDocument document;
  document.setHtml(html);
  return document.toPlainText();
}

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

using namespace dltest;
using kit::write;
using S = DownloadManager;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

// the private steps of removing and resuming (reachprivate.h)
struct RemoveFile
{
  using type = bool (DownloadManager::*)(int, bool);
  friend type reach(RemoveFile);
};
template struct Reach<RemoveFile, &DownloadManager::removeFile>;
struct ResumeAt
{
  using type = void (DownloadManager::*)(int);
  friend type reach(ResumeAt);
};
template struct Reach<ResumeAt, &DownloadManager::resumeDownloadInt>;
struct DMBudget
{
  using type = Revamped::DownloadBudget DownloadManager::*;
  friend type reach(DMBudget);
};
template struct Reach<DMBudget, &DownloadManager::m_DownloadBudget>;

namespace
{
kit::DialogCloser* g_closer = nullptr;
std::vector<std::string> g_allLog;
std::atomic<const char*> g_current{""};
FakeGame* g_skyrim          = nullptr;
FakeGame* g_fallout         = nullptr;

// what a scenario was told, printed with MO2R_DM_LOG=1 to read a failure by
void note(const char* tag, const QStringList& messages)
{
  if (std::getenv("MO2R_DM_LOG") != nullptr) {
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

QVariantMap fileMap(const QString& fileName, const QString& name, int id, int category = 1,
                    const QString& version = "1.0", qint64 uploaded = 1700000000)
{
  return {{"file_name", fileName},
          {"name", name},
          {"version", version},
          {"category_id", category},
          {"file_id", id},
          {"uploaded_timestamp", uploaded},
          {"description", "a [b]file[/b]"}};
}

QVariantMap serverMap(const QString& shortName, const QString& uri)
{
  return {{"short_name", shortName}, {"name", shortName}, {"URI", uri}};
}

// a manager over a folder of its own, a server and a host
struct Fix
{
  QString dir;
  FakeServer server;
  FakeHost host;
  std::unique_ptr<DownloadManager> dm;

  explicit Fix(const char* name, bool refresh = true)
  {
    dir            = kit::scratch(name);
    host.httpsPort = server.serverPort();
    host.addGame(g_skyrim);
    host.addGame(g_fallout);
    dm = std::make_unique<DownloadManager>(&host, nullptr);
    dm->managedGameChanged(g_skyrim);
    dm->setOutputDirectory(dir, refresh);
  }

  QString path(const QString& name) const { return dir + "/" + name; }
  int find(const QString& name) const { return dm->indexByName(name); }
  bool is(const QString& name, S::DownloadState state) const
  {
    const int i = find(name);
    return i >= 0 && dm->getState(i) == state;
  }
  bool waitState(const QString& name, S::DownloadState state, int ms = 20000)
  {
    return waitFor([&] {
      return is(name, state);
    }, ms);
  }
  // the state of the download of that name, -1 when it is not listed
  int stateOf(const QString& name) const
  {
    const int i = find(name);
    return i < 0 ? -1 : static_cast<int>(dm->getState(i));
  }

  // a download of a link of the server through the public interface; non-Nexus
  // (its repository is empty) unless the information says otherwise
  bool start(const QString& url, const QString& name, const QString& repository = "Other",
             int modID = 0, int fileID = 0, const QString& game = "")
  {
    MOBase::ModRepositoryFileInfo info(game, modID, fileID);
    info.repository = repository;
    return dm->addDownload(host.get(QNetworkRequest(QUrl(url))), QStringList{url}, name, game,
                           modID, fileID, &info);
  }
};

// an archive of the folder with the .meta of a download from Nexus (ready), listed
void nexusFile(Fix& f, const QString& name, int modID, int fileID, const QString& game,
               const QByteArray& data = "x")
{
  write(f.path(name), data);
  DownloadLogic::MetaFields fields;
  fields.repository = "Nexus";
  fields.state      = S::STATE_READY;
  fields.modID      = modID;
  fields.fileID     = fileID;
  fields.gameName   = game;
  DownloadLogic::writeMeta(f.path(name) + ".meta", fields);
  f.dm->refreshList();
}

// ---- a plain download, and what it leaves behind

void testPlain()
{
  Fix f("dl-plain");
  const QByteArray body = blob(300 * 1024, 1);
  f.server.routes["/files/a.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };

  int added = 0, updates = 0, aboutTo = 0;
  std::vector<int> complete;
  QStringList states;
  QObject::connect(f.dm.get(), &S::downloadAdded, [&] { ++added; });
  QObject::connect(f.dm.get(), &S::update, [&](int) { ++updates; });
  QObject::connect(f.dm.get(), &S::aboutToUpdate, [&] { ++aboutTo; });
  QObject::connect(f.dm.get(), &S::stateChanged, [&](int, S::DownloadState s) {
    states << QString::number(s);
  });
  f.dm->onDownloadComplete([&](int i) { complete.push_back(i); });

  const QString url = f.server.url("/files/a.7z");
  CHECK(f.start(url, "a.7z"));
  // the time of a download that is not listed from the folder yet
  CHECK(f.dm->getFileTime(f.find("a.7z")).isValid());
  CHECK(f.waitState("a.7z", S::STATE_READY));
  CHECK(kit::read(f.path("a.7z")) == body);
  CHECK(!QFile::exists(f.path("a.7z.unfinished")));
  CHECK(QFile::exists(f.path("a.7z.meta")));
  CHECK(added == 1 && updates > 0 && aboutTo > 0 && !complete.empty());
  CHECK(states.contains(QString::number(S::STATE_DOWNLOADING)));
  CHECK(f.dm->downloadsInProgress() == false && f.dm->downloadsInProgressNoPause() == false);

  // the row after the list is read again. The folder's notification does that too, but
  // whenever it arrives (the row of the finished download, at 100%, is there until then):
  // read here
  f.dm->refreshList();
  const int i = f.find("a.7z");
  CHECK(i >= 0);
  CHECK(f.dm->getFilePath(i) == f.path("a.7z"));
  CHECK(f.dm->getFileName(i) == "a.7z" && f.dm->getFileSize(i) == body.size());
  CHECK(f.dm->getDisplayName(i) == "a.7z");
  CHECK(f.dm->getFileTime(i).isValid() && f.dm->getFileTime(i).isValid());
  CHECK(f.dm->getArchivePath(i) == f.path("a.7z"));
  CHECK(f.dm->indexByArchive(f.path("a.7z")) == i && f.dm->indexByName("a.7z") == i);
  CHECK(f.dm->indexByName("nothing.7z") == -1 && f.dm->getArchivePath(99).isEmpty());
  CHECK(f.dm->numTotalDownloads() == 1 && f.dm->numPendingDownloads() == 0);
  CHECK(f.dm->downloadPath(i) == f.path("a.7z"));
  CHECK(!f.dm->isReadOnly(i) && !f.dm->isReadOnly(-1) && !f.dm->isHidden(i));
  CHECK(f.dm->getSourceList(i).isEmpty() && f.dm->getSourceList(99).isEmpty());
  CHECK(f.dm->getLastError(i).isEmpty() && f.dm->getLastError(99).isEmpty());
  CHECK(f.dm->getModID(i) == 0 && f.dm->getGameName(i).isEmpty());
  CHECK(f.dm->getDisplayGameName(i).isEmpty());
  CHECK(f.dm->getFileInfo(i) != nullptr && f.dm->getProgress(i).first == 0);
  CHECK(!f.dm->isInfoIncomplete(i));

  // the same link again: a file of that name is there, the question is asked
  g_closer->answers = {QMessageBox::No};
  CHECK(f.dm->startDownloadURLs({url}) == -1);
  CHECK(g_closer->texts.back().contains("a.7z"));
  CHECK(!QFile::exists(f.path("a.7z.unfinished")) && !QFile::exists(f.path("a.7z.unfinished.meta")));
  g_closer->answers = {QMessageBox::Yes};
  const int again   = f.dm->startDownloadURLs({url});
  CHECK(again >= 0);
  CHECK(waitFor([&] { return QFile::exists(f.path("1_a.7z")); }));
  CHECK(waitFor([&] { return !QFile::exists(f.path("1_a.7z.unfinished")); }));
  CHECK(kit::read(f.path("1_a.7z")) == body);

  // links that aren't web addresses, none at all
  CHECK(f.dm->startDownloadURLs({"file://server/share/a.7z"}) == -1);
  CHECK(f.dm->startDownloadURLs({}) == -1);
}

// the server names the file (Content-Disposition), the link doesn't; redirects; a name taken
void testNaming()
{
  Fix f("dl-naming");
  const QByteArray body = blob(40 * 1024, 2);
  f.server.routes["/dl/"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body,
                     {{"Content-Disposition", "attachment; filename=\"served.7z\""}});
  };
  f.server.routes["/redirect.7z"] = [=](QTcpSocket* s, const HttpRequest&) {
    FakeServer::send(s, 302, "", {{"Location", "/dl/"}});
  };
  f.server.routes["/plain.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };

  f.server.routes["/other.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };
  // a link with no name: "unknown" until the server says (another download is listed, the
  // list is put in order as the name arrives)
  CHECK(f.dm->startDownloadURLs({f.server.url("/other.7z")}) >= 0);
  CHECK(f.dm->startDownloadURLs({f.server.url("/dl/?id=5")}) >= 0);
  CHECK(waitFor([&] { return QFile::exists(f.path("served.7z")); }));
  CHECK(waitFor([&] { return f.is("served.7z", S::STATE_READY); }));
  CHECK(kit::read(f.path("served.7z")) == body);
  CHECK(!QFile::exists(f.path("unknown")) && !QFile::exists(f.path("unknown.unfinished")));

  // through a redirect, the name taken by another download in progress
  CHECK(f.dm->startDownloadURLs({f.server.url("/redirect.7z")}) >= 0);
  CHECK(f.dm->startDownloadURLs({f.server.url("/redirect.7z")}) >= 0);
  CHECK(waitFor([&] {
    return QFile::exists(f.path("redirect.7z")) && QFile::exists(f.path("1_redirect.7z"));
  }));
  pump(500);

  // the same name started twice at once: the second gets a name of its own
  g_closer->answers = {QMessageBox::Yes};
  CHECK(f.dm->startDownloadURLs({f.server.url("/plain.7z")}) >= 0);
  CHECK(f.dm->startDownloadURLs({f.server.url("/plain.7z")}) >= 0);
  CHECK(waitFor([&] {
    return QFile::exists(f.path("plain.7z")) && QFile::exists(f.path("1_plain.7z"));
  }));
  CHECK(f.dm->getDownloadFileName("x.7z") == f.dir + "/x.7z");
  CHECK(f.dm->getDownloadFileName("plain.7z", true) != f.dir + "/plain.7z");
  pump(300);

  // a link with no name that the server redirects to a file, without Content-Disposition:
  // named after where it went (MO 2298: it stayed "unknown")
  f.server.routes["/package/download/pack/5.4/"] = [=](QTcpSocket* s, const HttpRequest&) {
    FakeServer::send(s, 302, "", {{"Location", "/live/Pack-5.4.zip"}});
  };
  f.server.routes["/live/Pack-5.4.zip"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };
  CHECK(f.dm->startDownloadURLs({f.server.url("/package/download/pack/5.4/")}) >= 0);
  CHECK(waitFor([&] { return f.is("Pack-5.4.zip", S::STATE_READY); }));
  CHECK(kit::read(f.path("Pack-5.4.zip")) == body);
  CHECK(!QFile::exists(f.path("unknown")) && f.stateOf("unknown") == -1);
  pump(300);
}

// ---- replies the test drives itself: the order of events a real network only gives by chance

// a handle that others can't share, to make a file unwritable or unopenable
HANDLE lockFile(const QString& path, bool region)
{
  HANDLE h = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),
                           GENERIC_READ | GENERIC_WRITE,
                           region ? (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE) : 0,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE && region) {
    OVERLAPPED overlapped = {};
    ::LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &overlapped);
  }
  return h;
}

void unlockFile(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    OVERLAPPED overlapped = {};
    ::UnlockFileEx(h, 0, MAXDWORD, MAXDWORD, &overlapped);
    ::CloseHandle(h);
  }
}

// a view of the file mapped into memory: the file can't be cut shorter while it is there
struct Mapped
{
  HANDLE file = INVALID_HANDLE_VALUE;
  HANDLE map  = nullptr;
  void* view  = nullptr;
};

Mapped mapFile(const QString& path)
{
  Mapped m;
  m.file = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),
                         GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (m.file != INVALID_HANDLE_VALUE) {
    m.map = ::CreateFileMappingW(m.file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (m.map != nullptr) {
      m.view = ::MapViewOfFile(m.map, FILE_MAP_READ, 0, 0, 0);
    }
  }
  return m;
}

void unmapFile(Mapped& m)
{
  if (m.view != nullptr) {
    ::UnmapViewOfFile(m.view);
  }
  if (m.map != nullptr) {
    ::CloseHandle(m.map);
  }
  if (m.file != INVALID_HANDLE_VALUE) {
    ::CloseHandle(m.file);
  }
  m = Mapped();
}

// a download of the reply, from the file's name as the link says
bool addManual(Fix& f, ManualReply* reply, const QString& name, const QString& link = {})
{
  const QString url = link.isEmpty() ? "http://127.0.0.1:1/files/" + name : link;
  MOBase::ModRepositoryFileInfo info("", 0, 0);
  info.repository = "Other";
  return f.dm->addDownload(reply, QStringList{url}, name, "", 0, 0, &info);
}

// No requests leave these cases. The tiny byte counts stand in for large
// files, with a second drive and other active transfers modelled explicitly.
void testDownloadBudget()
{
  Revamped::DownloadBudget budget;
  budget.maximum = 12;
  budget.reserve = 4;
  CHECK(budget.fits(4, 8, 12));
  CHECK(!budget.fits(4, 9, 20));
  CHECK(!budget.fits(4, 8, 11));
  CHECK(!budget.fits(0, 0, -1));
  CHECK(!budget.fits(1, std::numeric_limits<qint64>::max(), 21));

  ManualReply first("https://files.test/a.zip");
  ManualReply second("https://files.test/b.zip");
  ManualReply third("https://files.test/c.zip");
  CHECK(budget.claim(&first, {"A", 16}, 8));
  CHECK(!budget.claim(&second, {"A", 16}, 5));
  CHECK(budget.claim(&second, {"A", 16}, 4));
  CHECK(budget.claim(&third, {"B", 16}, 12));
  // Four bytes of the first file were flushed. Exactly eight remain free
  // for data, including the second file's reservation.
  CHECK(budget.claim(&first, {"A", 12}, 4));
  CHECK(!budget.claim(&third, {"A", 12}, 1));
  budget.release(&first);
  CHECK(budget.claim(&third, {"A", 12}, 4));
  budget.release(&second);
  budget.release(&third);
  CHECK(budget.claim(&first, {"A", 16}, 12));
  budget.release(&first);

  QFile file(kit::scratch("dl-budget-file") + "/a.zip");
  CHECK(file.open(QIODevice::WriteOnly));
  first.head(200, {{"Content-Length", "12"}});
  CHECK(budget.begin(file, &first, false));
  CHECK(budget.write(file, &first, "abc") == 3);
  const auto volume = Revamped::DownloadBudget::available(file).volume;
  CHECK(budget.claim(&second, {volume, 16}, 3));
  CHECK(!budget.claim(&second, {volume, 16}, 4));
  CHECK(budget.write(file, &first, "defghijkl") == 9);
  CHECK(budget.claim(&second, {volume, 16}, 12));
  budget.release(&second);
  CHECK(budget.write(file, &first, "m") == -1);
  CHECK(Revamped::DownloadBudget::exceeded(&first));
  CHECK(file.size() == 12);
  file.close();
  CHECK(kit::read(file.fileName()) == "abcdefghijkl");
}

void testBudgetHeaders()
{
  Fix f("dl-budget");
  auto& budget = (*f.dm).*reach(DMBudget{});
  budget.maximum = 8;
  budget.reserve = 1;
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  auto* early = new ManualReply("https://files.test/early.7z");
  early->head(200, {{"Content-Length", "9"}});
  CHECK(!addManual(f, early, "early.7z"));
  CHECK(f.find("early.7z") < 0);
  CHECK(!QFile::exists(f.path("early.7z.unfinished")));
  CHECK(!QFile::exists(f.path("early.7z.unfinished.meta")));

  auto* late = new ManualReply("https://files.test/late.7z");
  CHECK(addManual(f, late, "late.7z"));
  late->head(200, {{"Content-Length", "9"}});
  CHECK(Revamped::DownloadBudget::exceeded(late));
  CHECK(waitFor([&] { return f.find("late.7z") < 0 && !messages.empty(); }));
  CHECK(!QFile::exists(f.path("late.7z.unfinished")));

  auto* stream = new ManualReply("https://files.test/stream.7z");
  CHECK(addManual(f, stream, "stream.7z"));
  stream->head(200);
  stream->push("12345");
  stream->push("6789", true);  // the last chunk arrives with finished()
  stream->finish();
  CHECK(f.find("stream.7z") < 0);
  CHECK(!QFile::exists(f.path("stream.7z.unfinished")));
  CHECK(!QFile::exists(f.path("stream.7z")));

  auto* changing = new ManualReply("https://files.test/changing.7z");
  CHECK(addManual(f, changing, "changing.7z"));
  changing->head(200, {{"Content-Length", "6"}});
  changing->push("12");
  changing->head(200, {{"Content-Length", "9"}});
  CHECK(waitFor([&] { return f.find("changing.7z") < 0; }));

  const QString url = "https://files.test/resume.7z?sig=DEMO_48_ONLY";
  auto* partial = new ManualReply(url);
  partial->head(200, {{"Content-Length", "8"}});
  CHECK(addManual(f, partial, "resume.7z", url));
  partial->push("abc");
  f.dm->pauseDownload(f.find("resume.7z"));
  CHECK(f.waitState("resume.7z", S::STATE_PAUSED));
  auto* refused = new ManualReply(url);
  f.host.scripted.push_back(refused);
  f.dm->resumeDownload(f.find("resume.7z"));
  refused->head(206, {{"Content-Length", "6"}});
  CHECK(f.waitState("resume.7z", S::STATE_PAUSED));
  CHECK(kit::read(f.path("resume.7z.unfinished")) == "abc");

  // When the server ignores Range, eight bytes replace the old three.
  auto* restart = new ManualReply(url);
  restart->head(200, {{"Content-Length", "8"}});
  f.host.scripted.push_back(restart);
  f.dm->resumeDownload(f.find("resume.7z"));
  CHECK(f.is("resume.7z", S::STATE_DOWNLOADING));
  restart->push("12345678");
  restart->finish();
  CHECK(f.waitState("resume.7z", S::STATE_READY));
  CHECK(kit::read(f.path("resume.7z")) == "12345678");
  CHECK(kit::logHas("request resume from url [URL]", false));
  CHECK(!kit::logHas("DEMO_48_ONLY"));

  f.dm->addNXMDownload("nxm://skyrimspecialedition/mods/20/files/1", false);
  const auto req = f.host.last("fileinfo");
  CHECK(req.id >= 0);
  f.dm->nxmRequestFailed("SkyrimSE", 20, 1, req.userData, req.id, 403,
                         "token=LOG_DEMO_48 https://files.test/m.7z?key=DEMO_48_ONLY");
  CHECK(kit::logHas("Nexus refused the request", false));
  CHECK(!kit::logHas("LOG_DEMO_48", false));
  CHECK(!kit::logHas("DEMO_48_ONLY"));
}

void testManual()
{
  Fix f("dl-manual");
  std::vector<QString> failedStates;
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  const QList<QPair<QByteArray, QByteArray>> none;

  // data that came before the download started is written at once
  auto* r1 = new ManualReply("http://127.0.0.1:1/files/m1.7z");
  r1->head(200, {{"Content-Length", "1000"}});
  r1->push(blob(1000, 1), true);
  CHECK(addManual(f, r1, "m1.7z"));
  r1->finish();
  CHECK(f.waitState("m1.7z", S::STATE_READY));
  CHECK(kit::read(f.path("m1.7z")) == blob(1000, 1));

  // what is left in the reply when it ends is written too
  auto* r2 = new ManualReply("http://127.0.0.1:1/files/m2.7z");
  r2->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r2, "m2.7z"));
  r2->push(blob(500, 2));
  r2->push(blob(500, 3), true);
  r2->finish();
  CHECK(f.waitState("m2.7z", S::STATE_READY));
  CHECK(kit::read(f.path("m2.7z")) == blob(500, 2) + blob(500, 3));

  // a name from the headers that came without a word (before the download listened)
  auto* r3 = new ManualReply("http://127.0.0.1:1/dl/?id=7");
  CHECK(addManual(f, r3, "", "http://127.0.0.1:1/dl/?id=7"));
  r3->push(blob(100, 4));
  r3->header("Content-Disposition", "attachment; filename=\"fin.7z\"");
  r3->finish();
  CHECK(waitFor([&] { return f.stateOf("fin.7z") == S::STATE_READY; }));
  CHECK(f.stateOf("unknown") == -1);

  // paused, resumed with a reply that is over already
  auto* r5 = new ManualReply("http://127.0.0.1:1/files/m5.7z");
  r5->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r5, "m5.7z"));
  r5->push(blob(300, 6));
  f.dm->pauseDownload(f.find("m5.7z"));
  CHECK(f.waitState("m5.7z", S::STATE_PAUSED));
  auto* r5b = new ManualReply("http://127.0.0.1:1/files/m5.7z");
  r5b->head(206, {{"Content-Length", "700"}, {"Content-Range", "bytes 300-999/1000"}}, true);
  r5b->push(blob(1000, 6).mid(300), true);
  r5b->finish(QNetworkReply::NoError, true);
  f.host.scripted.push_back(r5b);
  f.dm->resumeDownload(f.find("m5.7z"));
  CHECK(f.waitState("m5.7z", S::STATE_READY));
  CHECK(kit::read(f.path("m5.7z")) == blob(1000, 6));
  CHECK(f.host.lastRequest.rawHeader("Range") == "bytes=300-");

  // all of it came but the download wasn't told: paused, resumed, it is complete
  auto* r6 = new ManualReply("http://127.0.0.1:1/files/m6.7z");
  r6->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r6, "m6.7z"));
  r6->push(blob(1000, 7));
  r6->finish(QNetworkReply::NoError, true);
  f.dm->pauseDownload(f.find("m6.7z"));
  CHECK(f.is("m6.7z", S::STATE_PAUSED));
  const int gets = f.host.gets;
  f.dm->resumeDownload(f.find("m6.7z"));
  CHECK(f.waitState("m6.7z", S::STATE_READY));
  CHECK(f.host.gets == gets && kit::read(f.path("m6.7z")) == blob(1000, 7));

  // resumed while it is still pausing: the new reply takes over, the old one is let go
  auto* r7 = new ManualReply("http://127.0.0.1:1/files/m7.7z");
  r7->abortEnds = false;
  r7->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r7, "m7.7z"));
  r7->push(blob(250, 8));
  f.dm->pauseDownload(f.find("m7.7z"));
  CHECK(f.is("m7.7z", S::STATE_PAUSING));
  auto* r7b = new ManualReply("http://127.0.0.1:1/files/m7.7z");
  r7b->head(206, {{"Content-Length", "750"}, {"Content-Range", "bytes 250-999/1000"}});
  f.host.scripted.push_back(r7b);
  f.dm->resumeDownload(f.find("m7.7z"));
  pump(100);
  CHECK(r7->wasAborted && f.is("m7.7z", S::STATE_DOWNLOADING));
  r7b->push(blob(1000, 8).mid(250));
  r7b->finish();
  CHECK(f.waitState("m7.7z", S::STATE_READY));
  CHECK(kit::read(f.path("m7.7z")) == blob(1000, 8));

  // pauseAll waits for the downloads that are pausing
  auto* r8 = new ManualReply("http://127.0.0.1:1/files/m8.7z");
  r8->abortEnds = false;
  r8->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r8, "m8.7z"));
  r8->push(blob(100, 9));
  QTimer::singleShot(350, [&] { r8->finish(QNetworkReply::OperationCanceledError); });
  f.dm->pauseAll();
  CHECK(f.is("m8.7z", S::STATE_PAUSED));

  // the download is canceled while its name arrives: nothing left to rename
  auto* r9 = new ManualReply("http://127.0.0.1:1/dl/?id=9");
  CHECK(addManual(f, r9, "", "http://127.0.0.1:1/dl/?id=9"));
  QTimer::singleShot(0, [&] {
    f.dm->cancelDownload(f.find("vanish.7z"));
    r9->finish(QNetworkReply::OperationCanceledError);
  });
  r9->head(200, {{"Content-Disposition", "attachment; filename=\"vanish.7z\""}});
  pump(200);
  CHECK(f.stateOf("unknown") == -1 && f.stateOf("vanish.7z") == -1);

  // canceled, then its reply ends (nothing came in between): it is canceled, not failed
  auto* r10 = new ManualReply("http://127.0.0.1:1/files/m10.7z");
  r10->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r10, "m10.7z"));
  f.dm->cancelDownload(f.find("m10.7z"));
  r10->finish(QNetworkReply::OperationCanceledError);
  CHECK(waitFor([&] { return f.find("m10.7z") < 0; }));
  CHECK(!QFile::exists(f.path("m10.7z.unfinished")));

  // canceled while a write fails: it goes anyway
  auto* r11 = new ManualReply("http://127.0.0.1:1/files/m11.7z");
  r11->abortEnds = false;
  r11->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r11, "m11.7z"));
  HANDLE lock = lockFile(f.path("m11.7z.unfinished"), true);
  CHECK(lock != INVALID_HANDLE_VALUE);
  f.dm->cancelDownload(f.find("m11.7z"));
  r11->push(blob(150000, 1), false);
  CHECK(f.is("m11.7z", S::STATE_CANCELED));
  unlockFile(lock);
  r11->finish(QNetworkReply::OperationCanceledError);
  CHECK(waitFor([&] { return f.find("m11.7z") < 0; }));

  // data that comes after the file was closed (paused) is left alone
  auto* r12 = new ManualReply("http://127.0.0.1:1/files/m12.7z");
  r12->abortEnds = false;
  r12->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r12, "m12.7z"));
  f.dm->pauseDownload(f.find("m12.7z"));
  r12->push(blob(100, 2));
  CHECK(f.is("m12.7z", S::STATE_PAUSED));
  r12->push(blob(100, 3));
  CHECK(QFileInfo(f.path("m12.7z.unfinished")).size() == 100);

  // pausing: what is in the reply when it ends goes to the file
  auto* r13 = new ManualReply("http://127.0.0.1:1/files/m13.7z");
  r13->abortEnds = false;
  r13->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r13, "m13.7z"));
  r13->push(blob(100, 4));
  f.dm->pauseDownload(f.find("m13.7z"));
  CHECK(f.is("m13.7z", S::STATE_PAUSING));
  r13->push(blob(150, 5), true);
  r13->finish(QNetworkReply::OperationCanceledError);
  CHECK(waitFor([&] { return f.is("m13.7z", S::STATE_PAUSED); }));
  CHECK(QFileInfo(f.path("m13.7z.unfinished")).size() == 250);

  // paused (by the reply's next progress) while the question about a name that is
  // taken is asked: the answer Yes renames it and goes on from the pause
  write(f.path("ask.7z"), "taken");
  auto* rAsk = new ManualReply("http://127.0.0.1:1/files/ask.7z");
  rAsk->head(200, {{"Content-Length", "1000"}});
  auto* rAskB = new ManualReply("http://127.0.0.1:1/files/ask.7z");
  rAskB->head(200, {{"Content-Length", "1000"}}, true);
  rAskB->push(blob(1000, 9), true);
  rAskB->finish(QNetworkReply::NoError, true);
  f.host.scripted.push_back(rAskB);
  g_closer->answers = {QMessageBox::Yes};
  {
    bool paused = false;
    QTimer pauser;
    pauser.setInterval(2);
    QObject::connect(&pauser, &QTimer::timeout, [&] {
      if (paused || QApplication::activeModalWidget() == nullptr) {
        return;
      }
      // the reply's next progress ends the pausing, as it does in the network
      if (f.is("ask.7z", S::STATE_PAUSING)) {
        paused = true;
        emit rAsk->downloadProgress(10, 1000);
      }
    });
    pauser.start();
    CHECK(addManual(f, rAsk, "ask.7z"));
    pauser.stop();
    CHECK(paused);
  }
  CHECK(f.waitState("1_ask.7z", S::STATE_READY));
  CHECK(kit::read(f.path("1_ask.7z")) == blob(1000, 9));

  // an index that isn't a download
  g_closer->answers = {};
  QMetaObject::invokeMethod(f.dm.get(), "downloadFinished", Qt::DirectConnection, Q_ARG(int, 99));
  CHECK(kit::logHas("no download or reply at index 99"));

  // sources that aren't downloads: said, nothing done
  QTimer stray;
  QObject::connect(&stray, SIGNAL(timeout()), f.dm.get(), SLOT(metaDataChanged()));
  QObject::connect(&stray, SIGNAL(timeout()), f.dm.get(), SLOT(replyFinished()));
  QObject::connect(&stray, SIGNAL(timeout()), f.dm.get(), SLOT(downloadReadyRead()));
  stray.setSingleShot(true);
  stray.start(0);
  pump(100);
  CHECK(kit::logHas("meta data event for unknown download", false) &&
        kit::logHas("finished after its download was removed"));

  // the reply of a download from a link names it
  auto* r14 = new ManualReply("http://127.0.0.1:1/dl/");
  r14->head(200, {{"Content-Length", "10"}, {"Content-Disposition", "attachment; filename=\"m14.7z\""}});
  r14->push(blob(10, 6), true);
  MOBase::ModRepositoryFileInfo info("SkyrimSE", 5, 6);
  info.repository = "Other";
  CHECK(f.dm->addDownload(r14, QStringList{"http://127.0.0.1:1/dl/"}, "", "SkyrimSE", 5, 6, &info));
  r14->finish();
  CHECK(f.waitState("m14.7z", S::STATE_READY));
  CHECK(f.dm->getFileInfo(f.find("m14.7z"))->modID == 5);
  // without a name at all
  auto* r15 = new ManualReply("http://127.0.0.1:1/");
  r15->head(200, {{"Content-Disposition", "inline"}});
  r15->push(blob(10, 7), true);
  CHECK(f.dm->addDownload(r15, QStringList{"http://127.0.0.1:1/"}, "", "SkyrimSE", 5, 6, &info));
  CHECK(f.stateOf("unknown") >= 0);
  r15->finish();
  CHECK(waitFor([&] { return f.stateOf("unknown") == S::STATE_READY; }));
  // a download of a reply with an empty list of links takes the reply's own
  auto* r16 = new ManualReply("http://127.0.0.1:1/files/m16.7z");
  r16->push(blob(10, 8), true);
  CHECK(f.dm->addDownload(r16, QStringList{}, "m16.7z", "", 0, 0, &info));
  r16->finish();
  CHECK(f.waitState("m16.7z", S::STATE_READY));
  CHECK(DownloadLogic::readMeta(f.path("m16.7z")).url == "http://127.0.0.1:1/files/m16.7z");

  // the host gets what the manager passes on
  f.dm->setParentWidget(nullptr);
  auto* container = reinterpret_cast<PluginContainer*>(static_cast<uintptr_t>(0x10));
  f.dm->setPluginContainer(container);
  CHECK(f.host.container == container);
  S::endDisableDirWatcher();  // one too many: counted as none
  CHECK(f.dm->getDownloadFileName("a b.7z") == f.dir + "/a b.7z");
}


// a reply that ends without error but short of its length is not the whole file
void testShortReply()
{
  Fix f("dl-short");
  auto* r = new ManualReply("http://127.0.0.1:1/files/short.7z");
  r->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r, "short.7z"));
  r->push(blob(400, 5));
  r->finish();
  CHECK(f.waitState("short.7z", S::STATE_ERROR));
  CHECK(!f.dm->getLastError(f.find("short.7z")).isEmpty());
  CHECK(kit::logHas("ended early"));
}

// a link for a file that is in the list already (paused, failed or running) goes on from the new
// links, whatever the old ones were
void testNexusResume()
{
  Fix f("dl-nexus-resume");
  const QByteArray body = blob(500 * 1024, 11);
  for (const char* name : {"/cdn/r.7z", "/cdn/s.7z"}) {
    f.server.routes[name] = [=](QTcpSocket* s, const HttpRequest& r) {
      FakeServer::dribble(s, r, body, 40 * 1024, 40);
    };
  }
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  auto link = [&](int mod, int file) {
    return QString("nxm://skyrimspecialedition/mods/%1/files/%2?key=k&expires=1&user_id=2")
        .arg(mod)
        .arg(file);
  };
  auto answer = [&](int mod, int file, const QString& name) {
    const auto info = f.host.last("fileinfo");
    f.dm->nxmFileInfoAvailable("skyrimspecialedition", mod, file, info.userData, fileMap(name, "R", file),
                               info.id);
    const auto url = f.host.last("url");
    f.dm->nxmDownloadURLsAvailable(
        "skyrimspecialedition", mod, file, url.userData,
        QVariantList{serverMap("CDN", "https://cdn.test/cdn/" + name)}, url.id);
  };

  // paused, then the link again: it goes on from where it was
  f.dm->addNXMDownload(link(80, 81), false);
  answer(80, 81, "r.7z");
  CHECK(waitFor([&] { return QFileInfo(f.path("r.7z.unfinished")).size() > 100 * 1024; }));
  f.dm->pauseDownload(f.find("r.7z"));
  CHECK(f.waitState("r.7z", S::STATE_PAUSED));
  const qint64 part = QFileInfo(f.path("r.7z.unfinished")).size();
  // The replacement has no usable link. Don't discard the old URL or
  // touch the partial file, so a manual resume remains possible.
  f.dm->addNXMDownload(link(80, 81), false);
  const auto pending = f.host.last("fileinfo");
  f.dm->nxmFileInfoAvailable("skyrimspecialedition", 80, 81, pending.userData,
                             fileMap("r.7z", "R", 81), pending.id);
  const auto badUrl = f.host.last("url");
  f.dm->nxmDownloadURLsAvailable("skyrimspecialedition", 80, 81, badUrl.userData,
                                 QVariantList{serverMap("CDN", "http://plain.test/r.7z")}, badUrl.id);
  CHECK(messages.size() == 1 && messages.back().contains("no usable download link"));
  CHECK(f.dm->numPendingDownloads() == 0 && f.is("r.7z", S::STATE_PAUSED));
  CHECK(QFileInfo(f.path("r.7z.unfinished")).size() == part);
  f.dm->addNXMDownload(link(80, 81), false);
  answer(80, 81, "r.7z");
  CHECK(f.dm->numPendingDownloads() == 0);
  CHECK(f.waitState("r.7z", S::STATE_FETCHINGMODINFO));
  CHECK(f.server.last("/cdn/r.7z")->rangeStart() == part);
  CHECK(f.dm->getFileInfo(f.find("r.7z"))->nexusKey == "k");

  // the link again while the file is coming (a paused one that was resumed by hand)
  f.dm->addNXMDownload(link(82, 83), false);
  answer(82, 83, "s.7z");
  CHECK(waitFor([&] { return QFileInfo(f.path("s.7z.unfinished")).size() > 100 * 1024; }));
  f.dm->pauseDownload(f.find("s.7z"));
  CHECK(f.waitState("s.7z", S::STATE_PAUSED));
  f.dm->addNXMDownload(link(82, 83), false);
  const auto asked = f.host.last("fileinfo");
  f.dm->resumeDownload(f.find("s.7z"));
  CHECK(f.is("s.7z", S::STATE_DOWNLOADING));
  messages.clear();
  f.dm->nxmFileInfoAvailable("skyrimspecialedition", 82, 83, asked.userData, fileMap("s.7z", "S", 83), asked.id);
  const auto url = f.host.last("url");
  f.dm->nxmDownloadURLsAvailable("skyrimspecialedition", 82, 83, url.userData,
                                 QVariantList{serverMap("CDN", "https://cdn.test/cdn/s.7z")}, url.id);
  CHECK(messages.size() == 1 && messages.back().contains("already in the list"));
  CHECK(f.dm->numPendingDownloads() == 0);
  CHECK(f.waitState("s.7z", S::STATE_FETCHINGMODINFO));
}

// a lot of files: the cache of the names shown is emptied when it is full
void testBulk()
{
  Fix f("dl-bulk2", false);
  for (int n = 0; n < 8300; ++n) {
    write(f.path(QString("bulk%1.7z").arg(n)), "b");
  }
  f.dm->refreshList();
  CHECK(f.dm->numTotalDownloads() == 8300);
  for (int i = 0; i < f.dm->numTotalDownloads(); ++i) {
    f.dm->getDisplayName(i);
  }
  CHECK(f.dm->getDisplayName(0).startsWith("bulk"));
}

// the answers of Nexus for a download that was removed meanwhile, and the user's
// questions while the list changes
void testGone()
{
  Fix f("dl-gone");
  nexusFile(f, "g1.7z", 5, 0, "SkyrimSE");
  nexusFile(f, "g2.7z", 5, 0, "SkyrimSE");
  nexusFile(f, "g3.7z", 0, 0, "SkyrimSE", "g3 data");

  // asked for the description, removed, answered
  f.dm->queryInfo(f.find("g1.7z"));
  auto d = f.host.last("description");
  f.dm->removeDownload(f.find("g1.7z"), false);
  f.dm->nxmDescriptionAvailable("SkyrimSE", 5, d.userData, QVariantMap{}, d.id);
  CHECK(f.stateOf("g1.7z") == -1);

  // asked for the files
  f.dm->queryInfo(f.find("g2.7z"));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 5, d.userData, QVariantMap{{"name", "G"}}, d.id);
  CHECK(f.stateOf("g2.7z") == S::STATE_FETCHINGFILEINFO);
  const auto files = f.host.last("files");
  f.dm->removeDownload(f.find("g2.7z"), false);
  f.dm->nxmFilesAvailable("SkyrimSE", 5, files.userData, QVariantMap{{"files", QVariantList{}}}, files.id);
  CHECK(f.stateOf("g2.7z") == -1);

  // asked for its MD5
  f.dm->queryInfoMd5(f.find("g3.7z"));
  const auto md5 = f.host.last("md5");
  f.dm->removeDownload(f.find("g3.7z"), false);
  f.dm->nxmFileInfoFromMd5Available("SkyrimSE", md5.userData, QVariantList{}, md5.id);
  CHECK(f.stateOf("g3.7z") == -1);

  // an answer with links for a request that isn't of this manager
  f.dm->nxmDownloadURLsAvailable("SkyrimSE", 1, 2, QVariant(), QVariantList{}, 777777);
  f.dm->nxmFileInfoAvailable("SkyrimSE", 1, 2, QVariant(), QVariantMap{}, 777778);

  // asked to choose a file, the download is removed meanwhile
  nexusFile(f, "g7.7z", 5, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("g7.7z"));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 5, d.userData, QVariantMap{{"name", "G"}}, d.id);
  const auto seven = f.host.last("files");
  f.host.whileAsking = [&] { f.dm->removeDownload(f.find("g7.7z"), false); };
  f.dm->nxmFilesAvailable("SkyrimSE", 5, seven.userData,
                          QVariantMap{{"files", QVariantList{QVariant(fileMap("zz.7z", "Z", 9))}}}, seven.id);
  f.host.whileAsking = nullptr;
  CHECK(f.stateOf("g7.7z") == -1);
  CHECK(f.dm->indexByInfo(nullptr) == -1);

  // the list changes while the user is asked: the download is not there to be changed
  nexusFile(f, "g4.7z", 0, 0, "SkyrimSE");
  f.host.modIDFromName = -1;
  f.host.whileAsking   = [&] { f.dm->refreshList(); };
  const size_t before  = f.host.requests.size();
  f.dm->queryInfo(f.find("g4.7z"));  // while its name is read
  CHECK(f.host.requests.size() == before);
  nexusFile(f, "g5.7z", 0, 0, "SkyrimSE");
  int calls            = 0;
  f.host.whileAsking   = [&] { if (++calls == 2) f.dm->refreshList(); };
  f.host.modIDAnswers  = {99};
  f.dm->queryInfo(f.find("g5.7z"));  // while the mod's id is asked
  CHECK(f.host.requests.size() == before && f.host.modIDAnswers.empty());
  nexusFile(f, "g6.7z", 6, 0, "");
  f.host.choices       = {{"SkyrimSE", "Skyrim"}, {"Fallout4", "Fallout 4"}};
  f.host.whileAsking   = [&] { f.dm->refreshList(); };
  f.host.chooseAnswers = {QVariant("Fallout4")};
  f.dm->queryInfo(f.find("g6.7z"));  // while the game is asked
  CHECK(f.host.requests.size() == before && f.host.chooseAnswers.empty());
  f.host.whileAsking = nullptr;

  // reading a file to look for it on Nexus: a big one shows its progress, which can be canceled
  const QString big = f.path("big.7z");
  nexusFile(f, "big.7z", 0, 0, "SkyrimSE", "x");
  {
    QFile file(big);
    CHECK(file.open(QIODevice::ReadWrite) && file.resize(1800LL * 1024 * 1024));
  }
  f.dm->refreshList();
  const size_t asked = f.host.requests.size();
  f.dm->queryInfoMd5(f.find("big.7z"));  // the dialog is closed by the test: canceled
  CHECK(f.host.requests.size() == asked && f.stateOf("big.7z") == S::STATE_READY);
  // the download is gone while the dialog runs
  QTimer::singleShot(1800, [&] {
    f.dm->removeDownload(f.find("big.7z"), false);
  });
  g_closer->enabled = false;
  f.dm->queryInfoMd5(f.find("big.7z"));
  g_closer->enabled = true;
  CHECK(f.host.requests.size() == asked);
  CHECK(f.stateOf("big.7z") == -1);
  QFile::remove(big);
}

// callbacks of the manager that change the list while a reply is ending
void testCallbacks()
{
  Fix f("dl-callbacks");
  int removeAt          = -1;
  S::DownloadState when = S::STATE_PAUSING;
  QObject::connect(f.dm.get(), &S::stateChanged, [&](int row, S::DownloadState state) {
    if (removeAt == 0 && state == when) {
      removeAt = -1;
      f.dm->removeDownload(row, false);
    }
  });

  // a refused link pauses the download, whose callback removes it
  auto* r1 = new ManualReply("http://127.0.0.1:1/files/c1.7z");
  r1->head(403, {{"Content-Type", "text/plain"}});
  CHECK(addManual(f, r1, "c1.7z"));
  removeAt = 0;
  when     = S::STATE_PAUSING;
  r1->finish(QNetworkReply::ContentAccessDenied);
  pump(100);
  CHECK(kit::logHas("was removed or resumed while it finished"));

  // canceled, the callback of "canceled" removes it
  auto* r2 = new ManualReply("http://127.0.0.1:1/files/c2.7z");
  r2->head(200, {{"Content-Length", "100"}});
  CHECK(addManual(f, r2, "c2.7z"));
  f.dm->cancelDownload(f.find("c2.7z"));
  removeAt = 0;
  when     = S::STATE_CANCELED;
  r2->finish(QNetworkReply::OperationCanceledError);
  pump(100);
  CHECK(kit::logHas("was removed or resumed while it finished"));

  // Hiding in the same event as a cancel or pause must not orphan the
  // reply. A refresh must see only the paused download and its partial.
  for (const bool cancel : {true, false}) {
    const QString name = cancel ? "cancel-stalled.7z" : "pause-stalled.7z";
    const QString partial = f.path(name + ".unfinished");
    const QByteArray chunk = blob(128, 27);
    auto* stalled = new ManualReply("http://127.0.0.1:1/files/" + name);
    stalled->head(200, {{"Content-Length", "1000"}});
    QPointer<ManualReply> alive(stalled);
    bool aborted = false;
    QObject observer;
    QObject::connect(stalled, &QNetworkReply::finished, &observer,
                     [stalled, &aborted] { aborted = stalled->wasAborted; });
    CHECK(addManual(f, stalled, name));
    const int row = f.find(name);
    CHECK(row >= 0);
    if (row >= 0 && alive) {
      stalled->push(chunk);
      if (cancel) {
        f.dm->cancelDownload(row);
      } else {
        f.dm->pauseDownload(row);
      }
      CHECK(f.is(name, cancel ? S::STATE_CANCELING : S::STATE_PAUSING));
      f.dm->removeDownload(row, false);
      pump(100);
      CHECK(aborted);
      CHECK(alive.isNull());
      f.dm->refreshList();
      if (cancel) {
        CHECK(f.find(name) < 0);
        CHECK(!QFile::exists(partial));
        CHECK(!QFile::exists(partial + ".meta"));
      } else {
        CHECK(f.is(name, S::STATE_PAUSED));
        CHECK(kit::read(partial) == chunk);
        CHECK(DownloadLogic::readMeta(partial).paused);
      }
    }
    if (alive) {
      alive->deleteLater();
    }
  }

  // what is left in the reply can't be written: the download pauses and says so
  auto* r3 = new ManualReply("http://127.0.0.1:1/files/c3.7z");
  r3->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r3, "c3.7z"));
  r3->push(blob(100, 1));
  HANDLE lock = lockFile(f.path("c3.7z.unfinished"), true);
  r3->push(blob(300, 2), true);
  const size_t shown = g_closer->texts.size();
  r3->finish();
  CHECK(waitFor([&] { return f.is("c3.7z", S::STATE_PAUSED); }));
  unlockFile(lock);
  CHECK(g_closer->texts.size() > shown && g_closer->texts.back().contains("Not enough space"));

  // the server sends all of the file at a resume, and the file can't be emptied
  auto* r4 = new ManualReply("http://127.0.0.1:1/files/c4.7z");
  r4->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r4, "c4.7z"));
  r4->push(blob(200, 3));
  f.dm->pauseDownload(f.find("c4.7z"));
  CHECK(f.waitState("c4.7z", S::STATE_PAUSED));
  auto* r4b = new ManualReply("http://127.0.0.1:1/files/c4.7z");
  r4b->head(200, {{"Content-Length", "1000"}}, true);
  r4b->push(blob(1000, 3), true);
  f.host.scripted.push_back(r4b);
  Mapped hold = mapFile(f.path("c4.7z.unfinished"));
  CHECK(hold.view != nullptr);
  f.dm->resumeDownload(f.find("c4.7z"));
  pump(200);
  unmapFile(hold);
  CHECK(kit::logHas("failed to empty"));

  // a server that refuses the range at a resume, and the file can't be emptied
  auto* r5 = new ManualReply("http://127.0.0.1:1/files/c5.7z");
  r5->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r5, "c5.7z"));
  r5->push(blob(200, 4));
  f.dm->pauseDownload(f.find("c5.7z"));
  CHECK(f.waitState("c5.7z", S::STATE_PAUSED));
  auto* r5b = new ManualReply("http://127.0.0.1:1/files/c5.7z");
  r5b->head(416, {{"Content-Length", "0"}}, true);
  f.host.scripted.push_back(r5b);
  f.dm->resumeDownload(f.find("c5.7z"));
  Mapped hold2 = mapFile(f.path("c5.7z.unfinished"));
  CHECK(hold2.view != nullptr);
  r5b->finish(QNetworkReply::ContentOperationNotPermittedError);
  pump(200);
  unmapFile(hold2);
  CHECK(kit::logHas("failed to empty"));
}

// more of what the network gives only by chance: a name that can't be set, files that can't be
// opened, a failing allocation
void testManual2()
{
  Fix f("dl-manual2");

  // the name arrives, but the file can't be renamed (another program holds it): it keeps the
  // name it has, and is renamed when it is done
  auto* r1 = new ManualReply("http://127.0.0.1:1/dl/?id=17");
  CHECK(addManual(f, r1, "", "http://127.0.0.1:1/dl/?id=17"));
  HANDLE keep = ::CreateFileW(
      reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(f.path("unknown.unfinished")).utf16()),
      GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(keep != INVALID_HANDLE_VALUE);
  const size_t shown = g_closer->texts.size();
  r1->head(200, {{"Content-Disposition", "attachment; filename=\"ren.7z\""}});
  CHECK(g_closer->texts.size() > shown && g_closer->texts.back().contains("failed to rename"));
  CHECK(f.is("unknown", S::STATE_DOWNLOADING));
  ::CloseHandle(keep);
  r1->push(blob(100, 1));
  r1->finish();
  CHECK(waitFor([&] { return f.stateOf("ren.7z") == S::STATE_READY; }));

  // the name arrives and the file is renamed, but another program takes it before it is
  // opened again: said, and the download stops; the finished one is left alone
  {
    auto* r = new ManualReply("http://127.0.0.1:1/dl/?id=18");
    CHECK(addManual(f, r, "", "http://127.0.0.1:1/dl/?id=18"));
    const size_t before = g_closer->texts.size();
    {
      faultseam::FailImport<HANDLE, LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                            DWORD, HANDLE>
          opens("CreateFileW", L"Qt6Core.dll", INVALID_HANDLE_VALUE,
                ERROR_SHARING_VIOLATION,
                [](LPCWSTR name, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) {
                  return faultseam::nameHas(name, L"taken.7z.unfinished");
                });
      r->head(200, {{"Content-Disposition", "attachment; filename=\"taken.7z\""}});
      CHECK(opens.failed() > 0);
    }
    CHECK(g_closer->texts.size() > before &&
          g_closer->texts.back().contains("failed to re-open"));
    pump(500);
    CHECK(f.is("ren.7z", S::STATE_READY));
  }

  // a name too long for the file system: the download can't start, and leaves nothing
  auto* r2 = new ManualReply("http://127.0.0.1:1/files/long.7z");
  const size_t before = g_closer->texts.size();
  CHECK(!addManual(f, r2, QString(300, 'l') + ".7z"));
  CHECK(g_closer->texts.size() > before && g_closer->texts.back().contains("could not open"));

  // a download with an empty address that failed can't be resumed
  auto* r3 = new ManualReply("http://127.0.0.1:1/files/n.7z");
  MOBase::ModRepositoryFileInfo info("", 0, 0);
  info.repository = "Other";
  CHECK(f.dm->addDownload(r3, QStringList{""}, "n.7z", "", 0, 0, &info));
  r3->head(500);
  r3->finish(QNetworkReply::InternalServerError);
  CHECK(f.waitState("n.7z", S::STATE_ERROR));
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  f.dm->resumeDownload(f.find("n.7z"));
  CHECK(f.is("n.7z", S::STATE_PAUSED) && messages.size() == 1 &&
        messages.back().contains("No known download urls"));

  // what is left in the reply when it ends can't be written
  auto* r4 = new ManualReply("http://127.0.0.1:1/files/w.7z");
  r4->head(200, {{"Content-Length", "200000"}});
  CHECK(addManual(f, r4, "w.7z"));
  HANDLE lock = lockFile(f.path("w.7z.unfinished"), true);
  r4->push(blob(200000, 2), true);
  r4->finish();
  CHECK(waitFor([&] { return f.is("w.7z", S::STATE_PAUSED); }));
  unlockFile(lock);

  // the user says no to downloading a file again and the download is removed as it goes
  write(f.path("known.7z"), "an earlier file");
  f.dm->refreshList();
  auto* r6 = new ManualReply("http://127.0.0.1:1/files/known.7z");
  r6->head(200, {{"Content-Length", "10"}});
  r6->onFinishedConnected = [&] { f.dm->removeDownload(f.dm->numTotalDownloads() - 1, false); };
  g_closer->answers = {QMessageBox::No};
  const int total = f.dm->numTotalDownloads();
  CHECK(addManual(f, r6, "known.7z"));
  pump(100);
  CHECK(f.dm->numTotalDownloads() == total);

  // an allocation that fails while the list is made, a reply's progress or its data is handled
  bool fail = false;
  QObject::connect(f.dm.get(), &S::update, [&](int) {
    if (fail) {
      fail = false;
      throw std::bad_alloc();
    }
  });
  size_t seen = g_closer->texts.size();
  fail        = true;
  f.dm->refreshList();
  CHECK(g_closer->texts.size() > seen && g_closer->texts.back().contains("Memory allocation"));
  auto* r5 = new ManualReply("http://127.0.0.1:1/files/a.7z");
  r5->head(200, {{"Content-Length", "1000"}});
  CHECK(addManual(f, r5, "a.7z"));
  seen = g_closer->texts.size();
  fail = true;
  r5->push(blob(500, 3));
  CHECK(g_closer->texts.size() > seen && g_closer->texts.back().contains("progress"));
  fail           = false;
  r5->throwOnRead = true;
  seen            = g_closer->texts.size();
  r5->push(blob(100, 4));
  CHECK(g_closer->texts.size() > seen && g_closer->texts.back().contains("downloaded data"));
  r5->throwOnRead = false;
  r5->finish(QNetworkReply::OperationCanceledError);
}

// a file that is there already: asked, the answer is no, or yes and the file can't be opened
void testAgain()
{
  Fix f("dl-again");
  const QByteArray body = blob(60 * 1024, 13);
  f.server.routes["/again.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    QTimer::singleShot(700, s, [=] { FakeServer::file(s, r, body); });
  };
  const QString url = f.server.url("/again.7z");
  write(f.path("again.7z"), "an earlier file");
  f.dm->refreshList();

  // no: the download that was waiting for the server goes
  g_closer->answers = {QMessageBox::No};
  CHECK(f.dm->startDownloadURLs({url}) == -1);
  pump(900);
  CHECK(!QFile::exists(f.path("again.7z.unfinished")) && f.find("again.7z") >= 0);

  // Refresh while the duplicate question is open. An unrelated archive
  // appears on cancellation and disappears when we accept the next download.
  const auto unrelated = f.path("unrelated.7z");
  int refreshed = 0;
  const auto connection = QObject::connect(
      f.dm.get(), &S::stateChanged, [&](int, S::DownloadState state) {
        if (state == S::STATE_PAUSING && refreshed < 2) {
          if (++refreshed == 1) {
            write(unrelated, "unrelated");
          } else {
            CHECK(QFile::remove(unrelated));
          }
          f.dm->refreshList();
        }
      });
  g_closer->answers = {QMessageBox::No};
  CHECK(f.dm->startDownloadURLs({url}) == -1);
  CHECK(f.find("unrelated.7z") >= 0);
  g_closer->answers = {QMessageBox::Yes};
  const int second = f.dm->startDownloadURLs({url});
  QObject::disconnect(connection);
  CHECK(refreshed == 2);
  CHECK(second >= 0 && second == f.find("1_again.7z"));
  CHECK(f.find("again.7z") >= 0);
  CHECK(kit::read(f.path("again.7z")) == "an earlier file");
  CHECK(waitFor([&] { return f.stateOf("1_again.7z") == S::STATE_READY; }));
  CHECK(kit::read(f.path("1_again.7z")) == body);

  // yes, but the file with its new name is taken by another program as it is renamed
  HANDLE held = INVALID_HANDLE_VALUE;
  const QString target = QDir::toNativeSeparators(f.path("2_again.7z.unfinished"));
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, [&] {
    if (held == INVALID_HANDLE_VALUE) {
      held = ::CreateFileW(reinterpret_cast<LPCWSTR>(target.utf16()), GENERIC_READ | GENERIC_WRITE,
                           0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
  });
  poll.start(0);
  g_closer->answers = {QMessageBox::Yes};
  const size_t shown = g_closer->texts.size();
  f.dm->startDownloadURLs({url});
  poll.stop();
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(g_closer->texts.size() > shown && g_closer->texts.back().contains("failed to re-open"));
  pump(1200);
  if (held != INVALID_HANDLE_VALUE) {
    ::CloseHandle(held);
  }
}

// a file another program holds can't be deleted: Windows asks (the test closes its window, as
// the user cancelling would), the download stays and the user is told
void testRemovalFailure()
{
  Fix f("dl-removal");
  std::atomic<bool> stop{false};
  std::atomic<int> closedWindows{0};
  std::thread closer([&] {
    while (!stop) {
      ::EnumWindows(
          [](HWND hwnd, LPARAM param) -> BOOL {
            DWORD pid = 0;
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (pid == ::GetCurrentProcessId() && ::IsWindowVisible(hwnd)) {
              wchar_t name[64] = {};
              ::GetClassNameW(hwnd, name, 64);
              if (std::wcscmp(name, L"OperationStatusWindow") == 0) {
                ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                ++*reinterpret_cast<std::atomic<int>*>(param);
              }
            }
            return TRUE;
          },
          reinterpret_cast<LPARAM>(&closedWindows));
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });

  for (const char* name : {"held1.7z", "held2.7z", "held3.7z"}) {
    write(f.path(name), "held");
    DownloadLogic::MetaFields fields;
    fields.repository = "Other";
    fields.state      = S::STATE_READY;
    DownloadLogic::writeMeta(f.path(name) + ".meta", fields);
  }
  f.dm->refreshList();
  const size_t shown = g_closer->texts.size();

  // the file is held: it stays listed and the user is told
  HANDLE h1 = lockFile(f.path("held1.7z"), false);
  CHECK(h1 != INVALID_HANDLE_VALUE);
  f.dm->removeDownload(f.find("held1.7z"), true);
  unlockFile(h1);
  CHECK(QFile::exists(f.path("held1.7z")) && f.stateOf("held1.7z") == S::STATE_READY);
  CHECK(g_closer->texts.size() > shown && g_closer->texts.back().contains("not deleted"));

  // the same for several at once
  HANDLE h2 = lockFile(f.path("held2.7z"), false);
  const size_t shown2 = g_closer->texts.size();
  f.dm->removeDownloads({f.path("held2.7z")}, true);
  unlockFile(h2);
  CHECK(QFile::exists(f.path("held2.7z")));
  CHECK(g_closer->texts.size() > shown2 && g_closer->texts.back().contains("not deleted"));

  // its .meta held: the file goes, the .meta is left, said in the log
  HANDLE h3 = lockFile(f.path("held3.7z.meta"), false);
  f.dm->removeDownload(f.find("held3.7z"), true);
  unlockFile(h3);
  CHECK(!QFile::exists(f.path("held3.7z")) && QFile::exists(f.path("held3.7z.meta")));
  CHECK(kit::logHas("failed to delete meta file"));

  stop = true;
  closer.join();
  CHECK(closedWindows > 0);
}

// a download of Nexus, from the link to the file: every answer of Nexus, one by one
void testNexusLink()
{
  Fix f("dl-nexus");
  FakeGame witcher("Witcher3", "witcher3", "The Witcher 3");
  f.host.games["witcher3"] = &witcher;  // a plugin there is, not the managed game's
  f.host.serverList.add(ServerInfo("CDN", false, QDate::currentDate(), 2, {}));
  f.host.serverList.add(ServerInfo("Other", true, QDate::currentDate(), 1, {}));
  const QByteArray body = blob(400 * 1024, 4);
  f.server.routes["/cdn/mod.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::dribble(s, r, body, 40 * 1024, 40);
  };

  // a collection link goes to the collection window
  f.dm->addNXMDownload("nxm://skyrimspecialedition/collections/abc/revisions/3");
  CHECK(f.host.collections.size() == 1 && f.host.requests.empty());

  // a link for another game: the manager says so, with the names people know
  g_closer->answers = {QMessageBox::Ok, QMessageBox::Ok};
  const size_t shown = g_closer->texts.size();
  f.dm->addNXMDownload("nxm://witcher3/mods/1/files/2?key=k&expires=1&user_id=1");
  CHECK(g_closer->texts.size() == shown + 1 && g_closer->texts.back().contains("The Witcher 3") &&
        g_closer->texts.back().contains("Skyrim Special Edition"));
  f.dm->addNXMDownload("nxm://elsewhere/mods/1/files/2");
  CHECK(g_closer->texts.size() == shown + 2 && g_closer->texts.back().contains("elsewhere"));
  CHECK(f.host.requests.empty() && f.dm->numPendingDownloads() == 0);

  // the link of the game: queued, and asked about
  const QString link = "nxm://skyrimspecialedition/mods/12/files/34?key=KEY&expires=99&user_id=5";
  f.dm->addNXMDownload(link);
  CHECK(f.host.announced.size() == 1 && f.dm->numPendingDownloads() == 1);
  const auto* info = f.host.find("fileinfo");
  CHECK(info != nullptr && info->game == "SkyrimSE" && info->modID == 12 && info->fileID == 34);
  CHECK(f.dm->getPendingDownload(0) == std::make_tuple(QString("SkyrimSE"), 12, 34));
  const FakeHost::Request fileInfo = *info;

  // twice: already queued
  g_closer->answers = {QMessageBox::Ok};
  const size_t queued = g_closer->texts.size();
  f.dm->addNXMDownload(link, false);
  CHECK(g_closer->texts.size() == queued + 1 && f.dm->numPendingDownloads() == 1);
  CHECK(f.host.announced.size() == 1);

  // an answer nobody asked for is dropped
  f.dm->nxmFileInfoAvailable("SkyrimSE", 12, 34, fileInfo.userData, QVariantMap{}, 4242);
  CHECK(f.host.find("url") == nullptr);

  // the file's information, then its links
  f.dm->nxmFileInfoAvailable("skyrimspecialedition", 12, 34, fileInfo.userData,
                             fileMap("mod-12.7z", "The Mod", 34, 1, "1.5"), fileInfo.id);
  const auto* urlRequest = f.host.find("url");
  CHECK(urlRequest != nullptr && urlRequest->game == "SkyrimSE");
  const FakeHost::Request urls = *urlRequest;
  f.dm->nxmDownloadURLsAvailable(
      "skyrimspecialedition", 12, 34, urls.userData,
      QVariantList{serverMap("Other", "https://other.test/cdn/mod.7z"),
                   serverMap("CDN", "https://cdn.test/cdn/mod.7z"),
                   serverMap("Plain", "http://plain.test/cdn/mod.7z")},
      urls.id);
  CHECK(f.dm->numPendingDownloads() == 0);
  CHECK(waitFor([&] { return f.stateOf("mod-12.7z") == S::STATE_DOWNLOADING; }));
  // the preferred server first
  CHECK(!f.host.requestedUrls.empty() && f.host.requestedUrls.back().host() == "cdn.test");

  // while it comes: the same link again says it has started
  g_closer->answers = {QMessageBox::Ok};
  const size_t started = g_closer->texts.size();
  f.dm->addNXMDownload(link, false);
  CHECK(g_closer->texts.size() == started + 1);

  // The same mod/file pair in another supported game is a separate link.
  FakeGame oldSkyrim("Skyrim", "skyrim", "Skyrim");
  f.host.addGame(&oldSkyrim);
  f.dm->addNXMDownload("nxm://skyrim/mods/12/files/34", false);
  CHECK(f.dm->numPendingDownloads() == 1);
  const auto otherGame = f.host.last("fileinfo");
  CHECK(otherGame.game == "Skyrim");
  if (otherGame.game == "Skyrim") {
    f.dm->removePendingDownload(std::make_tuple(QString("Skyrim"), 12, 34));
    f.dm->nxmFileInfoAvailable("skyrim", 12, 34, otherGame.userData, QVariantMap{}, otherGame.id);
  }

  // and asking about it, visiting its page: not before it has its file
  const int running = f.find("mod-12.7z");
  f.dm->queryInfo(running);
  f.dm->queryInfoMd5(running);
  f.dm->visitOnNexus(running);
  CHECK(f.host.openedUrls.empty() && f.is("mod-12.7z", S::STATE_DOWNLOADING));

  // and answers for it: it is still running, nothing starts twice
  f.dm->addNXMDownload(link, false);
  g_closer->answers = {};
  pump(100);
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  CHECK(f.waitState("mod-12.7z", S::STATE_FETCHINGMODINFO));
  const auto* description = f.host.find("description");
  CHECK(description != nullptr && description->game == "SkyrimSE" && description->modID == 12);
  const FakeHost::Request desc = *description;
  f.dm->nxmDescriptionAvailable("SkyrimSE", 12, desc.userData,
                                QVariantMap{{"name", " The &amp; Mod "}, {"category_id", 5}}, 4243);
  CHECK(f.is("mod-12.7z", S::STATE_FETCHINGMODINFO));
  f.dm->nxmDescriptionAvailable("SkyrimSE", 12, desc.userData,
                                QVariantMap{{"name", " The &amp; Mod "}, {"category_id", 5}},
                                desc.id);
  CHECK(waitFor([&] { return QFile::exists(f.path("mod-12.7z.meta")); }));
  CHECK(waitFor([&] {
    const auto m = DownloadLogic::readMeta(f.path("mod-12.7z"));
    return m.modName == "The & Mod" && m.modID == 12 && m.fileID == 34;
  }));
  CHECK(waitFor([&] { return f.find("mod-12.7z") >= 0 && f.stateOf("mod-12.7z") == S::STATE_READY; }));
  const int i = f.find("mod-12.7z");
  CHECK(f.dm->getModID(i) == 12 && f.dm->getGameName(i) == "SkyrimSE");
  CHECK(f.dm->getDisplayGameName(i) == "Skyrim Special Edition (game)");
  CHECK(f.dm->getFileInfo(i)->fileID == 34 && f.dm->getFileInfo(i)->repository == "Nexus");
  CHECK(f.dm->getDisplayName(i).contains("The Mod"));
  CHECK(!f.dm->isInfoIncomplete(i));
  CHECK(kit::read(f.path("mod-12.7z")) == body);

  // the answers of failed requests: a refused link, Nexus' own words, the rest
  auto pending = [&](int mod, int file) {
    f.dm->addNXMDownload(QString("nxm://skyrimspecialedition/mods/%1/files/%2").arg(mod).arg(file),
                         false);
    return f.host.last("fileinfo");
  };
  messages.clear();
  auto r = pending(20, 1);
  f.dm->nxmRequestFailed("SkyrimSE", 20, 1, r.userData, r.id, 403, "forbidden?key=1");
  CHECK(messages.size() == 1 && messages.back().contains("refused") && f.dm->numPendingDownloads() == 0);
  r = pending(21, 1);
  f.dm->nxmRequestFailed("SkyrimSE", 21, 1, r.userData, r.id,
                         QNetworkReply::ContentOperationNotPermittedError, "Premium only");
  CHECK(messages.size() == 2 && messages.back() == "Premium only");
  r = pending(22, 1);
  f.dm->nxmRequestFailed("SkyrimSE", 22, 1, r.userData, r.id, 500, "broken?key=1");
  CHECK(messages.size() == 3 && messages.back().contains("broken") && !messages.back().contains("key"));
  f.dm->nxmRequestFailed("SkyrimSE", 22, 1, r.userData, 9999, 500, "unknown request");
  CHECK(messages.size() == 3);

  // a pending download removed before Nexus answered: nothing starts
  r = pending(23, 1);
  f.dm->removePendingDownload(std::make_tuple(QString("SkyrimSE"), 23, 1));
  f.dm->nxmFileInfoAvailable("SkyrimSE", 23, 1, r.userData, fileMap("x.7z", "X", 1), r.id);
  CHECK(f.host.last("url").modID != 23);
  r = pending(24, 1);
  f.dm->nxmFileInfoAvailable("SkyrimSE", 24, 1, r.userData, fileMap("x24.7z", "X", 1), r.id);
  const FakeHost::Request u24 = f.host.last("url");
  f.dm->removePendingDownload(std::make_tuple(QString("SkyrimSE"), 24, 1));
  f.dm->nxmDownloadURLsAvailable("SkyrimSE", 24, 1, u24.userData,
                                 QVariantList{serverMap("CDN", "https://cdn.test/cdn/mod.7z")}, u24.id);
  CHECK(f.dm->numPendingDownloads() == 0 && f.stateOf("x24.7z") == -1);

  // no server, no usable link
  r = pending(25, 1);
  f.dm->nxmFileInfoAvailable("SkyrimSE", 25, 1, r.userData, fileMap("x25.7z", "X", 1), r.id);
  FakeHost::Request u = f.host.last("url");
  messages.clear();
  f.dm->nxmDownloadURLsAvailable("SkyrimSE", 25, 1, u.userData, QVariantList{}, u.id);
  CHECK(messages.size() == 1 && messages.back().contains("No download server") &&
        f.dm->numPendingDownloads() == 0);
  r = pending(26, 1);
  f.dm->nxmFileInfoAvailable("SkyrimSE", 26, 1, r.userData, fileMap("x26.7z", "X", 1), r.id);
  u = f.host.last("url");
  f.dm->nxmDownloadURLsAvailable("SkyrimSE", 26, 1, u.userData,
                                 QVariantList{serverMap("P", "http://plain.test/x.7z")}, u.id);
  CHECK(messages.size() == 2 && messages.back().contains("no usable download link") &&
        f.dm->numPendingDownloads() == 0);

  // startDownloadNexusFile: a link of the managed game
  const int before = f.dm->numTotalDownloads();
  CHECK(f.dm->startDownloadNexusFile(30, 31) == before);
  CHECK(f.host.last("fileinfo").modID == 30 && f.host.announced.size() == 1);
}

// the answers of the Nexus' calls that follow a download of a file that Nexus knows
// only by its mod: description, then the files of the mod
void testNexusInfo()
{
  Fix f("dl-info");
  const QByteArray body = blob(30 * 1024, 5);
  f.server.routes["/m/b.7z"] = [=](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  // a download with its mod but not its file: the files of the mod say which it is
  CHECK(f.start(f.server.url("/m/b.7z"), "b.7z", "Nexus", 40, 0, "SkyrimSE"));
  CHECK(f.waitState("b.7z", S::STATE_FETCHINGMODINFO));
  auto d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 40, d.userData, QVariantMap{{"name", "B mod"}}, d.id);
  CHECK(f.waitState("b.7z", S::STATE_FETCHINGFILEINFO));
  auto files = f.host.last("files");
  QVariantList list{QVariant(fileMap("other.7z", "Other", 2)), QVariant(fileMap("b.7z", "B", 3))};
  f.dm->nxmFilesAvailable("SkyrimSE", 40, files.userData, QVariantMap{{"files", list}}, files.id);
  CHECK(waitFor([&] { return f.stateOf("b.7z") == S::STATE_READY; }));
  CHECK(waitFor([&] { return DownloadLogic::readMeta(f.path("b.7z")).fileID == 3; }));
  CHECK(DownloadLogic::readMeta(f.path("b.7z")).name == "B");

  // not among them, and not asked for: it goes on without
  CHECK(f.start(f.server.url("/m/b.7z"), "c.7z", "Nexus", 41, 0, "SkyrimSE"));
  CHECK(f.waitState("c.7z", S::STATE_FETCHINGMODINFO));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 41, d.userData, QVariantMap{{"name", "C mod"}}, d.id);
  files = f.host.last("files");
  f.dm->nxmFilesAvailable("SkyrimSE", 41, files.userData, QVariantMap{{"files", list}}, files.id);
  CHECK(waitFor([&] { return f.stateOf("c.7z") == S::STATE_READY; }));

  // an answer for a download that is gone
  f.dm->nxmDescriptionAvailable("SkyrimSE", 41, 987654, QVariantMap{}, 4444);
  f.dm->nxmFilesAvailable("SkyrimSE", 41, 987654, QVariantMap{}, 4445);
  f.dm->nxmFileInfoFromMd5Available("SkyrimSE", 987654, QVariantList{}, 4446);

  // asking again about a file that is listed, whose files don't hold it: the user chooses
  nexusFile(f, "r1.7z", 41, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("r1.7z"));
  CHECK(f.waitState("r1.7z", S::STATE_FETCHINGMODINFO));
  d = f.host.last("description");
  CHECK(d.modID == 41 && d.game == "SkyrimSE");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 41, d.userData, QVariantMap{{"name", "R mod"}}, d.id);
  CHECK(f.waitState("r1.7z", S::STATE_FETCHINGFILEINFO));
  files = f.host.last("files");
  f.host.chooseAnswers = {QVariant(fileMap("other.7z", "Other", 2, 2, "2.0"))};
  f.dm->nxmFilesAvailable("SkyrimSE", 41, files.userData, QVariantMap{{"files", list}}, files.id);
  CHECK(f.host.asked.size() == 1 && f.host.offered.back().size() == 2);
  CHECK(waitFor([&] { return f.stateOf("r1.7z") == S::STATE_READY; }));
  CHECK(f.dm->getFileInfo(f.find("r1.7z"))->fileID == 2);

  // nothing chosen
  nexusFile(f, "r2.7z", 41, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("r2.7z"));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 41, d.userData, QVariantMap{{"name", "R mod"}}, d.id);
  files = f.host.last("files");
  messages.clear();
  f.host.chooseAnswers = {std::nullopt};
  f.dm->nxmFilesAvailable("SkyrimSE", 41, files.userData, QVariantMap{{"files", list}}, files.id);
  note("nothing chosen", messages);
  CHECK(messages.size() == 1 && messages.back().contains("No matching file"));

  // no file at all
  nexusFile(f, "r3.7z", 41, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("r3.7z"));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 41, d.userData, QVariantMap{{"name", "R mod"}}, d.id);
  files = f.host.last("files");
  messages.clear();
  f.dm->nxmFilesAvailable("SkyrimSE", 41, files.userData, QVariantMap{{"files", QVariantList{}}}, files.id);
  note("no file", messages);
  CHECK(messages.size() == 1 && messages.back().contains("No matching file"));

  // one that matches
  nexusFile(f, "b.7z", 40, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("b.7z"));
  d = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 40, d.userData, QVariantMap{{"name", "B mod"}}, d.id);
  files = f.host.last("files");
  messages.clear();
  f.dm->nxmFilesAvailable("SkyrimSE", 40, files.userData, QVariantMap{{"files", list}}, files.id);
  note("updated", messages);
  CHECK(messages.size() == 1 && messages.back() == "Information updated");

  // its request failed: gone before its information was asked for, or after
  nexusFile(f, "r4.7z", 42, 0, "SkyrimSE");
  f.dm->queryInfo(f.find("r4.7z"));
  d = f.host.last("description");
  f.dm->nxmRequestFailed("SkyrimSE", 42, 0, d.userData, d.id, 500, "down");
  CHECK(f.stateOf("r4.7z") == S::STATE_READY);
  f.dm->queryInfo(f.find("r4.7z"));
  d = f.host.last("description");
  f.dm->nxmRequestFailed("SkyrimSE", 43, 0, d.userData, d.id, 500, "another mod's");
  CHECK(f.stateOf("r4.7z") == S::STATE_FETCHINGMODINFO);
}

// Installed and uninstalled rows temporarily enter fetching states for a
// manual lookup. Completing, failing or cancelling that lookup is not a
// new download, and must not reset which rows "hide installed" selects.
void testQueryState()
{
  Fix f("dl-requery");
  const auto path = f.path("ui.7z");
  nexusFile(f, "ui.7z", 64532, 7, "SkyrimSE");
  int completed = 0;
  f.dm->onDownloadComplete([&](int) { ++completed; });
  f.dm->markInstalled(f.find("ui.7z"));
  const auto query = [&] {
    f.dm->queryInfo(f.find("ui.7z"));
    return f.host.last("description");
  };
  auto d = query();
  const QVariantMap full{{"name", "Oxygen Meter 2"}, {"category_id", 42}};
  f.dm->nxmDescriptionAvailable("SkyrimSE", 64532, d.userData, full, d.id);
  CHECK(f.stateOf("ui.7z") == S::STATE_INSTALLED);
  CHECK(DownloadLogic::readMeta(path).installed);
  d = query();
  f.dm->nxmDescriptionAvailable("SkyrimSE", 64532, d.userData, QVariantMap{}, d.id);
  CHECK(DownloadLogic::readMeta(path).category == 42);
  CHECK(DownloadLogic::readMeta(path).modName == "Oxygen Meter 2");
  f.dm->refreshList();
  CHECK(f.stateOf("ui.7z") == S::STATE_INSTALLED);

  f.dm->markUninstalled(f.find("ui.7z"));
  d = query();
  f.dm->nxmRequestFailed("SkyrimSE", 64532, 0, d.userData, d.id, 500, "down");
  CHECK(f.stateOf("ui.7z") == S::STATE_UNINSTALLED);
  CHECK(DownloadLogic::readMeta(path).uninstalled);
  d = query();
  f.dm->pauseDownload(f.find("ui.7z"));
  f.dm->nxmDescriptionAvailable("SkyrimSE", 64532, d.userData, QVariantMap{{"category_id", 3}}, d.id);
  CHECK(DownloadLogic::readMeta(path).category == 42);
  CHECK(f.stateOf("ui.7z") == S::STATE_UNINSTALLED);

  f.dm->queryInfoMd5(f.find("ui.7z"));
  auto m = f.host.last("md5");
  QVariantMap file{{"file_id", 7}, {"description", "known"}, {"category_id", 1}};
  QVariantMap mod{{"mod_id", 64532}, {"name", "Oxygen Meter 2"}};
  f.dm->nxmFileInfoFromMd5Available("skyrimspecialedition", m.userData,
      QVariantList{QVariantMap{{"file_details", file}, {"mod", mod}}}, m.id);
  CHECK(DownloadLogic::readMeta(path).category == 42);
  CHECK(DownloadLogic::readMeta(path).fileCategory == 1);
  CHECK(f.stateOf("ui.7z") == S::STATE_UNINSTALLED);
  // Falling back to a name lookup and cancelling the prompt restores the old state too.
  nexusFile(f, "unknown.7z", 0, 0, "SkyrimSE");
  f.dm->markInstalled(f.find("unknown.7z"));
  f.dm->queryInfoMd5(f.find("unknown.7z"));
  m = f.host.last("md5");
  f.host.modIDFromName = -1;
  f.host.modIDAnswers = {std::nullopt};
  f.dm->nxmFileInfoFromMd5Available("SkyrimSE", m.userData, QVariantList{}, m.id);
  CHECK(f.stateOf("unknown.7z") == S::STATE_INSTALLED);
  CHECK(completed == 0);
}

// the MD5 search and the questions of queryInfo
void testQueries()
{
  Fix f("dl-queries");
  write(f.path("o.7z"), "other site");
  DownloadLogic::MetaFields fields;
  fields.repository = "Other";
  fields.state      = S::STATE_READY;
  DownloadLogic::writeMeta(f.path("o.7z.meta"), fields);
  nexusFile(f, "q.7z", 0, 0, "", "queried archive");
  CHECK(f.stateOf("q.7z") == S::STATE_READY && f.stateOf("o.7z") == S::STATE_READY);
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  // not Nexus, bad index: nothing to ask
  f.dm->queryInfo(f.find("o.7z"));
  f.dm->queryInfoMd5(f.find("o.7z"));
  f.dm->visitOnNexus(f.find("o.7z"));
  g_closer->answers = {QMessageBox::Ok, QMessageBox::Ok, QMessageBox::Ok};
  f.dm->queryInfo(99);
  f.dm->queryInfoMd5(99);
  f.dm->visitOnNexus(99);
  CHECK(f.host.requests.empty());

  // the mod id by the user, who says no first, then the games: two to choose from
  f.host.modIDFromName = -1;
  f.host.modIDAnswers  = {std::nullopt, 55};
  f.dm->queryInfo(f.find("q.7z"));
  CHECK(f.host.requests.empty() && f.stateOf("q.7z") == S::STATE_READY);
  f.host.choices       = {{"SkyrimSE", "Skyrim Special Edition"}, {"Fallout4", "Fallout 4"}};
  f.host.chooseAnswers = {QVariant("Fallout4")};
  f.dm->queryInfo(f.find("q.7z"));
  CHECK(f.stateOf("q.7z") == S::STATE_FETCHINGMODINFO);
  auto d = f.host.last("description");
  CHECK(d.game == "Fallout4" && d.modID == 55 && f.host.asked.back().contains("q.7z"));
  f.dm->nxmRequestFailed("Fallout4", 55, 0, d.userData, d.id, 500, "x");
  CHECK(f.stateOf("q.7z") == S::STATE_READY);

  // the game not chosen: the managed game's
  nexusFile(f, "q2.7z", 56, 0, "");
  f.host.chooseAnswers = {std::nullopt};
  f.dm->queryInfo(f.find("q2.7z"));
  d = f.host.last("description");
  CHECK(d.game == "SkyrimSE" && f.stateOf("q2.7z") == S::STATE_FETCHINGMODINFO);
  // one game only: no question
  nexusFile(f, "q3.7z", 57, 0, "");
  f.host.choices = {{"SkyrimSE", "Skyrim Special Edition"}};
  const size_t asked = f.host.asked.size();
  f.dm->queryInfo(f.find("q3.7z"));
  CHECK(f.host.asked.size() == asked && f.host.last("description").game == "SkyrimSE");

  // the MD5 of the file is searched for in the games, one after another
  nexusFile(f, "m1.7z", 0, 0, "SkyrimSE", "md5 archive");
  f.dm->queryInfoMd5(f.find("m1.7z"));
  CHECK(f.stateOf("m1.7z") == S::STATE_FETCHINGMODINFO_MD5);
  auto m = f.host.last("md5");
  CHECK(m.game == "SkyrimSE" && m.hash == QCryptographicHash::hash("md5 archive", QCryptographicHash::Md5));
  f.dm->nxmRequestFailed("SkyrimSE", 0, 0, m.userData, m.id, 404, "none");
  m = f.host.last("md5");
  CHECK(m.game == "Skyrim" && f.stateOf("m1.7z") == S::STATE_FETCHINGMODINFO_MD5);
  // out of games: by name, the user asked (and not answering)
  f.host.modIDAnswers = {std::nullopt};
  f.dm->nxmRequestFailed("Skyrim", 0, 0, m.userData, m.id, 404, "none");
  CHECK(f.stateOf("m1.7z") == S::STATE_READY);

  // a result: the file and its mod, its description still to ask for
  nexusFile(f, "m2.7z", 0, 0, "SkyrimSE", "m2");
  f.dm->queryInfoMd5(f.find("m2.7z"));
  m = f.host.last("md5");
  QVariantMap details{{"file_name", "m2.7z"}, {"name", "Q"}, {"file_id", 77}, {"version", "2.0"}, {"category_id", 1}};
  QVariantMap mod{{"mod_id", 70}, {"name", "Q mod"}, {"category_id", 4}};
  f.dm->nxmFileInfoFromMd5Available("skyrimspecialedition", m.userData,
                                    QVariantList{QVariantMap{{"file_details", details}, {"mod", mod}}}, m.id);
  CHECK(f.stateOf("m2.7z") == S::STATE_FETCHINGFILEINFO);
  auto files = f.host.last("files");
  CHECK(files.modID == 70);
  f.dm->nxmFilesAvailable("SkyrimSE", 70, files.userData,
                          QVariantMap{{"files", QVariantList{QVariant(fileMap("m2.7z", "Q", 77))}}}, files.id);
  CHECK(waitFor([&] { return f.stateOf("m2.7z") == S::STATE_READY; }));
  // with its description: done
  nexusFile(f, "m3.7z", 0, 0, "SkyrimSE", "m3");
  f.dm->queryInfoMd5(f.find("m3.7z"));
  m = f.host.last("md5");
  details["file_name"]   = "m3.7z";
  details["description"] = "described";
  f.dm->nxmFileInfoFromMd5Available("SkyrimSE", m.userData,
                                    QVariantList{QVariantMap{{"file_details", details}, {"mod", mod}}}, m.id);
  CHECK(waitFor([&] { return f.stateOf("m3.7z") == S::STATE_READY; }));
  CHECK(f.dm->getFileInfo(f.find("m3.7z"))->modID == 70);
  // no result usable: by name
  nexusFile(f, "m4.7z", 0, 0, "SkyrimSE", "m4");
  f.dm->queryInfoMd5(f.find("m4.7z"));
  m = f.host.last("md5");
  f.host.modIDAnswers = {std::nullopt};
  f.dm->nxmFileInfoFromMd5Available("SkyrimSE", m.userData, QVariantList{}, m.id);
  CHECK(f.stateOf("m4.7z") == S::STATE_READY);

  // a file that isn't there any more, or can't be read
  nexusFile(f, "m5.7z", 0, 0, "SkyrimSE", "m5");
  const int gone = f.find("m5.7z");
  QFile::remove(f.path("m5.7z"));
  const size_t before = f.host.requests.size();
  f.dm->queryInfoMd5(gone);
  CHECK(f.host.requests.size() == before);
  nexusFile(f, "m6.7z", 0, 0, "SkyrimSE", "m6");
  HANDLE shut = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(f.path("m6.7z")).utf16()),
                              GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  f.dm->queryInfoMd5(f.find("m6.7z"));
  CHECK(f.host.requests.size() == before);
  ::CloseHandle(shut);

  // a big file: read in steps, the answer is the hash of all of it
  nexusFile(f, "big.7z", 0, 0, "SkyrimSE", blob(25 * 1024 * 1024, 3));
  f.dm->queryInfoMd5(f.find("big.7z"));
  m = f.host.last("md5");
  CHECK(m.hash == QCryptographicHash::hash(blob(25 * 1024 * 1024, 3), QCryptographicHash::Md5));
}

// opening, exploring and visiting Nexus
void testOpening()
{
  Fix f("dl-open");
  write(f.path("v.7z"), "v");
  DownloadLogic::MetaFields fields;
  fields.repository = "Nexus";
  fields.modID      = 9;
  fields.gameName   = "SkyrimSE";
  fields.state      = S::STATE_READY;
  DownloadLogic::writeMeta(f.path("v.7z.meta"), fields);
  write(f.path("n.7z"), "n");
  fields.modID = 0;
  DownloadLogic::writeMeta(f.path("n.7z.meta"), fields);
  write(f.path("p.7z.unfinished"), "partial");
  write(f.path("x.7z"), "x");
  QFile::remove(f.path("x.7z.meta"));
  f.dm->refreshList();
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  f.dm->visitOnNexus(f.find("v.7z"));
  CHECK(f.host.openedUrls.size() == 1 && f.host.openedUrls[0].toString().contains("/mods/9"));
  f.dm->visitOnNexus(f.find("n.7z"));
  CHECK(messages.size() == 1 && messages[0].contains("unknown"));
  f.dm->visitOnNexus(f.find("p.7z"));
  CHECK(f.host.openedUrls.size() == 1);

  f.dm->openFile(f.find("v.7z"));
  CHECK(f.host.opened.size() == 1 && f.host.opened[0] == f.path("v.7z"));
  f.dm->openFile(f.find("p.7z"));
  CHECK(f.host.explored.size() == 1 && f.host.explored[0] == f.dir);

  f.dm->openMetaFile(f.find("v.7z"));
  CHECK(f.host.opened.back() == f.path("v.7z") + ".meta");
  f.dm->openMetaFile(f.find("x.7z"));
  CHECK(QFile::exists(f.path("x.7z.meta")));
  f.dm->openMetaFile(f.find("p.7z"));
  f.dm->openMetaFile(-1);

  f.dm->openInDownloadsFolder(f.find("v.7z"));
  CHECK(f.host.explored.back() == f.path("v.7z"));
  f.dm->openInDownloadsFolder(f.find("p.7z"));
  CHECK(f.host.explored.back().endsWith("p.7z.unfinished"));
  QFile::remove(f.path("p.7z.unfinished"));
  f.dm->openInDownloadsFolder(f.find("p.7z"));
  CHECK(f.host.explored.back() == f.dir);

  g_closer->answers = {QMessageBox::Ok, QMessageBox::Ok, QMessageBox::Ok, QMessageBox::Ok};
  f.dm->openFile(77);
  f.dm->openInDownloadsFolder(77);
  f.dm->pauseDownload(77);
  f.dm->resumeDownload(77);
  f.dm->cancelDownload(77);
  f.dm->removeDownload(77, false);
  CHECK(g_closer->texts.back().contains("invalid"));
}

// pausing, resuming from what is there (ranges), canceling
void testPauseResume()
{
  Fix f("dl-pause");
  const QByteArray body = blob(600 * 1024, 6);
  auto slow = [&](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::dribble(s, r, body, 30 * 1024, 40);
  };
  f.server.routes["/p.7z"] = slow;
  f.server.routes["/c.7z"] = slow;
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  std::vector<int> paused, failed;
  f.dm->onDownloadPaused([&](int i) { paused.push_back(i); });
  f.dm->onDownloadFailed([&](int i) { failed.push_back(i); });

  CHECK(f.start(f.server.url("/p.7z"), "p.7z"));
  CHECK(waitFor([&] { return QFileInfo(f.path("p.7z.unfinished")).size() > 100 * 1024; }));
  CHECK(f.dm->downloadsInProgress() && f.dm->downloadsInProgressNoPause());
  // one that is coming can't be removed
  f.dm->removeDownload(f.find("p.7z"), true);
  CHECK(kit::logHas("tried to remove active download") && f.is("p.7z", S::STATE_DOWNLOADING));
  CHECK(f.dm->getDisplayName(f.find("p.7z")) == f.dm->getDisplayName(f.find("p.7z")));
  f.dm->pauseDownload(f.find("p.7z"));
  CHECK(f.waitState("p.7z", S::STATE_PAUSED));
  CHECK(!paused.empty());
  const qint64 part = QFileInfo(f.path("p.7z.unfinished")).size();
  CHECK(part > 0 && part < body.size());
  CHECK(DownloadLogic::readMeta(f.path("p.7z.unfinished")).paused);
  CHECK(f.dm->downloadsInProgress() && !f.dm->downloadsInProgressNoPause());
  f.dm->pauseDownload(f.find("p.7z"));  // already paused
  CHECK(f.is("p.7z", S::STATE_PAUSED));

  f.dm->resumeDownload(f.find("p.7z"));
  CHECK(f.waitState("p.7z", S::STATE_READY));
  CHECK(kit::read(f.path("p.7z")) == body);
  const HttpRequest* resumed = f.server.last("/p.7z");
  CHECK(resumed != nullptr && resumed->rangeStart() == part);
  CHECK(resumed->headers.value("user-agent") == "dltest-agent");

  // canceled while it comes: the row, the file and its .meta go
  CHECK(f.start(f.server.url("/c.7z"), "c.7z"));
  CHECK(waitFor([&] { return QFileInfo(f.path("c.7z.unfinished")).size() > 60 * 1024; }));
  f.dm->cancelDownload(f.find("c.7z"));
  CHECK(waitFor([&] { return f.find("c.7z") < 0; }));
  CHECK(waitFor([&] { return !QFile::exists(f.path("c.7z.unfinished")); }));
  CHECK(!QFile::exists(f.path("c.7z.unfinished.meta")) && !QFile::exists(f.path("c.7z.meta")));
  CHECK(!failed.empty());
  f.dm->cancelDownload(f.find("p.7z"));  // done: nothing to cancel
  f.dm->pauseDownload(f.find("p.7z"));

  // pausing a download that only waits for Nexus' answers: it is ready as it is
  CHECK(f.start(f.server.url("/p.7z"), "n.7z", "Nexus", 3, 4, "SkyrimSE"));
  CHECK(f.waitState("n.7z", S::STATE_FETCHINGMODINFO));
  f.dm->pauseDownload(f.find("n.7z"));
  CHECK(f.is("n.7z", S::STATE_READY));
}

// replies the manager doesn't take as the file: a server that ignores the range, refuses
// it, answers a page; a link Nexus refuses; pages on the first request
void testBadReplies()
{
  Fix f("dl-bad");
  const QByteArray body = blob(400 * 1024, 8);
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });

  // the server ignores the range and sends everything again
  f.server.routes["/whole.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    HttpRequest plain = r;
    plain.headers.remove("range");
    FakeServer::dribble(s, plain, body, 30 * 1024, 40);
  };
  CHECK(f.start(f.server.url("/whole.7z"), "whole.7z"));
  CHECK(waitFor([&] { return QFileInfo(f.path("whole.7z.unfinished")).size() > 100 * 1024; }));
  f.dm->pauseDownload(f.find("whole.7z"));
  CHECK(f.waitState("whole.7z", S::STATE_PAUSED));
  f.dm->resumeDownload(f.find("whole.7z"));
  CHECK(f.waitState("whole.7z", S::STATE_READY));
  CHECK(kit::read(f.path("whole.7z")) == body);

  // the server refuses the range (416): the retry starts over
  int hits416 = 0;
  f.server.routes["/r416.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    if (++hits416 == 2) {
      FakeServer::send(s, 416, "", {{"Content-Range", "bytes */409600"}});
    } else {
      FakeServer::dribble(s, r, body, 30 * 1024, 40);
    }
  };
  CHECK(f.start(f.server.url("/r416.7z"), "r416.7z"));
  CHECK(waitFor([&] { return QFileInfo(f.path("r416.7z.unfinished")).size() > 100 * 1024; }));
  f.dm->pauseDownload(f.find("r416.7z"));
  CHECK(f.waitState("r416.7z", S::STATE_PAUSED));
  f.dm->resumeDownload(f.find("r416.7z"));
  CHECK(f.waitState("r416.7z", S::STATE_READY, 30000));
  CHECK(kit::read(f.path("r416.7z")) == body);

  // a page where the rest of the file should come: paused, told
  int pages = 0;
  f.server.routes["/page.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    if (++pages == 2) {
      FakeServer::send(s, 200, "<html>log in first</html>", {{"Content-Type", "text/html"}});
    } else {
      FakeServer::dribble(s, r, body, 30 * 1024, 40);
    }
  };
  CHECK(f.start(f.server.url("/page.7z"), "page.7z"));
  CHECK(waitFor([&] { return QFileInfo(f.path("page.7z.unfinished")).size() > 100 * 1024; }));
  f.dm->pauseDownload(f.find("page.7z"));
  CHECK(f.waitState("page.7z", S::STATE_PAUSED));
  const qint64 part = QFileInfo(f.path("page.7z.unfinished")).size();
  messages.clear();
  f.dm->resumeDownload(f.find("page.7z"));
  CHECK(waitFor([&] { return !messages.isEmpty(); }));
  CHECK(messages.back().contains("web page") && f.is("page.7z", S::STATE_PAUSED));
  CHECK(QFileInfo(f.path("page.7z.unfinished")).size() == part);

  // a link that was refused (expired, or another account's)
  f.server.routes["/refused.7z"] = [&](QTcpSocket* s, const HttpRequest&) {
    FakeServer::send(s, 403, "no", {{"Content-Type", "text/plain"}});
  };
  messages.clear();
  CHECK(f.start(f.server.url("/refused.7z"), "refused.7z"));
  CHECK(waitFor([&] { return !messages.isEmpty(); }));
  CHECK(messages.back().contains("refused") && f.waitState("refused.7z", S::STATE_PAUSED));
  CHECK(QFileInfo(f.path("refused.7z.unfinished")).size() == 0);

  // a page instead of the file (text), and the same for a Nexus server's link
  f.server.routes["/pagefirst.7z"] = [&](QTcpSocket* s, const HttpRequest&) {
    FakeServer::send(s, 200, "<html>captive portal</html>", {{"Content-Type", "text/html"}});
  };
  messages.clear();
  CHECK(f.start(f.server.url("/pagefirst.7z"), "pagefirst.7z"));
  CHECK(waitFor([&] { return !messages.isEmpty(); }));
  CHECK(messages.back().contains("web page"));
  pump(300);

  // the file's name taken in the meantime: the download is saved under another
  f.server.routes["/taken.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::dribble(s, r, body, 100 * 1024, 40);
  };
  CHECK(f.start(f.server.url("/taken.7z"), "taken.7z"));
  CHECK(waitFor([&] { return QFile::exists(f.path("taken.7z.unfinished")); }));
  write(f.path("taken.7z"), "someone else's");
  CHECK(waitFor([&] { return QFile::exists(f.path("1_taken.7z")); }));
  CHECK(kit::read(f.path("taken.7z")) == "someone else's");
  CHECK(kit::read(f.path("1_taken.7z")) == body);
}

// a file that can't be written: the download pauses, the user is told
void testWriteFailure()
{
  Fix f("dl-write");
  const QByteArray body = blob(300 * 1024, 9);
  f.server.routes["/w.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    QTimer::singleShot(400, s, [=] { FakeServer::dribble(s, r, body, 30 * 1024, 40); });
  };
  const size_t shown = g_closer->texts.size();
  CHECK(f.start(f.server.url("/w.7z"), "w.7z"));
  // the reply tells of its data from inside Qt, and the message box about the failed
  // write opens in there: the reply must still be there when that returns
  bool deletedUnderBox = false;
  QObject::connect(f.host.lastSent.data(), &QObject::destroyed, [&] {
    deletedUnderBox = deletedUnderBox || QApplication::activeModalWidget() != nullptr;
  });
  const QString partial = f.path("w.7z.unfinished");
  CHECK(waitFor([&] { return QFile::exists(partial); }));
  // another handle locks the file: writing to it fails
  HANDLE lock = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(partial).utf16()),
                              GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE);
  OVERLAPPED overlapped = {};
  CHECK(::LockFileEx(lock, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &overlapped));
  CHECK(f.waitState("w.7z", S::STATE_PAUSED));
  CHECK(g_closer->texts.size() > shown && g_closer->texts.back().contains("Not enough space"));
  CHECK(!deletedUnderBox);
  ::UnlockFileEx(lock, 0, MAXDWORD, MAXDWORD, &overlapped);
  ::CloseHandle(lock);
  f.dm->resumeDownload(f.find("w.7z"));
  CHECK(f.waitState("w.7z", S::STATE_READY));

  // a file another program holds shut: the download can't start (a new one is gone,
  // a resumed one pauses again)
  f.server.routes["/o.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::dribble(s, r, body, 30 * 1024, 40);
  };
  HANDLE shut = INVALID_HANDLE_VALUE;
  QTimer::singleShot(0, [&] {
    shut = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(f.path("o.7z.unfinished")).utf16()),
                         GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  });
  const size_t before = g_closer->texts.size();
  CHECK(!f.start(f.server.url("/o.7z"), "o.7z"));
  CHECK(shut != INVALID_HANDLE_VALUE);
  CHECK(g_closer->texts.size() > before && g_closer->texts.back().contains("could not open"));
  CHECK(f.stateOf("o.7z") != S::STATE_DOWNLOADING);
  if (shut != INVALID_HANDLE_VALUE) {
    ::CloseHandle(shut);
  }
  QFile::remove(f.path("o.7z.unfinished"));
  QFile::remove(f.path("o.7z.unfinished.meta"));

  // resumed: a partial file that is held shut
  write(f.path("h.7z.unfinished"), body.left(10000));
  DownloadLogic::MetaFields fields;
  fields.urls  = {f.server.url("/o.7z")};
  fields.state = S::STATE_PAUSED;
  fields.repository = "Other";
  DownloadLogic::writeMeta(f.path("h.7z.unfinished.meta"), fields);
  f.dm->refreshList();
  CHECK(f.stateOf("h.7z") == S::STATE_PAUSED);
  shut = ::CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(f.path("h.7z.unfinished")).utf16()),
                       GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
  const size_t before2 = g_closer->texts.size();
  f.dm->resumeDownload(f.find("h.7z"));
  CHECK(g_closer->texts.size() > before2);
  CHECK(f.is("h.7z", S::STATE_PAUSED));
  ::CloseHandle(shut);
}

// the replies that take their time: errors that retry, a cut connection, a server gone quiet.
// They run together: each waits for its own clock
void testSlow()
{
  Fix f("dl-slow");
  const QByteArray body     = blob(120 * 1024, 7);
  const QByteArray slowBody = blob(400 * 1024, 12);
  int stalls = 0, cuts = 0;
  QStringList messages, speeds;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  QObject::connect(f.dm.get(), &S::downloadSpeed, [&](const QString& name, int) { speeds << name; });
  // a plugin that removes the download that was paused for being out of retries
  bool removeWhenPaused = true;
  QObject::connect(f.dm.get(), &S::stateChanged, [&](int row, S::DownloadState state) {
    if (state == S::STATE_PAUSED && removeWhenPaused && f.dm->getFileName(row) == "err2.7z") {
      removeWhenPaused = false;
      f.dm->removeDownload(row, false);
    }
  });
  auto fail = [&](QTcpSocket* s, const HttpRequest&) { FakeServer::send(s, 500, "oops"); };
  f.server.routes["/err.7z"]  = fail;
  f.server.routes["/err2.7z"] = fail;
  f.server.routes["/err3.7z"] = fail;
  f.server.routes["/ok3.7z"]  = [&](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::file(s, r, body);
  };
  f.server.routes["/hold.7z"]  = [&](QTcpSocket*, const HttpRequest&) {};  // never answers
  f.server.routes["/stall.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    if (++stalls == 1) {
      FakeServer::truncated(s, body.size(), body.left(1000), false);
    } else {
      FakeServer::file(s, r, body);
    }
  };
  f.server.routes["/cut.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    if (++cuts == 1) {
      FakeServer::truncated(s, body.size(), body.left(50 * 1024), true);
    } else {
      FakeServer::file(s, r, body);
    }
  };
  f.server.routes["/slow70.7z"] = [&](QTcpSocket* s, const HttpRequest& r) {
    FakeServer::dribble(s, r, slowBody, 14 * 1024, 230);
  };
  CHECK(f.start(f.server.url("/err.7z"), "err.7z"));
  CHECK(f.start(f.server.url("/err2.7z"), "err2.7z"));
  CHECK(f.start(f.server.url("/hold.7z"), "hold.7z"));
  CHECK(f.start(f.server.url("/stall.7z"), "stall.7z"));
  CHECK(f.start(f.server.url("/cut.7z"), "cut.7z"));
  CHECK(f.start(f.server.url("/err3.7z"), "err3.7z", "Other", 90, 91, "SkyrimSE"));

  // a Nexus download that takes its time: the speed of the server is told
  f.dm->addNXMDownload("nxm://skyrimspecialedition/mods/70/files/71?key=k&expires=1&user_id=3", false);
  const auto info = f.host.last("fileinfo");
  f.dm->nxmFileInfoAvailable("skyrimspecialedition", 70, 71, info.userData, fileMap("slow70.7z", "Slow", 71), info.id);
  const auto url = f.host.last("url");
  f.dm->nxmDownloadURLsAvailable("skyrimspecialedition", 70, 71, url.userData,
                                 QVariantList{serverMap("CDN", "https://cdn.test/slow70.7z")}, url.id);

  // a failed download that Nexus gives a new link for: it goes on from there
  CHECK(waitFor([&] { return f.is("err3.7z", S::STATE_ERROR); }, 10000));
  f.dm->addNXMDownload("nxm://skyrimspecialedition/mods/90/files/91?key=k&expires=1&user_id=3", false);
  const auto info3 = f.host.last("fileinfo");
  f.dm->nxmFileInfoAvailable("skyrimspecialedition", 90, 91, info3.userData, fileMap("ok3.7z", "Three", 91), info3.id);
  const auto url3 = f.host.last("url");
  f.dm->nxmDownloadURLsAvailable("skyrimspecialedition", 90, 91, url3.userData,
                                 QVariantList{serverMap("CDN", "https://cdn.test/ok3.7z")}, url3.id);
  CHECK(f.waitState("err3.7z", S::STATE_READY));
  CHECK(kit::read(f.path("err3.7z")) == body);

  // the cut one goes on from where it was after the first pause
  CHECK(f.waitState("cut.7z", S::STATE_READY, 30000));
  CHECK(kit::read(f.path("cut.7z")) == body);
  const HttpRequest* again = f.server.last("/cut.7z");
  CHECK(again != nullptr && again->rangeStart() == 50 * 1024);

  // the Nexus one: told the speed, then its description
  CHECK(waitFor([&] { return f.is("slow70.7z", S::STATE_FETCHINGMODINFO); }, 30000));
  CHECK(speeds == QStringList{"CDN"});
  const auto desc = f.host.last("description");
  f.dm->nxmDescriptionAvailable("SkyrimSE", 70, desc.userData, QVariantMap{{"name", "Slow"}}, desc.id);
  CHECK(f.waitState("slow70.7z", S::STATE_READY));

  // the quiet one is stopped after a minute and retried
  CHECK(f.waitState("stall.7z", S::STATE_READY, 120000));
  CHECK(kit::read(f.path("stall.7z")) == body);
  CHECK(stalls >= 2);
  // the one that waits for the server to answer is let wait while another of the server
  // is getting data (it may only be queued behind it)
  CHECK(f.is("hold.7z", S::STATE_DOWNLOADING));
  f.dm->cancelDownload(f.find("hold.7z"));
  CHECK(waitFor([&] { return f.find("hold.7z") < 0; }));

  // the failing ones: three retries, then they are paused with what they have
  CHECK(waitFor([&] { return f.is("err.7z", S::STATE_PAUSED); }, 90000));
  CHECK(waitFor([&] {
    for (const auto& m : messages) {
      if (m.contains("stopped after")) {
        return true;
      }
    }
    return false;
  }, 5000));
  CHECK(f.server.hits("/err.7z") == 4);
  CHECK(!f.dm->getLastError(f.find("err.7z")).isEmpty());
  CHECK(f.find("err2.7z") < 0);
  f.dm->pauseAll();
}

// the downloads folder as the list reads it, hidden downloads, removing, marking
void testList()
{
  Fix f("dl-list", false);
  auto put = [&](const QString& name, S::DownloadState state, const QString& repository = "Nexus",
                 bool hidden = false) {
    write(f.path(name), "data of " + name.toUtf8());
    DownloadLogic::MetaFields fields;
    fields.gameName      = "SkyrimSE";
    fields.modID         = 5;
    fields.fileID        = 6;
    fields.urls          = {"http://127.0.0.1:1/" + name};
    fields.name          = "Name of " + name;
    fields.version       = "1.2";
    fields.newestVersion = "1.3";
    fields.fileCategory  = 1;
    fields.category      = 2;
    fields.repository    = repository;
    fields.state         = state;
    fields.hidden        = hidden;
    DownloadLogic::writeMeta(f.path(name) + ".meta", fields);
  };
  put("ready.7z", S::STATE_READY);
  put("installed.7z", S::STATE_INSTALLED);
  put("uninstalled.7z", S::STATE_UNINSTALLED);
  put("paused.7z.unfinished", S::STATE_PAUSED);
  put("hidden.zip", S::STATE_READY, "Nexus", true);
  put("other.rar", S::STATE_READY, "Other");
  write(f.path("orphan.7z.meta"), "[General]\nmodID=1\n");
  write(f.path("note.txt"), "not an archive");
  write(f.path("unknown.unfinished"), "no name yet");
  QFile::remove(f.path("unknown.unfinished.meta"));
  // a .meta nobody can delete (another program holds it): it is left, and said
  write(f.path("orphan2.7z.meta"), "[General]\nmodID=1\n");
  HANDLE held = lockFile(f.path("orphan2.7z.meta"), false);
  f.dm->refreshList();
  CHECK(kit::logHas("failed to delete the orphaned meta file"));
  unlockFile(held);

  CHECK(!QFile::exists(f.path("orphan.7z.meta")) && QFile::exists(f.path("note.txt")));
  CHECK(f.stateOf("ready.7z") == S::STATE_READY && f.stateOf("installed.7z") == S::STATE_INSTALLED);
  CHECK(f.stateOf("uninstalled.7z") == S::STATE_UNINSTALLED && f.stateOf("paused.7z") == S::STATE_PAUSED);
  CHECK(f.stateOf("hidden.zip") == -1 && f.stateOf("note.txt") == -1);
  CHECK(f.stateOf("unknown") == S::STATE_PAUSED);
  const int ready = f.find("ready.7z");
  CHECK(f.dm->getDisplayName(ready).contains("Name of ready.7z"));
  CHECK(f.dm->getFileTime(ready).isValid() && f.dm->getFileSize(ready) > 0);
  CHECK(f.dm->getModID(ready) == 5 && f.dm->getFileInfo(ready)->fileID == 6);
  CHECK(!f.dm->isInfoIncomplete(ready) && f.dm->isInfoIncomplete(f.find("other.rar")) == false);
  CHECK(f.dm->getDisplayGameName(ready) == "Skyrim Special Edition (game)");

  // hidden ones, shown on demand and brought back
  f.dm->setShowHidden(true);
  CHECK(f.dm->showsHidden() && f.stateOf("hidden.zip") == S::STATE_READY);
  CHECK(f.dm->isHidden(f.find("hidden.zip")));
  f.dm->restoreDownload(f.find("hidden.zip"));
  CHECK(!f.dm->isHidden(f.find("hidden.zip")) && !DownloadLogic::readMeta(f.path("hidden.zip")).removed);
  f.dm->restoreDownload(f.find("ready.7z"));
  f.dm->restoreDownload(-1);
  f.dm->setShowHidden(false);

  // marking: by row, by name, by a path outside the folder (its .meta is written)
  f.dm->markInstalled(f.find("ready.7z"));
  CHECK(f.stateOf("ready.7z") == S::STATE_INSTALLED && DownloadLogic::readMeta(f.path("ready.7z")).installed);
  f.dm->markUninstalled(f.find("ready.7z"));
  CHECK(f.stateOf("ready.7z") == S::STATE_UNINSTALLED);
  f.dm->markInstalled(f.path("other.rar"));
  CHECK(f.stateOf("other.rar") == S::STATE_INSTALLED);
  f.dm->markUninstalled(f.path("other.rar"));
  CHECK(f.stateOf("other.rar") == S::STATE_UNINSTALLED);
  f.dm->markInstalled("hidden.zip");
  CHECK(DownloadLogic::readMeta(f.path("hidden.zip")).installed);
  f.dm->markUninstalled("hidden.zip");
  CHECK(DownloadLogic::readMeta(f.path("hidden.zip")).uninstalled);
  const QString outside = kit::scratch("dl-outside") + "/elsewhere.7z";
  write(outside, "x");
  f.dm->markInstalled(outside);
  f.dm->markUninstalled(outside);
  f.dm->markInstalled("not-there.7z");
  f.dm->markUninstalled("not-there.7z");

  // removing: hidden, deleted, by kind, several at once, one that can't go
  f.dm->removeDownload(f.find("uninstalled.7z"), false);
  CHECK(f.stateOf("uninstalled.7z") == -1 && QFile::exists(f.path("uninstalled.7z")));
  CHECK(DownloadLogic::readMeta(f.path("uninstalled.7z")).removed);
  QStringList deleted;
  QObject::connect(f.dm.get(), &S::downloadDeleted, [&](const QString& n) { deleted << n; });
  f.dm->removeDownload(f.find("paused.7z"), true);
  CHECK(!QFile::exists(f.path("paused.7z.unfinished")) && f.stateOf("paused.7z") == -1);
  CHECK(deleted.contains("paused.7z"));
  std::vector<int> removed;
  f.dm->onDownloadRemoved([&](int i) { removed.push_back(i); });
  f.dm->removeDownload(-2, false);
  CHECK(!removed.empty());
  f.dm->removeDownload(-3, false);
  write(f.path("a1.7z"), "1");
  write(f.path("a2.7z"), "2");
  write(f.path("a3.7z"), "3");
  f.dm->refreshList();
  const QStringList paths{f.path("a1.7z"), f.path("a2.7z"), f.path("missing.7z")};
  f.dm->removeDownloads(paths, false);
  CHECK(f.stateOf("a1.7z") == -1 && f.stateOf("a2.7z") == -1 && f.stateOf("a3.7z") >= 0);
  f.dm->removeDownloads({f.path("a3.7z")}, true);
  CHECK(!QFile::exists(f.path("a3.7z")) && f.stateOf("a3.7z") == -1);
  f.dm->removeDownload(-1, true);
  CHECK(f.dm->numTotalDownloads() <= 1);

  // a plugin's callback that fails, and one that changes the list meanwhile
  write(f.path("t1.7z"), "t");
  write(f.path("t2.7z"), "t");
  write(f.path("t3.7z"), "t");
  f.dm->refreshList();
  auto bad = f.dm->onDownloadRemoved([&](int) { throw std::runtime_error("plugin failed"); });
  f.dm->removeDownload(f.find("t1.7z"), false);
  CHECK(kit::logHas("failed to remove download: plugin failed"));
  f.dm->removeDownloads({f.path("t2.7z")}, false);
  CHECK(kit::logHas("failed to remove downloads: plugin failed"));
  bad.disconnect();
  auto churn = f.dm->onDownloadRemoved([&](int) { f.dm->refreshList(); });
  f.dm->removeDownload(f.find("t3.7z"), false);
  churn.disconnect();
  CHECK(f.stateOf("t3.7z") == -1);

  // the folder seen by its watcher: a file that arrives is listed
  write(f.path("late.7z"), "late");
  CHECK(waitFor([&] { return f.find("late.7z") >= 0; }));
  f.dm->setOutputDirectory(f.dir, true);
  CHECK(f.dm->getOutputDirectory() == f.dir);

  // many files: the .meta files are read on several threads
  Fix g("dl-bulk", false);
  for (int n = 0; n < 200; ++n) {
    write(g.path(QString("bulk%1.7z").arg(n)), "b");
  }
  g.dm->refreshList();
  CHECK(g.dm->numTotalDownloads() == 200);
  g.dm->setOutputDirectory(g.dir + "/does/not/exist", true);
  CHECK(g.dm->numTotalDownloads() == 0);
}

// the archives of read-only sources: listed, installed by name, never changed
void testReadOnly()
{
  Fix f("dl-readonly", false);
  const QString ro = kit::scratch("dl-ro-source");
  write(ro + "/one.7z", "1");
  write(ro + "/sub/deeper/two.zip", "22");
  write(ro + "/Mod-77-1-0-1700000000.7z", "333");
  write(ro + "/dup.7z", "dup");
  write(ro + "/partial.7z.unfinished", "p");
  write(ro + "/readme.txt", "text");
  write(f.path("dup.7z"), "dup in downloads");
  write(f.path("partial.7z.unfinished"), "paused");
  f.host.installed.insert(QDir::fromNativeSeparators(ro + "/one.7z").toCaseFolded(), "One mod");
  f.dm->setReadOnlySources({{QDir::toNativeSeparators(ro), "Group A"}});
  f.dm->refreshList();
  CHECK(f.stateOf("one.7z") == S::STATE_INSTALLED && f.stateOf("two.zip") == S::STATE_READY);
  CHECK(f.stateOf("dup.7z") == S::STATE_READY && f.dm->getFilePath(f.find("dup.7z")) == f.path("dup.7z"));
  CHECK(f.stateOf("readme.txt") == -1 && f.stateOf("partial.7z") == S::STATE_PAUSED);
  const int one = f.find("one.7z");
  CHECK(f.dm->isReadOnly(one) && f.dm->getSourceList(one) == "Group A");
  CHECK(f.dm->getFilePath(one) == QDir::fromNativeSeparators(ro) + "/one.7z");
  CHECK(f.dm->getFileInfo(one)->modName == "One mod");
  const int mod = f.find("Mod-77-1-0-1700000000.7z");
  CHECK(mod >= 0 && f.dm->getModID(mod) == 77);

  // nothing is written, renamed or deleted beside them
  f.dm->removeDownload(one, true);
  f.dm->removeDownload(one, false);
  CHECK(QFile::exists(ro + "/one.7z") && f.stateOf("one.7z") >= 0);
  f.dm->removeDownloads({f.dm->getArchivePath(one)}, true);
  CHECK(QFile::exists(ro + "/one.7z"));
  f.dm->markInstalled(one);
  f.dm->markUninstalled(one);
  f.dm->restoreDownload(one);
  f.dm->queryInfo(one);
  f.dm->queryInfoMd5(one);
  CHECK(!QFile::exists(ro + "/one.7z.meta") && f.host.requests.empty());
  f.dm->openFile(one);
  CHECK(f.host.opened.back() == QDir::fromNativeSeparators(ro) + "/one.7z");
  f.dm->openMetaFile(one);
  CHECK(!f.host.explored.empty());
}

// the indexes that aren't downloads: said, not crashed on
void testInvalid()
{
  Fix f("dl-invalid");
  auto throws = [](const std::function<void()>& fn) {
    try {
      fn();
    } catch (...) {
      return true;
    }
    return false;
  };
  CHECK(throws([&] { f.dm->getFilePath(3); }) && throws([&] { f.dm->getDisplayName(-1); }));
  CHECK(throws([&] { f.dm->getFileName(3); }) && throws([&] { f.dm->getFileTime(3); }));
  CHECK(throws([&] { f.dm->getFileSize(3); }) && throws([&] { f.dm->getProgress(3); }));
  CHECK(throws([&] { f.dm->getState(3); }) && throws([&] { f.dm->isInfoIncomplete(3); }));
  CHECK(throws([&] { f.dm->getModID(3); }) && throws([&] { f.dm->getDisplayGameName(3); }));
  CHECK(throws([&] { f.dm->getGameName(3); }) && throws([&] { f.dm->isHidden(3); }));
  CHECK(throws([&] { f.dm->getFileInfo(3); }) && throws([&] { f.dm->markInstalled(3); }));
  CHECK(throws([&] { f.dm->markUninstalled(3); }) && throws([&] { f.dm->restoreDownload(3); }));
  CHECK(throws([&] { f.dm->getPendingDownload(0); }));
  g_closer->answers = {};
  const size_t shown = g_closer->texts.size();
  f.dm->cancelDownload(3);
  f.dm->pauseDownload(3);
  f.dm->resumeDownload(3);
  f.dm->queryInfo(3);
  f.dm->queryInfoMd5(3);
  f.dm->visitOnNexus(3);
  f.dm->removeDownload(3, false);
  CHECK(g_closer->texts.size() >= shown + 7);
  f.dm->openMetaFile(3);

  // the steps behind those, asked for an index that isn't there: an error, no crash
  CHECK(throws([&] { (f.dm.get()->*reach(RemoveFile{}))(3, true); }));
  const size_t reported = g_closer->texts.size();
  (f.dm.get()->*reach(ResumeAt{}))(3);
  (f.dm.get()->*reach(ResumeAt{}))(-1);
  CHECK(g_closer->texts.size() == reported + 2);
  CHECK(g_closer->texts.back().contains("invalid download index -1"));
}

// a listed download that resumes without any address
void testNoUrl()
{
  Fix f("dl-nourl", false);
  QStringList messages;
  QObject::connect(f.dm.get(), &S::showMessage, [&](const QString& m) { messages << m; });
  write(f.path("nourl.7z.unfinished"), "part");
  write(f.path("nonweb.7z.unfinished"), "part");
  DownloadLogic::MetaFields fields;
  fields.state      = S::STATE_PAUSED;
  fields.repository = "Other";
  DownloadLogic::writeMeta(f.path("nourl.7z.unfinished.meta"), fields);
  fields.urls = {"ftp://server/nonweb.7z"};
  DownloadLogic::writeMeta(f.path("nonweb.7z.unfinished.meta"), fields);
  f.dm->refreshList();
  f.dm->resumeDownload(f.find("nourl.7z"));
  CHECK(messages.size() == 1 && messages.back().contains("No known download urls"));
  f.dm->resumeDownload(f.find("nonweb.7z"));
  CHECK(messages.size() == 2 && messages.back().contains("web address"));
  CHECK(f.stateOf("nonweb.7z") == S::STATE_PAUSED);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("downloadmanager_test");
  // every line the manager logs, kept for the failure report (logHas() empties its own list)
  MOBase::log::getDefault().setCallback([](MOBase::log::Entry e) {
    kit::onLog(e);
    g_allLog.push_back(e.message);
  });
  kit::DialogCloser closer;
  g_closer = &closer;
  FakeGame skyrim("SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition", {"Skyrim"});
  FakeGame fallout("Fallout4", "fallout4", "Fallout 4");
  g_skyrim  = &skyrim;
  g_fallout = &fallout;

  // a scenario that hangs ends the run, saying which
  std::thread([] {
    const char* seconds = std::getenv("MO2R_DM_TIMEOUT");
    std::this_thread::sleep_for(std::chrono::seconds(seconds != nullptr ? std::atoi(seconds) : 420));
    std::printf("TIMEOUT in %s\n", g_current.load());
    std::fflush(stdout);
    std::_Exit(3);
  }).detach();

  TesterEvents::setDirectory(kit::scratch("dl-tester"));
  TesterEvents::setActive(true);

  // MO2R_DM_ONLY=testList,testPlain runs just those
  const QStringList only = QString::fromLocal8Bit(qgetenv("MO2R_DM_ONLY")).split(",", Qt::SkipEmptyParts);
  const auto run = [&](const char* name, void (*scenario)()) {
    if (!only.isEmpty() && !only.contains(name)) {
      return;
    }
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
  // the scenarios run inside the application's event loop, as MO2 does: with none
  // running, Qt takes a deleteLater() as posted before it and carries it out in the
  // loop of a message box, under the very reply whose signal opened the box (the test
  // crashed in QNetworkReply::downloadProgress now and then, in testWriteFailure)
  app.setQuitOnLastWindowClosed(false);  // the boxes come and go
  QTimer::singleShot(0, &app, [&] {
    run("testDownloadBudget", testDownloadBudget);
    run("testBudgetHeaders", testBudgetHeaders);
    run("testManual", testManual);
    run("testShortReply", testShortReply);
    run("testNexusResume", testNexusResume);
    run("testBulk", testBulk);
    run("testGone", testGone);
    run("testCallbacks", testCallbacks);
    run("testManual2", testManual2);
    run("testAgain", testAgain);
    run("testRemovalFailure", testRemovalFailure);
    run("testPlain", testPlain);
    run("testNaming", testNaming);
    run("testNexusLink", testNexusLink);
    run("testNexusInfo", testNexusInfo);
    run("testQueries", testQueries);
    run("testQueryState", testQueryState);
    run("testOpening", testOpening);
    run("testPauseResume", testPauseResume);
    run("testBadReplies", testBadReplies);
    run("testWriteFailure", testWriteFailure);
    run("testList", testList);
    run("testReadOnly", testReadOnly);
    run("testInvalid", testInvalid);
    run("testNoUrl", testNoUrl);
    run("testSlow", testSlow);
    app.exit(0);
  });
  app.exec();
  if (kit::failed != 0 || std::getenv("MO2R_DM_LOG") != nullptr) {
    // what the manager logged, to read a failure by
    for (const auto& line : g_allLog) {
      std::printf("log: %s\n", line.c_str());
    }
  }
  return kit::finish("downloadmanager_test");
}
