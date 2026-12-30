#include "modlistviewactions.h"
#include "reinstallarchive.h"
#include "nexuscategorygame.h"
#include "../../revamped/safeinput.h"
#include "revampedtheme.h"

#include <map>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QPushButton>
#include <QColorDialog>
#include <QCoreApplication>
#include <QProgressDialog>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWidget>

#include "filesystemutilities.h"
#include <iplugingame.h>
#include <log.h>
#include <report.h>

#include "categories.h"
#include "csvbuilder.h"
#include "directoryrefresher.h"
#include "downloadmanager.h"
#include "filedialogmemory.h"
#include "filterlist.h"
#include "listdialog.h"
#include "messagedialog.h"
#include "modelutils.h"
#include "modinfodialog.h"
#include "modlist.h"
#include "modlistview.h"
#include "viewmarkingscrollbar.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "fluentdialogs.h"
#include <QRandomGenerator>
#include "organizercore.h"
#include "overwriteinfodialog.h"
#include "pluginlistview.h"
#include "savetextasdialog.h"
#include "shared/directoryentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "shared/util.h"

#include <Windows.h>

using namespace MOBase;
using namespace MOShared;

namespace {

// the Cancel of Qt's button boxes, in the language they show it
QString cancelText()
{
  return QCoreApplication::translate("QPlatformTheme", "Cancel");
}

// A modal dialog still processes refresh requests from another MO2 process.
// After a reset, the same row number may identify a different mod.
auto checkInsertTarget(ModListView* view, const QModelIndex& index)
{
  const QPointer<ModListView> owner(view);
  const QPersistentModelIndex target(index);
  const auto column = view->sortColumn();
  const auto order  = view->sortOrder();
  const auto role   = index.data(ModList::IndexRole);
  bool ok           = false;
  const auto id     = role.toUInt(&ok);
  const auto mod    = ok && id < ModInfo::getNumMods() ? ModInfo::getByIndex(id)
                                                       : ModInfo::Ptr();
  const auto original = mod.toWeakRef();
  const auto name     = mod ? mod->internalName() : QString();
  return [=] {
    if (!owner) {
      return false;
    }
    if (!index.isValid()) {
      return true;  // A global action has no destination row.
    }
    const auto current = original.toStrongRef();
    if (current && target.isValid() && target == index &&
        owner->sortColumn() == column && owner->sortOrder() == order &&
        id < ModInfo::getNumMods() && target.data(ModList::IndexRole) == role &&
        ModInfo::getByIndex(id) == current && current->internalName() == name) {
      return true;
    }
    reportError(ModListViewActions::tr(
        "The mod list changed. Select the destination again."));
    return false;
  };
}

QString promptForModListName(QWidget* parent, const QString& windowTitle,
                             const QString& heading,
                             const QString& description,
                             const QString& placeholder,
                             const QString& acceptText, bool* accepted)
{
  FluentContentDialog dialog(parent, QStringLiteral("modListNameDialog"), heading,
                             description);
  dialog.setWindowTitle(windowTitle);

  auto* nameEdit = new QLineEdit(&dialog);
  nameEdit->setObjectName(QStringLiteral("modListNameEdit"));
  nameEdit->setClearButtonEnabled(true);
  nameEdit->setPlaceholderText(placeholder);
  dialog.body()->addWidget(nameEdit);

  auto* acceptButton = dialog.addButton(acceptText, true);
  acceptButton->setEnabled(false);
  auto* rejectButton = dialog.addButton(cancelText());
  QObject::connect(acceptButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(rejectButton, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(nameEdit, &QLineEdit::textChanged, &dialog,
                   [acceptButton](const QString& text) {
                     QString validName = text;
                     acceptButton->setEnabled(fixDirectoryName(validName) &&
                                              !validName.isEmpty());
                   });

  nameEdit->setFocus(Qt::OtherFocusReason);
  const bool didAccept = dialog.exec() == QDialog::Accepted;
  if (accepted != nullptr) {
    *accepted = didAccept;
  }
  return nameEdit->text();
}

// on Dark, the empty custom slots take the window's tone for as long as the
// dialog is open; put back afterwards, as Qt shares these colors between
// programs and keeps them between runs
class DarkCustomColorSlots
{
public:
  DarkCustomColorSlots()
  {
    if (!MOBase::RevampedTheme::isDark()) {
      return;
    }
    for (int i = 0; i < QColorDialog::customCount(); ++i) {
      if (QColorDialog::customColor(i) == QColor(Qt::white)) {
        QColorDialog::setCustomColor(i, m_empty);
        m_changed.push_back(i);
      }
    }
  }

  ~DarkCustomColorSlots()
  {
    for (const int i : m_changed) {
      // one the user filled while the dialog was open stays
      if (QColorDialog::customColor(i) == m_empty) {
        QColorDialog::setCustomColor(i, Qt::white);
      }
    }
  }

private:
  const QColor m_empty{0x2B, 0x2B, 0x2B};
  std::vector<int> m_changed;
};

// Qt's color dialog in the program's capitalization, when it is in English
void polishColorDialog(QColorDialog& dialog)
{
  if (dialog.windowTitle() == QLatin1String("Select Color")) {
    dialog.setWindowTitle(QStringLiteral("Select color"));
  }

  for (auto* button : dialog.findChildren<QPushButton*>()) {
    if (button->text() == QLatin1String("&Pick Screen Color")) {
      button->setText(QStringLiteral("&Pick screen color"));
    } else if (button->text() == QLatin1String("&Add to Custom Colors")) {
      button->setText(QStringLiteral("&Add to custom colors"));
    }
  }
}

// colors that read well in both themes, with light or dark text on them
QColor randomSeparatorColor()
{
  static const QRgb palette[] = {0x2F6F9F, 0x2E8B7A, 0x4C8C4A, 0x8A7A2E, 0xB0722E, 0xA94F3D,
                                 0xA8435F, 0x8C4A96, 0x5F55A8, 0x3F86A8, 0x6B7A8F, 0x7A5A3E};

  // the colors no separator has yet, or any of them once all are in use
  QList<QColor> unused;
  for (QRgb rgb : palette) {
    unused.append(QColor::fromRgb(rgb));
  }
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    ModInfo::Ptr info = ModInfo::getByIndex(i);
    if (info->isSeparator()) {
      unused.removeAll(info->color());
    }
  }
  if (unused.isEmpty()) {
    for (QRgb rgb : palette) {
      unused.append(QColor::fromRgb(rgb));
    }
  }
  return unused.at(QRandomGenerator::global()->bounded(unused.size()));
}

bool confirmBulkModToggle(QWidget* parent, const QString& windowTitle,
                          const QString& heading, const QString& description,
                          const QString& acceptText)
{
  FluentContentDialog dialog(parent, QStringLiteral("bulkModToggleDialog"), heading,
                             description);
  dialog.setWindowTitle(windowTitle);

  auto* acceptButton = dialog.addButton(acceptText, true);
  auto* rejectButton = dialog.addButton(cancelText());
  dialog.askFirst(rejectButton);
  QObject::connect(acceptButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(rejectButton, &QPushButton::clicked, &dialog, &QDialog::reject);

  return dialog.exec() == QDialog::Accepted;
}

// An installation and its download can name the same game differently. Only
// accept aliases reported by the managed game itself: compatible source games
// have their own Nexus identifiers.
bool matchesDownloadGame(const QString& game, const QString& installed,
                         const OrganizerCore& core)
{
  if (game.isEmpty() || game.compare(installed, Qt::CaseInsensitive) == 0) {
    return true;
  }
  const auto* managed = core.managedGame();
  if (!managed || installed.isEmpty()) {
    return false;
  }
  const QStringList names{managed->gameShortName(), managed->gameName(),
                          managed->gameNexusName()};
  return names.contains(game, Qt::CaseInsensitive) &&
         names.contains(installed, Qt::CaseInsensitive);
}

// Older installations sometimes kept the Nexus mod category only beside the
// download. An external archive has an absolute installationFile, while a
// download in the instance is relative to its downloads directory.
int categoryFromSidecar(const ModInfo& mod, const OrganizerCore& core)
{
  const auto saved = QDir::fromNativeSeparators(mod.installationFile());
  const bool absolute = QDir::isAbsolutePath(saved);
  // Validate path components after the local drive/root. Reject resources,
  // network paths, traversal and empty names (including a bare ".meta").
  const auto parts = absolute ? saved.mid(saved.indexOf('/') + 1) : saved;
  if (saved.startsWith(':') || !Revamped::archivePath(parts)) {
    return 0;
  }
  const auto downloads = core.downloadsPath();
  if (!absolute && !QDir::isAbsolutePath(downloads)) {
    return 0;
  }
  const QFileInfo sidecar((absolute ? saved : QDir(downloads).filePath(saved)) + ".meta");
  if (!sidecar.isFile() || sidecar.isSymLink()) {
    return 0;
  }
  if (!absolute && saved.contains('/')) {
    // A subfolder may link to a directory outside this instance.
    const auto root = QDir(downloads).canonicalPath();
    const auto path = sidecar.canonicalFilePath();
    if (root.isEmpty() || path.isEmpty() ||
        !Revamped::archivePath(QDir(root).relativeFilePath(path))) {
      return 0;
    }
  }

  // A filename can be reused for another mod or game. Legacy downloads may
  // have no identity fields. Never substitute fileCategory (main/optional).
  QSettings meta(sidecar.filePath(), QSettings::IniFormat);
  const auto game = meta.value("gameName").toString();
  const auto repository = meta.value("repository").toString().trimmed();
  bool validID = false;
  const int id = meta.value("modID", 0).toInt(&validID);
  const int category = meta.value("category").toInt();
  if (meta.status() != QSettings::NoError || category <= 0 || !validID ||
      (id > 0 && id != mod.nexusId()) ||
      !matchesDownloadGame(game, mod.gameName(), core) ||
      (!repository.isEmpty() && repository.compare("Nexus", Qt::CaseInsensitive) != 0)) {
    return 0;
  }

  return category;
}

// A download can be renamed after installation. Index complete records once
// per action, only if a mod actually needs the fallback. A Nexus page alone
// is not evidence that the file belongs to this installation.
class DownloadCategories
{
public:
  int resolve(ModInfo& mod, OrganizerCore& core)
  {
    if (!NexusCategoryGame::matches(core.managedGame(), mod.gameName())) {
      return 0;
    }
    const auto source = mod.repository().trimmed();
    if (!source.isEmpty() && source.compare("Nexus", Qt::CaseInsensitive) != 0) {
      return 0;
    }
    if (const int known = mod.getNexusCategory(); known > 0) {
      return known;
    }
    int category = categoryFromSidecar(mod, core);
    if (category <= 0) {
      category = fromInstalledFiles(mod, core);
    }
    if (category > 0) {
      // Cache even an unmapped ID for a later catalogue refresh.
      mod.setNexusCategory(category);
    }
    return category;
  }

private:
  void build(const DownloadManager& downloads)
  {
    m_built = true;
    for (int i = 0; i < downloads.numTotalDownloads(); ++i) {
      const auto state = downloads.getState(i);
      if (state != DownloadManager::STATE_READY &&
          state != DownloadManager::STATE_INSTALLED &&
          state != DownloadManager::STATE_UNINSTALLED) {
        continue;
      }
      const auto* info = downloads.getFileInfo(i);
      if (!info || info->modID <= 0 || info->fileID <= 0 || info->categoryID <= 0 ||
          info->gameName.isEmpty() ||
          info->repository.trimmed().compare("Nexus", Qt::CaseInsensitive) != 0) {
        continue;
      }
      m_files.emplace(std::pair{info->modID, info->fileID},
                      std::pair{info->gameName, info->categoryID});
    }
  }

  int fromInstalledFiles(const ModInfo& mod, OrganizerCore& core)
  {
    if (mod.nexusId() <= 0 || mod.gameName().isEmpty()) {
      return 0;
    }
    int category = 0;
    for (const auto& file : mod.installedFiles()) {
      if (file.first != mod.nexusId() || file.second <= 0) {
        continue;
      }
      if (!m_built) {
        const auto* downloads = core.downloadManager();
        if (!downloads) {
          return 0;
        }
        build(*downloads);
      }
      const auto [first, last] = m_files.equal_range(file);
      for (auto it = first; it != last; ++it) {
        const auto& [game, id] = it->second;
        if (matchesDownloadGame(game, mod.gameName(), core)) {
          if (category > 0 && category != id) {
            return 0;
          }
          category = id;
        }
      }
    }
    return category;
  }

  bool m_built = false;
  std::multimap<std::pair<int, int>, std::pair<QString, int>> m_files;
};

bool confirmCategoryAssignment(QWidget* parent, bool* hideWarning)
{
  FluentContentDialog dialog(
      parent, QStringLiteral("assignCategoriesDialog"),
      QObject::tr("Assign Nexus categories"),
      QObject::tr("For mods with a valid Nexus category mapping, MO2 replaces "
                  "their existing categories with the mapped category. "
                  "This applies to the full mod list."));
  dialog.setWindowTitle(QObject::tr("Auto assign categories"));

  auto* hideWarningBox =
      new QCheckBox(QObject::tr("Don't show this again"), &dialog);
  hideWarningBox->setObjectName(QStringLiteral("hideAssignCategoriesWarning"));
  dialog.body()->addWidget(hideWarningBox);

  auto* assignButton = dialog.addButton(QObject::tr("Assign categories"), true);
  auto* rejectButton = dialog.addButton(cancelText());
  QObject::connect(assignButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(rejectButton, &QPushButton::clicked, &dialog, &QDialog::reject);

  const bool accepted = dialog.exec() == QDialog::Accepted;
  if (hideWarning != nullptr) {
    *hideWarning = hideWarningBox->isChecked();
  }
  return accepted;
}

}  // namespace

ModListViewActions::ModListViewActions(OrganizerCore& core, FilterList& filters,
                                       CategoryFactory& categoryFactory,
                                       ModListView* view, PluginListView* pluginView,
                                       QObject* nxmReceiver)
    : QObject(view), m_core(core), m_filters(filters), m_categories(categoryFactory),
      m_view(view), m_pluginView(pluginView), m_parent(view->topLevelWidget()),
      m_receiver(nxmReceiver)
{}

int ModListViewActions::findInstallPriority(const QModelIndex& index) const
{
  int newPriority = -1;
  if (index.isValid() && index.data(ModList::IndexRole).isValid() &&
      m_view->sortColumn() == ModList::COL_PRIORITY) {
    auto mIndex = index.data(ModList::IndexRole).toInt();
    auto info   = ModInfo::getByIndex(mIndex);
    newPriority = m_core.currentProfile()->getModPriority(mIndex);
    if (info->isSeparator()) {

      auto isSeparator = [](const auto& p) {
        return ModInfo::getByIndex(p.second)->isSeparator();
      };

      auto& ibp = m_core.currentProfile()->getAllIndexesByPriority();

      // start right after/before the current priority and look for the next
      // separator
      if (m_view->sortOrder() == Qt::AscendingOrder) {
        auto it = std::find_if(ibp.find(newPriority + 1), ibp.end(), isSeparator);
        if (it != ibp.end()) {
          newPriority = it->first;
        } else {
          newPriority = -1;
        }
      } else {
        // a reverse iterator from an entry starts at the entry before it
        auto it = std::find_if(std::reverse_iterator{ibp.find(newPriority)}, ibp.rend(),
                               isSeparator);
        if (it != ibp.rend()) {
          newPriority = it->first + 1;
        } else {
          // create "before" priority 0, i.e. at the end in descending priority.
          newPriority = 0;
        }
      }
    }
  }

  return newPriority;
}

void ModListViewActions::installMod(const QString& archivePath,
                                    const QModelIndex& index) const
{
  try {
    QStringList section;
    const auto row = index.data(ModList::IndexRole);
    if (row.isValid() && m_view->sortColumn() == ModList::COL_PRIORITY) {
      auto target = ModInfo::getByIndex(row.toInt());
      if (target->isSeparator()) {
        section = {target->internalName(),
                   m_view->sortOrder() == Qt::AscendingOrder ? "asc" : "desc"};
      }
    }
    if (!archivePath.isEmpty()) {
      m_core.installArchive(archivePath, findInstallPriority(index), false, nullptr,
                            QString(), section);
      return;
    }

    QStringList extensions = m_core.installationManager()->getSupportedExtensions();
    for (auto iter = extensions.begin(); iter != extensions.end(); ++iter) {
      *iter = "*." + *iter;
    }

    // MO2 Revamped: several archives can be chosen; they install one after
    // another, in the order shown
    const auto canInsert = checkInsertTarget(m_view, index);
    QStringList paths = FileDialogMemory::getOpenFileNames(
        "installMod", m_parent, tr("Choose Mod"),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
        tr("Mod Archive").append(QString(" (%1)").arg(extensions.join(" "))), QSize(),
        true);
    if (paths.isEmpty() || !canInsert()) {
      return;
    }
    // the dialog gives them in the order they were clicked; by name reads
    // as the folder showed them
    paths.sort(Qt::CaseInsensitive);
    m_core.installArchives(paths, findInstallPriority(index), section);
  } catch (const std::exception& e) {
    reportError(e.what());
  }
}

void ModListViewActions::createEmptyMod(const QModelIndex& index) const
{
  const auto canInsert = checkInsertTarget(m_view, index);
  GuessedValue<QString> name;
  name.setFilter(&fixDirectoryName);

  while (name->isEmpty()) {
    bool ok = false;
    name.update(promptForModListName(
                    m_parent, tr("Create empty mod"),
                    tr("Create an empty mod"),
                    tr("Create an empty mod in this instance."),
                    tr("Enter a mod name"), tr("Create mod"),
                    &ok),
                GUESS_USER);
    if (!ok || !canInsert()) {
      return;
    }
  }

  // MO2 Revamped: names Windows can't create, and names that would make it a
  // backup or a separator
  if (ModInfo::isReservedDeviceName(name)) {
    reportError(tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
                    .arg(static_cast<const QString&>(name)));
    return;
  }
  if (ModInfo::isBackupName(name)) {
    reportError(tr("Names ending in \"_backup\" are for backups. Choose another name."));
    return;
  }
  if (ModInfo::isSeparatorName(name)) {
    reportError(
        tr("Names ending in \"_separator\" are for separators. Choose another name."));
    return;
  }
  if (ModInfo::isReservedModName(name)) {
    reportError(ModInfo::reservedModNameMessage(name));
    return;
  }

  if (m_core.modList()->getMod(name) != nullptr) {
    reportError(tr("A mod with this name already exists"));
    return;
  }

  // Resolve the row before creating any files. createMod can itself ask questions.
  const int newPriority = findInstallPriority(index);
  if (m_core.createMod(name) == nullptr) {
    return;
  }

  m_core.refresh();

  const auto mIndex = ModInfo::getIndex(name);
  if (newPriority >= 0) {
    m_core.modList()->changeModPriority(mIndex, newPriority);
  }

  m_view->scrollToAndSelect(
      m_view->indexModelToView(m_core.modList()->index(mIndex, 0)));
}

void ModListViewActions::createSeparator(const QModelIndex& index) const
{
  const auto canInsert = checkInsertTarget(m_view, index);
  GuessedValue<QString> name;
  name.setFilter(&fixDirectoryName);
  while (name->isEmpty()) {
    bool ok = false;
    name.update(promptForModListName(
                    m_parent, tr("Create separator"),
                    tr("Create a separator"),
                    tr("Separators help organize the mod list and do not "
                       "contain files."),
                    tr("Enter a separator name"), tr("Create separator"), &ok),
                GUESS_USER);
    if (!ok || !canInsert()) {
      return;
    }
  }
  if (ModInfo::isReservedDeviceName(name)) {
    reportError(tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
                    .arg(static_cast<const QString&>(name)));
    return;
  }

  // MO2 Revamped: the folder is "<name>_separator"; checking the bare name
  // stopped it when a mod had that name and missed a real duplicate separator
  const QString internalName = static_cast<const QString&>(name) + "_separator";
  if (auto* existing = m_core.modList()->getMod(internalName)) {
    if (existing->isSeparator()) {
      reportError(tr("There is already a separator with this name."));
    } else {
      reportError(tr("A mod with this name already exists"));
    }
    return;
  }

  QColor color;
  auto& colors = m_core.settings().colors();
  switch (colors.newSeparatorColor()) {
  case ColorSettings::NewSeparatorColor::Random:
    color = randomSeparatorColor();
    break;
  case ColorSettings::NewSeparatorColor::Choose: {
    QColorDialog dialog(m_parent);
    const DarkCustomColorSlots darkSlots;
    dialog.setOption(QColorDialog::ShowAlphaChannel);
    polishColorDialog(dialog);
    dialog.setCurrentColor(randomSeparatorColor());
    if (!dialog.exec() || !dialog.currentColor().isValid() || !canInsert()) {
      return;
    }
    color = dialog.currentColor();
    colors.setPreviousSeparatorColor(color);
    break;
  }
  case ColorSettings::NewSeparatorColor::Previous:
    color = colors.previousSeparatorColor().value_or(QColor());
    break;
  case ColorSettings::NewSeparatorColor::None:
    break;
  }
  name->append("_separator");

  int newPriority = -1;
  if (index.isValid() && m_view->sortColumn() == ModList::COL_PRIORITY) {
    newPriority =
        m_core.currentProfile()->getModPriority(index.data(ModList::IndexRole).toInt());

    // descending order, we need to fix the priority
    if (m_view->sortOrder() == Qt::DescendingOrder) {
      newPriority++;
    }
  }

  if (m_core.createMod(name) == nullptr) {
    return;
  }

  m_core.refresh();

  const auto mIndex = ModInfo::getIndex(name);
  if (newPriority >= 0) {
    m_core.modList()->changeModPriority(mIndex, newPriority);
  }

  if (color.isValid()) {
    ModInfo::getByIndex(mIndex)->setColor(color);
  }

  m_view->scrollToAndSelect(
      m_view->indexModelToView(m_core.modList()->index(mIndex, 0)));
}

void ModListViewActions::setAllMatchingModsEnabled(bool enabled) const
{
  // number of mods to enable / disable
  const auto counters = m_view->counters();
  const auto count    = enabled ? counters.visible.regular - counters.visible.active
                                : counters.visible.active;

  // Avoid opening a confirmation dialog when the action cannot change anything.
  if (count <= 0) {
    return;
  }

  const bool filterActive = m_view->isFilterActive();
  const QString windowTitle = enabled ? tr("Enable mods") : tr("Disable mods");
  const QString heading = enabled ? tr("Enable %n mod(s)?", nullptr, count)
                                  : tr("Disable %n mod(s)?", nullptr, count);
  const QString description = enabled
                                  ? (filterActive
                                         ? tr("This will enable disabled mods that "
                                              "match the current filter.")
                                         : tr("This will enable all disabled mods in "
                                              "the current profile."))
                                  : (filterActive
                                         ? tr("This will disable active mods that "
                                              "match the current filter.")
                                         : tr("This will disable all active mods in "
                                              "the current profile."));
  const QString acceptText = enabled ? tr("Enable mods") : tr("Disable mods");

  // retrieve visible mods from the model view
  const auto allIndex = m_view->indexViewToModel(flatIndex(m_view->model()));
  if (confirmBulkModToggle(m_parent, windowTitle, heading, description, acceptText)) {
    m_core.modList()->setActive(allIndex, enabled);
  }
}

void ModListViewActions::checkModsForUpdates() const
{
  bool checkingModsForUpdate = false;
  if (NexusInterface::instance().getAccessManager()->validated()) {
    checkingModsForUpdate =
        ModInfo::checkAllForUpdate(&m_core.pluginContainer(), m_receiver);
    NexusInterface::instance().requestEndorsementInfo(m_receiver, QVariant(),
                                                      QString());
    NexusInterface::instance().requestTrackingInfo(m_receiver, QVariant(), QString());
  } else {
    // MO2 Revamped: the Nexus sign-in (OAuth) or the API key
    if (GlobalSettings::hasNexusCredentials()) {
      m_core.doAfterLogin([=]() {
        checkModsForUpdates();
      });
      NexusInterface::instance().getAccessManager()->startStoredCheck();
    } else {
      const QString notice = tr("You are not currently authenticated with Nexus. Please do so "
                                "under Settings > Nexus.");
      log::warn("{}", notice);
      MessageDialog::showMessage(notice, m_parent);
    }
  }

  bool updatesAvailable = false;
  for (auto mod : m_core.modList()->allMods()) {
    ModInfo::Ptr modInfo = ModInfo::getByName(mod);
    if (modInfo != nullptr && modInfo->updateAvailable()) {
      updatesAvailable = true;
      break;
    }
  }

  if (updatesAvailable || checkingModsForUpdate) {
    m_filters.select(
        {{ModListSortProxy::TypeSpecial, CategoryFactory::UpdateAvailable, false}});
  }
}

void ModListViewActions::assignCategories() const
{
  if (!m_core.settings().nexus().categoryMappings() ||
      !CategoryFactory::instance().categoriesReadable()) {
    return;
  }
  if (!GlobalSettings::hideAssignCategoriesQuestion()) {
    bool hideWarning = false;
    if (!confirmCategoryAssignment(m_parent, &hideWarning)) {
      return;
    }
    if (hideWarning) {
      GlobalSettings::setHideAssignCategoriesQuestion(true);
    }
  }
  // MO2 Revamped: the mods it could not assign are counted and named at the end;
  // before, nothing happened to them and nothing said why
  int assigned = 0;
  QStringList withoutCategory;
  std::map<int, QStringList> unmapped;
  DownloadCategories downloads;
  for (auto mod : m_core.modList()->allMods()) {
    ModInfo::Ptr modInfo = ModInfo::getByName(mod);
    if (modInfo == nullptr || modInfo->isSeparator() || modInfo->isForeign() ||
        modInfo->isOverwrite() || modInfo->isBackup())
      continue;
    const int nexusCategory = downloads.resolve(*modInfo, m_core);
    if (nexusCategory <= 0) {
      withoutCategory << modInfo->name();
      continue;
    }
    int newCategory = CategoryFactory::instance().resolveNexusID(nexusCategory);
    // MO2 Revamped: 0 is "not mapped"; setting it gave the mod the "None"
    // category, which then counted as having one
    if (newCategory == 0) {
      unmapped[nexusCategory] << modInfo->name();
      continue;
    }
    // Distinct categories may have the same display name. Work on a copy
    // because setCategory changes the underlying set.
    const int id = CategoryFactory::instance().getCategoryID(newCategory);
    const auto previous = modInfo->getCategories();
    for (int category : previous) {
      if (category != id) {
        modInfo->setCategory(category, false);
      }
    }
    modInfo->setCategory(id, true);
    modInfo->setPrimaryCategory(id);
    ++assigned;
  }
  // the Category column, its sort and the category filters see the new ones
  if (m_core.modList()->rowCount() > 0) {
    m_core.modList()->notifyChange(0, m_core.modList()->rowCount() - 1);
  }

  if (withoutCategory.isEmpty() && unmapped.empty()) {
    return;
  }
  const auto someNames = [](QStringList names) {
    names.sort(Qt::CaseInsensitive);
    const qsizetype shown = 5;
    QString text          = names.mid(0, shown).join(", ");
    if (names.size() > shown) {
      text += tr(" and %n more", "", static_cast<int>(names.size() - shown));
    }
    return text;
  };
  QStringList lines;
  lines << tr("Categories assigned to %n mod(s).", "", assigned);
  if (!unmapped.empty()) {
    int count = 0;
    QStringList ids;
    QStringList names;
    for (const auto& [id, mods] : unmapped) {
      count += static_cast<int>(mods.size());
      ids << QString::number(id);
      names << mods;
    }
    lines << tr("%n mod(s) have a Nexus category that none of your categories is "
                "linked to (Nexus category %1): %2. Link it in the Categories "
                "window, in the \"Nexus categories\" column, then assign again.",
                "", count)
                 .arg(ids.join(", "), someNames(names));
  }
  if (!withoutCategory.isEmpty()) {
    lines << tr("%n mod(s) have no Nexus category saved: %1. Use \"Check for updates\" on "
                "them first, which reads it from Nexus.",
                "", static_cast<int>(withoutCategory.size()))
                 .arg(someNames(withoutCategory));
  }
  MessageDialog::showMessage(lines.join("\n\n"), m_parent);
}

void ModListViewActions::checkModsForUpdates(
    std::multimap<QString, int> const& IDs) const
{
  if (m_core.settings().network().offlineMode()) {
    return;
  }

  if (NexusInterface::instance().getAccessManager()->validated()) {
    ModInfo::manualUpdateCheck(m_receiver, IDs);
  } else {
    // MO2 Revamped: the Nexus sign-in (OAuth) or the API key
    if (GlobalSettings::hasNexusCredentials()) {
      m_core.doAfterLogin([=]() {
        checkModsForUpdates(IDs);
      });
      NexusInterface::instance().getAccessManager()->startStoredCheck();
    } else {
      const QString notice = tr("You are not currently authenticated with Nexus. Please do so "
                                "under Settings > Nexus.");
      log::warn("{}", notice);
      MessageDialog::showMessage(notice, m_parent);
    }
  }
}

void ModListViewActions::checkModsForUpdates(const QModelIndexList& indices) const
{
  std::multimap<QString, int> ids;
  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    ids.insert(std::make_pair<QString, int>(info->gameName(), info->nexusId()));
  }
  checkModsForUpdates(ids);
}

void ModListViewActions::exportModListCSV() const
{
  QDialog selection(m_parent);
  selection.setObjectName(QStringLiteral("ExportModListDialog"));
  selection.setWindowTitle(tr("Export mod list"));
  selection.setMinimumWidth(680);

  auto* rootLayout = new QVBoxLayout(&selection);
  rootLayout->setContentsMargins(16, 16, 16, 14);
  rootLayout->setSpacing(14);

  auto* header = new QWidget(&selection);
  header->setObjectName(QStringLiteral("exportHeader"));
  auto* headerLayout = new QVBoxLayout(header);
  headerLayout->setContentsMargins(0, 0, 0, 0);
  headerLayout->setSpacing(4);

  auto* heading = new QLabel(tr("Export mod list"), header);
  heading->setObjectName(QStringLiteral("exportTitle"));
  auto* csvDescription = new QLabel(
      tr("Choose which mods and columns to include. The CSV file can be opened "
         "in spreadsheet tools such as Excel or in online editors."),
      header);
  csvDescription->setObjectName(QStringLiteral("exportDescription"));
  csvDescription->setWordWrap(true);
  headerLayout->addWidget(heading);
  headerLayout->addWidget(csvDescription);
  rootLayout->addWidget(header);

  auto* optionsLayout = new QHBoxLayout;
  optionsLayout->setSpacing(14);

  auto* groupBoxRows = new QFrame(&selection);
  groupBoxRows->setObjectName(QStringLiteral("exportRowsGroup"));
  groupBoxRows->setAccessibleName(tr("Mod rows"));
  auto* rowsTitle = new QLabel(tr("Mod rows"), groupBoxRows);
  rowsTitle->setObjectName(QStringLiteral("fluentCardTitle"));
  auto* all = new QRadioButton(tr("All installed mods"), groupBoxRows);
  all->setObjectName(QStringLiteral("exportAllRows"));
  auto* active = new QRadioButton(
      tr("Active mods from the current profile"), groupBoxRows);
  active->setObjectName(QStringLiteral("exportActiveRows"));
  auto* visible = new QRadioButton(tr("Currently visible mods"), groupBoxRows);
  visible->setObjectName(QStringLiteral("exportVisibleRows"));

  auto* rowsLayout = new QVBoxLayout(groupBoxRows);
  rowsLayout->setContentsMargins(12, 10, 12, 11);
  rowsLayout->setSpacing(8);
  rowsLayout->addWidget(rowsTitle);
  rowsLayout->addWidget(all);
  rowsLayout->addWidget(active);
  rowsLayout->addWidget(visible);
  rowsLayout->addStretch(1);

  auto* buttonGroupRows = new QButtonGroup(&selection);
  buttonGroupRows->addButton(all, 0);
  buttonGroupRows->addButton(active, 1);
  buttonGroupRows->addButton(visible, 2);
  buttonGroupRows->button(0)->setChecked(true);

  auto* groupBoxColumns = new QFrame(&selection);
  groupBoxColumns->setObjectName(QStringLiteral("exportColumnsGroup"));
  groupBoxColumns->setAccessibleName(tr("CSV columns"));
  auto* columnsTitle = new QLabel(tr("CSV columns"), groupBoxColumns);
  columnsTitle->setObjectName(QStringLiteral("fluentCardTitle"));

  auto* mod_Priority = new QCheckBox(tr("Priority"), groupBoxColumns);
  mod_Priority->setObjectName(QStringLiteral("exportPriority"));
  mod_Priority->setChecked(true);
  auto* mod_Name = new QCheckBox(tr("Mod name"), groupBoxColumns);
  mod_Name->setObjectName(QStringLiteral("exportModName"));
  mod_Name->setChecked(true);
  auto* mod_Note = new QCheckBox(tr("Notes"), groupBoxColumns);
  mod_Note->setObjectName(QStringLiteral("exportNotes"));
  auto* mod_Status = new QCheckBox(tr("Status"), groupBoxColumns);
  mod_Status->setObjectName(QStringLiteral("exportStatus"));
  mod_Status->setChecked(true);
  auto* primary_Category = new QCheckBox(tr("Primary category"), groupBoxColumns);
  primary_Category->setObjectName(QStringLiteral("exportPrimaryCategory"));
  auto* nexus_ID = new QCheckBox(tr("Nexus ID"), groupBoxColumns);
  nexus_ID->setObjectName(QStringLiteral("exportNexusId"));
  auto* mod_Nexus_URL = new QCheckBox(tr("Nexus URL"), groupBoxColumns);
  mod_Nexus_URL->setObjectName(QStringLiteral("exportNexusUrl"));
  auto* mod_Version = new QCheckBox(tr("Version"), groupBoxColumns);
  mod_Version->setObjectName(QStringLiteral("exportVersion"));
  auto* install_Date = new QCheckBox(tr("Install date"), groupBoxColumns);
  install_Date->setObjectName(QStringLiteral("exportInstallDate"));
  auto* download_File_Name = new QCheckBox(tr("Download file name"), groupBoxColumns);
  download_File_Name->setObjectName(QStringLiteral("exportDownloadFileName"));

  auto* columnsLayout = new QGridLayout(groupBoxColumns);
  columnsLayout->setContentsMargins(12, 10, 12, 11);
  columnsLayout->setHorizontalSpacing(14);
  columnsLayout->setVerticalSpacing(6);
  columnsLayout->addWidget(columnsTitle, 0, 0, 1, 2);
  columnsLayout->addWidget(mod_Priority, 1, 0);
  columnsLayout->addWidget(mod_Name, 1, 1);
  columnsLayout->addWidget(mod_Status, 2, 0);
  columnsLayout->addWidget(mod_Note, 2, 1);
  columnsLayout->addWidget(primary_Category, 3, 0);
  columnsLayout->addWidget(nexus_ID, 3, 1);
  columnsLayout->addWidget(mod_Nexus_URL, 4, 0);
  columnsLayout->addWidget(mod_Version, 4, 1);
  columnsLayout->addWidget(install_Date, 5, 0);
  columnsLayout->addWidget(download_File_Name, 5, 1);
  columnsLayout->setColumnStretch(0, 1);
  columnsLayout->setColumnStretch(1, 1);
  columnsLayout->setRowStretch(6, 1);

  optionsLayout->addWidget(groupBoxRows, 1);
  optionsLayout->addWidget(groupBoxColumns, 2);
  rootLayout->addLayout(optionsLayout, 1);

  auto* buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                           &selection);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Export"));
  connect(buttons, SIGNAL(accepted()), &selection, SLOT(accept()));
  connect(buttons, SIGNAL(rejected()), &selection, SLOT(reject()));
  rootLayout->addWidget(buttons);

  // as tall as its options need
  selection.ensurePolished();
  selection.resize(760, selection.sizeHint().height());

  if (selection.exec() == QDialog::Accepted) {

    unsigned int numMods = ModInfo::getNumMods();
    int selectedRowID    = buttonGroupRows->checkedId();

    try {
      QBuffer buffer;
      buffer.open(QIODevice::ReadWrite);
      CSVBuilder builder(&buffer);
      builder.setEscapeMode(CSVBuilder::TYPE_STRING, CSVBuilder::QUOTE_ALWAYS);
      std::vector<std::pair<QString, CSVBuilder::EFieldType>> fields;
      if (mod_Priority->isChecked())
        fields.push_back(
            std::make_pair(QString("#Mod_Priority"), CSVBuilder::TYPE_STRING));
      if (mod_Status->isChecked())
        fields.push_back(
            std::make_pair(QString("#Mod_Status"), CSVBuilder::TYPE_STRING));
      if (mod_Name->isChecked())
        fields.push_back(std::make_pair(QString("#Mod_Name"), CSVBuilder::TYPE_STRING));
      if (mod_Note->isChecked())
        fields.push_back(std::make_pair(QString("#Note"), CSVBuilder::TYPE_STRING));
      if (primary_Category->isChecked())
        fields.push_back(
            std::make_pair(QString("#Primary_Category"), CSVBuilder::TYPE_STRING));
      if (nexus_ID->isChecked())
        fields.push_back(
            std::make_pair(QString("#Nexus_ID"), CSVBuilder::TYPE_INTEGER));
      if (mod_Nexus_URL->isChecked())
        fields.push_back(
            std::make_pair(QString("#Mod_Nexus_URL"), CSVBuilder::TYPE_STRING));
      if (mod_Version->isChecked())
        fields.push_back(
            std::make_pair(QString("#Mod_Version"), CSVBuilder::TYPE_STRING));
      if (install_Date->isChecked())
        fields.push_back(
            std::make_pair(QString("#Install_Date"), CSVBuilder::TYPE_STRING));
      if (download_File_Name->isChecked())
        fields.push_back(
            std::make_pair(QString("#Download_File_Name"), CSVBuilder::TYPE_STRING));

      builder.setFields(fields);

      builder.writeHeader();

      auto indexesByPriority = m_core.currentProfile()->getAllIndexesByPriority();
      for (auto& iter : indexesByPriority) {
        ModInfo::Ptr info = ModInfo::getByIndex(iter.second);
        bool enabled      = m_core.currentProfile()->modEnabled(iter.second);
        if ((selectedRowID == 1) && !enabled) {
          continue;
        } else if ((selectedRowID == 2) && !m_view->isModVisible(iter.second)) {
          continue;
        }
        std::vector<ModInfo::EFlag> flags = info->getFlags();
        if ((std::find(flags.begin(), flags.end(), ModInfo::FLAG_OVERWRITE) ==
             flags.end()) &&
            (std::find(flags.begin(), flags.end(), ModInfo::FLAG_BACKUP) ==
             flags.end())) {
          if (mod_Priority->isChecked())
            builder.setRowField("#Mod_Priority",
                                QString("%1").arg(iter.first, 4, 10, QChar('0')));
          if (mod_Status->isChecked())
            builder.setRowField("#Mod_Status", (enabled) ? "+" : "-");
          if (mod_Name->isChecked())
            builder.setRowField("#Mod_Name", info->name());
          if (mod_Note->isChecked())
            builder.setRowField("#Note",
                                QString("%1").arg(info->comments().remove(',')));
          if (primary_Category->isChecked())
            builder.setRowField(
                "#Primary_Category",
                (m_categories.categoryExists(info->primaryCategory()))
                    ? m_categories.getCategoryNameByID(info->primaryCategory())
                    : "");
          if (nexus_ID->isChecked())
            builder.setRowField("#Nexus_ID", info->nexusId());
          if (mod_Nexus_URL->isChecked())
            builder.setRowField("#Mod_Nexus_URL",
                                (info->nexusId() > 0)
                                    ? NexusInterface::instance().getModURL(
                                          info->nexusId(), info->gameName())
                                    : "");
          if (mod_Version->isChecked())
            builder.setRowField("#Mod_Version", info->version().canonicalString());
          if (install_Date->isChecked())
            builder.setRowField("#Install_Date",
                                info->creationTime().toString("yyyy/MM/dd HH:mm:ss"));
          if (download_File_Name->isChecked())
            builder.setRowField("#Download_File_Name", info->installationFile());

          builder.writeRow();
        }
      }

      SaveTextAsDialog saveDialog(m_parent);
      saveDialog.setText(buffer.data());
      saveDialog.exec();
    } catch (const std::exception& e) {
      reportError(tr("export failed: %1").arg(e.what()));
    }
  }
}

void ModListViewActions::displayModInformation(const QString& modName,
                                               ModInfoTabIDs tab) const
{
  unsigned int index = ModInfo::getIndex(modName);
  if (index == UINT_MAX) {
    log::error("failed to resolve mod name {}", modName);
    return;
  }

  ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
  displayModInformation(modInfo, index, tab);
}

void ModListViewActions::displayModInformation(unsigned int index,
                                               ModInfoTabIDs tab) const
{
  ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
  displayModInformation(modInfo, index, tab);
}

void ModListViewActions::displayModInformation(ModInfo::Ptr modInfo,
                                               unsigned int modIndex,
                                               ModInfoTabIDs tab) const
{
  std::vector<ModInfo::EFlag> flags = modInfo->getFlags();
  if (std::find(flags.begin(), flags.end(), ModInfo::FLAG_OVERWRITE) != flags.end()) {
    // this window stays open beside the main one, so other mods' dialogs can
    // open meanwhile and it doesn't take part in modInfoAboutToChange() until
    // it closes
    QDialog* dialog = m_parent->findChild<QDialog*>("__overwriteDialog");
    if (dialog != nullptr) {
      dialog->show();
      dialog->raise();
      dialog->activateWindow();
      return;
    }

    try {
      auto* overwrite = new OverwriteInfoDialog(modInfo, m_parent);
      overwrite->setObjectName("__overwriteDialog");
      connect(overwrite, &OverwriteInfoDialog::createModRequested, this, [this] {
        createModFromOverwrite();
      });
      connect(overwrite, &OverwriteInfoDialog::moveToModRequested, this, [this] {
        moveOverwriteContentToExistingMod();
      });
      dialog = overwrite;

      dialog->show();
      dialog->raise();
      dialog->activateWindow();
      connect(dialog, &QDialog::finished, [=]() {
        // it lives until the event loop comes back; don't find it again
        dialog->setObjectName(QString());
        if (m_core.modList()->modInfoAboutToChange(modInfo)) {
          m_core.modList()->modInfoChanged(modInfo);
        }
        dialog->deleteLater();
        m_core.refreshDirectoryStructure();
      });
    } catch (const std::exception& e) {
      reportError(tr("Failed to display overwrite dialog: %1").arg(e.what()));
    }
  } else {
    if (!m_core.modList()->modInfoAboutToChange(modInfo)) {
      log::debug("a different mod information dialog is open. If this is incorrect, "
                 "please restart MO2");
      return;
    }

    modInfo->saveMeta();

    // the dialog's tabs keep the mod's origin
    const OrganizerCore::StructureHold hold(m_core);
    ModInfoDialog dialog(m_core, m_core.pluginContainer(), modInfo, m_view, m_parent);
    connect(&dialog, &ModInfoDialog::originModified, this,
            &ModListViewActions::originModified);
    connect(&dialog, &ModInfoDialog::modChanged, [=](unsigned int index) {
      auto idx = m_view->indexModelToView(m_core.modList()->index(index, 0));
      m_view->selectionModel()->select(idx, QItemSelectionModel::ClearAndSelect |
                                                QItemSelectionModel::Rows);
      m_view->scrollTo(idx);
    });

    // Open the tab first if we want to use the standard indexes of the tabs.
    if (tab != ModInfoTabIDs::None) {
      dialog.selectTab(tab);
    }

    dialog.exec();

    modInfo->saveMeta();
    m_core.modList()->modInfoChanged(modInfo);
  }

  // MO2 Revamped: a mod named "data" would find (and turn off) the game's own
  // origin here
  const bool reservedName =
      !modInfo->isOverwrite() && ModInfo::isReservedModName(modInfo->name());
  if (m_core.currentProfile()->modEnabled(modIndex) && !modInfo->isForeign() &&
      !reservedName) {
    if (m_core.directoryStructure()->originExists(ToWString(modInfo->name()))) {
      FilesOrigin& origin =
          m_core.directoryStructure()->getOriginByName(ToWString(modInfo->name()));
      origin.enable(false);

      m_core.directoryRefresher()->addModToStructure(
          m_core.directoryStructure(), modInfo->name(),
          m_core.currentProfile()->getModPriority(modIndex), modInfo->absolutePath(),
          modInfo->stealFiles(), modInfo->archives());
      DirectoryRefresher::cleanStructure(m_core.directoryStructure());
      m_core.directoryStructure()->getFileRegister()->sortOrigins();
      m_core.refreshLists();
    }
  }
}

void ModListViewActions::sendModsToTop(const QModelIndexList& indexes) const
{
  m_core.modList()->changeModsPriority(indexes, Profile::MinimumPriority);
}

void ModListViewActions::sendModsToBottom(const QModelIndexList& indexes) const
{
  m_core.modList()->changeModsPriority(indexes, Profile::MaximumPriority);
}

void ModListViewActions::sendModsToPriority(const QModelIndexList& indexes) const
{
  bool ok;
  int priority = QInputDialog::getInt(m_parent, tr("Set priority"),
                                      tr("Set the priority of the selected mods"),
                                      indexes.isEmpty()
                                          ? 0
                                          : indexes[0].data(ModList::PriorityRole).toInt(),
                                      0, std::numeric_limits<int>::max(), 1, &ok);
  if (!ok)
    return;

  m_core.modList()->changeModsPriority(indexes, priority);
}

void ModListViewActions::sendModsToSeparator(const QModelIndexList& indexes) const
{
  QStringList separators;
  const auto& ibp = m_core.currentProfile()->getAllIndexesByPriority();
  for (const auto& [priority, index] : ibp) {
    if (index < ModInfo::getNumMods()) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
      if (modInfo->isSeparator()) {
        separators << modInfo->name().chopped(
            10);  // chops the "_separator" away from the name
      }
    }
  }

