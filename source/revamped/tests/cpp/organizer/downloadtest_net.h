// MO2 Revamped: the fakes of downloadmanager_test (not shipped): a small HTTP server on
// 127.0.0.1 that serves files (ranges, redirects, errors, slow and stalled replies,
// pages) and a host (downloadhost.h) that answers what the manager asks of OrganizerCore
// and Nexus' interface, keeping what it was asked.
#pragma once

#include "downloadhost.h"

#include <iplugingame.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>

#include <cstring>
#include <new>
#include <deque>
#include <functional>
#include <map>
#include <optional>

namespace dltest
{
// ---- the event loop

inline bool waitFor(const std::function<bool()>& done, int timeoutMs = 20000)
{
  QElapsedTimer timer;
  timer.start();
  while (!done()) {
    if (timer.elapsed() > timeoutMs) {
      return false;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QThread::msleep(2);
  }
  return true;
}

inline void pump(int ms)
{
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QThread::msleep(2);
  }
}

// ---- the server

struct HttpRequest
{
  QByteArray method;
  QByteArray path;  // with the query
  QMap<QByteArray, QByteArray> headers;  // names in lower case

  // the start of "Range: bytes=N-", or -1
  qint64 rangeStart() const
  {
    const QByteArray range = headers.value("range");
    if (!range.startsWith("bytes=")) {
      return -1;
    }
    return range.mid(6).split('-').value(0).toLongLong();
  }
};

class FakeServer : public QTcpServer
{
public:
  using Handler = std::function<void(QTcpSocket*, const HttpRequest&)>;

  std::map<QByteArray, Handler> routes;  // by path (without the query)
  std::vector<HttpRequest> seen;

  FakeServer()
  {
    QObject::connect(this, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket* socket = nextPendingConnection()) {
        socket->setParent(this);
        QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
          m_buffers[socket].append(socket->readAll());
          const int end = m_buffers[socket].indexOf("\r\n\r\n");
          if (end >= 0) {
            const QByteArray head = m_buffers[socket].left(end);
            m_buffers[socket].clear();
            dispatch(socket, head);
          }
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
    listen(QHostAddress::LocalHost, 0);
  }

  QString url(const QString& path) const
  {
    return QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path);
  }

  // how many requests came for the path
  int hits(const QByteArray& path) const
  {
    int n = 0;
    for (const auto& r : seen) {
      if (r.path.split('?').value(0) == path) {
        ++n;
      }
    }
    return n;
  }

  const HttpRequest* last(const QByteArray& path) const
  {
    for (auto it = seen.rbegin(); it != seen.rend(); ++it) {
      if (it->path.split('?').value(0) == path) {
        return &*it;
      }
    }
    return nullptr;
  }

  // ---- what a route can do

  static void send(QTcpSocket* socket, int status, const QByteArray& body,
                   const QList<QPair<QByteArray, QByteArray>>& headers = {},
                   bool withLength = true)
  {
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " Status\r\n";
    for (const auto& h : headers) {
      out += h.first + ": " + h.second + "\r\n";
    }
    if (withLength) {
      out += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    }
    out += "Connection: close\r\n\r\n";
    socket->write(out + body);
    socket->disconnectFromHost();
  }

  // the whole file, or from the range of the request (206)
  static void file(QTcpSocket* socket, const HttpRequest& request, const QByteArray& body,
                   QList<QPair<QByteArray, QByteArray>> headers = {})
  {
    const qint64 from = request.rangeStart();
    if (from >= body.size() && from > 0) {
      send(socket, 416, "", {{"Content-Range", "bytes */" + QByteArray::number(body.size())}});
    } else if (from > 0) {
      headers.append({"Content-Range", "bytes " + QByteArray::number(from) + "-" +
                                           QByteArray::number(body.size() - 1) + "/" +
                                           QByteArray::number(body.size())});
      send(socket, 206, body.mid(from), headers);
    } else {
      send(socket, 200, body, headers);
    }
  }

