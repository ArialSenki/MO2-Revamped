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

#include "categories.h"
#include "fluenticons.h"

#include <log.h>
#include <report.h>
#include <safewritefile.h>
#include <utility.h>

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QList>
#include <QObject>
#include <QRegularExpression>
#include <set>
#include <utility>

#include "nexusinterface.h"

using namespace MOBase;

namespace
{
// MO2 Revamped: categories.dat and nexuscatmap.dat are one entry per line with
// '|' between the fields, so a name can't hold either
QString cleanCategoryName(QString name)
{
  name.remove(QLatin1Char('|'));
  name.replace(QLatin1Char('\r'), QLatin1Char(' '));
  name.replace(QLatin1Char('\n'), QLatin1Char(' '));
  return name;
}

enum class Read
{
  Missing,
  Unreadable,
  Done
};

// MO2 Revamped: a file read whole, before anything is taken from it. Line by line, a
// read that failed (part of the file held by another program, a drive that stopped
// answering) gave empty lines for ever and MO2 hung
Read readWhole(const QString& path, QByteArray& content)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return file.exists() ? Read::Unreadable : Read::Missing;
  }
  content = file.readAll();
  return file.error() == QFileDevice::NoError ? Read::Done : Read::Unreadable;
}
}  // namespace

QString CategoryFactory::categoriesFilePath()
{
  return qApp->property("dataPath").toString() + "/categories.dat";
}

CategoryFactory::CategoryFactory() : QObject() {}

QString CategoryFactory::nexusMappingFilePath()
{
  return qApp->property("dataPath").toString() + "/nexuscatmap.dat";
}

