// MO2 Revamped: Nexus' answers and a collection's archive, for the tests of the collections'
// windows (not shipped), and the small helpers they share.
#pragma once

#include "installtest_kit.h"
#include "testkit.h"

#include <QAbstractButton>
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QThread>
#include <QTimer>
#include <QVariant>

#include <deque>
#include <functional>

namespace colui
{
inline void pump(int ms = 60)
{
  QElapsedTimer timer;
  timer.start();
  do {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QThread::msleep(2);
  } while (timer.elapsed() < ms);
}

inline bool until(const std::function<bool()>& done, int ms = 5000)
{
  QElapsedTimer timer;
  timer.start();
  while (!done()) {
    if (timer.elapsed() > ms) {
      return false;
    }
    pump(10);
  }
  return true;
}

// a text some visible label of the window has
inline bool shows(const QWidget* window, const QString& text)
{
  for (const QLabel* l : window->findChildren<QLabel*>()) {
    if (l->isVisibleTo(window) && l->text().contains(text)) {
      return true;
    }
  }
  return false;
}

// presses the entry of the open menu that is next in `choose` (none: closes it), and keeps
// what the last menu had
class MenuPicker : public QObject
{
public:
  std::deque<QString> choose;
  QStringList entries;
  int menus = 0;

  MenuPicker()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu) {
        return;
      }
      ++menus;
      entries.clear();
      const QString wanted = choose.empty() ? QString() : choose.front();
      if (!choose.empty()) {
        choose.pop_front();
      }
      QAction* target = nullptr;
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        entries << a->text();
        if (a->text() == wanted) {
          target = a;
        }
      }
      menu->close();
      if (target) {
        target->trigger();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

inline QVariantMap nexusFile(int fileId, int modId, const QString& modName,
                             bool optional = false, qint64 size = 0)
{
  QVariantMap mod;
  mod["name"]   = modName;
  mod["status"] = "published";
  QVariantMap file;
  file["modId"]       = modId;
  file["name"]        = modName + " file";
  file["version"]     = "1.0";
  file["sizeInBytes"] = QString::number(size);
  file["category"]    = "MAIN";
  file["mod"]         = mod;
  QVariantMap mf;
  mf["optional"] = optional;
  mf["fileId"]   = fileId;
  mf["file"]     = file;
  return mf;
}

// the session's own question about the revision; the latest one is two newer
inline QVariantMap revisionAnswer(int revision, const QVariantList& modFiles,
                                  const QString& name   = "My Collection",
                                  const QString& domain = "skyrimspecialedition")
{
  QVariantMap collection;
  collection["name"] = name;
  collection["user"] = QVariantMap{{"name", "Curator"}};
  collection["game"] = QVariantMap{{"domainName", domain}};
  collection["latestPublishedRevision"] =
      QVariantMap{{"revisionNumber", revision + 2}};
  QVariantMap rev;
  rev["revisionNumber"] = revision;
  rev["downloadLink"]   = "https://files.test/c.zip";
  rev["gameVersions"]   = QVariantList();
  rev["collection"]     = collection;
  rev["modFiles"]       = modFiles;
  return QVariantMap{{"data", QVariantMap{{"collectionRevision", rev}}}};
}

inline QJsonObject modJson(const QString& name, const QString& type = "nexus",
                           int modId = 0, int fileId = 0)
{
  QJsonObject source;
  source["type"] = type;
  if (modId) {
    source["modId"] = modId;
  }
  if (fileId) {
    source["fileId"] = fileId;
  }
  QJsonObject m;
  m["name"]    = name;
  m["version"] = "1.0";
  m["source"]  = source;
  return m;
}

// sets a key of the mod's source
inline QJsonObject withSource(QJsonObject m, const QString& key, const QJsonValue& value)
{
  QJsonObject s = m["source"].toObject();
  s[key]        = value;
  m["source"]   = s;
  return m;
}

inline QJsonObject with(QJsonObject m, const QString& key, const QJsonValue& value)
{
  m[key] = value;
  return m;
}

inline QByteArray archiveOf(const QJsonArray& mods, const QJsonObject& info = {})
{
  QJsonObject i = info;
  i["author"]     = "Curator";
  i["name"]       = i.value("name").toString("My Collection");
  i["domainName"] = "skyrimspecialedition";
  const QJsonObject root{{"info", i}, {"mods", mods}};
  return insttest::zipOf(
      {{"collection.json", QJsonDocument(root).toJson(QJsonDocument::Compact)}});
}
}  // namespace colui
