#include "revampedtheme.h"
#include "fluentperf.h"
/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "modlist.h"
#include "modrules.h"
#include "fluenticons.h"

#include "modlistdropinfo.h"
#include "modlisthost.h"
#include <QScopeGuard>
#include "qtgroupingproxy.h"
#include "shared/util.h"
#include <widgetutility.h>

#include "filesystemutilities.h"
#include "shared/appconfig.h"
#include <report.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QDirIterator>
#include <QEvent>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStringList>
#include <QTextDocumentFragment>
#include <QWidgetAction>

#include <algorithm>
#include <sstream>
#include <stdexcept>

using namespace MOBase;

ModList::ModList(IModListHost& host, QObject* parent)
    : QAbstractItemModel(parent), m_Host(host), m_InNotifyChange(false)
{
  m_LastCheck.start();
  // Plugin edits bypass the list's actions. Resolve the name when the event
  // arrives, since a refresh can renumber the rows in the meantime.
  connect(&CategoryFactory::instance(), &CategoryFactory::modCategoriesChanged, this,
          [this](const QString& name) {
            const auto row = ModInfo::getIndex(name);
            if (row < ModInfo::getNumMods()) {
              notifyChange(static_cast<int>(row));
            }
          }, Qt::QueuedConnection);
}

ModList::~ModList()
{
  m_ModInstalled.disconnect_all_slots();
  m_ModRemoved.disconnect_all_slots();
  m_ModStateChanged.disconnect_all_slots();
  m_ModMoved.disconnect_all_slots();
}

int ModList::rowCount(const QModelIndex& parent) const
{
  if (!parent.isValid()) {
    return ModInfo::getNumMods();
  } else {
    return 0;
  }
}

bool ModList::hasChildren(const QModelIndex& parent) const
{
  if (!parent.isValid()) {
    return ModInfo::getNumMods() > 0;
  } else {
    return false;
  }
}

int ModList::columnCount(const QModelIndex&) const
{
  return COL_LASTCOLUMN + 1;
}

QString ModList::getDisplayName(ModInfo::Ptr info) const
{
  QString name = info->name();
  if (info->isSeparator()) {
    name = name.replace("_separator", "");
  }
  return name;
}

QString ModList::makeInternalName(ModInfo::Ptr info, QString name) const
{
  if (info->isSeparator()) {
    name += "_separator";
  }
  return name;
}

QString ModList::getFlagText(ModInfo::EFlag flag, ModInfo::Ptr modInfo) const
{
  switch (flag) {
  case ModInfo::FLAG_BACKUP:
    return tr("Backup");
  case ModInfo::FLAG_SEPARATOR:
    return tr("Separator");
  case ModInfo::FLAG_INVALID:
    return tr("No valid game data");
  case ModInfo::FLAG_NOTENDORSED:
    return tr("Not endorsed yet");
  case ModInfo::FLAG_NOTES: {
    QStringList output;
    // MO2 Revamped: comments are plain text and notes load nothing (see
    // offlineNotesHtml): meta.ini can come from a Wabbajack list, and an
    // <img src="\\server\..."> sent the Windows password hash on hover
    if (!modInfo->comments().isEmpty())
      output << QString("<i>%1</i>").arg(modInfo->comments().toHtmlEscaped());
    if (!modInfo->notes().isEmpty())
      output << QString("<i>%1</i>").arg(m_Host.notesHtml(modInfo->notes()));
    return output.join("");
  }
  case ModInfo::FLAG_ALTERNATE_GAME:
    return tr("This mod is for another game. Check that it works with this one.");
  case ModInfo::FLAG_TRACKED:
    return tr("Mod is being tracked on the website");
  case ModInfo::FLAG_HIDDEN_FILES:
    return tr("Contains hidden files");
  default:
    return "";
  }
}

QString ModList::getConflictFlagText(ModInfo::EConflictFlag flag,
                                     ModInfo::Ptr modInfo) const
{
  switch (flag) {
  case ModInfo::FLAG_CONFLICT_OVERWRITE:
    return tr("Its files win over other mods");
  case ModInfo::FLAG_CONFLICT_OVERWRITTEN:
    return tr("Some of its files are overwritten by other mods");
  case ModInfo::FLAG_CONFLICT_MIXED:
    return tr("Some of its files win over other mods, others are overwritten");
  case ModInfo::FLAG_CONFLICT_REDUNDANT:
    return tr("All its files are overwritten by other mods");
  case ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE:
    return tr("Overwrites an archive with loose files");
  case ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN:
    return tr("Archive is overwritten by loose files");
  case ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE:
    return tr("Overwrites another archive file");
  case ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN:
    return tr("Overwritten by another archive file");
  case ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED:
    return tr("Its archives win some conflicts and lose others");
  default:
    return "";
  }
}

