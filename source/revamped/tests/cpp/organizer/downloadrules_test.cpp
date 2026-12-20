// MO2 Revamped: tests for the download manager's decisions (downloadrules.cpp,
// not shipped): names and collisions, what a file in the downloads folder is,
// how a reply ended (partial, refused, web page, resume ignored) and the retry
// delays.
// Build and run: run.ps1 in this folder.
#include "downloadrules.h"

#include <QSet>
#include <QString>

#include <cstdio>
#include <set>

using namespace DownloadRules;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

void testNames()
{
  const QSet<QString> none;
  // free
  CHECK(!nameTaken("a.zip", false, false, false, none, {}));
  // the file or its partial exists
  CHECK(nameTaken("a.zip", false, true, false, none, {}));
  CHECK(nameTaken("a.zip", false, false, true, none, {}));
  // in progress only: a finished file there doesn't count, a partial does
  CHECK(!nameTaken("a.zip", true, true, false, none, {}));
  CHECK(nameTaken("a.zip", true, false, true, none, {}));
  // a download about to start under it, in any case
  CHECK(nameTaken("A.ZIP", false, false, false, QSet<QString>{"a.zip"}, {}));
  // one in the list, in any case; a finished one only when not "in progress only"
  CHECK(nameTaken("a.zip", false, false, false, none, {{"A.Zip", false}}));
  CHECK(!nameTaken("a.zip", true, false, false, none, {{"A.Zip", false}}));
  CHECK(nameTaken("a.zip", true, false, false, none, {{"A.Zip", true}}));
  CHECK(!nameTaken("a.zip", false, false, false, none, {{"b.zip", true}}));

  // unique names
  std::set<QString> taken;
  auto isTaken = [&](const QString& n) { return taken.count(n) > 0; };
  CHECK(uniqueName("a.zip", isTaken) == "a.zip");
  taken = {"a.zip"};
  CHECK(uniqueName("a.zip", isTaken) == "1_a.zip");
  taken = {"a.zip", "1_a.zip", "2_a.zip"};
  CHECK(uniqueName("a.zip", isTaken) == "3_a.zip");
  // a gap is filled
  taken = {"a.zip", "2_a.zip"};
  CHECK(uniqueName("a.zip", isTaken) == "1_a.zip");
  // the prefixed name itself taken, the base free
  taken = {"1_a.zip"};
  CHECK(uniqueName("a.zip", isTaken) == "a.zip");
}

void testClassify()
{
  auto k = classifyFile("Mod.7z", false, false, false);
  CHECK(k.name == "Mod.7z" && k.kind == Kind::Ready && !k.nameIsFallback);
  CHECK(classifyFile("Mod.7z", true, false, false).kind == Kind::Paused);
  CHECK(classifyFile("Mod.7z", false, true, false).kind == Kind::Uninstalled);
  CHECK(classifyFile("Mod.7z", false, false, true).kind == Kind::Installed);
  // paused beats the rest; uninstalled beats installed
  CHECK(classifyFile("Mod.7z", true, true, true).kind == Kind::Paused);
  CHECK(classifyFile("Mod.7z", false, true, true).kind == Kind::Uninstalled);

  // a partial file is paused whatever its meta says, under its real name
  k = classifyFile("Mod.7z.unfinished", false, false, true);
  CHECK(k.name == "Mod.7z" && k.kind == Kind::Paused && !k.nameIsFallback);
  // a nameless link's partial waits for its name
  CHECK(classifyFile("unknown.unfinished", false, false, false).nameIsFallback);
  CHECK(classifyFile("3_unknown.unfinished", false, false, false).nameIsFallback);
  CHECK(!classifyFile("my_unknown.unfinished", false, false, false).nameIsFallback);
  CHECK(!classifyFile("unknown2.unfinished", false, false, false).nameIsFallback);
  // a finished file called unknown is not waiting for anything
  CHECK(!classifyFile("unknown", false, false, false).nameIsFallback);
  // only the suffix is cut
  CHECK(classifyFile("a.unfinished.7z.unfinished", false, false, false).name ==
        "a.unfinished.7z");

  CHECK(metaName("0").isEmpty());
  CHECK(metaName("") == "");
  CHECK(metaName("Name") == "Name");
  CHECK(metaName("00") == "00");
}

