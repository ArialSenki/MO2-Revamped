#include "deploymentapi.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QMap>
#include <QMetaMethod>
#include <QMetaObject>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>

// MO2 Revamped: see deploymentapi.h
namespace DeploymentApi
{

namespace
{

QString clean(const QString& path)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

// a list given as a list, or a single string
QStringList strings(const QVariant& v)
{
  if (!v.isValid() || v.isNull()) {
    return {};
  }
  if (v.typeId() == QMetaType::QString) {
    return {v.toString()};
  }
  QStringList out;
  for (const QVariant& e : v.toList()) {
    out.append(e.toString());
  }
  return out;
}

bool plainName(const QString& id)
{
  static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]+$"));
  return re.match(id).hasMatch();
}

// a folder inside a mod: relative, without ".." or a drive
bool insideRelative(const QString& rel)
{
  const QString c = clean(rel);
  if (c.isEmpty() || c == QStringLiteral(".")) {
    return true;
  }
  return QDir::isRelativePath(c) && !c.contains(':') && c != QStringLiteral("..") &&
         !c.startsWith(QStringLiteral("../")) && !c.startsWith('/');
}

bool matchesAny(const QString& name, const QStringList& patterns)
{
  if (patterns.isEmpty()) {
    return true;
  }
  for (const QString& p : patterns) {
    const QRegularExpression re(
        QRegularExpression::wildcardToRegularExpression(p),
        QRegularExpression::CaseInsensitiveOption);
    if (re.match(name).hasMatch()) {
      return true;
    }
  }
  return false;
}

QString absoluteIn(const QString& path, const QString& base)
{
  const QString c = clean(path);
  return QDir::isAbsolutePath(c) ? c : clean(QDir(base).absoluteFilePath(c));
}

}  // namespace