void CategoryFactory::loadCategories()
{
  reset();
  m_Unreadable.clear();
  m_ToldUnreadable = false;

  // MO2 Revamped: a file that is there and can't be read is never saved over with
  // what could be read (saveCategories() refuses until it is loaded again)
  const auto unreadable = [this](const QString& path) {
    m_Unreadable = path;
    log::error("{} can't be read; the categories aren't saved over it until it can",
               QDir::toNativeSeparators(path));
  };

  QByteArray categoryContent;
  const Read categories = readWhole(categoriesFilePath(), categoryContent);
  bool needLoad         = categories != Read::Done;
  if (categories == Read::Unreadable) {
    unreadable(categoriesFilePath());
  }

  if (!needLoad) {
    QBuffer categoryFile(&categoryContent);
    categoryFile.open(QIODevice::ReadOnly);
    int lineNum = 0;
    while (!categoryFile.atEnd()) {
      QByteArray line = categoryFile.readLine();
      ++lineNum;
      QList<QByteArray> cells = line.split('|');
      if (cells.count() == 4) {
        std::vector<NexusCategory> nexusCats;
        if (cells[2].length() > 0) {
          QList<QByteArray> nexusIDStrings = cells[2].split(',');
          for (QList<QByteArray>::iterator iter = nexusIDStrings.begin();
               iter != nexusIDStrings.end(); ++iter) {
            bool ok  = false;
            int temp = iter->toInt(&ok);
            if (!ok) {
              log::error(tr("invalid category id {0}"), iter->constData());
            }
            nexusCats.push_back(NexusCategory("Unknown", temp));
          }
        }
        bool cell0Ok = true;
        bool cell3Ok = true;
        int id       = cells[0].toInt(&cell0Ok);
        int parentID = cells[3].trimmed().toInt(&cell3Ok);
        if (!cell0Ok || !cell3Ok) {
          log::error(tr("invalid category line {0}: {1}"), lineNum, line.constData());
        }
        addCategory(id, QString::fromUtf8(cells[1].constData()), nexusCats, parentID);
      } else if (cells.count() == 3) {
        bool cell0Ok = true;
        bool cell3Ok = true;
        int id       = cells[0].toInt(&cell0Ok);
        int parentID = cells[2].trimmed().toInt(&cell3Ok);
        if (!cell0Ok || !cell3Ok) {
          log::error(tr("invalid category line {0}: {1}"), lineNum, line.constData());
        }

        addCategory(id, QString::fromUtf8(cells[1].constData()),
                    std::vector<NexusCategory>(), parentID);
      } else {
        log::error(tr("invalid category line {0}: {1} ({2} cells)"), lineNum,
                   line.constData(), cells.count());
      }
    }

    // MO2 Revamped: no mapping file (an instance from before 2.5, whose mappings
    // are in categories.dat itself) leaves the user's categories as they are;
    // upstream added the default list on top of them, with the same ids
    QByteArray mapContent;
    const Read mapping = readWhole(nexusMappingFilePath(), mapContent);
    if (mapping == Read::Unreadable) {
      unreadable(nexusMappingFilePath());
    } else if (mapping == Read::Done) {
      QBuffer nexusMapFile(&mapContent);
      nexusMapFile.open(QIODevice::ReadOnly);
      int nexLineNum = 0;
      while (!nexusMapFile.atEnd()) {
        QByteArray nexLine = nexusMapFile.readLine();
        ++nexLineNum;
        QList<QByteArray> nexCells = nexLine.split('|');
        if (nexCells.count() == 3) {
          std::vector<NexusCategory> nexusCats;
          QString nexName = QString::fromUtf8(nexCells[1].constData(),
                                              nexCells[1].size()).trimmed();
          bool ok         = false;
          int nexID       = nexCells[2].trimmed().toInt(&ok);
          if (!ok) {
            log::error(tr("invalid nexus ID {}"), nexCells[2].constData());
          }
          int catID = nexCells[0].trimmed().toInt(&ok);
          if (!ok) {
            log::error(tr("invalid category id {}"), nexCells[0].constData());
          }
          m_NexusMap.insert_or_assign(nexID, NexusCategory(nexName, nexID));
          m_NexusMap.at(nexID).setCategoryID(catID);
        } else {
          log::error(tr("invalid nexus category line {0}: {1} ({2} cells)"), lineNum,
                     nexLine.constData(), nexCells.count());
        }
      }
    }
  }

  // Older category drag-and-drop handlers could persist a Nexus name as its
  // first character and the second character's code point as the Nexus ID.
  // When the saved map also contains the full Nexus category, repair the
  // assignment only if the local category name confirms the match uniquely.
  std::vector<std::pair<int, NexusCategory>> repairedMappings;
  std::vector<int> truncatedNexusIDs;
  for (const auto& entry : m_NexusMap) {
    const int truncatedID              = entry.first;
    const NexusCategory& truncated     = entry.second;
    const QString truncatedName        = truncated.name().trimmed();
    const int localCategoryID          = truncated.categoryID();
    if (localCategoryID <= 0 || !categoryExists(localCategoryID) ||
        truncatedName.size() != 1 || truncatedID <= 0 || truncatedID > 0xFFFF) {
      continue;
    }

    const QChar secondCharacter(static_cast<ushort>(truncatedID));
    if (!secondCharacter.isLetterOrNumber()) {
      continue;
    }

    const QString expectedPrefix = truncatedName + secondCharacter;
    const QString localCategoryName = getCategoryNameByID(localCategoryID).trimmed();
    int matchingNexusID = -1;
    int matchingCount   = 0;
    for (const auto& candidate : m_NexusMap) {
      if (candidate.first == truncatedID ||
          (candidate.second.categoryID() > 0 &&
           candidate.second.categoryID() != localCategoryID) ||
          !candidate.second.name().startsWith(expectedPrefix,
                                               Qt::CaseInsensitive) ||
          candidate.second.name().compare(localCategoryName,
                                           Qt::CaseInsensitive) != 0) {
        continue;
      }
      matchingNexusID = candidate.first;
      ++matchingCount;
    }

    if (matchingCount != 1 || matchingNexusID <= 0) {
      continue;
    }

    NexusCategory corrected = m_NexusMap.at(matchingNexusID);
    corrected.setCategoryID(localCategoryID);
    repairedMappings.emplace_back(matchingNexusID, corrected);
    truncatedNexusIDs.push_back(truncatedID);
  }

  for (const auto& repaired : repairedMappings) {
    m_NexusMap.insert_or_assign(repaired.first, repaired.second);
  }
  for (const int truncatedID : truncatedNexusIDs) {
    m_NexusMap.erase(truncatedID);
  }
  if (!repairedMappings.empty()) {
    log::info("Repaired {} truncated Nexus category mappings from saved category names",
              repairedMappings.size());
    if (m_Unreadable.isEmpty()) {
      saveCategories();
    }
  }

  std::sort(m_Categories.begin(), m_Categories.end());
  if (needLoad)
    loadDefaultCategories();
  // after the defaults: they have parents too, and none of them showed as having children
  setParents();
}

