// MO2 Revamped: stand-ins for the core, the profile, the message toast and the by-priority
// proxy that modlistsortproxy.cpp uses (not shipped). coverage.ps1 force-includes this into
// every translation unit of modlistproxies_test (moc runs on it: the source model has the
// signals the sort proxy listens to), and the include guards below keep the real headers out.
#pragma once

#define ORGANIZERCORE_H
#define PROFILE_H
#define MESSAGEDIALOG_H
#define MODLISBYPRIORITYPROXY_H  // (the header spells it so)

#include <moddatacontent.h>

#include <QIdentityProxyModel>
#include <QMimeData>
#include <QObject>
#include <QStandardItemModel>
#include <QString>
#include <QStringList>

#include <set>
#include <vector>

class QWidget;

// the mod list the proxies are put on: a tree of items a test fills in, with the two
// signals ModList sends around an edit
class FakeModList : public QStandardItemModel
{
  Q_OBJECT

public:
  using QStandardItemModel::QStandardItemModel;

  QStringList drops;
  bool dropResult = true;

  bool canDropMimeData(const QMimeData*, Qt::DropAction action, int row, int,
                       const QModelIndex& parent) const override
  {
    m_lastCanDrop = QString("%1 %2 %3")
                        .arg(static_cast<int>(action))
                        .arg(row)
                        .arg(parent.isValid() ? parent.data().toString() : "-");
    return true;
  }

  bool dropMimeData(const QMimeData*, Qt::DropAction action, int row, int column,
                    const QModelIndex& parent) override
  {
    drops << QString("%1 %2 %3 %4")
                 .arg(static_cast<int>(action))
                 .arg(row)
                 .arg(column)
                 .arg(parent.isValid() ? parent.data().toString() : "-");
    return dropResult;
  }

  mutable QString m_lastCanDrop;

signals:
  void aboutToChangeData();
  void postDataChanged();
};

class ModListByPriorityProxy : public QIdentityProxyModel
{
public:
  using QIdentityProxyModel::QIdentityProxyModel;
};

class Profile
{
public:
  std::vector<bool> enabled;

  size_t numMods() const { return enabled.size(); }
  bool modEnabled(unsigned int index) const { return enabled.at(index); }
};

// the contents the game knows: those with an id below 10
class FakeContents
{
public:
  template <class Fn>
  void forEachContentIn(const std::set<int>& ids, const Fn& fn) const
  {
    for (int id : ids) {
      if (id < 10) {
        fn(MOBase::ModDataContent::Content(id, QString::number(id), {}));
      }
    }
  }
};

class OrganizerCore : public QObject
{
public:
  FakeContents contents;
  FakeModList* list = nullptr;
  // what ModListDropInfo asks of it
  QString modsPath, overwritePath;

  const FakeContents& modDataContents() const { return contents; }
  FakeModList* modList() const { return list; }
};

namespace proxy_fakes
{
inline QStringList messages;
}

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget* widget)
  {
    proxy_fakes::messages << text + (widget != nullptr ? " [widget]" : "");
  }
};
