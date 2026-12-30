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
#include <QSaveFile>
#include <algorithm>
#include <set>
#include <utility>

#include "nexusinterface.h"

using namespace MOBase;

// MO2 Revamped: categories.dat and nexuscatmap.dat are one entry per line with
// '|' between the fields, so a name can't hold either
QString CategoryFactory::cleanCategoryName(QString name)
{
  name.remove(QLatin1Char('|'));
  name.replace(QLatin1Char('\r'), QLatin1Char(' '));
  name.replace(QLatin1Char('\n'), QLatin1Char(' '));
  return name;
}

namespace
{
enum class Read
{
  Missing,
  Unreadable,
  Done
};

// MO2 Revamped: a file read whole, before anything is taken from it. Line by line, a
// read that failed (part of the file held by another program, a drive that stopped
// answering) gave empty lines for ever and MO2 hung
Read readWhole(const QString& path, QByteArray& content, bool stripBom = true)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return file.exists() ? Read::Unreadable : Read::Missing;
  }
  content = file.readAll();
  // Windows text editors can put a UTF-8 signature before the first ID.
  if (stripBom && content.startsWith("\xEF\xBB\xBF")) {
    content.remove(0, 3);
  }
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
  const bool needLoad   = categories != Read::Done;
  if (categories == Read::Unreadable) {
    unreadable(categoriesFilePath());
  }

  QByteArray mapContent;
  const Read mapping = readWhole(nexusMappingFilePath(), mapContent);
  if (mapping == Read::Unreadable) {
    unreadable(nexusMappingFilePath());
  }

  std::set<int> declared;
  if (!needLoad) {
    // Keep distinct entries that shared a number in an old list (for
    // example Voice and Tattoos). Never use a later row's ID as the repair.
    for (const auto& row : categoryContent.split('\n')) {
      const auto separators = row.count('|');
      if (separators == 2 || separators == 3) {
        declared.insert(row.left(row.indexOf('|')).toInt());
      }
    }
    int nextID = 1;
    QBuffer categoryFile(&categoryContent);
    categoryFile.open(QIODevice::ReadOnly);
    int lineNum = 0;
    while (!categoryFile.atEnd()) {
      QByteArray line = categoryFile.readLine();
      ++lineNum;
      QList<QByteArray> cells = line.split('|');
      if (cells.count() != 3 && cells.count() != 4) {
        log::error(tr("invalid category line {0}: {1} ({2} cells)"), lineNum,
                   line.constData(), cells.count());
        continue;
      }

      bool valid = false;
      int id     = cells[0].toInt(&valid);
      if (!valid || id <= 0) {
        // Zero belongs exclusively to the built-in "None" row.
        log::error(tr("invalid category line {0}: {1}"), lineNum, line.constData());
        continue;
      }
      const auto name = QString::fromUtf8(cells[1]);
      int parentID    = cells.last().trimmed().toInt(&valid);
      if (!valid || parentID < 0 || parentID == id ||
          (parentID > 0 && !declared.count(parentID))) {
        log::error(tr("invalid category line {0}: {1}"), lineNum, line.constData());
        parentID = 0;
      }
      std::vector<NexusCategory> nexusCats;
      if (cells.count() == 4 && !cells[2].isEmpty()) {
        for (const auto& value : cells[2].split(',')) {
          const int nexusID = value.toInt(&valid);
          if (!valid || nexusID <= 0) {
            log::error(tr("invalid category id {0}"), value.constData());
            continue;
          }
          nexusCats.emplace_back("Unknown", nexusID);
        }
      }

      if (categoryExists(id)) {
        const auto& original = m_Categories[getCategoryIndex(id)];
        if (original.name() == name && original.parentID() == parentID) {
          for (auto& nexus : nexusCats) {
            nexus.setCategoryID(id);
            m_NexusMap.insert_or_assign(nexus.ID(), nexus);
          }
          continue;
        }
        while (declared.count(nextID) || (nextID >= Checked && nextID <= Tracked)) {
          ++nextID;
        }
        log::warn("Duplicate category ID {} on line {}, using {}", id, lineNum, nextID);
        id = nextID++;
      }
      addCategory(id, name, nexusCats, parentID);
    }
  }

  // An old four-column list already has its mappings. An independent
  // mapping file may also exist without its local list.
  if (mapping == Read::Done) {
    QBuffer nexusMapFile(&mapContent);
    nexusMapFile.open(QIODevice::ReadOnly);
    int nexLineNum = 0;
    while (!nexusMapFile.atEnd()) {
      const auto nexLine  = nexusMapFile.readLine();
      const auto nexCells = nexLine.split('|');
      ++nexLineNum;
      if (nexCells.count() != 3) {
        log::error(tr("invalid nexus category line {0}: {1} ({2} cells)"), nexLineNum,
                   nexLine.constData(), nexCells.count());
        continue;
      }
      const auto nexName = QString::fromUtf8(nexCells[1]).trimmed();
      bool ok            = false;
      const int nexID    = nexCells[2].trimmed().toInt(&ok);
      if (!ok || nexID <= 0) {
        log::error(tr("invalid nexus ID {}"), nexCells[2].constData());
        continue;
      }
      const int catID = nexCells[0].trimmed().toInt(&ok);
      if (!ok) {
        log::error(tr("invalid category id {}"), nexCells[0].constData());
        continue;
      }
      // Retain a dangling mapping's name for manual linking. A new
      // category using the old number must not inherit that mapping.
      NexusCategory nexus(nexName, nexID);
      if (catID > 0 && declared.count(catID)) {
        nexus.setCategoryID(catID);
      }
      m_NexusMap.insert_or_assign(nexID, nexus);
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
  // Menus and the mod information tree both start at roots. Give a cyclic
  // component one stable root, keeping every branch leading into the cycle.
  // Iterating also bounds the stack for long user-created hierarchies.
  enum class Visit { Unseen, InPath, Done };
  std::vector<Visit> visited(m_Categories.size(), Visit::Unseen);
  std::vector<unsigned int> path;
  for (unsigned int start = 0; start < m_Categories.size(); ++start) {
    if (visited[start] == Visit::Done) {
      continue;
    }
    path.clear();
    unsigned int current = start;
    while (visited[current] == Visit::Unseen) {
      visited[current] = Visit::InPath;
      path.push_back(current);
      auto& category = m_Categories[current];
      const auto parent = m_IDMap.find(category.parentID());
      if (category.parentID() <= 0 || parent == m_IDMap.end()) {
        category.setParentID(0);
        break;
      }
      current = parent->second;
      if (visited[current] == Visit::InPath) {
        const auto first = std::find(path.begin(), path.end(), current);
        const auto root = *std::min_element(first, path.end(), [&](auto a, auto b) {
          return m_Categories[a].ID() < m_Categories[b].ID();
        });
        log::error("cycle in category: {}", m_Categories[root].ID());
        m_Categories[root].setParentID(0);
        break;
      }
    }
    for (const auto index : path) {
      visited[index] = Visit::Done;
    }
  }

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

void CategoryFactory::copyCatalog(const CategoryFactory& source)
{
  m_Categories = source.m_Categories;
  m_IDMap      = source.m_IDMap;
  m_NexusMap   = source.m_NexusMap;
}

void CategoryFactory::swapCatalog(CategoryFactory& other) noexcept
{
  m_Categories.swap(other.m_Categories);
  m_IDMap.swap(other.m_IDMap);
  m_NexusMap.swap(other.m_NexusMap);
}

bool CategoryFactory::saveCategories()
{
  return saveCatalog(*this);
}

bool CategoryFactory::saveCatalog(CategoryFactory& pending)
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
    return false;
  }
  // A failure message may dispatch events. Keep the active catalogue intact
  // until both files are in place, even while the message is on screen.
  if (!pending.writeCategories()) {
    return false;
  }
  if (&pending != this) {
    swapCatalog(pending);
  }
  emit categoriesSaved();
  return true;
}

