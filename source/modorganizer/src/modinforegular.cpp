#include "modinforegular.h"

#include "categories.h"
#include "messagedialog.h"
#include "nexusinterface.h"
#include "moddatacontent.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "game_features.h"
#include <gameplugins.h>
#include "report.h"
#include "settings.h"
#include <iplugingame.h>

#include <QApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSettings>

using namespace MOBase;
using namespace MOShared;

// A zero-only Nexus version is a placeholder. Keep the local version and
// real pre-1.0 releases intact, including when loading a cached comparison.
static VersionInfo nexusComparisonVersion(const VersionInfo& version)
{
  return version.canonicalString() == QStringLiteral("0.0.0.0") ? VersionInfo() : version;
}

namespace
{
// Arguably this should be a class static or we should be using FileString rather
// than QString for the names. Or both.
static bool ByName(const ModInfo::Ptr& LHS, const ModInfo::Ptr& RHS)
{
  return QString::compare(LHS->name(), RHS->name(), Qt::CaseInsensitive) < 0;
}
}  // namespace

ModInfoRegular::ModInfoRegular(const QDir& path, OrganizerCore& core)
    : ModInfoWithConflictInfo(core), m_Name(path.dirName()),
      m_Path(path.absolutePath()), m_Repository(),
      m_GameName(core.managedGame()->gameShortName()), m_IsAlternate(false),
      m_Converted(false), m_Validated(false), m_MetaInfoChanged(false),
      m_EndorsedState(EndorsedState::ENDORSED_UNKNOWN),
      m_TrackedState(TrackedState::TRACKED_UNKNOWN),
      m_NexusBridge(&core.pluginContainer())
{
  QElapsedTimer stage;
  stage.start();
  if (const auto known = s_KnownCreationTimes.constFind(m_Path);
      known != s_KnownCreationTimes.cend()) {
    m_CreationTime = *known;
  } else {
    m_CreationTime = QFileInfo(m_Path).birthTime();
  }
  s_CreateTimes[0] += stage.nsecsElapsed();
  stage.restart();
  // read out the meta-file for information
  readMeta();
  s_CreateTimes[1] += stage.nsecsElapsed();
  stage.restart();
  // Some installs wrote the game's display name ("ELDEN RING") instead of its
  // short name ("eldenring"): both mean the managed game, not another one.
  if (!m_GameName.isEmpty() &&
      m_GameName.compare(core.managedGame()->gameShortName(), Qt::CaseInsensitive) != 0 &&
      m_GameName.compare(core.managedGame()->gameName(), Qt::CaseInsensitive) != 0 &&
      m_GameName.compare(core.managedGame()->gameNexusName(), Qt::CaseInsensitive) != 0 &&
      !core.managedGame()->primarySources().contains(m_GameName, Qt::CaseInsensitive))
    m_IsAlternate = true;

  // populate m_Archives
  m_Archives = QStringList();
  if (Settings::instance().archiveParsing()) {
    archives(true);
  }
  s_CreateTimes[2] += stage.nsecsElapsed();
  stage.restart();

  connect(&m_NexusBridge,
          SIGNAL(descriptionAvailable(QString, int, QVariant, QVariant)), this,
          SLOT(nxmDescriptionAvailable(QString, int, QVariant, QVariant)));
  connect(&m_NexusBridge, SIGNAL(endorsementToggled(QString, int, QVariant, QVariant)),
          this, SLOT(nxmEndorsementToggled(QString, int, QVariant, QVariant)));
  connect(&m_NexusBridge, SIGNAL(trackingToggled(QString, int, QVariant, bool)), this,
          SLOT(nxmTrackingToggled(QString, int, QVariant, bool)));
  connect(&m_NexusBridge,
          SIGNAL(requestFailed(QString, int, int, QVariant, int, QString)), this,
          SLOT(nxmRequestFailed(QString, int, int, QVariant, int, QString)));
  s_CreateTimes[3] += stage.nsecsElapsed();
}

std::array<qint64, 4> ModInfoRegular::s_CreateTimes{};
QHash<QString, QDateTime> ModInfoRegular::s_KnownCreationTimes;

void ModInfoRegular::setKnownCreationTimes(QHash<QString, QDateTime> times)
{
  s_KnownCreationTimes = std::move(times);
}

void ModInfoRegular::logCreateTimes(qsizetype mods)
{
  log::debug("mods made: creation times {} ms, meta.ini values {} ms, archive lists {} "
             "ms, the rest {} ms ({} mods)",
             s_CreateTimes[0] / 1000000, s_CreateTimes[1] / 1000000,
             s_CreateTimes[2] / 1000000, s_CreateTimes[3] / 1000000, mods);
  s_CreateTimes = {};
}

ModInfoRegular::~ModInfoRegular()
{
  try {
    saveMeta();
    // cov-exclude-begin: saveMeta() throws only when memory runs out
  } catch (const std::exception& e) {
    log::error("failed to save meta information for \"{}\": {}", m_Name, e.what());
  }
  // cov-exclude-end
}

bool ModInfoRegular::isEmpty() const
{
  QDirIterator iter(m_Path, QDir::NoDotAndDotDot | QDir::Files | QDir::Dirs);
  if (!iter.hasNext())
    return true;
  iter.next();
  if ((iter.fileName() == "meta.ini") && !iter.hasNext())
    return true;
  return false;
}

