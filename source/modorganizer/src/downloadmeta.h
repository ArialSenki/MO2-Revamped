#ifndef MODORGANIZER_DOWNLOADMETA_H
#define MODORGANIZER_DOWNLOADMETA_H

#include <QDateTime>
#include <QString>
#include <QVariantMap>

namespace DownloadLogic
{

// MO2 Revamped: what an archive's .meta holds and when the archive was made, read
// without touching anything shared, so a long list reads its .meta files on several
// threads at once (see readMeta() in downloadlogic.h)
struct MetaData
{
  bool removed = false, paused = false, uninstalled = false, installed = false;
  QString url, gameName, name, modName, description, version, newestVersion, repository,
      sourceList;
  int modID = 0, fileID = 0, category = 0, fileCategory = 0;
  QVariantMap userData;
  QDateTime created;
};

// a download's file and name, as the searches by archive path see them
struct ArchiveEntry
{
  QString outputFileName;
  QString fileName;
  bool readOnly = false;
};

}  // namespace DownloadLogic

#endif  // MODORGANIZER_DOWNLOADMETA_H
