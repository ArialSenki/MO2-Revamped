#include "wabbajackdownloads.h"

#include "wabbajackdownloadhost.h"
#include "wabbajackreply.h"

#include <log.h>
#include <utility.h>

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

#include <limits>
#include <zlib.h>

using namespace MOBase;

namespace Wabbajack
{

namespace
{

// at most this many archives download at the same time
constexpr int MaxParallel = 3;
// tries of an archive after a failure that may pass (the network), in one run
constexpr int MaxRetries = 3;
// tries of one part of a file from Wabbajack's servers
constexpr int MaxPartRetries = 4;
// a part of a file on Wabbajack's servers is held in memory until its hash is
// checked; the real ones are 2 MB, and three download at once
constexpr qint64 MaxCdnPart = 64LL * 1024 * 1024;
// a Nexus link not answered in this time is given up (the request was lost)
constexpr qint64 NexusAnswerMs = 180000;

bool boundedSize(const Archive& archive)
{
  return archive.size > 0 && archive.size <= DownloadLimits::maxArchiveBytes;
}

// Zero is allowed in the list for a file supplied by hand, but not on disk.
// Keep the download, hash cache and file picker in step with the installer.
QString archiveSizeProblem(qint64 bytes)
{
  if (bytes > DownloadLimits::maxArchiveBytes) {
    return QCoreApplication::translate("Wabbajack::DownloadQueue",
                                       "This archive exceeds the size limit of %1.")
        .arg(localizedByteSize(DownloadLimits::maxArchiveBytes));
  }
  if (bytes <= 0) {
    return QCoreApplication::translate("Wabbajack::DownloadQueue",
                                       "The archive is empty.");
  }
  return {};
}

qint64 addPending(qint64 pending, qint64 size, qint64 received)
{
  if (size <= 0 || received >= size) {
    return pending;
  }
  const qint64 extra = size - qMax<qint64>(received, 0);
  const qint64 limit = std::numeric_limits<qint64>::max();
  return extra > limit - pending ? limit : pending + extra;
}

constexpr char PartSuffix[]  = ".mo2r-part";
constexpr char StateFolder[] = ".mo2r";

QString stateFolder(const QString& folder)
{
  return QDir(folder).filePath(QString::fromLatin1(StateFolder));
}

// why a name from the list can't be a file of the downloads folder; empty when
// it can: no folders, nothing that leads out, nothing Windows refuses, none of
// the names this folder uses for itself
QString nameProblem(const QString& name)
{
  static const QRegularExpression device(
      QStringLiteral("^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\..*)?$"),
      QRegularExpression::CaseInsensitiveOption);
  static const QString forbidden = QStringLiteral("/\\:<>\"|?*");
  bool bad = name.isEmpty() || name == u"." || name == u".." ||
             name.endsWith(u'.') || name.endsWith(u' ') ||
             name.compare(QString::fromLatin1(StateFolder), Qt::CaseInsensitive) == 0 ||
             name.endsWith(QString::fromLatin1(PartSuffix), Qt::CaseInsensitive) ||
             device.match(name).hasMatch();
  for (const QChar c : name) {
    if (bad) {
      break;
    }
    bad = c.unicode() < 32 || forbidden.contains(c);
  }
  return bad ? QCoreApplication::translate(
                   "Wabbajack::DownloadQueue",
                   "The list gives this archive a name that can't be a file.")
             : QString();
}

}  // namespace

// Wabbajack's old CDN host names, as its own downloader maps them
QUrl cdnUrl(const QString& url)
{
  QUrl u(url, QUrl::TolerantMode);
  static const QHash<QString, QString> remaps = {
      {"wabbajack.b-cdn.net", "authored-files.wabbajack.org"},
      {"wabbajack-mirror.b-cdn.net", "mirror.wabbajack.org"}};
  const QString host = u.host().toLower();
  if (remaps.contains(host)) {
    u.setHost(remaps.value(host));
  }
  return u;
}

// The name policy also applies to the links supplied by Nexus. DownloadReply
// separately verifies DNS candidates and the peer on the actual TLS socket.
bool isHttpsServer(const QUrl& url)
{
  if (!url.isValid() || url.scheme() != u"https" || url.port(443) != 443 ||
      url.authority().contains(u'@') || isLocalNetworkAddress(url)) {
    return false;
  }
  const QString host = url.host();
  QHostAddress literal;
  return host.contains(u'.') && !host.endsWith(u'.') && !literal.setAddress(host);
}

bool isWabbajackCdnHost(const QUrl& url)
{
  return isHttpsServer(url) && (url.host() == u"authored-files.wabbajack.org" ||
                               url.host() == u"mirror.wabbajack.org");
}

bool isGallerySource(const QUrl& url)
{
  return url.host() == u"raw.githubusercontent.com" ? isHttpsServer(url)
                                                   : isWabbajackCdnHost(url);
}

QNetworkReply* verifiedGet(QNetworkAccessManager& network, const QNetworkRequest& request)
{
  DownloadPool* pool = nullptr;
  for (auto* child : network.children()) {
    if ((pool = dynamic_cast<DownloadPool*>(child))) {
      break;
    }
  }
  if (!pool) {
    pool = new DownloadPool(network);
  }
  auto* reply = new DownloadReply(network, request);
  pool->enqueue(reply);
  return reply;
}

QNetworkReply* guardGalleryRedirects(QNetworkReply* reply, const QUrl& origin)
{
  // Capture the initial name. The reply URL can already have changed when
  // the redirected signal fires. Check every hop before allowing Qt to send it.
  QObject::connect(reply, &QNetworkReply::redirected, reply,
                   [reply, host = origin.host()](const QUrl& to) {
    if (!isGallerySource(to) || to.host() != host) {
      reply->abort();
      return;
    }
    emit reply->redirectAllowed();
  });
  return reply;
}

// a gzip stream, whole; nullopt when damaged or larger than a definition can be
std::optional<QByteArray> gunzip(const QByteArray& data)
{
  z_stream z{};
  if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) {
    return std::nullopt;  // cov-exclude: inflateInit2 fails only without memory
  }
  QByteArray out;
  char buffer[64 * 1024];
  z.next_in  = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
  z.avail_in = uInt(data.size());
  int r      = Z_OK;
  while (r == Z_OK) {
    z.next_out  = reinterpret_cast<Bytef*>(buffer);
    z.avail_out = sizeof(buffer);
    r           = inflate(&z, Z_NO_FLUSH);
    if (r != Z_OK && r != Z_STREAM_END) {
      inflateEnd(&z);
      return std::nullopt;
    }
    out.append(buffer, qsizetype(sizeof(buffer) - z.avail_out));
    if (out.size() > 64 * 1024 * 1024) {  // a definition is a few KB
      inflateEnd(&z);
      return std::nullopt;
    }
  }
  inflateEnd(&z);
  return out;
}

// why a request failed, in the user's language: Qt's own texts are English
// only ("Operation canceled", "Host ... not found"); its words go to the log
QString networkErrorText(int httpStatus, QNetworkReply::NetworkError error,
                         const QString& raw)
{
  auto tr = [](const char* text) {
    return QCoreApplication::translate("Wabbajack::DownloadQueue", text);
  };
  log::debug("wabbajack: request failed: HTTP {}, error {}: {}", httpStatus, int(error), raw);
  if (httpStatus == 401 || httpStatus == 403) {
    return tr("The server refused the download (HTTP %1).").arg(httpStatus);
  }
  if (httpStatus == 404 || httpStatus == 410) {
    return tr("The file isn't on the server any more (HTTP %1).").arg(httpStatus);
  }
  if (httpStatus == 429) {
    return tr("The server asks to wait: too many requests.");
  }
  if (httpStatus >= 500 && httpStatus < 600) {
    return tr("The server had a problem (HTTP %1).").arg(httpStatus);
  }
  switch (error) {
  case QNetworkReply::OperationCanceledError:
  case QNetworkReply::TimeoutError:
    return tr("The server stopped answering.");
  case QNetworkReply::ConnectionRefusedError:
  case QNetworkReply::RemoteHostClosedError:
  case QNetworkReply::HostNotFoundError:
  case QNetworkReply::TemporaryNetworkFailureError:
  case QNetworkReply::NetworkSessionFailedError:
  case QNetworkReply::UnknownNetworkError:
    return tr("The connection failed: no network, or the server can't be reached.");
  case QNetworkReply::SslHandshakeFailedError:
    return tr("The secure connection failed (a certificate problem).");
  default:
    break;
  }
  if (httpStatus >= 400) {
    return tr("The server answered with an error (HTTP %1).").arg(httpStatus);
  }
  return tr("Network error: %1").arg(raw);
}

QString networkErrorText(const QNetworkReply* reply)
{
  if (reply->error() == QNetworkReply::ContentAccessDenied &&
      !reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid()) {
    return QCoreApplication::translate(
        "Wabbajack::DownloadQueue",
        "MO2 Revamped can't verify the server's public address. Download the file manually.");
  }
  return networkErrorText(
      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->error(),
      reply->errorString());
}

namespace
{

QString speedText(qint64 bytesPerSecond)
{
  return QCoreApplication::translate("Wabbajack::DownloadQueue", "%1/s")
      .arg(localizedByteSize(qMax<qint64>(0, bytesPerSecond)));
}

// a header a direct download may send: a plain name, none that would carry
// credentials or change how the transfer works
bool isAllowedHeader(const QString& name)
{
  static const QRegularExpression token(QStringLiteral("^[!#$%&'*+.^_`|~0-9A-Za-z-]+$"));
  static const QSet<QString> refused = {
      "cookie",     "authorization",     "proxy-authorization", "host",
      "range",      "content-length",    "accept-encoding",     "connection",
      "transfer-encoding", "te",         "expect",              "upgrade",
      "keep-alive", "proxy-connection"};
  const QString lower = name.toLower();
  return token.match(name).hasMatch() && !refused.contains(lower) &&
         !lower.startsWith(u"if-") && !lower.startsWith(u"sec-") &&
         !lower.startsWith(u"proxy-");
}

// Reject visibly local targets even for links opened by hand. Automatic
// downloads also check DNS and the connected peer in DownloadReply.
bool isLocalAddressImpl(const QUrl& url);

bool isLocalAddress(const QUrl& url)
{
  return isLocalAddressImpl(url);
}

bool isLocalAddressImpl(const QUrl& url)
{
  QString host = url.host().toLower();
  // "localhost." is localhost
  while (host.endsWith(u'.')) {
    host.chop(1);
  }
  if (host.isEmpty() || host == u"localhost" || host.endsWith(u".localhost") ||
      host.endsWith(u".local")) {
    return true;
  }
  QHostAddress address;
  if (!address.setAddress(host)) {
    // MO2 Revamped: Windows also reads "127.1", "2130706433", "0x7f000001" and
    // "0177.0.0.1" as numbers QHostAddress refuses; a host of only digits,
    // dots and hex is no name a list's server has
    // (a public name ends in a label with letters: "cafe.be" stays a name)
    static const QRegularExpression numeric(QStringLiteral("^[0-9a-fx.]+$"));
    static const QRegularExpression digitsOrHex(QStringLiteral("^([0-9]+|0x[0-9a-f]+)$"));
    if (numeric.match(host).hasMatch() &&
        (!host.contains(u'.') || digitsOrHex.match(host.section(u'.', -1)).hasMatch())) {
      return true;
    }
    return false;  // a name
  }
  bool v4          = false;
  const quint32 ip = address.toIPv4Address(&v4);  // also ::ffff:a.b.c.d
  if (v4) {
    const quint32 a = ip >> 24, b = (ip >> 16) & 0xff;
    // also the carrier-grade NAT range, the benchmarking one and multicast
    // or reserved numbers (224 and up)
    return a == 0 || a == 10 || a == 127 || (a == 169 && b == 254) ||
           (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) ||
           (a == 100 && b >= 64 && b < 128) || (a == 198 && (b == 18 || b == 19)) ||
           a >= 224;
  }
  const Q_IPV6ADDR v6 = address.toIPv6Address();
  return address.isLoopback() || address == QHostAddress(QHostAddress::AnyIPv6) ||
         (v6[0] == 0xfe && (v6[1] & 0xc0) == 0x80) ||  // fe80::/10, link-local
         (v6[0] & 0xfe) == 0xfc;                       // fc00::/7, the local ones
}

}  // namespace

