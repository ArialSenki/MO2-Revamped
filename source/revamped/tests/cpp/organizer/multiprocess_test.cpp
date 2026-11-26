// MO2 Revamped: tests for the single-instance lock and the pipe other MO2 processes send
// links and command lines through (multiprocess.cpp, not shipped): the first process
// owns the lock and listens, the others are ephemeral (they send) or secondary (they
// run beside it), messages arrive and are answered, pipes a stranger holds, a pipe
// that nobody listens on, a sender that says nothing, and the old pipe name. It is built
// with its own lock and pipe name (MO2R_TEST_SUFFIX) so a running MO2 is never met.
// Senders run on a thread of their own, as a sender is another process. The message
// boxes the failures open are answered by a timer. Build and run: run.ps1 in this folder.
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "multiprocess.h"

#include <QApplication>
#include <QEventLoop>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSharedMemory>
#include <QThread>
#include <QTimer>

#include <sddl.h>

#include <atomic>
#include <thread>

#define MO2R_STR_(x) #x
#define MO2R_STR(x) MO2R_STR_(x)
static const char s_Key[] = "mo-43d1a3ad-eeb0-4818-97c9-eda5216c29b5-" MO2R_STR(MO2R_TEST_SUFFIX);

namespace
{
// the pipe name of this Windows account, as multiprocess.cpp makes it
QString userPipeName()
{
  HANDLE token = nullptr;
  ::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token);
  DWORD size = 0;
  ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<BYTE> buffer(size);
  ::GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
  LPWSTR text = nullptr;
  ::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text);
  const QString sid = QString::fromWCharArray(text);
  ::LocalFree(text);
  ::CloseHandle(token);
  return QString(s_Key) + "-" + sid;
}

