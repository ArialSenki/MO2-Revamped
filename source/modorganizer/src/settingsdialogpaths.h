#ifndef SETTINGSDIALOGPATHS_H
#define SETTINGSDIALOGPATHS_H

#include "settings.h"
#include "settingsdialog.h"

class PathsSettingsTab : public SettingsTab
{
public:
  PathsSettingsTab(Settings& settings, SettingsDialog& dialog);
  void update();

  // checks the folders that changed: full paths, none inside another; shows
  // the problem and returns false so Settings stays open
  // Optionally return the effective paths that will move, for preflight
  // after confirmation and before any settings are committed.
  bool validate(QStringList* changedFolders = nullptr);

  // true if the base folder field differs from the stored base
  bool baseChanged();

private:
  void on_browseBaseDirBtn_clicked();
  void on_browseCacheDirBtn_clicked();
  void on_browseDownloadDirBtn_clicked();
  void on_browseGameDirBtn_clicked();
  void on_browseModDirBtn_clicked();
  void on_browseOverwriteDirBtn_clicked();
  void on_browseProfilesDirBtn_clicked();

  void on_baseDirEdit_editingFinished();
  void on_cacheDirEdit_editingFinished();
  void on_downloadDirEdit_editingFinished();
  void on_modDirEdit_editingFinished();
  void on_overwriteDirEdit_editingFinished();
  void on_profilesDirEdit_editingFinished();

  void normalizePath(QLineEdit* lineEdit);

  QDir m_gameDir;
};

#endif  // SETTINGSDIALOGPATHS_H