CategoryFactory& CategoryFactory::instance()
{
  static CategoryFactory s_Instance;
  return s_Instance;
}

void CategoryFactory::reset()
{
  m_Categories.clear();
  m_NexusMap.clear();
  m_IDMap.clear();
  addCategory(0, "None", std::vector<NexusCategory>(), 0);
}

void CategoryFactory::setParents()
{
  for (auto& category : m_Categories) {
    category.setHasChildren(false);
  }

  for (const auto& category : m_Categories) {
    if (category.parentID() != 0) {
      std::map<int, unsigned int>::const_iterator iter =
          m_IDMap.find(category.parentID());
      if (iter != m_IDMap.end()) {
        m_Categories[iter->second].setHasChildren(true);
      }
    }
  }
}

void CategoryFactory::saveCategories()
{
  if (!m_Unreadable.isEmpty()) {
    // said once, not at every change
    if (!m_ToldUnreadable) {
      m_ToldUnreadable = true;
      reportError(tr("The categories can't be read from %1, so changes to them aren't "
                     "saved. Check that no other program has the file open, then restart "
                     "Mod Organizer.")
                      .arg(QDir::toNativeSeparators(m_Unreadable)));
    }
    return;
  }

  // MO2 Revamped: through a temporary file, so a failed write doesn't leave the
  // file empty or cut; names lose any '|' or line break that would split a line
  try {
    SafeWriteFile categoryFile(categoriesFilePath());
    for (const auto& category : m_Categories) {
      if (category.ID() == 0) {
        continue;
      }
      QByteArray line;
      line.append(QByteArray::number(category.ID()))
          .append("|")
          .append(cleanCategoryName(category.name()).toUtf8())
          .append("|")
          .append(QByteArray::number(category.parentID()))
          .append("\n");
      if (categoryFile->write(line) != line.size()) {
        reportError(tr("Failed to save custom categories"));
        return;
      }
    }
    categoryFile.commit();
  } catch (const std::exception&) {
    reportError(tr("Failed to save custom categories"));
    return;
  }

  try {
    SafeWriteFile nexusMapFile(nexusMappingFilePath());
    for (const auto& nexMap : m_NexusMap) {
      QByteArray line;
      line.append(QByteArray::number(nexMap.second.categoryID())).append("|");
      line.append(cleanCategoryName(nexMap.second.name()).toUtf8()).append("|");
      line.append(QByteArray::number(nexMap.second.ID())).append("\n");
      if (nexusMapFile->write(line) != line.size()) {
        reportError(tr("Failed to save nexus category mappings"));
        return;
      }
    }
    nexusMapFile.commit();
  } catch (const std::exception&) {
    reportError(tr("Failed to save nexus category mappings"));
    return;
  }

  emit categoriesSaved();
}

int CategoryFactory::addCategory(const QString& name,
                                 const std::vector<NexusCategory>& nexusCats,
                                 int parentID)
{
  int id = 1;
  while (m_IDMap.find(id) != m_IDMap.end()) {
    ++id;
  }
  addCategory(id, name, nexusCats, parentID);

  saveCategories();
  return id;
}

void CategoryFactory::addCategory(int id, const QString& name, int parentID)
{
  int index = static_cast<int>(m_Categories.size());
  m_Categories.push_back(Category(index, id, cleanCategoryName(name), parentID,
                                  std::vector<NexusCategory>()));
  m_IDMap[id] = index;
}

void CategoryFactory::addCategory(int id, const QString& name,
                                  const std::vector<NexusCategory>& nexusCats,
                                  int parentID)
{
  for (const auto& nexusCat : nexusCats) {
    m_NexusMap.insert_or_assign(nexusCat.ID(), nexusCat);
    m_NexusMap.at(nexusCat.ID()).setCategoryID(id);
  }
  int index = static_cast<int>(m_Categories.size());
  m_Categories.push_back(
      Category(index, id, cleanCategoryName(name), parentID, nexusCats));
  m_IDMap[id] = index;
}

