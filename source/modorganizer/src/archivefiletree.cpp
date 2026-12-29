/*
Copyright (C) MO2 Team. All rights reserved.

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

// For QObject::tr:
#include "../../revamped/safeinput.h"
#include "archivebudget.h"
#include <QObject>
#include <stdexcept>

#include <optional>
#include <unordered_set>

#include "archivefiletree.h"

#include "log.h"

using namespace MOBase;

namespace
{
// MO2 Revamped: the parts of a path, without "." parts and empty ones (a
// leading slash); nothing when it climbs out of the folder it is written to:
// a ".." part, or a drive ("C:") first
std::optional<QStringList> pathSegments(const QString& path)
{
  QString p = path;
  p.replace(QLatin1Char('\\'), QLatin1Char('/'));
  QStringList segments;
  for (const QString& segment : p.split('/', Qt::SkipEmptyParts)) {
    if (segment == QLatin1String(".")) {
      continue;
    }
    if (segment == QLatin1String("..") ||
        (segments.isEmpty() && segment.size() >= 2 && segment[1] == ':')) {
      return std::nullopt;
    }
    segments.append(segment);
  }
  return segments;
}

// MO2 Revamped: a file's place in the mod's folder as it is written, from the
// name in the archive or the one an installer gave it. A path that would land
// elsewhere on the PC is not written. Characters Windows doesn't allow in names
// become "_" (a colon would write a stream of the file), and the spaces and
// dots Windows drops at the end of a name go: written through a \\?\ path they
// made folders the game and Explorer can't open
void addOutputPath(FileData* data, const QString& path)
{
  const auto segments = pathSegments(path);
  if (!segments || segments->isEmpty()) {
    log::warn("'{}' would be written outside the mod's folder; left out", path);
    return;
  }
  QStringList cleaned;
  for (QString segment : *segments) {
    for (QChar& c : segment) {
      if (c.unicode() < 32 || QStringLiteral("<>:\"|?*").contains(c)) {
        c = '_';
      }
    }
    while (segment.endsWith(' ') || segment.endsWith('.')) {
      segment.chop(1);
    }
    cleaned.append(segment.isEmpty() ? QStringLiteral("_") : segment);
  }
  data->addOutputFilePath(cleaned.join(QLatin1Char('\\')).toStdWString());
}
}  // namespace

/**
 * We use custom file entries to store the index.
 */
class ArchiveFileEntry : public virtual FileTreeEntry
{
public:
  /**
   * @brief Create a new entry.
   *
   * @param parent The tree containing this entry.
   * @param name The name of this entry.
   * @param index The index of the entry in the archive.
   */
  ArchiveFileEntry(std::shared_ptr<const IFileTree> parent, QString name, int index)
      : FileTreeEntry(parent, name), m_Index(index)
  {}

  virtual std::shared_ptr<FileTreeEntry> clone() const override
  {
    return std::make_shared<ArchiveFileEntry>(nullptr, name(), m_Index);
  }

  // No private since we are in an implementation file:
  const int m_Index;
};

/**
 *
 */
class ArchiveFileTreeImpl : public virtual ArchiveFileTree,
                            public virtual ArchiveFileEntry
{
public:
  using File = std::tuple<QStringList, bool, int>;

public
    :  // Public for make_shared (but not accessible by other since not exposed in .h):
  ArchiveFileTreeImpl(std::shared_ptr<const IFileTree> parent, QString name, int index,
                      std::vector<File> files)
      : FileTreeEntry(parent, name), ArchiveFileEntry(parent, name, index), IFileTree(),
        m_Files(std::move(files))
  {}

public:  // Override to avoid VS warnings:
  virtual std::shared_ptr<IFileTree> astree() override { return IFileTree::astree(); }

  virtual std::shared_ptr<const IFileTree> astree() const override
  {
    return IFileTree::astree();
  }

protected:
  virtual std::shared_ptr<FileTreeEntry> clone() const override
  {
    return IFileTree::clone();
  }

public:  // Overrides:
  /**
   *
   */
  static void mapToArchive(IFileTree const& tree, QString path,
                           std::vector<FileData*> const& data)
  {
    Revamped::ArchiveBudget budget;
    using Pending = std::pair<const IFileTree*, QString>;
    std::vector<Pending> pending{{&tree, path}};
    while (!pending.empty()) {
      auto [current, prefix] = std::move(pending.back());
      pending.pop_back();
      for (const auto& entry : *current) {
        const auto output = prefix + entry->name();
        if (!budget.admit(output) || !Revamped::archivePath(output))
          throw std::runtime_error("Invalid or oversized archive output");
        const auto& file = dynamic_cast<const ArchiveFileEntry&>(*entry);
        if (file.m_Index != -1)
          addOutputPath(data.at(file.m_Index), output);
        if (entry->isDir())
          pending.emplace_back(entry->astree().get(), output + "\\");
      }
    }
  }

  /**
   *
   */
  void mapToArchive(Archive& archive) const override
  {
    mapToArchive(*this, "", archive.getFileList());
  }

protected:
  /**
   * Overriding makeDirectory and makeFile to create file tree or file entry with index
   * -1.
   *
   */
  virtual std::shared_ptr<IFileTree>
  makeDirectory(std::shared_ptr<const IFileTree> parent, QString name) const override
  {
    return std::make_shared<ArchiveFileTreeImpl>(parent, name, -1, std::vector<File>{});
  }

  virtual std::shared_ptr<FileTreeEntry>
  makeFile(std::shared_ptr<const IFileTree> parent, QString name) const override
  {
    return std::make_shared<ArchiveFileEntry>(parent, name, -1);
  }

  virtual bool
  doPopulate(std::shared_ptr<const IFileTree> parent,
             std::vector<std::shared_ptr<FileTreeEntry>>& entries) const override
  {

    // Group folders as IFileTree looks them up. A leaf must never interrupt a
    // folder group, even if a ZIP also names a file like that folder.
    const auto isLeaf = [](const File& f) {
      return std::get<0>(f).size() == 1 && !std::get<1>(f);
    };
    std::sort(m_Files.begin(), m_Files.end(), [&](const File& a, const File& b) {
      if (isLeaf(a) != isLeaf(b)) return isLeaf(a);
      return FileNameComparator::compare(std::get<0>(a)[0], std::get<0>(b)[0]) < 0;
    });

    // We know that the files are sorted:
    QString currentName = "";
    int currentIndex    = -1;
    std::vector<File> currentFiles;
    for (auto& p : m_Files) {

      // At the start or if we have reset, just retrieve the current name:
      if (currentName == "") {
        currentName = std::get<0>(p)[0];
      }

      // If the name is different, we need to create a directory from what we have
      // accumulated:
      if (FileNameComparator::compare(currentName, std::get<0>(p)[0]) != 0) {

        // We may or may not have an index here, it depends on the type of archive (some
        // archives list intermediate non-empty folders, some don't):
        entries.push_back(std::make_shared<ArchiveFileTreeImpl>(
            parent, currentName, currentIndex, std::move(currentFiles)));

        currentFiles.clear();  // Back to a valid state.

        // Reset the index:
        currentIndex = -1;
      }

      // We can always override the current name:
      currentName = std::get<0>(p)[0];

      // If the current path contains only one components:
      if (std::get<0>(p).size() == 1) {

        // If it is not a directory, then it is a file in directly under this tree:
        if (!std::get<1>(p)) {
          entries.push_back(
              std::make_shared<ArchiveFileEntry>(parent, currentName, std::get<2>(p)));
          currentName = "";
        } else {
          // Otherwize, it is the actual "file" corresponding to the directory we are
          // listing, so we can retrieve the index here:
          currentIndex = std::get<2>(p);
        }
      } else {
        currentFiles.push_back(
            {QStringList(std::get<0>(p).begin() + 1, std::get<0>(p).end()),
             std::get<1>(p), std::get<2>(p)});
      }
    }

    if (currentName != "") {
      entries.push_back(std::make_shared<ArchiveFileTreeImpl>(
          parent, currentName, currentIndex, std::move(currentFiles)));
    }

    // Let the parent class sort the entries:
    return false;
  }

  virtual std::shared_ptr<IFileTree> doClone() const override
  {
    return std::make_shared<ArchiveFileTreeImpl>(nullptr, name(), m_Index, m_Files);
  }

private:
  mutable std::vector<File> m_Files;
};