  // in descending order, reverse the separator
  if (m_view->sortColumn() == ModList::COL_PRIORITY &&
      m_view->sortOrder() == Qt::DescendingOrder) {
    std::reverse(separators.begin(), separators.end());
  }

  ListDialog dialog(m_parent);
  dialog.setWindowTitle(tr("Choose a separator"));
  dialog.setChoices(separators);

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString result = dialog.getChoice();
  if (result.isEmpty()) {
    return;
  }

  const auto sepPriority =
      m_core.currentProfile()->getModPriority(ModInfo::getIndex(result + "_separator"));

  auto isSeparator = [](const auto& p) {
    return ModInfo::getByIndex(p.second)->isSeparator();
  };

  // start right after/before the current priority and look for the next
  // separator
  int priority = -1;
  if (m_view->sortColumn() != ModList::COL_PRIORITY ||
      m_view->sortOrder() == Qt::AscendingOrder) {
    auto it = std::find_if(ibp.find(sepPriority + 1), ibp.end(), isSeparator);
    if (it != ibp.end()) {
      priority = it->first;
    } else {
      priority = Profile::MaximumPriority;
    }
  } else {
    // a reverse iterator from the separator starts at the entry before it (and
    // is already the end for a separator at priority 0)
    auto it = std::find_if(std::reverse_iterator{ibp.find(sepPriority)}, ibp.rend(),
                           isSeparator);
    if (it != ibp.rend()) {
      priority = it->first + 1;
    } else {
      // create "before" priority 0, i.e. at the end in descending priority.
      priority = Profile::MinimumPriority;
    }
  }