QVariant ModList::data(const QModelIndex& modelIndex, int role) const
{
  if (!m_Host.hasProfile())
    return QVariant();
  if (!modelIndex.isValid())
    return QVariant();
  unsigned int modIndex = modelIndex.row();
  int column            = modelIndex.column();

  ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);
  if ((role == Qt::DisplayRole) || (role == Qt::EditRole)) {
    if ((column == COL_FLAGS) || (column == COL_CONTENT) ||
        (column == COL_CONFLICTFLAGS)) {
      return QVariant();
    } else if (column == COL_NAME) {
      return getDisplayName(modInfo);
    } else if (column == COL_VERSION) {
      VersionInfo verInfo = modInfo->version();
      QString version     = verInfo.displayString();
      if (role != Qt::EditRole) {
        if (version.isEmpty() && modInfo->canBeUpdated()) {
          version = "?";
        }
      }
      return version;
    } else if (column == COL_PRIORITY) {
      if (modInfo->hasAutomaticPriority()) {
        return QVariant();  // hide priority for mods where it's fixed
      } else {
        return QString::number(m_Host.modPriority(modIndex));
      }
    } else if (column == COL_MODID) {
      int modID = modInfo->nexusId();
      if (modID > 0) {
        return modID;
      } else {
        return QVariant();
      }
    } else if (column == COL_GAME) {
      if (const auto name = m_Host.gameNameOf(modInfo->gameName())) {
        return *name;
      }
      return modInfo->gameName();
    } else if (column == COL_CATEGORY) {
      if (modInfo->hasFlag(ModInfo::FLAG_FOREIGN)) {
        return tr("Non-MO2");
      } else {
        int category = modInfo->primaryCategory();
        if (category != -1) {
          CategoryFactory& categoryFactory = CategoryFactory::instance();
          if (categoryFactory.categoryExists(category)) {
            // cov-exclude-begin: categoryExists() has just found the id, so its index and name are there
            try {
              int categoryIdx = categoryFactory.getCategoryIndex(category);
              return categoryFactory.getCategoryDisplayName(categoryIdx);
            } catch (const std::exception& e) {
              log::error("failed to retrieve category name: {}", e.what());
              return QString();
            }
            // cov-exclude-end
          } else {  // cov-exclude: the compiler's jump over the catch above, after a return
            log::warn("category {} doesn't exist (may have been removed)", category);
            if (categoryFactory.categoriesReadable()) {
              modInfo->setCategory(category, false);
            }
            return QString();
          }
        } else {  // cov-exclude: the compiler's jump after the return above
          return QVariant();
        }
      }  // cov-exclude: the same
    } else if (column == COL_INSTALLTIME) {
      // display installation time for mods that can be updated
      if (modInfo->creationTime().isValid()) {
        return modInfo->creationTime();
      } else {
        return QVariant();
      }
    } else if (column == COL_NOTES) {
      return modInfo->comments();
    } else {
      // cov-exclude-begin: the model has no column that isn't handled above
      return tr("invalid");
    }
    // cov-exclude-end
  } else if ((role == Qt::CheckStateRole) && (column == 0)) {
    if (modInfo->canBeEnabled()) {
      return m_Host.modEnabled(modIndex) ? Qt::Checked : Qt::Unchecked;
    } else {
      return QVariant();
    }
  } else if (role == Qt::TextAlignmentRole) {
    // Fluent tables: text columns start at the left edge, like their headings,
    // the priority too (the sort arrow beside its heading would otherwise put
    // the number under the arrow); icon columns stay centered
    if (column == COL_NAME || column == COL_VERSION || column == COL_NOTES ||
        column == COL_CATEGORY || column == COL_GAME || column == COL_INSTALLTIME ||
        column == COL_PRIORITY || column == COL_MODID) {
      return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    } else {
      return QVariant(Qt::AlignCenter | Qt::AlignVCenter);
    }
  } else if (role == GroupingRole) {
    if (column == COL_CATEGORY) {
      QVariantList categoryNames;
      std::set<int> categories         = modInfo->getCategories();
      CategoryFactory& categoryFactory = CategoryFactory::instance();
      // The list can outlive a removed category while its filters are rebuilt.
      // Keep every remaining group, including those after the missing ID.
      for (const int id : categories) {
        if (categoryFactory.categoryExists(id)) {
          categoryNames.append(categoryFactory.getCategoryDisplayName(
              categoryFactory.getCategoryIndex(id)));
        }
      }
      if (categoryNames.count() != 0) {
        return categoryNames;
      } else {
        return QVariant();
      }
    } else {
      // without an id it isn't related to any other mod, Overwrite included
      return modInfo->nexusId() > 0 ? QVariant(modInfo->nexusId()) : QVariant();
    }
  } else if (role == IndexRole) {
    return modIndex;
  } else if (role == AggrRole) {
    switch (column) {
    case COL_MODID:
      return QtGroupingProxy::AGGR_FIRST;
    case COL_VERSION:
      return QtGroupingProxy::AGGR_MAX;
    case COL_CATEGORY:
      return QtGroupingProxy::AGGR_FIRST;
    case COL_PRIORITY:
      return QtGroupingProxy::AGGR_MIN;
    default:
      return QtGroupingProxy::AGGR_NONE;
    }
  } else if (role == GameNameRole) {
    return modInfo->gameName();
  } else if (role == PriorityRole) {
    return m_Host.modPriority(modIndex);
  } else if (role == Qt::FontRole) {
    QFont result;
    if (column == COL_NAME) {
      if (modInfo->isSeparator()) {
        result.setWeight(QFont::DemiBold);
      } else if (modInfo->getHighlight() & ModInfo::HIGHLIGHT_INVALID) {
        result.setItalic(true);
      }
    } else if (column == COL_CATEGORY && modInfo->isForeign()) {
      result.setItalic(true);
    } else if (column == COL_VERSION) {
      if (modInfo->updateAvailable() || modInfo->downgradeAvailable()) {
        result.setWeight(QFont::Bold);
      }
    }
    return result;
  } else if (role == Qt::DecorationRole) {
    if (column == COL_NAME && modInfo->isOverwrite()) {
      return FluentIcons::icon(":/MO/gui/mainwindow/files/folder.svg");
    } else if (column == COL_VERSION) {
      // a new version shows in the Status column; only the unusual "installed
      // is newer" case keeps its mark here
      if (!modInfo->updateAvailable() && modInfo->downgradeAvailable()) {
        return FluentIcons::icon(":/MO/gui/mainwindow/status/warning.svg");
      }
    }
    return QVariant();
  } else if (role == Qt::ForegroundRole) {
    if (column == COL_NAME) {
      int highlight = modInfo->getHighlight();
      if (highlight & ModInfo::HIGHLIGHT_IMPORTANT) {
        // Fluent: files waiting in Overwrite are a caution, not an error
        return QBrush(FluentIcons::color(FluentIcons::Tone::Caution));
      } else if (highlight & ModInfo::HIGHLIGHT_INVALID) {
        return QBrush(MOBase::RevampedTheme::dimmedText());
      }
    } else if (column == COL_VERSION) {
      if (!modInfo->newestVersion().isValid()) {
        return QVariant();
      } else if (modInfo->updateAvailable()) {
        // Fluent marks an available update in the accent, like Windows Update
        return QBrush(FluentIcons::color(FluentIcons::Tone::Accent));
      } else if (modInfo->downgradeAvailable()) {
        // an older Nexus version is a caution, as its warning mark, the Status
        // column and the mod's information say
        return QBrush(FluentIcons::color(FluentIcons::Tone::Caution));
      } else {
        return QBrush(MOBase::RevampedTheme::successText());
      }
    }
    return QVariant();
  } else if (role == Qt::BackgroundRole || role == ScrollMarkRole) {
    // a separator is a band across the whole list: over the list its color is
    // a tint, so it doesn't outshout the mods. The scroll bar mark stays exact
    QColor color = modInfo->color();
    if (role == Qt::BackgroundRole && modInfo->isSeparator() && color.isValid()) {
      color.setAlpha(color.alpha() * 115 / 255);
    }

    if (column == COL_NOTES && color.isValid()) {
      return color;
    } else if (modInfo->isSeparator() && color.isValid() &&
               (role != ScrollMarkRole ||
                m_Host.separatorScrollbarColors())) {
      return color;
    } else {
      return QVariant();
    }
  } else if (role == Qt::ToolTipRole) {
    if (column == COL_FLAGS) {
      QString result;

      for (ModInfo::EFlag flag : modInfo->getFlags()) {
        if (result.length() != 0)
          result += "<br>";
        result += getFlagText(flag, modInfo);
      }

      return result;
    } else if (column == COL_CONFLICTFLAGS) {
      QString result;

      // what the Status column shows besides conflicts
      if (modInfo->getNexusFileStatus() == NexusInterface::FileStatus::REMOVED) {
        result = tr("Its author removed this file from Nexus. There may be no update.");
      } else if (modInfo->updateAvailable() && modInfo->updatePageOutsideNexus()) {
        // a mod from another site (mod.io): its page has the new version
        result = tr("New version on %2: %1. Double-click to open its page.")
                     .arg(modInfo->newestVersion().displayString(3))
                     .arg(modInfo->parseCustomURL().host());
      } else if (modInfo->updateAvailable()) {
        result = tr("New version on Nexus: %1").arg(modInfo->newestVersion().displayString(3));
      } else if (modInfo->downgradeAvailable()) {
        result = tr("The newest version on Nexus, %1, is older than yours.")
                     .arg(modInfo->newestVersion().displayString(3));
      }

      for (ModInfo::EConflictFlag flag : modInfo->getConflictFlags()) {
        if (result.length() != 0)
          result += "<br>";
        result += getConflictFlagText(flag, modInfo);
      }

      return result;
    } else if (column == COL_NAME) {
      try {
        return modInfo->getDescription();
      } catch (const std::exception& e) {
        log::error("invalid mod description: {}", e.what());
        return QString();
      }
    } else if (column == COL_VERSION) {
      // MO2 shows a file's date where it knows no version
      QString text = modInfo->version().scheme() == VersionInfo::SCHEME_DATE
                         ? tr("Version not known: this is the date of the file.")
                         : tr("Installed version: %1").arg(modInfo->version().displayString(3));
      if (modInfo->newestVersion().isValid() && modInfo->updatePageOutsideNexus()) {
        text += "<br>" + tr("Newest version on %2: %1")
                             .arg(modInfo->newestVersion().displayString(3))
                             .arg(modInfo->parseCustomURL().host());
      } else if (modInfo->newestVersion().isValid()) {
        text += "<br>" + tr("Newest version on Nexus: %1")
                             .arg(modInfo->newestVersion().displayString(3));
      }
      if (modInfo->downgradeAvailable()) {
        text +=
            "<br>" + tr("The newest version on Nexus seems to be older than the one "
                        "you have installed. This could either mean the version you "
                        "have has been withdrawn "
                        "(i.e. due to a bug) or the author uses a non-standard "
                        "versioning scheme and that newest version is actually newer. "
                        "Either way you may want to \"upgrade\".");
      }
      if (modInfo->getNexusFileStatus() == NexusInterface::FileStatus::OLD_VERSION) {
        text += "<br>" + tr("This file has been marked as \"Old\". There is most "
                            "likely an updated version of this file available.");
      } else if (modInfo->getNexusFileStatus() == NexusInterface::FileStatus::REMOVED ||
                 modInfo->getNexusFileStatus() ==
                     NexusInterface::FileStatus::ARCHIVED ||
                 modInfo->getNexusFileStatus() ==
                     NexusInterface::FileStatus::ARCHIVED_HIDDEN) {
        text +=
            "<br>" + tr("Its author removed or archived this file on Nexus. Look for "
                        "a newer file, or clear the Nexus ID.");
      }
      if (modInfo->nexusId() > 0) {
        if (!modInfo->canBeUpdated()) {
          qint64 remains =
              QDateTime::currentDateTimeUtc().secsTo(modInfo->getExpires());
          qint64 minutes = remains / 60;
          qint64 seconds = remains % 60;
          QString remainsStr(
              tr("%1 minute(s) and %2 second(s)").arg(minutes).arg(seconds));
          text +=
              "<br>" + tr("This mod will be available to check in %2.").arg(remainsStr);
        }
      }
      return text;
    } else if (column == COL_CATEGORY) {
      const std::set<int>& categories = modInfo->getCategories();
      if (categories.empty()) {
        return QVariant();
      }
      QStringList labels;
      CategoryFactory& categoryFactory = CategoryFactory::instance();
      for (const int id : categories) {
        if (categoryFactory.categoryExists(id)) {
          const auto name = categoryFactory.getCategoryDisplayName(
              categoryFactory.getCategoryIndex(id));
          labels.append(QStringLiteral("<span style=\"white-space: nowrap;\"><i>%1</i></span>")
                            .arg(name.toHtmlEscaped()));
        }
      }
      if (labels.isEmpty()) {
        return QVariant();
      }
      return tr("Categories: <br>") + labels.join(QStringLiteral(" , "));
    } else if (column == COL_NOTES) {
      return getFlagText(ModInfo::FLAG_NOTES, modInfo);
    } else {
      return QVariant();
    }  // cov-exclude: the compiler's line for the end of a chain that always returns
  } else if (role == Qt::AccessibleTextRole) {
    // the Status and Flags columns only draw icons: screen readers read what
    // their tool tips say, as plain text
    if (column == COL_FLAGS || column == COL_CONFLICTFLAGS) {
      const QString html = data(modelIndex, Qt::ToolTipRole).toString();
      if (html.isEmpty()) {
        return QVariant();
      }
      return QTextDocumentFragment::fromHtml(html).toPlainText().replace(
          QChar('\n'), QStringLiteral("; "));
    }
    return QVariant();
  } else {
    return QVariant();
  }
}