bool isManualWebLink(const QUrl& url)
{
  return url.isValid() && (url.scheme() == u"http" || url.scheme() == u"https") &&
         !url.authority().contains(u'@') && !isLocalAddress(url);
}

bool isLocalNetworkAddress(const QUrl& url)
{
  return isLocalAddressImpl(url);
}

// ---- the hash cache -------------------------------------------------------

HashCache::HashCache(const QString& folder)
{
  if (folder.isEmpty()) {
    return;
  }
  m_file = QDir(stateFolder(folder)).filePath("hashes.json");
  QFile f(m_file);
  if (!f.open(QIODevice::ReadOnly)) {
    return;
  }
  const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
  for (auto it = all.begin(); it != all.end(); ++it) {
    const QJsonObject o = it.value().toObject();
    bool ok             = false;
    const uint64_t hash = hashFromBase64(o.value("h").toString(), &ok);
    // files that are gone are left out here, once per folder, not at every save
    if (ok && QFileInfo::exists(it.key())) {
      m_known.insert(it.key(), Known{qint64(o.value("s").toDouble()),
                                     qint64(o.value("m").toDouble()), hash});
    }
  }
}

std::optional<uint64_t> HashCache::find(const QString& path) const
{
  const auto it = m_known.constFind(QDir::cleanPath(path).toLower());
  if (it == m_known.constEnd()) {
    return std::nullopt;
  }
  const QFileInfo fi(path);
  if (!fi.isFile() || fi.size() != it->size ||
      fi.lastModified().toMSecsSinceEpoch() != it->modified) {
    return std::nullopt;
  }
  return it->hash;
}

void HashCache::store(const QString& path, uint64_t hash)
{
  const QFileInfo fi(path);
  if (!fi.isFile() || m_file.isEmpty()) {
    return;
  }
  m_known.insert(QDir::cleanPath(path).toLower(),
                 Known{fi.size(), fi.lastModified().toMSecsSinceEpoch(), hash});
  m_dirty = true;
}

void HashCache::save()
{
  if (!m_dirty || m_file.isEmpty()) {
    return;
  }
  QJsonObject all;
  for (auto it = m_known.constBegin(); it != m_known.constEnd(); ++it) {
    all.insert(it.key(), QJsonObject{{"s", double(it->size)},
                                     {"m", double(it->modified)},
                                     {"h", hashToBase64(it->hash)}});
  }
  QDir().mkpath(QFileInfo(m_file).absolutePath());
  QSaveFile f(m_file);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
    if (f.commit()) {
      m_dirty = false;
    }
  }
}

// ---- a download -----------------------------------------------------------

struct DownloadQueue::Job
{
  // every job has its own id: a reply, a timer or a hash that finishes after
  // its job was replaced by another one for the same archive finds out so
  quint64 id = 0;
  QPointer<QNetworkReply> reply;
  QFile file;
  qint64 offset = 0;  // bytes in the part file when this request began
  QElapsedTimer shown;    // the last progress shown
  QElapsedTimer speedAt;  // the speed, measured over a second or so
  qint64 speedFrom = 0;
  qint64 speed     = 0;

  // Wabbajack's servers: the file's parts
  QString cdnBase;
  struct Part
  {
    int index;
    qint64 offset;
    qint64 size;
    uint64_t hash;
    bool done;
  };
  std::vector<Part> parts;
  std::size_t part = 0;  // the part being downloaded
  int partRetries  = 0;
  bool partFailed  = false;  // a part failed: the next ones go over HTTP/1.1
  QByteArray partData;

  // its hashing off the window's thread stops with the job (a pause, then
  // Download again, doesn't leave the old one reading the same file)
  std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
  ~Job() { cancel->store(true); }
};

// ---- the queue ------------------------------------------------------------

DownloadQueue::DownloadQueue(std::shared_ptr<const ModList> list, QString gameDirectory,
                             IWabbajackDownloadHost* host, QObject* parent)
    : QObject(parent), m_list(std::move(list)), m_gameDirectory(std::move(gameDirectory)),
      m_entries(m_list->archives.size()), m_badName(m_list->archives.size()),
      m_cache(std::make_unique<HashCache>()), m_host(host),
      m_cancelHash(std::make_shared<std::atomic_bool>(false))
{
  // the names: each one a file of the folder, and two archives never one file
  QSet<QString> seen;
  for (std::size_t n = 0; n < m_list->archives.size(); ++n) {
    const Archive& a = m_list->archives[n];
    if (a.source == Source::GameFile) {
      continue;
    }
    m_badName[n] = nameProblem(a.name);
    if (m_badName[n].isEmpty() && !a.isModOrganizer) {
      const QString key = a.name.toLower();
      if (seen.contains(key)) {
        m_badName[n] = tr("Another archive of the list has the same name.");
      }
      seen.insert(key);
    }
  }

  m_pump.setInterval(scaled(1000));
  connect(&m_pump, &QTimer::timeout, this, &DownloadQueue::pumpQueue);
  m_saveCache.setInterval(scaled(5000));
  m_saveCache.setSingleShot(true);
  connect(&m_saveCache, &QTimer::timeout, this, [this] {
    m_cache->save();
  });
  m_adoptRetry.setInterval(scaled(1000));
  m_adoptRetry.setSingleShot(true);
  connect(&m_adoptRetry, &QTimer::timeout, this, &DownloadQueue::nextAdoption);

  m_host->connectApi(
      this,
      [this](QVariant userData, QVariant resultData, int requestId) {
        onApiResult(userData, resultData, requestId);
      },
      [this](QString game, int mod, int file, QVariant userData, int requestId, int code,
             const QString& text) {
        onApiFailed(game, mod, file, userData, requestId, code, text);
      });
}

int DownloadQueue::scaled(qint64 ms) const
{
  return int(qMax<qint64>(1, qint64(double(ms) * m_host->timeScale())));
}

DownloadQueue::~DownloadQueue()
{
  m_cancelHash->store(true);
  m_watch.stop();
  m_adoptRetry.stop();
  m_cancelAdopt->store(true);
  if (m_hasher != nullptr) {
    m_hasher->waitForFinished();
  }
  for (auto& [i, job] : m_jobs) {
    if (job->reply) {
      job->reply->disconnect(this);
      job->reply->abort();
    }
  }
  m_jobs.clear();
  m_cache->save();
}

DownloadQueue::Job* DownloadQueue::jobOf(int i, quint64 id) const
{
  const auto it = m_jobs.find(i);
  return it != m_jobs.end() && it->second->id == id ? it->second.get() : nullptr;
}

QString DownloadQueue::pathOf(int i) const
{
  const Archive& a = m_list->archives[std::size_t(i)];
  if (a.size > DownloadLimits::maxArchiveBytes) {
    return {};
  }
  if (a.source == Source::GameFile) {
    const QString relative = QDir::fromNativeSeparators(a.gameFile);
    if (m_gameDirectory.isEmpty() || relative.isEmpty() || QDir::isAbsolutePath(relative) ||
        relative.contains(u':') || relative.split(u'/').contains(QStringLiteral(".."))) {
      return {};
    }
    return QDir(m_gameDirectory).filePath(relative);
  }
  if (m_folder.isEmpty() || !m_badName[std::size_t(i)].isEmpty()) {
    return {};
  }
  return QDir(m_folder).filePath(a.name);
}

QString DownloadQueue::partPath(int i) const
{
  const QString path = pathOf(i);
  return path.isEmpty() ? QString() : path + QString::fromLatin1(PartSuffix);
}

bool DownloadQueue::setFolder(const QString& folder)
{
  if (m_running || isChecking() || m_adopting || !m_adoptQueue.empty()) {
    return false;
  }
  const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(folder.trimmed()));
  if (clean.compare(m_folder, Qt::CaseInsensitive) != 0) {
    m_cache->save();
    m_folder = clean;
    m_cache  = std::make_unique<HashCache>(m_folder);
    m_unreadable.clear();
    for (Entry& e : m_entries) {
      e = Entry{};
    }
    // copies a closed window left half made; not one written in the last
    // minutes (another list's window on the same folder may be copying)
    if (!m_folder.isEmpty()) {
      const QDateTime old = QDateTime::currentDateTime().addSecs(-600);
      QDirIterator it(QDir(stateFolder(m_folder)).filePath("adopting"),
                      QDir::Files | QDir::Hidden);
      while (it.hasNext()) {
        const QFileInfo fi = it.nextFileInfo();
        if (fi.lastModified() < old) {
          QFile::remove(fi.absoluteFilePath());
        }
      }
    }
  }
  scanFolder();
  return true;
}

void DownloadQueue::setStatus(int i, Status s, const QString& reason)
{
  Entry& e = m_entries[std::size_t(i)];
  e.status = s;
  e.reason = reason;
  emit entryChanged(i);
}

bool DownloadQueue::isAutomaticSource(const Archive& a) const
{
  return a.source == Source::Nexus || a.source == Source::Http ||
         a.source == Source::WabbajackCdn;
}

bool DownloadQueue::canDownload(int i) const
{
  const Archive& a = m_list->archives[std::size_t(i)];
  if (a.isModOrganizer || !boundedSize(a) || !m_badName[std::size_t(i)].isEmpty()) {
    return false;
  }
  switch (a.source) {
  case Source::Nexus:
    return a.modId > 0 && a.fileId > 0;
  case Source::Http:
    // Only the two official HTTPS origins can be selected by a list.
    // Nexus links come from the API, never from the archive's URL field.
    return isWabbajackCdnHost(QUrl(a.url));
  case Source::WabbajackCdn:
    return isWabbajackCdnHost(cdnUrl(a.url));
  default:
    return false;
  }
}

bool DownloadQueue::isUnreadable(int i) const
{
  return m_unreadable.contains(QDir::cleanPath(pathOf(i)).toLower());
}