  // when the priority of a single mod is incremented, we need to shift the
  // target priority, otherwise we will miss the target by one
  if (indexes.size() == 1 &&
      indexes[0].data(ModList::PriorityRole).toInt() < sepPriority) {
    priority--;
  }

  m_core.modList()->changeModsPriority(indexes, priority);
}

void ModListViewActions::sendModsToFirstConflict(const QModelIndexList& indexes) const
{
  std::set<unsigned int> conflicts;

  for (auto& idx : indexes) {
    if (!idx.data(ModList::IndexRole).isValid()) {
      continue;
    }
    auto info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    conflicts.insert(info->getModOverwrite().begin(), info->getModOverwrite().end());
  }

  std::set<int> priorities;
  std::transform(conflicts.begin(), conflicts.end(),
                 std::inserter(priorities, priorities.end()), [=](auto index) {
                   return m_core.currentProfile()->getModPriority(index);
                 });

  if (!priorities.empty()) {
    m_core.modList()->changeModsPriority(indexes, *priorities.begin());
  }
}

void ModListViewActions::sendModsToLastConflict(const QModelIndexList& indexes) const
{
  std::set<unsigned int> conflicts;

  for (auto& idx : indexes) {
    if (!idx.data(ModList::IndexRole).isValid()) {
      continue;
    }
    auto info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    conflicts.insert(info->getModOverwritten().begin(),
                     info->getModOverwritten().end());
  }

  std::set<int> priorities;
  std::transform(conflicts.begin(), conflicts.end(),
                 std::inserter(priorities, priorities.end()), [=](auto index) {
                   return m_core.currentProfile()->getModPriority(index);
                 });

  if (!priorities.empty()) {
    m_core.modList()->changeModsPriority(indexes, *priorities.rbegin());
  }
}