bool ModList::renameMod(int index, const QString& newName)
{
  ModInfo::Ptr modInfo = ModInfo::getByIndex(index);

  // MO2 Revamped: the rules are in modrules.cpp
  const QStringList secondaryFolders = m_Host.secondaryDataFolders();
  const auto check =
      ModRules::checkRename(newName, ModList::allMods(), modInfo->name(),
                            modInfo->isBackup() || modInfo->isSeparator(), secondaryFolders);
  const QString nameFixed = check.fixed;

  switch (check.problem) {
  case ModRules::RenameProblem::None:
    break;
  case ModRules::RenameProblem::DeviceName:
    m_Host.showMessage(
        tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
            .arg(newName.trimmed()));
    return false;
  case ModRules::RenameProblem::Invalid:
    m_Host.showMessage(tr("Invalid name"));
    return false;
  case ModRules::RenameProblem::FixedDeviceName:
    // cov-exclude-begin: checkRename() never gives this one (see its own exclusion)
    m_Host.showMessage(
        tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
            .arg(nameFixed));
    return false;
    // cov-exclude-end
  case ModRules::RenameProblem::ReservedName:
    m_Host.showMessage(ModInfo::reservedModNameMessage(nameFixed));
    return false;
  case ModRules::RenameProblem::InUse:
    m_Host.showMessage(tr("Name is already in use by another mod"));
    return false;
  case ModRules::RenameProblem::BackupName:
    m_Host.showMessage(
        tr("Names ending in \"_backup\" are for backups. Choose another name."));
    return false;
  case ModRules::RenameProblem::SeparatorName:
    m_Host.showMessage(
        tr("Names ending in \"_separator\" are for separators. Choose another name."));
    return false;
  }

  QString oldName = modInfo->name();
  if (nameFixed != oldName) {
    // MO2 Revamped: changes still waiting are saved first; the list is read back from
    // disk after the rename, which lost them. Without them saved it isn't renamed: the
    // indexes change, and a later write would give the states to other mods
    if (!m_Host.writeModlistNow(true)) {
      return false;
    }

    // MO2 Revamped: a failed rename is no longer reported as done
    const bool renamed = modInfo->setName(nameFixed);
    if (renamed) {
      // Notice there is a good chance that setName() updated the modinfo indexes
      // the modRenamed() call will refresh the indexes in the current profile
      // and update the modlists in all profiles
      emit modRenamed(oldName, nameFixed);
    }

    // invalidate the currently displayed state of this list
    notifyChange(-1);

    if (!renamed) {
      m_Host.showMessage(
          tr("\"%1\" couldn't be renamed. Close programs using its files and try "
             "again.")
              .arg(getDisplayName(modInfo)));
      return false;
    }
  }
  return true;
}

