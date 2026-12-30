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

#ifndef CATEGORIES_H
#define CATEGORIES_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

class CategoriesDialog;

/**
 * @brief Manage the available mod categories
 * @warning member functions of this class currently use a wild mix of ids and indexes
 *to look up categories, optimized to where the request comes from. Therefore be very
 *careful which of the two you have available
 **/
class CategoryFactory : public QObject
{
  Q_OBJECT;

  friend class CategoriesDialog;

public:
  enum SpecialCategories
  {
    Checked = 10000,
    UpdateAvailable,
    HasCategory,
    Conflict,
    HasHiddenFiles,
    Endorsed,
    Backup,
    Managed,
    HasGameData,
    HasNexusID,
    Tracked
  };

public:
  struct NexusCategory
  {
    NexusCategory(const QString name, const int nexusID) : m_Name(name), m_ID(nexusID)
    {}

    friend bool operator==(const NexusCategory& LHS, const NexusCategory& RHS)
    {
      return LHS.ID() == RHS.ID();
    }

    friend bool operator==(const NexusCategory& LHS, const int RHS)
    {
      return LHS.ID() == RHS;
    }

    friend bool operator<(const NexusCategory& LHS, const NexusCategory& RHS)
    {
      return LHS.ID() < RHS.ID();
    }

    QString name() const { return m_Name; }
    int ID() const { return m_ID; }
    int categoryID() const { return m_CategoryID; }
    void setCategoryID(int categoryID) { m_CategoryID = categoryID; }

  private:
    QString m_Name;
    int m_ID;
    int m_CategoryID = -1;
  };

  struct Category
  {
    Category(int sortValue, int id, const QString name, int parentID,
             std::vector<NexusCategory> nexusCats)
        : m_SortValue(sortValue), m_ID(id), m_Name(name), m_HasChildren(false),
          m_ParentID(parentID), m_NexusCats(std::move(nexusCats))
    {}

    friend bool operator<(const Category& LHS, const Category& RHS)
    {
      return LHS.sortValue() < RHS.sortValue();
    }

    int sortValue() const { return m_SortValue; }
    int ID() const { return m_ID; }
    int parentID() const { return m_ParentID; }
    void setParentID(int id) { m_ParentID = id; }
    QString name() const { return m_Name; }
    void setName(const QString& name) { m_Name = name; }
    bool hasChildren() const { return m_HasChildren; }
    void setHasChildren(bool b) { m_HasChildren = b; }

  private:
    int m_SortValue;
    int m_ID;
    int m_ParentID;
    QString m_Name;
    std::vector<NexusCategory> m_NexusCats;
    bool m_HasChildren;
  };

public:
  /**
   * @brief reset the list of categories
   **/
  void reset();

  /**
   * @brief read categories from file
   */
  void loadCategories(const QString& game = {});
  bool migrateBundledCategories(const std::set<int>& inUse);

  bool categoriesReadable() const { return m_Unreadable.isEmpty(); }

  /**
   * @brief return true only after the categories and their Nexus mappings are saved
   **/
  bool saveCategories();

  // createMissing is for an explicit import, never a background refresh.
  bool setNexusCategories(const std::vector<CategoryFactory::NexusCategory>& nexusCats,
                          bool matchNames = true, bool createMissing = false);

  // The game catalogue is keyed by Nexus ID. Local IDs can differ on an
  // existing instance and must never be reassigned to an unrelated mod.
  bool syncNexusCategories(const std::vector<NexusCategory>& incoming,
                           const std::set<int>& inUse, bool automatic);
  static bool isDefaultAlias(int localID, const QString& localName, int parentID,
                             const QString& nexusName);

  static std::vector<NexusCategory>
  uniqueNexusCategories(const std::vector<NexusCategory>& nexusCats);

  static QString cleanCategoryName(QString name);

  /**
   * @brief identify invalid or game-root entries returned with Nexus categories
   */
  static bool isNexusGameRootCategory(const QString& name, int nexusID,
                                      const QStringList& gameNames);

  void refreshNexusCategories(CategoriesDialog* dialog);

  // Returns the persisted category ID or -1 on failure.
  int addCategory(const QString& name, const std::vector<NexusCategory>& nexusCats,
                  int parentID);

  /**
   * @brief retrieve the number of available categories
   *
   * @return unsigned int number of categories
   **/
  size_t numCategories() const { return m_Categories.size(); }

  /**
   * @brief get the id of the parent category
   *
   * @param index the index to look up
   * @return int id of the parent category
   **/
  int getParentID(unsigned int index) const;