void ModListViewActions::renameMod(const QModelIndex& index) const
{
  try {
    // the menu can open from any column of the row; asked for, so even right
    // after a double click
    m_view->m_doubleClick.invalidate();
    m_view->edit(m_view->indexModelToView(index.sibling(index.row(), ModList::COL_NAME)));
  } catch (const std::exception& e) {
    reportError(tr("failed to rename mod: %1").arg(e.what()));
  }
}

void ModListViewActions::removeMods(const QModelIndexList& indices) const
{
  const int max_items = 20;

  try {
    if (indices.size() > 1) {
      QString mods;
      QStringList modNames;

      int i = 0;
      for (auto& idx : indices) {
        QString name = idx.data().toString();
        if (!ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt())->isRegular()) {
          continue;
        }

        // adds an item for the mod name until `i` reaches `max_items`, which
        // adds one "..." item; subsequent mods are not shown on the list but
        // are still added to `modNames` below so they can be removed correctly

        if (i < max_items) {
          mods += "<li>" + name + "</li>";
        } else if (i == max_items) {
          mods += "<li>...</li>";
        }

        modNames.append(
            ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt())->name());
        ++i;
      }
      // MO2 Revamped: nothing that can be removed (Overwrite, DLC): no empty
      // question
      if (modNames.isEmpty()) {
        return;
      }
      if (QMessageBox::question(
              m_parent, tr("Confirm"),
              tr("Remove the following mods? Their folders go to the Recycle "
                 "Bin.<br><ul>%1</ul>")
                  .arg(mods),
              // Enter keeps the mods, as in the other deletions
              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
        // use mod names instead of indexes because those become invalid during the
        // removal
        DownloadManager::startDisableDirWatcher();
        // MO2 Revamped: the watcher comes back even when a removal throws
        const auto watcherBack = qScopeGuard([] {
          DownloadManager::endDisableDirWatcher();
        });
        // MO2 Revamped: all at once, one Recycle Bin operation and one profile
        // update instead of one of each per mod
        m_core.modList()->removeModsForce(modNames);
      }
    } else if (!indices.isEmpty()) {
      m_core.modList()->removeRow(indices[0].data(ModList::IndexRole).toInt(),
                                  QModelIndex());
    }
    m_view->updateModCount();
    m_pluginView->updatePluginCount();
  } catch (const std::exception& e) {
    reportError(tr("failed to remove mod: %1").arg(e.what()));
  }
}