bool ModList::setData(const QModelIndex& index, const QVariant& value, int role)
{
  if (!m_Host.hasProfile())
    return false;

  if (static_cast<unsigned int>(index.row()) >= ModInfo::getNumMods()) {
    return false;
  }

  int modID = index.row();

  ModInfo::Ptr info            = ModInfo::getByIndex(modID);
  IModList::ModStates oldState = state(modID);

  bool result = false;

  // MO2 Revamped: the filter is lifted only around an edit (its editor is what
  // broke); lifting it for a switch click showed every mod for a frame and
  // refiltered the list twice
  // MO2_REVAMPED_PERF: one switch click, with what the views do in response
  std::optional<FluentPerf::Timer> perf;
  if (role == Qt::CheckStateRole) {
    perf.emplace("ModList::setData(check)");
  }
  const bool editing = role == Qt::EditRole;
  if (editing) {
    emit aboutToChangeData();
  }
  // the filter comes back even when the edit throws (a rename that fails)
  const auto restoreFilter = qScopeGuard([this, editing] {
    if (editing) {
      emit postDataChanged();
    }
  });

  if (role == Qt::CheckStateRole) {
    bool enabled = value.toInt() == Qt::Checked;
    if (m_Host.modEnabled(modID) != enabled) {
      m_Host.setModEnabled(modID, enabled);
      m_LastCheck.restart();
    }
    result = true;
    emit dataChanged(index, index);
  } else if (role == Qt::EditRole) {
    switch (index.column()) {
    case COL_NAME: {
      result = renameMod(modID, makeInternalName(info, value.toString()));
    } break;
    case COL_PRIORITY: {
      bool ok         = false;
      int newPriority = value.toInt(&ok);
      if (ok) {
        changeModPriority(modID, newPriority);
        result = true;
      } else {
        result = false;
      }
    } break;
    case COL_MODID: {
      bool ok   = false;
      int newID = value.toInt(&ok);
      if (ok) {
        info->setNexusID(newID);
        result = true;
      } else {
        result = false;
      }
    } break;
    case COL_VERSION: {
      const VersionInfo current         = info->version();
      VersionInfo::VersionScheme scheme = current.scheme();
      QString text                      = value.toString();
      // MO2 Revamped: a cell left as it was keeps the stored version. The text
      // shown can't always be read back: a date is shown in the system's format
      // ("d2026.11.27" came back as "27.0.0.0/11/2026")
      if (current.isValid() && text == current.displayString()) {
        result = true;
        break;
      }
      if (scheme == VersionInfo::SCHEME_DATE) {
        // a date typed the way it is shown
        const QDate date =
            QLocale::system().toDate(text, QLocale::FormatType::ShortFormat, 2000);
        if (date.isValid()) {
          text = QStringLiteral("%1.%2.%3")
                     .arg(date.year())
                     .arg(date.month())
                     .arg(date.day());
        }
      }
      VersionInfo version(text, scheme, true);
      if (version.isValid()) {
        info->setVersion(version);
        result = true;
      } else {
        result = false;
      }
    } break;
    case COL_NOTES: {
      info->setComments(value.toString());
      result = true;
    } break;
    default: {
      log::warn("edit on column \"{}\" not supported",
                getColumnName(index.column()).toUtf8().constData());
      result = false;
    } break;
    }
    if (result) {
      emit dataChanged(index, index);
    }
  }

  return result;
}

QVariant ModList::headerData(int section, Qt::Orientation orientation, int role) const
{
  if (orientation == Qt::Horizontal) {
    if (role == Qt::DisplayRole) {
      return getColumnName(section);
    } else if (role == Qt::ToolTipRole) {
      return getColumnToolTip(section);
    } else if (role == Qt::TextAlignmentRole) {
      // Fluent tables align headings with their content
      // the icon columns center their icons, and so their headings
      if (section == COL_FLAGS || section == COL_CONTENT) {
        return QVariant(Qt::AlignCenter);
      }
      return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    } else if (role == MOBase::EnabledColumnRole) {
      if (section == COL_CONTENT) {
        return !m_Host.modContents().empty();
      } else {
        return true;
      }
    }
  }
  return QAbstractItemModel::headerData(section, orientation, role);
}

Qt::ItemFlags ModList::flags(const QModelIndex& modelIndex) const
{
  Qt::ItemFlags result = QAbstractItemModel::flags(modelIndex);
  if (modelIndex.isValid()) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(modelIndex.row());
    if (!modInfo->hasAutomaticPriority()) {
      result |= Qt::ItemIsDragEnabled;
      result |= Qt::ItemIsUserCheckable;
      if ((modelIndex.column() == COL_PRIORITY) ||
          (modelIndex.column() == COL_VERSION) || (modelIndex.column() == COL_MODID)) {
        result |= Qt::ItemIsEditable;
      }
      if ((modelIndex.column() == COL_NAME || modelIndex.column() == COL_NOTES) &&
          !modInfo->isForeign()) {
        result |= Qt::ItemIsEditable;
      }
    }
    if (modInfo->isSeparator() || m_DropOnMod) {
      result |= Qt::ItemIsDropEnabled;
    }
  } else if (!m_DropOnMod) {
    result |= Qt::ItemIsDropEnabled;
  }

  return result;
}

QStringList ModList::mimeTypes() const
{
  QStringList result = QAbstractItemModel::mimeTypes();
  result.append("text/uri-list");
  return result;
}

QMimeData* ModList::mimeData(const QModelIndexList& indexes) const
{
  QMimeData* result = QAbstractItemModel::mimeData(indexes);
  result->setData("text/plain", ModListDropInfo::ModText);
  return result;
}

bool ModList::applyPriorityBatch(const std::vector<unsigned int>& indices,
                                 const std::function<bool()>& commit)
{
  if (!m_Host.hasProfile() || indices.empty()) {
    return false;
  }
  QModelIndexList changed;
  std::vector<int> before;
  for (auto id : indices) {
    if (id >= ModInfo::getNumMods()) {
      return false;
    }
    changed.append(index(id, 0));
    before.push_back(m_Host.modPriority(id));
  }
  {
    emit layoutAboutToBeChanged();
    auto finish = qScopeGuard([this] { emit layoutChanged(); });
    if (!commit()) {
      return false;
    }
  }
  emit modPrioritiesChanged(changed);
  for (size_t i = 0; i < indices.size(); ++i) {
    const auto id = indices[i];
    m_ModMoved(ModInfo::getByIndex(id)->name(), before[i], m_Host.modPriority(id));
  }
  return true;
}

void ModList::changeModPriority(std::vector<int> sourceIndices, int newPriority)
{
  if (!m_Host.hasProfile())
    return;

  emit layoutAboutToBeChanged();

  // MO2 Revamped: the order of the moves is in modrules.cpp
  ModRules::moveGroup(
      sourceIndices, newPriority, [this](int i) { return m_Host.modPriority(i); },
      [this](int i, int& priority) { return m_Host.setModPriority(i, priority); },
      [this](int i, int from, int to) { m_ModMoved(ModInfo::getByIndex(i)->name(), from, to); });

  emit layoutChanged();

  QModelIndexList indices;
  for (auto& idx : sourceIndices) {
    indices.append(index(idx, 0, QModelIndex()));
  }

  emit modPrioritiesChanged(indices);
}

void ModList::changeModPriority(int sourceIndex, int newPriority)
{
  if (!m_Host.hasProfile())
    return;
  emit layoutAboutToBeChanged();

  const bool moved = m_Host.setModPriority(sourceIndex, newPriority);

  emit layoutChanged();
  emit modPrioritiesChanged({index(sourceIndex, 0)});
  // Install inside a separator starts with a new mod at the end of the list.
  // Persist the move before returning to the installer or starting the next
  // archive. The priority listeners above can also schedule a delayed write.
  if (moved) {
    m_Host.writeModlistNow(true);
  }
}

