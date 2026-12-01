/*
 * Copyright (C) 2013 Sebastian Herbord. All rights reserved.
 *
 * This file is part of the basic diagnosis plugin for Mod Organizer
 *
 * This plugin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This plugin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this plugin.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "diagnosebasic.h"

#include "ifiletree.h"
#include "iplugingame.h"
#include <report.h>
#include <utility.h>
#include <imodlist.h>
#include <ipluginlist.h>
#include <imodinterface.h>
#include <gameplugins.h>
#include <igamefeatures.h>

#include <QtPlugin>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QDebug>
#include <QCoreApplication>
#include <QScrollBar>
#include <QDateTime>
#include <QProgressDialog>
#include <QLabel>
#include <QPushButton>
#include <QApplication>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QTextDocument>

#include "fluentcontentdialog.h"

#include <regex>
#include <functional>
#include <vector>
#include <algorithm>

#pragma warning( push, 2 )
#include <boost/assign.hpp>
#include <boost/graph/graph_traits.hpp>
#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/topological_sort.hpp>
#include <boost/graph/connected_components.hpp>
#pragma warning( pop )


using namespace MOBase;

const QRegularExpression DiagnoseBasic::RE_LOG_FILE(".*[.]log[0-9]*$");

DiagnoseBasic::DiagnoseBasic()
  : m_MOInfo(nullptr)
{
}

bool DiagnoseBasic::init(IOrganizer *moInfo)
{
  m_MOInfo = moInfo;

  m_MOInfo->modList()->onModStateChanged([&] (const std::map<QString, IModList::ModStates>& mods) {
                                           if (mods.contains("Overwrite")) invalidate();
                                         });
  m_MOInfo->modList()->onModMoved([&] (const QString&, int, int) {
                                         // invalidates only the assetOrder check but there is currently no way to recheck individual
                                         // checks
                                         invalidate();
                                      });
  m_MOInfo->pluginList()->onPluginMoved([&] (const QString&, int, int) {
                                         invalidate();
                                      });
  m_MOInfo->pluginList()->onRefreshed([&] () { invalidate(); });
  m_MOInfo->pluginList()->onPluginStateChanged([&] (auto const& ) {
    invalidate();
  });
  m_MOInfo->onAboutToRun([&] (const QString &executable) { return fileAttributes(executable); });

  return true;
}

QString DiagnoseBasic::name() const
{
  return "Basic diagnosis plugin";
}

// MO2 Revamped: Settings > Plugins lists it in the interface's language; name()
// stays as it is, MO2 saves the plugin's settings under it
QString DiagnoseBasic::localizedName() const
{
  return tr("Basic diagnosis plugin");
}

QString DiagnoseBasic::author() const
{
  return "Tannin";
}

QString DiagnoseBasic::description() const
{
  return tr("Checks for problems unrelated to other plugins");
}

VersionInfo DiagnoseBasic::version() const
{
  return VersionInfo(1, 1, 3, VersionInfo::RELEASE_FINAL);
}

bool DiagnoseBasic::isActive() const
{
  return true;
}

QList<PluginSetting> DiagnoseBasic::settings() const
{
  return QList<PluginSetting>()
      << PluginSetting("check_errorlog", tr("Warn when an error occurred last time an application was run"), true)
      << PluginSetting("check_overwrite", tr("Warn when there are files in the overwrite directory"), true)
      << PluginSetting("check_font", tr("Warn when the font configuration refers to files that aren't installed"), true)
      << PluginSetting("check_conflict", tr("Warn when mods are installed that conflict with MO functionality"), true)
      << PluginSetting("check_missingmasters", tr("Warn when there are esps with missing masters"), true)
      << PluginSetting("check_alternategames", tr("Warn when an installed mod came from an alternative game source"), false)
      << PluginSetting("check_fileattributes", tr("Warn when files have unwanted attributes"), false)
      << PluginSetting("ow_ignore_empty", tr("Ignore empty directories when checking overwrite directory"), false)
      << PluginSetting("ow_ignore_log", tr("Ignore .log files and empty directories when checking overwrite directory"), false)
     ;
}


bool DiagnoseBasic::errorReported() const
{
  QDir dir(qApp->property("dataPath").toString() + "/logs");
  QFileInfoList files = dir.entryInfoList(QStringList("ModOrganizer_??_??_??_??_??.log"),
                                          QDir::Files, QDir::Name | QDir::Reversed);

  if (files.count() > 0) {
    QString logFile = files.at(0).absoluteFilePath();
    QFile file(logFile);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      char buffer[1024];
      int line = 0;
      qint64 lineLengths[NUM_CONTEXT_ROWS];
      for (int i = 0; i < NUM_CONTEXT_ROWS; ++i) {
        lineLengths[i] = 0;
      }
      while (!file.atEnd()) {
        // MO2 Revamped: a read that failed left the buffer as it was (or never
        // filled) and went on to the next line
        const qint64 length = file.readLine(buffer, 1024);
        if (length < 0) {
          break;
        }
        lineLengths[line % NUM_CONTEXT_ROWS] = length + 1;
        if (strncmp(buffer, "ERROR", 5) == 0) {
          qint64 sumChars = 0;
          for (int i = 0; i < NUM_CONTEXT_ROWS; ++i) {
            sumChars += lineLengths[i];
          }
          file.seek(file.pos() - sumChars);
          m_ErrorMessage = "";
          for (int i = 0; i < 2 * NUM_CONTEXT_ROWS; ++i) {
            file.readLine(buffer, 1024);
            QString lineString = QString::fromUtf8(buffer);
            if (lineString.startsWith("ERROR")) {
              m_ErrorMessage += "<b>" + lineString + "</b>";
            } else {
              m_ErrorMessage += lineString;
            }
          }
          return true;
        }

        // prevent this function from taking forever
        if (line++ >= 50000) {
          break;
        }
      }
    }
  }

  return false;
}

bool DiagnoseBasic::checkEmpty(QString const &path) const
{
  QDir dir(path);
  dir.setFilter(QDir::Files | QDir::Hidden | QDir::System);

  //Search files first
  for (auto const &file : dir.entryList()) {
    if (!m_MOInfo->pluginSetting(name(), "ow_ignore_log").toBool()
        || !RE_LOG_FILE.match(file).hasMatch()) {
      return false;
    }
  }

  //Then directories
  dir.setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
  for (QFileInfo const &subdir : dir.entryInfoList()) {
    if (!checkEmpty(subdir.absoluteFilePath())) {
      return false;
    }
  }

  return true;
}

bool DiagnoseBasic::overwriteFiles() const
{
  //QString dirname(qApp->property("dataPath").toString() + "/overwrite");
  QString dirname(m_MOInfo->overwritePath());
  if (m_MOInfo->pluginSetting(name(), "ow_ignore_empty").toBool() ||
      m_MOInfo->pluginSetting(name(), "ow_ignore_log").toBool()) {
    return !checkEmpty(dirname);
  }
  QDir dir(dirname);
  return dir.count() != 2; // account for . and ..
}

bool DiagnoseBasic::nitpickInstalled() const
{
  QString path = m_MOInfo->resolvePath("skse/plugins/nitpick.dll");

  return !path.isEmpty();
}


/// unused code to remove duplicates from a vector
template<typename T>
void makeUnique(std::vector<T> &vector)
{
  std::set<T> done;

  auto read = vector.begin();
  auto write = vector.begin();

  for (; read != vector.end(); ++read) {
    if (done.insert(*read).second) {
      *write = *read;
      ++write;
    }
  }

  vector.erase(write, vector.end());
}


bool DiagnoseBasic::missingMasters() const
{
  // no plugin files in this game (Cyberpunk, Baldur's Gate 3, Elden Ring...):
  // nothing to look for, and the search walks every file of every mod (MO2 Revamped)
  if (m_MOInfo->gameFeatures()->gameFeature<GamePlugins>() == nullptr) {
    return false;
  }

  std::set<QString> enabledPlugins;

  QStringList esps = m_MOInfo->findFiles("",
      [] (const QString &fileName) -> bool { return fileName.endsWith(".esp", FileNameComparator::CaseSensitivity)
                                                  || fileName.endsWith(".esm", FileNameComparator::CaseSensitivity)
                                                  || fileName.endsWith(".esl", FileNameComparator::CaseSensitivity); });
  // gather enabled masters first
  for (const QString &esp : esps) {
    QString baseName = QFileInfo(esp).fileName();
    if (m_MOInfo->pluginList()->state(baseName) == IPluginList::STATE_ACTIVE) {
      enabledPlugins.insert(baseName.toLower());
    }
  }

  m_MissingMasters.clear();
  m_PluginChildren.clear();
  // for each required master in each esp, test if it's in the list of enabled masters.
  for (const QString &esp : esps) {
    QString baseName = QFileInfo(esp).fileName();
    if (m_MOInfo->pluginList()->state(baseName) == IPluginList::STATE_ACTIVE) {
      for (const QString master : m_MOInfo->pluginList()->masters(baseName)) {
        if (enabledPlugins.find(master.toLower()) == enabledPlugins.end()) {
          m_MissingMasters.insert(master);
		  m_PluginChildren[master].insert(baseName);
        }
      }
    }
  }
  return !m_MissingMasters.empty();
}

bool DiagnoseBasic::alternateGame() const
{
  QStringList mods = m_MOInfo->modList()->allMods();
  for (QString mod : mods) {
    if (m_MOInfo->modList()->state(mod) & MOBase::IModList::STATE_ALTERNATE &&
        m_MOInfo->modList()->state(mod) & MOBase::IModList::STATE_ACTIVE) return true;
  }
  return false;
}

bool DiagnoseBasic::invalidFontConfig() const
{
  if ((m_MOInfo->managedGame()->gameName() != "Skyrim") && (m_MOInfo->managedGame()->gameShortName() != "SkyrimSE"))  {
    // this check is only for skyrim
    return false;
  }

  // files from skyrim_interface.bsa
  // MO2 Revamped: from MO2 13143db
  static std::vector<QString> defaultFonts = boost::assign::list_of("interface\\fonts_console.swf")
                                                                   ("interface\\fonts_en.swf")
                                                                   ("interface\\fonts_cclub.swf");

  QString configPath = m_MOInfo->resolvePath("interface/fontconfig.txt");
  if (configPath.isEmpty()) {
    return false;
  }
  QFile config(configPath);
  if (!config.open(QIODevice::ReadOnly | QIODevice::Text)) {
    qDebug("failed to open %s", qUtf8Printable(configPath));
    return false;
  }

  // MO2 Revamped: read whole; line by line, a read that failed (part of the file held
  // by another program) gave empty lines for ever and MO2 hung
  QByteArray content = config.readAll();
  if (config.error() != QFileDevice::NoError) {
    qDebug("failed to read %s", qUtf8Printable(configPath));
    return false;
  }
  QBuffer lines(&content);
  lines.open(QIODevice::ReadOnly);

  std::regex exp("^fontlib \"([^\"]*)\"$");
  while (!lines.atEnd()) {
    QByteArray row = lines.readLine();
    std::cmatch match;
    if (std::regex_search(row.constData(), match, exp)) {
      std::string temp = match[1];
      QString path(temp.c_str());
      bool isDefault = false;
      for (const QString &def : defaultFonts) {
        if (QString::compare(def, path, FileNameComparator::CaseSensitivity) == 0) {
          isDefault = true;
          break;
        }
      }

      if (!isDefault && m_MOInfo->resolvePath(path).isEmpty()) {
        return true;
      }
    }
  }
  return false;
}

static bool checkFileAttributes(const QString &path)
{
  WCHAR w_path[32767];
  memset(w_path, 0, sizeof(w_path));
  path.toWCharArray(w_path);

  DWORD attrs = GetFileAttributes(w_path);
  if (attrs != INVALID_FILE_ATTRIBUTES) {
    if (!(attrs & FILE_ATTRIBUTE_ARCHIVE)
        && !(attrs & FILE_ATTRIBUTE_NORMAL)
        &&  (attrs & ~(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_ARCHIVE))) {
      QString debug;
      debug += QString("%1 ").arg(attrs, 8, 16, QLatin1Char('0'));

      // A C D H I O P R S U V X Z
      debug += (attrs & FILE_ATTRIBUTE_DIRECTORY) ? "D" : " ";
      debug += (attrs & FILE_ATTRIBUTE_ARCHIVE) ? "A" : " ";
      debug += (attrs & FILE_ATTRIBUTE_READONLY) ? "R" : " ";
      debug += (attrs & FILE_ATTRIBUTE_SYSTEM) ? "S" : " ";
      debug += (attrs & FILE_ATTRIBUTE_HIDDEN) ? "H" : " ";
      debug += (attrs & FILE_ATTRIBUTE_OFFLINE) ? "O" : " ";
      debug += (attrs & FILE_ATTRIBUTE_NOT_CONTENT_INDEXED) ? "I" : " ";
      debug += (attrs & FILE_ATTRIBUTE_NO_SCRUB_DATA) ? "X" : " ";
      debug += (attrs & FILE_ATTRIBUTE_INTEGRITY_STREAM) ? "V" : " ";
      debug += (attrs & FILE_ATTRIBUTE_PINNED) ? "P" : " ";
      debug += (attrs & FILE_ATTRIBUTE_UNPINNED) ? "U" : " ";
      debug += (attrs & FILE_ATTRIBUTE_COMPRESSED) ? "C" : " ";
      debug += (attrs & FILE_ATTRIBUTE_SPARSE_FILE) ? "Z" : " ";

      debug += QString(" %1").arg(path);

      qDebug() << debug;

      return true;
    }
  } else {
    DWORD error = ::GetLastError();
    qWarning(qUtf8Printable(QString("Unable to get file attributes for %1 (error %2)").arg(w_path).arg(error)));
  }
  return false;
}

static bool fixFileAttributes(const QString &path)
{
  bool success = true;

  WCHAR w_path[32767];
  memset(w_path, 0, sizeof(w_path));
  path.toWCharArray(w_path);

  DWORD attrs = GetFileAttributes(w_path);
  if (attrs != INVALID_FILE_ATTRIBUTES) {
    // Clear all the attributes possible, except ARCHIVE, with SetFileAttributes
    if (!SetFileAttributes(w_path, attrs & FILE_ATTRIBUTE_ARCHIVE ? FILE_ATTRIBUTE_ARCHIVE : 0)) {
      DWORD error = GetLastError();
      qWarning(qUtf8Printable(QString("Unable to set file attributes for %1 (error %2)").arg(path).arg(error)));
      success = false;
    }

    // Compression requires DeviceIoControl
    if (attrs & FILE_ATTRIBUTE_COMPRESSED) {
      HANDLE hndl = CreateFile(w_path,
                               GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL,
                               OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL,
                               NULL);
      if (hndl != INVALID_HANDLE_VALUE) {
        USHORT compressionSetting = COMPRESSION_FORMAT_NONE;
        DWORD bytesReturned = 0;
        if (!DeviceIoControl(hndl,
                             FSCTL_SET_COMPRESSION,
                             &compressionSetting,
                             sizeof(compressionSetting),
                             NULL,
                             0,
                             &bytesReturned,
                             NULL)) {
          DWORD error = GetLastError();
          qWarning(qUtf8Printable(QString("Unable to disable compression for file %1 (error %2)").arg(path).arg(error)));
          success = false;
        }
        CloseHandle(hndl);
      } else {
        DWORD error = GetLastError();
        qWarning(qUtf8Printable(QString("Unable to open file %1 (error %2)").arg(path).arg(error)));
        success = false;
      }
    }

    // Sparseness requires DeviceIoControl
    if (attrs & FILE_ATTRIBUTE_SPARSE_FILE) {
      HANDLE hndl = CreateFile(w_path,
                               GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL,
                               OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL,
                               NULL);
      if (hndl != INVALID_HANDLE_VALUE) {
        FILE_SET_SPARSE_BUFFER setting = { FALSE };
        DWORD bytesReturned = 0;
        if (!DeviceIoControl(hndl,
                             FSCTL_SET_SPARSE,
                             &setting,
                             sizeof(setting),
                             NULL,
                             0,
                             &bytesReturned,
                             NULL)) {
          DWORD error = GetLastError();
          qWarning(qUtf8Printable(QString("Unable to disable sparseness for file %1 (error %2)").arg(path).arg(error)));
          success = false;
        }
        CloseHandle(hndl);
      } else {
        DWORD error = GetLastError();
        qWarning(qUtf8Printable(QString("Unable to open file %1 (error %2)").arg(path).arg(error)));
        success = false;
      }
    }

    // As a last ditch effort, set the archive flag
    if (!success) {
      attrs = GetFileAttributes(w_path);
      if (attrs != INVALID_FILE_ATTRIBUTES) {
        if (!SetFileAttributes(w_path, attrs | FILE_ATTRIBUTE_ARCHIVE)) {
          DWORD error = GetLastError();
          qWarning(qUtf8Printable(QString("Unable to set file attributes for %1 (error %2)").arg(path).arg(error)));
        } else {
          success = true;
        }
      } else {
        DWORD error = GetLastError();
        qWarning(qUtf8Printable(QString("Unable to get file attributes for %1 (error %2)").arg(path).arg(error)));
      }
    }

  } else {
    DWORD error = GetLastError();
    qWarning(qUtf8Printable(QString("Unable to get file attributes for %1 (error %2)").arg(path).arg(error)));
    success = false;
  }

  return success;
}

bool DiagnoseBasic::fileAttributes(const QString &executable) const
{
  if (!m_MOInfo->pluginSetting(name(), "check_fileattributes").toBool())
    return true;

  QStringList filesToFix;
  QStringList directoriesToSearch;

  // Search the game directory for problems
  directoriesToSearch << m_MOInfo->managedGame()->dataDirectory().absolutePath();

  // Find the active mods to search them too
  for (QString mod : m_MOInfo->modList()->allMods()) {
    if (m_MOInfo->modList()->state(mod) & MOBase::IModList::STATE_ACTIVE) {
      directoriesToSearch << m_MOInfo->modList()->getMod(mod)->absolutePath();
    }
  }

  // Find the subdirectories of all the directories
  for (int i = 0; i < directoriesToSearch.length(); i++) {
    for (QString dir : QDir(directoriesToSearch[i]).entryList(QDir::Hidden|QDir::AllDirs|QDir::NoDotAndDotDot)) {
      directoriesToSearch << directoriesToSearch[i] + "\\" + dir;
    }
  }

  // MO2 Revamped: MO2's window in front (the dialogs below open over it)
  QWidget* parent = QApplication::activeModalWidget();
  if (parent == nullptr) {
    for (QWidget* window : QApplication::topLevelWidgets()) {
      if (qobject_cast<QMainWindow*>(window) != nullptr && window->isVisible()) {
        parent = window;
        break;
      }
    }
  }

  // a progress window, since this can take a while
  QProgressDialog dialog(parent);
  dialog.setWindowTitle(tr("File attributes"));
  dialog.setLabelText(tr("Checking the files of the game and the active mods..."));
  // as before: nothing else starts a program meanwhile
  dialog.setWindowModality(Qt::ApplicationModal);
  dialog.setCancelButton(nullptr);
  dialog.setMinimumDuration(500);
  dialog.setMaximum(directoriesToSearch.length());

  // Find problems with the directories and files
  for (int i = 0; i < directoriesToSearch.length(); i++) {
    QString *dirPath = &directoriesToSearch[i];
    QString fixedPath = QString("\\\\?\\%1").arg(QDir::toNativeSeparators(*dirPath));
    if (checkFileAttributes(fixedPath))
      filesToFix << fixedPath;

    for (QString file : QDir(*dirPath).entryList(QDir::Hidden|QDir::AllEntries|QDir::NoDotAndDotDot)) {
      fixedPath = QString("\\\\?\\%1").arg(QDir::toNativeSeparators(*dirPath + "\\" + file));
      if (checkFileAttributes(fixedPath))
        filesToFix << fixedPath;
    }
    dialog.setValue(i);
  }
  dialog.reset();

  if (filesToFix.length() == 0) {
    return true;
  }

  // the files, as people know them (without the long-path prefix)
  QStringList shown;
  for (const QString& path : filesToFix) {
    shown.append(path.startsWith("\\\\?\\") ? path.mid(4) : path);
  }

  constexpr int Skip = 101;
  RevampedFluent::ContentDialog question(
      parent, QStringLiteral("FileAttributesDialog"), tr("Fix the file attributes?"),
      tr("Some files or folders of the game or of your active mods (%1) have Windows "
         "attributes, such as read-only, hidden, system or compressed, that can keep the "
         "game from reading them: plugins, textures and other files can go missing in the "
         "game. MO2 can clear those attributes before starting %2.")
          .arg(filesToFix.length())
          .arg(QFileInfo(executable).fileName()));
  auto* list = new QPlainTextEdit(shown.join("\n"), &question);
  list->setReadOnly(true);
  list->setLineWrapMode(QPlainTextEdit::NoWrap);
  list->setAccessibleName(tr("Files"));
  // as tall as its lines, up to eight, with room for the horizontal scroll
  // bar long paths bring; more lines scroll
  list->ensurePolished();
  const int lines = std::min<int>(8, shown.length());
  list->setFixedHeight(list->fontMetrics().lineSpacing() * lines +
                       2 * static_cast<int>(list->document()->documentMargin()) +
                       list->contentsMargins().top() + list->contentsMargins().bottom() +
                       list->horizontalScrollBar()->sizeHint().height() + 4);
  question.body()->addWidget(list);
  auto* fix    = question.addButton(tr("Fix and start"), true);
  auto* skip   = question.addButton(tr("Start without fixing"));
  auto* cancel = question.addButton(tr("Cancel"));
  QObject::connect(fix, SIGNAL(clicked()), &question, SLOT(accept()));
  QObject::connect(skip, &QPushButton::clicked, &question, [&question] { question.done(Skip); });
  QObject::connect(cancel, SIGNAL(clicked()), &question, SLOT(reject()));
  question.resize(560, question.sizeHint().height());
  const int answer = question.exec();
  if (answer == Skip) {
    return true;
  }
  if (answer != QDialog::Accepted) {
    qDebug() << "User canceled executable launch due to file attributes";
    return false;
  }

  // Start iterating through files fixing problems
  dialog.setLabelText(tr("Fixing the file attributes..."));
  dialog.setValue(0);
  dialog.setMaximum(filesToFix.length());
  bool success = true;
  int failed   = 0;
  for (int i = 0; i < filesToFix.length(); i++) {
    if (!fixFileAttributes(filesToFix[i])) {
      success = false;
      ++failed;
    }
    dialog.setValue(i);
  }
  dialog.reset();

  if (!success) {
    RevampedFluent::ContentDialog warning(
        parent, QStringLiteral("FileAttributesFailedDialog"),
        tr("Some attributes couldn't be fixed"),
        tr("MO2 couldn't clear the attributes of some files or folders (%1; the log lists "
           "them). Start %2 anyway?")
            .arg(failed)
            .arg(QFileInfo(executable).fileName()));
    auto* start  = warning.addButton(tr("Start anyway"), true);
    auto* stop   = warning.addButton(tr("Cancel"));
    QObject::connect(start, SIGNAL(clicked()), &warning, SLOT(accept()));
    QObject::connect(stop, SIGNAL(clicked()), &warning, SLOT(reject()));
    warning.askFirst(stop);
    if (warning.exec() != QDialog::Accepted) {
      return false;
    }
  }

  return true;
}

std::vector<unsigned int> DiagnoseBasic::activeProblems() const
{
  std::vector<unsigned int> result;

  if (m_MOInfo->pluginSetting(name(), "check_errorlog").toBool() && errorReported()) {
    result.push_back(PROBLEM_ERRORLOG);
  }
  if (m_MOInfo->pluginSetting(name(), "check_overwrite").toBool() && overwriteFiles()) {
    result.push_back(PROBLEM_OVERWRITE);
  }
  if (m_MOInfo->pluginSetting(name(), "check_font").toBool() && invalidFontConfig()) {
    result.push_back(PROBLEM_INVALIDFONT);
  }
  if (m_MOInfo->pluginSetting(name(), "check_conflict").toBool() && nitpickInstalled()) {
    result.push_back(PROBLEM_NITPICKINSTALLED);
  }
  if (m_MOInfo->pluginSetting(name(), "check_missingmasters").toBool() && missingMasters()) {
    result.push_back(PROBLEM_MISSINGMASTERS);
  }
  if (m_MOInfo->pluginSetting(name(), "check_alternategames").toBool() && alternateGame()) {
    result.push_back(PROBLEM_ALTERNATE);
  }
  if (QFile::exists(m_MOInfo->profilePath() + "/profile_tweaks.ini")) {
    result.push_back(PROBLEM_PROFILETWEAKS);
  }

  return result;
}

QString DiagnoseBasic::shortDescription(unsigned int key) const
{
  switch (key) {
    case PROBLEM_ERRORLOG:
      return tr("There was an error reported recently");
    case PROBLEM_OVERWRITE:
      return tr("There are files in your Overwrite mod directory");
    case PROBLEM_INVALIDFONT:
      return tr("Your font configuration may be broken");
    case PROBLEM_NITPICKINSTALLED:
      return tr("Nitpick installed");
    case PROBLEM_PROFILETWEAKS:
      return tr("INI Tweaks overwritten");
    case PROBLEM_MISSINGMASTERS:
      return tr("Missing Masters");
    case PROBLEM_ALTERNATE:
      return tr("At least one unverified mod is using an alternative game source");
    default:
      throw MyException(tr("invalid problem key %1").arg(key));
  }
}

QString DiagnoseBasic::fullDescription(unsigned int key) const
{
  switch (key) {
    case PROBLEM_ERRORLOG:
      return "<code>" + m_ErrorMessage.replace("\n", "<br>") + "</code>";
    case PROBLEM_OVERWRITE:
      return overwriteDescription();
    case PROBLEM_INVALIDFONT:
      return tr("Your current configuration seems to reference a font that is not installed. You may see only boxes instead of letters.<br>"
                "The font configuration is in Data\\interface\\fontconfig.txt. Most likely you have a broken installation of a font replacer mod.");
    case PROBLEM_NITPICKINSTALLED:
      return tr("You have the nitpick skse plugin installed. This plugin is not needed with Mod Organizer because MO already offers the same functionality. "
                "Worse: The two solutions may conflict so it's strongly suggested you remove this plugin.");
    default:
      break;
  }
  return fullDescriptionMore(key);
}

QString DiagnoseBasic::overwriteDescription() const
{
  const IPluginGame* game = m_MOInfo->managedGame();
  const QString name      = game != nullptr ? game->gameName() : QString();
  const QString shortName = game != nullptr ? game->gameShortName() : QString();
  const auto is = [&](std::initializer_list<const char*> names) {
    for (const char* n : names) {
      if (shortName.contains(QLatin1String(n), Qt::CaseInsensitive) ||
          name.contains(QLatin1String(n), Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;
  };

  if (is({"skyrim", "enderal", "fallout", "oblivion", "morrowind", "nehrim",
          "starfield", "ttw"})) {
    // the original text, so MO2's own translations still match it; only the
    // red "Overwrite" (it read as an error) becomes bold like the others
    QString text = bethesdaOverwriteDescription();
    text.replace(QStringLiteral("<span style=\"color: red;\"><i>Overwrite</i></span>"),
                 QStringLiteral("<span style=\"font-weight: bold;\">Overwrite</span>"));
    return text;
  }

  QString intro;
  if (is({"cyberpunk"})) {
    intro = tr("There are files in <b>Overwrite</b>. In Cyberpunk 2077 they are usually "
               "logs, settings and caches that Cyber Engine Tweaks, RED4ext, redscript "
               "and the mods that use them write while the game runs. Files in "
               "<b>Overwrite</b> win over every mod in your profile.<br><br>"
               "Most of them can stay there: logs and caches are written again on each "
               "run, and mod settings keep working from <b>Overwrite</b>. Move a mod's "
               "settings to a mod of their own only if you want different settings in "
               "each profile, because <b>Overwrite</b> is shared by all of them.");
  } else if (is({"baldur"})) {
    intro = tr("There are files in <b>Overwrite</b>. In Baldur's Gate 3 they usually "
               "come from the Script Extender (its logs and settings) and from the mod "
               "settings (<i>modsettings.lsx</i>) that the game or a tool saves. Files "
               "in <b>Overwrite</b> win over every mod in your profile.<br><br>"
               "Script Extender logs can stay there. <b>Overwrite</b> is shared by all "
               "your profiles, so if you use more than one, check that the mod settings "
               "in it match the profile you play with, or move them to a mod.");
  } else {
    intro = tr("There are files in <b>Overwrite</b>. They are usually files that the "
               "game, a tool or a mod created while running, such as logs, settings or "
               "caches. Files in <b>Overwrite</b> win over every mod in your profile, "
               "and <b>Overwrite</b> is shared by all your profiles.<br><br>"
               "Logs and caches can usually stay there. Move files to a mod if they "
               "belong to one setup or you want more control over them.");
  }

  return intro + QStringLiteral("<br><br>") +
         tr("To move files, double-click <b>Overwrite</b> and drag them onto a mod in "
            "the mod list, or right-click <b>Overwrite</b> to make a new mod from all of "
            "them.") +
         QStringLiteral("<br><br>") +
         tr("To ignore .log files or stop this warning, open Settings, Plugins, "
            "\"Diagnose Basic\".");
}

QString DiagnoseBasic::bethesdaOverwriteDescription() const
{
      return tr("There are currently files in your <span style=\"color: red;\"><i>Overwrite</i></span> directory. These files are typically newly created files, usually generated by an external mod tool (i.e. Wrye Bash, xEdit, FNIS, ...). Creation Club ESL files will also end up here when downloaded. Any files in <span style=\"font-weight: bold;\">Overwrite</span> will take top priority when loading your mod files and will always overwrite any other mod in your profile.<br>"
				"<br>"
                "It is recommended that you review the files in <span style=\"font-weight: bold;\">Overwrite</span> and move any relevant files to a new or existing mod. You can do this by double-clicking the <span style=\"font-weight: bold;\">Overwrite</span> mod and dragging files from the Overwrite window to a mod entry in the main mod list. It is also possible to move all current <span style=\"font-weight: bold;\">Overwrite</span> files to a new mod by right-clicking on the Overwrite mod.<br>"
		        "<br>"
				"Not all files in <span style=\"font-weight: bold;\">Overwrite</span> need to be removed, but there are several reasons to do so. Some generated files will be directly related to the active mods in your profile and will be incompatible with different mod setups. Since <span style=\"font-weight: bold;\">Overwrite</span> is always active, this could cause conflicts between profiles. Additionally, moving relevant game files into a normal mod will give you greater control over those files. Some files can live safely in <span style=\"font-weight: bold;\">Overwrite</span>, such as basic logs and cache files. It is up to you to understand how best to manage these files.<br>"
                "<br>"
				"If you do not wish to see this warning and understand how to handle your <span style=\"font-weight: bold;\">Overwrite</span> directory, you can open the Mod Organizer settings and disable this warning under the \"Diagnose Basic\" plugin configuration.");
}

QString DiagnoseBasic::fullDescriptionMore(unsigned int key) const
{
  switch (key) {
    case PROBLEM_PROFILETWEAKS: {
      QString fileContent = readFileText(m_MOInfo->profilePath() + "/profile_tweaks.ini");
      return tr("Settings provided in ini tweaks have been overwritten in-game or in an applications.<br>"
                "These overwrites are stored in a separate file (<i>profile_tweaks.ini</i> within the profile directory)<br>"
                "to keep ini-tweaks in their original state but you should really get rid of this file as there is<br>"
                "no tool support in MO to work on it. <br>"
                "Advice: Copy settings you want to keep to an appropriate ini tweak, then delete <i>profile_tweaks.ini</i>.<br>"
                "Hitting the <i>Fix</i> button will delete that file")
             + "<hr><i>profile_tweaks.ini:</i><pre>" + fileContent + "</pre>";
    } break;
    case PROBLEM_MISSINGMASTERS: {
	  QString masterInfo;
	  for (auto master : m_MissingMasters) {
		  masterInfo += "<tr>";
		  masterInfo += "<td style=\"padding-left: 20px\">" + master + "</td>";
		  masterInfo += "<td style=\"padding-left: 20px\">" + SetJoin(m_PluginChildren[master], ", ") + "</td>";
		  masterInfo += "</tr>";

	  }
      return tr("The masters for some plugins (esp/esl/esm) are not enabled.<br>"
                "The game will crash unless you install and enable the following plugins: ")
             + "<br/><table><tr>"
		     + "<th style=\"padding-left: 20px; text-align: left\">" + tr("Master") + "</th>"
		     + "<th style=\"padding-left: 20px; text-align: left\">" + tr("Required By") + "</th></tr>"
		     + masterInfo + "</table>";
    } break;
    case PROBLEM_ALTERNATE: {
      return tr("You have at least one active mod installed from an alternative game source.<br>"
                "This means that the mod was downloaded from a game source which does not match<br>"
                "the expected primary game.<br><br>"
                "Depending on the type of mod, this may require converting various files to run correctly.<br><br>"
                "Advice: Once you have verified the mod is working correctly, you can use the context menu<br>"
                "and select \"Mark as converted/working\" to remove the flag and warning.");
    } break;
    default:
      throw MyException(tr("invalid problem key %1").arg(key));
  }
}

bool DiagnoseBasic::hasGuidedFix(unsigned int key) const
{
  return (key == PROBLEM_PROFILETWEAKS);
}

void DiagnoseBasic::startGuidedFix(unsigned int key) const
{
  switch (key) {
    case PROBLEM_PROFILETWEAKS: {
      shellDeleteQuiet(m_MOInfo->profilePath() + "/profile_tweaks.ini");
    } break;
    default:
      throw MyException(tr("invalid problem key %1").arg(key));
  }
}
