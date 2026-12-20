// Test the private Windows channel under its own name. An older client
// can hold the legacy lock but never receives a forwarded request.
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "multiprocess.h"

#include <QApplication>
#include <QEventLoop>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QSharedMemory>
#include <QThread>
#include <QTimer>

#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <cstring>
#include <thread>

#define MO2R_STR_(x) #x
#define MO2R_STR(x) MO2R_STR_(x)
static const char s_Key[] = "mo-43d1a3ad-eeb0-4818-97c9-eda5216c29b5-" MO2R_STR(MO2R_TEST_SUFFIX);

namespace
{
void waitFor(const std::function<bool()>& done, int ms = 20000)
{
  QEventLoop loop;
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, [&] {
    if (done()) {
      loop.quit();
    }
  });
  poll.start(10);
  QTimer::singleShot(ms, &loop, &QEventLoop::quit);
  loop.exec();
}

// a sender: another MOMultiProcess on a thread of its own, sending one message
struct Sender
{
  std::thread thread;
  std::atomic<bool> finished{false};
  std::atomic<bool> ephemeral{false};

  explicit Sender(const QString& message)
  {
    thread = std::thread([this, message] {
      MOMultiProcess other(false);
      ephemeral = other.ephemeral();
      other.sendMessage(message);
      finished = true;
    });
  }

  void join()
  {
    waitFor([&] {
      return finished.load();
    });
    thread.join();
  }
};

}

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("multiprocess_test");
  kit::DialogCloser closer;

  // nobody holds the lock: this one owns it, listens, and has nobody to send to
  auto primary = std::make_unique<MOMultiProcess>(false);
  CHECK(!primary->ephemeral());
  CHECK(!primary->secondary());
  QStringList received;
  QObject::connect(primary.get(), &MOMultiProcess::messageSent, [&](const QString& m) {
    received << m;
  });
  primary->sendMessage("refresh");
  CHECK(received.isEmpty());
  {
    MOMultiProcess additional(true);
    CHECK(additional.secondary());
    CHECK(!additional.ephemeral());
  }
  for (const QString& msg : QStringList{"refresh", "nxm://skyrimspecialedition/mods/1/files/2"}) {
    Sender sender(msg);
    sender.join();
    CHECK(sender.ephemeral.load());
    CHECK(!received.isEmpty() && received.last() == msg);
  }
  CHECK(received.size() == 2);
  for (const QString& msg : QStringList{"", "unsupported", "nxm://game/mods/0/files/1",
                                       QString(9000, 'a')}) {
    Sender sender(msg);
    sender.join();
    CHECK(sender.ephemeral.load());
    CHECK(received.size() == 2);
  }
  primary.reset();
  {
    QSharedMemory legacy(s_Key);
    CHECK(legacy.create(1));
    MOMultiProcess additional(true);
    CHECK(additional.secondary());
    bool refused = false;
    try { MOMultiProcess incompatible(false); }
    catch (...) { refused = true; }
    CHECK(refused);
  }
  MOMultiProcess next(false);
  CHECK(!next.ephemeral() && !next.secondary());
  return kit::finish("multiprocess_test");
}