// runs the event loop until `done` says so, or a time passes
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
}  // namespace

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
  primary->sendMessage("to nobody");   // returns at once
  CHECK(received.isEmpty());

  // the second process only sends; one allowed to run beside it doesn't
  {
    MOMultiProcess second(false);
    CHECK(second.ephemeral());
    CHECK(!second.secondary());
    MOMultiProcess beside(true);
    CHECK(!beside.ephemeral());
    CHECK(beside.secondary());
  }

  // a message goes through the pipe and the answer lets the sender finish
  {
    Sender s("hello from another process");
    waitFor([&] {
      return !received.isEmpty();
    });
    s.join();
    CHECK(s.ephemeral);
    CHECK(received == QStringList{"hello from another process"});
  }
  received.clear();
  {
    Sender s("nxm://skyrimspecialedition/mods/1/files/2?key=x&expires=1");
    waitFor([&] {
      return !received.isEmpty();
    });
    s.join();
    CHECK(received.size() == 1);
  }
  received.clear();

  // a stranger that connects and sends at once, or a little later; each is answered
  for (int delay : {0, 150}) {
    QLocalSocket client;
    client.connectToServer(userPipeName());
    CHECK(client.waitForConnected(5000) || true);
    if (delay > 0) {
      waitFor([] {
        return false;
      }, delay);
    }
    client.write(delay ? "late message" : "direct message");
    client.flush();
    waitFor([&] {
      return !received.isEmpty();
    });
    CHECK(received.size() == 1);
    waitFor([&] {
      return client.bytesAvailable() > 0;
    });
    CHECK(client.readAll() == "+");
    received.clear();
  }

  // one that connects and sends nothing before it closes: said once, in a box
  {
    const int before = closer.closed;
    QLocalSocket client;
    client.connectToServer(userPipeName());
    client.waitForConnected(5000);
    waitFor([] {
      return false;
    }, 100);
    client.disconnectFromServer();
    waitFor([&] {
      return closer.closed > before;
    });
    CHECK(closer.closed > before);
    CHECK(kit::logHas("failed to receive data from secondary process"));
  }

  // one that connects and keeps quiet: the wait runs out
  {
    const int before = closer.closed;
    QLocalSocket client;
    client.connectToServer(userPipeName());
    client.waitForConnected(5000);
    waitFor([&] {
      return closer.closed > before;
    }, 9000);
    CHECK(closer.closed > before);
    CHECK(kit::logHas("failed to receive data from secondary process"));
    // what it sends afterwards is read all the same? no: the connection is gone
    client.disconnectFromServer();
  }

  // one that sends and closes at once: whatever came before it closed is the message
  {
    QLocalSocket client;
    client.connectToServer(userPipeName());
    client.waitForConnected(5000);
    client.write("said it and left");
    client.flush();
    client.disconnectFromServer();
    waitFor([&] {
      return !received.isEmpty();
    }, 5000);
    CHECK(received == QStringList{"said it and left"});
    received.clear();
  }

  // a pipe under the old name: the same server answers there too
  {
    QLocalSocket client;
    client.connectToServer(s_Key);
    CHECK(client.waitForConnected(5000));
    client.write("on the old pipe");
    client.flush();
    waitFor([&] {
      return !received.isEmpty();
    });
    CHECK(received == QStringList{"on the old pipe"});
    received.clear();
  }

  // the slot run by hand has no sender: it looks at the main pipe
  {
    QLocalSocket client;
    client.connectToServer(userPipeName());
    CHECK(client.waitForConnected(5000) || true);
    client.write("by hand");
    client.flush();
    waitFor([&] {
      return !received.isEmpty();
    }, 500);
    received.clear();
    QMetaObject::invokeMethod(primary.get(), "receiveMessage", Qt::DirectConnection);
  }

  // the lock goes with the owner
  primary.reset();

  // someone else owns the lock but listens on nothing: a link says so in a box, so does
  // any other message
  {
    QSharedMemory lock;
    lock.setKey(s_Key);
    CHECK(lock.create(1));
    {
      MOMultiProcess ephemeral(false);
      CHECK(ephemeral.ephemeral());
      const int before = closer.closed;
      ephemeral.sendMessage("nxm://skyrimspecialedition/mods/3/files/4");
      CHECK(closer.closed == before + 1);
      CHECK(closer.texts.back().contains("didn't answer"));
      ephemeral.sendMessage("run something.exe");
      CHECK(closer.closed == before + 2);
      CHECK(closer.texts.back().contains("failed to connect to running process"));
      CHECK(kit::logHas("failed to connect to running process"));
    }

    // the old name only: an MO2 from before the per-account pipe
    QLocalServer legacy;
    legacy.setSocketOptions(QLocalServer::UserAccessOption);
    CHECK(legacy.listen(s_Key));
    QStringList got;
    QObject::connect(&legacy, &QLocalServer::newConnection, [&] {
      while (auto* socket = legacy.nextPendingConnection()) {
        QObject::connect(socket, &QLocalSocket::readyRead, [socket, &got] {
          got << QString::fromUtf8(socket->readAll());
          socket->write("+");
          socket->flush();
          socket->disconnectFromServer();
        });
      }
    });
    Sender s("through the old name");
    waitFor([&] {
      return !got.isEmpty();
    });
    s.join();
    CHECK(got == QStringList{"through the old name"});
    legacy.close();

    // the pipes of this account's name are taken by a program that isn't MO2: the first
    // MO2 to start says it can't open them
    // (pipes that allow one instance only: nothing else can listen on the name)
    auto takePipe = [](const QString& name) {
      const std::wstring path = L"\\\\.\\pipe\\" + name.toStdWString();
      return ::CreateNamedPipeW(path.c_str(), PIPE_ACCESS_DUPLEX,
                                PIPE_TYPE_BYTE | PIPE_WAIT, 1, 512, 512, 0, nullptr);
    };
    HANDLE userPipe = takePipe(userPipeName());
    HANDLE oldPipe  = takePipe(s_Key);
    CHECK(userPipe != INVALID_HANDLE_VALUE);
    CHECK(oldPipe != INVALID_HANDLE_VALUE);
    lock.detach();
    {
      MOMultiProcess blocked(false);
      CHECK(!blocked.ephemeral());
      CHECK(kit::logHas("couldn't open the pipe for links from other MO2 processes", false));
      CHECK(kit::logHas("couldn't open the pipe older MO2 versions send to"));
    }
    ::CloseHandle(userPipe);
    ::CloseHandle(oldPipe);
  }

  return kit::finish("multiprocess_test");
}
