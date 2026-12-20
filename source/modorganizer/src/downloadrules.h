#ifndef MODORGANIZER_DOWNLOADRULES_H
#define MODORGANIZER_DOWNLOADRULES_H

#include <QSet>
#include <QString>

#include <functional>
#include <vector>

// MO2 Revamped: the decisions of the download manager that need no network or
// widgets (names, what a .meta file says a download is, how a reply ended,
// what to do with its data), so they can be tested on their own
namespace DownloadRules
{

// the one of a download in the list, as far as the file and its .meta say
struct ActiveName
{
  QString fileName;
  bool inProgress;  // not finished yet (before the ready state)
};

// whether a download of that name is taken: the file (or, for inProgressOnly, only
// its .unfinished) exists, another is about to start under it, or one in the
// list has it; names compare ignoring case
bool nameTaken(const QString& fileName, bool inProgressOnly, bool fileExists,
               bool unfinishedExists, const QSet<QString>& startingLower,
               const std::vector<ActiveName>& active);

// the name a download is saved under: the given one, or "1_name", "2_name"...
// the first that isn't taken
QString uniqueName(const QString& name, const std::function<bool(const QString&)>& taken);

enum class Kind
{
  Ready,
  Paused,
  Installed,
  Uninstalled
};

struct FileKind
{
  QString name;  // without ".unfinished"
  Kind kind = Kind::Ready;
  // a nameless link's download, paused before the server named it ("unknown",
  // "1_unknown"): it still waits for its name when it is resumed
  bool nameIsFallback = false;
};

// what a file in the downloads folder is, from its name and the .meta's flags
FileKind classifyFile(const QString& fileName, bool paused, bool uninstalled,
                      bool installed);

// a name read from a .meta: "0" is what an earlier version wrote for none
QString metaName(const QString& name);

// Nexus' CDN answers an expired or foreign link with one of these
bool isLinkRefused(int httpStatus);

// a resume answered with a whole web page (a captive portal's, a block page)
bool isWebPageOnResume(qint64 resumePos, int httpStatus, const QString& contentType);

enum class ReplyData
{
  Accept,         // the data is the file's
  AcceptRestart,  // all of the file came instead of the rest: it starts over
  Reject          // not the file's (an error page): not written
};

ReplyData classifyReplyData(int httpStatus, qint64 resumePos, const QString& contentType);

// a reply that ended "without error" short of the length the server gave (a cut
// connection, an HTTP/2 reset) isn't the whole file
bool endedShort(bool replyHadNoError, int httpStatus, qint64 contentLength,
                qint64 outputSize, qint64 resumePos);

// whether the download that ended counts as failed: nothing written, a refused
// range (416), stalled, short, or an error that isn't a cancel
bool endedInError(qint64 outputSize, int httpStatus, bool stalled, bool shortRead,
                  bool replyHadRealError);

// seconds to wait before an automatic retry, by the tries left after this one
int retryDelaySeconds(int triesLeft, int automaticRetries);

}  // namespace DownloadRules

#endif  // MODORGANIZER_DOWNLOADRULES_H