void CategoryFactory::NexusNames::addLocal(const QString& name, int target)
{
  const auto key = name.trimmed().toCaseFolded();
  if (!key.isEmpty()) {
    local.insert(key, local.contains(key) ? -1 : target);
  }
}

void CategoryFactory::NexusNames::addNexus(const QString& name)
{
  ++counts[name.trimmed().toCaseFolded()];
}

int CategoryFactory::NexusNames::match(const QString& name) const
{
  const auto key = name.trimmed().toCaseFolded();
  if (counts.value(key) != 1) {
    return -1;
  }
  if (local.contains(key)) {
    return local.value(key);
  }

  // Nexus calls MO2's default UI category "User Interface". Never steal a
  // literal UI mapping if a game supplies both, or guess from a numeric ID.
  const auto ui = QStringLiteral("ui");
  if (key == QStringLiteral("user interface") && !counts.contains(ui)) {
    return local.value(ui, -1);
  }
  return -1;
}

void CategoryFactory::setNexusCategories(
    const std::vector<CategoryFactory::NexusCategory>& nexusCats, bool matchNames)
{
  std::map<int, NexusCategory> refreshed;
  std::set<int> repairedLegacyIDs;

  // Discard stale assignments produced by the old drag/drop path, which saved
  // the first character of a Nexus name and the second character's code point
  // as its ID. The actual Nexus category is unambiguous when its full name also
  // matches the assigned local category.
  for (const auto& existing : m_NexusMap) {
    const NexusCategory& legacy = existing.second;
    const QString legacyName    = legacy.name().trimmed();
    const int localCategoryID   = legacy.categoryID();
    if (localCategoryID <= 0 || !categoryExists(localCategoryID) ||
        legacyName.size() != 1 || existing.first <= 0 || existing.first > 0xFFFF) {
      continue;
    }

    const QChar secondCharacter(static_cast<ushort>(existing.first));
    if (!secondCharacter.isLetterOrNumber()) {
      continue;
    }

    const QString expectedPrefix = legacyName + secondCharacter;
    const QString localName      = getCategoryNameByID(localCategoryID).trimmed();
    int matchCount               = 0;
    for (const auto& candidate : nexusCats) {
      if (candidate.ID() != existing.first &&
          candidate.name().startsWith(expectedPrefix, Qt::CaseInsensitive) &&
          candidate.name().compare(localName, Qt::CaseInsensitive) == 0) {
        ++matchCount;
      }
    }
    if (matchCount == 1) {
      repairedLegacyIDs.insert(existing.first);
    }
  }

  NexusNames names;
  if (matchNames) {
    for (const auto& category : m_Categories) {
      if (category.ID() > 0) {
        names.addLocal(category.name(), category.ID());
      }
    }
    for (const auto& category : nexusCats) {
      names.addNexus(category.name());
    }
  }

  for (const auto& nexusCat : nexusCats) {
    NexusCategory current = nexusCat;
    const auto existing   = m_NexusMap.find(nexusCat.ID());
    if (existing != m_NexusMap.end() && existing->second.categoryID() > 0 &&
        categoryExists(existing->second.categoryID()) &&
        !repairedLegacyIDs.count(nexusCat.ID())) {
      current.setCategoryID(existing->second.categoryID());
    } else if (matchNames) {
      current.setCategoryID(names.match(nexusCat.name()));
    }
    refreshed.insert_or_assign(current.ID(), current);
  }

  // Keep assignments that are not present in the latest response. Nexus can
  // return an incomplete or empty list, and refreshing must not silently erase
  // a user's local-to-Nexus category mappings.
  for (const auto& existing : m_NexusMap) {
    if (existing.second.categoryID() > 0 &&
        refreshed.find(existing.first) == refreshed.end() &&
        repairedLegacyIDs.find(existing.first) == repairedLegacyIDs.end()) {
      refreshed.emplace(existing.first, existing.second);
    }
  }

  m_NexusMap = std::move(refreshed);
  saveCategories();
}