Declaration parse(const QVariant& answer)
{
  Declaration d;
  if (!answer.isValid() || answer.isNull()) {
    return d;
  }
  const QVariantMap m = answer.toMap();
  if (m.isEmpty()) {
    d.problems.append(QStringLiteral("the answer isn't a map"));
    return d;
  }

  d.executables = strings(m.value(QStringLiteral("executables")));
  d.executables.removeAll(QString());
  if (d.executables.isEmpty()) {
    d.problems.append(QStringLiteral("no executables"));
  }
  d.vfs = strings(m.value(QStringLiteral("vfs")));
  d.vfs.removeAll(QString());

  QSet<QString> ids;
  for (const QVariant& tv : m.value(QStringLiteral("targets")).toList()) {
    const QVariantMap t = tv.toMap();
    TargetDecl decl;
    Deploy::Target& target = decl.target;
    target.id   = t.value(QStringLiteral("id")).toString();
    target.path = clean(t.value(QStringLiteral("path")).toString());
    if (!plainName(target.id) || ids.contains(target.id.toLower())) {
      d.problems.append(QStringLiteral("target id '%1' isn't a plain, unique name").arg(target.id));
      continue;
    }
    ids.insert(target.id.toLower());
    if (target.path.isEmpty() || !QDir::isAbsolutePath(target.path)) {
      d.problems.append(QStringLiteral("target %1: path '%2' isn't absolute")
                            .arg(target.id, target.path));
      continue;
    }

    const QString technique = t.value(QStringLiteral("technique")).toString().toLower();
    if (technique.isEmpty() || technique == QLatin1String("junction")) {
      target.technique = Deploy::Technique::Junction;
    } else if (technique == QLatin1String("link")) {
      target.technique = Deploy::Technique::Link;
    } else if (technique == QLatin1String("copy")) {
      target.technique = Deploy::Technique::Copy;
    } else {
      d.problems.append(QStringLiteral("target %1: unknown technique '%2'")
                            .arg(target.id, technique));
      continue;
    }

    decl.from    = strings(t.value(QStringLiteral("from")));
    decl.include = strings(t.value(QStringLiteral("include")));
    decl.link    = strings(t.value(QStringLiteral("link")));
    bool bad     = false;
    for (QString& f : decl.from) {
      if (!insideRelative(f)) {
        d.problems.append(QStringLiteral("target %1: '%2' isn't a folder inside a mod")
                              .arg(target.id, f));
        bad = true;
      }
      f = clean(f);
      if (f == QStringLiteral(".")) {
        f.clear();
      }
    }

    for (const QVariant& fv : t.value(QStringLiteral("files")).toList()) {
      const QVariantMap f = fv.toMap();
      Deploy::Item item;
      item.relativePath = clean(f.value(QStringLiteral("path")).toString());
      item.source       = clean(f.value(QStringLiteral("source")).toString());
      if (item.relativePath.isEmpty() || !insideRelative(item.relativePath) ||
          item.relativePath == QStringLiteral(".") || !QDir::isAbsolutePath(item.source)) {
        d.problems.append(QStringLiteral("target %1: file '%2' from '%3' isn't valid")
                              .arg(target.id, item.relativePath, item.source));
        bad = true;
        continue;
      }
      target.files.push_back(item);
    }

    for (const QVariant& rv : t.value(QStringLiteral("rules")).toList()) {
      const QVariantMap r = rv.toMap();
      Deploy::Rule rule;
      rule.pattern         = r.value(QStringLiteral("pattern")).toString();
      const QString action = r.value(QStringLiteral("action")).toString().toLower();
      if (action.isEmpty() || action == QLatin1String("capture")) {
        rule.action = Deploy::NewFile::Capture;
      } else if (action == QLatin1String("leave")) {
        rule.action = Deploy::NewFile::Leave;
      } else if (action == QLatin1String("collect")) {
        rule.action = Deploy::NewFile::Collect;
      } else {
        d.problems.append(QStringLiteral("target %1: unknown action '%2'").arg(target.id, action));
        bad = true;
        continue;
      }
      if (rule.pattern.isEmpty()) {
        d.problems.append(QStringLiteral("target %1: a rule without a pattern").arg(target.id));
        bad = true;
        continue;
      }
      target.rules.push_back(rule);
    }

    target.linkTo = clean(t.value(QStringLiteral("to")).toString());
    if (!target.linkTo.isEmpty() &&
        (target.technique != Deploy::Technique::Junction || !QDir::isAbsolutePath(target.linkTo) ||
         !decl.from.isEmpty() || !target.files.empty())) {
      d.problems.append(QStringLiteral("target %1: 'to' needs a junction, a full path and no files")
                            .arg(target.id));
      bad = true;
    }
    decl.capture = t.value(QStringLiteral("capture")).toString();
    if (!decl.capture.isEmpty() && decl.capture != QStringLiteral("-") &&
        !insideRelative(decl.capture)) {
      d.problems.append(QStringLiteral("target %1: capture '%2' isn't a folder inside Overwrite")
                            .arg(target.id, decl.capture));
      bad = true;
    }
    if (!bad) {
      d.targets.push_back(decl);
    }
  }
  if (d.targets.empty() && d.problems.isEmpty()) {
    d.problems.append(QStringLiteral("no targets"));
  }

  d.lockFile = clean(m.value(QStringLiteral("lock")).toString());
  if (d.lockFile.isEmpty() && !d.targets.empty()) {
    d.lockFile = clean(QFileInfo(d.targets.front().target.path).absolutePath() +
                       QStringLiteral("/mo2r-deploy.lock"));
  }
  if (!d.lockFile.isEmpty() && !QDir::isAbsolutePath(d.lockFile)) {
    d.problems.append(QStringLiteral("lock '%1' isn't absolute").arg(d.lockFile));
  }
  return d;
}