  // the headers now and the body in pieces: a piece every interval (so it can be
  // paused, canceled or cut off while it comes). From the range of the request, as file()
  static void dribble(QTcpSocket* socket, const HttpRequest& request, const QByteArray& body,
                      int piece, int intervalMs, QList<QPair<QByteArray, QByteArray>> headers = {})
  {
    const qint64 from = request.rangeStart();
    QByteArray rest   = body;
    int status        = 200;
    if (from >= body.size() && from > 0) {
      send(socket, 416, "", {{"Content-Range", "bytes */" + QByteArray::number(body.size())}});
      return;
    }
    if (from > 0) {
      rest = body.mid(from);
      headers.append({"Content-Range", "bytes " + QByteArray::number(from) + "-" +
                                           QByteArray::number(body.size() - 1) + "/" +
                                           QByteArray::number(body.size())});
      status = 206;
    }
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " Status\r\n";
    for (const auto& h : headers) {
      out += h.first + ": " + h.second + "\r\n";
    }
    out += "Content-Length: " + QByteArray::number(rest.size()) + "\r\nConnection: close\r\n\r\n";
    socket->write(out);
    auto* timer = new QTimer(socket);
    auto offset = std::make_shared<qint64>(0);
    QObject::connect(timer, &QTimer::timeout, socket, [=] {
      if (socket->state() != QAbstractSocket::ConnectedState) {
        return;
      }
      socket->write(rest.mid(*offset, piece));
      *offset += piece;
      if (*offset >= rest.size()) {
        timer->stop();
        socket->disconnectFromHost();
      }
    });
    timer->start(intervalMs);
  }

  // the headers of a file of that length, some of its bytes and then nothing: the
  // connection stays open (or closes, when closeAfter)
  static void truncated(QTcpSocket* socket, qint64 length, const QByteArray& some,
                        bool closeAfter, QList<QPair<QByteArray, QByteArray>> headers = {})
  {
    QByteArray out = "HTTP/1.1 200 OK\r\n";
    for (const auto& h : headers) {
      out += h.first + ": " + h.second + "\r\n";
    }
    out += "Content-Length: " + QByteArray::number(length) + "\r\nConnection: close\r\n\r\n";
    socket->write(out + some);
    if (closeAfter) {
      socket->disconnectFromHost();
    }
  }

private:
  QMap<QTcpSocket*, QByteArray> m_buffers;

  void dispatch(QTcpSocket* socket, const QByteArray& head)
  {
    const QList<QByteArray> lines = head.split('\n');
    HttpRequest request;
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    request.method                = first.value(0);
    request.path                  = first.value(1);
    for (int i = 1; i < lines.size(); ++i) {
      const int colon = lines[i].indexOf(':');
      if (colon > 0) {
        request.headers.insert(lines[i].left(colon).trimmed().toLower(),
                               lines[i].mid(colon + 1).trimmed());
      }
    }
    seen.push_back(request);
    const auto it = routes.find(request.path.split('?').value(0));
    if (it == routes.end()) {
      send(socket, 404, "not found");
    } else {
      it->second(socket, request);
    }
  }
};


// ---- a reply the test drives: when its headers come, its data, how it ends

class ManualReply : public QNetworkReply
{
public:
  QByteArray pending;
  qint64 received = 0;
  qint64 total    = 0;
  bool wasAborted = false;
  // whether abort() ends the reply, as the network's does
  bool abortEnds = true;
  // reading it fails as an allocation does
  bool throwOnRead = false;
  // run (in the next events) when the manager listens for the reply's end
  std::function<void()> onFinishedConnected;

  explicit ManualReply(const QString& url)
  {
    setUrl(QUrl(url));
    setOpenMode(QIODevice::ReadOnly);
  }

  void abort() override
  {
    wasAborted = true;
    if (abortEnds && !isFinished()) {
      finish(QNetworkReply::OperationCanceledError);
    }
  }
  qint64 bytesAvailable() const override { return pending.size() + QIODevice::bytesAvailable(); }
  bool isSequential() const override { return true; }

  // the answer's head; silent: without telling (metaDataChanged)
  void head(int status, const QList<QPair<QByteArray, QByteArray>>& headers = {},
            bool silent = false)
  {
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    for (const auto& h : headers) {
      setRawHeader(h.first, h.second);
      if (h.first.toLower() == "content-length") {
        total = h.second.toLongLong();
        setHeader(QNetworkRequest::ContentLengthHeader, total);
      } else if (h.first.toLower() == "content-type") {
        setHeader(QNetworkRequest::ContentTypeHeader, QString::fromLatin1(h.second));
      }
    }
    if (!silent) {
      emit metaDataChanged();
    }
  }
  void header(const QByteArray& name, const QByteArray& value) { setRawHeader(name, value); }

