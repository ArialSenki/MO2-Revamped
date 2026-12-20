// MO2 Revamped: writes small BSA archives (version 104, Fallout 3 and Skyrim LE) for the
// tests; the program itself only reads them

#ifndef TESTS_BSAWRITER_H
#define TESTS_BSAWRITER_H

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <filehash.h>

#include <string>
#include <vector>

namespace bsawriter
{

struct File
{
  std::string name;
  QByteArray content;
  bool compress = false;
};

struct Folder
{
  std::string name;
  std::vector<File> files;
};

inline void put(QByteArray& out, quint64 value, int bytes)
{
  for (int i = 0; i < bytes; ++i) {
    out.append(static_cast<char>(value >> (8 * i)));
  }
}

inline void put(QByteArray& out, const std::string& text)
{
  out.append(text.c_str(), static_cast<qsizetype>(text.size() + 1));
}

// makes the folders on the way; false when the file can't be written
inline bool write(const QString& path, const std::vector<Folder>& folders)
{
  QByteArray names, data;
  size_t folderNames = 0, fileCount = 0;
  size_t start = 36 + 16 * folders.size();
  for (const auto& folder : folders) {
    folderNames += folder.name.size() + 1;
    fileCount += folder.files.size();
    for (const auto& file : folder.files) {
      put(names, file.name);
    }
  }
  // each folder's name has its length in front
  start += folders.size() + folderNames + 16 * fileCount;
  const size_t dataStart = start + names.size();

  QByteArray records, blocks;
  for (const auto& folder : folders) {
    put(records, calculateBSAHash(folder.name), 8);
    put(records, folder.files.size(), 4);
    put(records, 36 + 16 * folders.size() + blocks.size() + names.size(), 4);

    put(blocks, folder.name.size() + 1, 1);
    put(blocks, folder.name);
    for (const auto& file : folder.files) {
      QByteArray packed = file.content;
      if (file.compress) {
        // zlib's data after its full size; qCompress writes that size the other way round
        packed.clear();
        put(packed, file.content.size(), 4);
        packed += qCompress(file.content).mid(4);
      }
      put(blocks, calculateBSAHash(file.name), 8);
      put(blocks, packed.size() | (file.compress ? 0x40000000 : 0), 4);
      put(blocks, dataStart + data.size(), 4);
      data += packed;
    }
  }

  QByteArray header("BSA\0", 4);
  // the version, where the records are, the flags (folder and file names), the counts
  // and the size of the names, the kinds of file
  for (size_t value : {size_t(104), size_t(36), size_t(3), folders.size(), fileCount,
                       folderNames, size_t(names.size()), size_t(0)}) {
    put(header, value, 4);
  }

  QDir().mkpath(QFileInfo(path).path());
  QFile out(path);
  return out.open(QIODevice::WriteOnly) &&
         out.write(header + records + blocks + names + data) ==
             static_cast<qint64>(dataStart + data.size());
}

}  // namespace bsawriter

#endif  // TESTS_BSAWRITER_H