// called only while no run goes (setFolder, checkHashes and start refuse one),
// so no entry here belongs to a download
void DownloadQueue::scanFolder()
{
  QHash<QString, QFileInfo> present;
  const QDir dir(m_folder);
  if (!m_folder.isEmpty() && dir.exists()) {
    for (const QFileInfo& fi : dir.entryInfoList(QDir::Files | QDir::Hidden)) {
      present.insert(fi.fileName().toLower(), fi);
    }
  }

  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const int i      = int(n);
    const Archive& a = m_list->archives[n];
    Entry& e         = m_entries[n];
    e.total          = a.size;
    e.received       = 0;
    e.reason.clear();

    if (a.isModOrganizer) {
      e.status = Status::NotNeeded;
      continue;
    }
    if (a.size > DownloadLimits::maxArchiveBytes) {
      e.status = Status::Unsupported;
      e.reason = archiveSizeProblem(a.size);
      continue;
    }
    if (a.source == Source::GameFile) {
      const QString path = pathOf(i);
      const QFileInfo fi(path);
      if (path.isEmpty() || !fi.isFile()) {
        e.status = Status::GameMissing;
      } else if (const auto why = archiveSizeProblem(fi.size()); !why.isEmpty()) {
        e.status = Status::GameDiffers;
        e.reason = why;
      } else if (a.size > 0 && fi.size() != a.size) {
        e.status = Status::GameDiffers;
      } else if (const auto h = m_cache->find(path)) {
        e.status = *h == a.hash ? Status::GameFound : Status::GameDiffers;
      } else {
        e.status = Status::Unknown;
      }
      continue;
    }
    if (!m_badName[n].isEmpty()) {
      e.status = Status::Unsupported;
      e.reason = m_badName[n];
      continue;
    }

    const auto it = present.constFind(a.name.toLower());
    if (it != present.constEnd() && (a.size <= 0 || it->size() == a.size)) {
      if (const auto why = archiveSizeProblem(it->size()); !why.isEmpty()) {
        e.status = Status::Failed;
        e.reason = why;
        continue;
      }
      // one that couldn't be read stays failed until it changes
      const QString key = QDir::cleanPath(pathOf(i)).toLower();
      if (const auto u = m_unreadable.find(key); u != m_unreadable.end()) {
        if (*u == qMakePair(it->size(), it->lastModified().toMSecsSinceEpoch())) {
          e.status = Status::Failed;
          e.reason = tr("The file is there but can't be read: another program may have it "
                        "open.");
          continue;
        }
        m_unreadable.erase(u);
      }
      if (const auto h = m_cache->find(pathOf(i))) {
        e.status = *h == a.hash ? Status::Verified : Status::WrongHash;
      } else {
        e.status = Status::Present;
      }
    } else if (a.source == Source::Unknown) {
      e.status = Status::Unsupported;
    } else if (!canDownload(i)) {
      if (!boundedSize(a) && isAutomaticSource(a)) {
        e.status = Status::ByHand;
        e.reason = tr("This archive has no valid size for an automatic download. "
                      "Choose the downloaded file to verify it.");
      } else if (a.source == Source::Http && isManualWebLink(QUrl(a.url))) {
        e.status = Status::ByHand;
      } else if (isAutomaticSource(a)) {
        // a source MO2 Revamped downloads from, but not this address
        e.status = Status::Unsupported;
        e.reason = tr("MO2 Revamped doesn't download from this address.");
      } else {
        e.status = Status::ByHand;
      }
    } else {
      e.status = Status::Missing;
      // what a stopped download left (a Wabbajack-server one is made at its
      // full size: its parts say what is there, when it goes on)
      const QFileInfo part(partPath(i));
      e.received = part.isFile() && part.size() <= a.size && a.source != Source::WabbajackCdn
                       ? part.size()
                       : 0;
    }
  }
  emit changed();
}

void DownloadQueue::stopCheck()
{
  m_cancelHash->store(true);
}

bool DownloadQueue::isChecking() const
{
  // Results arrive on this thread after the worker finishes. Keep the queue
  // busy until the finished handler has consumed them.
  return m_hasher != nullptr;
}

void DownloadQueue::checkHashes()
{
  if (isChecking() || m_running) {
    return;
  }
  scanFolder();
  std::vector<std::pair<int, QString>> jobs;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const Status s = m_entries[n].status;
    if (s == Status::Present ||
        (s == Status::Unknown && m_list->archives[n].source == Source::GameFile)) {
      const QString path = pathOf(int(n));
      if (!path.isEmpty()) {
        jobs.emplace_back(int(n), path);
      }
    }
  }
  if (jobs.empty()) {
    emit message(tr("Nothing to check: no archive of the list is in the folder."));
    return;
  }
  hashJobs(std::move(jobs), false);
}

void DownloadQueue::hashJobs(std::vector<std::pair<int, QString>> jobs, bool thenDownload)
{
  qint64 total = 0;
  for (const auto& [i, path] : jobs) {
    total += m_list->archives[std::size_t(i)].size;
  }
  m_cancelHash->store(false);
  emit message(tr("Checking %n files…", nullptr, int(jobs.size())));

  auto cancel   = m_cancelHash;
  auto* watcher = new QFutureWatcher<void>(this);
  m_hasher      = watcher;
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, thenDownload] {
    watcher->deleteLater();
    if (m_hasher != watcher) {
      return;
    }
    m_hasher = nullptr;
    m_saveCache.start();
    int good = 0, wrong = 0;
    for (const Entry& e : m_entries) {
      if (e.status == Status::Verified || e.status == Status::GameFound) {
        ++good;
      } else if (e.status == Status::WrongHash || e.status == Status::GameDiffers) {
        ++wrong;
      }
    }
    if (m_cancelHash->load()) {
      emit message(tr("Check stopped."));
    } else if (wrong > 0) {
      emit message(tr("%n files verified.", nullptr, good) + QStringLiteral(" ") +
                   tr("%n don't match the list.", nullptr, wrong));
    } else {
      emit message(tr("%n files verified.", nullptr, good));
    }
    emit changed();
    if (thenDownload && !m_cancelHash->load()) {
      start();
    }
  });
  emit changed();

  // the queue waits for this before it goes, so the pointer stays valid
  DownloadQueue* queue = this;
  watcher->setFuture(QtConcurrent::run([jobs = std::move(jobs), cancel, queue, total] {
    const LowPriority low(LowPriority::Mode::Background);
    qint64 done = 0;
    for (const auto& [row, path] : jobs) {
      if (cancel->load()) {
        return;
      }
      std::optional<uint64_t> hash;
      try {
        hash = hashFile(path, cancel.get());
        // cov-exclude-begin: hashFile throws only when memory runs out
      } catch (...) {
        hash.reset();
      }
        // cov-exclude-end
      if (cancel->load()) {
        return;
      }
      done += queue->m_list->archives[std::size_t(row)].size;
      const int percent = total > 0 ? int(done * 100 / total) : 100;
      QMetaObject::invokeMethod(
          queue,
          [queue, row, path, hash, percent] {
            if (queue->m_entries[std::size_t(row)].status == Status::Verified &&
                queue->m_list->archives[std::size_t(row)].source != Source::GameFile) {
              return;  // put in place meanwhile (a file taken in): this read was the old one
            }
            const Archive& a = queue->m_list->archives[std::size_t(row)];
            const bool game  = a.source == Source::GameFile;
            Status s;
            QString reason;
            const QFileInfo fi(path);
            if (!hash && !game && fi.isFile()) {
              // there but not readable (held open, no permission): failed, and
              // not read again until it changes, or a start would loop
              queue->m_unreadable.insert(
                  QDir::cleanPath(path).toLower(),
                  qMakePair(fi.size(), fi.lastModified().toMSecsSinceEpoch()));
              s      = Status::Failed;
              reason = tr("The file is there but can't be read: another program may "
                          "have it open.");
            } else if (!hash) {
              s = game ? Status::GameMissing : Status::Missing;
            } else if (const auto why = archiveSizeProblem(fi.size()); !why.isEmpty()) {
              s = game ? Status::GameDiffers : Status::Failed;
              reason = why;
            } else {
              queue->m_cache->store(path, *hash);
              s = *hash == a.hash ? (game ? Status::GameFound : Status::Verified)
                                  : (game ? Status::GameDiffers : Status::WrongHash);
            }
            queue->setStatus(row, s, reason);
            emit queue->message(tr("Checking… %1%").arg(percent));
          },
          Qt::QueuedConnection);
    }
  }));
}

// ---- running --------------------------------------------------------------

bool DownloadQueue::downloadsNexusByThemselves() const
{
  // an account not known yet (the sign-in at MO2's start) is tried as Premium,
  // as the collections do: the API's answer says if it isn't, and the file
  // then waits for a click
  const auto account = m_host->account();
  return account == IWabbajackDownloadHost::Account::Unknown ||
         account == IWabbajackDownloadHost::Account::Premium;
}

bool DownloadQueue::belongsInFolder(int i) const
{
  // what the downloads folder has to hold: downloaded here or in the browser
  const Archive& a = m_list->archives[std::size_t(i)];
  return !a.isModOrganizer && a.size <= DownloadLimits::maxArchiveBytes &&
         a.source != Source::GameFile && a.source != Source::Unknown &&
         m_badName[std::size_t(i)].isEmpty();
}

qint64 DownloadQueue::remaining() const
{
  qint64 left = 0;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const Entry& e = m_entries[n];
    if (belongsInFolder(int(n)) && e.status != Status::Verified) {
      left = addPending(left, m_list->archives[n].size, e.received);
    }
  }
  return left;
}

qint64 DownloadQueue::spaceNeeded() const
{
  qint64 left = 0;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const Entry& e = m_entries[n];
    if (!belongsInFolder(int(n)) || e.status == Status::Verified) {
      continue;
    }
    const Archive& a = m_list->archives[n];
    qint64 have      = e.received;
    if (a.source == Source::WabbajackCdn) {
      // made at its full size when it began, whatever came of it
      const QFileInfo part(partPath(int(n)));
      if (part.isFile() && part.size() == a.size) {
        have = qMax(have, part.size());
      }
    }
    left = addPending(left, a.size, have);
  }
  return left;
}

qint64 DownloadQueue::freeSpace() const
{
  if (m_folder.isEmpty()) {
    return -1;
  }
  // the folder may not exist yet: its nearest parent that does
  QString existing = m_folder;
  while (!QFileInfo(existing).isDir() && QFileInfo(existing).absolutePath() != existing) {
    existing = QFileInfo(existing).absolutePath();
  }
  return m_host->freeSpace(existing);
}

int DownloadQueue::countOf(Status s) const
{
  int n = 0;
  for (const Entry& e : m_entries) {
    if (e.status == s) {
      ++n;
    }
  }
  return n;
}

int DownloadQueue::downloadable() const
{
  int n = 0;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (belongsInFolder(int(i))) {
      ++n;
    }
  }
  return n;
}

int DownloadQueue::done() const
{
  int n = 0;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (belongsInFolder(int(i)) && m_entries[i].status == Status::Verified) {
      ++n;
    }
  }
  return n;
}