void testReplies()
{
  CHECK(isLinkRefused(401) && isLinkRefused(403) && isLinkRefused(410));
  CHECK(!isLinkRefused(200) && !isLinkRefused(404) && !isLinkRefused(0) &&
        !isLinkRefused(416));

  CHECK(isWebPageOnResume(100, 200, "text/html; charset=utf-8"));
  CHECK(isWebPageOnResume(100, 200, "TEXT/HTML"));
  CHECK(!isWebPageOnResume(0, 200, "text/html"));    // a first request is no resume
  CHECK(!isWebPageOnResume(100, 206, "text/html"));  // a real partial answer
  CHECK(!isWebPageOnResume(100, 200, "application/zip"));
  CHECK(!isWebPageOnResume(100, 200, ""));

  // not HTTP (a local file), a partial answer: the data is the file's
  CHECK(classifyReplyData(0, 0, "") == ReplyData::Accept);
  CHECK(classifyReplyData(0, 500, "text/html") == ReplyData::Accept);
  CHECK(classifyReplyData(206, 500, "") == ReplyData::Accept);
  // a whole answer to a first request
  CHECK(classifyReplyData(200, 0, "application/zip") == ReplyData::Accept);
  // a web page also as a first answer is data (the caller checks the type apart)
  CHECK(classifyReplyData(200, 0, "text/html") == ReplyData::Accept);
  // a whole answer to a resume: starts over
  CHECK(classifyReplyData(200, 500, "application/octet-stream") ==
        ReplyData::AcceptRestart);
  // a web page to a resume, errors and redirects: not the file's
  CHECK(classifyReplyData(200, 500, "text/html") == ReplyData::Reject);
  CHECK(classifyReplyData(403, 0, "") == ReplyData::Reject);
  CHECK(classifyReplyData(416, 500, "") == ReplyData::Reject);
  CHECK(classifyReplyData(404, 500, "application/zip") == ReplyData::Reject);
  CHECK(classifyReplyData(302, 0, "") == ReplyData::Reject);
}

void testEnd()
{
  // all of it came
  CHECK(!endedShort(true, 200, 1000, 1000, 0));
  // cut before the end
  CHECK(endedShort(true, 200, 1000, 400, 0));
  // a resume: the length is of the rest
  CHECK(!endedShort(true, 206, 600, 1000, 400));
  CHECK(endedShort(true, 206, 600, 900, 400));
  // an error is not "short": it is handled as an error
  CHECK(!endedShort(false, 200, 1000, 400, 0));
  // unknown length, or an error status: nothing to compare
  CHECK(!endedShort(true, 200, 0, 400, 0));
  CHECK(!endedShort(true, 200, -1, 400, 0));
  CHECK(!endedShort(true, 404, 1000, 0, 0));
  CHECK(!endedShort(true, 304, 1000, 0, 0));
  // more than the length (a header that undercounts) is fine
  CHECK(!endedShort(true, 200, 1000, 1200, 0));

  CHECK(!endedInError(1000, 200, false, false, false));
  CHECK(endedInError(0, 200, false, false, false));  // nothing written
  CHECK(endedInError(1000, 416, false, false, false));
  CHECK(endedInError(1000, 200, true, false, false));
  CHECK(endedInError(1000, 200, false, true, false));
  CHECK(endedInError(1000, 200, false, false, true));
}

void testRetry()
{
  // three automatic retries: after 2, 10 and 30 seconds
  CHECK(retryDelaySeconds(2, 3) == 2);
  CHECK(retryDelaySeconds(1, 3) == 10);
  CHECK(retryDelaySeconds(0, 3) == 30);
  // never out of the table
  CHECK(retryDelaySeconds(3, 3) == 2);
  CHECK(retryDelaySeconds(-5, 3) == 30);
  CHECK(retryDelaySeconds(0, 10) == 30);
  CHECK(retryDelaySeconds(9, 10) == 2);
}
}  // namespace

int main()
{
  testNames();
  testClassify();
  testReplies();
  testEnd();
  testRetry();
  std::printf("downloadrules_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