  /**
   * @brief determine if a category exists (by id)
   *
   * @param id the id to check for existance
   * @return true if the category exists, false otherwise
   **/
  bool categoryExists(int id) const;

  /**
   * @brief test if a category is child of a second one
   * @param id       the presumed child id
   * @param parentID the parent id to test for
   * @return true if id is a child of parentID
   **/
  bool isDescendantOf(int id, int parentID) const;

  /**
   * @brief test if the specified category has child categories
   *
   * @param index index of the category to look up
   * @return bool true if the category has child categories
   **/
  bool hasChildren(unsigned int index) const;

  /**
   * @brief retrieve the name of a category
   *
   * @param index index of the category to look up
   * @return QString name of the category
   **/
  QString getCategoryName(unsigned int index) const;

  // MO2 Revamped: the name to show for a category: the same, except for the "None"
  // that stands for no category, which is in the interface's language
  QString getCategoryDisplayName(unsigned int index) const;
  QString getSpecialCategoryName(SpecialCategories type) const;
  QString getCategoryNameByID(int id) const;

  /**
   * @brief look up the id of a category by its index
   *
   * @param index index of the category to look up
   * @return int id of the category
   **/
  int getCategoryID(unsigned int index) const;

  /**
   * @brief return the unique ID, or -1 for a missing or ambiguous name
   * @note O(n)
   */
  int getCategoryID(const QString& name) const;

  // Plug-ins may create a missing category (-1), but must not change
  // either namesake or create another when the name is ambiguous (nullopt).
  std::optional<int> uniqueCategoryID(const QString& name) const;

  /**
   * @brief look up the index of a category by its id
   *
   * @param id index of the category to look up
   * @return unsigned int index of the category
   **/
  int getCategoryIndex(int ID) const;

  /**
   * @brief retrieve the index of a category by its nexus id
   *
   * @param nexusID nexus id of the category to look up
   * @return unsigned int index of the category or 0 if no category matches
   **/
  unsigned int resolveNexusID(int nexusID) const;

public:
  /**
   * @brief retrieve a reference to the singleton instance
   *
   * @return the reference to the singleton
   **/
  static CategoryFactory& instance();

  /**
   * @return path to the file that contains the categories list
   */
  static QString categoriesFilePath();

  /**
   * @return path to the file that contains the nexus category mappings
   */
  static QString nexusMappingFilePath();

signals:
  void nexusCategoryRefresh(CategoriesDialog*);
  void categoriesSaved();
  void modCategoriesChanged(const QString& modName);

private:
  explicit CategoryFactory();

  // The dialog indexes rows, the factory indexes category IDs. A duplicate
  // name on either side cannot be used to infer a mapping.
  struct NexusNames
  {
    struct Match
    {
      int target     = -1;
      bool canCreate = false;
      bool alias     = false;
    };

    void addLocal(const QString& name, int target);
    void addNexus(const QString& name);
    Match match(const QString& name) const;

    QHash<QString, int> local;
    QHash<QString, int> counts;
  };

  // Zero for a custom list. The last stock row has several historical IDs.
  int legacyTemplateLastID() const;

  // Only copy/swap the catalogue, never the object's signal connections or
  // the protection against overwriting a file that could not be read.
  void copyCatalog(const CategoryFactory& source);
  void swapCatalog(CategoryFactory& other) noexcept;
  bool saveCatalog(CategoryFactory& pending, bool background = false);
  bool writeCategories(bool background) const;
  void mergeNexusCategories(const std::vector<NexusCategory>& candidates,
                            bool matchNames, bool createMissing,
                            const std::set<int>* inUse = nullptr, bool automatic = false);
  void retireUnusedDefaults(const std::set<int>& inUse, int lastID);
  bool sameCatalog(const CategoryFactory& other) const;

  int nextCategoryID(int start = 1) const;
  void addCategory(int id, const QString& name,
                   const std::vector<NexusCategory>& nexusCats, int parentID);
  void addCategory(int id, const QString& name, int parentID);

  void setParents();

private:
  std::vector<Category> m_Categories;
  std::map<int, unsigned int> m_IDMap;
  std::map<int, NexusCategory> m_NexusMap;
  // MO2 Revamped: a file of the categories that is there and couldn't be read when
  // they were loaded: nothing is saved over it until they are loaded again
  QString m_BundledGame;
  QString m_Unreadable;
  // and whether the save refused because of it has been said
  bool m_ToldUnreadable = false;
};

#endif  // CATEGORIES_H