void ModInfoRegular::readMeta()
{
  const QString previousGame = m_GameName;
  const int previousID       = m_NexusID;
  QSettings metaFile(m_Path + "/meta.ini", QSettings::IniFormat);
  m_Comments           = metaFile.value("comments", "").toString();
  m_Notes              = metaFile.value("notes", "").toString();
  QString tempGameName = metaFile.value("gameName", m_GameName).toString();
  if (tempGameName.size())
    m_GameName = tempGameName;
  m_NexusID = metaFile.value("modid", -1).toInt();
  m_Version.parse(metaFile.value("version", "").toString());
  m_NewestVersion    = nexusComparisonVersion(metaFile.value("newestVersion", "").toString());
  m_IgnoredVersion   = metaFile.value("ignoredVersion", "").toString();
  m_InstallationFile = metaFile.value("installationFile", "").toString();
  m_NexusDescription = metaFile.value("nexusDescription", "").toString();
  m_NexusFileStatus  = metaFile.value("nexusFileStatus", "1").toInt();
  m_NexusCategory    = metaFile.value("nexusCategory", 0).toInt();
  m_Repository       = metaFile.value("repository", "Nexus").toString();
  m_Converted        = metaFile.value("converted", false).toBool();
  m_Validated        = metaFile.value("validated", false).toBool();
  // MO2 Revamped: a script extender's mod holds only its scripts, or nothing
  // (NVSE, OBSE): its loader and DLLs are in the game folder, so the data
  // checker would flag it for no fault of its own
  if (metaFile.childGroups().contains(QStringLiteral("scriptExtender"))) {
    m_Validated = true;
  }

  // this handles changes to how the URL works after 2.2.0
  //
  // in 2.2.0, "hasCustomUrl" does not exist and "url" is only used when the mod
  // id is invalid, although it can be set at any time in the mod info dialog
  //
  // post 2.2.0, a custom url can be set on any mod, whether the mod id is
  // valid or not, so an additional flag "hasCustomURL" is required, with a
  // corresponding checkbox in the mod info dialog
  //
  // there are several cases to handle to make sure no data is lost and to
  // determine whether the user has set a custom url before:
  //
  //   1) some mods have an incorrect url set along with a valid mod id;
  //      there is apparently a bug with the fomod installer that can set the
  //      url of a mod to a value used by a _previous_ installation
  //
  //   2) it is possible to set the url even if the mod id is valid, in which
  //      case it is saved, but never used in 2.2.0
  //
  //   3) opening the mod info dialog on the nexus tab for a mod that has a
  //      valid id will force the url to be the same as what the plugin gives
  //      back
  //
  // the algorithm is as follows:
  //   always read the url from the meta file and store it so this piece of data
  //   is never lost; the problem then only becomes about whether to enable
  //   hasCustomURL
  //
  //   if hasCustomURL is present in the meta file, just read that and be
  //   done with it
  //
  //   if not, then the flag depends on the mod id and the url
  //      if the mod id is valid, the custom url is disabled; although the url
  //      could be _set_ by the user when a mod id was valid, it was never
  //      _used_, so the behaviour won't change
  //
  //      if the mod id is invalid, the url should normally be empty, unless the
  //      user specified one, in which case hasCustomURL should be true
  //        (the only case where this fails is if a mod id was valid before and
  //        the user visited the nexus tab, in which case the url was set
  //        automatically, but then the id was manually changed to 0
  //
  //        in that case, the mod id is invalid and the url is not empty, but it
  //        was never set by the user; this case is impossible to distinguish
  //        from a user manually entering a url, and so is handled as such)

  // always read the url
  m_CustomURL = metaFile.value("url").toString();

  if (metaFile.contains("hasCustomURL")) {
    m_HasCustomURL = metaFile.value("hasCustomURL").toBool();
  } else {
    // with a valid mod id or no url, there's no custom url to use; the flag was
    // left unset here, and whatever it held got saved with the mod
    m_HasCustomURL = m_NexusID <= 0 && !m_CustomURL.isEmpty();
  }

  // repairs mods saved that way: on with nothing to open is never a choice to keep
  if (m_CustomURL.isEmpty()) {
    m_HasCustomURL = false;
  }

  m_LastNexusQuery = QDateTime::fromString(
      metaFile.value("lastNexusQuery", "").toString(), Qt::ISODate);
  m_LastNexusUpdate = QDateTime::fromString(
      metaFile.value("lastNexusUpdate", "").toString(), Qt::ISODate);
  m_NexusLastModified = QDateTime::fromString(
      metaFile.value("nexusLastModified", QDateTime::currentDateTimeUtc()).toString(),
      Qt::ISODate);
  m_Color         = metaFile.value("color", QColor()).value<QColor>();
  m_TrackedState  = metaFile.value("tracked", false).toBool()
                        ? TrackedState::TRACKED_TRUE
                        : TrackedState::TRACKED_FALSE;
  if (metaFile.contains("endorsed")) {
    // MO2 Revamped: any text "can convert" to a number, so the true or false of
    // an old meta.ini read as 0, not endorsed
    bool isNumber    = false;
    const int number = metaFile.value("endorsed").toInt(&isNumber);
    if (isNumber) {
      using ut = std::underlying_type_t<EndorsedState>;
      switch (number) {
      case static_cast<ut>(EndorsedState::ENDORSED_FALSE):
        m_EndorsedState = EndorsedState::ENDORSED_FALSE;
        break;
      case static_cast<ut>(EndorsedState::ENDORSED_TRUE):
        m_EndorsedState = EndorsedState::ENDORSED_TRUE;
        break;
      case static_cast<ut>(EndorsedState::ENDORSED_NEVER):
        m_EndorsedState = EndorsedState::ENDORSED_NEVER;
        break;
      default:
        m_EndorsedState = EndorsedState::ENDORSED_UNKNOWN;
        break;
      }
    } else {
      m_EndorsedState = metaFile.value("endorsed", false).toBool()
                            ? EndorsedState::ENDORSED_TRUE
                            : EndorsedState::ENDORSED_FALSE;
    }
  }

  readCategories(metaFile.value("category"));
  if (metaFile.status() != QSettings::NoError) {
    m_CategoryUnset = false;
  }

  m_InstalledFileIDs.clear();
  int numFiles = metaFile.beginReadArray("installedFiles");
  for (int i = 0; i < numFiles; ++i) {
    metaFile.setArrayIndex(i);
    m_InstalledFileIDs.insert(std::make_pair(metaFile.value("modid").toInt(),
                                             metaFile.value("fileid").toInt()));
  }
  metaFile.endArray();

  // MO2 Revamped: kept for getIniTweaks(). It opened meta.ini again for every
  // enabled mod each time the tweaked INI was made (before every program run
  // and at exit): ~0.5 s with a Nolvus list. Nothing in MO2 writes the list;
  // a full refresh reads it again
  m_IniTweakNames.clear();
  const int numTweaks = metaFile.beginReadArray("INI Tweaks");
  for (int i = 0; i < numTweaks; ++i) {
    metaFile.setArrayIndex(i);
    m_IniTweakNames.append(metaFile.value("name").toString());
  }
  metaFile.endArray();

  // Plugin settings:
  metaFile.beginGroup("Plugins");
  for (auto pluginName : metaFile.childGroups()) {
    metaFile.beginGroup(pluginName);
    for (auto settingKey : metaFile.childKeys()) {
      m_PluginSettings[pluginName][settingKey] = metaFile.value(settingKey);
    }
    metaFile.endGroup();
  }
  metaFile.endGroup();

  m_MetaInfoChanged = false;

  // MO2 read the month in Nexus's current file names as the mod id, so these mods
  // point at an unrelated one: everything Nexus said about it goes too. An id the
  // user set is another number, unless it's exactly this mistake
  QString nameInFile, versionInFile;
  int idInFile = -1, monthInFile = -1;
  if (m_NexusID > 0 &&
      NexusInterface::parseCurrentNexusFileName(QFileInfo(m_InstallationFile).fileName(),
                                                nameInFile, idInFile, versionInFile,
                                                &monthInFile) &&
      m_NexusID == monthInFile && idInFile != m_NexusID) {
    log::info("mod '{}': Nexus id {} was the month in its file name, using {}", name(),
              m_NexusID, idInFile);
    for (auto file = m_InstalledFileIDs.begin(); file != m_InstalledFileIDs.end();) {
      file = file->first == m_NexusID ? m_InstalledFileIDs.erase(file) : std::next(file);
    }
    m_NexusID          = idInFile;
    m_NewestVersion    = VersionInfo();
    m_IgnoredVersion   = VersionInfo();
    m_NexusDescription.clear();
    m_NexusFileStatus  = 1;
    m_NexusCategory    = 0;
    m_LastNexusQuery   = QDateTime();
    m_LastNexusUpdate  = QDateTime();
    m_TrackedState     = TrackedState::TRACKED_FALSE;
    m_EndorsedState    = EndorsedState::ENDORSED_UNKNOWN;
    // only a version MO2 made up from the file's date
    if (metaFile.value("version").toString().startsWith('d')) {
      m_Version.parse(versionInFile);
    }
    m_MetaInfoChanged = true;
  }
  if (m_Index >= 0) {
    updateNexusIndex(previousGame, previousID);
  }
}

