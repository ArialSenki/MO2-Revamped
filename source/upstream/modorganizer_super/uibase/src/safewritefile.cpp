/*
Copyright (C) 2014 Sebastian Herbord. All rights reserved.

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

#include "safewritefile.h"
#include "log.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QStorageInfo>
#include <QString>

#include <Windows.h>
#include <atomic>
#include <string>

namespace MOBase
{

SafeWriteFile::SafeWriteFile(const QString& fileName) : m_FileName(fileName)
{
  if (!m_TempFile.open()) {
    const auto av =
        static_cast<double>(QStorageInfo(QDir::tempPath()).bytesAvailable());

    log::error("failed to create temporary file for '{}', error {} ('{}'), "
               "temp path is '{}', {:.3f}GB available",
               m_FileName, m_TempFile.error(), m_TempFile.errorString(),
               QDir::tempPath(), (av / 1024 / 1024 / 1024));

    QString errorMsg =
        QObject::tr(
            "Failed to save '%1', could not create a temporary file: %2 (error %3)")
            .arg(m_FileName)
            .arg(m_TempFile.errorString())
            .arg(m_TempFile.error());

    throw Exception(errorMsg);
  }  // cov-exclude: the compiler gives the brace after a throw a line of its own that never runs
}

QFile* SafeWriteFile::operator->()
{
  Q_ASSERT(m_TempFile.isOpen());
  return &m_TempFile;
}

namespace
{
// numbers the copies made beside a file, so two saves never share a name
std::atomic<unsigned long long> besideCount{0};

// a file another program holds for a moment (an antivirus scan, a game reading
// its plugin list) is tried again a few times before the save fails
bool moveOver(const std::wstring& from, const std::wstring& to, DWORD& error)
{
  for (int attempt = 0;; ++attempt) {
    if (::MoveFileExW(from.c_str(), to.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      return true;
    }
    error = ::GetLastError();
    const bool held = error == ERROR_SHARING_VIOLATION ||
                      error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
    if (!held || attempt >= 4) {
      return false;
    }
    ::Sleep(50);
  }
}

// a write to `file` failed since it opened. Kept on the file itself: a seek that works
// clears the error, and hash() seeks before commit() does
constexpr const char* FailedWrite = "mo2rFailedWrite";
bool failedWrite(QFile& file)
{
  if (file.error() != QFileDevice::NoError && !file.property(FailedWrite).isValid()) {
    file.setProperty(FailedWrite, file.errorString());
  }
  return file.property(FailedWrite).isValid();
}
}  // namespace

// MO2 Revamped: the old file was deleted first and the new one renamed into its
// place, the result of neither checked: when the rename failed (an antivirus
// holding the file, another drive) the old file was gone, the new one was left
// in the temporary folder and the caller took it as saved. Now the new content
// is written beside the file and replaces it in a single step (a move inside
// one folder, so the temporary folder's drive doesn't matter), so on any
// failure the old file stays, and the failure is thrown (commitIfDifferent()
// then keeps the old hash, so the content is written again next time).
//
// As before: a read-only file is replaced too (it loses the attribute, as it
// did), and a link in the file's place is replaced, not what it points to.
void SafeWriteFile::commit()
{
  const auto fail = [&](const QString& what, DWORD error) {
    log::error("failed to save '{}': {} ({})", m_FileName, what, error);
    throw Exception(QObject::tr("Failed to save '%1': %2 (error %3). The previous "
                                "version of the file was kept.")
                        .arg(QDir::toNativeSeparators(m_FileName))
                        .arg(what)
                        .arg(error));
  };

  // the content written so far; the temporary file keeps its handle open (its
  // close() only rewinds it) and doesn't share it for a move, so it stays where
  // it is and goes with this object. A write to it that failed (its drive full: the
  // temporary folder on a full C:, the file elsewhere) left it short or empty, and that
  // replaced the file: any error of the temporary file fails the commit, the callers
  // that don't look at what write() returned too
  const bool written    = !failedWrite(m_TempFile);
  const bool rewound    = m_TempFile.seek(0);
  const QByteArray data = m_TempFile.readAll();
  if (!written || !rewound || m_TempFile.error() != QFileDevice::NoError) {
    const QString error =
        written ? m_TempFile.errorString() : m_TempFile.property(FailedWrite).toString();
    const auto code = written ? m_TempFile.error() : QFileDevice::WriteError;
    m_TempFile.close();
    fail(error, code);
  }  // cov-exclude: the compiler gives the brace after a throw a line of its own that never runs
  m_TempFile.close();

  const QString target = QFileInfo(m_FileName).absoluteFilePath();
  const std::wstring targetW = QDir::toNativeSeparators(target).toStdWString();
  const QString beside = QString("%1.%2-%3.mo2tmp")
                             .arg(target)
                             .arg(::GetCurrentProcessId())
                             .arg(++besideCount);
  const std::wstring besideW = QDir::toNativeSeparators(beside).toStdWString();
  {
    QFile file(beside);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
      // the file's folder is missing or can't take a new file
      fail(file.errorString(), file.error());
    }
    if (file.write(data) != data.size() || !file.flush()) {
      const QString error = file.errorString();
      const auto code     = file.error();
      file.close();
      ::DeleteFileW(besideW.c_str());
      fail(error, code);
    }  // cov-exclude: the compiler gives the brace after a throw a line of its own that never runs
  }

  // a read-only file can't be replaced: the attribute goes, and comes back if
  // the file stays
  const DWORD attributes = ::GetFileAttributesW(targetW.c_str());
  const bool readOnly    = attributes != INVALID_FILE_ATTRIBUTES &&
                        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                        (attributes & FILE_ATTRIBUTE_READONLY) != 0;
  if (readOnly) {
    ::SetFileAttributesW(targetW.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
  }

  DWORD error = 0;
  if (!moveOver(besideW, targetW, error)) {
    ::DeleteFileW(besideW.c_str());
    if (readOnly) {
      ::SetFileAttributesW(targetW.c_str(), attributes);
    }
    fail(QString::fromStdWString(formatSystemMessage(error)), error);
  }
}
bool SafeWriteFile::commitIfDifferent(QByteArray& inHash)
{
  QByteArray newHash = hash();
  if (newHash != inHash || !QFile::exists(m_FileName)) {
    // MO2 Revamped: a commit that fails throws, so the hash stays as it was
    commit();
    inHash = newHash;
    return true;
  } else {
    return false;
  }
}

QByteArray SafeWriteFile::hash()
{

  failedWrite(m_TempFile);  // before the seek clears it
  qint64 pos = m_TempFile.pos();
  m_TempFile.seek(0);
  QByteArray data = m_TempFile.readAll();
  m_TempFile.seek(pos);
  return QCryptographicHash::hash(data, QCryptographicHash::Md5);
}

}  // namespace MOBase