bool ModList::modInfoAboutToChange(ModInfo::Ptr info)
{
  if (m_ChangeInfo.name.isEmpty()) {
    m_ChangeInfo.name  = info->name();
    m_ChangeInfo.state = state(info->name());
    return true;
  } else {
    return false;
  }
}

void ModList::modInfoChanged(ModInfo::Ptr info)
{
  if (info->name() == m_ChangeInfo.name) {
    IModList::ModStates newState = state(info->name());
    if (m_ChangeInfo.state != newState) {
      m_ModStateChanged({{info->name(), newState}});
    }

    int row = ModInfo::getIndex(info->name());
    info->diskContentModified();
    emit dataChanged(index(row, 0), index(row, columnCount() - 1));
  } else {
    log::error("modInfoChanged not called after modInfoAboutToChange");
  }
  m_ChangeInfo.name = QString();
}

int ModList::timeElapsedSinceLastChecked() const
{
  return m_LastCheck.elapsed();
}

IModList::ModStates ModList::state(unsigned int modIndex) const
{
  IModList::ModStates result;
  if (modIndex != UINT_MAX) {
    result |= IModList::STATE_EXISTS;
    ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);
    if (modInfo->isEmpty()) {
      result |= IModList::STATE_EMPTY;
    }
    if (modInfo->endorsedState() == EndorsedState::ENDORSED_TRUE) {
      result |= IModList::STATE_ENDORSED;
    }
    if (modInfo->isValid()) {
      result |= IModList::STATE_VALID;
    }
    if (modInfo->isRegular()) {
      // a regular mod has this flag exactly when it is alternate and not converted
      if (modInfo->hasFlag(ModInfo::FLAG_ALTERNATE_GAME))
        result |= IModList::STATE_ALTERNATE;
      if (!modInfo->isValid() && modInfo->validated())
        result |= IModList::STATE_VALID;
    }
    if (modInfo->canBeEnabled()) {
      if (m_Host.modEnabled(modIndex)) {
        result |= IModList::STATE_ACTIVE;
      }
    } else {
      result |= IModList::STATE_ESSENTIAL;
    }
  }
  return result;
}

QString ModList::displayName(const QString& internalName) const
{
  unsigned int modIndex = ModInfo::getIndex(internalName);
  if (modIndex == UINT_MAX) {
    // might be better to throw an exception?
    return internalName;
  } else {
    return ModInfo::getByIndex(modIndex)->name();
  }
}

QStringList ModList::allMods() const
{
  QStringList result;
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    result.append(ModInfo::getByIndex(i)->internalName());
  }
  return result;
}

QStringList ModList::allModsByProfilePriority(MOBase::IProfile* profile) const
{
  const auto byPriority = m_Host.modsByPriority(profile);

  QStringList res;
  // plugins may ask before a profile is loaded (while MO2 reads the
  // executables, for one)
  if (!byPriority) {
    return res;
  }
  for (auto& [priority, index] : *byPriority) {
    auto modInfo = ModInfo::getByIndex(index);
    if (!modInfo->isBackup() && !modInfo->isOverwrite()) {
      res.push_back(modInfo->internalName());
    }
  }
  return res;
}

MOBase::IModInterface* ModList::getMod(const QString& name) const
{
  unsigned int index = ModInfo::getIndex(name);
  return index == UINT_MAX ? nullptr : ModInfo::getByIndex(index).data();
}

bool ModList::removeMod(MOBase::IModInterface* mod)
{
  // MO2 Revamped: a plugin removing it gets no question in the middle of its
  // call; the files MO2 copied into the game folder stay, and the log says so
  //
  // MO2 Revamped: the same steps as removeRowForce(); erasing it alone shifted
  // the profile's indices onto the mods after it. The name is kept first, as
  // `mod` may go with the collection entry.
  const QString name       = mod->name();
  const unsigned int index = ModInfo::getIndex(name);
  if (index == UINT_MAX) {
    return false;
  }
  ModInfo::Ptr modInfo        = ModInfo::getByIndex(index);
  const QStringList gameFiles = scriptExtenderFiles(modInfo);

  const std::optional<bool> wasEnabled = deleteAndForget(index, QModelIndex());
  if (!wasEnabled) {
    return false;
  }

  if (!gameFiles.isEmpty()) {
    log::warn("'{}' was removed by a plugin; its script extender files stay in the "
              "game folder: {}",
              name, gameFiles.join(", "));
  }
  notifyModRemoved(name);

  if (*wasEnabled) {
    emit removeOrigin(name);
  }
  if (!modInfo->isBackup()) {
    emit modUninstalled(modInfo->installationFile());
  }
  return true;
}

MOBase::IModInterface* ModList::renameMod(MOBase::IModInterface* mod,
                                          const QString& name)
{
  unsigned int index = ModInfo::getIndex(mod->name());
  if (index == UINT_MAX) {
    if (auto* p = dynamic_cast<ModInfo*>(mod)) {
      // MO2 Revamped: a failed rename returns null, as below
      return p->setName(name) ? p : nullptr;
    } else {
      return nullptr;
    }
  } else {
    // MO2 Revamped: setName() renames the same ModInfo in place, so it is
    // returned as is; looking up `name` missed when fixDirectoryName() changed it
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    if (renameMod(index, name)) {
      return modInfo.get();
    } else {
      return nullptr;
    }
  }
}

IModList::ModStates ModList::state(const QString& name) const
{
  unsigned int modIndex = ModInfo::getIndex(name);

  return state(modIndex);
}

bool ModList::setActive(const QString& name, bool active)
{
  unsigned int modIndex = ModInfo::getIndex(name);
  if (modIndex == UINT_MAX) {
    log::debug("Trying to {} mod {} which does not exist.",
               active ? "enable" : "disable", name);
    return false;
  } else {
    m_Host.setModEnabled(modIndex, active);
    return true;
  }
}

int ModList::setActive(const QStringList& names, bool active)
{

  // We only add indices for mods that exist (modIndex != UINT_MAX)
  // and that can be enabled / disabled.
  QList<unsigned int> indices;
  for (const auto& name : names) {
    auto modIndex = ModInfo::getIndex(name);
    if (modIndex != UINT_MAX) {
      indices.append(modIndex);
    } else {
      log::debug("Trying to {} mod {} which does not exist.",
                 active ? "enable" : "disable", name);
    }
  }

  if (active) {
    m_Host.setModsEnabled(indices, {});
  } else {
    m_Host.setModsEnabled({}, indices);
  }

  return indices.size();
}

int ModList::priority(const QString& name) const
{
  unsigned int modIndex = ModInfo::getIndex(name);
  if (modIndex == UINT_MAX) {
    return -1;
  } else {
    return m_Host.modPriority(modIndex);
  }
}

bool ModList::setPriority(const QString& name, int newPriority)
{
  unsigned int index = ModInfo::getIndex(name);
  if (index == UINT_MAX) {
    return false;
  } else {
    if (m_Host.setModPriority(index, newPriority)) {
      notifyChange(index);
    }
    return true;
  }
}

boost::signals2::connection
ModList::onModInstalled(const std::function<void(MOBase::IModInterface*)>& func)
{
  return m_ModInstalled.connect(func);
}

boost::signals2::connection
ModList::onModRemoved(const std::function<void(QString const&)>& func)
{
  return m_ModRemoved.connect(func);
}