void ModListViewActions::ignoreMissingData(const QModelIndexList& indices) const
{
  for (auto& idx : indices) {
    int row_idx       = idx.data(ModList::IndexRole).toInt();
    ModInfo::Ptr info = ModInfo::getByIndex(row_idx);
    info->markValidated(true);
    m_core.modList()->notifyChange(row_idx);
  }
}

void ModListViewActions::setIgnoreUpdate(const QModelIndexList& indices,
                                         bool ignore) const
{
  for (auto& idx : indices) {
    int modIdx        = idx.data(ModList::IndexRole).toInt();
    ModInfo::Ptr info = ModInfo::getByIndex(modIdx);
    info->ignoreUpdate(ignore);
    m_core.modList()->notifyChange(modIdx);
  }
}

void ModListViewActions::changeVersioningScheme(const QModelIndex& index) const
{
  if (QMessageBox::question(
          m_parent, tr("Continue?"),
          tr("The versioning scheme decides which version is considered newer than "
             "another.\n"
             "This function will guess the versioning scheme under the assumption that "
             "the installed version is outdated."),
          QMessageBox::Yes | QMessageBox::Cancel) == QMessageBox::Yes) {

    ModInfo::Ptr info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());

    bool success = false;

    static VersionInfo::VersionScheme schemes[] = {
        VersionInfo::SCHEME_REGULAR, VersionInfo::SCHEME_DECIMALMARK,
        VersionInfo::SCHEME_NUMBERSANDLETTERS};

    for (int i = 0;
         i < sizeof(schemes) / sizeof(VersionInfo::VersionScheme) && !success; ++i) {
      VersionInfo verOld(info->version().canonicalString(), schemes[i]);
      VersionInfo verNew(info->newestVersion().canonicalString(), schemes[i]);
      if (verOld < verNew) {
        info->setVersion(verOld);
        info->setNewestVersion(verNew);
        success = true;
      }
    }
    if (!success) {
      QMessageBox::information(
          m_parent, tr("Versioning scheme"),
          tr("No versioning scheme makes %1 newer than %2, so nothing was changed.")
              .arg(info->newestVersion().canonicalString())
              .arg(info->version().canonicalString()),
          QMessageBox::Ok);
    }
  }
}

