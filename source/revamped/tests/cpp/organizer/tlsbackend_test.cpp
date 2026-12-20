// MO2 Revamped: the TLS backend of the release (not shipped). Arguments: the source
// folder (revamped\installer\Copy-QtRuntime.ps1 names the Qt TLS plugins the release
// ships), Qt's plugin folder and a folder with OpenSSL's libraries, which the release
// ships too (for Python). With Qt's OpenSSL backend, signing in to Nexus failed on some
// computers with an SSL error once Nexus' certificate came from Let's Encrypt's new
// roots (MO 2403); Windows' own (Schannel) finds them. No network: a local server.
// Build and run: coverage.ps1 in this folder.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtNetwork/QSslSocket>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <Windows.h>

#include <cstdio>

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL %s\n", what);
  }
}

// the TLS plugins Copy-QtRuntime.ps1 puts into the release
QStringList shippedTlsPlugins(const QString& source)
{
  QFile script(source + "/revamped/installer/Copy-QtRuntime.ps1");
  QStringList plugins;
  if (!script.open(QIODevice::ReadOnly)) {
    check(false, "Copy-QtRuntime.ps1 can't be read");
    return plugins;
  }
  static const QRegularExpression tls(QStringLiteral(R"('tls\\(\w+\.dll)')"));
  auto it = tls.globalMatch(QString::fromUtf8(script.readAll()));
  while (it.hasNext()) {
    plugins.append(it.next().captured(1));
  }
  return plugins;
}
}  // namespace

int main(int argc, char** argv)
{
  if (argc < 4) {
    std::printf("usage: tlsbackend_test <source> <Qt plugins> <OpenSSL libraries>\n");
    return 2;
  }
  // OpenSSL's libraries can be found, as they can beside MO2's (dlls\)
  const QString openssl = QString::fromLocal8Bit(argv[3]);
  ::SetEnvironmentVariableW(
      L"PATH", reinterpret_cast<LPCWSTR>(
                   (QDir::toNativeSeparators(openssl) + ";" + qEnvironmentVariable("PATH")).utf16()));
  QCoreApplication app(argc, argv);

  const QStringList plugins = shippedTlsPlugins(QString::fromLocal8Bit(argv[1]));
  check(plugins.contains("qschannelbackend.dll"), "the release ships Schannel's backend");
  check(!plugins.contains("qopensslbackend.dll"), "the release ships no OpenSSL backend for Qt");

  // the plugin folder of the release: these TLS plugins only
  QTemporaryDir temp;
  const QString qtPlugins = QString::fromLocal8Bit(argv[2]);
  QDir().mkpath(temp.path() + "/tls");
  for (const QString& plugin : plugins) {
    check(QFile::copy(qtPlugins + "/tls/" + plugin, temp.path() + "/tls/" + plugin),
          "a TLS plugin copied");
  }
  // OpenSSL's libraries beside them, where Qt looks (MO2 has them beside
  // ModOrganizer.exe and in dlls\)
  for (const char* library : {"libssl-3-x64.dll", "libcrypto-3-x64.dll"}) {
    QFile::copy(openssl + "/" + library, temp.path() + "/" + library);
  }
  ::SetDllDirectoryW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(temp.path()).utf16()));
  QCoreApplication::setLibraryPaths({temp.path()});

  const QStringList backends = QSslSocket::availableBackends();
  std::printf("backends: %s, active: %s, library: %s\n", qUtf8Printable(backends.join(", ")),
              qUtf8Printable(QSslSocket::activeBackend()),
              qUtf8Printable(QSslSocket::sslLibraryVersionString()));
  check(QSslSocket::activeBackend() == "schannel", "Schannel is the active backend");
  check(QSslSocket::supportsSsl(), "TLS is supported");
  check(QSslSocket::isProtocolSupported(QSsl::TlsV1_2), "TLS 1.2 is supported");
  check(QSslSocket::isClassImplemented(QSsl::ImplementedClass::Socket), "TLS sockets");
  check(QSslSocket::isClassImplemented(QSsl::ImplementedClass::Certificate),
        "certificates");

  // a connection starts a TLS handshake without any network: the server gets the
  // client's hello (a handshake record, 0x16 0x03) and closes; the client says so
  QTcpServer server;
  check(server.listen(QHostAddress::LocalHost), "a local server");
  QByteArray hello;
  QObject::connect(&server, &QTcpServer::newConnection, [&] {
    QTcpSocket* peer = server.nextPendingConnection();
    QObject::connect(peer, &QTcpSocket::readyRead, [&, peer] {
      hello += peer->readAll();
      if (hello.size() >= 2) {
        peer->write("HTTP/1.0 400 Bad Request\r\n\r\n");
        peer->disconnectFromHost();
      }
    });
  });
  QSslSocket client;
  bool ended = false;
  QAbstractSocket::SocketError error = QAbstractSocket::UnknownSocketError;
  QObject::connect(&client, &QAbstractSocket::errorOccurred, [&](QAbstractSocket::SocketError e) {
    error = e;
    ended = true;
  });
  QObject::connect(&client, &QSslSocket::encrypted, [&] { ended = true; });
  client.connectToHostEncrypted("127.0.0.1", server.serverPort());
  QElapsedTimer timer;
  timer.start();
  while (!ended && timer.elapsed() < 20000) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  }
  std::printf("handshake ended: %d, error %d (%s)\n", ended, static_cast<int>(error),
              qUtf8Printable(client.errorString()));
  check(ended, "the handshake ended in time");
  check(hello.size() >= 2 && hello.at(0) == 0x16 && hello.at(1) == 0x03,
        "the client sent a TLS hello");
  check(!client.isEncrypted(), "nothing was encrypted with a server that speaks no TLS");
  check(error == QAbstractSocket::SslHandshakeFailedError ||
            error == QAbstractSocket::RemoteHostClosedError,
        "the handshake failed as it should");

  std::printf("tlsbackend_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
