#include "organizerinstallhost.h"

#include "categories.h"
#include "fluentdialogs.h"
#include "installationdecisions.h"
#include "iplugingame.h"
#include "modinfo.h"
#include "nexuscategorygame.h"
#include "nexusinterface.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "queryoverwritedialog.h"
#include "scriptextendersetup.h"
#include "settings.h"
#include "shared/util.h"
#include "winrarfallback.h"
#include <iplugininstaller.h>
#include <scriptextender.h>

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

using namespace MOBase;
using namespace MOShared;

OrganizerInstallHost::OrganizerInstallHost(OrganizerCore& core) : m_Core(core) {}

void OrganizerInstallHost::setPluginContainer(const PluginContainer* pluginContainer)
{
  m_PluginContainer = pluginContainer;
}

std::unique_ptr<Archive> OrganizerInstallHost::createArchive()
{
  return CreateArchive();
}

std::vector<IPluginInstaller*> OrganizerInstallHost::installers() const
{
  return m_PluginContainer->plugins<IPluginInstaller>();
}

bool OrganizerInstallHost::isInstallerEnabled(IPluginInstaller* installer) const
{
  return m_PluginContainer->isEnabled(installer);
}

bool OrganizerInstallHost::keepBackupOnInstall() const
{
  return Settings::instance().keepBackupOnInstall();
}

void OrganizerInstallHost::setKeepBackupOnInstall(bool keep)
{
  Settings::instance().setKeepBackupOnInstall(keep);
}

std::optional<int> OrganizerInstallHost::categoryFor(int nexusCategory,
                                                      const QString& gameName) const
{
  const auto& factory = CategoryFactory::instance();
  if (!InstallDecisions::canMapCategory(nexusCategory,
                                        Settings::instance().nexus().categoryMappings(),
                                        factory.categoriesReadable()) ||
      !NexusCategoryGame::matches(m_Core.managedGame(), gameName)) {
    return std::nullopt;
  }
  const auto index = factory.resolveNexusID(nexusCategory);
  if (index == 0U || index >= factory.numCategories()) {
    return std::nullopt;
  }
  return factory.getCategoryID(index);
}

void OrganizerInstallHost::parseNexusFileName(const QString& fileName, QString& modName,
                                              int& modID, QString& version) const
{
  NexusInterface::parseCurrentNexusFileName(fileName, modName, modID, version);
}

void OrganizerInstallHost::interpretNexusFileName(const QString& fileName,
                                                  QString& modName, int& modID) const
{
  NexusInterface::interpretNexusFileName(fileName, modName, modID, false);
}

std::optional<QString>
OrganizerInstallHost::installationFileOf(const QString& modName) const
{
  unsigned int idx = ModInfo::getIndex(modName);
  if (idx == UINT_MAX) {
    return std::nullopt;
  }
  return ModInfo::getByIndex(idx)->installationFile();
}

void OrganizerInstallHost::setRepository(const QString& modName,
                                         const QString& repository)
{
  unsigned int idx = ModInfo::getIndex(modName);
  if (idx != UINT_MAX) {
    ModInfo::Ptr info = ModInfo::getByIndex(idx);
    info->setRepository(repository);
  }
}

// asks for one line of text: a Fluent content dialog with the field and what
// is wrong with the text under it (problem returns that, or nothing); nullopt when
// cancelled
std::optional<QString>
OrganizerInstallHost::askText(QWidget* parent, const QString& title, const QString& text,
                              const QString& label, const QString& value, bool password,
                              std::function<QString(const QString&)> problem)
{

  FluentContentDialog dlg(parent, QStringLiteral("InstallTextDialog"), title, text);
  auto* caption = new QLabel(label, &dlg);
  caption->setObjectName(QStringLiteral("instanceNameLabel"));
  auto* edit = new QLineEdit(value, &dlg);
  edit->setEchoMode(password ? QLineEdit::Password : QLineEdit::Normal);
  edit->selectAll();
  caption->setBuddy(edit);
  auto* error = new QLabel(&dlg);
  error->setObjectName(QStringLiteral("instanceNameValidation"));
  error->setWordWrap(true);
  error->hide();
  dlg.body()->addWidget(caption);
  dlg.body()->addWidget(edit);
  dlg.body()->addWidget(error);
  // a taller window keeps the label right above its field
  dlg.body()->addStretch(1);

  auto* ok     = dlg.addButton(QObject::tr("OK"), true);
  auto* cancel = dlg.addButton(QObject::tr("Cancel"));
  QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);

  auto check = [&] {
    const QString wrong = problem ? problem(edit->text().trimmed()) : QString();
    error->setText(wrong);
    error->setVisible(!wrong.isEmpty());
    ok->setEnabled(wrong.isEmpty() && (password ? !edit->text().isEmpty()
                                                : !edit->text().trimmed().isEmpty()));
  };
  QObject::connect(edit, &QLineEdit::textChanged, &dlg, check);
  check();

  dlg.resize(460, dlg.sizeHint().height());
  if (dlg.exec() != QDialog::Accepted) {
    return std::nullopt;
  }
  return password ? edit->text() : edit->text().trimmed();
}