void ModListViewActions::markConverted(const QModelIndexList& indices) const
{
  for (auto& idx : indices) {
    int modIdx        = idx.data(ModList::IndexRole).toInt();
    ModInfo::Ptr info = ModInfo::getByIndex(modIdx);
    info->markConverted(true);
    m_core.modList()->notifyChange(modIdx);
  }
}

void ModListViewActions::visitOnNexus(const QModelIndexList& indices) const
{
  if (indices.size() > 10) {
    if (QMessageBox::question(m_parent, tr("Opening Nexus links"),
                              tr("You are trying to open %1 links to Nexus Mods.  Are "
                                 "you sure you want to do this?")
                                  .arg(indices.size()),
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
  }

  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    int modID         = info->nexusId();
    QString gameName  = info->gameName();
    if (modID > 0) {
      shell::Open(QUrl(NexusInterface::instance().getModURL(modID, gameName)));
    } else {
      log::error("mod '{}' has no nexus id", info->name());
    }
  }
}

void ModListViewActions::visitWebPage(const QModelIndexList& indices) const
{
  if (indices.size() > 10) {
    if (QMessageBox::question(m_parent, tr("Opening web pages"),
                              tr("You are trying to open %1 Web Pages.  Are you sure "
                                 "you want to do this?")
                                  .arg(indices.size()),
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
  }

  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());

    const auto url = info->parseCustomURL();
    if (url.isValid()) {
      shell::Open(url);
    }
  }
}

void ModListViewActions::visitNexusOrWebPage(const QModelIndexList& indices) const
{
  if (indices.size() > 10) {
    if (QMessageBox::question(m_parent, tr("Opening web pages"),
                              tr("You are trying to open %1 Web Pages.  Are you sure "
                                 "you want to do this?")
                                  .arg(indices.size()),
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
  }

  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    if (!info) {
      log::error("mod {} not found", idx.data(ModList::IndexRole).toInt());
      continue;
    }

    int modID        = info->nexusId();
    QString gameName = info->gameName();
    const auto url   = info->parseCustomURL();

    if (url.isValid()) {
      shell::Open(url);
    } else if (modID > 0) {
      shell::Open(QUrl(NexusInterface::instance().getModURL(modID, gameName)));
    } else {
      log::error("mod '{}' has no valid link", info->name());
    }
  }
}

void ModListViewActions::reinstallMod(const QModelIndex& index) const
{
  ModInfo::Ptr modInfo = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
  auto& downloads = *m_core.downloadManager();
  auto path = ReinstallArchive::resolve(*modInfo, downloads);
  if (path.isEmpty()) {
    const auto reason = modInfo->installationFile().isEmpty()
        ? tr("MO2 doesn't know which download this mod came from, so it can't "
             "reinstall it.")
        : tr("The download this mod was installed from is no "
             "longer in the downloads folder.");
    const auto title = tr("Choose Mod") + " - " + modInfo->name();
    if (QMessageBox::information(m_parent, title, reason,
                                 QMessageBox::Open | QMessageBox::Cancel,
                                 QMessageBox::Cancel) != QMessageBox::Open) {
      return;
    }
    auto extensions = m_core.installationManager()->getSupportedExtensions();
    for (auto& ext : extensions) {
      ext.prepend("*.");
    }
    path = FileDialogMemory::getOpenFileName(
        "reinstallMod", m_parent, title, downloads.getOutputDirectory(),
        tr("Mod Archive").append(QString(" (%1)").arg(extensions.join(" "))));
    if (!QFileInfo(path).isFile()) {
      return;
    }
  }
  m_core.installMod(path, -1, true, modInfo, modInfo->name());
}

namespace
{

struct CopyJob
{
  // relative to the source, parents first
  QStringList folders;
  std::vector<std::pair<QString, qint64>> files;
  qint64 totalBytes = 0;
  // the first folder that couldn't be listed, and Windows' reason
  QString unreadable;
  DWORD error = ERROR_SUCCESS;
};

std::wstring longPath(const QString& native);

// whether Windows lists the folder: Qt's lists of one it can't read are empty,
// as those of an empty folder
DWORD listingError(const QString& folder)
{
  WIN32_FIND_DATAW data;
  const HANDLE search = ::FindFirstFileW(
      longPath(QDir::toNativeSeparators(folder + "/*")).c_str(), &data);
  if (search == INVALID_HANDLE_VALUE) {
    // the root of a drive with nothing on it has no entry at all
    const DWORD e = ::GetLastError();
    return e == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : e;
  }
  ::FindClose(search);
  return ERROR_SUCCESS;
}

// what is under `root`; links to folders are left out, as uibase's copyDir()
// does, since they could make the copy endless
void collectCopyJob(const QString& root, const QString& relative, CopyJob& job)
{
  const QDir dir(relative.isEmpty() ? root : QString(root + "/" + relative));
  const QString prefix = relative.isEmpty() ? QString() : QString(relative + "/");

  if (const DWORD e = listingError(dir.path()); e != ERROR_SUCCESS) {
    if (job.unreadable.isEmpty()) {
      job.unreadable = dir.path();
      job.error      = e;
    }
    return;
  }

  for (const QFileInfo& file :
       dir.entryInfoList(QDir::Files | QDir::Hidden | QDir::System)) {
    job.files.emplace_back(prefix + file.fileName(), file.size());
    job.totalBytes += file.size();
  }

  for (const QFileInfo& folder : dir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot |
                                                   QDir::Hidden | QDir::System)) {
    if (folder.isSymLink() || folder.isJunction()) {
      log::warn("not copying the link '{}'", folder.absoluteFilePath());
      continue;
    }
    const QString sub = prefix + folder.fileName();
    job.folders.append(sub);
    collectCopyJob(root, sub, job);
  }
}

struct CopyProgress
{
  QProgressDialog* dialog = nullptr;
  qint64 done             = 0;
  qint64 total            = 0;
  int shown               = -1;

  void show(qint64 current)
  {
    const int value =
        total > 0 ? static_cast<int>(std::min<qint64>(999, current * 1000 / total)) : 0;
    if (value != shown) {
      shown = value;
      dialog->setValue(value);
    }
  }
};

DWORD CALLBACK copyProgressRoutine(LARGE_INTEGER, LARGE_INTEGER transferred,
                                   LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE,
                                   HANDLE, LPVOID data)
{
  auto* progress = static_cast<CopyProgress*>(data);
  progress->show(progress->done + transferred.QuadPart);
  return progress->dialog->wasCanceled() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

// MO2 Revamped: MO2 isn't long path aware, so a path past MAX_PATH reaches
// Win32 only with the \\?\ prefix (Qt's own file functions add it themselves)
std::wstring longPath(const QString& native)
{
  std::wstring path = native.toStdWString();
  if (path.size() < MAX_PATH - 12 || path.starts_with(L"\\\\?\\")) {
    return path;
  }
  if (path.starts_with(L"\\\\")) {
    return L"\\\\?\\UNC\\" + path.substr(2);
  }
  if (path.size() > 2 && path[1] == L':') {
    return L"\\\\?\\" + path;
  }
  return path;
}

void setHiddenFolder(const QString& path, bool hidden)
{
  const std::wstring native = longPath(QDir::toNativeSeparators(path));
  const DWORD attributes    = ::GetFileAttributesW(native.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    return;
  }
  ::SetFileAttributesW(native.c_str(), hidden ? (attributes | FILE_ATTRIBUTE_HIDDEN)
                                              : (attributes & ~FILE_ATTRIBUTE_HIDDEN));
}

}  // namespace

ModListViewActions::CopyResult
ModListViewActions::copyFolder(QWidget* parent, const QString& source,
                               const QString& target, const QString& label,
                               QString* error)
{
  auto fail = [error](const QString& message) {
    log::error("{}", message);
    if (error != nullptr) {
      *error = message;
    }
    return CopyResult::Failed;
  };

  const QFileInfo targetInfo(target);
  const QDir targetParent = targetInfo.absoluteDir();

  // beside the target, on the same drive, so it is renamed rather than copied
  // again; hidden, as the mod list only reads folders that aren't, so a refresh
  // in the meantime doesn't take it for a mod
  QString temp;
  for (int n = 1; temp.isEmpty() || QFileInfo::exists(temp); ++n) {
    temp = targetParent.absoluteFilePath(
        QStringLiteral(".%1.copying%2").arg(targetInfo.fileName(), QString::number(n)));
  }
  if (!QDir().mkpath(temp)) {
    return fail(tr("The folder %1 could not be created.")
                    .arg(QDir::toNativeSeparators(temp)));
  }
  setHiddenFolder(temp, true);
  const auto cleanup = qScopeGuard([&temp] {
    if (!temp.isEmpty() && !QDir(temp).removeRecursively()) {
      log::error("could not remove the unfinished copy {}", temp);
    }
  });

  CopyJob job;
  collectCopyJob(QDir::cleanPath(source), {}, job);
  // MO2 Revamped: a folder it couldn't read was copied as an empty one, and the
  // copy (a mod's backup) reported as made
  if (!job.unreadable.isEmpty()) {
    return fail(tr("%1 could not be copied: %2")
                    .arg(QDir::toNativeSeparators(job.unreadable),
                         QString::fromStdWString(formatSystemMessage(job.error))));
  }

  QProgressDialog dialog(label, tr("Cancel"), 0, 1000, parent);
  dialog.setWindowTitle(tr("Copying"));
  dialog.setWindowModality(Qt::WindowModal);
  dialog.setMinimumDuration(500);
  dialog.setAutoClose(false);
  dialog.setAutoReset(false);
  dialog.setValue(0);

  for (const QString& folder : job.folders) {
    if (!QDir().mkpath(temp + "/" + folder)) {
      return fail(tr("The folder %1 could not be created.")
                      .arg(QDir::toNativeSeparators(temp + "/" + folder)));
    }
  }

  CopyProgress progress{&dialog, 0, job.totalBytes};
  for (const auto& [file, size] : job.files) {
    // small files don't reach the progress routine often enough for Cancel
    if (dialog.isVisible()) {
      QCoreApplication::processEvents();
    }
    if (dialog.wasCanceled()) {
      return CopyResult::Cancelled;
    }

    const QString from = QDir::toNativeSeparators(QDir::cleanPath(source) + "/" + file);
    const QString to   = QDir::toNativeSeparators(temp + "/" + file);
    BOOL cancel        = FALSE;
    if (!::CopyFileExW(longPath(from).c_str(), longPath(to).c_str(),
                       copyProgressRoutine, &progress, &cancel,
                       COPY_FILE_FAIL_IF_EXISTS)) {
      const auto e = ::GetLastError();
      if (e == ERROR_REQUEST_ABORTED || dialog.wasCanceled()) {
        return CopyResult::Cancelled;
      }
      return fail(tr("%1 could not be copied: %2")
                      .arg(from, QString::fromStdWString(formatSystemMessage(e))));
    }
    progress.done += size;
    progress.show(progress.done);
  }

  if (!QFileInfo::exists(target)) {
    // Windows may hold the new folder for a moment (an indexer, an antivirus)
    bool renamed = QDir().rename(temp, target);
    if (!renamed) {
      ::Sleep(200);
      renamed = QDir().rename(temp, target);
    }
    if (!renamed) {
      return fail(tr("The copy could not be named %1.")
                      .arg(QDir::toNativeSeparators(target)));
    }
    temp.clear();
    setHiddenFolder(target, false);
    return CopyResult::Copied;
  }

  // into a folder that is already there: what it has stays (the meta.ini of a
  // mod just created, for one), the rest moves in file by file, so folders both
  // have (textures, meshes) are merged rather than skipped
  QStringList moved;
  QStringList madeFolders;
  auto undo = [&] {
    // what already moved in goes back out: all of it came from this copy
    for (auto it = moved.crbegin(); it != moved.crend(); ++it) {
      const QString path = target + "/" + *it;
      if (!QFile::rename(path, temp + "/" + *it)) {
        QFile::remove(path);
      }
    }
    for (auto it = madeFolders.crbegin(); it != madeFolders.crend(); ++it) {
      QDir().rmdir(target + "/" + *it);
    }
  };

  for (const QString& folder : job.folders) {
    const QString destination = target + "/" + folder;
    if (QFileInfo(destination).isDir()) {
      continue;
    }
    if (!QDir().mkdir(destination)) {
      undo();
      return fail(tr("The folder %1 could not be created.")
                      .arg(QDir::toNativeSeparators(destination)));
    }
    madeFolders.append(folder);
  }

  for (const auto& [file, size] : job.files) {
    const QString destination = target + "/" + file;
    if (QFileInfo::exists(destination)) {
      continue;
    }
    if (!QFile::rename(temp + "/" + file, destination)) {
      undo();
      return fail(tr("%1 could not be moved into %2.")
                      .arg(QDir::toNativeSeparators(temp + "/" + file),
                           QDir::toNativeSeparators(target)));
    }
    moved.append(file);
  }
  return CopyResult::Copied;
}

void ModListViewActions::createBackup(const QModelIndex& index) const
{
  ModInfo::Ptr modInfo = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
  QString backupDirectory =
      m_core.installationManager()->generateBackupName(modInfo->absolutePath());

  // MO2 Revamped: a copy that stopped half way showed as a real backup; it is
  // made under a hidden name and named only when complete, with a progress
  // dialog that can cancel it
  QString error;
  const auto result =
      copyFolder(m_parent, modInfo->absolutePath(), backupDirectory,
                 tr("Backing up \"%1\"…").arg(modInfo->name()), &error);
  if (result == CopyResult::Failed) {
    QMessageBox::information(m_parent, tr("Failed"),
                             tr("Failed to create backup.") + QStringLiteral("\n\n") +
                                 error);
  }
  if (result != CopyResult::Copied) {
    return;
  }
  m_core.refresh();
  m_view->updateModCount();
}

void ModListViewActions::restoreHiddenFiles(const QModelIndexList& indices) const
{
  const int max_items = 20;

  QFlags<FileRenamer::RenameFlags> flags = FileRenamer::UNHIDE;
  flags |= FileRenamer::MULTIPLE;

  FileRenamer renamer(m_parent, flags);

  FileRenamer::RenameResults result = FileRenamer::RESULT_OK;
  // the mods whose files may have been renamed
  std::vector<unsigned int> restored;

  // multi selection
  if (indices.size() > 1) {

    QStringList modNames;
    for (auto& idx : indices) {

      ModInfo::Ptr modInfo = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
      const auto flags     = modInfo->getFlags();

      if (!modInfo->isRegular() ||
          std::find(flags.begin(), flags.end(), ModInfo::FLAG_HIDDEN_FILES) ==
              flags.end()) {
        continue;
      }

      modNames.append(idx.data(Qt::DisplayRole).toString());
    }

    QString mods = "<li>" + modNames.mid(0, max_items).join("</li><li>") + "</li>";
    if (modNames.size() > max_items) {
      mods += "<li>...</li>";
    }

    if (QMessageBox::question(
            m_parent, tr("Confirm"),
            tr("Restore all hidden files in the following mods?<br><ul>%1</ul>")
                .arg(mods),
            QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {

      for (auto& idx : indices) {

        ModInfo::Ptr modInfo =
            ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());

        const auto flags = modInfo->getFlags();
        if (std::find(flags.begin(), flags.end(), ModInfo::FLAG_HIDDEN_FILES) !=
            flags.end()) {
          const QString modDir = modInfo->absolutePath();

          auto partialResult = restoreHiddenFilesRecursive(renamer, modDir);
          restored.push_back(idx.data(ModList::IndexRole).toInt());

          if (partialResult == FileRenamer::RESULT_CANCEL) {
            result = FileRenamer::RESULT_CANCEL;
            break;
          }
          // MO2 Revamped: a disabled mod has no origin, and getOriginByName()
          // throws for it
          const std::wstring originName = ToWString(modInfo->internalName());
          if (m_core.directoryStructure()->originExists(originName)) {
            emit originModified(
                m_core.directoryStructure()->getOriginByName(originName).getID());
          }
        }
      }
    }
  } else if (!indices.isEmpty()) {
    // single selection
    ModInfo::Ptr modInfo =
        ModInfo::getByIndex(indices[0].data(ModList::IndexRole).toInt());
    const QString modDir = modInfo->absolutePath();

    const QString displayName = indices[0].data(Qt::DisplayRole).toString();
    if (QMessageBox::question(
            m_parent, tr("Restore hidden files"),
            tr("Restore hidden files in \"%1\"?").arg(displayName),
            QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Ok) {

      result = restoreHiddenFilesRecursive(renamer, modDir);
      restored.push_back(indices[0].data(ModList::IndexRole).toInt());

      // MO2 Revamped: a disabled mod has no origin, and getOriginByName() throws
      const std::wstring originName = ToWString(modInfo->internalName());
      if (m_core.directoryStructure()->originExists(originName)) {
        emit originModified(
            m_core.directoryStructure()->getOriginByName(originName).getID());
      }
    }
  }

  // MO2 Revamped: or the hidden files icon stayed until a refresh
  if (!restored.empty()) {
    m_core.modFilesRenamed(restored);
  }

  if (result == FileRenamer::RESULT_CANCEL) {
    log::debug("Restoring hidden files operation cancelled");
  } else {
    log::debug("Finished restoring hidden files");
  }
}

void ModListViewActions::setTracked(const QModelIndexList& indices, bool tracked) const
{
  m_core.loggedInAction(m_parent, [=] {
    for (auto& idx : indices) {
      ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt())->track(tracked);
    }
  });
}

void ModListViewActions::setEndorsed(const QModelIndexList& indices,
                                     bool endorsed) const
{
  m_core.loggedInAction(m_parent, [=] {
    if (indices.size() > 1) {
      MessageDialog::showMessage(
          tr("Endorsing multiple mods will take a while. Please wait..."), m_parent);
    }

    for (auto& idx : indices) {
      ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt())->endorse(endorsed);
    }
  });
}

void ModListViewActions::willNotEndorsed(const QModelIndexList& indices) const
{
  for (auto& idx : indices) {
    ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt())->setNeverEndorse();
  }
}

void ModListViewActions::remapCategory(const QModelIndexList& indices) const
{
  if (!m_core.settings().nexus().categoryMappings() ||
      !CategoryFactory::instance().categoriesReadable()) {
    return;
  }
  DownloadCategories downloads;
  for (auto& idx : indices) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    if (!modInfo || modInfo->isSeparator() || modInfo->isForeign() ||
        modInfo->isOverwrite() || modInfo->isBackup())
      continue;

    const int categoryID = downloads.resolve(*modInfo, m_core);
    if (categoryID <= 0) {
      continue;
    }
    unsigned int categoryIndex = CategoryFactory::instance().resolveNexusID(categoryID);
    // MO2 Revamped: also one of the mod's categories, as meta.ini reads back, and
    // the list is told: until a restart the category filters missed the mod
    if (categoryIndex != 0) {
      const int id = CategoryFactory::instance().getCategoryID(categoryIndex);
      modInfo->setCategory(id, true);
      modInfo->setPrimaryCategory(id);
      m_core.modList()->notifyChange(idx.data(ModList::IndexRole).toInt());
    }
  }
}

