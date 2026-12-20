// MO2 Revamped: Bethesda game framework, the 4 GB patch warning.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
#include "memorydiagnose.h"

#include "core/bethesdagame.h"
#include "util/peheader.h"

#include <imodinterface.h>
#include <imodlist.h>
#include <imoinfo.h>

#include <QFileInfo>

namespace mo2r::bethesda
{

MemoryDiagnose::MemoryDiagnose(const BethesdaGame* game, unsigned int key,
                               const MemoryProblemTexts& texts, QStringView setting)
    : m_Game(game), m_Key(key), m_Texts(texts), m_Setting(setting)
{}

bool MemoryDiagnose::limited() const
{
  MOBase::IOrganizer* organizer = m_Game->organizer();
  const QString exe             = m_Game->binaryName();
  // an exe that can't be read says nothing
  if (largeAddressAware(m_Game->gameDirectory().absoluteFilePath(exe)).value_or(true)) {
    return false;
  }
  // an active mod's Root folder replaces it at launch; the older patch is a
  // program of its own that starts the game with the memory unlocked
  MOBase::IModList* mods = organizer->modList();
  const QString loader   = QStringLiteral("fnv4gb.exe");
  if (m_Game->gameDirectory().exists(loader)) {
    return false;
  }
  for (const QString& name : mods->allModsByProfilePriority()) {
    if ((mods->state(name) & MOBase::IModList::STATE_ACTIVE) == 0) {
      continue;
    }
    const MOBase::IModInterface* mod = mods->getMod(name);
    if (mod == nullptr) {
      continue;
    }
    const QString root = mod->absolutePath() + QStringLiteral("/Root/");
    if (largeAddressAware(root + exe).value_or(false) || QFileInfo::exists(root + loader)) {
      return false;
    }
  }
  return true;
}

void MemoryDiagnose::addActiveProblems(std::vector<unsigned int>& problems) const
{
  MOBase::IOrganizer* organizer = m_Game->organizer();
  if (organizer == nullptr || organizer->managedGame() != m_Game ||
      !organizer->pluginSetting(m_Game->name(), m_Setting.toString()).toBool()) {
    return;
  }
  if (limited()) {
    problems.push_back(m_Key);
  }
}

QString MemoryDiagnose::shortDescription(unsigned int key) const
{
  return key == m_Key ? m_Game->translate(m_Texts.shortText) : QString();
}

QString MemoryDiagnose::fullDescription(unsigned int key) const
{
  return key == m_Key ? m_Game->translate(m_Texts.fullText).arg(m_Game->binaryName())
                      : QString();
}

}  // namespace mo2r::bethesda