bool CategoryFactory::isNexusGameRootCategory(const QString& name, int nexusID,
                                              const QStringList& gameNames)
{
  if (nexusID <= 0) {
    return true;
  }

  const auto normalize = [](QString value) {
    value = value.toCaseFolded();
    value.remove(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]")));
    return value;
  };

  const QString normalizedName = normalize(name);
  if (normalizedName.isEmpty()) {
    return true;
  }

  for (const QString& gameName : gameNames) {
    const QString normalizedGameName = normalize(gameName);
    if (!normalizedGameName.isEmpty() && normalizedName == normalizedGameName) {
      return true;
    }
  }

  return false;
}

void CategoryFactory::refreshNexusCategories(CategoriesDialog* dialog)
{
  emit nexusCategoryRefresh(dialog);
}

void CategoryFactory::loadDefaultCategories()
{
  // the order here is relevant as it defines the order in which the
  // mods appear in the combo box
  addCategory(1, "Animations", 0);
  addCategory(52, "Poses", 1);
  addCategory(2, "Armour", 0);
  addCategory(53, "Power Armor", 2);
  addCategory(3, "Audio", 0);
  addCategory(38, "Music", 0);
  addCategory(39, "Voice", 0);
  addCategory(5, "Clothing", 0);
  addCategory(41, "Jewelry", 5);
  addCategory(42, "Backpacks", 5);
  addCategory(6, "Collectables", 0);
  addCategory(28, "Companions", 0);
  addCategory(7, "Creatures, Mounts, & Vehicles", 0);
  addCategory(8, "Factions", 0);
  addCategory(9, "Gameplay", 0);
  addCategory(27, "Combat", 9);
  addCategory(43, "Crafting", 9);
  addCategory(48, "Overhauls", 9);
  addCategory(49, "Perks", 9);
  addCategory(54, "Radio", 9);
  addCategory(55, "Shouts", 9);
  addCategory(22, "Skills & Levelling", 9);
  addCategory(58, "Weather & Lighting", 9);
  addCategory(44, "Equipment", 43);
  addCategory(45, "Home/Settlement", 43);
  addCategory(10, "Body, Face, & Hair", 0);
  // MO2 Revamped: its own number, upstream gave it Voice's (39)
  addCategory(59, "Tattoos", 10);
  addCategory(40, "Character Presets", 0);
  addCategory(11, "Items", 0);
  addCategory(32, "Mercantile", 0);
  addCategory(37, "Ammo", 11);
  addCategory(19, "Weapons", 11);
  addCategory(36, "Weapon & Armour Sets", 11);
  addCategory(23, "Player Homes", 0);
  addCategory(25, "Castles & Mansions", 23);
  addCategory(51, "Settlements", 23);
  addCategory(12, "Locations", 0);
  addCategory(4, "Cities", 12);
  addCategory(31, "Landscape Changes", 0);
  addCategory(29, "Environment", 0);
  addCategory(30, "Immersion", 0);
  addCategory(20, "Magic", 0);
  addCategory(21, "Models & Textures", 0);
  addCategory(33, "Modders resources", 0);
  addCategory(13, "NPCs", 0);
  addCategory(24, "Bugfixes", 0);
  addCategory(14, "Patches", 24);
  addCategory(35, "Utilities", 0);
  addCategory(26, "Cheats", 0);
  addCategory(15, "Quests", 0);
  addCategory(16, "Races & Classes", 0);
  addCategory(34, "Stealth", 0);
  addCategory(17, "UI", 0);
  addCategory(18, "Visuals", 0);
  addCategory(50, "Pip-Boy", 18);
  addCategory(46, "Shader Presets", 0);
  addCategory(47, "Miscellaneous", 0);
}

int CategoryFactory::getParentID(unsigned int index) const
{
  if (index >= m_Categories.size()) {
    throw MyException(tr("invalid category index: %1").arg(index));
  }

  return m_Categories[index].parentID();
}

bool CategoryFactory::categoryExists(int id) const
{
  return m_IDMap.find(id) != m_IDMap.end();
}

bool CategoryFactory::isDescendantOf(int id, int parentID) const
{
  // handles cycles
  std::set<int> seen;
  return isDescendantOfImpl(id, parentID, seen);
}

