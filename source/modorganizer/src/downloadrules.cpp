#include "downloadrules.h"

#include <QRegularExpression>

#include <algorithm>

namespace DownloadRules
{

bool nameTaken(const QString& fileName, bool inProgressOnly, bool fileExists,
               bool unfinishedExists, const QSet<QString>& startingLower,
               const std::vector<ActiveName>& active)
{
  if ((!inProgressOnly && fileExists) || unfinishedExists) {
    return true;
  }
  if (startingLower.contains(fileName.toLower())) {
    return true;
  }
  for (const ActiveName& info : active) {
    if (info.fileName.compare(fileName, Qt::CaseInsensitive) == 0 &&
        (!inProgressOnly || info.inProgress)) {
      return true;
    }
  }
  return false;
}

QString uniqueName(const QString& name, const std::function<bool(const QString&)>& taken)
{
  if (!taken(name)) {
    return name;
  }
  int i = 1;
  while (taken(QString("%1_%2").arg(i).arg(name))) {
    ++i;
  }
  return QString("%1_%2").arg(i).arg(name);
}

FileKind classifyFile(const QString& fileName, bool paused, bool uninstalled,
                      bool installed)
{
  static const QString unfinished = QStringLiteral(".unfinished");
  FileKind result;
  if (fileName.endsWith(unfinished)) {
    result.name = fileName.mid(0, fileName.length() - unfinished.length());
    result.kind = Kind::Paused;
    static const QRegularExpression fallbackName(QStringLiteral("^(\\d+_)?unknown$"));
    result.nameIsFallback = fallbackName.match(result.name).hasMatch();
    return result;
  }
  result.name = fileName;
  if (paused) {
    result.kind = Kind::Paused;
  } else if (uninstalled) {
    result.kind = Kind::Uninstalled;
  } else if (installed) {
    result.kind = Kind::Installed;
  } else {
    result.kind = Kind::Ready;
  }
  return result;
}

QString metaName(const QString& name)
{
  // bug in earlier version
  return name == QLatin1String("0") ? QString() : name;
}

bool isLinkRefused(int httpStatus)
{
  return httpStatus == 401 || httpStatus == 403 || httpStatus == 410;
}

bool isWebPageOnResume(qint64 resumePos, int httpStatus, const QString& contentType)
{
  return resumePos > 0 && httpStatus == 200 &&
         contentType.startsWith("text", Qt::CaseInsensitive);
}

ReplyData classifyReplyData(int httpStatus, qint64 resumePos, const QString& contentType)
{
  // 0: not HTTP
  if (httpStatus == 0 || httpStatus == 206) {
    return ReplyData::Accept;
  }
  if (httpStatus != 200 || isWebPageOnResume(resumePos, httpStatus, contentType)) {
    return ReplyData::Reject;
  }
  // the server ignored the range of a resume and sends the whole file
  return resumePos > 0 ? ReplyData::AcceptRestart : ReplyData::Accept;
}

bool endedShort(bool replyHadNoError, int httpStatus, qint64 contentLength,
                qint64 outputSize, qint64 resumePos)
{
  return replyHadNoError && httpStatus >= 200 && httpStatus < 300 && contentLength > 0 &&
         outputSize < resumePos + contentLength;
}

bool endedInError(qint64 outputSize, int httpStatus, bool stalled, bool shortRead,
                  bool replyHadRealError)
{
  return outputSize == 0 || httpStatus == 416 || stalled || shortRead ||
         replyHadRealError;
}

int retryDelaySeconds(int triesLeft, int automaticRetries)
{
  static const int delays[] = {2, 10, 30};
  return delays[std::clamp(automaticRetries - 1 - triesLeft, 0, 2)];
}

}  // namespace DownloadRules
