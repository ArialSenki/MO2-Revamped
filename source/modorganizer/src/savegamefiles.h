#pragma once

#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <algorithm>
#include "../../revamped/safeinput.h"

// ISaveGame allows names relative to the directory passed to listSaves.
// Some plugins (Black & White 2) list both files and their containing folder.
// Act on the files once, never on a whole tree that may hold other saves.
struct SaveGameFiles
{
  QStringList files;
  QStringList folders;

  static bool within(const QDir& root, const QString& relative)
  {
    if (!Revamped::archivePath(relative)) {
      return false;
    }
    QDir dir(root);
    for (const QString& name : relative.split('/')) {
      const QFileInfo part(dir, name);
      if (part.isSymLink() || part.isJunction()) {
        return false;
      }
      dir.setPath(part.absoluteFilePath());
    }
    return true;
  }

  bool collect(const QDir& root, const QStringList& entries)
  {
    const auto count = files.size();
    for (const auto& entry : entries) {
      const auto path = QDir::cleanPath(root.absoluteFilePath(entry));
      const auto relative = root.relativeFilePath(path);
      if (entry.isEmpty() || !within(root, relative)) {
        return false;
      }
      if (QFileInfo(path).isDir()) {
        folders << path;
      } else {
        files << path;
      }
    }
    return files.size() > count;
  }

  void removeEmptyFolders()
  {
    std::sort(folders.begin(), folders.end(),
              [](const auto& a, const auto& b) { return a.size() > b.size(); });
    for (const auto& path : folders) {
      QDir().rmdir(path);
    }
  }
};
