// Build and run with check_wabbajack_queue.sh. The queue uses a fake host.
// The two production replies stop before proxy discovery, DNS or socket I/O.
#include "wabbajackdownloadhost.h"
#include "wabbajackdownloads.h"
#include "wabbajackhttp.h"
#include "wabbajacknetwork.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <cstring>

using namespace Wabbajack;
using Status = DownloadQueue::Status;

// These examples already use the Nexus domain as the game identifier.
std::optional<GameInfo> Wabbajack::gameInfo(const QString&)
{
  return std::nullopt;
}

namespace
{
int checks = 0;
#define CHECK(condition)                                                          \
  do {                                                                            \
    ++checks;                                                                     \
    if (!(condition)) {                                                           \
      std::fprintf(stderr, "Line %d failed: %s\n", __LINE__, #condition);           \
      return 1;                                                                   \
    }                                                                             \
  } while (false)

struct Reply final : QNetworkReply
{
  QByteArray pending;
  bool aborted = false;
  explicit Reply(const QNetworkRequest& request)
  {
    setRequest(request);
    setUrl(request.url());
    open(QIODevice::ReadOnly);
  }
  void abort() override { aborted = true; }
  void send(const QByteArray& chunk)
  {
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
    pending.append(chunk);
    emit readyRead();
  }
  void notFound()
  {
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 404);
    setError(QNetworkReply::ContentNotFoundError, QStringLiteral("Not found"));
    setFinished(true);
    emit finished();
  }
  qint64 bytesAvailable() const override
  {
    return pending.size() + QNetworkReply::bytesAvailable();
  }
  qint64 readData(char* destination, qint64 capacity) override
  {
    const qint64 n = qMin<qint64>(pending.size(), capacity);
    if (n > 0) {
      std::memcpy(destination, pending.constData(), std::size_t(n));
      pending.remove(0, n);
    }
    return n;
  }
};

struct Host final : IWabbajackDownloadHost
{
  ApiResult result;
  QString apiPath;
  QList<QUrl> opened;
  std::vector<std::unique_ptr<Reply>> replies;
  Account type = Account::Premium;
  qint64 available = DownloadLimits::maxBytes + DownloadLimits::reserve;