void DownloadQueue::start()
{
  if (m_folder.isEmpty()) {
    emit message(tr("Choose a downloads folder first."));
    return;
  }
  if (isChecking() || m_running) {
    return;
  }

  // Count each automatic archive in full. An existing part may be discarded
  // during a retry, so only the free-space estimate gives credit for it.
  if (m_entries.size() > DownloadLimits::maxArchives) {
    emit message(tr("The list has too many archives."));
    return;
  }
  qint64 budget = DownloadLimits::maxBytes;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    if (!canDownload(int(n))) {
      continue;
    }
    const qint64 size = m_list->archives[n].size;
    if (size > budget) {
      emit message(tr("The automatic downloads exceed the limit of %1.")
                       .arg(localizedByteSize(DownloadLimits::maxBytes)));
      return;
    }
    budget -= size;
  }

  // what is in the folder now: a file the user put there since counts
  scanFolder();

  // files found by name and size are read first: they may be the right ones
  std::vector<std::pair<int, QString>> unchecked;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    // (one that couldn't be read is Failed here, not read again)
    if (m_entries[n].status == Status::Present && belongsInFolder(int(n))) {
      unchecked.emplace_back(int(n), pathOf(int(n)));
    }
  }
  if (!unchecked.empty()) {
    hashJobs(std::move(unchecked), true);
    return;
  }

  if (!QDir().mkpath(m_folder)) {
    emit message(tr("The downloads folder can't be made: %1")
                     .arg(QDir::toNativeSeparators(m_folder)));
    return;
  }

  const qint64 free   = freeSpace();
  const qint64 needed = spaceNeeded();
  if (needed > 0 && free < 0) {
    emit message(tr("Can't check free space in the downloads folder."));
    return;
  }
  if (needed > 0 && !DownloadLimits::fits(free, needed)) {
    emit message(tr("Not enough free space: the downloads need %1, %2 is free and "
                    "%3 must remain free.")
                     .arg(localizedByteSize(needed))
                     .arg(localizedByteSize(free))
                     .arg(localizedByteSize(DownloadLimits::reserve)));
    return;
  }

  const bool premium = downloadsNexusByThemselves();
  int queued         = 0;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    Entry& e         = m_entries[n];
    const Archive& a = m_list->archives[n];
    // a file there that can't be read: a download would only meet it again
    if (!canDownload(int(n)) || e.status == Status::Verified || m_jobs.count(int(n)) > 0 ||
        (e.status == Status::Failed && isUnreadable(int(n)))) {
      continue;
    }
    e.retries   = 0;
    e.restarted = false;
    e.createdPart = false;
    e.reason.clear();
    e.status = (a.source == Source::Nexus && !premium) ? Status::NeedsClick : Status::Queued;
    ++queued;
  }

  if (queued == 0) {
    const int failed = countOf(Status::Failed);
    if (failed > 0) {
      emit message(tr("Downloads finished; %n failed.", nullptr, failed));
    } else if (byHandCount() > 0) {
      emit message(tr("Download it in the browser (double-click)"));
    } else {
      emit message(tr("Every archive MO2 Revamped can download is here."));
    }
    emit changed();
    return;
  }
  m_writeRemaining = DownloadLimits::maxBytes;
  m_running = true;
  m_pump.start();
  log::info("wabbajack: downloading {} archives of '{}' to {}", queued, m_list->name,
            m_folder);
  emit changed();
  pumpQueue();
}

void DownloadQueue::pause()
{
  const bool wasRunning = m_running;
  m_running             = false;
  m_pump.stop();
  m_cancelHash->store(true);
  std::vector<int> busy;
  for (auto& [i, job] : m_jobs) {
    busy.push_back(i);
  }
  for (int i : busy) {
    cancelJob(i);
  }
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    Entry& e = m_entries[n];
    if (e.status == Status::Queued || e.status == Status::NeedsClick ||
        e.status == Status::Requesting || e.status == Status::Downloading ||
        e.status == Status::Verifying) {
      e.status = Status::Missing;
      const QFileInfo part(partPath(int(n)));
      const Archive& a = m_list->archives[n];
      e.received = part.isFile() && part.size() <= a.size && a.source != Source::WabbajackCdn
                       ? part.size()
                       : 0;
    }
  }
  m_linkRequests.clear();
  m_cache->save();
  if (wasRunning) {
    emit message(tr("Paused. The downloads go on from where they were."));
  }
  emit changed();
}

void DownloadQueue::retryFailed()
{
  bool any = false;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    Entry& e = m_entries[n];
    if (e.status == Status::Failed) {
      e.status  = Status::Missing;
      e.retries = 0;
      e.reason.clear();
      // a file that couldn't be read is read once more
      m_unreadable.remove(QDir::cleanPath(pathOf(int(n))).toLower());
      any = true;
    }
  }
  if (any) {
    emit changed();
  }
  start();
}

void DownloadQueue::pumpQueue()
{
  if (!m_running) {
    return;
  }

  // Nexus links that never came back (a request lost on the way)
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    Entry& e = m_entries[n];
    if (e.status == Status::Requesting && m_jobs.count(int(n)) == 0 &&
        e.requestedAt.isValid() && e.requestedAt.elapsed() > scaled(NexusAnswerMs)) {
      for (auto it = m_linkRequests.begin(); it != m_linkRequests.end();) {
        it = it.value() == int(n) ? m_linkRequests.erase(it) : std::next(it);
      }
      failDownload(int(n), tr("Nexus didn't answer."));
      if (!m_running) {
        return;  // cov-exclude: failDownload leaves the run going: only the request limit stops it, in requestNexusLink
      }
    }
  }

  // what runs: downloads, hashes, the definitions of Wabbajack's files and
  // the Nexus links asked for (each becomes a download): a list of thousands
  // of Nexus files asks for a few links at a time, not all of them at once
  int running = 0;
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const Status s = m_entries[n].status;
    if (s == Status::Downloading || s == Status::Verifying || s == Status::Requesting) {
      ++running;
    }
  }

  for (std::size_t n = 0; n < m_entries.size() && running < MaxParallel && m_running; ++n) {
    Entry& e = m_entries[n];
    if (e.status != Status::Queued ||
        (e.retryAt.isValid() && e.retryAt.elapsed() < scaled(5000LL * e.retries))) {
      continue;
    }
    const Archive& a = m_list->archives[n];
    const int i      = int(n);
    switch (a.source) {
    case Source::Nexus:
      setStatus(i, Status::Requesting);
      requestNexusLink(i, {});
      ++running;
      break;
    case Source::Http:
      downloadUrl(i, QUrl(a.url));
      ++running;
      break;
    case Source::WabbajackCdn:
      downloadCdn(i);
      ++running;
      break;
    default:
      setStatus(i, Status::ByHand);  // cov-exclude: only Nexus, Http and Wabbajack's servers are queued (canDownload), and each has its case above
      break;
    }
  }
  if (!m_running) {
    return;  // stopped on the way (the request limit): its message stays
  }

  // the end of the run: nothing waits, nothing runs
  for (const Entry& e : m_entries) {
    if (e.status == Status::Queued || e.status == Status::NeedsClick ||
        e.status == Status::Requesting || e.status == Status::Downloading ||
        e.status == Status::Verifying) {
      return;
    }
  }
  m_running = false;
  m_pump.stop();
  m_cache->save();
  const int failed = countOf(Status::Failed);
  if (failed > 0) {
    emit message(tr("Downloads finished; %n failed.", nullptr, failed));
  } else if (byHandCount() > 0) {
    emit message(tr("Download it in the browser (double-click)"));
  } else {
    emit message(tr("Every archive MO2 Revamped can download is here."));
  }
  emit changed();
  emit runFinished();
}

// ---- Nexus ----------------------------------------------------------------

namespace
{
QString nexusDomain(const Archive& a)
{
  const auto game = gameInfo(a.nexusGame);
  return game && !game->nexusDomain.isEmpty() ? game->nexusDomain : a.nexusGame.toLower();
}
}  // namespace

bool DownloadQueue::openNext()
{
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    if (m_entries[n].status == Status::NeedsClick) {
      openPage(int(n));
      return true;
    }
  }
  return false;
}

void DownloadQueue::openPage(int i) const
{
  const Archive& a = m_list->archives[std::size_t(i)];
  if (a.size > DownloadLimits::maxArchiveBytes) {
    return;
  }
  if (a.source == Source::Nexus) {
    const QString domain = nexusDomain(a);
    if (a.modId <= 0 || domain.isEmpty()) {
      return;
    }
    // the file's own page: "Slow download" there sends its nxm link here
    m_host->openUrl(QUrl(QStringLiteral("https://www.nexusmods.com/%1/mods/%2?tab=files&file_id=%3&nmm=1")
                         .arg(QString::fromUtf8(QUrl::toPercentEncoding(domain)),
                              QString::number(a.modId), QString::number(a.fileId))));
  } else if (a.source == Source::GoogleDrive) {
    if (!a.url.isEmpty()) {
      m_host->openUrl(QUrl(QStringLiteral("https://drive.google.com/file/d/%1/view")
                           .arg(QString::fromUtf8(QUrl::toPercentEncoding(a.url)))));
    }
  } else {
    const QUrl url(a.url);
    if (isManualWebLink(url)) {
      m_host->openUrl(url);
    }
  }
}

bool DownloadQueue::claimNxm(const QString& url)
{
  static const QRegularExpression exp(
      QStringLiteral("^nxm://([^/]+)/mods/(\\d+)/files/(\\d+)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto m = exp.match(url.trimmed());
  if (!m.hasMatch() || !m_running) {
    return false;
  }
  const QString domain = m.captured(1).toLower();
  const qint64 modId   = m.captured(2).toLongLong();
  const qint64 fileId  = m.captured(3).toLongLong();
  const QUrlQuery query(QUrl(url.trimmed()).query());
  const QString key     = query.queryItemValue("key");
  const QString expires = query.queryItemValue("expires");

  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const Archive& a = m_list->archives[n];
    Entry& e         = m_entries[n];
    if (a.source != Source::Nexus || a.modId != modId || a.fileId != fileId ||
        nexusDomain(a) != domain) {
      continue;
    }
    if (e.status == Status::Requesting || e.status == Status::Downloading ||
        e.status == Status::Verifying) {
      return true;  // a second click on a file already coming
    }
    if (e.status != Status::NeedsClick && e.status != Status::Queued) {
      continue;
    }
    QString q;
    if (!key.isEmpty() && !expires.isEmpty()) {
      QUrlQuery free;
      free.addQueryItem("key", key);
      free.addQueryItem("expires", expires);
      q = QStringLiteral("?") + free.toString(QUrl::FullyEncoded);
    }
    // Premium's links carry no key: the API gives the file all the same
    setStatus(int(n), Status::Requesting);
    requestNexusLink(int(n), q);
    emit changed();
    return true;
  }
  return false;
}

void DownloadQueue::requestNexusLink(int i, const QString& query)
{
  const Archive& a = m_list->archives[std::size_t(i)];
  // only the file the list names, on its own game's site: one request
  const QString path =
      QStringLiteral("/v1/games/%1/mods/%2/files/%3/download_link.json%4")
          // one call for all of them: the game's name, percent-encoded, holds "%2F" and the like,
          // which a second call would read as the next placeholder
          .arg(QString::fromUtf8(QUrl::toPercentEncoding(nexusDomain(a))),
               QString::number(a.modId), QString::number(a.fileId), query);
  const int id = m_host->requestApiPath(path, QVariant(i), QStringLiteral("wabbajack"));
  if (id < 0) {
    // the request limit: everything that would ask Nexus waits for the user
    failDownload(i,
                 tr("Nexus's request limit was reached. Continue later; nothing is "
                    "lost."),
                 false);
    pause();
    emit message(tr("Nexus's request limit was reached. Continue later; nothing is "
                    "lost."));
    return;
  }
  m_entries[std::size_t(i)].requestedAt.start();
  m_linkRequests.insert(id, i);
}

void DownloadQueue::onApiResult(QVariant, QVariant resultData, int requestId)
{
  const auto it = m_linkRequests.find(requestId);
  if (it == m_linkRequests.end()) {
    return;  // a request of someone else
  }
  const int i = it.value();
  m_linkRequests.erase(it);
  if (m_entries[std::size_t(i)].status != Status::Requesting || m_jobs.count(i) > 0) {
    return;  // cov-exclude: pause() forgets the requests, so an answer that is found belongs to an entry that is Requesting
  }

  // [{"name": ..., "short_name": ..., "URI": ...}, ...], best server first
  QString link;
  for (const QVariant& v : resultData.toList()) {
    const QVariantMap map = v.toMap();
    link                  = map.value("URI", map.value("uri")).toString();
    if (!link.isEmpty()) {
      break;
    }
  }
  const QUrl url(link);
  if (!isHttpsServer(url)) {
    failDownload(i, tr("Nexus gave no link to download it."), false);
    return;
  }
  downloadUrl(i, url);
}

void DownloadQueue::onApiFailed(QString, int, int, QVariant, int requestId, int errorCode,
                                const QString& errorString)
{
  const auto it = m_linkRequests.find(requestId);
  if (it == m_linkRequests.end()) {
    return;
  }
  const int i = it.value();
  m_linkRequests.erase(it);
  if (m_entries[std::size_t(i)].status != Status::Requesting) {
    return;  // cov-exclude: pause() forgets the requests, so an answer that is found belongs to an entry that is Requesting
  }
  log::warn("wabbajack: Nexus link for '{}' failed ({}): {}",
            m_list->archives[std::size_t(i)].name, errorCode, errorString);

  if (errorCode == 429) {
    // the request limit: nothing more is asked until the user goes on
    failDownload(i, networkErrorText(errorCode, QNetworkReply::NoError, errorString), false);
    pause();
    emit message(tr("Nexus's request limit was reached. Continue later; nothing is "
                    "lost."));
    return;
  }
  if (m_host->account() == IWabbajackDownloadHost::Account::Free) {
    // a free link that expired, or another account's: one more click
    setStatus(i, Status::NeedsClick,
              networkErrorText(errorCode, QNetworkReply::NoError, errorString));
    emit changed();
    return;
  }
  // 401/403: the key or the file isn't allowed; 404: the file is gone. Asking
  // again only spends requests
  const bool final = errorCode == 401 || errorCode == 403 || errorCode == 404 ||
                     errorCode == 410;
  failDownload(i, networkErrorText(errorCode, QNetworkReply::NoError, errorString), !final);
}

// ---- HTTP -----------------------------------------------------------------

QNetworkRequest DownloadQueue::request(const QUrl& url) const
{
  QNetworkRequest r(url);
  r.setHeader(QNetworkRequest::UserAgentHeader,
              QStringLiteral("MO2-Revamped/%1").arg(QApplication::applicationVersion()));
  r.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                 QNetworkRequest::AlwaysNetwork);
  r.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
  // downloadUrl checks direct transfers. guardGalleryRedirects checks the
  // CDN definition and each of its parts.
  r.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                 QNetworkRequest::UserVerifiedRedirectPolicy);
  // the bytes as they are: a server that compresses (GitHub does) would send a
  // resumed download as a piece of a gzip stream, which can't be unpacked
  r.setRawHeader("Accept-Encoding", "identity");
  return r;
}

