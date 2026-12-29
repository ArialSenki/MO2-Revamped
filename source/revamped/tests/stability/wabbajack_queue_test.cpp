// Build and run with check_wabbajack_queue.sh. The fake host records every
// request without opening sockets or launching an external browser.
#include "wabbajackdownloadhost.h"
#include "wabbajackdownloads.h"

#include <QDateTime>
#include <QFile>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>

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
  explicit Reply(const QNetworkRequest& request)
  {
    setRequest(request);
    setUrl(request.url());
  }
  void abort() override {}
  qint64 readData(char*, qint64) override { return -1; }
};

struct Host final : IWabbajackDownloadHost
{
  ApiResult result;
  QString apiPath;
  QList<QUrl> opened;
  std::vector<std::unique_ptr<Reply>> replies;
  Account type = Account::Premium;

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
}  // namespace

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  QTemporaryDir tmp;
  CHECK(tmp.isValid());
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
              .toInt() == QNetworkRequest::SameOriginRedirectPolicy);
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
  std::printf("Wabbajack offline queue: %d checks passed\n", checks);
  return 0;
}