boost::signals2::connection ModList::onModStateChanged(
    const std::function<void(const std::map<QString, IModList::ModStates>&)>& func)
{
  return m_ModStateChanged.connect(func);
}

void ModList::notifyModInstalled(MOBase::IModInterface* mod) const
{
  m_ModInstalled(mod);
}

void ModList::notifyModRemoved(QString const& modName) const
{
  m_ModRemoved(modName);
}

void ModList::notifyModStateChanged(QList<unsigned int> modIndices) const
{
  QModelIndexList indices;
  std::map<QString, IModList::ModStates> mods;
  for (auto modIndex : modIndices) {
    indices.append(index(modIndex, 0));
    ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);
    mods.emplace(modInfo->name(), state(modIndex));
  }

  emit modStatesChanged(indices);
  m_ModStateChanged(mods);
}

boost::signals2::connection
ModList::onModMoved(const std::function<void(const QString&, int, int)>& func)
{
  return m_ModMoved.connect(func);
}

int ModList::dropPriority(int row, const QModelIndex& parent) const
{
  if (row == -1) {
    row = parent.row();
  }

  if ((row < 0) || (static_cast<unsigned int>(row) >= ModInfo::getNumMods())) {
    return -1;
  }

  int newPriority = 0;
  {
    // cov-exclude-begin: the check above has returned for every row outside the list
    if (row < 0 || row >= rowCount()) {
      newPriority = Profile::MaximumPriority;
    } else {
      // cov-exclude-end
      newPriority = m_Host.modPriority(row);
    }
  }

  return newPriority;
}

bool ModList::dropLocalFiles(const ModListDropInfo& dropInfo, int row,
                             const QModelIndex& parent)
{
  if (row == -1) {
    row = parent.row();
  }
  ModInfo::Ptr modInfo = ModInfo::getByIndex(row);
  QDir modDir          = QDir(modInfo->absolutePath());

  QStringList sourceList;
  QStringList targetList;
  QList<QPair<QString, QString>> relativePathList;

  for (auto localUrl : dropInfo.localUrls()) {

    QFileInfo sourceInfo(localUrl.url.toLocalFile());
    QString sourceFile = sourceInfo.canonicalFilePath();

    QFileInfo targetInfo(modDir.absoluteFilePath(localUrl.relativePath));
    sourceList << sourceFile;
    targetList << targetInfo.absoluteFilePath();
    relativePathList << QPair<QString, QString>(localUrl.relativePath,
                                                localUrl.originName);
  }

  if (sourceList.count()) {
    if (!shellMove(sourceList, targetList)) {
      log::debug("Failed to move file (error {})", ::GetLastError());
      return false;
    }
  }

  for (auto iter : relativePathList) {
    emit fileMoved(iter.first, iter.second, modInfo->name());
  }

  if (!modInfo->isValid()) {
    modInfo->diskContentModified();
  }

  return true;
}

void ModList::onDragEnter(const QMimeData* mimeData)
{
  m_DropOnMod = ModListDropInfo(mimeData, m_Host.dropEnvironment()).isLocalFileDrop();
}

bool ModList::canDropMimeData(const QMimeData* mimeData, Qt::DropAction action, int row,
                              int column, const QModelIndex& parent) const
{
  if (action == Qt::IgnoreAction) {
    return false;
  }

  ModListDropInfo dropInfo(mimeData, m_Host.dropEnvironment());

  if (dropInfo.isLocalFileDrop()) {
    if (row == -1 && parent.isValid()) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(parent.row());
      return modInfo->isRegular() && !modInfo->isSeparator();
    }
  } else if (dropInfo.isValid()) {
    // drop on item
    if (row == -1 && parent.isValid()) {
      return true;
    } else if (hasIndex(row, column, parent)) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(row);
      return !modInfo->isBackup() && (modInfo->isSeparator() || !parent.isValid());
    } else {
      return true;
    }
  }

  return false;
}

bool ModList::dropMimeData(const QMimeData* mimeData, Qt::DropAction action, int row,
                           int, const QModelIndex& parent)
{
  if (action == Qt::IgnoreAction) {
    return true;
  }

  ModListDropInfo dropInfo(mimeData, m_Host.dropEnvironment());

  if (!m_Host.hasProfile() || !dropInfo.isValid()) {
    return false;
  }

  int dropPriority = this->dropPriority(row, parent);
  // MO2 Revamped: archives dropped where no priority goes (below the last
  // mod, or with the list sorted by something else) install as the last ones
  if (dropPriority == -1 &&
      !(dropInfo.isExternalArchiveDrop() || dropInfo.isDownloadDrop())) {
    return false;
  }

  if (dropInfo.isLocalFileDrop()) {
    return dropLocalFiles(dropInfo, row, parent);
  } else {
    if (dropInfo.isModDrop()) {
      changeModPriority(dropInfo.rows(), dropPriority);
    } else if (dropInfo.isDownloadDrop()) {
      if (dropInfo.downloads().size() > 1 && !dropInfo.downloadNames().isEmpty()) {
        emit downloadArchivesDropped(dropInfo.downloadNames(), dropPriority);
      } else {
        emit downloadArchiveDropped(dropInfo.download(), dropPriority);
      }
    } else if (dropInfo.isExternalArchiveDrop()) {
      const QStringList archives = dropInfo.externalArchives();
      if (archives.size() > 1) {
        emit externalArchivesDropped(archives, dropPriority);
      } else {
        emit externalArchiveDropped(dropInfo.externalUrl(), dropPriority);
      }
    } else if (dropInfo.isExternalFolderDrop()) {
      emit externalFolderDropped(dropInfo.externalUrl(), dropPriority);
    } else {
      return false;
    }
  }
  return false;
}

QStringList ModList::scriptExtenderFiles(const ModInfo::Ptr& modInfo) const
{
  if (modInfo == nullptr || !modInfo->isRegular()) {
    return {};
  }
  return m_Host.scriptExtenderFiles(modInfo->absolutePath());
}

bool ModList::askRemoveScriptExtenderFiles(const ModInfo::Ptr& modInfo,
                                           const QStringList& gameFiles)
{
  if (m_RemoveScriptExtenderFiles) {
    return *m_RemoveScriptExtenderFiles;
  }
  // removed with others at once: nothing has asked yet
  QStringList fileNames;
  for (const QString& path : gameFiles) {
    fileNames.append(QFileInfo(path).fileName());
  }
  return m_Host.askRemoveScriptExtenderFiles(getDisplayName(modInfo), fileNames);
}

void ModList::removeScriptExtenderFiles(const QStringList& gameFiles)
{
  const QStringList failed = m_Host.removeScriptExtenderFiles(gameFiles);
  if (!failed.isEmpty()) {
    m_Host.warnScriptExtenderFilesKept(failed);
  }
}