void DownloadQueue::downloadUrl(int i, const QUrl& url)
{
  const Archive& a = m_list->archives[std::size_t(i)];
  if (!boundedSize(a) || (a.source != Source::Nexus && !isWabbajackCdnHost(url))) {
    setStatus(i, Status::ByHand);
    return;
  }
  const QString part = partPath(i);
  if (part.isEmpty()) {
    // cov-exclude-begin: canDownload() refuses a name that can't be a file, and only what it accepts is queued
    failDownload(i, tr("The list gives this archive a name that can't be a file."), false);
    return;
    // cov-exclude-end
  }

  auto job = std::make_unique<Job>();
  job->id  = m_nextJob++;
  job->file.setFileName(part);
  const bool existed = job->file.exists();
  qint64 have = existed ? job->file.size() : 0;
  if (have > a.size) {
    have = 0;  // not this file
  }
  QIODevice::OpenMode mode = have > 0 ? QIODevice::Append : QIODevice::WriteOnly;
  mode |= existed ? QIODevice::ExistingOnly : QIODevice::NewOnly;
  if (!job->file.open(mode)) {
    if (!DownloadLimits::fits(freeSpace(), 1)) {
      stopForStorage(i);
      return;
    }
    failDownload(i, tr("%1 can't be written.").arg(QDir::toNativeSeparators(part)), false);
    return;
  }
  job->offset = have;

  Entry& e   = m_entries[std::size_t(i)];
  e.createdPart = e.createdPart || !existed;
  e.received = have;
  e.total    = a.size;
  e.resumed  = have > 0;  // the part holds an earlier try's bytes

  if (have == a.size) {
    // all here already: only its hash is left
    job->file.close();
    m_jobs[i] = std::move(job);
    verifyDownload(i);
    return;
  }

  QNetworkRequest r = request(url);
  // a retry goes over HTTP/1.1, a connection of its own: a reply cut short
  // comes from a shared HTTP/2 one that broke
  if (e.retries > 0) {
    r.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  }
  // a direct download's own headers ("Name: value", a referrer or an agent some
  // sites want); the links Nexus gives get none
  if (a.source == Source::Http) {
    for (const QString& h : a.headers) {
      const int colon = h.indexOf(u':');
      if (colon <= 0) {
        continue;
      }
      const QString name  = h.left(colon).trimmed();
      const QString value = h.mid(colon + 1).trimmed();
      if (isAllowedHeader(name) && !value.contains(u'\n') && !value.contains(u'\r')) {
        r.setRawHeader(name.toLatin1(), value.toUtf8());
      }
    }
  }
  if (have > 0) {
    r.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(have) + "-");
  }
  const quint64 id     = job->id;
  QNetworkReply* reply = m_host->get(r);
  job->reply           = reply;
  job->shown.start();
  job->speedAt.start();
  job->speedFrom = have;
  m_jobs[i]      = std::move(job);
  setStatus(i, Status::Downloading);

  connect(reply, &QNetworkReply::redirected, this,
          [this, i, id, reply, origin = url.host()](const QUrl& to) {
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    if (isLocalAddress(to)) {
      failDownload(i, tr("The download was sent on to an address on this computer or its "
                         "local network; MO2 Revamped doesn't follow it."),
                   false);
      return;
    }
    if (to.scheme() != u"https") {
      failDownload(i, tr("The download was sent on to an address that isn't secure "
                         "(http instead of https)."),
                   false);
      return;
    }
    if (!isHttpsServer(to) || to.host() != origin) {
      failDownload(i, tr("MO2 Revamped doesn't download from this address."), false);
      return;
    }
    emit reply->redirectAllowed();
  });

  connect(reply, &QNetworkReply::metaDataChanged, this, [this, i, id, reply] {
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (j->offset > 0 && code == 200) {
      // the server sends the whole file again (it ignored the range): started
      // over, unless the answer clearly isn't the file (a page, or a length
      // that isn't the list's). Refused, the part goes too, so the next try
      // doesn't ask for the same range again; the size and hash checks still
      // catch a wrong file sent without a length
      const qint64 size  = m_list->archives[std::size_t(i)].size;
      const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
      bool known         = false;
      const qint64 length =
          reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&known);
      if ((known && length != size) || type.startsWith(u"text/") ||
          type.startsWith(u"application/json")) {
        discardPart(i);
        failDownload(i, tr("The server didn't go on from where the download stopped."));
        return;
      }
      if (!j->file.resize(0) || !j->file.seek(0)) {
        stopForStorage(i);
        return;
      }
      j->offset    = 0;
      j->speedFrom = 0;
      Entry& e     = m_entries[std::size_t(i)];
      e.received   = 0;
      e.resumed    = false;  // all of it from this answer
    } else if (code == 206) {
      // the rest from where the part file ends, or nothing of it
      static const QRegularExpression range(QStringLiteral("^bytes\\s+(\\d+)-"));
      const auto m = range.match(QString::fromLatin1(reply->rawHeader("Content-Range")));
      if (!m.hasMatch() || m.captured(1).toLongLong() != j->offset) {
        // the job closes the part file first: it can't be removed while open
        discardPart(i);
        failDownload(i, tr("The server sent another part of the file than the one asked for."));
      }
    }
  });

  connect(reply, &QNetworkReply::readyRead, this, [this, i, id, reply] {
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    const QByteArray chunk = reply->readAll();
    // an error's page (a 403 of an expired link, a 503) isn't the file: it
    // stays out of the part file, which resumes from what it has
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code != 200 && code != 206) {
      return;
    }
    Entry& e = m_entries[std::size_t(i)];
    const qint64 size = m_list->archives[std::size_t(i)].size;
    if (chunk.size() > size - e.received) {
      // more than the file the list names: not it
      discardPart(i);
      failDownload(i, tr("The download has another size than the list's."), false);
      return;
    }
    if (!admitWrite(i, chunk.size())) {
      return;
    }
    if (j->file.write(chunk) != chunk.size()) {
      stopForStorage(i);
      return;
    }
    e.received += chunk.size();
    if (j->speedAt.elapsed() >= scaled(1000)) {
      j->speed     = (e.received - j->speedFrom) * 1000 / qMax<qint64>(1, j->speedAt.elapsed());
      j->speedFrom = e.received;
      j->speedAt.restart();
    }
    if (j->shown.elapsed() >= 300) {
      j->shown.restart();
      emit entryChanged(i);
    }
  });

  connect(reply, &QNetworkReply::finished, this, [this, i, id, reply] {
    reply->deleteLater();
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    if (reply->error() != QNetworkReply::NoError) {
      const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      j->file.close();
      if (code == 416 && j->offset > 0) {
        // A complete part was already verified before making the request.
        // A refused range must restart, not accept a mismatched size.
        discardPart(i);
        failDownload(i, tr("The server didn't go on from where the download stopped."));
        return;
      }
      failDownload(i, networkErrorText(reply),
                   reply->error() != QNetworkReply::ContentAccessDenied &&
                       code != 401 && code != 403 && code != 404 && code != 410);
      return;
    }
    // the last of the data is written as the file closes: a full drive shows
    // there, and the download stops with that reason instead of being taken
    // for a connection that ended early, three times
    const bool flushed = j->file.flush();
    j->file.close();
    if (!flushed || j->file.error() != QFileDevice::NoError) {
      // cov-exclude-begin: QFile writes without a buffer: a write that fails already failed in write(), above, and flush() has nothing left to fail on
      stopForStorage(i);
      return;
      // cov-exclude-end
    }
    const Archive& a   = m_list->archives[std::size_t(i)];
    const qint64 size  = j->file.size();
    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    // a page or an error in JSON: not the file
    const bool notFile = type.startsWith(u"text/") || type.startsWith(u"application/json");
    if (size < a.size && !notFile) {
      // the connection ended before the end, "without error" (a reset HTTP/2
      // stream): what came stays, and the next try goes on from there
      log::warn("wabbajack: '{}' ended at {} of {} bytes (HTTP/2 {})", a.name, size, a.size,
                reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool());
      m_entries[std::size_t(i)].received = size;
      failDownload(i, tr("The connection ended before the whole file came."));
      return;
    }
    if (size != a.size) {
      QFile::remove(j->file.fileName());
      m_entries[std::size_t(i)].received = 0;
      // what came isn't the file: asking again brings the same
      failDownload(i, notFile
                          ? tr("The site sent a web page instead of the file: download "
                               "it in the browser.")
                          : tr("The download has another size than the list's (%1 "
                               "instead of %2).")
                                .arg(localizedByteSize(size))
                                .arg(localizedByteSize(a.size)),
                   false);
      return;
    }
    verifyDownload(i);
  });
}