bool CategoryFactory::writeCategories() const
{
  // Stage both files before replacing either. If the second replacement
  // fails, restore the previous local IDs so they still match the old map.
  const QString path = categoriesFilePath();
  QByteArray previous;
  const Read old = readWhole(path, previous, false);
  if (old == Read::Unreadable) {
    reportError(tr("Failed to save custom categories"));
    return false;
  }
  bool savingMap = false;
  try {
    SafeWriteFile categoryFile(path);
    QByteArray next;
    for (const auto& category : m_Categories) {
      if (category.ID() == 0) {
        continue;
      }
      next.append(QByteArray::number(category.ID()))
          .append("|")
          .append(cleanCategoryName(category.name()).toUtf8())
          .append("|")
          .append(QByteArray::number(category.parentID()))
          .append("\n");
    }
    if (categoryFile->write(next) != next.size() || !categoryFile->flush()) {
      reportError(tr("Failed to save custom categories"));
      return false;
    }

    savingMap = true;
    SafeWriteFile nexusMapFile(nexusMappingFilePath());
    for (const auto& nexMap : m_NexusMap) {
      QByteArray line;
      line.append(QByteArray::number(nexMap.second.categoryID())).append("|");
      line.append(cleanCategoryName(nexMap.second.name()).toUtf8()).append("|");
      line.append(QByteArray::number(nexMap.second.ID())).append("\n");
      if (nexusMapFile->write(line) != line.size()) {
        reportError(tr("Failed to save nexus category mappings"));
        return false;
      }
    }
    if (!nexusMapFile->flush()) {
      reportError(tr("Failed to save nexus category mappings"));
      return false;
    }

    savingMap = false;
    QSaveFile rollback(path);
    if (old == Read::Done && previous != next &&
        (!rollback.open(QIODevice::WriteOnly) ||
         rollback.write(previous) != previous.size() || !rollback.flush())) {
      reportError(tr("Failed to save custom categories"));
      return false;
    }
    categoryFile.commit();
    savingMap = true;
    try {
      nexusMapFile.commit();
    } catch (const std::exception&) {
      if (old == Read::Missing || previous != next) {
        QByteArray current;
        // Do not undo another writer's changes during the retry interval.
        if (readWhole(path, current, false) != Read::Done || current != next ||
            !(old == Read::Missing ? QFile::remove(path) : rollback.commit())) {
          log::error("Could not restore the previous categories in {}", path);
        }
      }
      throw;
    }
  } catch (const std::exception&) {
    reportError(savingMap ? tr("Failed to save nexus category mappings")
                          : tr("Failed to save custom categories"));
    return false;
  }
  return true;
}