void ModListViewActions::setColor(const QModelIndexList& indices,
                                  const QModelIndex& refIndex) const
{
  auto& settings       = m_core.settings();
  ModInfo::Ptr modInfo = ModInfo::getByIndex(refIndex.data(ModList::IndexRole).toInt());

  QColorDialog dialog(m_parent);
  // after the dialog, to be undone before Qt saves the colors as it closes
  const DarkCustomColorSlots darkSlots;
  dialog.setOption(QColorDialog::ShowAlphaChannel);
  polishColorDialog(dialog);

  QColor currentColor = modInfo->color();
  if (currentColor.isValid()) {
    dialog.setCurrentColor(currentColor);
  } else if (auto c = settings.colors().previousSeparatorColor()) {
    dialog.setCurrentColor(*c);
  }

  if (!dialog.exec())
    return;

  currentColor = dialog.currentColor();
  if (!currentColor.isValid())
    return;

  settings.colors().setPreviousSeparatorColor(currentColor);

  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    info->setColor(currentColor);
  }
  refreshColorMarks();
}

void ModListViewActions::resetColor(const QModelIndexList& indices) const
{
  for (auto& idx : indices) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    info->setColor(QColor());
  }
  m_core.settings().colors().removePreviousSeparatorColor();
  refreshColorMarks();
}

void ModListViewActions::refreshColorMarks() const
{
  // a separator's color is also a mark on the scroll bar, and setting one
  // tells no model
  if (auto* bar = dynamic_cast<ViewMarkingScrollBar*>(m_view->verticalScrollBar())) {
    bar->invalidateMarks();
  }
}

