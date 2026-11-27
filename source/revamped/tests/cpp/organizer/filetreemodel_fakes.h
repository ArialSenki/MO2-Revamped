// MO2 Revamped: a stand-in for the core filetreemodel.cpp asks for the directory structure and
// whether MO2 parses archives (not shipped). coverage.ps1 force-includes this into every
// translation unit of filetreemodel_test, and its include guard keeps the real header out.
#pragma once

#define ORGANIZERCORE_H

#include "shared/directoryentry.h"

class FakeTreeSettings
{
public:
  bool parsing = false;
  bool archiveParsing() const { return parsing; }
};

class OrganizerCore
{
public:
  MOShared::DirectoryEntry* directory = nullptr;
  FakeTreeSettings m_settings;

  MOShared::DirectoryEntry* directoryStructure() const { return directory; }
  const FakeTreeSettings& settings() const { return m_settings; }
};
