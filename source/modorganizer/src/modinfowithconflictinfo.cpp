#include "modinfowithconflictinfo.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "utility.h"
#include <QDirIterator>
#include <filesystem>
#include <map>
#include <unordered_map>

#include "iplugingame.h"
#include "moddatachecker.h"
#include "organizercore.h"
#include "qdirfiletree.h"

using namespace MOBase;
using namespace MOShared;
namespace fs = std::filesystem;

namespace
{

// from MO2 a823d2a (#2148): conflicts between hidden files are ignored
bool isHiddenName(const std::wstring& name)
{
  return QString::fromStdWString(name).endsWith(ModInfo::s_HiddenExt,
                                                Qt::CaseInsensitive);
}

// whether the directory or one of its parents is hidden; results are cached
// per directory
bool isHiddenDirectory(const DirectoryEntry* dir,
                       std::map<const DirectoryEntry*, bool>& checkedDirs)
{
  if (dir == nullptr) {
    return false;
  }

  if (auto itor = checkedDirs.find(dir); itor != checkedDirs.end()) {
    return itor->second;
  }

  const bool hidden =
      isHiddenName(dir->getName()) || isHiddenDirectory(dir->getParent(), checkedDirs);

  checkedDirs.emplace(dir, hidden);
  return hidden;
}

}  // namespace

ModInfoWithConflictInfo::ModInfoWithConflictInfo(OrganizerCore& core)
    : ModInfo(core), m_FileTree([this]() {
        return QDirFileTree::makeTree(absolutePath());
      }),
      m_Valid([this]() {
        return doIsValid();
      }),
      m_Contents([this]() {
        return doGetContents();
      }),
      m_Conflicts([this]() {
        return doConflictCheck();
      })
{}

void ModInfoWithConflictInfo::clearCaches()
{
  m_Conflicts.invalidate();
}

std::vector<ModInfo::EFlag> ModInfoWithConflictInfo::getFlags() const
{
  std::vector<ModInfo::EFlag> result = std::vector<ModInfo::EFlag>();
  if (hasHiddenFiles()) {
    result.push_back(ModInfo::FLAG_HIDDEN_FILES);
  }
  return result;
}

std::vector<ModInfo::EConflictFlag> ModInfoWithConflictInfo::getConflictFlags() const
{
  std::vector<ModInfo::EConflictFlag> result;
  switch (isConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_CONFLICT_MIXED);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_CONFLICT_OVERWRITTEN);
  } break;
  case CONFLICT_REDUNDANT: {
    result.push_back(ModInfo::FLAG_CONFLICT_REDUNDANT);
  } break;
  default: { /* NOP */
  }
  }
  switch (isLooseArchiveConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE);
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN);
  } break;
  default: { /* NOP */
  }
  }
  switch (isArchiveConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN);
  } break;
  default: { /* NOP */
  }
  }
  return result;
}

