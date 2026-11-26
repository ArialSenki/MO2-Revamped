// MO2 Revamped: the fakes of nexus_test (not shipped): a small HTTP server on 127.0.0.1 that
// stands in for Nexus' API and OAuth endpoints (it reads request bodies, records every
// request, and a route can answer, stay silent, cut the connection or send odd replies),
// and a WebSocket server for the sign-in (SSO) of nxmaccessmanager.cpp.
#pragma once

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>

#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace nxtest
{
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

struct Req
{
  QByteArray method;
  QByteArray target;  // path and query
  QByteArray body;
  QMap<QByteArray, QByteArray> headers;  // names in lower case

  QByteArray path() const { return target.split('?').value(0); }
  QByteArray query() const { return target.contains('?') ? target.mid(target.indexOf('?') + 1) : QByteArray(); }
  QByteArray header(const char* name) const { return headers.value(QByteArray(name).toLower()); }
};

using Headers = QList<QPair<QByteArray, QByteArray>>;

class Server : public QTcpServer
{
public:
  using Handler = std::function<void(QTcpSocket*, const Req&)>;

  // "METHOD /path" (the path without the query)
  std::map<QByteArray, Handler> routes;
  std::vector<Req> seen;
  std::vector<QPointer<QTcpSocket>> held;  // connections a route left open

  Server()
  {
    QObject::connect(this, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket* socket = nextPendingConnection()) {
        socket->setParent(this);
        QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
          m_buffers[socket].append(socket->readAll());
          tryDispatch(socket);
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QObject::destroyed, this, [this, socket] {
          m_buffers.remove(socket);
        });
      }
    });
    listen(QHostAddress::LocalHost, 0);
  }

  QString base() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }

  int hits(const QByteArray& method, const QByteArray& path) const
  {
    int n = 0;
    for (const auto& r : seen) {
      if (r.method == method && r.path() == path) {
        ++n;
      }
    }
    return n;
  }

  const Req* last(const QByteArray& method, const QByteArray& path) const
  {
    for (auto it = seen.rbegin(); it != seen.rend(); ++it) {
      if (it->method == method && it->path() == path) {
        return &*it;
      }
    }
    return nullptr;
  }

  void clear() { seen.clear(); }

  static void send(QTcpSocket* socket, int status, const QByteArray& body,
                   const Headers& headers = {}, bool withLength = true)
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

  static void json(QTcpSocket* socket, int status, const QByteArray& body,
                   Headers headers = {})
  {
    headers.push_back(std::pair<QByteArray, QByteArray>("Content-Type", "application/json"));
    send(socket, status, body, headers);
  }

private:
  QMap<QTcpSocket*, QByteArray> m_buffers;

  void tryDispatch(QTcpSocket* socket)
  {
    const QByteArray& buffer = m_buffers[socket];
    const int end            = buffer.indexOf("\r\n\r\n");
    if (end < 0) {
      return;
    }
    const QList<QByteArray> lines = buffer.left(end).split('\n');
    Req request;
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    request.method                = first.value(0);
    request.target                = first.value(1);
    for (int i = 1; i < lines.size(); ++i) {
      const int colon = lines[i].indexOf(':');
      if (colon > 0) {
        request.headers.insert(lines[i].left(colon).trimmed().toLower(),
                               lines[i].mid(colon + 1).trimmed());
      }
    }
    const int length = request.headers.value("content-length").toInt();
    if (buffer.size() < end + 4 + length) {
      return;
    }
    request.body = buffer.mid(end + 4, length);
    m_buffers.remove(socket);
    seen.push_back(request);

    const auto it = routes.find(request.method + " " + request.path());
    if (it == routes.end()) {
      send(socket, 404, "not found");
    } else {
      it->second(socket, request);
    }
  }
};

// a WebSocket server that stands in for Nexus' sign-in (SSO) service
class SsoServer : public QObject
{
public:
  std::function<void(QWebSocket*, const QString&)> onMessage;
  std::function<void(QWebSocket*)> onConnect;
  QWebSocket* client = nullptr;
  QStringList received;

  SsoServer() : m_server("sso-test", QWebSocketServer::NonSecureMode)
  {
    m_server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&m_server, &QWebSocketServer::newConnection, this, [this] {
      client = m_server.nextPendingConnection();
      QObject::connect(client, &QWebSocket::textMessageReceived, this, [this](const QString& m) {
        received.push_back(m);
        if (onMessage) {
          onMessage(client, m);
        }
      });
      if (onConnect) {
        onConnect(client);
      }
    });
  }

  ~SsoServer() override { m_server.close(); }

  QString url() const { return QString("ws://127.0.0.1:%1").arg(m_server.serverPort()); }

private:
  QWebSocketServer m_server;
};
}  // namespace nxtest