void ModInfoRegular::readCategories(const QVariant& saved)
{
  m_CategoriesLoaded = CategoryFactory::instance().categoriesReadable();
  m_CategoriesChanged = false;
  m_Categories.clear();
  m_PrimaryCategory = -1;
  // QSettings returns an unquoted, comma-separated INI value as a
  // QStringList. MO2's own quoted value is a single string.
  const int type   = saved.metaType().id();
  const auto value = type == QMetaType::QStringList ? QString{} : saved.toString();
  // Do not infer this from an empty set. Unknown local IDs and explicit
  // clears ("-1,") also leave it empty. Even a one-item list is a choice.
  m_CategoryUnset = !saved.isValid() ||
                    (type == QMetaType::QString && (value.isEmpty() || value == "0")) ||
                    (type == QMetaType::Int && saved.toInt() == 0);
  const auto categories = type == QMetaType::QStringList
                              ? saved.toStringList()
                              : value.split(',', Qt::SkipEmptyParts);
  for (const auto& text : categories) {
    bool ok              = false;
    const int categoryID = text.toInt(&ok);
    if (ok && categoryID > 0 && CategoryFactory::instance().categoryExists(categoryID)) {
      m_Categories.insert(categoryID);
      // Respect the first surviving ID, not the smallest one in the set.
      if (m_PrimaryCategory == -1) {
        m_PrimaryCategory = categoryID;
      }
    }
  }
}

