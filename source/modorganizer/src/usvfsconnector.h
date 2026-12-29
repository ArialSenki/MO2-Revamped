/*
Copyright (C) 2015 Sebastian Herbord. All rights reserved.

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

#ifndef USVFSCONNECTOR_H
#define USVFSCONNECTOR_H

#include "envdump.h"
#include "executableinfo.h"
#include <QDebug>
#include <QFile>
#include <QList>
#include <QString>
#include <QThread>
#include <atomic>
#include <exception>
#include <filemapping.h>
#include <log.h>
#include <usvfsparameters.h>

class LogWorker : public QThread
{

  Q_OBJECT

public:
  LogWorker();
  ~LogWorker();

public slots:

  void process();
  void exit();

signals:

  void finished();

private:
  std::string m_Buffer;
  std::atomic_bool m_QuitRequested;
  QFile m_LogFile;
};

class UsvfsConnectorException : public std::exception
{

public:
  UsvfsConnectorException(const QString& text)
      : std::exception(), m_Message(text.toLocal8Bit())
  {}

  virtual const char* what() const throw() { return m_Message.constData(); }

private:
  QByteArray m_Message;
};

class UsvfsConnector : public QObject
{

  Q_OBJECT

public:
  UsvfsConnector();
  ~UsvfsConnector();

  void updateMapping(const MappingType& mapping);

  // MO2 Revamped: true while updateMapping() runs. Its progress window keeps
  // the event loop going, so a second start (a click, a shortcut) could come in
  // and clear the mappings the first one is making; it is turned away
  bool isUpdatingMapping() const { return m_UpdatingMapping; }

  void updateParams(MOBase::log::Levels logLevel, env::CoreDumpTypes coreDumpType,
                    const QString& crashDumpsPath, std::chrono::seconds spawnDelay,
                    QString executableBlacklist, const QStringList& skipFileSuffixes,
                    const QStringList& skipDirectories);

  void updateForcedLibraries(
      const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries);

private:
  LogWorker m_LogWorker;
  QThread m_WorkerThread;
  bool m_UpdatingMapping = false;
};

std::vector<HANDLE> getRunningUSVFSProcesses();

#endif  // USVFSCONNECTOR_H