std::shared_ptr<ArchiveFileTree> ArchiveFileTree::makeTree(Archive const& archive, const QString& prefix)
{
  auto const& data = archive.getFileList();

  Revamped::ArchiveBudget budget;
  if (data.size() > budget.entries) return nullptr;

  // Check metadata before allocating the tree or sorting path components.
  std::vector<QString> names;
  for (const auto* item : data) {
    const auto raw = item->getArchiveFilePath();
    if (raw.size() > size_t(budget.pathLength + 1)) return nullptr;
    QString name = QString::fromStdWString(raw);
    name.replace('\\', '/');
    if (item->isDirectory() && name.endsWith('/')) name.chop(1);
    if (!budget.admit(name) || !Revamped::archivePath(name)) return nullptr;
    if (!prefix.isEmpty()) name.prepend(prefix + '/');
    names.push_back(std::move(name));
  }
  std::vector<ArchiveFileTreeImpl::File> files;
  files.reserve(data.size());
  for (size_t i = 0; i < data.size(); ++i)
    files.emplace_back(names[i].split('/', Qt::KeepEmptyParts), data[i]->isDirectory(), int(i));

  auto tree = std::make_shared<ArchiveFileTreeImpl>(nullptr, "", -1, std::move(files));
  return tree;
}

void ArchiveFileTree::mapToArchive(
    Archive& archive, std::vector<std::shared_ptr<const FileTreeEntry>> const& entries,
    std::shared_ptr<const IFileTree> relativeTo)
{
  const auto& data = archive.getFileList();
  Revamped::ArchiveBudget budget;
  if (entries.size() > budget.entries)
    throw std::runtime_error("Too many wizard entries");
  // A wizard may request a preview twice, or select both a directory and
  // a file inside it. Opening the same output for writing twice fails. Use
  // entry identity so copies of one archive file at different paths survive.
  std::unordered_set<const FileTreeEntry*> selected;
  std::vector<std::shared_ptr<const FileTreeEntry>> pending;
  const auto enqueue = [&](const std::shared_ptr<const FileTreeEntry>& entry) {
    if (!entry)
      throw std::runtime_error("Invalid wizard entry");
    if (selected.insert(entry.get()).second) {
      if (pending.size() >= budget.remaining)
        throw std::runtime_error("Too many wizard entries");
      pending.push_back(entry);
    }
  };
  for (const auto& entry : entries)
    enqueue(entry);
  while (!pending.empty()) {
    const auto entry = pending.back();
    pending.pop_back();
    auto* aentry = dynamic_cast<const ArchiveFileEntry*>(entry.get());
    const auto path = entry->pathFrom(relativeTo);
    if (!aentry || path.isEmpty() || !budget.admit(path) || !Revamped::archivePath(path))
      throw std::runtime_error("Invalid or oversized wizard path");
    if (aentry->m_Index != -1)
      addOutputPath(data.at(aentry->m_Index), path);
    if (entry->isDir()) {
      const auto tree = entry->astree();
      for (const auto& child : *tree) {
        enqueue(child);
      }
    }
  }
}