void ModListViewActions::setCategories(
    ModInfo::Ptr mod, const std::vector<std::pair<int, bool>>& categories) const
{
  for (auto& [id, enabled] : categories) {
    mod->setCategory(id, enabled);
  }
}

void ModListViewActions::setCategoriesIf(
    ModInfo::Ptr mod, ModInfo::Ptr ref,
    const std::vector<std::pair<int, bool>>& categories) const
{
  for (auto& [id, enabled] : categories) {
    if (ref->categorySet(id) != enabled) {
      mod->setCategory(id, enabled);
    }
  }
}

void ModListViewActions::setCategories(
    const QModelIndexList& selected, const QModelIndex& ref,
    const std::vector<std::pair<int, bool>>& categories) const
{
  ModInfo::Ptr refMod = ModInfo::getByIndex(ref.data(ModList::IndexRole).toInt());
  if (selected.size() > 1) {
    for (auto& idx : selected) {
      if (idx.row() != ref.row()) {
        setCategoriesIf(ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt()),
                        refMod, categories);
      }
    }
    setCategories(refMod, categories);
  } else if (!selected.isEmpty()) {
    // for single mod selections, just do a replace
    setCategories(refMod, categories);
  }

  for (auto& idx : selected) {
    m_core.modList()->notifyChange(idx.data(ModList::IndexRole).toInt());
  }

  // reset the selection manually - still needed
  auto viewIndices = m_view->indexModelToView(selected);
  for (auto& idx : viewIndices) {
    m_view->selectionModel()->select(idx, QItemSelectionModel::Select |
                                              QItemSelectionModel::Rows);
  }
}

void ModListViewActions::setPrimaryCategory(const QModelIndexList& selected,
                                            int category, bool force)
{
  for (auto& idx : selected) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    if (force || info->categorySet(category)) {
      info->setCategory(category, true);
      info->setPrimaryCategory(category);
      // MO2 Revamped: the list is told, or it kept showing, sorting and
      // filtering by the previous one
      m_core.modList()->notifyChange(idx.data(ModList::IndexRole).toInt());
    }
  }

  // reset the selection manually - still needed
  auto viewIndices = m_view->indexModelToView(selected);
  for (auto& idx : viewIndices) {
    m_view->selectionModel()->select(idx, QItemSelectionModel::Select |
                                              QItemSelectionModel::Rows);
  }
}

void ModListViewActions::openExplorer(const QModelIndexList& index) const
{
  for (auto& idx : index) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx.data(ModList::IndexRole).toInt());
    if (!info->isForeign()) {
      shell::Explore(info->absolutePath());
    }
  }
}

void ModListViewActions::restoreBackup(const QModelIndex& index) const
{
  QRegularExpression backupRegEx("(.*)_backup[0-9]*$");
  ModInfo::Ptr modInfo = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
  auto match           = backupRegEx.match(modInfo->name());
  if (match.hasMatch()) {
    QString regName = match.captured(1);
    QDir modDir(QDir::fromNativeSeparators(m_core.settings().paths().mods()));
    if (!modDir.exists(regName) ||
        (QMessageBox::question(
             m_parent, tr("Overwrite?"),
             tr("This will replace the existing mod \"%1\". Continue?").arg(regName),
             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)) {
      // the mod goes aside and is only removed once the backup is in its place:
      // a file in use can stop any of these steps
      QString aside;
      if (modDir.exists(regName)) {
        aside = regName + "_replaced";
        for (int i = 1; modDir.exists(aside); ++i) {
          aside = regName + "_replaced" + QString::number(i);
        }
        if (!modDir.rename(regName, aside)) {
          reportError(tr("The backup wasn't restored: a file of \"%1\" may be in use. "
                         "Nothing was changed.")
                          .arg(regName));
          return;
        }
      }

      if (!modDir.rename(modInfo->absolutePath(), modDir.absoluteFilePath(regName))) {
        const bool putBack = aside.isEmpty() || modDir.rename(aside, regName);
        reportError(putBack ? tr("The backup wasn't restored: a file in it may be in use. "
                                 "\"%1\" was left as it was.")
                                  .arg(regName)
                            : tr("The backup wasn't restored, and \"%1\" could not be put "
                                 "back. It is safe in the mods folder as \"%2\".")
                                  .arg(regName, aside));
      } else if (!aside.isEmpty() &&
                 // MO2 Revamped: shellDelete() deleted for good where there is no
                 // Recycle Bin and said yes when a file in use was skipped
                 !shellRemove({modDir.absoluteFilePath(aside)}, true, m_parent)
                      .removed()) {
        reportError(tr("The backup was restored, but the old \"%1\" could not be removed. "
                       "It is in the mods folder as \"%2\".")
                        .arg(regName, aside));
      }
      m_core.refresh();
      m_view->updateModCount();
    }
  }
}

bool ModListViewActions::moveOverwriteContentsTo(const QString& absolutePath) const
{
  ModInfo::Ptr overwriteInfo = ModInfo::getOverwrite();
  bool successful =
      shellMove((QDir::toNativeSeparators(overwriteInfo->absolutePath()) + "\\*"),
                (QDir::toNativeSeparators(absolutePath)), false, m_parent);

  if (successful) {
    MessageDialog::showMessage(
        tr("Files from Overwrite were moved to the selected mod."), m_parent);
  } else {
    const auto e = GetLastError();
    log::error("Move operation failed: {}", formatSystemMessage(e));
    if (e != ERROR_CANCELLED) {
      reportError(tr("Files could not be moved from Overwrite: %1").arg(formatSystemMessage(e)));
    }
  }

  return successful;
}

void ModListViewActions::createModFromOverwrite() const
{
  GuessedValue<QString> name;
  name.setFilter(&fixDirectoryName);

  while (name->isEmpty()) {
    bool ok;
    name.update(
        QInputDialog::getText(
            m_parent, tr("Create mod"),
            tr("This will move all files from Overwrite into a new, regular mod.\n"
               "Please enter a name:"),
            QLineEdit::Normal, "", &ok),
        GUESS_USER);
    if (!ok) {
      return;
    }
  }

  // MO2 Revamped: Windows can't make folders named CON, nul.txt, Com1...
  if (ModInfo::isReservedDeviceName(name)) {
    reportError(tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
                    .arg(static_cast<const QString&>(name)));
    return;
  }

  if (ModInfo::isReservedModName(name)) {
    reportError(ModInfo::reservedModNameMessage(name));
    return;
  }

  if (m_core.modList()->getMod(name) != nullptr) {
    reportError(tr("A mod with this name already exists"));
    return;
  }

  // MO2 Revamped: a folder that Replace set aside waits until the files are in
  // the new mod; before, it went to the Recycle Bin first, and a move that failed
  // (a file in use) left neither
  const IModInterface* newMod = m_core.createMod(name, false);
  if (newMod == nullptr) {
    return;
  }

  const QString modPath = newMod->absolutePath();
  if (moveOverwriteContentsTo(modPath)) {
    m_core.finishCreatedMod(true);
  } else {
    QDir modDir(modPath);
    const auto entries = modDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot |
                                          QDir::Hidden | QDir::System);
    if (entries == QStringList{QStringLiteral("meta.ini")}) {
      // nothing came over: the replaced mod is put back, or no empty mod is left
      if (m_core.createdModReplaced()) {
        m_core.finishCreatedMod(false);
      } else if (m_core.createdModIsNew()) {
        modDir.removeRecursively();
      }
    } else if (m_core.createdModReplaced()) {
      // part of Overwrite is in the new mod now, which stays; the replaced
      // version can't go back in its place, so it goes to the Recycle Bin
      reportError(tr("Only some files were moved from Overwrite into \"%1\"; the rest "
                     "are still in Overwrite. The previous version of the mod goes "
                     "to the Recycle Bin.")
                      .arg(static_cast<const QString&>(name)));
      m_core.finishCreatedMod(true);
    }
  }

  m_core.refresh();
}

void ModListViewActions::moveOverwriteContentToExistingMod() const
{
  QStringList mods;
  auto indexesByPriority = m_core.currentProfile()->getAllIndexesByPriority();
  for (auto& iter : indexesByPriority) {
    if ((iter.second != UINT_MAX)) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(iter.second);
      // MO2 Revamped: no backups, which the lookup below doesn't find: choosing
      // one did nothing
      if (!modInfo->isSeparator() && !modInfo->isForeign() && !modInfo->isOverwrite() &&
          !modInfo->isBackup()) {
        mods << modInfo->name();
      }
    }
  }

  ListDialog dialog(m_parent);
  dialog.setWindowTitle(tr("Choose a destination mod"));
  dialog.setChoices(mods);

  if (dialog.exec() == QDialog::Accepted) {
    QString result = dialog.getChoice();
    if (!result.isEmpty()) {

      QString modAbsolutePath;

      for (const auto& mod : m_core.modList()->allModsByProfilePriority()) {
        if (result.compare(mod) == 0) {
          ModInfo::Ptr modInfo = ModInfo::getByIndex(ModInfo::getIndex(mod));
          modAbsolutePath      = modInfo->absolutePath();
          break;
        }
      }

      if (modAbsolutePath.isNull()) {
        log::warn("Mod {} has not been found, for some reason", result);
        return;
      }

      moveOverwriteContentsTo(modAbsolutePath);
      m_core.refresh();
    }
  }
}

void ModListViewActions::clearOverwrite() const
{
  ModInfo::Ptr modInfo = ModInfo::getOverwrite();
  if (modInfo) {
    QDir overwriteDir(modInfo->absolutePath());
    if (QMessageBox::question(
            m_parent, tr("Clear Overwrite files?"),
            tr("This will move every file and folder to the Recycle Bin:\n\n%1\n\n"
               "Move anything you want to keep into a mod before continuing.")
                .arg(overwriteDir.absolutePath()),
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel) == QMessageBox::Yes) {
      QStringList delList;
      for (auto f :
           overwriteDir.entryList(QDir::AllDirs | QDir::Files | QDir::Hidden |
                                  QDir::System | QDir::NoDotAndDotDot))
        delList.push_back(overwriteDir.absoluteFilePath(f));
      // MO2 Revamped: shellDelete() deleted for good where there is no Recycle
      // Bin and said yes when a file in use was skipped
      const auto removal = shellRemove(delList, true, m_parent);
      if (removal.removed()) {
        emit overwriteCleared();
        m_core.refresh();
      } else {
        log::error("clearing Overwrite left {} (error {})",
                   removal.remaining.join(", "), removal.error);
        if (!removal.aborted) {
          reportError(tr("Some files in Overwrite couldn't be removed. Close programs "
                         "using them and try again."));
        }
        m_core.refresh();
      }
    }
  }
}