// ---- Wabbajack's servers --------------------------------------------------

void DownloadQueue::downloadCdn(int i)
{
  const Archive& a   = m_list->archives[std::size_t(i)];
  const QUrl base    = cdnUrl(a.url);
  const QString part = partPath(i);
  if (part.isEmpty() || !isWabbajackCdnHost(base)) {
    // cov-exclude-begin: canDownload() accepts a Wabbajack's server archive only for an address of Wabbajack's, and its name is checked
    failDownload(i, tr("The list gives this archive an address that isn't Wabbajack's."),
                 false);
    return;
    // cov-exclude-end
  }

  auto job     = std::make_unique<Job>();
  job->id      = m_nextJob++;
  job->cdnBase = base.toString(QUrl::FullyEncoded);
  job->file.setFileName(part);
  job->shown.start();
  job->speedAt.start();
  const quint64 id = job->id;
  const QUrl definition(job->cdnBase + QStringLiteral("/definition.json.gz"));
  QNetworkReply* reply = guardGalleryRedirects(m_host->get(request(definition)), base);
  job->reply = reply;
  m_jobs[i]  = std::move(job);
  setStatus(i, Status::Requesting);

  connect(reply, &QNetworkReply::readyRead, this, [this, i, id, reply] {
    // a definition is a few KB: anything far larger isn't one
    if (jobOf(i, id) != nullptr && reply->bytesAvailable() > 16 * 1024 * 1024) {
      failDownload(i, tr("Wabbajack's servers describe another file than the list's."),
                   false);
    }
  });

  connect(reply, &QNetworkReply::finished, this, [this, i, id, reply] {
    reply->deleteLater();
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    if (reply->error() != QNetworkReply::NoError) {
      failDownload(i, networkErrorText(reply),
                   reply->error() != QNetworkReply::ContentAccessDenied);
      return;
    }
    const auto json     = gunzip(reply->readAll());
    const QJsonObject d = json ? QJsonDocument::fromJson(*json).object() : QJsonObject();
    const Archive& a    = m_list->archives[std::size_t(i)];
    const qint64 size   = d.value("Size").toInteger(-1);
    const QString wrong = tr("Wabbajack's servers describe another file than the list's.");
    if (d.isEmpty() || !boundedSize(a) || size != a.size ||
        hashFromBase64(d.value("Hash").toString()) != a.hash) {
      failDownload(i, wrong, false);
      return;
    }
    j->parts.clear();
    qint64 covered = 0;
    for (const QJsonValue& v : d.value("Parts").toArray()) {
      const QJsonObject p = v.toObject();
      const qint64 offset = p.value("Offset").toInteger(-1);
      const qint64 psize  = p.value("Size").toInteger(-1);
      if (offset < 0 || psize <= 0 || psize > MaxCdnPart ||
          offset > size - psize || covered > size - psize) {
        failDownload(i, wrong, false);
        return;
      }
      covered += psize;
      j->parts.push_back({p.value("Index").toInt(), offset, psize,
                          hashFromBase64(p.value("Hash").toString()), false});
    }
    if (j->parts.empty() || covered != size) {
      failDownload(i, wrong, false);
      return;
    }
    startCdnParts(i, id);
  });
}

void DownloadQueue::startCdnParts(int i, quint64 id)
{
  Job* j = jobOf(i, id);
  if (j == nullptr) {
    return;  // cov-exclude: only called with the id of a job that is there
  }
  j->reply.clear();
  const Archive& a   = m_list->archives[std::size_t(i)];
  const bool existed = j->file.exists() && j->file.size() == a.size;
  Entry& e           = m_entries[std::size_t(i)];
  e.received         = 0;
  e.total            = a.size;
  e.resumed          = false;  // until parts of an earlier try are found good
  setStatus(i, Status::Downloading);

  auto begin = [this, i, id] {
    Job* j = jobOf(i, id);
    if (j == nullptr) {
      return;  // cov-exclude: only called with the id of a job that is there
    }
    const Archive& a = m_list->archives[std::size_t(i)];
    const bool present = j->file.exists();
    if (!j->file.open(QIODevice::ReadWrite |
                      (present ? QIODevice::ExistingOnly : QIODevice::NewOnly))) {
      if (!DownloadLimits::fits(freeSpace(), 1)) {
        stopForStorage(i);
        return;
      }
      failDownload(i, tr("%1 can't be written.").arg(QDir::toNativeSeparators(j->file.fileName())),
                   false);
      return;
    }
    Entry& current = m_entries[std::size_t(i)];
    current.createdPart = current.createdPart || !present;
    if (j->file.size() != a.size &&
        (!DownloadLimits::fits(freeSpace(), a.size) || !j->file.resize(a.size))) {
      stopForStorage(i);
      return;
    }
    j->speedFrom = m_entries[std::size_t(i)].received;
    j->speedAt.restart();
    j->part = 0;
    nextCdnPart(i, id);
  };

  if (!existed) {
    QFile::remove(j->file.fileName());  // ours, of another size: not this file
    begin();
    return;
  }

  // the parts a stopped download wrote already: read back and checked, off
  // the window's thread (a file can be gigabytes)
  struct Range
  {
    qint64 offset;
    qint64 size;
    uint64_t hash;
  };
  std::vector<Range> ranges;
  for (const Job::Part& p : j->parts) {
    ranges.push_back({p.offset, p.size, p.hash});
  }
  const QString path = j->file.fileName();
  auto cancel        = j->cancel;
  auto* watcher      = new QFutureWatcher<std::vector<bool>>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, i, id, watcher, begin] {
    watcher->deleteLater();
    Job* j = jobOf(i, id);
    if (j == nullptr) {
      return;
    }
    const std::vector<bool> good = watcher->result();
    Entry& e                     = m_entries[std::size_t(i)];
    for (std::size_t n = 0; n < j->parts.size() && n < good.size(); ++n) {
      j->parts[n].done = good[n];
      if (good[n]) {
        e.received += j->parts[n].size;
        e.resumed = true;
      }
    }
    emit entryChanged(i);
    begin();
  });
  watcher->setFuture(QtConcurrent::run([path, ranges, cancel] {
    const LowPriority low(LowPriority::Mode::Background);
    std::vector<bool> good(ranges.size(), false);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
      return good;
    }
    for (std::size_t n = 0; n < ranges.size() && !cancel->load(); ++n) {
      if (!f.seek(ranges[n].offset)) {
        continue;  // cov-exclude: a seek inside a file of the right size can't fail
      }
      const QByteArray data = f.read(ranges[n].size);
      good[n]               = data.size() == ranges[n].size &&
                XxHash64::of(data.constData(), std::size_t(data.size())) == ranges[n].hash;
    }
    return good;
  }));
}

void DownloadQueue::nextCdnPart(int i, quint64 id)
{
  Job* j = jobOf(i, id);
  if (j == nullptr || !m_running) {
    return;
  }
  while (j->part < j->parts.size() && j->parts[j->part].done) {
    ++j->part;
  }
  if (j->part >= j->parts.size()) {
    const bool flushed = j->file.flush();
    j->file.close();
    if (!flushed || j->file.error() != QFileDevice::NoError) {
      // cov-exclude-begin: QFile writes without a buffer: a write that fails already failed in write(), and flush() has nothing left to fail on
      stopForStorage(i);
      return;
      // cov-exclude-end
    }
    verifyDownload(i);
    return;
  }

  const Job::Part& p = j->parts[j->part];
  QNetworkRequest r  = request(QUrl(j->cdnBase + QStringLiteral("/parts/%1").arg(p.index)));
  // after a failure of this file, a connection of its own over HTTP/1.1, as
  // a direct download's retry: a shared HTTP/2 one may be what broke
  if (j->partFailed || m_entries[std::size_t(i)].retries > 0) {
    r.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  }
  QNetworkReply* reply = guardGalleryRedirects(m_host->get(r), r.url());
  j->reply = reply;
  j->partData.clear();

  connect(reply, &QNetworkReply::readyRead, this, [this, i, id, reply] {
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    const QByteArray chunk = reply->readAll();
    if (j->partData.size() + chunk.size() > j->parts[j->part].size) {
      // more than the part: not it; the finished handler retries it
      reply->abort();
      return;
    }
    j->partData.append(chunk);
    Entry& e = m_entries[std::size_t(i)];
    e.received += chunk.size();
    if (j->speedAt.elapsed() >= scaled(1000)) {
      j->speed     = (e.received - j->speedFrom) * 1000 / qMax<qint64>(1, j->speedAt.elapsed());
      j->speedFrom = e.received;
      j->speedAt.restart();
    }
    if (j->shown.elapsed() >= 300) {
      j->shown.restart();
      emit entryChanged(i);
    }
  });

  connect(reply, &QNetworkReply::finished, this, [this, i, id, reply] {
    reply->deleteLater();
    Job* j = jobOf(i, id);
    if (j == nullptr || j->reply != reply) {
      return;  // cov-exclude: cancelJob() disconnects the reply from the queue before its job goes, so no signal comes for a job that is gone or replaced
    }
    Job::Part& p    = j->parts[j->part];
    Entry& e        = m_entries[std::size_t(i)];
    const bool good = reply->error() == QNetworkReply::NoError &&
                      j->partData.size() == p.size &&
                      XxHash64::of(j->partData.constData(),
                                   std::size_t(j->partData.size())) == p.hash;
    if (!good) {
      e.received -= j->partData.size();
      j->partData.clear();
      if (reply->error() == QNetworkReply::ContentAccessDenied) {
        failDownload(i, networkErrorText(reply), false);
        return;
      }
      j->partFailed = true;
      if (++j->partRetries > MaxPartRetries) {
        j->file.close();
        failDownload(i, reply->error() != QNetworkReply::NoError
                            ? networkErrorText(reply)
                            : tr("A part of the file kept arriving damaged."));
        return;
      }
      // the same part again, a little later, if this job is still the one
      QTimer::singleShot(scaled(2000LL * j->partRetries), this, [this, i, id] {
        nextCdnPart(i, id);
      });
      return;
    }
    if (!admitWrite(i, p.size)) {
      return;
    }
    if (!j->file.seek(p.offset) || j->file.write(j->partData) != p.size) {
      stopForStorage(i);
      return;
    }
    p.done         = true;
    j->partRetries = 0;
    j->partData.clear();
    nextCdnPart(i, id);
  });
}

// ---- the end of a download ------------------------------------------------

