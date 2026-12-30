#pragma once

#include "wabbajackhttp.h"
#include "wabbajacknetwork.h"

#include <QFutureWatcher>
#include <QHostInfo>
#include <QNetworkReply>
#include <QPointer>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <cstring>

namespace Wabbajack
{

// QNetworkAccessManager doesn't expose its connected peer before sending the
// request. Keep the queue's QNetworkReply API but own one socket per HTTPS hop.
// The original name is used for both SNI and certificate verification even
// though connectToHost receives only a checked numeric address.
class DownloadSocket final : public QSslSocket
{
public:
  using QSslSocket::QSslSocket;

  void startTls(const QString& host)
  {
    const auto name = QString::fromLatin1(QUrl::toAce(host));
    auto config = sslConfiguration();
    config.setSslOption(QSsl::SslOptionDisableServerNameIndication, false);
    config.setAllowedNextProtocols({QByteArrayLiteral("http/1.1")});
    setSslConfiguration(config);
    setPeerName(name);
    setPeerVerifyName(name);
    setPeerVerifyMode(QSslSocket::VerifyPeer);
    startClientEncryption();
  }
};

class DownloadReply final : public QNetworkReply
{
public:
  DownloadReply(QNetworkAccessManager& network, const QNetworkRequest& req)
      : QNetworkReply(&network), m_network(network)
  {
    setRequest(req);
    setUrl(req.url());
    setOperation(QNetworkAccessManager::GetOperation);
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    m_idle.setSingleShot(true);
    m_idle.setInterval(req.transferTimeout() > 0 ? req.transferTimeout() : 60000);
    connect(&m_idle, &QTimer::timeout, this, [this] { finish(TimeoutError); });
    m_nextAddress.setSingleShot(true);
    connect(&m_nextAddress, &QTimer::timeout, this, &DownloadReply::connectNext);
    connect(this, &QNetworkReply::redirectAllowed, this, [this] { m_allowed = true; });
  }

  ~DownloadReply() override { stopNetwork(); }

  void abort() override { finish(OperationCanceledError); }

  qint64 bytesAvailable() const override
  {
    return QNetworkReply::bytesAvailable() + m_pending.size();
  }

  void startHop()
  {
    if (isFinished()) {
      return;
    }
    m_idle.start();
    // Neither a manager-specific proxy nor an application/system proxy can
    // prove the origin's IP. Never silently bypass it or start a DNS lookup.
    const auto type = m_network.proxy().type();
    if (!isHttpsServer(url()) || url().host() != request().url().host() ||
        m_network.proxyFactory() != nullptr ||
        (type != QNetworkProxy::DefaultProxy && type != QNetworkProxy::NoProxy)) {
      finish(ContentAccessDenied);
      return;
    }
    // Resolving a proxy auto-configuration script may block on Windows.
    auto* proxy = new QFutureWatcher<bool>(this);
    connect(proxy, &QFutureWatcherBase::finished, this, [this, proxy] {
      proxy->deleteLater();
      if (isFinished()) {
        return;
      }
      if (!proxy->result()) {
        finish(ContentAccessDenied);
        return;
      }
      const auto name = QString::fromLatin1(QUrl::toAce(url().host()));
      m_lookup = QHostInfo::lookupHost(name, this, &DownloadReply::resolved);
      if (m_lookup < 0) {
        finish(HostNotFoundError);
      }
    });
    proxy->setFuture(QtConcurrent::run([target = url()] {
      return allowsDirectDownload(
          QNetworkProxyFactory::proxyForQuery(QNetworkProxyQuery(target)));
    }));
  }

protected:
  qint64 readData(char* destination, qint64 maximum) override
  {
    if (m_pending.isEmpty()) {
      return isFinished() ? -1 : 0;
    }
    const auto size = qMin<qint64>(m_pending.size(), maximum);
    if (size > 0) {
      std::memcpy(destination, m_pending.constData(), std::size_t(size));
      m_pending.remove(0, size);
    }
    return size;
  }

private:
  QNetworkAccessManager& m_network;
  QTimer m_idle;
  QTimer m_nextAddress;
  int m_lookup = -1;
  QList<QHostAddress> m_candidates;
  QHostAddress m_selected;
  DownloadSocket* m_socket = nullptr;
  bool m_connected = false;
  bool m_sent = false;
  bool m_allowed = false;
  int m_redirects = 0;
  DownloadResponse m_response;
  QByteArray m_pending;
  qint64 m_received = 0;

