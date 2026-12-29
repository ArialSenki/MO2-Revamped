// MO2 Revamped: Bethesda game framework, the 4 GB patch warning.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
//
// New Vegas is a 32-bit program its maker left at 2 GB of memory; with mods it
// runs out and closes. The "4 GB" patches set one bit of the exe, in the game
// folder or in a mod's Root folder. This says when neither exe has it.
#pragma once

#include <QString>
#include <QStringView>

#include <vector>

namespace mo2r::bethesda
{

class BethesdaGame;

// source texts in the game's translation context
struct MemoryProblemTexts
{
  const char* shortText;
  const char* fullText;  // %1: the game's exe
};

class MemoryDiagnose
{
public:
  // setting: the game's bool setting that turns the check on
  MemoryDiagnose(const BethesdaGame* game, unsigned int key, const MemoryProblemTexts& texts,
                 QStringView setting = u"memory_patch_check");

  void addActiveProblems(std::vector<unsigned int>& problems) const;

  // empty for another key
  QString shortDescription(unsigned int key) const;
  QString fullDescription(unsigned int key) const;

private:
  // the exe the game starts with can only use 2 GB
  bool limited() const;

  const BethesdaGame* m_Game;
  unsigned int m_Key;
  MemoryProblemTexts m_Texts;
  QStringView m_Setting;
};

}  // namespace mo2r::bethesda
