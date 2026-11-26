/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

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

// The counters and timers a directory refresh collects. They live apart from
// directoryrefresher.cpp (which needs OrganizerCore) because the file register
// and the origins fill them in.
#include "fileregisterfwd.h"

#include <QString>
#include <QStringList>

#include <cstring>

using namespace MOShared;

DirectoryStats::DirectoryStats()
{
  std::memset(this, 0, sizeof(DirectoryStats));
}

DirectoryStats& DirectoryStats::operator+=(const DirectoryStats& o)
{
  dirTimes += o.dirTimes;
  fileTimes += o.fileTimes;
  sortTimes += o.sortTimes;

  subdirLookupTimes += o.subdirLookupTimes;
  addDirectoryTimes += o.addDirectoryTimes;

  filesLookupTimes += o.filesLookupTimes;
  addFileTimes += o.addFileTimes;
  addOriginToFileTimes += o.addOriginToFileTimes;
  addFileToOriginTimes += o.addFileToOriginTimes;
  addFileToRegisterTimes += o.addFileToRegisterTimes;

  originExists += o.originExists;
  originCreate += o.originCreate;
  originsNeededEnabled += o.originsNeededEnabled;

  subdirExists += o.subdirExists;
  subdirCreate += o.subdirCreate;

  fileExists += o.fileExists;
  fileCreate += o.fileCreate;
  filesInsertedInRegister += o.filesInsertedInRegister;
  filesAssignedInRegister += o.filesAssignedInRegister;

  return *this;
}

std::string DirectoryStats::csvHeader()
{
  QStringList sl = {"dirTimes",
                    "fileTimes",
                    "sortTimes",
                    "subdirLookupTimes",
                    "addDirectoryTimes",
                    "filesLookupTimes",
                    "addFileTimes",
                    "addOriginToFileTimes",
                    "addFileToOriginTimes",
                    "addFileToRegisterTimes",
                    "originExists",
                    "originCreate",
                    "originsNeededEnabled",
                    "subdirExists",
                    "subdirCreate",
                    "fileExists",
                    "fileCreate",
                    "filesInsertedInRegister",
                    "filesAssignedInRegister"};

  return sl.join(",").toStdString();
}

std::string DirectoryStats::toCsv() const
{
  QStringList oss;

  auto s = [](auto ns) {
    return ns.count() / 1000.0 / 1000.0 / 1000.0;
  };

  oss << QString::number(s(dirTimes)) << QString::number(s(fileTimes))
      << QString::number(s(sortTimes))

      << QString::number(s(subdirLookupTimes)) << QString::number(s(addDirectoryTimes))

      << QString::number(s(filesLookupTimes)) << QString::number(s(addFileTimes))
      << QString::number(s(addOriginToFileTimes))
      << QString::number(s(addFileToOriginTimes))
      << QString::number(s(addFileToRegisterTimes))

      << QString::number(originExists) << QString::number(originCreate)
      << QString::number(originsNeededEnabled)

      << QString::number(subdirExists) << QString::number(subdirCreate)

      << QString::number(fileExists) << QString::number(fileCreate)
      << QString::number(filesInsertedInRegister)
      << QString::number(filesAssignedInRegister);

  return oss.join(",").toStdString();
}