  // data; silent: no readyRead or progress
  void push(const QByteArray& data, bool silent = false)
  {
    pending += data;
    received += data.size();
    if (!silent) {
      emit readyRead();
      emit downloadProgress(received, total);
    }
  }
  // the end; silent: the reply is over but nobody is told
  void finish(QNetworkReply::NetworkError error = QNetworkReply::NoError, bool silent = false)
  {
    if (error != QNetworkReply::NoError) {
      setError(error, "driven error");
    }
    setFinished(true);
    if (!silent) {
      if (error != QNetworkReply::NoError) {
        emit errorOccurred(error);
      }
      emit finished();
    }
  }

protected:
  void connectNotify(const QMetaMethod& signal) override
  {
    if (onFinishedConnected && signal == QMetaMethod::fromSignal(&QNetworkReply::finished)) {
      const auto action   = onFinishedConnected;
      onFinishedConnected = nullptr;
      QTimer::singleShot(0, [action] { action(); });
    }
  }

  qint64 readData(char* data, qint64 maxlen) override
  {
    if (throwOnRead) {
      throw std::bad_alloc();
    }
    const qint64 n = std::min<qint64>(maxlen, pending.size());
    std::memcpy(data, pending.constData(), static_cast<size_t>(n));
    pending.remove(0, static_cast<int>(n));
    return n;
  }
};

// ---- a game

class FakeGame : public MOBase::IPluginGame
{
public:
  QString m_short, m_nexus, m_display;
  QStringList m_valid;

  FakeGame(QString shortName, QString nexusName, QString displayName, QStringList valid = {})
      : m_short(std::move(shortName)), m_nexus(std::move(nexusName)),
        m_display(std::move(displayName)), m_valid(std::move(valid))
  {}

  QString gameName() const override { return m_display + " (game)"; }
  QString displayGameName() const override { return m_display; }
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return m_nexus; }
  QStringList validShortNames() const override { return m_valid; }

