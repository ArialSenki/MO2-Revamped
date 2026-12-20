// MO2 Revamped: tests for CSVBuilder (csvbuilder.cpp) and the download servers'
// list (serverinfo.cpp), which the download manager sorts by (not shipped).
// Build and run: run.ps1 in this folder.
#include "csvbuilder.h"
#include "serverinfo.h"

#include <QBuffer>
#include <QDate>
#include <QString>

#include <cstdio>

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

template <class F>
bool throws(F&& f)
{
  try {
    f();
  } catch (const CSVException&) {
    return true;
  }
  return false;
}

QByteArray runCsv(CSVBuilder::EQuoteMode stringMode, const QString& text)
{
  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  CSVBuilder b(&buffer);
  b.setEscapeMode(CSVBuilder::TYPE_STRING, stringMode);
  b.setFields({{"name", CSVBuilder::TYPE_STRING}});
  b.setRowField("name", text);
  b.writeRow();
  return buffer.data();
}

void testCsv()
{
  using B = CSVBuilder;
  {
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    B b(&buffer);
    b.setFields({{"id", B::TYPE_INTEGER}, {"name", B::TYPE_STRING}, {"ratio", B::TYPE_FLOAT}});
    b.setDefault("ratio", 0.5);
    b.writeHeader();
    b.setRowField("id", 7);
    b.setRowField("name", "plain");
    b.writeRow();
    b.setRowField("id", "12");  // a string that is a number
    b.setRowField("name", "a, b");
    b.setRowField("ratio", 2.25);
    b.writeRow();
    CHECK(buffer.data() == "id,name,ratio\r\n7,plain,0.5\r\n12,\"a, b\",2.25\r\n");
  }

  // quote modes
  CHECK(runCsv(B::QUOTE_ONDEMAND, "plain") == "plain\r\n");
  CHECK(runCsv(B::QUOTE_ONDEMAND, "a,b") == "\"a,b\"\r\n");
  CHECK(runCsv(B::QUOTE_ONDEMAND, "a\nb") == "\"a\nb\"\r\n");
  CHECK(runCsv(B::QUOTE_ONDEMAND, "say \"hi\"") == "\"say \"\"hi\"\"\"\r\n");
  CHECK(runCsv(B::QUOTE_ALWAYS, "plain") == "\"plain\"\r\n");
  CHECK(runCsv(B::QUOTE_ALWAYS, "a\"b") == "\"a\"\"b\"\r\n");
  CHECK(runCsv(B::QUOTE_NEVER, "a,b") == "a,b\r\n");

  // numbers can be quoted too
  {
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    B b(&buffer);
    b.setEscapeMode(B::TYPE_INTEGER, B::QUOTE_ALWAYS);
    b.setEscapeMode(B::TYPE_FLOAT, B::QUOTE_ALWAYS);
    b.setFields({{"i", B::TYPE_INTEGER}, {"f", B::TYPE_FLOAT}});
    b.setRowField("i", 3);
    b.setRowField("f", 1.5);
    b.writeRow();
    CHECK(buffer.data() == "\"3\",\"1.5\"\r\n");
  }

  // mistakes
  {
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    B b(&buffer);
    CHECK(throws([&] { b.writeHeader(); }));  // no fields yet
    CHECK(throws([&] { b.setFields({{"a,b", B::TYPE_STRING}}); }));
    CHECK(throws([&] { b.setFields({{"a\"b", B::TYPE_STRING}}); }));
    CHECK(throws([&] { b.setFields({{"a\nb", B::TYPE_STRING}}); }));
    CHECK(throws([&] { b.setFields({{"a\rb", B::TYPE_STRING}}); }));
    CHECK(throws([&] { b.setFields({{"", B::TYPE_STRING}}); }));
    b.setFields({{"i", B::TYPE_INTEGER}, {"s", B::TYPE_STRING}, {"f", B::TYPE_FLOAT}});
    CHECK(throws([&] { b.setRowField("nope", 1); }));
    CHECK(throws([&] { b.setRowField("i", QVariant::fromValue(QStringList{"x"})); }));
    CHECK(throws([&] { b.setRowField("f", QVariant::fromValue(QStringList{"x"})); }));
    CHECK(throws([&] { b.setRowField("s", QVariant::fromValue(QVariantMap{{"k", 1}})); }));
    CHECK(throws([&] { b.setDefault("nope", 1); }));
    b.setRowField("i", 1);
    CHECK(throws([&] { b.writeRow(); }));  // a field without a value or a default
    try {
      b.setRowField("nope", 1);
    } catch (const CSVException& e) {
      CHECK(QByteArray(e.what()).contains("nope"));
    }
  }
}

