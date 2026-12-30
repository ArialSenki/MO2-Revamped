/*
Copyright (C) 2020 Holt59. All rights reserved.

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

#include "iinstallationmanager.h"

#include "csharp_interface.h"
#include "installer_fomod_csharp.h"
#include "installer_fomod_predialog.h"
#include "xml_info_reader.h"

#include <QCoreApplication>
#include <log.h>

using namespace MOBase;

bool InstallerFomodCSharp::init(IOrganizer* moInfo)
{
  m_MOInfo = moInfo;
  // MO2 Revamped: a .NET error here (an assembly missing from the dotnet
  // folder) reached the native stand-in, whose catch doesn't see managed
  // exceptions, and ended MO2; the installer is unavailable instead
  try {
    CSharp::init(moInfo);
  } catch (System::Exception^) {
    log::error("the C# FOMOD installer's .NET set-up failed");
    return false;
  }
  return true;
}

std::shared_ptr<const IFileTree>
InstallerFomodCSharp::findFomodDirectory(std::shared_ptr<const IFileTree> tree) const
{
  auto entry = tree->find("fomod", FileTreeEntry::DIRECTORY);

  if (entry != nullptr) {
    return entry->astree();
  }

  if (tree->empty()) {
    return nullptr;
  }

  // We need at least a directory:
  if (!tree->at(0)->isDir()) {
    return nullptr;
  }

  // But not two:
  if (tree->size() > 1 && tree->at(1)->isDir()) {
    return nullptr;
  }

  return findFomodDirectory(tree->at(0)->astree());
}

std::shared_ptr<const FileTreeEntry>
InstallerFomodCSharp::findScriptFile(std::shared_ptr<const IFileTree> tree) const
{
  auto fomodDirectory = findFomodDirectory(tree);

  if (fomodDirectory == nullptr) {
    return nullptr;
  }

  for (auto e : *fomodDirectory) {
    if (e->isFile() && e->suffix().compare("cs", Qt::CaseInsensitive) == 0) {
      return e;
    }
  }

  return nullptr;
}

std::shared_ptr<const FileTreeEntry>
InstallerFomodCSharp::findInfoFile(std::shared_ptr<const IFileTree> tree) const
{
  auto fomodDirectory = findFomodDirectory(tree);

  if (fomodDirectory == nullptr) {
    return nullptr;
  }

  for (auto e : *fomodDirectory) {
    if (e->isFile() && e->compare("info.xml") == 0) {
      return e;
    }
  }

  return nullptr;
}

bool InstallerFomodCSharp::isArchiveSupported(
    std::shared_ptr<const MOBase::IFileTree> tree) const
{
  return findScriptFile(tree) != nullptr;
}

InstallerFomodCSharp::EInstallResult
InstallerFomodCSharp::install(MOBase::GuessedValue<QString>& modName,
                              std::shared_ptr<MOBase::IFileTree>& tree,
                              QString& version, int& modID)
{
  auto scriptFile = findScriptFile(tree);
  if (scriptFile == nullptr) {
    return EInstallResult::RESULT_NOTATTEMPTED;
  }

  // MO2 Revamped: a collection's FOMOD choices don't apply to a C# script
  // FOMOD; the preset is cleared so it can't reach a later install
  if (qApp != nullptr && qApp->property("mo2r.fomodPreset").isValid()) {
    qApp->setProperty("mo2r.fomodPresetResult", QStringLiteral("none"));
    qApp->setProperty("mo2r.fomodPreset", QVariant());
  }

  // Only metadata and source belong in the initial extraction. The script
  // accesses other resources through the existing per-install extraction
  // cache, on demand, after the user accepts.
  auto infoFile = findInfoFile(tree);
  std::vector<std::shared_ptr<const FileTreeEntry>> toExtract{scriptFile};
  if (infoFile != nullptr) {
    toExtract.push_back(infoFile);
  }
  QStringList paths(manager()->extractFiles(toExtract));

  // If user cancelled:
  if (toExtract.size() != paths.size()) {
    return EInstallResult::RESULT_CANCELED;
  }

  // Create a map from entry to file path:
  std::map<std::shared_ptr<const FileTreeEntry>, QString> entryToPath;
  for (std::size_t i = 0; i < toExtract.size(); ++i) {
    entryToPath[toExtract[i]] = paths[i];
  }

  if (infoFile != nullptr) {
    QFile file(entryToPath[infoFile]);
    if (file.open(QIODevice::ReadOnly)) {
      auto info = FomodInfoReader::readXml(file, &FomodInfoReader::parseInfo);
      if (!std::get<0>(info).isEmpty()) {
        modName.update(std::get<0>(info), GUESS_META);
      }
      if (std::get<1>(info) != -1) {
        modID = std::get<1>(info);
      }
      if (!std::get<2>(info).isEmpty()) {
        version = std::get<2>(info);
      }
    }
  }

  // Every script runs with the user's permissions. Collection selections
  // and XML choices never authorize running code from a mod archive.
  InstallerFomodPredialog dialog(modName, parentWidget());
  if (dialog.exec() != QDialog::Accepted) {
    if (dialog.manualRequested()) {
      modName.update(dialog.getName(), GUESS_USER);
      return EInstallResult::RESULT_MANUALREQUESTED;
    }
    return EInstallResult::RESULT_CANCELED;
  }
  modName.update(dialog.getName(), GUESS_USER);

  // Run the C# script:
  const QString scriptPath = entryToPath[scriptFile];
  CSharp::beforeInstall(
      this, manager(), parentWidget(),
      std::const_pointer_cast<IFileTree>(scriptFile->parent()->parent()),
      std::move(entryToPath));
  return CSharp::executeCSharpScript(scriptPath, tree);
}