std::optional<bool> ModList::deleteAndForget(unsigned int index,
                                             const QModelIndex& parent)
{
  // the state is the profile's; a plugin can remove a mod without one
  const bool profile = m_Host.hasProfile();
  const QString name = ModInfo::getByIndex(index)->internalName();
  bool wasEnabled    = false;

  if (profile) {
    wasEnabled = m_Host.modEnabled(index);
    // changes still waiting are saved first: the list on disk is what the other
    // mods are read back from
    if (!m_Host.writeModlistNow(true)) {
      return std::nullopt;
    }
    // off while its folder goes, so its files leave the structure
    m_Host.setModEnabled(index, false);
    m_Host.cancelModlistWrite();
  }

  // MO2 Revamped: the folder goes first and the views are told after; telling
  // them first meant starting the list over when it couldn't go
  const bool deleted = ModInfo::deleteFolder(index);

  // by name: the list may have been read again while Windows showed its window
  const unsigned int now = ModInfo::getIndex(name);

  if (!deleted) {
    // still there (a file in use, or the deletion was cancelled; deleteFolder()
    // said so): it keeps its row and its state
    if (now != UINT_MAX) {
      // some of its files may be gone: read them again
      ModInfo::getByIndex(now)->diskContentModified();
      if (profile) {
        m_Host.setModEnabled(now, wasEnabled);
      }
      notifyChange(static_cast<int>(now));
    }
    if (profile) {
      m_Host.writeModlist();
    }
    return std::nullopt;
  }

  if (now != UINT_MAX) {
    beginRemoveRows(parent, now, now);
    ModInfo::forgetMod(now);
    if (profile) {
      m_Host.refreshModStatus();  // removes the mod from the status list
    }
    endRemoveRows();
  }

  if (profile) {
    // this ensures the modified list gets written back before new mods can be
    // installed
    m_Host.writeModlist();
  }
  return wasEnabled;
}

void ModList::removeRowForce(int row, const QModelIndex& parent)
{
  if (static_cast<unsigned int>(row) >= ModInfo::getNumMods()) {
    return;
  }
  if (!m_Host.hasProfile())
    return;

  ModInfo::Ptr modInfo = ModInfo::getByIndex(row);

  // MO2 Revamped: the script extender files MO2 copied for it, read before
  // the mod's meta.ini goes; asked before anything is removed, and taken out
  // once the mod is gone and the views know it
  QStringList gameFiles = scriptExtenderFiles(modInfo);
  if (!gameFiles.isEmpty() && !askRemoveScriptExtenderFiles(modInfo, gameFiles)) {
    gameFiles.clear();
  }

  const std::optional<bool> wasEnabled = deleteAndForget(row, parent);
  if (!wasEnabled) {
    return;
  }

  notifyModRemoved(modInfo->name());

  if (*wasEnabled) {
    emit removeOrigin(modInfo->name());
  }
  if (!modInfo->isBackup()) {
    emit modUninstalled(modInfo->installationFile());
  }

  if (!gameFiles.isEmpty()) {
    removeScriptExtenderFiles(gameFiles);
  }
}

void ModList::removeModsForce(const QStringList& names)
{
  if (!m_Host.hasProfile()) {
    return;
  }

  // MO2 Revamped: removeRowForce() for each mod ran a Recycle Bin operation, read
  // the profile again and wrote its mod list once per mod
  struct Entry
  {
    ModInfo::Ptr mod;
    QString name;
    bool wasEnabled;
    QStringList gameFiles;
  };
  std::vector<Entry> entries;
  QList<unsigned int> toDisable;
  QStringList paths;

  for (const QString& name : names) {
    const unsigned int index = ModInfo::getIndex(name);
    if (index == UINT_MAX) {
      continue;
    }
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    if (!modInfo->isRegular()) {
      continue;
    }

    // asked before anything is removed, read before the mod's meta.ini goes
    QStringList gameFiles = scriptExtenderFiles(modInfo);
    if (!gameFiles.isEmpty() && !askRemoveScriptExtenderFiles(modInfo, gameFiles)) {
      gameFiles.clear();
    }

    entries.push_back({modInfo, modInfo->name(), m_Host.modEnabled(index), gameFiles});
    toDisable.append(index);
    paths.append(modInfo->absolutePath());
  }

  if (entries.empty()) {
    return;
  }

  // changes still waiting are saved first: the list on disk is what the mods that
  // stay are read back from
  if (!m_Host.writeModlistNow(true)) {
    return;
  }
  m_Host.setModsEnabled({}, toDisable);
  m_Host.cancelModlistWrite();

  const auto removal = m_Host.removeFolders(paths);

  QStringList removed;
  QStringList kept;
  for (const Entry& e : entries) {
    if (removal.remaining.contains(e.mod->absolutePath())) {
      kept.append(e.name);
    } else {
      removed.append(e.name);
    }
  }

  {
    // the rows aren't next to each other; the views start over once
    beginResetModel();
    const auto reset = qScopeGuard([this] {
      endResetModel();
    });
    ModInfo::forgetMods(removed);
    m_Host.refreshModStatus();  // drops the removed mods from the status list
  }

  // the mods that stayed (a file in use, or the deletion was cancelled) keep the
  // state they had: refreshModStatus() read it back from the list on disk, which
  // wasn't written since they were turned off. The enabled ones are announced
  // again, so their files come back into the structure
  QList<unsigned int> enableAgain;
  for (const Entry& e : entries) {
    if (!e.wasEnabled || !kept.contains(e.name)) {
      continue;
    }
    const unsigned int index = ModInfo::getIndex(e.name);
    if (index != UINT_MAX && m_Host.modEnabled(index)) {
      enableAgain.append(index);
    }
  }
  if (!enableAgain.isEmpty()) {
    m_Host.modStatusChanged(enableAgain);
  }

  // this ensures the modified list gets written back before new mods can be
  // installed
  m_Host.writeModlist();

  QStringList gameFiles;
  for (const Entry& e : entries) {
    if (kept.contains(e.name)) {
      continue;
    }
    notifyModRemoved(e.name);
    if (e.wasEnabled) {
      emit removeOrigin(e.name);
    }
    if (!e.mod->isBackup()) {
      emit modUninstalled(e.mod->installationFile());
    }
    gameFiles += e.gameFiles;
  }
  if (!gameFiles.isEmpty()) {
    removeScriptExtenderFiles(gameFiles);
  }

  if (!kept.isEmpty()) {
    log::error("removing mods left {} (error {})", kept.join(", "), removal.error);
    // not when the user said no to Windows' "delete for good?"
    if (!removal.aborted) {
      m_Host.reportError(tr("These mods couldn't be removed. Close programs using their files "
                            "and try again.\n\n%1")
                             .arg(kept.join(QLatin1Char('\n'))));
    }
  }
}

bool ModList::removeRows(int row, int count, const QModelIndex& parent)
{
  const auto size = ModInfo::getNumMods();
  if (row < 0 || count <= 0 || static_cast<unsigned int>(row) >= size ||
      static_cast<unsigned int>(count) > size - static_cast<unsigned int>(row)) {
    return false;
  }
  if (!m_Host.hasProfile()) {
    return false;
  }

  bool success = false;

  if (count == 1) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(row);
    if (modInfo->isOverwrite() && QDir(modInfo->absolutePath()).count() > 2) {
      emit clearOverwrite();
      success = true;
    }
  }

  // by name: removing one moves the rows after it
  QStringList names;
  for (int i = 0; i < count; ++i) {
    names.append(ModInfo::getByIndex(row + i)->name());
  }

  for (const QString& name : names) {
    const unsigned int index = ModInfo::getIndex(name);
    if (index == UINT_MAX) {
      continue;
    }

    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    if (!modInfo->isRegular()) {
      continue;
    }

    success = true;

    // MO2 Revamped: a script extender MO2 copied into the game folder can go
    // with its mod
    const QStringList gameFiles = scriptExtenderFiles(modInfo);
    if (!gameFiles.isEmpty()) {
      QStringList fileNames;
      for (const QString& path : gameFiles) {
        fileNames.append(QFileInfo(path).fileName());
      }
      const std::optional<bool> alsoGame =
          m_Host.askRemoveWithScriptExtender(getDisplayName(modInfo), fileNames);
      if (!alsoGame) {
        continue;
      }
      // removeRowForce() takes the files out once the mod is gone
      m_RemoveScriptExtenderFiles = *alsoGame;
      const auto answered = qScopeGuard([this] {
        m_RemoveScriptExtenderFiles.reset();
      });
      removeRowForce(static_cast<int>(ModInfo::getIndex(name)), parent);
      continue;
    }

    // MO2 Revamped: No is the default, so Enter doesn't remove the mod
    if (m_Host.askRemove(getDisplayName(modInfo), count == 1)) {
      // removeRowForce() disables it, and enables it again if it can't go
      removeRowForce(static_cast<int>(ModInfo::getIndex(name)), parent);
    }
  }

  return success;
}