void ModInfoRegular::saveMeta()
{
  // only write meta data if the mod directory exists
  if (m_MetaInfoChanged && QFile::exists(absolutePath())) {
    QSettings metaFile(absolutePath().append("/meta.ini"), QSettings::IniFormat);
    if (metaFile.status() == QSettings::NoError) {
      // Saving a note or a Nexus reply must not convert an unmapped install
      // ("0") into a manual clear ("-1,") or persist a fallback catalog.
      const bool writeCategories =
          m_CategoriesChanged && CategoryFactory::instance().categoriesReadable();
      if (writeCategories) {
        std::set<int> temp = m_Categories;
        temp.erase(m_PrimaryCategory);
        metaFile.setValue("category", QString("%1").arg(m_PrimaryCategory) + "," +
                                          SetJoin(temp, ","));
      }
      metaFile.setValue("newestVersion", m_NewestVersion.canonicalString());
      metaFile.setValue("ignoredVersion", m_IgnoredVersion.canonicalString());
      metaFile.setValue("version", m_Version.canonicalString());
      metaFile.setValue("installationFile", m_InstallationFile);
      metaFile.setValue("repository", m_Repository);
      metaFile.setValue("gameName", m_GameName);
      metaFile.setValue("modid", m_NexusID);
      metaFile.setValue("comments", m_Comments);
      metaFile.setValue("notes", m_Notes);
      metaFile.setValue("nexusDescription", m_NexusDescription);
      metaFile.setValue("url", m_CustomURL);
      metaFile.setValue("hasCustomURL", m_HasCustomURL);
      metaFile.setValue("nexusFileStatus", m_NexusFileStatus);
      metaFile.setValue("lastNexusQuery", m_LastNexusQuery.toString(Qt::ISODate));
      metaFile.setValue("lastNexusUpdate", m_LastNexusUpdate.toString(Qt::ISODate));
      metaFile.setValue("nexusLastModified", m_NexusLastModified.toString(Qt::ISODate));
      metaFile.setValue("nexusCategory", m_NexusCategory);
      metaFile.setValue("converted", m_Converted);
      metaFile.setValue("validated", m_Validated);
      metaFile.setValue("color", m_Color);
      if (m_EndorsedState != EndorsedState::ENDORSED_UNKNOWN) {
        metaFile.setValue(
            "endorsed",
            static_cast<std::underlying_type_t<EndorsedState>>(m_EndorsedState));
      }
      if (m_TrackedState != TrackedState::TRACKED_UNKNOWN) {
        metaFile.setValue("tracked", static_cast<std::underlying_type_t<TrackedState>>(
                                         m_TrackedState));
      }

      metaFile.remove("installedFiles");
      metaFile.beginWriteArray("installedFiles");
      int idx = 0;
      for (auto iter = m_InstalledFileIDs.begin(); iter != m_InstalledFileIDs.end();
           ++iter) {
        metaFile.setArrayIndex(idx++);
        metaFile.setValue("modid", iter->first);
        metaFile.setValue("fileid", iter->second);
      }
      metaFile.endArray();

      // Plugin settings:
      metaFile.remove("Plugins");
      metaFile.beginGroup("Plugins");
      for (const auto& [pluginName, pluginSettings] : m_PluginSettings) {
        metaFile.beginGroup(pluginName);
        for (const auto& [settingName, settingValue] : pluginSettings) {
          metaFile.setValue(settingName, settingValue);
        }
        metaFile.endGroup();
      }
      metaFile.endGroup();

      metaFile.sync();  // sync needs to be called to ensure the file is created

      if (metaFile.status() == QSettings::NoError) {
        if (writeCategories) {
          m_CategoriesChanged = false;
        }
        m_MetaInfoChanged = m_CategoriesChanged;
      } else {
        log::error("failed to write {}/meta.ini: error {}", absolutePath(),
                   metaFile.status());
      }
    } else {
      log::error("failed to write {}/meta.ini: error {}", absolutePath(),
                 metaFile.status());
    }
  }
}

bool ModInfoRegular::updateAvailable() const
{
  if (m_IgnoredVersion.isValid() && (m_IgnoredVersion == m_NewestVersion)) {
    return false;
  }
  // old (4), removed (6) and, MO2 Revamped (upstream ca7a149), archived by its author
  // (7): NexusInterface::FileStatus
  if (m_NexusFileStatus == 4 || m_NexusFileStatus == 6 || m_NexusFileStatus == 7) {
    return true;
  }
  return m_NewestVersion.isValid() && (m_Version < m_NewestVersion);
}

bool ModInfoRegular::downgradeAvailable() const
{
  if (m_IgnoredVersion.isValid() && (m_IgnoredVersion == m_NewestVersion)) {
    return false;
  }
  if (!m_NewestVersion.isValid() || !(m_NewestVersion < m_Version)) {
    return false;
  }
  // Suppress only downgrade notices. Never persist an ignored version here:
  // a later update or a removed file still needs to be reported.
  auto* settings = Settings::maybeInstance();
  return !settings ||
         !settings->instanceValue(QStringLiteral("Settings/ignoreOlderNexus"), {}).toBool();
}