ModInfoWithConflictInfo::Conflicts ModInfoWithConflictInfo::doConflictCheck() const
{
  Conflicts conflicts;

  bool providesAnything = false;
  bool hasHiddenFiles   = false;
  bool hasVisibleFiles  = false;

  std::vector<int> dataIDs;
  if (m_Core.directoryStructure()->originExists(L"data")) {
    dataIDs.push_back(m_Core.directoryStructure()->getOriginByName(L"data").getID());
  }
  for (const auto& origin : m_Core.managedGame()->secondaryDataDirectories().keys()) {
    if (m_Core.directoryStructure()->originExists(origin.toStdWString())) {
      dataIDs.push_back(
          m_Core.directoryStructure()->getOriginByName(origin.toStdWString()).getID());
    }
  }

  std::wstring name = ToWString(this->internalName());

  if (m_Core.directoryStructure()->originExists(name)) {
    FilesOrigin& origin = m_Core.directoryStructure()->getOriginByName(name);
    std::vector<FileEntryPtr> files = origin.getFiles();
    std::map<const DirectoryEntry*, bool> checkedDirs;

    // MO2 Revamped: the mod of each other origin, looked up once per origin,
    // not once per overlapping file (a name conversion and a locked map
    // lookup each, millions of them in a big list)
    std::unordered_map<int, unsigned int> indexOfOrigin;
    const auto modIndexOf = [&](int originID, FilesOrigin& other) {
      auto found = indexOfOrigin.find(originID);
      if (found == indexOfOrigin.end()) {
        found = indexOfOrigin
                    .emplace(originID, ModInfo::getIndex(ToQString(other.getName())))
                    .first;
      }
      return found->second;
    };

    // for all files in this origin
    for (FileEntryPtr file : files) {

      // from MO2 a823d2a (#2148): hidden files, or files in a hidden folder,
      // don't take part in conflicts
      if (isHiddenName(file->getName()) ||
          isHiddenDirectory(file->getParent(), checkedDirs)) {
        hasHiddenFiles = true;
        continue;
      }

      hasVisibleFiles   = true;
      auto alternatives = file->getAlternatives();
      if ((alternatives.size() == 0) ||
          std::find(dataIDs.begin(), dataIDs.end(), alternatives.back().originID()) !=
              dataIDs.end()) {
        // no alternatives -> no conflict
        providesAnything = true;
      } else {
        // Get the archive data for the current mod
        DataArchiveOrigin archiveData;
        if (file->getOrigin() == origin.getID())
          archiveData = file->getArchive();
        else {
          for (const auto& alt : alternatives) {
            if (alt.originID() == origin.getID()) {
              archiveData = alt.archive();
              break;
            }
          }
        }

        // If this is not the origin then determine the correct overwrite
        if (file->getOrigin() != origin.getID()) {
          FilesOrigin& altOrigin =
              m_Core.directoryStructure()->getOriginByID(file->getOrigin());
          unsigned int altIndex = modIndexOf(file->getOrigin(), altOrigin);
          if (altIndex == UINT_MAX) {
            // MO2 Revamped: not a mod (the game folder), nothing to list
          } else if (!file->isFromArchive()) {
            if (!archiveData.isValid())
              conflicts.m_OverwrittenList.insert(altIndex);
            else
              conflicts.m_ArchiveLooseOverwrittenList.insert(altIndex);
          } else {
            conflicts.m_ArchiveOverwrittenList.insert(altIndex);
          }
        } else {
          providesAnything = true;
        }

        // Sort out the alternatives
        for (const auto& altInfo : alternatives) {
          // MO2 Revamped: each alternative is tested, not the last one again
          // (always outside the game folder here), so the game's own files are
          // skipped; an origin that isn't a mod has no index to list
          if (!(std::find(dataIDs.begin(), dataIDs.end(), altInfo.originID()) !=
                dataIDs.end()) &&
              (altInfo.originID() != origin.getID())) {
            FilesOrigin& altOrigin =
                m_Core.directoryStructure()->getOriginByID(altInfo.originID());
            unsigned int altIndex = modIndexOf(altInfo.originID(), altOrigin);
            if (altIndex == UINT_MAX) {
              continue;
            }
            if (!altInfo.isFromArchive()) {
              if (!archiveData.isValid()) {
                if (origin.getPriority() > altOrigin.getPriority()) {
                  conflicts.m_OverwriteList.insert(altIndex);
                } else {
                  conflicts.m_OverwrittenList.insert(altIndex);
                }
              } else {
                conflicts.m_ArchiveLooseOverwrittenList.insert(altIndex);
              }
            } else {
              if (!archiveData.isValid()) {
                conflicts.m_ArchiveLooseOverwriteList.insert(altIndex);
              } else {
                if (archiveData.order() > altInfo.archive().order()) {
                  conflicts.m_ArchiveOverwriteList.insert(altIndex);
                } else if (archiveData.order() < altInfo.archive().order()) {
                  conflicts.m_ArchiveOverwrittenList.insert(altIndex);
                }
              }
            }
          }
        }
      }
    }

    if (files.size() != 0) {
      if (hasVisibleFiles && !providesAnything)
        conflicts.m_CurrentConflictState = CONFLICT_REDUNDANT;
      else if (!conflicts.m_OverwriteList.empty() &&
               !conflicts.m_OverwrittenList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_MIXED;
      else if (!conflicts.m_OverwriteList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_OVERWRITE;
      else if (!conflicts.m_OverwrittenList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_OVERWRITTEN;

      if (!conflicts.m_ArchiveOverwriteList.empty() &&
          !conflicts.m_ArchiveOverwrittenList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_MIXED;
      else if (!conflicts.m_ArchiveOverwriteList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_OVERWRITE;
      else if (!conflicts.m_ArchiveOverwrittenList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_OVERWRITTEN;

      if (!conflicts.m_ArchiveLooseOverwrittenList.empty() &&
          !conflicts.m_ArchiveLooseOverwriteList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_MIXED;
      else if (!conflicts.m_ArchiveLooseOverwrittenList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_OVERWRITTEN;
      else if (!conflicts.m_ArchiveLooseOverwriteList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_OVERWRITE;

      conflicts.m_HasHiddenFiles = hasHiddenFiles;
    }
  }

  std::set<unsigned int> others;
  for (const auto* list :
       {&conflicts.m_OverwriteList, &conflicts.m_OverwrittenList,
        &conflicts.m_ArchiveOverwriteList, &conflicts.m_ArchiveOverwrittenList,
        &conflicts.m_ArchiveLooseOverwriteList, &conflicts.m_ArchiveLooseOverwrittenList}) {
    others.insert(list->begin(), list->end());
  }
  conflicts.m_ConflictingModCount = others.size();

  return conflicts;
}

ModInfoWithConflictInfo::EConflictType ModInfoWithConflictInfo::isConflicted() const
{
  return m_Conflicts.value().m_CurrentConflictState;
}

ModInfoWithConflictInfo::EConflictType
ModInfoWithConflictInfo::isArchiveConflicted() const
{
  return m_Conflicts.value().m_ArchiveConflictState;
}

ModInfoWithConflictInfo::EConflictType
ModInfoWithConflictInfo::isLooseArchiveConflicted() const
{
  return m_Conflicts.value().m_ArchiveConflictLooseState;
}

bool ModInfoWithConflictInfo::hasHiddenFilesOnDisk() const
{
  QDirIterator it(absolutePath(),
                  QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden |
                      QDir::System,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    if (isHiddenName(it.fileName().toStdWString())) {
      return true;
    }
  }
  return false;
}

bool ModInfoWithConflictInfo::hasHiddenFiles() const
{
  return m_Conflicts.value().m_HasHiddenFiles;
}

void ModInfoWithConflictInfo::diskContentModified()
{
  m_FileTree.invalidate();
  m_Valid.invalidate();
  m_Contents.invalidate();
}

void ModInfoWithConflictInfo::prefetch()
{
  // Populating the tree to 1-depth (IFileTree is lazy, so size() forces the
  // tree to populate the first level):
  fileTree()->size();
}

bool ModInfoWithConflictInfo::doIsValid() const
{
  auto mdc = m_Core.gameFeatures().gameFeature<ModDataChecker>();

  if (mdc) {
    auto qdirfiletree = fileTree();
    return mdc->dataLooksValid(qdirfiletree) == ModDataChecker::CheckReturn::VALID;
  }

  return true;
}

std::shared_ptr<const IFileTree> ModInfoWithConflictInfo::fileTree() const
{
  return m_FileTree.value();
}

bool ModInfoWithConflictInfo::isValid() const
{
  return m_Valid.value();
}

const std::set<int>& ModInfoWithConflictInfo::getContents() const
{
  return m_Contents.value();
}

bool ModInfoWithConflictInfo::hasContent(int content) const
{
  auto& contents = m_Contents.value();
  return std::find(std::begin(contents), std::end(contents), content) !=
         std::end(contents);
}