void ModList::notifyChange(int rowStart, int rowEnd)
{
  // this function can emit dataChanged(), which can eventually recurse back
  // here; for example:
  //
  // - a filter is active in the mod list, such as "no categories"
  // - mods are selected and a category is set on them
  // - these mods get updated here and disappear from the list because they're
  //   not in "no categories" anymore
  // - dataChanged() is emitted
  // - it's picked up in MainWindow::modlistSelectionsChanged() because the
  //   selected mods are gone
  // - it calls setOverwriteMarkers(), which calls notifyChange() again and
  //   ends up here
  // - dataChanged() is emitted again
  //
  // at this point, MO crashes because dataChanged() is not reentrant: it's in
  // the middle of modifying internal data and crashes when trying to change an
  // internal vector
  //
  // long story short, this prevents reentrancy
  if (m_InNotifyChange) {
    return;
  }

  m_InNotifyChange = true;
  Guard g([&] {
    m_InNotifyChange = false;
  });

  if (rowStart < 0) {
    beginResetModel();
    endResetModel();
  } else {
    if (rowEnd == -1) {
      rowEnd = rowStart;
    }
    emit dataChanged(this->index(rowStart, 0),
                     this->index(rowEnd, this->columnCount() - 1));
  }
}

QModelIndex ModList::index(int row, int column, const QModelIndex&) const
{
  if ((row < 0) || (row >= rowCount()) || (column < 0) || (column >= columnCount())) {
    return QModelIndex();
  }
  QModelIndex res = createIndex(row, column, row);
  return res;
}

QModelIndex ModList::parent(const QModelIndex&) const
{
  return QModelIndex();
}

QMap<int, QVariant> ModList::itemData(const QModelIndex& index) const
{
  QMap<int, QVariant> result = QAbstractItemModel::itemData(index);
  for (int role = Qt::UserRole; role < ModUserRole; ++role) {
    result[role] = data(index, role);
  }
  return result;
}

QString ModList::getColumnName(int column)
{
  switch (column) {
  case COL_CONFLICTFLAGS:
    // the Fluent Status column also shows new versions
    return tr("Status");
  case COL_FLAGS:
    return tr("Flags");
  case COL_CONTENT:
    return tr("Content");
  case COL_NAME:
    return tr("Name");
  case COL_VERSION:
    return tr("Version");
  case COL_PRIORITY:
    return QStringLiteral("#");
  case COL_CATEGORY:
    return tr("Category");
  case COL_GAME:
    return tr("Source Game");
  case COL_MODID:
    return tr("Nexus ID");
  case COL_INSTALLTIME:
    return tr("Installation");
  case COL_NOTES:
    return tr("Notes");
  default:
    return tr("unknown");
  }
}

QString ModList::getColumnToolTip(int column) const
{
  switch (column) {
  case COL_NAME:
    return tr("Mod name");
  case COL_VERSION:
    return tr("Version of the mod (if available)");
  case COL_PRIORITY:
    return tr("Mods lower in the list win file conflicts.");
  case COL_CATEGORY:
    return tr("Primary category of the mod.");
  case COL_GAME:
    return tr("The source game which was the origin of this mod.");
  case COL_MODID:
    return tr("Id of the mod as used on Nexus.");
  case COL_CONFLICTFLAGS:
    return tr("New versions and file conflicts with other mods.");
  case COL_FLAGS:
    return tr("Emblems to highlight things that might require attention.");
  case COL_CONTENT: {
    const auto contents = m_Host.modContents();
    if (contents.empty()) {
      return QString();
    }
    QString result =
        tr("Depicts the content of the mod:") + "<br>" + "<table cellspacing=7>";
    for (const auto& [icon, name] : contents) {
      // MO2 Revamped: the content's glyph, not the resource's old picture
      result += QString("<tr><td><img src=\"%1\" width=32/></td><td>%2</td></tr>")
                    .arg(FluentIcons::imageUrl(icon))
                    .arg(name);
    }
    return result + "</table>";
  };
  case COL_INSTALLTIME:
    return tr("Time this mod was installed");
  case COL_NOTES:
    return tr("User notes about the mod");
  default:
    return tr("unknown");
  }
}

void ModList::shiftModsPriority(const QModelIndexList& indices, int offset)
{
  // retrieve the mod index and sort them by priority to avoid issue
  // when moving them
  std::vector<int> allIndex;
  for (auto& idx : indices) {
    auto index = idx.data(IndexRole).toInt();
    allIndex.push_back(index);
  }
  allIndex = ModRules::shiftOrder(allIndex, offset,
                                  [this](int i) { return m_Host.modPriority(i); });

  emit layoutAboutToBeChanged();

  std::vector<int> notify;
  for (auto index : allIndex) {
    int newPriority = m_Host.modPriority(index) + offset;
    if (m_Host.setModPriority(index, newPriority)) {
      notify.push_back(index);
    }
  }

  emit layoutChanged();

  for (auto index : notify) {
    notifyChange(index);
  }

  emit modPrioritiesChanged(indices);
}

void ModList::changeModsPriority(const QModelIndexList& indices, int priority)
{
  if (indices.isEmpty()) {
    return;
  }

  std::vector<int> allIndex;
  for (auto& idx : indices) {
    auto index = idx.data(IndexRole).toInt();
    allIndex.push_back(index);
  }

  if (allIndex.size() == 1) {
    changeModPriority(allIndex[0], priority);
  } else {
    changeModPriority(allIndex, priority);
  }
}

bool ModList::toggleState(const QModelIndexList& indices)
{
  FluentPerf::Timer perf("ModList::toggleState");

  QList<unsigned int> modsToEnable;
  QList<unsigned int> modsToDisable;
  for (auto index : indices) {
    auto idx = index.data(IndexRole).toInt();
    if (m_Host.modEnabled(idx)) {
      modsToDisable.append(idx);
    } else {
      modsToEnable.append(idx);
    }
  }

  m_Host.setModsEnabled(modsToEnable, modsToDisable);

  m_LastCheck.restart();

  emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));

  return true;
}

void ModList::setActive(const QModelIndexList& indices, bool active)
{
  QList<unsigned int> mods;
  for (auto& index : indices) {
    mods.append(index.data(IndexRole).toInt());
  }

  if (active) {
    m_Host.setModsEnabled(mods, {});
  } else {
    m_Host.setModsEnabled({}, mods);
  }
}
