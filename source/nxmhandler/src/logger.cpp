
#include "logger.h"
#include "../../revamped/safeinput.h"

#include <QDateTime>
#include <QFile>

namespace NxmHandler {

static QFile g_File;

static void logHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
  if (!g_File.isOpen())
    return;

  // The protocol entry point logs only a fixed label. Keep incidental Qt
  // messages on one line and apply the same URL redaction as the main app.
  static const QRegularExpression controls(QStringLiteral(R"([\p{Cc}\p{Zl}\p{Zp}])"));
  const auto text = Revamped::safeLog(message).replace(controls, QStringLiteral(" "));
  g_File.write(QStringLiteral("[%1] %2\r\n").arg(QDateTime::currentDateTime().toString(),
                                                text).toUtf8());
}

void LoggerInit(const QString &fileName)
{
  if (g_File.isOpen())
    g_File.close();

  g_File.setFileName(fileName);

  // Prevent the log from growing infinitely
  if (g_File.size() > 10 * 1024 * 1024) {
    if (!g_File.open(QIODevice::WriteOnly)) {
      return;
    }
  } else if (!g_File.open(QIODevice::Append)) {
    return;
  }

  qInstallMessageHandler(logHandler);
}

void LoggerDeinit()
{
  if (g_File.isOpen())
    g_File.close();

  qInstallMessageHandler(NULL);
}

}; // namespace NxmHandler