int CategoryFactory::nextCategoryID(int id) const
{
  while (categoryExists(id) || (id >= Checked && id <= Tracked)) {
    ++id;
  }
  return id;
}

int CategoryFactory::addCategory(const QString& name,
                                 const std::vector<NexusCategory>& nexusCats,
                                 int parentID)
{
  CategoryFactory pending;
  pending.copyCatalog(*this);
  if (pending.m_Categories.empty()) {
    pending.reset();
  }
  const int id = pending.nextCategoryID();
  pending.addCategory(id, name, nexusCats, categoryExists(parentID) ? parentID : 0);
  pending.setParents();
  return saveCatalog(pending) ? id : -1;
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
    if (nexusCat.ID() <= 0) {
      continue;
    }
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

std::vector<CategoryFactory::NexusCategory>
CategoryFactory::uniqueNexusCategories(const std::vector<NexusCategory>& nexusCats)
{
  // Count an identical repeated response row once. A conflicting pair
  // cannot supply either a reliable name or a replacement for a manual link.
  std::vector<NexusCategory> candidates;
  std::map<int, QString> seen;
  std::set<int> conflicts;
  for (const auto& item : nexusCats) {
    const auto name = cleanCategoryName(item.name()).trimmed();
    if (item.ID() <= 0 || name.isEmpty()) {
      continue;
    }
    const auto [it, inserted] = seen.emplace(item.ID(), name);
    if (inserted) {
      candidates.emplace_back(name, item.ID());
      candidates.back().setCategoryID(item.categoryID());
    } else if (it->second.compare(name, Qt::CaseInsensitive) != 0) {
      conflicts.insert(item.ID());
    }
  }
  std::erase_if(candidates, [&](const auto& item) {
    return conflicts.contains(item.ID());
  });
  return candidates;
}

bool CategoryFactory::setNexusCategories(
    const std::vector<CategoryFactory::NexusCategory>& nexusCats, bool matchNames,
    bool createMissing)
{
  const auto candidates = uniqueNexusCategories(nexusCats);
  if (createMissing && candidates.empty()) {
    return false;
  }
  CategoryFactory pending;
  pending.copyCatalog(*this);
  pending.mergeNexusCategories(candidates, matchNames, createMissing);
  return saveCatalog(pending);
}

void CategoryFactory::mergeNexusCategories(
    const std::vector<CategoryFactory::NexusCategory>& candidates, bool matchNames,
    bool createMissing)
{
  if (m_Categories.empty()) {
    reset();
  }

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
    for (const auto& candidate : candidates) {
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
    for (const auto& category : candidates) {
      names.addNexus(category.name());
    }
  }

  int nextID = 1;
  for (const auto& nexusCat : candidates) {
    NexusCategory current = nexusCat;
    const auto existing   = m_NexusMap.find(nexusCat.ID());
    if (existing != m_NexusMap.end() && existing->second.categoryID() > 0 &&
        categoryExists(existing->second.categoryID()) &&
        !repairedLegacyIDs.count(nexusCat.ID())) {
      current.setCategoryID(existing->second.categoryID());
    } else if (matchNames) {
      const auto key = nexusCat.name().toCaseFolded();
      int target = names.match(nexusCat.name());
      const auto ui = QStringLiteral("ui");
      const bool ambiguousAlias =
          key == QStringLiteral("user interface") && !names.counts.contains(ui) &&
          names.local.contains(ui);
      if (createMissing && target < 0 && !ambiguousAlias && !names.local.contains(key) &&
          names.counts.value(key) == 1) {
        target = nextCategoryID(nextID);
        nextID = target + 1;
        addCategory(target, nexusCat.name(), 0);
      }
      current.setCategoryID(target);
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
  if (id == parentID) {
    return false;
  }
  std::set<int> seen;
  while (seen.insert(id).second) {
    const auto iter = m_IDMap.find(id);
    if (iter == m_IDMap.end()) {
      log::warn(tr("{} is no valid category id"), id);
      return false;
    }
    id = m_Categories[iter->second].parentID();
    if (id <= 0) {
      return false;
    }
    if (id == parentID) {
      return true;
    }
  }
  log::error("cycle in category: {}", id);
  return false;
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
  return uniqueCategoryID(name).value_or(-1);
}

std::optional<int> CategoryFactory::uniqueCategoryID(const QString& name) const
{
  int id = -1;
  for (const auto& category : m_Categories) {
    if (category.name() == name) {
      if (id >= 0) {
        return std::nullopt;
      }
      id = category.ID();
    }
  }
  return id;
}

unsigned int CategoryFactory::resolveNexusID(int nexusID) const
{
  auto result = m_NexusMap.find(nexusID);
  if (nexusID > 0 && result != m_NexusMap.end() && result->second.categoryID() > 0) {
    if (m_IDMap.count(result->second.categoryID())) {
      log::debug(tr("nexus category id {0} maps to internal {1}"), nexusID,
                 m_IDMap.at(result->second.categoryID()));
      return m_IDMap.at(result->second.categoryID());
    }
  }
  log::debug(tr("nexus category id {} not mapped"), nexusID);
  return 0U;
}