void testServers()
{
  const QDate today = QDate::currentDate();

  ServerInfo empty;
  CHECK(empty.name().isEmpty() && !empty.isPremium() && empty.preferred() == 0);
  CHECK(empty.averageSpeed() == 0 && empty.lastDownloads().empty());

  // at most five speeds are kept
  ServerInfo s("CDN", true, today.addDays(-3), 2, {1, 2, 3, 4, 5, 6, 7});
  CHECK(s.name() == "CDN" && s.isPremium() && s.preferred() == 2);
  CHECK(s.lastDownloads().size() == 5 && s.lastSeen() == today.addDays(-3));
  s.setPremium(false);
  s.setPreferred(4);
  CHECK(!s.isPremium() && s.preferred() == 4);
  s.updateLastSeen();
  CHECK(s.lastSeen() == today);

  // the average ignores zero speeds
  ServerInfo a("A", false, today, 0, {100, 0, 300});
  CHECK(a.averageSpeed() == 200);
  CHECK(ServerInfo("Z", false, today, 0, {0, 0}).averageSpeed() == 0);

  // a new speed goes at the end; at five, the oldest goes
  ServerInfo b("B", false, today, 0, {});
  b.addDownload(10);
  b.addDownload(20);
  CHECK(b.lastDownloads() == ServerInfo::SpeedList({10, 20}));
  b.addDownload(0);   // refused
  b.addDownload(-5);  // refused
  CHECK(b.lastDownloads().size() == 2);
  b.addDownload(30);
  b.addDownload(40);
  b.addDownload(50);
  b.addDownload(60);
  CHECK(b.lastDownloads() == ServerInfo::SpeedList({20, 30, 40, 50, 60}));
  CHECK(b.averageSpeed() == 40);

  // the list is kept sorted by preference
  ServerList list;
  CHECK(list.empty() && list.size() == 0 && list.begin() == list.end());
  list.add(ServerInfo("c", false, today, 3, {}));
  list.add(ServerInfo("a", false, today, 0, {}));
  list.add(ServerInfo("b", false, today, 1, {}));
  list.add(ServerInfo("old", false, today.addDays(-31), 0, {}));
  list.add(ServerInfo("oldpreferred", false, today.addDays(-90), 2, {}));
  CHECK(list.size() == 5 && !list.empty());
  CHECK(list.begin()->preferred() == 0);
  const ServerList& constList = list;
  CHECK(constList.begin()->preferred() == 0 && constList.end() - constList.begin() == 5);
  for (auto it = list.begin(); it != list.end(); ++it) {
    it->setPremium(true);
  }
  CHECK(list.begin()->isPremium());

  // the preferred ones are those with a number above zero
  const auto preferred = list.getPreferred();
  CHECK(preferred.size() == 3);
  for (const auto& p : preferred) {
    CHECK(p.preferred() > 0);
  }

  // servers unseen for over a month go, unless the user put them in the preferred list
  list.cleanup();
  CHECK(list.size() == 4);
  bool old = false, keptOld = false;
  for (const auto& p : list) {
    old     = old || p.name() == "old";
    keptOld = keptOld || p.name() == "oldpreferred";
  }
  CHECK(!old && keptOld);
}
void testLineBreaks()
{
  using B = CSVBuilder;
  const std::pair<B::ELineBreak, QByteArray> breaks[] = {
      {B::BREAK_CR, "a\rb\r"}, {B::BREAK_LF, "a\nb\n"}, {B::BREAK_CRLF, "a\r\nb\r\n"},
      {static_cast<B::ELineBreak>(9), "a\nb\n"}};  // anything else is LF
  for (const auto& [lineBreak, expected] : breaks) {
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    B b(&buffer);
    b.setLineBreak(lineBreak);
    b.setFields({{"x", B::TYPE_STRING}});
    b.setRowField("x", "a");
    b.writeRow();
    b.setRowField("x", "b");
    b.writeRow();
    CHECK(buffer.data() == expected);
  }
}

}  // namespace

int main()
{
  testCsv();
  testServers();
  testLineBreaks();
  std::printf("csv_server_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
