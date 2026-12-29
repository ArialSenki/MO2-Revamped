#pragma once
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QStorageInfo>
#include <QVariant>
#include <QMutex>
#include <limits>

namespace Revamped {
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

  static qint64 available(const QFile& file)
  {
    const QStorageInfo disk(QFileInfo(file).absolutePath());
    return disk.isValid() && disk.isReady() ? disk.bytesAvailable() : -1;
  }

  static bool begin(QFile& file, QNetworkReply* reply, bool resume)
  {
    const qint64 offset = resume && file.exists() ? file.size() : 0;
    reply->setProperty("mo2Offset", offset);
    reply->setProperty("mo2Received", qint64(0));
    const auto length = reply->header(QNetworkRequest::ContentLengthHeader);
    return DownloadBudget{}.fits(offset, length.isValid() ? length.toLongLong() : 0,
                                 available(file));
  }

  static bool exceeded(QNetworkReply* reply)
  {
    return reply->property("mo2QuotaExceeded").toBool();
  }

  // Serialise space checks with writes across concurrent downloads. Flush
  // before releasing the guard so the next check sees the space consumed.
  static qint64 write(QFile& file, QNetworkReply* reply, const QByteArray& data)
  {
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    if (exceeded(reply)) return -1;
    const auto length = reply->header(QNetworkRequest::ContentLengthHeader);
    const qint64 offset = reply->property("mo2Offset").toLongLong();
    const qint64 received = reply->property("mo2Received").toLongLong();
    const auto free = available(file);
    DownloadBudget limit;
    if (offset > limit.maximum || received > limit.maximum - offset ||
        data.size() > limit.maximum - offset - received ||
        (length.isValid() && length.toLongLong() > limit.maximum - offset) ||
        !limit.fits(file.size(), data.size(), free)) {
      reply->setProperty("mo2QuotaExceeded", true);
      return -1;
    }
    reply->setProperty("mo2Received", received + data.size());
    const qint64 written = file.write(data);
    return file.flush() ? written : -1;
  }
};
}