  void stopNetwork()
  {
    m_idle.stop();
    m_nextAddress.stop();
    if (m_lookup >= 0) {
      QHostInfo::abortHostLookup(m_lookup);
      m_lookup = -1;
    }
    dropSocket();
  }

  void dropSocket()
  {
    if (m_socket) {
      m_socket->disconnect(this);
      m_socket->abort();
      m_socket->deleteLater();
      m_socket = nullptr;
    }
    m_connected = m_sent = false;
  }

  void finish(NetworkError error = NoError)
  {
    if (isFinished()) {
      return;
    }
    setFinished(true);
    stopNetwork();
    if (error != NoError) {
      // Do not put signed request URLs into diagnostics.
      setError(error, QStringLiteral("Wabbajack HTTPS (%1)").arg(int(error)));
      emit errorOccurred(error);
    }
    emit finished();
  }

  void resolved(const QHostInfo& info)
  {
    m_lookup = -1;
    if (isFinished()) {
      return;
    }
    m_candidates = info.addresses();
    if (info.error() != QHostInfo::NoError || m_candidates.isEmpty()) {
      finish(HostNotFoundError);
    } else if (!arePublicDownloadAddresses(m_candidates)) {
      finish(ContentAccessDenied);
    } else {
      connectNext();
    }
  }

  bool peerMatches() const
  {
    return m_socket->peerPort() == 443 &&
           matchesDownloadPeer(m_selected, m_socket->peerAddress());
  }

  void connectNext()
  {
    dropSocket();
    m_selected = m_candidates.takeFirst();
    m_socket   = new DownloadSocket(this);
    m_socket->setProxy(QNetworkProxy::NoProxy);
    m_socket->setReadBufferSize(128 * 1024);
    connect(m_socket, &QSslSocket::connected, this, [this] {
      m_nextAddress.stop();
      m_connected = true;
      if (!peerMatches()) {
        finish(ContentAccessDenied);
        return;
      }
      m_socket->startTls(url().host());
    });
    connect(m_socket, &QSslSocket::encrypted, this, &DownloadReply::sendGet);
    connect(m_socket, &QSslSocket::readyRead, this, [this] { receive(false); });
    connect(m_socket, &QSslSocket::disconnected, this, [this] {
      if (m_sent) {
        receive(true);
      } else {
        finish(RemoteHostClosedError);
      }
    });
    connect(m_socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
      if (!m_connected && !m_candidates.isEmpty()) {
        dropSocket();
        m_nextAddress.start(0);
      } else if (e == QAbstractSocket::SslHandshakeFailedError) {
        finish(SslHandshakeFailedError);
      } else if (e != QAbstractSocket::RemoteHostClosedError || !m_sent) {
        finish(UnknownNetworkError);
      }  // disconnected drains the final plaintext on an orderly peer close.
    });
    if (!m_candidates.isEmpty()) {
      m_nextAddress.start(5000);
    }
    m_socket->connectToHost(m_selected, 443);
  }

  void sendGet()
  {
    if (m_sent || !m_connected || !m_socket->isEncrypted() ||
        m_socket->peerCertificate().isNull()) {
      finish(SslHandshakeFailedError);
      return;
    }
    const auto bytes = downloadGetBytes(request(), url());
    if (bytes.isEmpty() || !peerMatches()) {
      finish(ContentAccessDenied);
      return;
    }
    m_sent = true;
    m_idle.start();
    if (m_socket->write(bytes) != bytes.size()) {
      finish(UnknownNetworkError);
    }
  }