void DownloadQueue::verifyDownload(int i)
{
  auto it = m_jobs.find(i);
  if (it == m_jobs.end()) {
    return;  // cov-exclude: only called with the id of a job that is there
  }
  Job& j           = *it->second;
  const quint64 id = j.id;
  j.reply.clear();
  if (j.file.isOpen()) {
    j.file.close();  // cov-exclude: every caller closed the part file before
  }
  setStatus(i, Status::Verifying);

  const QString part = j.file.fileName();
  auto cancel        = j.cancel;
  auto* watcher      = new QFutureWatcher<std::optional<uint64_t>>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, i, id, watcher, part] {
    watcher->deleteLater();
    if (jobOf(i, id) == nullptr || m_entries[std::size_t(i)].status != Status::Verifying) {
      return;  // paused meanwhile, or another run's
    }
    const auto hash  = watcher->result();
    const Archive& a = m_list->archives[std::size_t(i)];
    if (!hash) {
      failDownload(i, tr("The downloaded file can't be read."));
      return;
    }
    if (*hash != a.hash) {
      QFile::remove(part);
      Entry& e   = m_entries[std::size_t(i)];
      e.received = 0;
      if (e.resumed && !e.restarted) {
        // it went on from an earlier try: the join may be what is wrong, so
        // once more from the start
        e.resumed   = false;
        e.restarted = true;
        // not one of the network retries: it always gets its go
        e.retries = qMin(e.retries, MaxRetries - 1);
        failDownload(i, tr("The downloaded file isn't the list's; it downloads again from "
                           "the start."));
        return;
      }
      // the source has another file than the list's: asking again brings it again
      failDownload(i, tr("The downloaded file isn't the list's (its hash differs)."), false);
      return;
    }
    finishDownload(i);
  });
  watcher->setFuture(QtConcurrent::run([part, cancel]() -> std::optional<uint64_t> {
    const LowPriority low(LowPriority::Mode::Background);
    try {
      return hashFile(part, cancel.get());
    // cov-exclude-begin: hashFile throws only when memory runs out
    } catch (...) {
      return std::nullopt;
    }
    // cov-exclude-end
  }));
}

void DownloadQueue::finishDownload(int i)
{
  m_jobs.erase(i);
  // Keep the verified file if the final rename has to be retried.
  m_entries[std::size_t(i)].createdPart = false;
  const QString problem = putInPlace(i);
  if (!problem.isEmpty()) {
    failDownload(i, problem, false);
    return;
  }
  QTimer::singleShot(0, this, &DownloadQueue::pumpQueue);
}

QString DownloadQueue::putInPlace(int i)
{
  const Archive& a     = m_list->archives[std::size_t(i)];
  const QString target = pathOf(i);
  const QString part   = partPath(i);

  // a file already under that name is another one: kept aside with its .meta,
  // never deleted
  const QString meta = target + QStringLiteral(".meta");
  if (QFileInfo::exists(target)) {
    const QString aside = QDir(stateFolder(m_folder)).filePath("replaced");
    QDir().mkpath(aside);
    QString moved = QDir(aside).filePath(a.name);
    for (int n = 2; QFileInfo::exists(moved); ++n) {
      moved = QDir(aside).filePath(QStringLiteral("%1 (%2)").arg(a.name).arg(n));
    }
    if (!QFile::rename(target, moved)) {
      return tr("%1 is in the way and can't be moved aside.")
          .arg(QDir::toNativeSeparators(target));
    }
    if (QFileInfo::exists(meta)) {
      QFile::rename(meta, moved + QStringLiteral(".meta"));
    }
    log::info("wabbajack: '{}' had another hash, moved to {}", target, moved);
  }
  if (!QFile::rename(part, target)) {
    return tr("%1 can't be renamed.").arg(QDir::toNativeSeparators(part));
  }
  m_cache->store(target, a.hash);
  m_saveCache.start();

  // the .meta MO2 reads to know where an archive came from, as the list has it
  if (!a.meta.isEmpty() && !QFileInfo::exists(meta)) {
    QSaveFile f(meta);
    if (f.open(QIODevice::WriteOnly)) {
      f.write(a.meta.toUtf8());
      f.commit();
    }
  }

  Entry& e   = m_entries[std::size_t(i)];
  e.received = a.size;
  setStatus(i, Status::Verified);
  emit changed();
  return {};
}

// ---- files downloaded by hand -----------------------------------------------

bool DownloadQueue::needsByHand(int i) const
{
  const Archive& a = m_list->archives[std::size_t(i)];
  const Status s   = m_entries[std::size_t(i)].status;
  if (!belongsInFolder(i)) {
    return false;
  }
  // only a browser gets it, or MO2 Revamped's own try failed
  return s == Status::ByHand || s == Status::Failed || s == Status::WrongHash ||
         (s == Status::Unsupported && a.source != Source::Unknown);
}

bool DownloadQueue::canAdopt(int i) const
{
  return belongsInFolder(i) && m_entries[std::size_t(i)].status != Status::Verified &&
         m_jobs.count(i) == 0;
}

int DownloadQueue::byHandCount() const
{
  int n = 0;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (needsByHand(int(i))) {
      ++n;
    }
  }
  return n;
}

bool DownloadQueue::isWatching() const
{
  if (m_watchFolder.isEmpty() || m_folder.isEmpty()) {
    return false;
  }
  // the same folder under another spelling (a junction, subst) is the same
  const QString watch     = QFileInfo(m_watchFolder).canonicalFilePath();
  const QString downloads = QFileInfo(m_folder).canonicalFilePath();
  return !watch.isEmpty() &&
         watch.compare(downloads.isEmpty() ? m_folder : downloads, Qt::CaseInsensitive) != 0;
}

void DownloadQueue::setWatchFolder(const QString& folder)
{
  m_watchFolder = QDir::cleanPath(QDir::fromNativeSeparators(folder));
  m_seen.clear();
  m_settling.clear();
  if (!m_watch.isActive()) {
    m_watch.setInterval(scaled(4000));
    connect(&m_watch, &QTimer::timeout, this, &DownloadQueue::watchTick,
            Qt::UniqueConnection);
    m_watch.start();
  }
  watchTick();
}

void DownloadQueue::watchTick()
{
  if (!isWatching()) {
    return;
  }
  // the sizes of the files waited for: a file of another size isn't one
  QHash<qint64, std::vector<int>> wanted;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (needsByHand(int(i)) && m_list->archives[i].size > 0) {
      wanted[m_list->archives[i].size].push_back(int(i));
    }
  }
  if (wanted.isEmpty()) {
    m_settling.clear();
    return;
  }

  // what browsers write while downloading: never touched
  static const QStringList unfinished = {".crdownload", ".part", ".partial", ".download",
                                         ".opdownload", ".tmp", ".!ut"};
  // the folder and the folders right in it: download managers (Internet
  // Download Manager, browsers' own rules) sort what they save into
  // Downloads\Compressed and the like. Not the list's own downloads folder
  // when it is one of them
  QFileInfoList files = QDir(m_watchFolder).entryInfoList(QDir::Files);
  const QString own = QDir::cleanPath(m_folder);
  for (const QFileInfo& sub :
       QDir(m_watchFolder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    const QString path = QDir::cleanPath(sub.absoluteFilePath());
    if (sub.isSymLink() || sub.isJunction() ||
        (!own.isEmpty() && (path.compare(own, Qt::CaseInsensitive) == 0 ||
                            own.startsWith(path + u'/', Qt::CaseInsensitive) ||
                            path.startsWith(own + u'/', Qt::CaseInsensitive)))) {
      continue;
    }
    files += QDir(path).entryInfoList(QDir::Files);
  }

  QHash<QString, QPair<qint64, qint64>> settling;
  for (const QFileInfo& fi : files) {
    const QString name = fi.fileName().toLower();
    if (std::any_of(unfinished.begin(), unfinished.end(), [&](const QString& s) {
          return name.endsWith(s);
        })) {
      continue;
    }
    const auto it = wanted.constFind(fi.size());
    if (it == wanted.constEnd()) {
      continue;
    }
    const QString path    = fi.absoluteFilePath();
    const qint64 modified = fi.lastModified().toMSecsSinceEpoch();
    if (m_seen.value(path, -1) == modified) {
      continue;
    }
    // taken only once it hasn't changed for a whole tick: a browser done with it
    const auto now = qMakePair(fi.size(), modified);
    settling.insert(path, now);
    if (m_settling.value(path) != now) {
      continue;
    }
    m_seen.insert(path, modified);
    m_adoptQueue.push_back(Adoption{path, it.value(), false});
  }
  m_settling = settling;
  nextAdoption();
}

void DownloadQueue::adoptFile(int i, const QString& path)
{
  if (!canAdopt(i)) {
    return;
  }
  const QFileInfo candidate(path);
  if (candidate.isFile()) {
    if (const auto why = archiveSizeProblem(candidate.size()); !why.isEmpty()) {
      emit message(why);
      return;
    }
  }
  // the archive's own file, or MO2 Revamped's unfinished download of it
  const QString canonical = QFileInfo(path).canonicalFilePath();
  const QString target    = QFileInfo(pathOf(i)).canonicalFilePath();
  const QString part      = QFileInfo(partPath(i)).canonicalFilePath();
  if (!canonical.isEmpty() && canonical.compare(part, Qt::CaseInsensitive) == 0) {
    emit message(tr("That is MO2 Revamped's own unfinished download of %1.")
                     .arg(m_list->archives[std::size_t(i)].name));
    return;
  }
  if (!canonical.isEmpty() && canonical.compare(target, Qt::CaseInsensitive) == 0) {
    // already where it goes: only its hash is read
    if (!isChecking()) {
      hashJobs({{i, pathOf(i)}}, false);
    }
    return;
  }
  m_adoptQueue.push_back(Adoption{path, {i}, true});
  nextAdoption();
}

void DownloadQueue::nextAdoption()
{
  if (m_adopting || m_adoptQueue.empty()) {
    return;
  }
  // a hash check or a download writes the same entries: it goes first
  if (isChecking()) {
    if (!m_adoptRetry.isActive()) {
      m_adoptRetry.start();
    }
    return;
  }
  Adoption job = m_adoptQueue.front();
  m_adoptQueue.erase(m_adoptQueue.begin());
  job.rows.erase(std::remove_if(job.rows.begin(), job.rows.end(),
                                [&](int i) {
                                  return !canAdopt(i);
                                }),
                 job.rows.end());
  if (job.rows.empty() || m_folder.isEmpty()) {
    QTimer::singleShot(0, this, &DownloadQueue::nextAdoption);
    return;
  }

  m_adopting = true;

  // a file read before, unchanged since: its hash is known
  const QFileInfo fi(job.path);
  const qint64 size     = fi.size();
  const qint64 modified = fi.lastModified().toMSecsSinceEpoch();
  const auto known      = m_watchHashes.constFind(QDir::cleanPath(job.path).toLower());
  if (known != m_watchHashes.constEnd() && known->size == size &&
      known->modified == modified) {
    const uint64_t hash = known->hash;
    QTimer::singleShot(0, this, [this, job, hash] {
      adoptHashed(job, hash);
    });
    return;
  }

  // the user's file hashed where it is first, only read: copied in only when
  // it is one of the list's, so a browser's other downloads aren't copied
  auto cancel   = m_cancelAdopt;
  auto* watcher = new QFutureWatcher<std::optional<uint64_t>>(this);
  connect(watcher, &QFutureWatcherBase::finished, this,
          [this, watcher, job, size, modified] {
            watcher->deleteLater();
            const auto hash = watcher->result();
            // kept when the file didn't change while it was read
            const QFileInfo now(job.path);
            if (hash && now.size() == size &&
                now.lastModified().toMSecsSinceEpoch() == modified) {
              m_watchHashes.insert(QDir::cleanPath(job.path).toLower(),
                                   WatchedHash{size, modified, *hash});
            }
            adoptHashed(job, hash);
          });
  const QString source = job.path;
  watcher->setFuture(QtConcurrent::run([source, cancel]() -> std::optional<uint64_t> {
    const LowPriority low(LowPriority::Mode::Background);
    try {
      return hashFile(source, cancel.get());
    // cov-exclude-begin: hashFile throws only when memory runs out
    } catch (...) {
      return std::nullopt;
    }
    // cov-exclude-end
  }));
}

