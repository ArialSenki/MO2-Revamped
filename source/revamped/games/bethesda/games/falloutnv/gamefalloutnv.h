// MO2 Revamped: Fallout New Vegas, on the Bethesda game framework.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
//
// Replaces MO2's game_falloutNV plugin: the same game to MO2 (name, short
// names, IDs, settings, folders, lists), written on the framework. The game is
// its definition; only the Steam ID needs code.
#pragma once

#include "core/bethesdagame.h"
#include "diagnose/memorydiagnose.h"

#include <iplugindiagnose.h>

namespace mo2r::bethesda
{

class FalloutNVGame : public BethesdaGame, public MOBase::IPluginDiagnose
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginGame MOBase::IPluginFileMapper
                   MOBase::IPluginDiagnose)
  // the old plugin's IID; MO2 loads either the same way
  Q_PLUGIN_METADATA(IID "org.tannin.GameFalloutNV" FILE "gamefalloutnv.json")

public:
  FalloutNVGame();

  // the Steam store's PCR (Polish, Czech, Russian) edition has its own app
  QString steamAPPId() const override;

public:  // IPluginDiagnose
  std::vector<unsigned int> activeProblems() const override;
  QString shortDescription(unsigned int key) const override;
  QString fullDescription(unsigned int key) const override;
  bool hasGuidedFix(unsigned int) const override { return false; }
  void startGuidedFix(unsigned int) const override {}

private:
  static constexpr unsigned int ProblemMemory = 1;

  MemoryDiagnose m_MemoryDiagnose;
};

}  // namespace mo2r::bethesda
