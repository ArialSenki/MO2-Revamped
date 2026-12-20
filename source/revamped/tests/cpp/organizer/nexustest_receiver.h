// MO2 Revamped: the receiver of nexus_test (not shipped): has every slot NexusInterface's
// requests connect to (by the names of its signals) and keeps what each one got.
#pragma once

#include <QObject>
#include <QString>
#include <QVariant>

#include <vector>

struct NexusEvent
{
  QString kind;
  QString game;
  int modID  = 0;
  int fileID = 0;
  QVariant user;
  QVariant result;
  int id        = 0;
  int errorCode = 0;
  QString message;
  bool tracked = false;
};

class NexusReceiver : public QObject
{
  Q_OBJECT

public:
  std::vector<NexusEvent> events;

  int count(const QString& kind) const
  {
    int n = 0;
    for (const auto& e : events) {
      n += e.kind == kind ? 1 : 0;
    }
    return n;
  }

  const NexusEvent* last(const QString& kind) const
  {
    for (auto it = events.rbegin(); it != events.rend(); ++it) {
      if (it->kind == kind) {
        return &*it;
      }
    }
    return nullptr;
  }

  const NexusEvent* forID(int id) const
  {
    for (const auto& e : events) {
      if (e.id == id) {
        return &e;
      }
    }
    return nullptr;
  }

public slots:
  void nxmDescriptionAvailable(QString g, int m, QVariant u, QVariant r, int id)
  {
    events.push_back({"description", g, m, 0, u, r, id});
  }
  void nxmModInfoAvailable(QString g, int m, QVariant u, QVariant r, int id)
  {
    events.push_back({"modinfo", g, m, 0, u, r, id});
  }
  void nxmUpdateInfoAvailable(QString g, QVariant u, QVariant r, int id)
  {
    events.push_back({"updateinfo", g, 0, 0, u, r, id});
  }
  void nxmUpdatesAvailable(QString g, int m, QVariant u, QVariant r, int id)
  {
    events.push_back({"updates", g, m, 0, u, r, id});
  }
  void nxmFilesAvailable(QString g, int m, QVariant u, QVariant r, int id)
  {
    events.push_back({"files", g, m, 0, u, r, id});
  }
  void nxmFileInfoAvailable(QString g, int m, int f, QVariant u, QVariant r, int id)
  {
    events.push_back({"fileinfo", g, m, f, u, r, id});
  }
  void nxmFileInfoFromMd5Available(QString g, QVariant u, QVariant r, int id)
  {
    events.push_back({"md5", g, 0, 0, u, r, id});
  }
  void nxmDownloadURLsAvailable(QString g, int m, int f, QVariant u, QVariant r, int id)
  {
    events.push_back({"downloadurl", g, m, f, u, r, id});
  }
  void nxmEndorsementsAvailable(QVariant u, QVariant r, int id)
  {
    events.push_back({"endorsements", {}, 0, 0, u, r, id});
  }
  void nxmEndorsementToggled(QString g, int m, QVariant u, QVariant r, int id)
  {
    events.push_back({"endorsed", g, m, 0, u, r, id});
  }
  void nxmTrackedModsAvailable(QVariant u, QVariant r, int id)
  {
    events.push_back({"trackedmods", {}, 0, 0, u, r, id});
  }
  void nxmTrackingToggled(QString g, int m, QVariant u, bool tracked, int id)
  {
    NexusEvent e{"tracking", g, m, 0, u, {}, id};
    e.tracked = tracked;
    events.push_back(e);
  }
  void nxmGameInfoAvailable(QString g, QVariant u, QVariant r, int id)
  {
    events.push_back({"gameinfo", g, 0, 0, u, r, id});
  }
  void nxmRequestFailed(QString g, int m, int f, QVariant u, int id, int code, QString msg)
  {
    NexusEvent e{"failed", g, m, f, u, {}, id, code, msg};
    events.push_back(e);
  }
  void nxmApiV2Available(QVariant u, QVariant r, int id)
  {
    events.push_back({"apiv2", {}, 0, 0, u, r, id});
  }
};
