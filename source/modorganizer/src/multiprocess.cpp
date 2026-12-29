#include "multiprocess.h"
#include "utility.h"
#include "../../revamped/safeinput.h"
#include <QLocalSocket>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QThread>
#include <Windows.h>
#include <cstring>
#include <log.h>
#include <report.h>

namespace {
constexpr int Timeout = 5000;
constexpr int NonceSize = 32;
constexpr int FrameLimit = NonceSize + 4 * 8192 + 1;

// Pin the channel to one Windows sign-in, user and elevation level. A user
// name (or a PID supplied by a message) is not proof of the caller's identity.
QByteArray identity(HANDLE process)
{
  HANDLE token = nullptr;
  if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return {};
  TOKEN_STATISTICS stats{};
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
  const bool ok =
      GetTokenInformation(token, TokenStatistics, &stats, sizeof(stats), &size) &&
      GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
      GetTokenInformation(token, TokenUser, user, sizeof(user), &size);
  CloseHandle(token);
  if (!ok) return {};
  PSID sid = reinterpret_cast<TOKEN_USER*>(user)->User.Sid;
  if (!IsValidSid(sid)) return {};
  return QByteArray(reinterpret_cast<const char*>(sid), GetLengthSid(sid)).toHex()
         + "-" + QByteArray::number(stats.AuthenticationId.HighPart) + "-"
         + QByteArray::number(stats.AuthenticationId.LowPart) + "-"
         + QByteArray::number(elevation.TokenIsElevated);
}

bool trustedPeer(QLocalSocket& socket, bool receiving)
{
  ULONG pid = 0;
  HANDLE pipe = reinterpret_cast<HANDLE>(socket.socketDescriptor());
  if (!(receiving ? GetNamedPipeClientProcessId(pipe, &pid)
                  : GetNamedPipeServerProcessId(pipe, &pid)) || !pid)
    return false;
  HANDLE peer = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!peer) return false;
  const auto remote = identity(peer);
  CloseHandle(peer);
  return !remote.isEmpty() && remote == identity(GetCurrentProcess());
}
}

MOMultiProcess::MOMultiProcess(bool allowMultiple, QObject* parent)
    : QObject(parent), m_Ephemeral(false), m_OwnsSM(false)
{
  const auto id = identity(GetCurrentProcess());
  if (id.isEmpty()) throw MOBase::MyException(tr("Cannot verify this Windows session."));
#ifdef MO2R_TEST_SUFFIX
#define MO2R_STR_IMPL(x) #x
#define MO2R_STR(x) MO2R_STR_IMPL(x)
  const QString key = QStringLiteral("mo2-v2-") + QString::fromLatin1(id) +
                      QStringLiteral("-" MO2R_STR(MO2R_TEST_SUFFIX));
#else
  const QString key = QStringLiteral("mo2-v2-") + QString::fromLatin1(id);
#endif
  m_SharedMem.setKey(key);
  if (m_SharedMem.create(NonceSize)) {
    // Retain upstream's single-instance lock, without listening on or
    // forwarding to its unauthenticated pipe.
    auto* legacy = new QSharedMemory(
        #ifdef MO2R_TEST_SUFFIX
        QStringLiteral("mo-43d1a3ad-eeb0-4818-97c9-eda5216c29b5-" MO2R_STR(MO2R_TEST_SUFFIX)), this);
#else
        QStringLiteral("mo-43d1a3ad-eeb0-4818-97c9-eda5216c29b5"), this);
#endif
    if (!legacy->create(1)) {
      if (allowMultiple && legacy->error() == QSharedMemory::AlreadyExists) {
        m_SharedMem.detach();
        return;
      }
      throw MOBase::MyException(tr("Close the other version of Mod Organizer first."));
    }
    m_OwnsSM = true;
    quint32 words[NonceSize / sizeof(quint32)];
    QRandomGenerator::system()->fillRange(words);
    m_Nonce = QByteArray(reinterpret_cast<const char*>(words), NonceSize);
    m_Server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_Server, &QLocalServer::newConnection, this,
            &MOMultiProcess::receiveMessage, Qt::QueuedConnection);
    if (!m_Server.listen(key + "-" + QString::fromLatin1(m_Nonce.toHex())))
      throw MOBase::MyException(tr("Cannot listen on the private MO2 channel."));
    if (!m_SharedMem.lock()) throw MOBase::MyException(tr("Cannot publish MO2 channel."));
    std::memcpy(m_SharedMem.data(), m_Nonce.constData(), NonceSize);
    m_SharedMem.unlock();
  } else {
    if (m_SharedMem.error() != QSharedMemory::AlreadyExists)
      throw MOBase::MyException(tr("SHM error: %1").arg(m_SharedMem.errorString()));
    if (allowMultiple) return;
    if (!m_SharedMem.attach(QSharedMemory::ReadOnly) || m_SharedMem.size() < NonceSize)
      throw MOBase::MyException(tr("Cannot access the private MO2 channel."));
    m_Ephemeral = true;
  }
}

void MOMultiProcess::sendMessage(const QString& message)
{
  if (!m_Ephemeral || !Revamped::allowedMessage(message)) return;
  QElapsedTimer timer;
  timer.start();
  do {
    if (!m_SharedMem.lock()) return;
    m_Nonce = QByteArray(static_cast<const char*>(m_SharedMem.constData()), NonceSize);
    m_SharedMem.unlock();
    if (m_Nonce != QByteArray(NonceSize, '\0')) break;
    QThread::msleep(25);
  } while (timer.elapsed() < Timeout);
  QLocalSocket socket;
  socket.connectToServer(m_SharedMem.key() + "-" + QString::fromLatin1(m_Nonce.toHex()));
  if (!socket.waitForConnected(Timeout) || !trustedPeer(socket, false)) {
    MOBase::reportError(tr("Could not verify the primary MO2 process."));
    return;
  }
  const QByteArray frame = m_Nonce + message.toUtf8() + '\n';
  if (socket.write(frame) != frame.size() ||
      (socket.bytesToWrite() && !socket.waitForBytesWritten(Timeout)) ||
      (!socket.bytesAvailable() && !socket.waitForReadyRead(Timeout)) ||
      socket.read(1) != "1")
    MOBase::reportError(tr("The running instance did not accept the request."));
}

void MOMultiProcess::receiveMessage()
{
  while (auto* socket = m_Server.nextPendingConnection()) {
    socket->deleteLater();
    if (!trustedPeer(*socket, true)) continue;
    socket->setReadBufferSize(FrameLimit + 1);
    QElapsedTimer timer;
    timer.start();
    QByteArray frame;
    while (frame.size() <= FrameLimit && (frame.size() <= NonceSize || !frame.endsWith('\n'))) {
      const int remaining = Timeout - int(timer.elapsed());
      if (remaining <= 0 ||
          (!socket->bytesAvailable() && !socket->waitForReadyRead(remaining))) break;
      frame += socket->read(FrameLimit + 1 - frame.size());
    }
    if (frame.size() <= NonceSize || frame.size() > FrameLimit || !frame.startsWith(m_Nonce) ||
        !frame.endsWith('\n')) continue;
    const auto bytes = frame.mid(NonceSize, frame.size() - NonceSize - 1);
    const auto message = QString::fromUtf8(bytes);
    if (message.toUtf8() != bytes || !Revamped::allowedMessage(message)) continue;
    emit messageSent(message);
    socket->write("1", 1);
    socket->flush();
    socket->disconnectFromServer();
  }
}
