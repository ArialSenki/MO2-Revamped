// MO2 Revamped: stand-ins for the download manager and the core that downloadlist.cpp shows
// (not shipped). coverage.ps1 force-includes this into every translation unit of
// downloadlist_test (moc runs on it: the manager has the signals the list listens to), and the
// include guards below keep the real headers out.
#pragma once

#define DOWNLOADMANAGER_H
#define ORGANIZERCORE_H

#include <modrepositoryfileinfo.h>

#include <QDateTime>
#include <QObject>
#include <QString>

#include <memory>
#include <tuple>
#include <vector>

class Settings;

class DownloadManager : public QObject
{
  Q_OBJECT

public:
  enum DownloadState
  {
    STATE_STARTED = 0,
    STATE_DOWNLOADING,
    STATE_CANCELING,
    STATE_PAUSING,
    STATE_CANCELED,
    STATE_PAUSED,
    STATE_ERROR,
    STATE_FETCHINGMODINFO,
    STATE_FETCHINGFILEINFO,
    STATE_FETCHINGMODINFO_MD5,
    STATE_NOFETCH,
    STATE_READY,
    STATE_INSTALLED,
    STATE_UNINSTALLED
  };

  struct Download
  {
    QString fileName;
    qint64 size = 0;
    DownloadState state = STATE_READY;
    QDateTime time;
    QString sourceList;
    QString error;
    // none: the information is incomplete
    std::shared_ptr<MOBase::ModRepositoryFileInfo> info;
    // only the view asks these (downloadlistview_test)
    bool hidden   = false;
    bool readOnly = false;
  };

  std::vector<Download> downloads;
  // game, mod and file of the links still asking Nexus
  std::vector<std::tuple<QString, int, int>> pending;

  int numTotalDownloads() const { return static_cast<int>(downloads.size()); }
  int numPendingDownloads() const { return static_cast<int>(pending.size()); }
  std::tuple<QString, int, int> getPendingDownload(int index) { return pending.at(index); }
  QString getFileName(int index) const { return downloads.at(index).fileName; }
  QString getDisplayName(int index) const { return "shown " + getFileName(index); }
  QString getArchivePath(int index) const { return "C:/dl/" + getFileName(index); }
  qint64 getFileSize(int index) const { return downloads.at(index).size; }
  QDateTime getFileTime(int index) const { return downloads.at(index).time; }
  DownloadState getState(int index) const { return downloads.at(index).state; }
  QString getLastError(int index) const { return downloads.at(index).error; }
  QString getSourceList(int index) const { return downloads.at(index).sourceList; }
  bool isInfoIncomplete(int index) const { return downloads.at(index).info == nullptr; }
  int getModID(int index) const
  {
    const auto& info = downloads.at(index).info;
    return info == nullptr ? 0 : info->modID;
  }
  QString getDisplayGameName(int index) const
  {
    const auto& info = downloads.at(index).info;
    return info == nullptr ? QString() : info->gameName;
  }
  const MOBase::ModRepositoryFileInfo* getFileInfo(int index) const
  {
    return downloads.at(index).info.get();
  }

  // ---- what downloadlistview.cpp asks besides
  QString outputDirectory = "C:/dl";
  bool showHidden         = false;
  // the removals it asked for
  std::vector<std::pair<QStringList, bool>> removals;
  std::vector<std::tuple<QString, int, int>> removedPending;

  QString getOutputDirectory() const { return outputDirectory; }
  bool showsHidden() const { return showHidden; }
  bool isHidden(int index) const { return downloads.at(index).hidden; }
  bool isReadOnly(int index) const { return downloads.at(index).readOnly; }
  QString getFilePath(int index) const { return getArchivePath(index); }
  std::pair<int, QString> getProgress(int) const { return {40, "40%"}; }
  int indexByArchive(const QString& path) const
  {
    for (int i = 0; i < numTotalDownloads(); ++i) {
      if (getArchivePath(i).compare(path, Qt::CaseInsensitive) == 0) {
        return i;
      }
    }
    return -1;
  }
  int indexByName(const QString& name) const { return indexByArchive("C:/dl/" + name); }
  void removePendingDownload(const std::tuple<QString, int, int>& which)
  {
    removedPending.push_back(which);
  }
  void removeDownloads(const QStringList& archives, bool deleteFile)
  {
    removals.push_back({archives, deleteFile});
  }

signals:
  void aboutToUpdate();
  void update(int row);
  void downloadDeleted(const QString& fileName);
};

class OrganizerCore
{
public:
  DownloadManager* manager = nullptr;
  Settings* m_settings     = nullptr;

  DownloadManager* downloadManager() { return manager; }
  Settings& settings() { return *m_settings; }
};