  bool init(MOBase::IOrganizer*) override { return {}; }
  QString name() const override { return {}; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return {}; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return {}; }
  int nexusGameID() const override { return {}; }
  bool looksValid(QDir const&) const override { return {}; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

// ---- the host

class FakeHost : public IDownloadHost
{
public:
  struct Request
  {
    QString kind;  // "description", "files", "fileinfo", "url", "md5"
    QString game;
    int modID  = 0;
    int fileID = 0;
    QObject* receiver = nullptr;
    QVariant userData;
    QByteArray hash;
    int id = 0;
  };

  QNetworkAccessManager nam;
  // the server https:// links go to (as http)
  quint16 httpsPort = 0;
  QString agent     = "dltest-agent";
  int gets          = 0;
  std::vector<QUrl> requestedUrls;
  QNetworkRequest lastRequest;
  QPointer<QNetworkReply> lastSent;  // the network's latest reply
  // run while the manager asks the user (to change the list meanwhile)
  std::function<void()> whileAsking;

  std::vector<Request> requests;
  int nextID = 100;

  std::map<QString, FakeGame*> games;  // by short and Nexus name
  QStringList extensions{"7z", "zip", "rar"};
  ServerList serverList;
  QHash<QString, QString> installed;
  std::vector<std::pair<QString, QString>> choices;
  int modIDFromName = -1;

  // what the user answers
  std::deque<std::optional<int>> modIDAnswers;
  std::deque<std::optional<QVariant>> chooseAnswers;

  // what was done
  std::vector<QString> asked;
  std::vector<std::vector<Choice>> offered;
  std::vector<QString> announced, opened, explored, collections;
  std::vector<QUrl> openedUrls;
  PluginContainer* container = nullptr;

  void addGame(FakeGame* game)
  {
    games[game->m_short.toLower()] = game;
    if (!game->m_nexus.isEmpty()) {
      games[game->m_nexus.toLower()] = game;
    }
  }

  // the latest request of the kind, or an empty one (id -1) when there was none
  Request last(const QString& kind) const
  {
    const Request* r = find(kind);
    if (r != nullptr) {
      return *r;
    }
    Request none;
    none.id = -1;
    return none;
  }

  const Request* find(const QString& kind) const
  {
    for (auto it = requests.rbegin(); it != requests.rend(); ++it) {
      if (it->kind == kind) {
        return &*it;
      }
    }
    return nullptr;
  }

  QString userAgent() override { return agent; }

  // replies the test made, given out in turn before the network is asked
  std::deque<QNetworkReply*> scripted;

  QNetworkReply* get(const QNetworkRequest& request) override
  {
    ++gets;
    requestedUrls.push_back(request.url());
    lastRequest = request;
    if (!scripted.empty()) {
      QNetworkReply* reply = scripted.front();
      scripted.pop_front();
      return reply;
    }
    QNetworkRequest sent = request;
    QUrl url             = request.url();
    if (url.scheme() == "https" && httpsPort != 0) {
      url.setScheme("http");
      url.setHost("127.0.0.1");
      url.setPort(httpsPort);
      sent.setUrl(url);
    }
    lastSent = nam.get(sent);
    return lastSent;
  }

  int record(const QString& kind, const QString& game, int mod, int file, QObject* receiver,
             const QVariant& user, const QByteArray& hash = {})
  {
    Request r;
    r.kind     = kind;
    r.game     = game;
    r.modID    = mod;
    r.fileID   = file;
    r.receiver = receiver;
    r.userData = user;
    r.hash     = hash;
    r.id       = nextID++;
    requests.push_back(r);
    return r.id;
  }

  int requestDescription(QString game, int mod, QObject* receiver, QVariant user) override
  {
    return record("description", game, mod, 0, receiver, user);
  }
  int requestFiles(QString game, int mod, QObject* receiver, QVariant user) override
  {
    return record("files", game, mod, 0, receiver, user);
  }
  int requestFileInfo(QString game, int mod, int file, QObject* receiver,
                      QVariant user) override
  {
    return record("fileinfo", game, mod, file, receiver, user);
  }
  int requestDownloadURL(QString game, int mod, int file, QObject* receiver,
                         QVariant user) override
  {
    return record("url", game, mod, file, receiver, user);
  }
  int requestInfoFromMd5(QString game, QByteArray& hash, QObject* receiver,
                         QVariant user) override
  {
    return record("md5", game, 0, 0, receiver, user, hash);
  }
  std::vector<std::pair<QString, QString>> gameChoices(const MOBase::IPluginGame*) override
  {
    return choices;
  }
  QString modURL(int modID, const QString& gameName) const override
  {
    return QString("https://nexus.test/%1/mods/%2").arg(gameName).arg(modID);
  }
  void modIDFromFileName(const QString&, int& modID) const override
  {
    modID = modIDFromName;
    if (whileAsking) {
      whileAsking();
    }
  }
  void setPluginContainer(PluginContainer* c) override { container = c; }

  MOBase::IPluginGame* game(const QString& name) const override
  {
    const auto it = games.find(name.toLower());
    return it == games.end() ? nullptr : it->second;
  }
  std::vector<MOBase::IPluginGame*> allGames() const override
  {
    std::vector<MOBase::IPluginGame*> all;
    for (const auto& [name, game] : games) {
      if (std::find(all.begin(), all.end(), game) == all.end()) {
        all.push_back(game);
      }
    }
    all.push_back(nullptr);  // a plugin slot without a plugin is skipped
    return all;
  }
  ServerList servers() const override { return serverList; }
  QStringList supportedExtensions() const override { return extensions; }
  void requestCollection(const QString& url) override { collections.push_back(url); }
  QHash<QString, QString> installedArchives() const override { return installed; }

  std::optional<int> askModID(QWidget*) override
  {
    if (whileAsking) {
      whileAsking();
    }
    if (modIDAnswers.empty()) {
      return std::nullopt;
    }
    auto answer = modIDAnswers.front();
    modIDAnswers.pop_front();
    return answer;
  }
  std::optional<QVariant> choose(const QString& question,
                                 const std::vector<Choice>& options) override
  {
    asked.push_back(question);
    offered.push_back(options);
    if (whileAsking) {
      whileAsking();
    }
    if (chooseAnswers.empty()) {
      return std::nullopt;
    }
    auto answer = chooseAnswers.front();
    chooseAnswers.pop_front();
    return answer;
  }
  void announce(const QString& text) override { announced.push_back(text); }
  void open(const QString& path) override { opened.push_back(path); }
  void openUrl(const QUrl& url) override { openedUrls.push_back(url); }
  void explore(const QString& path) override { explored.push_back(path); }
};
}  // namespace dltest
