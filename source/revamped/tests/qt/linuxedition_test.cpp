// c++ -std=c++20 linuxedition_test.cpp $(pkg-config --cflags --libs Qt6Gui) -o check
#include "../../wine/linuxedition.h"
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) qFatal("Failed: %s", #condition); } while (false)

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  using namespace mo2r::wine;
  QTemporaryDir root;
  CHECK(root.isValid());
  CHECK(readLinuxVersion(true, root.path()).isEmpty());

  QFile marker(root.filePath("linux-version.txt"));
  const auto installed = [&](const QByteArray& contents) {
    CHECK(marker.open(QIODevice::WriteOnly | QIODevice::Truncate));
    CHECK(marker.write(contents) == contents.size());
    marker.close();
    CHECK(readLinuxVersion(false, root.path()).isEmpty());
    return readLinuxVersion(true, root.path());
  };
  CHECK(installed("1.0.0\n") == "1.0.0");
  CHECK(installed("1.2.0-rc.3\r\n") == "1.2.0-rc.3");
  CHECK(installed("v1.0.0").isEmpty());
  CHECK(installed("1.0.0\n2.0.0").isEmpty());
  CHECK(installed("1.0.0" + QByteArray(64, ' ')).isEmpty());
  CHECK(installed("<em>1.0.0</em>").isEmpty());

  CHECK(comparableTag("linux-v1.2.3", true) == "1.2.3");
  CHECK(comparableTag("linux-v1.2.3-dev.8", true) == "1.2.3-dev.8");
  CHECK(comparableTag("linux-v1.2.3-beta.1", true) == "1.2.3-beta.1");
  CHECK(comparableTag("linux-v1.2.3", false).isEmpty());
  CHECK(comparableTag("v2.0.0", false) == "v2.0.0");
  CHECK(comparableTag("v2.0.0", true).isEmpty());
  CHECK(comparableTag("v2.0.0-rc.6", true).isEmpty());
  CHECK(comparableTag("linux-v", true).isEmpty());
  CHECK(comparableTag("linux-v2.0.0-windows", true).isEmpty());
  CHECK(shownRelease("linux-v1.0.1") == "Linux 1.0.1");
  CHECK(shownRelease("v2.0.1") == "2.0.1");
  CHECK(shownRelease("1.0.1") == "1.0.1");

  CHECK(packageVersion("2.0.0") == "2.0.0");
  CHECK(reportVersion("2.0.0") == "2.0.0");
  std::puts("Linux edition and platform-specific update checks passed");
}
