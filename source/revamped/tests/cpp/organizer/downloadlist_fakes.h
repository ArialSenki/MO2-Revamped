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
#include <QStringList>

#include <functional>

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
  // how many of the next questions find the download gone, as the real one says it
  mutable int goneForState = 0;
  DownloadState getState(int index) const
  {
    if (goneForState > 0) {
      --goneForState;
      throw std::out_of_range("getState: no such download");
    }
    return downloads.at(index).state;
  }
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

  // ---- what downloadstab.cpp connects the list to: what was asked, in order
  QStringList asked;
  void refreshList() { asked << "refresh"; }

public slots:
  void queryInfo(int index) { note("description", index); }
  void queryInfoMd5(int index) { note("md5", index); }
  void visitOnNexus(int index) { note("nexus", index); }
  void openFile(int index) { note("open", index); }
  void openMetaFile(int index) { note("meta", index); }
  void openInDownloadsFolder(int index) { note("folder", index); }
  void removeDownload(int index, bool deleteFile)
  {
    note(deleteFile ? "delete" : "hide", index);
  }
  void restoreDownload(int index) { note("restore", index); }
  void cancelDownload(int index) { note("cancel", index); }
  void pauseDownload(int index) { note("pause", index); }
  void resumeDownload(int index) { note("resume", index); }

private:
  void note(const char* what, int index) { asked << QString("%1 %2").arg(what).arg(index); }

signals:
  void aboutToUpdate();
  void update(int row);
  void downloadDeleted(const QString& fileName);
};

class OrganizerCore : public QObject
{
  Q_OBJECT

public:
  DownloadManager* manager = nullptr;
  Settings* m_settings     = nullptr;

  DownloadManager* downloadManager() { return manager; }
  Settings& settings() { return *m_settings; }

  // ---- what downloadstab.cpp asks besides
  bool refusing = false;
  bool loggedIn = true;
  QObject* askedFrom = nullptr;
  std::vector<std::function<void()>> waiting;
  QStringList installs;

  bool refuseUserInstall() { return refusing; }
  void installDownload(int index) { installs << QString::number(index); }
  void installDownloads(const QStringList& names) { installs << names.join("+"); }
  void loggedInAction(QObject* parent, std::function<void()> f)
  {
    askedFrom = parent;
    if (loggedIn) {
      f();
    } else {
      waiting.push_back(std::move(f));
    }
  }
};
