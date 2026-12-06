#include "gamearchives.h"

#include <QMetaMethod>
#include <QMetaObject>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

// MO2 Revamped: see gamearchives.h
namespace GameArchives
{

namespace
{

// a path inside the data folder: relative, no "..", no drive
QString cleanInside(QString path)
{
  path.replace('\\', '/');
  while (path.startsWith('/')) {
    path.remove(0, 1);
  }
  if (path.isEmpty() || path.contains(':') || path.endsWith('/')) {
    return {};
  }
  for (const QString& part : path.split('/')) {
    if (part.isEmpty() || part == QStringLiteral("..") || part == QStringLiteral(".")) {
      return {};
    }
  }
  return path;
}

}  // namespace

std::vector<Archive> parse(const QVariant& answer)
{
  std::vector<Archive> out;
  if (!answer.isValid() || answer.isNull()) {
    return out;
  }
  for (const QVariant& v : answer.toList()) {
    const QVariantMap m = v.toMap();
    Archive a;
    a.mod  = m.value(QStringLiteral("mod")).toString();
    a.name = m.value(QStringLiteral("archive")).toString();
    bool ok  = false;
    a.order  = m.value(QStringLiteral("order")).toInt(&ok);
    if (!ok) {
      a.order = -1;
    }
    for (const QVariant& f : m.value(QStringLiteral("files")).toList()) {
      const QString path = cleanInside(f.toString());
      if (!path.isEmpty()) {
        a.files.append(path);
      }
    }
    a.name = cleanInside(a.name);
    if (a.mod.isEmpty() || a.name.isEmpty() || a.files.isEmpty()) {
      continue;
    }
    out.push_back(std::move(a));
  }
  return out;
}

std::vector<Move> parseMoves(const QVariant& answer)
{
  std::vector<Move> out;
  if (!answer.isValid() || answer.isNull()) {
    return out;
  }
  for (const QVariant& v : answer.toList()) {
    const QVariantMap m = v.toMap();
    if (m.contains(QStringLiteral("archive"))) {
      continue;
    }
    Move move;
    move.mod    = m.value(QStringLiteral("mod")).toString();
    move.folder = cleanInside(m.value(QStringLiteral("folder")).toString());
    move.to     = cleanInside(m.value(QStringLiteral("to")).toString());
    if (move.mod.isEmpty() || move.folder.isEmpty() || move.to.isEmpty()) {
      continue;
    }
    const QString lower = move.folder.toLower();
    const QString to    = move.to.toLower();
    if (to == lower || to.startsWith(lower + '/')) {
      continue;
    }
    out.push_back(std::move(move));
  }
  return out;
}

bool declares(const QObject* gamePlugin)
{
  if (gamePlugin == nullptr) {
    return false;
  }
  const QMetaObject* meta = gamePlugin->metaObject();
  for (int i = 0; i < meta->methodCount(); ++i) {
    if (meta->method(i).name() == "archiveContents") {
      return true;
    }
  }
  return false;
}

QVariant query(QObject* gamePlugin, const std::vector<std::pair<QString, QString>>& mods)
{
  // only when the plugin has it: invokeMethod() would log a warning for
  // every game without it
  if (!declares(gamePlugin)) {
    return {};
  }
  QVariantList list;
  for (const auto& [name, path] : mods) {
    list.append(QVariant(QVariantList{name, path}));
  }
  QVariant answer;
  if (!QMetaObject::invokeMethod(gamePlugin, "archiveContents", Qt::DirectConnection,
                                 Q_RETURN_ARG(QVariant, answer),
                                 Q_ARG(QVariant, QVariant(list)))) {
    return {};
  }
  return answer;
}

}  // namespace GameArchives
