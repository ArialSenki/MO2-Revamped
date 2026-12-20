// MO2 Revamped: choosing and setting up the instance MO2 starts with: the instance manager
// or New instance windows when there is no usable one, and the questions that fill in what an
// instance's ini lacks (its game, its game's edition, the first profile). Moved out of
// instancemanager.cpp, which is then only the instance's data and the manager's paths, so
// that can be tested without the windows.
#include "instancemanager.h"
#include "createinstancedialog.h"
#include "createinstancedialogpages.h"
#include "instancemanagerdialog.h"
#include "nolvus.h"
#include "nexusinterface.h"
#include "plugincontainer.h"
#include "settings.h"
#include <filesystemutilities.h>
#include <iplugingame.h>
#include <log.h>
#include <report.h>
#include <utility.h>

#include <QDir>
#include <QInputDialog>
#include <QMessageBox>
#include <algorithm>

using namespace MOBase;

std::unique_ptr<Instance> selectInstance()
{
  auto& m = InstanceManager::singleton();

  // since there is no instance currently active, load plugins with a null
  // OrganizerCore; see PluginContainer::initPlugin()
  NexusInterface ni(nullptr);
  PluginContainer pc(nullptr);
  pc.loadPlugins();

  if (m.isEldenRingOnlyPortableMode() && m.portableInstanceExists()) {
    return std::make_unique<Instance>(m.portablePath(), true);
  }

  // MO2 Revamped: Nolvus instances are offered in the instance manager, so it
  // opens instead of the New instance wizard when only those exist
  if (m.hasAnyInstances() ||
      (!m.isEldenRingOnlyPortableMode() && !Nolvus::findInstances().empty())) {
    // there is at least one instance available, show the instance manager
    // dialog
    InstanceManagerDialog dlg(pc);

    // the dialog normally restarts MO when an instance is selected, but this
    // is not necessary here since MO hasn't really started yet
    dlg.setRestartOnSelect(false);

    dlg.show();
    dlg.activateWindow();
    dlg.raise();

    if (dlg.exec() != QDialog::Accepted) {
      return {};
    }

  } else {
    // no instances configured, ask the user to create one
    CreateInstanceDialog dlg(pc, nullptr);

    if (dlg.exec() != QDialog::Accepted) {
      return {};
    }
  }

  // return the new instance or the selection
  return m.currentInstance();
}

// shows the game selection page of the create instance dialog so the user can
// pick which game is managed by this instance
//
// this is used below in setupInstance() when the game directory is gone or
// no plugins can recognize it
//
SetupInstanceResults selectGame(Instance& instance, PluginContainer& pc)
{
  CreateInstanceDialog dlg(pc, nullptr);

  // MO2 Revamped: an instance that names its game keeps it: its mods and
  // profiles are for that game. The page says why it opened.
  if (IPluginGame* game = pc.game(instance.gameName())) {
    const QString folder = instance.gameDirectory();
    const QString note =
        folder.isEmpty()
            ? QObject::tr("<h3>Where is %1?</h3>This instance doesn't say where the game "
                          "is. Choose its folder.")
                  .arg(game->displayGameName().toHtmlEscaped())
            : QObject::tr("<h3>Where is %1 now?</h3>Mod Organizer can't find it in %2 "
                          "anymore (moved, uninstalled or changed). Choose the folder where "
                          "it is installed now.")
                  .arg(game->displayGameName().toHtmlEscaped(),
                       QDir::toNativeSeparators(folder).toHtmlEscaped());
    dlg.getPage<cid::GamePage>()->lockToGame(game, note, folder);
  } else if (!instance.gameDirectory().isEmpty()) {
    // no game named, and no plugin knows the folder
    dlg.getPage<cid::GamePage>()->lockToGame(
        nullptr,
        QObject::tr("<h3>Which game is this?</h3>Mod Organizer doesn't recognize a game in "
                    "%1. Choose the game and its folder.")
            .arg(QDir::toNativeSeparators(instance.gameDirectory()).toHtmlEscaped()),
        instance.gameDirectory());
  }

  // only show the game page
  dlg.setSinglePage<cid::GamePage>(instance.displayName());

  dlg.show();
  dlg.activateWindow();
  dlg.raise();

  if (dlg.exec() != QDialog::Accepted) {
    // cancelled
    return SetupInstanceResults::SelectAnother;
  }

  // this info will be used instead of the ini, which should fix this
  // particular problem
  instance.setGame(dlg.creationInfo().game->gameName(),
                   dlg.creationInfo().gameLocation,
                   dlg.creationInfo().game);

  return SetupInstanceResults::TryAgain;
}

// shows the game variant page of the create instance dialog so the user can
// pick which game variant is installed
//
// this is used below in setupInstance() when there is no variant in the ini
// but the game plugin requires one; this can happen when the ini is broken
// or when a new variant has become supported by the plugin for a game the
// user already has an instance for
//
SetupInstanceResults selectVariant(Instance& instance, PluginContainer& pc)
{
  CreateInstanceDialog dlg(pc, nullptr);

  // the variant page uses the game page to know which game was selected, so
  // set it manually
  dlg.getPage<cid::GamePage>()->select(instance.gamePlugin(), instance.gameDirectory());

  // only show the variant page
  dlg.setSinglePage<cid::VariantsPage>(instance.displayName());

  dlg.show();
  dlg.activateWindow();
  dlg.raise();

  if (dlg.exec() != QDialog::Accepted) {
    return SetupInstanceResults::SelectAnother;
  }

  // this info will be used instead of the ini, which should fix this
  // particular problem
  instance.setVariant(dlg.creationInfo().gameVariant);

  return SetupInstanceResults::TryAgain;
}