  qint64 freeSpace(const QString&) const override { return available; }
  QNetworkReply* get(const QNetworkRequest& request) override
  {
    replies.push_back(std::make_unique<Reply>(request));
    return replies.back().get();
  }
  void connectApi(QObject*, ApiResult ready, ApiFailed) override
  {
    result = std::move(ready);
  }
  Account account() const override { return type; }
  int requestApiPath(const QString& path, const QVariant&, const QString&) override
  {
    apiPath = path;
    return 42;
  }
  void openUrl(const QUrl& url) override { opened.append(url); }
};

Archive file(const QString& name, const QString& url, Source source = Source::Http)
{
  Archive a;
  a.name = name;
  a.url = url;
  a.source = source;
  a.size = 4;
  a.hash = XxHash64::of("ABCD", 4);
  return a;
}

bool save(const QString& path, const QByteArray& data, qint64 age)
{
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush() &&
         f.setFileTime(QDateTime::currentDateTime().addSecs(-age),
                       QFileDevice::FileModificationTime);
}

bool waitForHash(DownloadQueue& queue)
{
  QElapsedTimer timer;
  timer.start();
  while (queue.isChecking() && timer.elapsed() < 5000) {
    QCoreApplication::processEvents();
    QThread::msleep(1);
  }
  return !queue.isChecking();
}

int checkOfflineReplies()
{
  // A proxy on this manager alone stops startHop before the async resolver.
  // Use it on both replies, even the one cancelled before the pool runs.
  QNetworkAccessManager manager;
  const QNetworkProxy proxy(QNetworkProxy::HttpProxy, QStringLiteral("proxy.invalid"), 8080);
  manager.setProxy(proxy);
  const QNetworkRequest request{QUrl(QStringLiteral("https://downloads.invalid/a.zip"))};
  CHECK(manager.proxy() == proxy && manager.proxyFactory() == nullptr);
  CHECK(isHttpsServer(request.url()));

  int cancelledFinished = 0, deniedFinished = 0, ready = 0;
  auto* cancelled = verifiedGet(manager, request);
  auto* denied    = verifiedGet(manager, request);
  CHECK(cancelled && denied && cancelled != denied);
  CHECK(!cancelled->isFinished() && !denied->isFinished());
  QObject::connect(cancelled, &QNetworkReply::finished, cancelled,
                   [&] { ++cancelledFinished; });
  QObject::connect(denied, &QNetworkReply::finished, denied, [&] { ++deniedFinished; });
  QObject::connect(cancelled, &QNetworkReply::readyRead, cancelled, [&] { ++ready; });
  QObject::connect(denied, &QNetworkReply::readyRead, denied, [&] { ++ready; });
  cancelled->abort();
  CHECK(cancelled->isFinished() && cancelledFinished == 1);
  CHECK(cancelled->error() == QNetworkReply::OperationCanceledError);
  CHECK(!denied->isFinished() && deniedFinished == 0);

  QCoreApplication::processEvents();
  CHECK(denied->isFinished() && deniedFinished == 1);
  CHECK(denied->error() == QNetworkReply::ContentAccessDenied);
  CHECK(!cancelled->findChild<QFutureWatcherBase*>() &&
        !denied->findChild<QFutureWatcherBase*>());
  CHECK(ready == 0 && cancelled->bytesAvailable() == 0 && denied->bytesAvailable() == 0);
  CHECK(!denied->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid());
  // Neither draining the pool nor a second abort may signal completion twice.
  cancelled->abort();
  denied->abort();
  QCoreApplication::processEvents();
  CHECK(cancelledFinished == 1 && deniedFinished == 1);
  CHECK(cancelled->error() == QNetworkReply::OperationCanceledError &&
        denied->error() == QNetworkReply::ContentAccessDenied);
  CHECK(manager.proxy() == proxy);
  return 0;
}

int checkTransport()
{
  // Synthetic resolver and proxy results only. Never ask the OS for either.
  const QHostAddress v4(QStringLiteral("1.1.1.1"));
  const QHostAddress v6(QStringLiteral("2606:4700:4700::1111"));
  const QHostAddress mapped(QStringLiteral("::ffff:1.1.1.1"));
  const QHostAddress loopback(QHostAddress::LocalHost);
  CHECK(isPublicDownloadAddress(v4));
  CHECK(isPublicDownloadAddress(v6));
  CHECK(!isPublicDownloadAddress(loopback));
  CHECK(arePublicDownloadAddresses({v4, v6}));
  CHECK(!arePublicDownloadAddresses({}));
  CHECK(!arePublicDownloadAddresses({v4, loopback}));
  CHECK(matchesDownloadPeer(v4, v4));
  CHECK(matchesDownloadPeer(v6, v6));
  CHECK(matchesDownloadPeer(v4, mapped));
  CHECK(!matchesDownloadPeer(v4, QHostAddress(QStringLiteral("1.0.0.1"))));
  const QNetworkProxy direct(QNetworkProxy::NoProxy);
  const QNetworkProxy proxy(QNetworkProxy::HttpProxy, QStringLiteral("proxy.example.org"));
  CHECK(allowsDirectDownload({direct}));
  CHECK(!allowsDirectDownload({proxy}));
  CHECK(!allowsDirectDownload({direct, proxy}));

  {
    // Keep an encoded download link and the resume offset intact on the wire.
    const QUrl url = QUrl::fromEncoded("https://mirror.wabbajack.org/list%20files/a.zip"
                                      "?part=2&name=a%2Bb%2Fc%3D#details");
    QNetworkRequest request(url);
    request.setRawHeader("Range", "bytes=2-");
    request.setRawHeader("Accept-Encoding", "identity");
    const QByteArray get = downloadGetBytes(request, url);
    CHECK(get.startsWith("GET /list%20files/a.zip?part=2&name=a%2Bb%2Fc%3D HTTP/1.1\r\n"));
    CHECK(get.contains("\r\nHost: mirror.wabbajack.org\r\n"));
    CHECK(get.toLower().contains("\r\nrange: bytes=2-\r\n"));
    CHECK(get.contains("\r\nAccept-Encoding: identity\r\n"));
    CHECK(get.toLower().count("\r\naccept-encoding:") == 1);
    CHECK(get.endsWith("\r\n\r\n"));
  }

  using Event = DownloadResponse::Event;
  QByteArray wire, chunk;
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 200 OK\r\nContent-Len";
    CHECK(reply.next(wire, chunk) == Event::NeedMore);
    wire += "gth: 4\r\n\r\n";
    wire.append("A\0", 2);
    CHECK(reply.next(wire, chunk) == Event::Headers);
    CHECK(reply.status() == 200 && reply.length() == 4);
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == QByteArray("A\0", 2));
    CHECK(reply.next(wire, chunk) == Event::NeedMore);
    wire += "CD";
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "CD");
    CHECK(reply.next(wire, chunk) == Event::End && wire.isEmpty());
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 206 Partial Content\r\nContent-Length: 2\r\n"
           "Content-Range: bytes 2-3/4\r\n\r\nCD";
    CHECK(reply.next(wire, chunk) == Event::Headers);
    CHECK(reply.status() == 206 && reply.length() == 2);
    CHECK(reply.header("content-range") == "bytes 2-3/4");
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "CD");
    CHECK(reply.next(wire, chunk) == Event::End && wire.isEmpty());
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nAB\r";
    CHECK(reply.next(wire, chunk) == Event::Headers && reply.length() == -1);
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "AB");
    CHECK(reply.next(wire, chunk) == Event::NeedMore);
    wire += "\n2\r\nCD\r\n0\r\nX-Note: complete\r\n\r\n";
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "CD");
    CHECK(reply.next(wire, chunk) == Event::End && wire.isEmpty());
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nABCD";
    CHECK(reply.next(wire, chunk) == Event::Headers && reply.length() == -1);
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "ABCD");
    CHECK(reply.next(wire, chunk) == Event::NeedMore);
    CHECK(reply.next(wire, chunk, true) == Event::End);
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 103 Early Hints\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    CHECK(reply.next(wire, chunk) == Event::Headers && reply.status() == 200);
    CHECK(reply.length() == 0 && reply.next(wire, chunk) == Event::End);
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 302 Found\r\nLocation: /archive\r\nContent-Length: 4\r\n\r\nmove";
    CHECK(reply.next(wire, chunk) == Event::Headers);
    CHECK(reply.status() == 302 && reply.header("location") == "/archive");
    CHECK(reply.next(wire, chunk) == Event::End);
  }
  {
    // A transfer interrupted after two bytes must not complete the download.
    DownloadResponse reply;
    wire = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nAB";
    CHECK(reply.next(wire, chunk) == Event::Headers);
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "AB");
    CHECK(reply.next(wire, chunk, true) == Event::Invalid);
  }
  {
    DownloadResponse reply;
    wire = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nAB\r\n";
    CHECK(reply.next(wire, chunk) == Event::Headers);
    CHECK(reply.next(wire, chunk) == Event::Body && chunk == "AB");
    CHECK(reply.next(wire, chunk, true) == Event::Invalid);
  }
  return 0;
}
}  // namespace

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  if (checkTransport() != 0) {
    return 1;
  }
  if (checkOfflineReplies() != 0) {
    return 1;
  }
  QTemporaryDir tmp;
  CHECK(tmp.isValid());
  {
    const QUrl index("https://raw.githubusercontent.com/repository/index.json");
    const QUrl image("https://raw.githubusercontent.com:443/repository/logo.png");
    const QUrl mirror("https://mirror.wabbajack.org/list");
    CHECK(isGallerySource(index) && isGallerySource(image) && isGallerySource(mirror));
    CHECK(!isWabbajackCdnHost(index));
    CHECK(!isGallerySource(QUrl("https://files.example.org/list")));
    CHECK(!isGallerySource(QUrl("https://mirror.wabbajack.org:8443/list")));
    CHECK(!isGallerySource(QUrl("https://user@mirror.wabbajack.org/list")));
    CHECK(!isGallerySource(QUrl("http://raw.githubusercontent.com/repository/index.json")));
    CHECK(isManualWebLink(QUrl("http://example.org/doc")));
    CHECK(!isManualWebLink(QUrl("https://user@example.org/doc")));
    CHECK(!isManualWebLink(QUrl("http://localhost/doc")));
    CHECK(!isManualWebLink(QUrl("file:///guide.txt")));

    Reply reply{QNetworkRequest(index)};
    int allowed = 0;
    QObject::connect(&reply, &QNetworkReply::redirectAllowed, &reply, [&] { ++allowed; });
    guardGalleryRedirects(&reply, index);
    emit reply.redirected(image);
    emit reply.redirected(index);
    CHECK(!reply.aborted && allowed == 2);
    emit reply.redirected(mirror);  // allowed to fetch, but a different origin
    CHECK(reply.aborted && allowed == 2);
  }
  {
    Host host;
    auto list = std::make_shared<ModList>();
    list->archives = {file("manual.zip", "https://files.example.org/manual.zip"),
                      file("other.zip", "http://files.example.org/other.zip")};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    queue.start();
    CHECK(queue.byHandCount() == 2);
    CHECK(queue.entry(0).status == Status::ByHand);
    CHECK(queue.entry(1).status == Status::ByHand);
    CHECK(!queue.isRunning());
    CHECK(host.opened.isEmpty() && host.replies.empty() && host.apiPath.isEmpty());
    queue.openPage(0);
    CHECK(host.opened == QList<QUrl>{QUrl(list->archives[0].url)});
    CHECK(save(queue.pathOf(0), "ABCD", 50));
    CHECK(save(queue.pathOf(1), "EFGH", 50));
    queue.start();
    CHECK(queue.isChecking());
    CHECK(waitForHash(queue));
    CHECK(queue.entry(0).status == Status::Verified);
    CHECK(queue.entry(1).status == Status::WrongHash);
    CHECK(queue.done() == 1 && queue.byHandCount() == 1);
    // Replacing either file with one of the same size must refresh the
    // old result after its modification time changes.
    CHECK(save(queue.pathOf(0), "EFGH", 10));
    CHECK(save(queue.pathOf(1), "ABCD", 10));
    CHECK(queue.setFolder(tmp.path()));
    CHECK(queue.entry(0).status == Status::Present);
    CHECK(queue.entry(1).status == Status::Present);
    queue.start();
    CHECK(waitForHash(queue));
    CHECK(queue.entry(0).status == Status::WrongHash);
    CHECK(queue.entry(1).status == Status::Verified);
    CHECK(host.replies.empty() && host.apiPath.isEmpty());
  }
  {
    Host host;
    auto list = std::make_shared<ModList>();
    auto nexus = file("nexus.zip", {}, Source::Nexus);
    nexus.nexusGame = "skyrimspecialedition";
    nexus.modId = 123;
    nexus.fileId = 456;
    list->archives = {file("direct.zip", "https://mirror.wabbajack.org/direct.zip"),
                      file("parts.zip", "https://wabbajack.b-cdn.net/parts",
                           Source::WabbajackCdn),
                      nexus};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    queue.start();
    CHECK(queue.entry(0).status == Status::Downloading);
    CHECK(queue.entry(1).status == Status::Requesting);
    CHECK(host.replies.size() == 2);
    CHECK(host.replies[0]->url() == QUrl(list->archives[0].url));
    CHECK(host.replies[0]->request().attribute(QNetworkRequest::RedirectPolicyAttribute)
              .toInt() == QNetworkRequest::UserVerifiedRedirectPolicy);
    CHECK(host.replies[1]->url() ==
          QUrl("https://authored-files.wabbajack.org/parts/definition.json.gz"));
    CHECK(host.replies[1]->request().attribute(QNetworkRequest::RedirectPolicyAttribute)
              .toInt() == QNetworkRequest::UserVerifiedRedirectPolicy);
    auto* definition = host.replies[1].get();
    int allowed = 0;
    QObject::connect(definition, &QNetworkReply::redirectAllowed, definition,
                     [&] { ++allowed; });
    emit definition->redirected(QUrl("https://authored-files.wabbajack.org/new"));
    CHECK(!definition->aborted && allowed == 1);
    emit definition->redirected(QUrl("https://authored-files.wabbajack.org:8443/new"));
    CHECK(definition->aborted && allowed == 1);
    CHECK(host.apiPath ==
          "/v1/games/skyrimspecialedition/mods/123/files/456/download_link.json");
    const QString link = "https://downloads.example.org/nexus.zip";
    host.result({}, QVariantList{QVariantMap{{"URI", link}}}, 42);
    CHECK(host.replies.size() == 3 && host.replies[2]->url() == QUrl(link));
    CHECK(queue.entry(2).status == Status::Downloading);
    CHECK(host.opened.isEmpty());
    queue.pause();
    CHECK(!queue.isRunning());
  }
  // Only an HTTPS server name from the Nexus API can start a transfer.
  for (const char* uri : {"https://192.0.2.1/example", "https://[2001:db8::1]/example",
                          "https://intranet/example", "https://user@files.example.org/a",
                          "https://files.example.org:8443/a", "http://files.example.org/a"}) {
    Host host;
    auto list = std::make_shared<ModList>();
    auto nexus = file("link.zip", {}, Source::Nexus);
    nexus.nexusGame = "skyrimspecialedition";
    nexus.modId = 123;
    nexus.fileId = 456;
    list->archives = {nexus};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    queue.start();
    CHECK(queue.entry(0).status == Status::Requesting);
    host.result({}, QVariantList{QVariantMap{{"URI", QString::fromLatin1(uri)}}}, 42);
    CHECK(host.replies.empty() && host.opened.isEmpty());
    CHECK(queue.entry(0).status == Status::Failed);
  }
  const QString cdn = "https://mirror.wabbajack.org/";
  {
    Host host;
    auto list = std::make_shared<ModList>();
    auto missing = file("unsized.zip", cdn + "unsized");
    missing.size = 0;
    auto negative = file("negative.zip", cdn + "negative", Source::WabbajackCdn);
    negative.size = -1;
    auto excessive = file("manual-large.zip", cdn + "large");
    excessive.size = DownloadLimits::maxArchiveBytes + 1;
    list->archives = {missing, negative, excessive};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    queue.start();
    CHECK(!queue.isRunning() && queue.byHandCount() == 2);
    CHECK(host.replies.empty() && host.apiPath.isEmpty() && host.opened.isEmpty());
    CHECK(queue.entry(2).status == Status::Unsupported);
    CHECK(queue.statusText(2).contains("size limit"));
    CHECK(!queue.canAdopt(2) && queue.pathOf(2).isEmpty());
    CHECK(queue.downloadable() == 2 && queue.spaceNeeded() == 0);
    queue.openPage(2);
    CHECK(host.opened.isEmpty());
    CHECK(queue.entry(0).status == Status::ByHand && queue.canAdopt(0));
    CHECK(save(queue.pathOf(0), {}, 30));
    queue.start();
    CHECK(queue.entry(0).status == Status::Failed && queue.canAdopt(0));
    CHECK(queue.statusText(0).contains("empty"));
    CHECK(save(queue.pathOf(0), "ABCD", 30));
    queue.adoptFile(2, queue.pathOf(0));
    CHECK(queue.entry(2).status == Status::Unsupported && !queue.isChecking());
    queue.start();
    CHECK(waitForHash(queue));
    CHECK(queue.entry(0).status == Status::Verified);
    CHECK(queue.entry(2).status == Status::Unsupported && queue.done() == 1);
    CHECK(host.replies.empty());
  }
  {
    // Simulate large sizes only in memory. An oversized plan can't start
    // even on a drive with more room than the automatic-transfer budget.
    Host host;
    host.available = 2 * DownloadLimits::maxBytes;
    auto list = std::make_shared<ModList>();
    for (int i = 0; i < 17; ++i) {
      auto item = file(QString::number(i) + ".zip", cdn + QString::number(i));
      item.size = DownloadLimits::maxArchiveBytes;
      list->archives.push_back(item);
    }
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    queue.start();
    CHECK(!queue.isRunning());
    CHECK(host.replies.empty());
  }
  {
    Host host;
    auto list = std::make_shared<ModList>();
    list->archives = {file("limited.zip", cdn + "one"), file("later.zip", cdn + "two"),
                      file("third.zip", cdn + "three"), file("last.zip", cdn + "four")};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    host.available = -1;
    queue.start();
    CHECK(!queue.isRunning() && host.replies.empty());
    host.available = DownloadLimits::reserve + 15;
    queue.start();
    CHECK(!queue.isRunning() && host.replies.empty());
    host.available += 1;
    queue.start();
    CHECK(queue.isRunning() && host.replies.size() == 3);
    const QString part = queue.pathOf(0) + ".mo2r-part";
    host.replies[0]->send("AB");
    CHECK(queue.entry(0).received == 2 && QFile::exists(part));
    // The volume fills up externally between two valid writes.
    host.available = DownloadLimits::reserve + 1;
    host.replies[0]->send("CD");
    CHECK(!queue.isRunning() && host.replies.size() == 3);
    CHECK(queue.entry(0).status == Status::Failed && queue.entry(0).received == 0);
    CHECK(!QFile::exists(part) && !QFile::exists(queue.pathOf(0)));
    CHECK(host.replies[1]->aborted && host.replies[2]->aborted);
    CHECK(queue.entry(3).status == Status::Missing);
  }
  {
    Host host;
    auto list = std::make_shared<ModList>();
    list->archives = {file("over.zip", cdn + "over")};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    const QString part = queue.pathOf(0) + ".mo2r-part";
    CHECK(save(part, "ABCDE", 5));
    host.available = DownloadLimits::reserve + 3;
    queue.start();
    CHECK(!queue.isRunning() && queue.spaceNeeded() == 4);
    CHECK(host.replies.empty());
    host.available += 1;
    queue.start();
    CHECK(host.replies.size() == 1);
    host.replies[0]->send("AB");
    host.replies[0]->send("CDE");
    CHECK(queue.entry(0).status == Status::Failed);
    CHECK(!QFile::exists(part));
  }
  {
    Host host;
    auto list = std::make_shared<ModList>();
    list->archives = {file("fresh.zip", cdn + "fresh"), file("resume.zip", cdn + "resume")};
    DownloadQueue queue(list, {}, &host, nullptr);
    CHECK(queue.setFolder(tmp.path()));
    const QString fresh = queue.pathOf(0) + ".mo2r-part";
    const QString resume = queue.pathOf(1) + ".mo2r-part";
    CHECK(save(resume, "AB", 30));
    queue.start();
    CHECK(host.replies.size() == 2 && QFile::exists(fresh));
    host.replies[0]->notFound();
    host.replies[1]->notFound();
    CHECK(queue.entry(0).status == Status::Failed && !QFile::exists(fresh));
    CHECK(queue.entry(1).status == Status::Failed && QFileInfo(resume).size() == 2);
  }
  std::printf("Wabbajack offline queue: %d checks passed\n", checks);
  return 0;
}