void ModInfoRegular::nxmDescriptionAvailable(QString, int modID, QVariant userData,
                                             QVariant resultData)
{
  // MO2 Revamped: a late answer to a question asked before the source game or the id
  // changed is about another mod (the question carries the game as the mod names it;
  // the answer names it as Nexus does)
  const QString askedFor = userData.toString();
  if (!usesNexusRepository() || modID != m_NexusID ||
      (!askedFor.isEmpty() && askedFor.compare(m_GameName, Qt::CaseInsensitive) != 0)) {
    log::debug("description for {} {} left out: the mod is now {} {}", askedFor, modID,
               m_GameName, m_NexusID);
    return;
  }
  QVariantMap result = resultData.toMap();
  // This is the mod's category, independent of the status of any download.
  // Some partial responses omit it. Preserve an earlier valid value.
  const int category = result.value("category_id").toInt();
  if (category > 0) {
    m_NexusCategory = category;
  }
  setNexusDescription(result["description"].toString());

  if ((m_EndorsedState != EndorsedState::ENDORSED_NEVER) &&
      (result.contains("endorsement"))) {
    QVariantMap endorsement   = result["endorsement"].toMap();
    QString endorsementStatus = endorsement["endorse_status"].toString();
    if (endorsementStatus.compare("Endorsed", Qt::CaseInsensitive) == 00)
      setEndorsedState(EndorsedState::ENDORSED_TRUE);
    else if (endorsementStatus.compare("Abstained", Qt::CaseInsensitive) == 00)
      setEndorsedState(EndorsedState::ENDORSED_NEVER);
    else
      setEndorsedState(EndorsedState::ENDORSED_FALSE);
  }
  m_LastNexusQuery = QDateTime::currentDateTimeUtc();
  m_NexusLastModified =
      QDateTime::fromSecsSinceEpoch(result["updated_timestamp"].toInt(), Qt::UTC);
  m_MetaInfoChanged = true;
  saveMeta();
  disconnect(sender(), SIGNAL(descriptionAvailable(QString, int, QVariant, QVariant)));
  emit modDetailsUpdated(true);
}