SetupInstanceResults setupInstance(Instance& instance, PluginContainer& pc)
{
  // Ask for the game location before normal setup logs a stale-path warning or
  // falls back to another detected installation. This matters for portable
  // instances moved between machines or installations.
  if (instance.readFromIni()) {
    const QString gameName = instance.gameName();
    const QString gameDirectory = instance.gameDirectory();
    bool needsGameSelection = gameName.isEmpty() && gameDirectory.isEmpty();

    if (!gameName.isEmpty()) {
      if (auto* game = pc.game(gameName)) {
        needsGameSelection = gameDirectory.isEmpty() ||
                             !game->looksValid(gameDirectory);
      }
    } else if (!gameDirectory.isEmpty()) {
      needsGameSelection = true;
      for (IPluginGame* game : pc.plugins<IPluginGame>()) {
        if (game->looksValid(gameDirectory)) {
          needsGameSelection = false;
          break;
        }
      }
    }

    if (needsGameSelection) {
      return selectGame(instance, pc);
    }
  }

  auto& instanceManager = InstanceManager::singleton();
  if (instance.profileSelectionMissing()) {
    if (instanceManager.isEldenRingOnlyPortableMode()) {
      Settings instanceSettings(instance.iniPath());
      QDir profilesDirectory(instanceSettings.paths().profiles());
      QStringList profileNames =
          profilesDirectory.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                      QDir::Name);
      profileNames.erase(
          std::remove_if(profileNames.begin(), profileNames.end(),
                         [](const QString& name) {
                           return !MOBase::validFileName(name);
                         }),
          profileNames.end());

      const QString defaultProfile = instance.profileName();
      if (std::none_of(profileNames.cbegin(), profileNames.cend(),
                       [&defaultProfile](const QString& name) {
                         return name.compare(defaultProfile,
                                             Qt::CaseInsensitive) == 0;
                       })) {
        profileNames.prepend(defaultProfile);
      }

      // MO2 Revamped: found whatever its case, as folder names are; a "default"
      // folder left the first profile preselected instead
      int defaultIndex = 0;
      for (int i = 0; i < profileNames.size(); ++i) {
        if (profileNames[i].compare(defaultProfile, Qt::CaseInsensitive) == 0) {
          defaultIndex = i;
          break;
        }
      }

      for (;;) {
        bool accepted = false;
        QString selectedProfile = QInputDialog::getItem(
            nullptr, QObject::tr("Choose MO2 profile"),
            QObject::tr("Select an existing profile or enter a name for a new one:"),
            profileNames, defaultIndex, true, &accepted);
        if (!accepted) {
          return SetupInstanceResults::Exit;
        }

        selectedProfile = selectedProfile.trimmed();
        if (!MOBase::validFileName(selectedProfile)) {
          QMessageBox::warning(
              nullptr, QObject::tr("Invalid profile name"),
              QObject::tr("Enter a valid profile name without characters that Windows does not allow in folder names."));
          continue;
        }

        for (const QString& existingProfile : profileNames) {
          if (existingProfile.compare(selectedProfile,
                                      Qt::CaseInsensitive) == 0) {
            selectedProfile = existingProfile;
            break;
          }
        }

        instance.setProfileName(selectedProfile);
        log::info("first-start profile '{}' selected for isolated Elden Ring",
                  selectedProfile);
        break;
      }
    } else {
      log::info("no saved profile selection in ini {}; using default profile '{}'",
                instance.iniPath(), instance.profileName());
    }
  }

  // set up the instance
  const auto setupResult = instance.setup(pc);

  switch (setupResult) {
  case Instance::SetupResults::Okay: {
    // all good
    return SetupInstanceResults::Okay;
  }

  case Instance::SetupResults::BadIni: {
    // unreadable ini, there's not much that can be done, select another
    // instance

    reportError(QObject::tr("Can't open %1: its settings file can't be read (%2).")
                    .arg(instance.displayName(),
                         QDir::toNativeSeparators(instance.iniPath())));

    return SetupInstanceResults::SelectAnother;
  }

  // cov-exclude-begin: with both missing the game was asked for above, before setup()
  case Instance::SetupResults::IniMissingGame: {
    // both the game name and directory are missing from the ini; although
    // this shouldn't happen, setup() is able to handle when either is
    // missing, but not both
    //
    // ask the user for the game managed by this instance

    reportError(
        QObject::tr("%1's settings file doesn't say which game it manages (%2). Choose "
                    "the game and its folder.")
            .arg(instance.displayName(), QDir::toNativeSeparators(instance.iniPath())));

    return selectGame(instance, pc);
  }
  // cov-exclude-end

  case Instance::SetupResults::PluginGone: {
    // there is no plugin that can handle the game name/directory from the
    // ini, so this instance is unusable

    reportError(
        QObject::tr("Can't open %1: support for %2 is missing from this Mod "
                    "Organizer. Check your antivirus quarantine, or install Mod Organizer "
                    "again. Choose another instance for now.")
            .arg(instance.displayName(), instance.gameName()));

    return SetupInstanceResults::SelectAnother;
  }

  case Instance::SetupResults::GameGone: {
    // the game directory doesn't exist or the plugin doesn't recognize it;
    // ask the user for the game managed by this instance

    // MO2 Revamped: the game page says why it opened
    log::warn("instance {}: {} isn't in {} anymore", instance.displayName(),
              instance.gameName(), instance.gameDirectory());
    return selectGame(instance, pc);
  }

  case Instance::SetupResults::MissingVariant: {
    // the game variant is missing from the ini, ask the user for it
    return selectVariant(instance, pc);
  }

  default: {
    // shouldn't happen
    return SetupInstanceResults::Exit;  // cov-exclude: every result setup() gives has its case above
  }
  }
}
