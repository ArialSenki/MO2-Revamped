// MO2 Revamped: stand-ins for the core, the plugin container, the game features and Nexus that the
// ModInfo classes use (not shipped). coverage.ps1 force-includes this into every translation unit of
// modinfo_test (moc runs on it: NexusBridge has the signals ModInfoRegular listens to), and the
// include guards below keep the real headers out. Everything Nexus is asked is written to
// mi_fakes::calls; the test sets the game, the features and the directory structure.
#pragma once

#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define NEXUSINTERFACE_H
#define MESSAGEDIALOG_H
#define MODINFODIALOG_H
#define OVERWRITEINFODIALOG_H
#define MODLIST_H
#define MO2_GAME_FEATURES_H

#include "modinfo.h"
#include "shared/directoryentry.h"

#include <game_feature.h>
#include <gameplugins.h>
#include <iplugingame.h>
#include <memoizedlock.h>
#include <moddatachecker.h>
#include <moddatacontent.h>
#include <unmanagedmods.h>
#include <utility.h>

#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>
#include <vector>

class QWidget;

namespace mi_fakes
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
}  // namespace mi_fakes

// ---- the game's features

class GameFeatures
{
public:
  std::vector<std::shared_ptr<MOBase::GameFeature>> features;

  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    for (const auto& feature : features) {
      if (auto found = std::dynamic_pointer_cast<T>(feature)) {
        return found;
      }
    }
    return nullptr;
  }
};

// ---- the plugins

class PluginContainer
{
public:
  std::vector<MOBase::IPluginGame*> games;
  GameFeatures m_features;

  GameFeatures& gameFeatures() { return m_features; }

  template <class T>
  std::vector<T*> plugins() const
  {
    return std::vector<T*>(games.begin(), games.end());
  }
};

// ---- the core: ModInfo declares it a friend, so it makes the mods the way the program does

class OrganizerCore
{
public:
  MOBase::IPluginGame* game                = nullptr;
  MOShared::DirectoryEntry* directory      = nullptr;
  PluginContainer container;

  MOBase::IPluginGame* managedGame() const { return game; }
  PluginContainer& pluginContainer() { return container; }
  GameFeatures& gameFeatures() { return container.gameFeatures(); }
  MOShared::DirectoryEntry* directoryStructure() const { return directory; }

  ModInfo::Ptr makeMod(const QString& path)
  {
    return ModInfo::createFrom(QDir(path), *this);
  }
  ModInfo::Ptr makeForeign(const QString& name, const QString& referenceFile,
                           const QStringList& archives, ModInfo::EModType type)
  {
    return ModInfo::createFromPlugin(name, referenceFile, archives, type, *this);
  }
  ModInfo::Ptr makeOverwrite() { return ModInfo::createFromOverwrite(*this); }
  static void reindex() { ModInfo::updateIndices(); }
  // what ModInfo keeps for a mod whose plugin is selected
  static void markPluginSelected(ModInfo* mod) { mod->m_PluginSelected = true; }
};

// ---- Nexus

class NexusBridge;

namespace mi_fakes
{
// every bridge made, in order: one per regular mod
inline std::vector<NexusBridge*> bridges;
}  // namespace mi_fakes

class NexusBridge : public QObject
{
  Q_OBJECT

public:
  explicit NexusBridge(PluginContainer*) { mi_fakes::bridges.push_back(this); }
  ~NexusBridge() { std::erase(mi_fakes::bridges, this); }

  void requestDescription(const QString& game, int modID, const QVariant& userData)
  {
    mi_fakes::note(
        QString("description %1 %2 %3").arg(game).arg(modID).arg(userData.toString()));
  }
  void requestToggleEndorsement(const QString& game, int modID, const QString& version,
                                bool endorse, const QVariant& userData)
  {
    mi_fakes::note(QString("endorse %1 %2 %3 %4 %5")
                       .arg(game)
                       .arg(modID)
                       .arg(version)
                       .arg(endorse)
                       .arg(userData.toInt()));
  }
  void requestToggleTracking(const QString& game, int modID, bool track,
                             const QVariant& userData)
  {
    mi_fakes::note(
        QString("track %1 %2 %3 %4").arg(game).arg(modID).arg(track).arg(userData.toInt()));
  }

signals:
  void descriptionAvailable(QString gameName, int modID, QVariant userData,
                            QVariant resultData);
  void endorsementToggled(QString gameName, int modID, QVariant userData,
                          QVariant resultData);
  void trackingToggled(QString gameName, int modID, QVariant userData, bool tracked);
  void requestFailed(QString gameName, int modID, int fileID, QVariant userData,
                     int errorCode, const QString& errorMessage);
};

class NexusInterface
{
public:
  enum UpdatePeriod
  {
    NONE,
    DAY,
    WEEK,
    MONTH
  };

  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }

  int requestUpdates(int modID, QObject*, const QVariant&, const QString& game,
                     const QString&)
  {
    mi_fakes::note(QString("updates %1 %2").arg(game).arg(modID));
    return 0;
  }

  int requestUpdateInfo(const QString& game, UpdatePeriod period, QObject*,
                        const QVariant& userData, const QString&)
  {
    mi_fakes::note(QString("updateInfo %1 %2 %3")
                       .arg(game)
                       .arg(static_cast<int>(period))
                       .arg(userData.toBool()));
    return 0;
  }

  // the pattern of Nexus's current file names, as NexusInterface reads it
  static bool parseCurrentNexusFileName(const QString& fileName, QString& modName,
                                        int& modID, QString& version, int* month = nullptr)
  {
    static const QRegularExpression current(
        R"(^(.+?) ([1-9][0-9]*) (\S+) \d{4}-(\d{2})-\d{2}T\d{2}-\d{2}Z \S+\.(?:zip|rar|7z)$)",
        QRegularExpression::CaseInsensitiveOption);
    const auto match = current.match(fileName);
    if (!match.hasMatch()) {
      return false;
    }
    modName = match.captured(1);
    modID   = match.captured(2).toInt();
    version = match.captured(3);
    if (month != nullptr) {
      *month = match.captured(4).toInt();
    }
    return true;
  }
};

// ---- the toast of a failed Nexus request

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget*)
  {
    mi_fakes::note("message " + text);
  }
};