void DownloadQueue::adoptHashed(Adoption job, std::optional<uint64_t> hash)
{
  if (!hash) {
    m_adopting = false;
    // read again at the next tick (the browser or an antivirus held it)
    m_seen.remove(job.path);
    if (job.byUser) {
      emit message(tr("%1 can't be read.").arg(QDir::toNativeSeparators(job.path)));
    }
    nextAdoption();
    return;
  }

  int matched = -1;
  bool taken  = false;  // the right file, but its entry was filled meanwhile
  for (int i : job.rows) {
    if (m_list->archives[std::size_t(i)].hash == *hash) {
      if (isChecking()) {
        // a hash check began meanwhile: the file is taken at a later tick
        m_seen.remove(job.path);
        taken = true;
      } else if (canAdopt(i)) {
        matched = i;
      } else {
        taken = true;
      }
      break;
    }
  }
  if (matched < 0 || m_folder.isEmpty()) {
    m_adopting = false;
    if (job.byUser && !taken) {
      emit message(tr("%1 isn't the list's %2 (its hash differs).")
                       .arg(QFileInfo(job.path).fileName(),
                            m_list->archives[std::size_t(job.rows.front())].name));
    }
    emit changed();
    nextAdoption();
    return;
  }
  copyAdopted(job, matched);
}

void DownloadQueue::copyAdopted(Adoption job, int row)
{
  // the right file, but no room for its copy: said once, and not read nor
  // copied again at every tick (a full disk filled again and again) until
  // the file changes or the user takes it by hand
  const qint64 size = QFileInfo(job.path).size();
  if (const auto why = archiveSizeProblem(size); !why.isEmpty()) {
    m_adopting = false;
    setStatus(row, Status::Failed, why);
    emit changed();
    nextAdoption();
    return;
  }
  const qint64 free = freeSpace();
  if (!DownloadLimits::fits(free, size)) {
    m_adopting = false;
    setStatus(row, Status::Failed,
              tr("%1 is in %2, but the downloads folder's drive has no room for it (%3 "
                 "needed, %4 free).")
                  .arg(QFileInfo(job.path).fileName(),
                       QDir::toNativeSeparators(QFileInfo(job.path).absolutePath()),
                       localizedByteSize(size), localizedByteSize(free)));
    emit changed();
    nextAdoption();
    return;
  }

  // copied into the downloads folder's own place, hashed on the way: what is
  // kept is what was checked, even if the user's file changed since its read
  const QString aside = QDir(stateFolder(m_folder)).filePath("adopting");
  QDir().mkpath(aside);
  // MO2 Revamped: a name no one has, made here at once: another window on
  // these downloads (a second list) numbers its copies from 1 too. Removing
  // "its" name deleted that window's copy, or both wrote into one file, and
  // the mix was kept as checked (each hashed what it read, not the file)
  QString copy;
  bool reserved = false;
  for (int tries = 0; tries < 1000 && !reserved; ++tries) {
    copy = QDir(aside).filePath(QString::number(++m_adopted));
    QFile reserve(copy);
    reserved = reserve.open(QIODevice::NewOnly);
    if (!reserved && !QFileInfo::exists(copy)) {
      break;  // can't be made at all (the folder isn't there): the copy fails below
    }
  }
  if (!reserved) {
    // every name tried is someone's: never written into nor removed, the copy
    // fails below as one that can't be made
    copy.clear();
  }

  auto cancel   = m_cancelAdopt;
  auto* watcher = new QFutureWatcher<std::optional<uint64_t>>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, job, row, copy, cancel] {
    watcher->deleteLater();
    m_adopting       = false;
    const auto hash  = watcher->result();
    const Archive& a = m_list->archives[std::size_t(row)];
    // the source was read whole and is the list's: a copy that failed is the
    // copy's own problem (the drive full, an antivirus holding it). It stops
    // there, with its reason, instead of reading and copying the file again
    // at every tick
    if (!hash && !cancel->load() && QFileInfo(job.path).size() == a.size && canAdopt(row) &&
        !isChecking()) {
      QFile::remove(copy);
      setStatus(row, Status::Failed,
                tr("%1 couldn't be copied into the downloads folder (is its drive full?). "
                   "Free some space, then choose it with a right click, Choose the downloaded file.")
                    .arg(QFileInfo(job.path).fileName()));
      if (job.byUser) {
        emit message(tr("%1 couldn't be copied into the downloads folder.")
                         .arg(QDir::toNativeSeparators(job.path)));
      }
      emit changed();
      nextAdoption();
      return;
    }
    if (!hash || *hash != a.hash || isChecking() || !canAdopt(row)) {
      QFile::remove(copy);
      // changed meanwhile, held, or a check or the user filled the entry:
      // looked at again at a later tick
      m_seen.remove(job.path);
      m_watchHashes.remove(QDir::cleanPath(job.path).toLower());
      if (job.byUser && !hash) {
        emit message(tr("%1 can't be read.").arg(QDir::toNativeSeparators(job.path)));
      } else if (job.byUser && *hash != a.hash) {
        emit message(tr("%1 isn't the list's %2 (its hash differs).")
                         .arg(QFileInfo(job.path).fileName(), a.name));
      }
      emit changed();
      nextAdoption();
      return;
    }

    const QString part = partPath(row);
    QFile::remove(part);  // ours: an unfinished download of the same archive
    QString problem;
    if (!QFile::rename(copy, part)) {
      QFile::remove(copy);
      problem = tr("%1 can't be written.").arg(QDir::toNativeSeparators(part));
    } else {
      problem = putInPlace(row);
    }
    if (problem.isEmpty()) {
      emit message(tr("%1 was taken from %2.")
                       .arg(a.name, QDir::toNativeSeparators(QFileInfo(job.path).absolutePath())));
    } else {
      setStatus(row, Status::Failed, problem);
    }
    emit changed();
    nextAdoption();
  });
  const QString source = job.path;
  watcher->setFuture(QtConcurrent::run([source, copy, cancel]() -> std::optional<uint64_t> {
    const LowPriority low(LowPriority::Mode::Background);
    try {
      const auto hash = copyFile(source, copy, cancel.get());
      if (!hash) {
        QFile::remove(copy);
      }
      return hash;
    // cov-exclude-begin: copyFile throws only when memory runs out
    } catch (...) {
      QFile::remove(copy);
      return std::nullopt;
    }
    // cov-exclude-end
  }));
}

// Calls from network replies run on the queue's thread. Charge a single
// budget across concurrent jobs and retries, and sample the drive again
// before each write (including a write into a pre-sized CDN file).
bool DownloadQueue::admitWrite(int i, qint64 bytes)
{
  if (bytes < 0 || bytes > m_writeRemaining) {
    stopForStorage(i, true);
    return false;
  }
  if (!DownloadLimits::fits(freeSpace(), bytes)) {
    stopForStorage(i);
    return false;
  }
  m_writeRemaining -= bytes;
  return true;
}

void DownloadQueue::discardPart(int i)
{
  Entry& e = m_entries[std::size_t(i)];
  const auto it = m_jobs.find(i);
  if (it == m_jobs.end() && !e.createdPart) {
    return;
  }
  const QString part = it == m_jobs.end() ? partPath(i) : it->second->file.fileName();
  cancelJob(i);  // close the file before trying to remove it on Windows
  const QFileInfo info(part);
  if (!part.isEmpty() && part == partPath(i) && info.isFile() && !info.isSymLink()) {
    QFile::remove(part);
  }
  e.received = 0;
  e.createdPart = false;
}

void DownloadQueue::stopForStorage(int i, bool limitReached)
{
  // Don't let a failed write advance to the next archive. Keep valid
  // concurrent downloads resumable, just as on a user-initiated pause.
  m_running = false;
  discardPart(i);
  const QString reason = limitReached
      ? tr("The automatic downloads exceed the limit of %1.")
            .arg(localizedByteSize(DownloadLimits::maxBytes))
      : tr("Downloads stopped. Keep %1 free on the drive. The disk is full, "
           "its free space is unknown or %2 can't be written.")
            .arg(localizedByteSize(DownloadLimits::reserve),
                 QDir::toNativeSeparators(partPath(i)));
  Entry& e = m_entries[std::size_t(i)];
  e.status = Status::Failed;
  e.reason = reason;
  pause();
  emit entryChanged(i);
  emit message(reason);
  emit runFinished();
}

void DownloadQueue::cancelJob(int i)
{
  auto it = m_jobs.find(i);
  if (it == m_jobs.end()) {
    return;
  }
  Job& j = *it->second;
  if (j.reply) {
    j.reply->disconnect(this);
    j.reply->abort();
    j.reply->deleteLater();
  }
  if (j.file.isOpen()) {
    j.file.close();
  }
  m_jobs.erase(it);
}

void DownloadQueue::failDownload(int i, const QString& reason, bool retry)
{
  Entry& e = m_entries[std::size_t(i)];
  const bool again = retry && m_running && e.retries < MaxRetries;
  if (!again && e.createdPart) {
    discardPart(i);
  } else {
    cancelJob(i);
  }
  log::warn("wabbajack: '{}' failed: {}", m_list->archives[std::size_t(i)].name, reason);
  if (again) {
    ++e.retries;
    e.retryAt.start();
    setStatus(i, Status::Queued, reason);
  } else {
    setStatus(i, Status::Failed, reason);
  }
  emit changed();
  QTimer::singleShot(0, this, &DownloadQueue::pumpQueue);
}

// ---- text -----------------------------------------------------------------

QString DownloadQueue::statusText(int i) const
{
  const Entry& e = m_entries[std::size_t(i)];
  auto progress  = [&] {
    const int percent = e.total > 0 ? int(e.received * 100 / e.total) : 0;
    QString text      = tr("Downloading %1%").arg(percent);
    const auto it     = m_jobs.find(i);
    if (it != m_jobs.end() && it->second->speed > 0) {
      text += QStringLiteral(" · ") + speedText(it->second->speed);
    }
    return text;
  };

  switch (e.status) {
  case Status::Unknown:
    return {};
  case Status::Missing:
    return e.received > 0 ? tr("Not downloaded (%1 already)").arg(localizedByteSize(e.received))
                          : tr("Not downloaded");
  case Status::Present:
    return tr("In the folder");
  case Status::Verified:
    return tr("In the folder, verified");
  case Status::WrongHash:
    return tr("In the folder, but a different file");
  case Status::GameFound:
    return tr("In the game, verified");
  case Status::GameDiffers:
    return tr("In the game, but another version");
  case Status::GameMissing:
    return tr("Not in the game folder");
  case Status::Queued:
    return e.retries > 0 ? tr("Waiting to try again (%1)").arg(e.reason) : tr("Waiting");
  case Status::NeedsClick:
    return tr("Press Slow download on Nexus");
  case Status::Requesting:
    return tr("Asking for the file…");
  case Status::Downloading:
    return progress();
  case Status::Verifying:
    return tr("Checking its hash…");
  case Status::Failed:
    return tr("Failed: %1").arg(e.reason);
  case Status::ByHand:
    return e.reason.isEmpty() ? tr("Download it in the browser (double-click)") : e.reason;
  case Status::NotNeeded:
    return tr("Not needed");
  case Status::Unsupported:
    return e.reason.isEmpty() ? tr("Unknown source") : e.reason;
  }
  return {};  // cov-exclude: every status has its case above
}

}  // namespace Wabbajack
