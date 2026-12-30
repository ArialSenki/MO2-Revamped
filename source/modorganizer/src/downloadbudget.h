#pragma once

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QNetworkReply>
#include <QStorageInfo>
#include <QVariant>
#include <algorithm>
#include <limits>

namespace Revamped
{
struct DownloadBudget
{
  static qint64 setting(const char* key, qint64 fallback)
  {
    bool ok = false;
    auto mib = qEnvironmentVariable(key).toLongLong(&ok);
    if (!ok || mib <= 0 || mib > std::numeric_limits<qint64>::max() / 1048576)
      mib = fallback;
    return mib * 1048576;
  }

  qint64 maximum = setting("MO2_MAX_DOWNLOAD_MIB", 64 * 1024);
  qint64 reserve = setting("MO2_MIN_FREE_MIB", 2048);

  bool fits(qint64 existing, qint64 incoming, qint64 free) const
  {
    return existing >= 0 && existing <= maximum && incoming >= 0 &&
           incoming <= maximum - existing && free >= reserve &&
           incoming <= free - reserve;
  }

  struct Space
  {
    QByteArray volume;
    qint64 free;
  };

  static Space available(const QFile& file)
  {
    const QStorageInfo disk(QFileInfo(file).absolutePath());
    if (!disk.isValid() || !disk.isReady())
      return {{}, -1};
    return {disk.device().isEmpty() ? disk.rootPath().toUtf8() : disk.device(),
            disk.bytesAvailable()};
  }

  // Reserve only bytes still to come. The filesystem already accounts for
  // flushed data, including any previous partial download on this drive.
  bool claim(QNetworkReply* reply, Space space, qint64 bytes)
  {
    release(reply);
    if (bytes < 0 || bytes > maximum || space.free < reserve)
      return false;
    qint64 left = space.free - reserve;
    for (const auto& other : m_pending) {
      if (other.volume == space.volume) {
        if (other.bytes > left)
          return false;
        left -= other.bytes;
      }
    }
    if (bytes > left)
      return false;
    if (bytes > 0)
      m_pending.insert(reply, Pending{space.volume, bytes});
    return true;
  }

  void release(QNetworkReply* reply) { m_pending.remove(reply); }

  bool begin(QFile& file, QNetworkReply* reply, bool resume)
  {
    const qint64 offset = resume && file.exists() ? file.size() : 0;
    reply->setProperty("mo2Offset", offset);
    reply->setProperty("mo2Received", qint64(0));
    return checkHeaders(file, reply);
  }

  static bool exceeded(QNetworkReply* reply)
  {
    return reply->property("mo2QuotaExceeded").toBool();
  }

  // Headers normally arrive after opening the output. A 200 in response
  // to a Range request will replace the partial file, not append to it.
  bool checkHeaders(const QFile& file, QNetworkReply* reply)
  {
    if (exceeded(reply))
      return false;
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const qint64 offset = reply->property("mo2Offset").toLongLong();
    const bool restart = offset > 0 && status == 200;
    if ((status != 0 && status != 200 && status != 206) ||
        (restart && reply->header(QNetworkRequest::ContentTypeHeader).toString()
                        .startsWith("text", Qt::CaseInsensitive))) {
      // Neither a redirect nor an error page will be stored as a file.
      release(reply);
      return true;
    }
    const qint64 received = reply->property("mo2Received").toLongLong();
    const qint64 length = std::max<qint64>(
        0, reply->header(QNetworkRequest::ContentLengthHeader).toLongLong());
    const qint64 base = restart ? 0 : offset;
    if (base > maximum || length > maximum - base ||
        !claim(reply, available(file),
               std::max<qint64>(0, length - (restart ? offset : received)))) {
      return stop(reply);
    }
    return true;
  }

  // Serialize space checks with writes. Flush before releasing the guard so
  // the next check sees the space consumed. Count real bytes independently
  // of the advertised size, including a final block delivered at finished().
  qint64 write(QFile& file, QNetworkReply* reply, const QByteArray& data)
  {
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    if (exceeded(reply))
      return -1;
    const qint64 length = std::max<qint64>(
        0, reply->header(QNetworkRequest::ContentLengthHeader).toLongLong());
    const qint64 offset = reply->property("mo2Offset").toLongLong();
    const qint64 received = reply->property("mo2Received").toLongLong();
    const auto space = available(file);
    const qint64 incoming = std::max<qint64>(data.size(), length - received);
    if (offset > maximum || received > maximum - offset ||
        incoming > maximum - offset - received ||
        !fits(file.size(), data.size(), space.free) || !claim(reply, space, incoming)) {
      stop(reply);
      return -1;
    }
    const qint64 written = file.write(data);
    if (written != data.size() || !file.flush()) {
      release(reply);
      return -1;
    }
    reply->setProperty("mo2Received", received + written);
    if (incoming > written)
      m_pending[reply].bytes -= written;
    else
      release(reply);
    return written;
  }

private:
  struct Pending
  {
    QByteArray volume;
    qint64 bytes;
  };
  QHash<QNetworkReply*, Pending> m_pending;

  bool stop(QNetworkReply* reply)
  {
    release(reply);
    reply->setProperty("mo2QuotaExceeded", true);
    return false;
  }
};
}