std::optional<IInstallHost::OverwriteAnswer>
OrganizerInstallHost::askOverwrite(QWidget* parent, const QString& modName, bool backup)
{
  if (m_Core.settings().instanceValue(
          QStringLiteral("Settings/replaceWithoutAsking"), {}).toBool()) {
    return OverwriteAnswer{OverwriteAction::Replace, backup};
  }
  QueryOverwriteDialog overwriteDialog(parent, backup ? QueryOverwriteDialog::BACKUP_YES
                                                      : QueryOverwriteDialog::BACKUP_NO);
  overwriteDialog.setModName(modName);
  if (!overwriteDialog.exec()) {
    return std::nullopt;
  }
  OverwriteAnswer answer;
  switch (overwriteDialog.action()) {
  case QueryOverwriteDialog::ACT_MERGE:
    answer.action = OverwriteAction::Merge;
    break;
  case QueryOverwriteDialog::ACT_REPLACE:
    answer.action = OverwriteAction::Replace;
    break;
  case QueryOverwriteDialog::ACT_RENAME:
    answer.action = OverwriteAction::Rename;
    break;
  default:
    answer.action = OverwriteAction::None;
    break;
  }
  answer.backup = overwriteDialog.backup();
  return answer;
}

void OrganizerInstallHost::notify(QWidget* parent, const QString& title,
                                  const QString& text)
{
  FluentContentDialog notice(parent, QStringLiteral("ScriptExtenderRetiredDialog"), title,
                             text);
  auto* ok = notice.addButton(QObject::tr("OK"), true);
  QObject::connect(ok, &QPushButton::clicked, &notice, &QDialog::accept);
  notice.exec();
}

bool OrganizerInstallHost::moveToRecycleBin(const QStringList& paths, QWidget* parent)
{
  return shellRemove(paths, true, parent).removed();
}

QString OrganizerInstallHost::findWinRAR()
{
  return WinRARFallback::findWinRAR();
}

QString OrganizerInstallHost::winrarVersion(const QString& winrar)
{
  return WinRARFallback::version(winrar);
}

bool OrganizerInstallHost::winrarPatched(const QString& winrar)
{
  return WinRARFallback::isPatched(winrar);
}

bool OrganizerInstallHost::winrarExtract(QWidget* parent, const QString& winrar,
                                         const QString& archivePath,
                                         const QString& destination, QString& error,
                                         bool& incomplete)
{
  return WinRARFallback::extract(parent, winrar, archivePath, destination, error,
                                 incomplete);
}

std::shared_ptr<const ScriptExtender> OrganizerInstallHost::scriptExtender()
{
  if (m_Core.managedGame() == nullptr) {
    return nullptr;
  }
  return m_Core.gameFeatures().gameFeature<ScriptExtender>();
}

QString OrganizerInstallHost::scriptExtenderName(const ScriptExtender& extender)
{
  return ScriptExtenderSetup::displayName(extender);
}

QString OrganizerInstallHost::scriptExtenderPrefix(const ScriptExtender& extender)
{
  return ScriptExtenderSetup::filePrefix(extender);
}

QDir OrganizerInstallHost::scriptExtenderDir(const ScriptExtender& extender)
{
  return ScriptExtenderSetup::loaderDir(extender);
}

std::optional<ScriptExtenderSetup::Layout>
OrganizerInstallHost::detectScriptExtender(std::shared_ptr<IFileTree> tree,
                                           const ScriptExtender& extender)
{
  return ScriptExtenderSetup::detect(tree, extender);
}

ScriptExtenderSetup::Choice
OrganizerInstallHost::askScriptExtender(QWidget* parent, const ScriptExtender& extender,
                                        const ScriptExtenderSetup::Layout& layout)
{
  return ScriptExtenderSetup::ask(parent, extender, *m_Core.managedGame(), layout);
}

QString OrganizerInstallHost::copyScriptExtender(
    const QList<QPair<QString, QString>>& files, const QDir& gameDir,
    const QString& prefix, QStringList* removed)
{
  return ScriptExtenderSetup::copyToGame(files, gameDir, prefix, removed);
}

void OrganizerInstallHost::showScriptExtenderSteps(QWidget* parent,
                                                   const ScriptExtender& extender,
                                                   const QDir& gameDir,
                                                   const QStringList& fileNames,
                                                   const QString& problem)
{
  ScriptExtenderSetup::showManualSteps(parent, extender, gameDir, fileNames, problem);
}

void OrganizerInstallHost::recordScriptExtender(const QString& modPath,
                                                const QDir& gameDir,
                                                const QStringList& fileNames)
{
  ScriptExtenderSetup::writeRecord(modPath, gameDir, fileNames);
}