  void redirect()
  {
    const auto location = m_response.header("Location");
    const auto reference = QUrl::fromEncoded(location, QUrl::StrictMode);
    const auto target = url().resolved(reference);
    if (!reference.isValid() || reference.isEmpty() || !isHttpsServer(target) ||
        target.host() != request().url().host()) {
      finish(ContentAccessDenied);
      return;
    }
    if (++m_redirects > qMin(10, request().maximumRedirectsAllowed())) {
      finish(TooManyRedirectsError);
      return;
    }
    // The existing queue and gallery policies approve synchronously. Discard
    // this connection and its body, even for an unchanged host.
    dropSocket();
    m_allowed = false;
    emit redirected(target);
    if (isFinished()) {
      return;
    }
    if (!m_allowed) {
      finish(ContentAccessDenied);
      return;
    }
    setUrl(target);
    m_response = DownloadResponse();
    QTimer::singleShot(0, this, &DownloadReply::startHop);
  }

  bool headersReady()
  {
    const auto code = m_response.status();
    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
      redirect();
      return false;
    }
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
    if (code != 200 && code != 206) {
      finish(UnknownContentError);
      return false;
    }
    if (m_response.length() >= 0) {
      setHeader(QNetworkRequest::ContentLengthHeader, m_response.length());
    }
    for (const auto* name : {"Content-Type", "Content-Range"}) {
      const auto value = m_response.header(name);
      if (!value.isEmpty()) {
        setRawHeader(name, value);
      }
    }
    emit metaDataChanged();
    return !isFinished();
  }

  void receive(bool closed)
  {
    if (!m_sent) {
      finish(ProtocolFailure);
      return;
    }
    m_idle.start();
    QByteArray wire, chunk;
    using Event = DownloadResponse::Event;
    for (;;) {
      if (wire.isEmpty() && m_socket->bytesAvailable() > 0) {
        wire = m_socket->read(64 * 1024);
        if (wire.isEmpty()) {
          finish(RemoteHostClosedError);
          return;
        }
      }
      switch (m_response.next(wire, chunk, closed && m_socket->bytesAvailable() == 0)) {
      case Event::NeedMore:
        if (m_socket->bytesAvailable() == 0) {
          return;
        }
        break;
      case Event::Headers:
        if (!headersReady()) {
          return;
        }
        break;
      case Event::Body:
        // Direct downloads drain each chunk to disk. A buffered gallery
        // response or part must also fit the existing maximum part size.
        if (m_pending.size() + chunk.size() > 64 * 1024 * 1024) {
          finish(ProtocolFailure);
          return;
        }
        m_pending.append(chunk);
        m_received += chunk.size();
        emit readyRead();
        if (isFinished()) {
          return;
        }
        emit downloadProgress(m_received, m_response.length());
        if (isFinished()) {
          return;
        }
        break;
      case Event::End:
        finish();
        return;
      case Event::Invalid:
        finish(ProtocolFailure);
        return;
      }
    }
  }
};

// Keep gallery thumbnails and repository lookups bounded just as the manager
// bounds its connections. A queued reply can be aborted before it starts.
class DownloadPool final : public QObject
{
public:
  explicit DownloadPool(QNetworkAccessManager& network) : QObject(&network) {}

  void enqueue(DownloadReply* reply)
  {
    m_waiting.append(reply);
    QTimer::singleShot(0, this, &DownloadPool::pump);
  }

private:
  QList<QPointer<DownloadReply>> m_waiting;
  int m_active = 0;

  void pump()
  {
    while (m_active < 6 && !m_waiting.isEmpty()) {
      const auto reply = m_waiting.takeFirst();
      if (!reply || reply->isFinished()) {
        continue;
      }
      ++m_active;
      connect(reply.data(), &QNetworkReply::finished, this, [this] {
        --m_active;
        QTimer::singleShot(0, this, &DownloadPool::pump);
      });
      reply->startHop();
    }
  }
};

}  // namespace Wabbajack