bool CategoryFactory::isDescendantOfImpl(int id, int parentID,
                                         std::set<int>& seen) const
{
  if (!seen.insert(id).second) {
    log::error("cycle in category: {}", id);
    return false;
  }

  std::map<int, unsigned int>::const_iterator iter = m_IDMap.find(id);

  if (iter != m_IDMap.end()) {
    unsigned int index = iter->second;
    if (m_Categories[index].parentID() == 0) {
      return false;
    } else if (m_Categories[index].parentID() == parentID) {
      return true;
    } else {
      return isDescendantOfImpl(m_Categories[index].parentID(), parentID, seen);
    }
  } else {
    log::warn(tr("{} is no valid category id"), id);
    return false;
  }
}

bool CategoryFactory::hasChildren(unsigned int index) const
{
  if (index >= m_Categories.size()) {
    throw MyException(tr("invalid category index: %1").arg(index));
  }

  return m_Categories[index].hasChildren();
}

QString CategoryFactory::getCategoryName(unsigned int index) const
{
  if (index >= m_Categories.size()) {
    throw MyException(tr("invalid category index: %1").arg(index));
  }

  return m_Categories[index].name();
}

QString CategoryFactory::getCategoryDisplayName(unsigned int index) const
{
  const QString name = getCategoryName(index);
  return m_Categories[index].ID() == 0 ? tr("None") : name;
}

QString CategoryFactory::getSpecialCategoryName(SpecialCategories type) const
{
  QString label;
  switch (type) {
  case Checked:
    label = QObject::tr("Active");
    break;
  case UpdateAvailable:
    label = QObject::tr("Update available");
    break;
  case HasCategory:
    label = QObject::tr("Has category");
    break;
  case Conflict:
    label = QObject::tr("Conflicted");
    break;
  case HasHiddenFiles:
    label = QObject::tr("Has hidden files");
    break;
  case Endorsed:
    label = QObject::tr("Endorsed");
    break;
  case Backup:
    label = QObject::tr("Has backup");
    break;
  case Managed:
    label = QObject::tr("Managed");
    break;
  case HasGameData:
    label = QObject::tr("Has valid game data");
    break;
  case HasNexusID:
    label = QObject::tr("Has Nexus ID");
    break;
  case Tracked:
    label = QObject::tr("Tracked on Nexus");
    break;
  default:
    return {};
  }
  return label;
}

QString CategoryFactory::getCategoryNameByID(int id) const
{
  auto itor = m_IDMap.find(id);

  if (itor == m_IDMap.end()) {
    return getSpecialCategoryName(static_cast<SpecialCategories>(id));
  } else {
    const auto index = itor->second;
    if (index >= m_Categories.size()) {
      return {};  // cov-exclude: m_IDMap only holds indexes of m_Categories
    }

    return m_Categories[index].name();
  }
}

int CategoryFactory::getCategoryID(unsigned int index) const
{
  if (index >= m_Categories.size()) {
    throw MyException(tr("invalid category index: %1").arg(index));
  }

  return m_Categories[index].ID();
}

int CategoryFactory::getCategoryIndex(int ID) const
{
  std::map<int, unsigned int>::const_iterator iter = m_IDMap.find(ID);
  if (iter == m_IDMap.end()) {
    throw MyException(tr("invalid category id: %1").arg(ID));
  }
  return iter->second;
}

int CategoryFactory::getCategoryID(const QString& name) const
{
  auto iter = std::find_if(m_Categories.begin(), m_Categories.end(),
                           [name](const Category& cat) -> bool {
                             return cat.name() == name;
                           });

  if (iter != m_Categories.end()) {
    return iter->ID();
  } else {
    return -1;
  }
}

unsigned int CategoryFactory::resolveNexusID(int nexusID) const
{
  auto result = m_NexusMap.find(nexusID);
  if (result != m_NexusMap.end()) {
    if (m_IDMap.count(result->second.categoryID())) {
      log::debug(tr("nexus category id {0} maps to internal {1}"), nexusID,
                 m_IDMap.at(result->second.categoryID()));
      return m_IDMap.at(result->second.categoryID());
    }
  }
  log::debug(tr("nexus category id {} not mapped"), nexusID);
  return 0U;
}