void ModInfoRegular::nxmEndorsementToggled(QString, int, QVariant, QVariant resultData)
{
  QMap results = resultData.toMap();
  if (results["status"].toString().compare("Endorsed") == 0) {
    m_EndorsedState = EndorsedState::ENDORSED_TRUE;
  } else if (results["status"].toString().compare("Abstained") == 0) {
    m_EndorsedState = EndorsedState::ENDORSED_NEVER;
  } else {
    m_EndorsedState = EndorsedState::ENDORSED_FALSE;
  }
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

void ModInfoRegular::nxmTrackingToggled(QString, int, QVariant, bool tracked)
{
  if (tracked)
    m_TrackedState = TrackedState::TRACKED_TRUE;
  else
    m_TrackedState = TrackedState::TRACKED_FALSE;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

void ModInfoRegular::nxmRequestFailed(QString, int, int, QVariant userData,
                                      int errorCode, const QString& errorMessage)
{
  QString fullMessage = errorMessage;
  if (userData.canConvert<int>() && (userData.toInt() == 1)) {
    fullMessage += "\nNexus will reject endorsements within 15 Minutes of a failed "
                   "attempt, the error message may be misleading.";
  }
  if (QApplication::activeWindow() != nullptr) {
    MessageDialog::showMessage(fullMessage, QApplication::activeWindow());
  }
  emit modDetailsUpdated(false);
}

bool ModInfoRegular::updateNXMInfo()
{
  if (needsDescriptionUpdate()) {
    m_NexusBridge.requestDescription(m_GameName, m_NexusID, QVariant(m_GameName));
    return true;
  }

  return false;
}

bool ModInfoRegular::needsDescriptionUpdate() const
{
  if (m_NexusID > 0 && usesNexusRepository()) {
    QDateTime time   = QDateTime::currentDateTimeUtc();
    QDateTime target = m_LastNexusQuery.addDays(1);

    if (time >= target) {
      return true;
    }
  }

  return false;
}

void ModInfoRegular::setCategory(int categoryID, bool active)
{
  if (!CategoryFactory::instance().categoriesReadable()) {
    return;
  }
  if (!m_CategoriesLoaded) {
    // The catalog became readable again since this mod was opened.
    QSettings metaFile(m_Path + "/meta.ini", QSettings::IniFormat);
    readCategories(metaFile.value("category"));
  }
  if (active) {
    if (categoryID <= 0 || !CategoryFactory::instance().categoryExists(categoryID) ||
        !m_Categories.insert(categoryID).second) {
      return;
    }
    if (m_PrimaryCategory == -1) {
      m_PrimaryCategory = categoryID;
    }
  } else {
    if (m_Categories.erase(categoryID) == 0) {
      return;
    }
    if (categoryID == m_PrimaryCategory) {
      if (m_Categories.size() == 0) {
        m_PrimaryCategory = -1;
      } else {
        m_PrimaryCategory = *(m_Categories.begin());
      }
    }
  }
  // Keep a deliberate clear distinct from an unmapped installation even
  // after saving resets the dirty flag.
  m_CategoryUnset     = false;
  m_CategoriesChanged = true;
  m_MetaInfoChanged   = true;
}

void ModInfoRegular::setPrimaryCategory(int categoryID)
{
  if (!CategoryFactory::instance().categoriesReadable()) {
    return;
  }
  // Saving writes the primary as the first member. Keep the same set in
  // memory, even when a caller selects the primary before assigning it.
  setCategory(categoryID, true);
  if (m_Categories.contains(categoryID) && m_PrimaryCategory != categoryID) {
    m_PrimaryCategory   = categoryID;
    m_CategoriesChanged = true;
    m_MetaInfoChanged   = true;
  }
}

bool ModInfoRegular::setName(const QString& name)
{
  if (name.contains('/') || name.contains('\\')) {
    return false;
  }

  QString newPath =
      m_Path.mid(0).replace(m_Path.length() - m_Name.length(), m_Name.length(), name);
  QDir modDir(m_Path.mid(0, m_Path.length() - m_Name.length()));

  if (m_Name.compare(name, Qt::CaseInsensitive) == 0) {
    QString tempName = name;
    tempName.append("_temp");
    while (modDir.exists(tempName)) {
      tempName.append("_");
    }
    if (!modDir.rename(m_Name, tempName)) {
      return false;
    }
    if (!modDir.rename(tempName, name)) {
      // something took the folder or the name between the two renames
      log::error(
          "rename to final name failed after successful rename to intermediate name");
      modDir.rename(tempName, m_Name);
      return false;
    }
  } else {
    if (!shellRename(modDir.absoluteFilePath(m_Name), modDir.absoluteFilePath(name))) {
      log::error("failed to rename mod {} (errorcode {})", name, ::GetLastError());
      return false;
    }
  }

  std::map<QString, unsigned int>::iterator nameIter = s_ModsByName.find(m_Name);
  if (nameIter != s_ModsByName.end()) {
    QMutexLocker locker(&s_Mutex);

    unsigned int index = nameIter->second;
    s_ModsByName.erase(nameIter);

    m_Name = name;
    m_Path = newPath;

    s_ModsByName[m_Name] = index;

    std::sort(s_Collection.begin(), s_Collection.end(), ModInfo::ByName);
    updateIndices();
  } else {  // otherwise mod isn't registered yet?
    m_Name = name;
    m_Path = newPath;
  }

  return true;
}

void ModInfoRegular::setComments(const QString& comments)
{
  m_Comments        = comments;
  m_MetaInfoChanged = true;
}

void ModInfoRegular::setNotes(const QString& notes)
{
  m_Notes           = notes;
  m_MetaInfoChanged = true;
}

void ModInfoRegular::setGameName(const QString& gameName)
{
  const QString previousGame = m_GameName;
  if (m_GameName.compare(gameName, Qt::CaseInsensitive) != 0) {
    m_NexusCategory   = 0;
    m_LastNexusQuery  = QDateTime();
    m_LastNexusUpdate = QDateTime();
  }
  m_GameName        = gameName;
  m_MetaInfoChanged = true;
  updateNexusIndex(previousGame, m_NexusID);
}

void ModInfoRegular::setNexusID(int modID)
{
  const int previousID = m_NexusID;
  // what the old page said doesn't describe the new one
  if (modID != m_NexusID) {
    for (auto file = m_InstalledFileIDs.begin(); file != m_InstalledFileIDs.end();) {
      file = file->first == m_NexusID ? m_InstalledFileIDs.erase(file) : std::next(file);
    }
    m_NewestVersion   = VersionInfo();
    m_IgnoredVersion  = VersionInfo();
    m_NexusDescription.clear();
    m_NexusFileStatus = 1;
    m_NexusCategory   = 0;
    m_LastNexusUpdate = QDateTime();
    m_LastNexusQuery  = QDateTime();
    m_TrackedState    = TrackedState::TRACKED_FALSE;
    m_EndorsedState   = EndorsedState::ENDORSED_UNKNOWN;
  }

  m_NexusID         = modID;
  m_MetaInfoChanged = true;
  updateNexusIndex(m_GameName, previousID);
}

void ModInfoRegular::setVersion(const VersionInfo& version)
{
  m_Version         = version;
  m_MetaInfoChanged = true;
}

void ModInfoRegular::setNewestVersion(const VersionInfo& version)
{
  const auto latest = nexusComparisonVersion(version);
  if (latest.isValid() != m_NewestVersion.isValid() || latest != m_NewestVersion) {
    m_NewestVersion   = latest;
    m_MetaInfoChanged = true;
  }
}

void ModInfoRegular::setNexusDescription(const QString& description)
{
  if (qHash(description) != qHash(m_NexusDescription)) {
    m_NexusDescription = description;
    m_MetaInfoChanged  = true;
  }
}

void ModInfoRegular::setEndorsedState(EndorsedState endorsedState)
{
  if (endorsedState != m_EndorsedState) {
    m_EndorsedState   = endorsedState;
    m_MetaInfoChanged = true;
  }
}

void ModInfoRegular::setInstallationFile(const QString& fileName)
{
  m_InstallationFile = fileName;
  m_MetaInfoChanged  = true;
}

void ModInfoRegular::addNexusCategory(int categoryID)
{
  // MO2 Revamped: resolveNexusID() gives the category's position, not its id;
  // that number was added as the id (another category, or one that doesn't
  // exist and made categories() throw), 0 ("None") for an unmapped one, and
  // nothing marked the change to be saved
  CategoryFactory& categories = CategoryFactory::instance();
  const unsigned int index    = categories.resolveNexusID(categoryID);
  if (index != 0) {
    setCategory(categories.getCategoryID(index), true);
  }
}

bool ModInfoRegular::applyNexusCategoryIfUnset()
{
  if (!m_CategoryUnset || !m_CategoriesLoaded || !m_Categories.empty() || isBackup() ||
      isSeparator() || nexusId() <= 0 || getNexusCategory() <= 0 ||
      !usesNexusRepository() || !CategoryFactory::instance().categoriesReadable()) {
    return false;
  }
  addNexusCategory(getNexusCategory());
  return !m_Categories.empty();
}

void ModInfoRegular::setIsEndorsed(bool endorsed)
{
  if (m_EndorsedState != EndorsedState::ENDORSED_NEVER) {
    m_EndorsedState =
        endorsed ? EndorsedState::ENDORSED_TRUE : EndorsedState::ENDORSED_FALSE;
    m_MetaInfoChanged = true;
  }
}

void ModInfoRegular::setNeverEndorse()
{
  m_EndorsedState   = EndorsedState::ENDORSED_NEVER;
  m_MetaInfoChanged = true;
}

void ModInfoRegular::setIsTracked(bool tracked)
{
  if (tracked != (m_TrackedState == TrackedState::TRACKED_TRUE)) {
    m_TrackedState = tracked ? TrackedState::TRACKED_TRUE : TrackedState::TRACKED_FALSE;
    m_MetaInfoChanged = true;
  }
}

void ModInfoRegular::setColor(QColor color)
{
  m_Color           = color;
  m_MetaInfoChanged = true;
}

QColor ModInfoRegular::color() const
{
  return m_Color;
}

void ModInfoRegular::endorse(bool doEndorse)
{
  if (doEndorse != (m_EndorsedState == EndorsedState::ENDORSED_TRUE)) {
    m_NexusBridge.requestToggleEndorsement(
        m_GameName, nexusId(), m_Version.canonicalString(), doEndorse, QVariant(1));
  }
}

void ModInfoRegular::track(bool doTrack)
{
  if (doTrack != (m_TrackedState == TrackedState::TRACKED_TRUE)) {
    m_NexusBridge.requestToggleTracking(m_GameName, nexusId(), doTrack, QVariant(1));
  }
}

void ModInfoRegular::markConverted(bool converted)
{
  m_Converted       = converted;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

void ModInfoRegular::markValidated(bool validated)
{
  m_Validated       = validated;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

QString ModInfoRegular::absolutePath() const
{
  return m_Path;
}

void ModInfoRegular::ignoreUpdate(bool ignore)
{
  if (ignore) {
    m_IgnoredVersion = m_NewestVersion;
  } else {
    m_IgnoredVersion.clear();
  }
  m_MetaInfoChanged = true;
}

bool ModInfoRegular::canBeUpdated() const
{
  QDateTime now    = QDateTime::currentDateTimeUtc();
  QDateTime target = getExpires();
  if (now >= target)
    return m_NexusID > 0 && usesNexusRepository();
  return false;
}

QDateTime ModInfoRegular::getExpires() const
{
  return m_LastNexusUpdate.addSecs(300);
}

std::vector<ModInfo::EFlag> ModInfoRegular::getFlags() const
{
  std::vector<ModInfo::EFlag> result = ModInfoWithConflictInfo::getFlags();
  if ((m_NexusID > 0) && (endorsedState() == EndorsedState::ENDORSED_FALSE) &&
      Settings::instance().nexus().endorsementIntegration()) {
    result.push_back(ModInfo::FLAG_NOTENDORSED);
  }
  if ((m_NexusID > 0) && (trackedState() == TrackedState::TRACKED_TRUE) &&
      Settings::instance().nexus().trackedIntegration()) {
    result.push_back(ModInfo::FLAG_TRACKED);
  }
  if (!isValid() && !m_Validated) {
    result.push_back(ModInfo::FLAG_INVALID);
  }
  if (m_Notes.length() != 0) {
    result.push_back(ModInfo::FLAG_NOTES);
  }
  if (m_PluginSelected) {
    result.push_back(ModInfo::FLAG_PLUGIN_SELECTED);
  }
  if (m_IsAlternate && !m_Converted) {
    result.push_back(ModInfo::FLAG_ALTERNATE_GAME);
  }
  return result;
}

std::set<int> ModInfoRegular::doGetContents() const
{
  auto contentFeature =
      m_Core.pluginContainer().gameFeatures().gameFeature<ModDataContent>();

  if (contentFeature) {
    auto result = contentFeature->getContentsFor(fileTree());
    return std::set<int>(std::begin(result), std::end(result));
  }

  return {};
}

int ModInfoRegular::getHighlight() const
{
  if (!isValid() && !m_Validated)
    return HIGHLIGHT_INVALID;
  auto flags = getFlags();
  if (std::find(flags.begin(), flags.end(), ModInfo::FLAG_PLUGIN_SELECTED) !=
      flags.end())
    return HIGHLIGHT_PLUGIN;
  return HIGHLIGHT_NONE;
}

QString ModInfoRegular::getDescription() const
{
  if (!isValid() && !m_Validated) {
    if (!m_Core.pluginContainer().gameFeatures().gameFeature<GamePlugins>()) {
      return tr("%1 has no files this game can use").arg(name());
    }
    return tr("%1 contains no esp/esm/esl and no asset (textures, meshes, interface, "
              "...) directory")
        .arg(name());
  } else {
    const auto names = categories();
    if (names.isEmpty()) {
      return {};
    }
    QStringList items;
    for (const auto& name : names) {
      items.append(QStringLiteral("<span style=\"white-space: nowrap;\"><i>%1</i></span>")
                       .arg(name.toHtmlEscaped()));
    }
    return tr("Categories: <br>") + items.join(QStringLiteral(" , "));
  }
}

int ModInfoRegular::getNexusFileStatus() const
{
  return m_NexusFileStatus;
}

void ModInfoRegular::setNexusFileStatus(int status)
{
  m_NexusFileStatus = status;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

QString ModInfoRegular::comments() const
{
  return m_Comments;
}

QString ModInfoRegular::notes() const
{
  return m_Notes;
}

QDateTime ModInfoRegular::creationTime() const
{
  return m_CreationTime;
}

QString ModInfoRegular::getNexusDescription() const
{
  return m_NexusDescription;
}

QString ModInfoRegular::repository() const
{
  return m_Repository;
}

EndorsedState ModInfoRegular::endorsedState() const
{
  return m_EndorsedState;
}

TrackedState ModInfoRegular::trackedState() const
{
  return m_TrackedState;
}

QDateTime ModInfoRegular::getLastNexusUpdate() const
{
  return m_LastNexusUpdate;
}

void ModInfoRegular::setLastNexusUpdate(QDateTime time)
{
  m_LastNexusUpdate = time;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

QDateTime ModInfoRegular::getLastNexusQuery() const
{
  return m_LastNexusQuery;
}

void ModInfoRegular::setLastNexusQuery(QDateTime time)
{
  m_LastNexusQuery  = time;
  m_MetaInfoChanged = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

QDateTime ModInfoRegular::getNexusLastModified() const
{
  return m_NexusLastModified;
}

void ModInfoRegular::setNexusLastModified(QDateTime time)
{
  m_NexusLastModified = time;
  m_MetaInfoChanged   = true;
  saveMeta();
  emit modDetailsUpdated(true);
}

int ModInfoRegular::getNexusCategory() const
{
  return m_NexusCategory;
}

void ModInfoRegular::setNexusCategory(int category)
{
  m_NexusCategory   = category;
  m_MetaInfoChanged = true;
  saveMeta();
}

void ModInfoRegular::setCustomURL(QString const& url)
{
  m_CustomURL       = url;
  m_MetaInfoChanged = true;
}

QString ModInfoRegular::url() const
{
  return m_CustomURL;
}

void ModInfoRegular::setHasCustomURL(bool b)
{
  m_HasCustomURL    = b;
  m_MetaInfoChanged = true;
}

bool ModInfoRegular::hasCustomURL() const
{
  return m_HasCustomURL;
}

QStringList ModInfoRegular::archives(bool checkOnDisk)
{
  if (checkOnDisk) {
    QStringList result;
    QDir dir(this->absolutePath());
    QStringList bsaList = dir.entryList(QStringList({"*.bsa", "*.ba2"}));
    for (const QString& archive : bsaList) {
      result.append(this->absolutePath() + "/" + archive);
    }
    m_Archives = result;
  }
  return m_Archives;
}

void ModInfoRegular::addInstalledFile(int modId, int fileId)
{
  m_InstalledFileIDs.insert(std::make_pair(modId, fileId));
  m_MetaInfoChanged = true;
}

std::vector<QString> ModInfoRegular::getIniTweaks() const
{
  std::vector<QString> result;

  if (!m_IniTweakNames.isEmpty()) {
    log::debug("{} active ini tweaks in {}", m_IniTweakNames.size(),
               QDir::toNativeSeparators(absolutePath().append("/meta.ini")));
  }

  for (const QString& name : m_IniTweakNames) {
    result.push_back(absolutePath().append("/INI Tweaks/").append(name));
  }
  return result;
}

std::map<QString, QVariant>
ModInfoRegular::pluginSettings(const QString& pluginName) const
{
  auto itp = m_PluginSettings.find(pluginName);
  if (itp == std::end(m_PluginSettings)) {
    return {};
  }
  return itp->second;
}

QVariant ModInfoRegular::pluginSetting(const QString& pluginName, const QString& key,
                                       const QVariant& defaultValue) const
{
  auto itp = m_PluginSettings.find(pluginName);
  if (itp == std::end(m_PluginSettings)) {
    return defaultValue;
  }

  auto its = itp->second.find(key);
  if (its == std::end(itp->second)) {
    return defaultValue;
  }

  return its->second;
}

bool ModInfoRegular::setPluginSetting(const QString& pluginName, const QString& key,
                                      const QVariant& value)
{
  m_PluginSettings[pluginName][key] = value;
  m_MetaInfoChanged                 = true;
  saveMeta();
  return true;
}

std::map<QString, QVariant>
ModInfoRegular::clearPluginSettings(const QString& pluginName)
{
  auto itp = m_PluginSettings.find(pluginName);
  if (itp == std::end(m_PluginSettings)) {
    return {};
  }
  auto settings = itp->second;
  m_PluginSettings.erase(itp);
  // MO2 Revamped: without this saveMeta() wrote nothing and the cleared
  // settings were back after a restart
  m_MetaInfoChanged = true;
  saveMeta();
  return settings;
}
