#pragma once

#include <QHostAddress>
#include <QNetworkProxy>
#include <QNetworkRequest>
#include <QUrl>

#include <algorithm>

namespace Wabbajack
{

// The initial URL and each redirect must first meet the origin policy.
bool isHttpsServer(const QUrl& url);

// QHostAddress::isGlobal() alone includes private and special-use networks.
// Treat IPv4-mapped addresses exactly like their IPv4 equivalents.
inline bool isPublicDownloadAddress(const QHostAddress& address)
{
  if (address.isNull() || !address.scopeId().isEmpty()) {
    return false;
  }
  bool v4 = false;
  const quint32 ip = address.toIPv4Address(&v4);
  if (v4 && address.isEqual(QHostAddress(ip), QHostAddress::ConvertV4MappedToIPv4)) {
    const quint32 a = ip >> 24, b = (ip >> 16) & 255, c = (ip >> 8) & 255;
    return a != 0 && a != 10 && a != 127 && a < 224 &&
           !(a == 100 && b >= 64 && b < 128) && !(a == 169 && b == 254) &&
           !(a == 172 && b >= 16 && b < 32) &&
           !(a == 192 && (b == 168 || (b == 0 && (c == 0 || c == 2)) ||
                          (b == 88 && c == 99))) &&
           !(a == 198 && (b == 18 || b == 19 || (b == 51 && c == 100))) &&
           !(a == 203 && b == 0 && c == 113);
  }
  // Only global unicast 2000::/3, excluding protocol assignments including
  // Teredo, documentation, 6to4 and the retired 6bone block.
  const auto v6 = address.toIPv6Address();
  return (v6[0] & 0xe0) == 0x20 &&
         !(v6[0] == 0x20 && v6[1] == 0x01 &&
           (v6[2] <= 0x01 || (v6[2] == 0x0d && v6[3] == 0xb8))) &&
         !(v6[0] == 0x20 && v6[1] == 0x02) &&
         !(v6[0] == 0x3f && (v6[1] == 0xfe || (v6[1] == 0xff && v6[2] < 0x10)));
}

inline bool arePublicDownloadAddresses(const QList<QHostAddress>& addresses)
{
  return !addresses.isEmpty() &&
         std::all_of(addresses.cbegin(), addresses.cend(), isPublicDownloadAddress);
}

inline bool matchesDownloadPeer(const QHostAddress& candidate, const QHostAddress& peer)
{
  return isPublicDownloadAddress(candidate) && isPublicDownloadAddress(peer) &&
         candidate.isEqual(peer, QHostAddress::ConvertV4MappedToIPv4);
}

inline bool allowsDirectDownload(const QList<QNetworkProxy>& proxies)
{
  return !proxies.isEmpty() &&
         std::all_of(proxies.cbegin(), proxies.cend(), [](const QNetworkProxy& proxy) {
           return proxy.type() == QNetworkProxy::NoProxy;
         });
}

// Keep the signed, encoded path and query. The validated name (never the
// selected IP) is the HTTP authority just as it is the TLS server name.
inline QByteArray downloadGetBytes(const QNetworkRequest& request, const QUrl& url)
{
  QByteArray path = url.path(QUrl::FullyEncoded).toLatin1();
  if (path.isEmpty()) {
    path = "/";
  }
  if (url.hasQuery()) {
    path += '?' + url.query(QUrl::FullyEncoded).toLatin1();
  }
  const QByteArray host = QUrl::toAce(url.host());
  if (host.isEmpty() || !path.startsWith('/')) {
    return {};
  }
  QByteArray data = "GET " + path + " HTTP/1.1\r\nHost: " + host +
                    "\r\nConnection: close\r\nAccept-Encoding: identity\r\n";
  for (const auto& name : request.rawHeaderList()) {
    const auto key = name.toLower();
    if (key == "host" || key == "connection" || key == "accept-encoding" ||
        key == "transfer-encoding" || key == "content-length") {
      continue;
    }
    const auto value = request.rawHeader(name);
    if (name.contains('\r') || name.contains('\n') || name.contains(':') ||
        name.contains('\0') || data.size() + name.size() + value.size() > 65536 ||
        value.contains('\r') || value.contains('\n') || value.contains('\0')) {
      return {};
    }
    data += name + ": " + value + "\r\n";
  }
  data += "\r\n";
  return data.size() <= 65536 ? data : QByteArray();
}

}  // namespace Wabbajack