QVariant query(QObject* gamePlugin, const QString& profilePath)
{
  if (gamePlugin == nullptr) {
    return {};
  }
  // only when the plugin has it: invokeMethod() would log a warning for
  // every game without it
  const QMetaObject* meta = gamePlugin->metaObject();
  bool found              = false;
  for (int i = 0; i < meta->methodCount(); ++i) {
    if (meta->method(i).name() == "deploymentTargets") {
      found = true;
      break;
    }
  }
  if (!found) {
    return {};
  }
  QVariant answer;
  if (!QMetaObject::invokeMethod(gamePlugin, "deploymentTargets", Qt::DirectConnection,
                                 Q_RETURN_ARG(QVariant, answer),
                                 Q_ARG(QString, profilePath))) {
    return {};
  }
  return answer;
}

bool supported(QObject* gamePlugin)
{
  return !query(gamePlugin, QString())
              .toMap()
              .value(QStringLiteral("executables"))
              .toStringList()
              .isEmpty();
}

bool onByDefault(QObject* gamePlugin)
{
  return query(gamePlugin, QString()).toMap().value(QStringLiteral("default"), true).toBool();
}

QStringList executablePaths(const Declaration& d, const QString& gameDir)
{
  QStringList out;
  for (const QString& e : d.executables) {
    out.append(absoluteIn(e, gameDir).toLower());
  }
  return out;
}

bool marks(const Declaration& d, const QString& binary, const QString& gameDir)
{
  return executablePaths(d, gameDir).contains(clean(binary).toLower());
}

bool keepsVfs(const Declaration& d, const QString& binary, const QString& gameDir)
{
  return std::any_of(d.vfs.begin(), d.vfs.end(), [&](const QString& v) {
    return absoluteIn(v, gameDir).compare(clean(binary), Qt::CaseInsensitive) == 0;
  });
}

Deploy::Plan plan(const Declaration& d, const QStringList& modFolders,
                  const QString& modsDir, const QString& overwriteDir,
                  const QString& profileDir, const QString& owner)
{
  Deploy::Plan p;
  p.owner       = owner;
  p.lockFile    = d.lockFile;
  p.sourceRoots = {clean(modsDir), clean(overwriteDir)};
  if (!profileDir.isEmpty()) {
    p.sourceRoots.append(clean(profileDir));
  }

  for (const TargetDecl& decl : d.targets) {
    Deploy::Target t = decl.target;

    // the mods' files, a later folder's file over an earlier one's (any case);
    // the explicit files over all of them
    QMap<QString, Deploy::Item> chosen;
    for (const QString& folder : modFolders) {
      for (const QString& from : decl.from) {
        const QString base = from.isEmpty() ? clean(folder) : clean(folder + "/" + from);
        if (!QFileInfo(base).isDir()) {
          continue;
        }
        QDirIterator it(base, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
          const QString file = clean(it.next());
          if (!matchesAny(it.fileName(), decl.include) ||
              it.fileName().endsWith(QStringLiteral(".mohidden"), Qt::CaseInsensitive)) {
            continue;
          }
          Deploy::Item item;
          item.relativePath = QDir(base).relativeFilePath(file);
          item.source       = file;
          chosen.insert(item.relativePath.toLower(), item);
        }
      }
    }
    for (const Deploy::Item& item : decl.target.files) {
      chosen.insert(item.relativePath.toLower(), item);
    }
    t.files.clear();
    for (const Deploy::Item& item : chosen) {
      t.files.push_back(item);
      t.files.back().link =
          !decl.link.isEmpty() && matchesAny(QFileInfo(item.relativePath).fileName(), decl.link);
    }

    if (decl.capture == QStringLiteral("-")) {
      t.captureDir.clear();
    } else {
      const QString sub = !decl.capture.isEmpty()          ? decl.capture
                          : !decl.from.isEmpty()           ? decl.from.front()
                                                           : QString();
      t.captureDir = sub.isEmpty() ? clean(overwriteDir) : clean(overwriteDir + "/" + sub);
    }
    p.targets.push_back(t);
  }
  return p;
}

}  // namespace DeploymentApi
