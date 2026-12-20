/*
Mod Organizer BSA handling

Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation; either
version 3 of the License, or (at your option) any later version.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*/

#include "bsaarchive.h"
#include "bsaexception.h"
#include "bsafile.h"
#include "bsafolder.h"
#include <algorithm>
#include <boost/interprocess/sync/interprocess_semaphore.hpp>
#include <boost/interprocess/sync/scoped_lock.hpp>
#include <boost/shared_array.hpp>
#include <boost/thread.hpp>
#include <cstring>
#include <fstream>
#include <iostream>
#include <lz4.h>
#include <lz4frame.h>
#include <memory>
#include <queue>
#include <sys/stat.h>
#include <zlib.h>
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

using std::fstream;

using namespace boost::posix_time;

namespace BSA
{

// MO2 Revamped: the archive and the folders it is read from or extracted to are
// std::filesystem paths, so they may hold any character (MO2 issue 2361). Names
// stored inside the archive are bytes in the system code page, as before; they
// are turned into wide strings the way the ANSI functions did, which never fails
// or throws, so a strange name can't stop the extraction thread
static std::wstring archiveNameToWide(const std::string& name)
{
  if (name.empty()) {
    return {};
  }
  const int size = ::MultiByteToWideChar(CP_ACP, 0, name.data(),
                                         static_cast<int>(name.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_ACP, 0, name.data(), static_cast<int>(name.size()),
                        result.data(), size);
  return result;
}

// a name from the archive below a folder on disk. Joined as text, as the
// narrow code did: path's operator/ would take a name starting with a
// separator (files at the archive root are "\\name") or a drive as absolute,
// and write outside the target folder
//
// MO2 Revamped: a name with a ".." segment or a ':' gives an empty path, which
// can't be opened or created, so the file is skipped. Such names never come
// from the games' own tools; they would let an archive write outside the
// folder it is extracted to (or into an NTFS stream or another drive)
static std::filesystem::path archiveTarget(const std::filesystem::path& directory,
                                           const std::string& name)
{
  std::wstring relative = archiveNameToWide(name);
  const size_t start    = relative.find_first_not_of(L"\\/");
  relative.erase(0, start == std::wstring::npos ? relative.size() : start);
  if (relative.find(L':') != std::wstring::npos) {
    return {};
  }
  for (size_t begin = 0; begin <= relative.size();) {
    size_t end = relative.find_first_of(L"\\/", begin);
    if (end == std::wstring::npos) {
      end = relative.size();
    }
    std::wstring segment = relative.substr(begin, end - begin);
    // Windows ignores trailing dots and spaces, so ".. " is ".." too
    while (!segment.empty() && (segment.back() == L' ' || segment.back() == L'.')) {
      if (segment == L"..") {
        break;
      }
      segment.pop_back();
    }
    if (segment == L"..") {
      return {};
    }
    begin = end + 1;
  }
  std::wstring result = directory.native();
  if (!result.empty() && result.back() != L'\\' && result.back() != L'/') {
    result += L'\\';
  }
  return std::filesystem::path(result + relative);
}

// UTF-8 for error messages, which can't hold every path in the system code page
static std::string pathForMessage(const std::filesystem::path& path)
{
  const std::wstring& wide = path.native();
  if (wide.empty()) {
    // cov-exclude: only called with the name of an archive that opened, never empty
    return {};
  }
  const int size = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                         static_cast<int>(wide.size()), nullptr, 0,
                                         nullptr, nullptr);
  std::string result(static_cast<size_t>(size), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        result.data(), size, nullptr, nullptr);
  return result;
}

// MO2 Revamped: a read that must return all it asks for. A short one (a
// damaged or truncated archive) doesn't throw by itself, and the rest of the
// buffer was used uninitialised
template <typename T>
static void readExactly(std::fstream& file, T* buffer, size_t size)
{
  file.read(reinterpret_cast<char*>(buffer), static_cast<std::streamsize>(size));
  if (static_cast<size_t>(file.gcount()) != size) {
    throw data_invalid_exception("can't read from bsa");
  }
}

Archive::Archive()
    : m_RootFolder(new Folder), m_ArchiveFlags(FLAG_HASDIRNAMES | FLAG_HASFILENAMES),
      m_Type(TYPE_SKYRIM)
{}

Archive::~Archive()
{
  if (m_File.is_open()) {
    m_File.close();
  }
  std::vector<Folder::Ptr> folders;
  m_RootFolder->collectFolders(folders);
  cleanFolder(m_RootFolder);
  m_RootFolder.reset();
}

ArchiveType Archive::typeFromID(BSAULong typeID)
{
  switch (typeID) {
  case 0x100:
    return TYPE_MORROWIND;
  case 0x67:
    return TYPE_OBLIVION;
  case 0x68:
    return TYPE_FALLOUT3;
  case 0x69:
    return TYPE_SKYRIMSE;
  case 0x01:
    return TYPE_FALLOUT4;
  case 0x02:
    return TYPE_STARFIELD;
  case 0x03:
    return TYPE_STARFIELD_LZ4_TEXTURE;
  case 0x07:
    return TYPE_FALLOUT4NG_7;
  case 0x08:
    return TYPE_FALLOUT4NG_8;
  default:
    throw data_invalid_exception(makeString("invalid type %d", typeID));
  }
}

BSAULong Archive::typeToID(ArchiveType type)
{
  switch (type) {
  case TYPE_MORROWIND:
    return 0x100;
  case TYPE_OBLIVION:
    return 0x67;
  case TYPE_FALLOUT3:
    return 0x68;
  case TYPE_SKYRIMSE:
    return 0x69;
  case TYPE_FALLOUT4:
    return 0x01;
  case TYPE_STARFIELD:
    return 0x02;
  case TYPE_STARFIELD_LZ4_TEXTURE:
    return 0x03;
  case TYPE_FALLOUT4NG_7:
    return 0x07;
  case TYPE_FALLOUT4NG_8:
    return 0x08;
  default:
    throw data_invalid_exception(makeString("invalid type %d", type));
  }
}

Archive::Header Archive::readHeader(std::fstream& infile)
{
  Header result;

  result.fileIdentifier = readType<uint32_t>(infile);
  if (result.fileIdentifier != 0x00415342 && result.fileIdentifier != 0x58445442 &&
      result.fileIdentifier != 0x00000100) {
    throw data_invalid_exception(makeString("not a bsa or ba2 file"));
  }

  if (result.fileIdentifier != 0x00000100) {
    ArchiveType type = typeFromID(readType<BSAUInt>(infile));
    if (type == TYPE_FALLOUT4 || type == TYPE_STARFIELD ||
        type == TYPE_STARFIELD_LZ4_TEXTURE || type == TYPE_FALLOUT4NG_7 ||
        type == TYPE_FALLOUT4NG_8) {
      result.type = type;
      infile.read(result.archType, 4);
      result.archType[4]     = '\0';
      result.fileCount       = readType<BSAUInt>(infile);
      result.nameTableOffset = readType<BSAHash>(infile);
      result.archiveFlags    = FLAG_HASDIRNAMES | FLAG_HASFILENAMES;
    } else {
      result.type             = type;
      result.offset           = readType<BSAUInt>(infile);
      result.archiveFlags     = readType<BSAUInt>(infile);
      result.folderCount      = readType<BSAUInt>(infile);
      result.fileCount        = readType<BSAUInt>(infile);
      result.folderNameLength = readType<BSAUInt>(infile);
      result.fileNameLength   = readType<BSAUInt>(infile);
      result.fileFlags        = readType<BSAUInt>(infile);
    }
  } else {
    result.type         = TYPE_MORROWIND;
    result.offset       = readType<BSAUInt>(infile);
    result.fileCount    = readType<BSAUInt>(infile);
    result.archiveFlags = FLAG_HASDIRNAMES | FLAG_HASFILENAMES;
  }

  return result;
}

EErrorCode Archive::read(const std::filesystem::path& fileName, bool testHashes)
{
  m_File.open(fileName, fstream::in | fstream::binary);
  if (!m_File.is_open()) {
    return ERROR_FILENOTFOUND;
  }
  m_File.seekg(0, std::ios::end);
  const std::streamoff end = m_File.tellg();
  m_ArchiveSize            = end > 0 ? static_cast<uint64_t>(end) : 0;
  m_File.seekg(0, std::ios::beg);
  m_File.exceptions(std::ios_base::badbit);
  try {
    Header header;
    try {
      header = readHeader(m_File);
    } catch (const data_invalid_exception& e) {
      throw data_invalid_exception(
          makeString("%s (filename: %s)", e.what(), pathForMessage(fileName).c_str()));
    }  // cov-exclude: the compiler gives the brace after a throw a line of its own that never runs
    m_ArchiveFlags = header.archiveFlags;
    m_Type         = header.type;

    // MO2 Revamped: a mod's archive is untrusted. Its counts must fit its size
    // (every file record takes at least 8 bytes), and no name in it is longer
    // than a game's paths: a crafted header asked for gigabytes, a name table
    // that went backwards overflowed the heap, and a name of thousands of
    // folders overflowed the stack
    constexpr BSAUInt MaxNameLength = 1024;
    std::error_code sizeError;
    const unsigned long long fileSize = std::filesystem::file_size(fileName, sizeError);
    if (sizeError || header.fileCount > fileSize / 8 ||
        (m_Type != TYPE_MORROWIND && m_Type != TYPE_FALLOUT4 && m_Type != TYPE_STARFIELD &&
         m_Type != TYPE_STARFIELD_LZ4_TEXTURE && m_Type != TYPE_FALLOUT4NG_7 &&
         m_Type != TYPE_FALLOUT4NG_8 && header.folderCount > fileSize / 16)) {
      throw data_invalid_exception(makeString(
          "the archive's counts don't fit its size (filename: %s)",
          pathForMessage(fileName).c_str()));
    }
    Folder::setFileRecordBudget(header.fileCount);
    if (m_Type == TYPE_FALLOUT4 || m_Type == TYPE_STARFIELD ||
        m_Type == TYPE_STARFIELD_LZ4_TEXTURE || m_Type == TYPE_FALLOUT4NG_7 ||
        m_Type == TYPE_FALLOUT4NG_8) {
      std::vector<Folder::Ptr> folders;

      m_File.seekg(header.nameTableOffset);

      std::vector<std::string> fileNames;
      for (unsigned int i = 0; i < header.fileCount; ++i) {
        BSAUShort length = readType<BSAUShort>(m_File);
        if (length > MaxNameLength) {
          throw data_invalid_exception("a file name in the archive is too long");
        }
        std::string file(length, '\0');
        if (!m_File.read(file.data(), length)) {
          throw data_invalid_exception("the archive's name table is cut short");
        }
        fileNames.push_back(file.c_str());
      }
      std::streamoff offset;
      switch (m_Type) {
      case TYPE_STARFIELD:
        offset = 32;
        break;
      case TYPE_STARFIELD_LZ4_TEXTURE:
        offset = 36;
        break;
      default:
        offset = 24;
      }
      if (strcmp(header.archType, "GNRL") == 0) {
        m_File.seekg(offset, std::ios::beg);
        for (unsigned int i = 0; i < header.fileCount; ++i) {
          BSAUInt nameHash = readType<BSAUInt>(m_File);
          char* extension  = new char[4];
          m_File.read(extension, 4);
          BSAUInt dirHash = readType<BSAUInt>(m_File);
          m_File.seekg(4, std::ios::cur);
          BSAHash offset       = readType<BSAHash>(m_File);
          BSAUInt packedSize   = readType<BSAUInt>(m_File);
          BSAUInt unpackedSize = readType<BSAUInt>(m_File);
          m_File.seekg(4, std::ios::cur);
          std::vector<FO4TextureChunk> dummy;
          Folder::Ptr newDir = m_RootFolder->addFolderFromFile(
              fileNames[i], packedSize, offset, unpackedSize, {}, dummy);
          if (std::find(folders.begin(), folders.end(), newDir) == folders.end())
            folders.push_back(newDir);
          delete[] extension;
        }
      } else if (strcmp(header.archType, "DX10") == 0) {
        m_File.seekg(offset, std::ios::beg);
        for (unsigned int i = 0; i < header.fileCount; ++i) {
          FO4TextureHeader texHeader;
          texHeader.nameHash = readType<BSAUInt>(m_File);
          m_File.read(texHeader.extension, 4);
          texHeader.dirHash         = readType<BSAUInt>(m_File);
          texHeader.unknown1        = readType<BSAUChar>(m_File);
          texHeader.chunkNumber     = readType<BSAUChar>(m_File);
          texHeader.chunkHeaderSize = readType<BSAUShort>(m_File);
          texHeader.height          = readType<BSAUShort>(m_File);
          texHeader.width           = readType<BSAUShort>(m_File);
          texHeader.mipCount        = readType<BSAUChar>(m_File);
          texHeader.format          = static_cast<DXGI_FORMAT>(readType<BSAUChar>(m_File));
          texHeader.isCubemap       = readType<bool>(m_File);
          texHeader.unknown2        = readType<BSAUChar>(m_File);
          std::vector<FO4TextureChunk> chunks;
          for (unsigned int j = 0; j < texHeader.chunkNumber; ++j) {
            FO4TextureChunk chunk;
            chunk.offset       = readType<BSAHash>(m_File);
            chunk.packedSize   = readType<BSAUInt>(m_File);
            chunk.unpackedSize = readType<BSAUInt>(m_File);
            chunk.startMip     = readType<BSAUShort>(m_File);
            chunk.endMip       = readType<BSAUShort>(m_File);
            chunk.unknown      = readType<BSAUInt>(m_File);
            chunks.push_back(chunk);
          }
          // MO2 Revamped: a texture with no chunks read chunks[0] of an empty
          // vector and crashed MO2 on every refresh of a mod shipping it
          if (chunks.empty()) {
            throw data_invalid_exception(makeString(
                "texture without chunks (filename: %s)", pathForMessage(fileName).c_str()));
          }
          Folder::Ptr newDir = m_RootFolder->addFolderFromFile(
              fileNames[i], chunks[0].packedSize, chunks[0].offset,
              chunks[0].unpackedSize, texHeader, chunks);
          if (std::find(folders.begin(), folders.end(), newDir) == folders.end())
            folders.push_back(newDir);
        }
      }

      return ERROR_NONE;
    } else if (m_Type == TYPE_MORROWIND) {
      std::vector<Folder::Ptr> folders;
      // MO2 Revamped: the counts and name offsets come from the file; checked
      // against its size before they size buffers. A crafted header wrapped
      // the last name's length around to 0xFFFFFFFF, and the name buffer of
      // new char[0] was then written 4 GB past its end.
      const std::streamoff here = m_File.tellg();
      m_File.seekg(0, std::ios::end);
      const uint64_t fileSize = static_cast<uint64_t>(m_File.tellg());
      m_File.seekg(here, std::ios::beg);
      const uint64_t tables   = 12ULL * header.fileCount;
      if (tables > fileSize || header.offset < tables ||
          uint64_t(header.offset) > fileSize) {
        throw data_invalid_exception(makeString(
            "invalid file table (filename: %s)", pathForMessage(fileName).c_str()));
      }
      BSAUInt dataOffset = 12 + header.offset + header.fileCount * 8;

      std::vector<MorrowindFileOffset> fileSizeOffset(header.fileCount);
      m_File.read((char*)fileSizeOffset.data(),
                  header.fileCount * sizeof(MorrowindFileOffset));
      std::vector<BSAUInt> fileNameOffset(header.fileCount);
      m_File.read((char*)fileNameOffset.data(), header.fileCount * sizeof(BSAUInt));
      if (!m_File || uint64_t(header.offset) < 12ull * header.fileCount) {
        throw data_invalid_exception("the archive's name table doesn't fit its header");
      }
      BSAUInt last = header.offset - 12 * header.fileCount;
      for (uint32_t i = 0; i < header.fileCount; ++i) {
        uint32_t index = 0;
        if (i + 1 == header.fileCount) {
          // the last name runs to the end of the names' table; one starting
          // past that end (or at it: no name) is a damaged archive, not a file
          // without a name
          if (fileNameOffset[i] >= last) {
            throw data_invalid_exception(makeString(
                "the archive's last name starts past its name table (filename: %s)",
                pathForMessage(fileName).c_str()));
          }
          index = last - fileNameOffset[i];
        } else if (fileNameOffset[i + 1] < fileNameOffset[i]) {
          throw data_invalid_exception(makeString(
              "the archive's name table goes backwards (filename: %s)",
              pathForMessage(fileName).c_str()));
        } else {  // cov-exclude: the compiler gives the else after a throw a line of its own that never runs
          index = fileNameOffset[i + 1] - fileNameOffset[i];
        }
        // a name can't be longer than the names' table, nor than a game's paths
        if (index > header.offset - tables || index > MaxNameLength) {
          throw data_invalid_exception(makeString(
              "invalid file name (filename: %s)", pathForMessage(fileName).c_str()));
        }
        std::string name(index, '\0');
        if (!m_File.read(name.data(), index)) {
          throw data_invalid_exception(makeString(
              "the archive's name table is cut short (filename: %s)",
              pathForMessage(fileName).c_str()));
        }
        const char* filePath = name.c_str();

        std::vector<FO4TextureChunk> dummy;
        Folder::Ptr newDir = m_RootFolder->addFolderFromFile(
            filePath, fileSizeOffset[i].size, dataOffset + fileSizeOffset[i].offset, 0,
            {}, dummy);
        if (std::find(folders.begin(), folders.end(), newDir) == folders.end())
          folders.push_back(newDir);
      }
      return ERROR_NONE;
    } else {
      // flat list of folders as they were stored in the archive
      std::vector<Folder::Ptr> folders;

      // MO2 Revamped: the folders' file counts may not add up to more than
      // the header's, which has to fit in the archive (a file record is 16
      // bytes). Folder records all pointing at one block of file records made
      // millions of file objects out of a 100 KB archive
      if (16ULL * header.fileCount > m_ArchiveSize ||
          16ULL * header.folderCount > m_ArchiveSize) {
        throw data_invalid_exception(makeString(
            "invalid file count (filename: %s)", pathForMessage(fileName).c_str()));
      }
      uint64_t files = 0;
      for (unsigned long i = 0; i < header.folderCount; ++i) {
        folders.push_back(m_RootFolder->addFolder(m_File, header.fileNameLength,
                                                  header.offset, header.type));
        files += folders.back()->getNumFiles();
        // cov-exclude-begin: the file record budget (setFileRecordBudget) already refuses any folder past the header's count
        if (files > header.fileCount) {
          throw data_invalid_exception(makeString(
              "more files than the header says (filename: %s)",
              pathForMessage(fileName).c_str()));
        }
        // cov-exclude-end
      }

      m_File.seekg(header.offset);

      bool hashesValid = true;
      for (std::vector<Folder::Ptr>::iterator iter = folders.begin();
           iter != folders.end(); ++iter) {
        if (!(*iter)->resolveFileNames(m_File, testHashes)) {
          hashesValid = false;
        }
      }
      return hashesValid ? ERROR_NONE : ERROR_INVALIDHASHES;
    }
  // cov-exclude-begin: the stream only throws on badbit, an I/O error of the disk itself
  } catch (std::ios_base::failure&) {
    return ERROR_INVALIDDATA;
  }
  // cov-exclude-end
}

void Archive::close()
{
  m_File.close();
}

BSAULong Archive::countFiles() const
{
  return m_RootFolder->countFiles();
}

#ifndef WIN32
#define _stricmp strcasecmp
#endif  // WIN32

static bool endsWith(const std::string& fileName, const char* extension)
{
  size_t endLength = strlen(extension);
  if (fileName.length() < endLength) {
    return false;
  }
  return _stricmp(&fileName[fileName.length() - endLength], extension) == 0;
}

BSAULong Archive::determineFileFlags(const std::vector<std::string>& fileList) const
{
  BSAULong result = 0;

  bool hasNIF = false;
  bool hasDDS = false;
  bool hasXML = false;
  bool hasWAV = false;
  bool hasMP3 = false;
  bool hasTXT = false;
  bool hasSPT = false;
  bool hasTEX = false;
  bool hasCTL = false;

  for (std::vector<std::string>::const_iterator iter = fileList.begin();
       iter != fileList.end(); ++iter) {
    if (!hasNIF && endsWith(*iter, ".nif")) {
      hasNIF = true;
      result |= 1 << 0;
    } else if (!hasDDS && endsWith(*iter, ".dds")) {
      hasDDS = true;
      result |= 1 << 1;
    } else if (!hasXML && endsWith(*iter, ".xml")) {
      hasXML = true;
      result |= 1 << 2;
    } else if (!hasWAV && endsWith(*iter, ".wav")) {
      hasWAV = true;
      result |= 1 << 3;
    } else if (!hasMP3 && endsWith(*iter, ".mp3")) {
      hasMP3 = true;
      result |= 1 << 4;
    } else if (!hasTXT && endsWith(*iter, ".txt")) {
      hasTXT = true;
      result |= 1 << 5;
    } else if (!hasSPT && endsWith(*iter, ".spt")) {
      hasSPT = true;
      result |= 1 << 6;
    } else if (!hasTEX && endsWith(*iter, ".tex")) {
      hasTEX = true;
      result |= 1 << 7;
    } else if (!hasCTL && endsWith(*iter, ".ctl")) {
      hasCTL = true;
      result |= 1 << 8;
    }
  }
  return result;
}

void Archive::writeHeader(std::fstream& outfile, BSAULong fileFlags,
                          BSAULong numFolders, BSAULong folderNamesLength,
                          BSAULong fileNamesLength)
{
  outfile.write("BSA\0", 4);
  writeType<BSAULong>(outfile, typeToID(m_Type));
  writeType<BSAULong>(outfile, 0x24);  // header size is static
  writeType<BSAULong>(outfile, m_ArchiveFlags);
  writeType<BSAULong>(outfile, numFolders);
  writeType<BSAULong>(outfile, countFiles());
  writeType<BSAULong>(outfile, folderNamesLength);
  writeType<BSAULong>(outfile, fileNamesLength);
  writeType<BSAULong>(outfile, fileFlags);
}

EErrorCode Archive::write(const std::filesystem::path& fileName)
{
  std::fstream outfile;
  outfile.open(fileName, fstream::out | fstream::binary);
  if (!outfile.is_open()) {
    return ERROR_ACCESSFAILED;
  }
  outfile.exceptions(std::ios_base::badbit);

  std::vector<Folder::Ptr> folders;
  m_RootFolder->collectFolders(folders);

  std::vector<std::string> folderNames;
  std::vector<std::string> fileNames;
  BSAULong folderNamesLength = 0;
  BSAULong fileNamesLength   = 0;
  for (std::vector<Folder::Ptr>::const_iterator folderIter = folders.begin();
       folderIter != folders.end(); ++folderIter) {
    std::string fullPath = (*folderIter)->getFullPath();
    folderNames.push_back(fullPath);
    folderNamesLength += static_cast<BSAULong>(fullPath.length());
    for (std::vector<File::Ptr>::const_iterator fileIter =
             (*folderIter)->m_Files.begin();
         fileIter != (*folderIter)->m_Files.end(); ++fileIter) {
      fileNames.push_back((*fileIter)->m_Name);
      fileNamesLength += static_cast<BSAULong>((*fileIter)->m_Name.length());
    }
  }

  try {
    writeHeader(outfile, determineFileFlags(fileNames),
                static_cast<BSAULong>(folderNames.size()), folderNamesLength,
                fileNamesLength);
#pragma message("folders (and files?) need to be sorted by hash!")
    // dummy-pass: before we can store the actual folder data

    // prepare folder and file headers
#pragma message("it's unnecessary to write actual data, placeholders are sufficient")
    for (std::vector<Folder::Ptr>::const_iterator folderIter = folders.begin();
         folderIter != folders.end(); ++folderIter) {
      (*folderIter)->writeHeader(outfile);
    }

    for (std::vector<Folder::Ptr>::const_iterator folderIter = folders.begin();
         folderIter != folders.end(); ++folderIter) {
      (*folderIter)->writeData(outfile, fileNamesLength);
    }

    // write file names
    for (std::vector<std::string>::const_iterator folderIter = fileNames.begin();
         folderIter != fileNames.end(); ++folderIter) {
      writeZString(outfile, *folderIter);
    }

    // write file data
    for (std::vector<Folder::Ptr>::iterator folderIter = folders.begin();
         folderIter != folders.end(); ++folderIter) {
      // MO2 Revamped: the error was dropped, so a source file that was gone
      // gave an archive without it and ERROR_NONE
      const EErrorCode error = (*folderIter)->writeFileData(m_File, outfile);
      if (error != ERROR_NONE) {
        outfile.close();
        return error;
      }
    }

    outfile.seekp(0x24, fstream::beg);

    // re-write folder and file structure, this time with the correct
    // offsets
    for (std::vector<Folder::Ptr>::const_iterator folderIter = folders.begin();
         folderIter != folders.end(); ++folderIter) {
      (*folderIter)->writeHeader(outfile);
    }

    for (std::vector<Folder::Ptr>::const_iterator folderIter = folders.begin();
         folderIter != folders.end(); ++folderIter) {
      (*folderIter)->writeData(outfile, fileNamesLength);
    }

    outfile.close();
    return ERROR_NONE;
  // cov-exclude-begin: the stream only throws on badbit, an I/O error of the disk itself
  } catch (std::ios_base::failure&) {
    outfile.close();
    return ERROR_INVALIDDATA;
  }
  // cov-exclude-end
}

DirectX::DDS_HEADER Archive::getDDSHeader(File::Ptr file,
                                          DirectX::DDS_HEADER_DXT10& DX10Header,
                                          bool& isDX10) const
{
  DirectX::DDS_HEADER DDSHeaderData = {};
  DDSHeaderData.size                = sizeof(DDSHeaderData);
  DDSHeaderData.flags =
      DDS_HEADER_FLAGS_TEXTURE | DDS_HEADER_FLAGS_LINEARSIZE | DDS_HEADER_FLAGS_MIPMAP;
  DDSHeaderData.height      = file->m_TextureHeader.height;
  DDSHeaderData.width       = file->m_TextureHeader.width;
  DDSHeaderData.mipMapCount = file->m_TextureHeader.mipCount;
  DDSHeaderData.ddspf.size  = sizeof(DirectX::DDS_PIXELFORMAT);
  DDSHeaderData.caps        = DDS_SURFACE_FLAGS_TEXTURE | DDS_SURFACE_FLAGS_MIPMAP;

  if (file->m_TextureHeader.isCubemap)
    DDSHeaderData.caps2 = DDS_CUBEMAP_ALLFACES;

  bool supported = true;

  switch (file->m_TextureHeader.format) {
  case DXGI_FORMAT_BC1_UNORM:
  case DXGI_FORMAT_BC1_UNORM_SRGB:
    DDSHeaderData.ddspf = DirectX::DDSPF_DXT1;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height / 2;
    break;

  case DXGI_FORMAT_BC2_UNORM:
  case DXGI_FORMAT_BC2_UNORM_SRGB:
    DDSHeaderData.ddspf = DirectX::DDSPF_DXT3;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC3_UNORM:
  case DXGI_FORMAT_BC3_UNORM_SRGB:
    DDSHeaderData.ddspf = DirectX::DDSPF_DXT5;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC4_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_BC4_UNORM;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC4_SNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_BC4_SNORM;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC5_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_BC5_UNORM;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC5_SNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_BC5_SNORM;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;
    break;

  case DXGI_FORMAT_BC7_UNORM:
  case DXGI_FORMAT_BC7_UNORM_SRGB:
    DDSHeaderData.ddspf = DirectX::DDSPF_DX10;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;

    isDX10                = true;
    DX10Header.dxgiFormat = file->m_TextureHeader.format;
    break;

  case DXGI_FORMAT_R8G8B8A8_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_A8B8G8R8;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height * 4;  // 32bpp
    break;

  case DXGI_FORMAT_B8G8R8A8_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_A8R8G8B8;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height * 4;  // 32bpp
    break;

  case DXGI_FORMAT_B8G8R8X8_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_X8R8G8B8;
    break;

  case DXGI_FORMAT_R8_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_L8;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height;  // 8bpp
    break;

  case DXGI_FORMAT_R16_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_L16;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height * 2;  // 16bpp
    break;

  case DXGI_FORMAT_R8G8_UNORM:
    DDSHeaderData.ddspf = DirectX::DDSPF_A8L8;
    DDSHeaderData.pitchOrLinearSize =
        file->m_TextureHeader.width * file->m_TextureHeader.height * 2;  // 16bpp
    break;

  default:
    return {};
    break;
  }

  return DDSHeaderData;
}

void Archive::getDX10Header(DirectX::DDS_HEADER_DXT10& DX10Header, File::Ptr file,
                            DirectX::DDS_HEADER DDSHeader) const
{
  DX10Header.resourceDimension = DirectX::DDS_DIMENSION_TEXTURE2D;
  DX10Header.miscFlag          = 0;
  DX10Header.arraySize         = 1;
  DX10Header.miscFlags2        = 0;
}

static const unsigned long CHUNK_SIZE = 128 * 1024;

EErrorCode Archive::extractDirect(File::Ptr file, std::ofstream& outFile) const
{
  EErrorCode result = ERROR_NONE;
  const bool ba2    = m_Type == TYPE_FALLOUT4 || m_Type == TYPE_STARFIELD ||
                   m_Type == TYPE_STARFIELD_LZ4_TEXTURE || m_Type == TYPE_FALLOUT4NG_7 ||
                   m_Type == TYPE_FALLOUT4NG_8;
  // MO2 Revamped: an uncompressed BA2 file has a packed size of 0, so testing
  // m_FileSize alone extracted every one of them empty
  const bool empty = ba2 ? (file->m_UncompressedFileSize == 0 &&
                            file->m_TextureChunks.empty())
                         : file->m_FileSize == 0;
  if (empty) {
    // don't try to read empty file
    return result;
  }

  m_File.clear();
  m_File.seekg(static_cast<std::ifstream::pos_type>(file->m_DataOffset), std::ios::beg);

  // MO2 Revamped: a short read (a truncated archive) is checked after each
  // read: it doesn't throw, and the rest of the buffer would be written out
  // uninitialised. What throws here is a huge size (bad_alloc) or badbit
  try {
  if (ba2) {
    // a BA2 texture never gets here: extract() sends it to extractCompressed(),
    // which reads stored and packed chunks alike
    BSAULong size = file->m_UncompressedFileSize;
    if (!remains(size)) {
      return ERROR_INVALIDDATA;
    }
    std::unique_ptr<char[]> buffer(new char[size]);
    m_File.read(buffer.get(), size);
    if (m_File.gcount() != static_cast<std::streamsize>(size)) {
      return ERROR_INVALIDDATA;
    }
    outFile.write(buffer.get(), size);
  } else {
    BSAULong size = file->m_FileSize;
    if (namePrefixed()) {
      std::string fullName = readBString(m_File);
      if (size <= fullName.length()) {
        // MO2 Revamped: the record is shorter than the name it starts
        // with: an error, not an empty file reported as extracted
        return ERROR_INVALIDDATA;
      }
      size -= fullName.length() + 1;
    }
    if (!remains(size)) {
      return ERROR_INVALIDDATA;
    }
    std::unique_ptr<unsigned char[]> buffer(new unsigned char[size]);
    m_File.read(reinterpret_cast<char*>(buffer.get()), size);
    if (m_File.gcount() != static_cast<std::streamsize>(size)) {
      return ERROR_INVALIDDATA;
    }
    if (result == ERROR_NONE)
      outFile.write(reinterpret_cast<char*>(buffer.get()), size);
  }
  // MO2 Revamped: a second copy loop followed here and wrote the file's size
  // again from whatever came after it in the archive, so single files from
  // uncompressed BSAs came out with junk appended
  } catch (const std::exception&) {
    result = ERROR_INVALIDDATA;
  }
  return result;
}

boost::shared_array<unsigned char> Archive::decompress(unsigned char* inBuffer,
                                                       BSAULong inSize,
                                                       EErrorCode& result,
                                                       BSAULong& outSize)
{
  if (outSize == 0) {
    // MO2 Revamped: the size is the first 4 bytes, which a damaged record may
    // not have (inSize then wrapped around and zlib read past the buffer)
    if (inSize < sizeof(BSAULong)) {
      result = ERROR_INVALIDDATA;
      return boost::shared_array<unsigned char>();
    }
    memcpy(&outSize, inBuffer, sizeof(BSAULong));
    inBuffer += sizeof(BSAULong);
    inSize -= sizeof(BSAULong);
  }

  if ((inSize == 0) || (outSize == 0)) {
    return boost::shared_array<unsigned char>();
  }
  // a declared size of 4 GB for a few bytes of data (a zip bomb, or a damaged
  // record) was allocated as such
  if (!plausibleUnpacked(inSize, outSize)) {
    result = ERROR_INVALIDDATA;
    return boost::shared_array<unsigned char>();
  }

  boost::shared_array<unsigned char> outBuffer(new unsigned char[outSize]);

  z_stream stream;
  try {
    stream.zalloc   = Z_NULL;
    stream.zfree    = Z_NULL;
    stream.opaque   = Z_NULL;
    stream.avail_in = inSize;
    stream.next_in  = static_cast<Bytef*>(inBuffer);
    int zlibRet     = inflateInit2(&stream, 15 + 32);
    // cov-exclude-begin: inflateInit2 only fails for lack of memory (the arguments are fixed)
    if (zlibRet != Z_OK) {
      result = ERROR_ZLIBINITFAILED;
      return boost::shared_array<unsigned char>();
    }
    // cov-exclude-end

    // MO2 Revamped: the stream must end and fill the buffer exactly. A
    // truncated stream (Z_BUF_ERROR or Z_OK) passed, and the rest of the
    // buffer was written out uninitialised; a stream longer than the declared
    // size went round again and wrote over the start of the buffer
    stream.avail_out = outSize;
    stream.next_out  = reinterpret_cast<Bytef*>(outBuffer.get());
    zlibRet          = inflate(&stream, Z_FINISH);
    // Bethesda's own archives have streams without the Adler-32 trailer
    // (Fallout 3's Fallout - Misc.bsa, menus\s.txt): inflate stops short of
    // Z_STREAM_END for want of 4 more bytes, with every byte unpacked. Such a
    // stream is complete when it filled the buffer and used all its input
    const bool complete =
        zlibRet == Z_STREAM_END ||
        ((zlibRet == Z_BUF_ERROR || zlibRet == Z_OK) && stream.avail_in == 0);
    if (!complete || stream.total_out != outSize) {
      throw std::runtime_error("invalid data");
    }
    inflateEnd(&stream);
    return outBuffer;
  } catch (const std::exception&) {
    result = ERROR_INVALIDDATA;
    inflateEnd(&stream);
    return boost::shared_array<unsigned char>();
  }
}

EErrorCode Archive::extractCompressed(File::Ptr file, std::ofstream& outFile) const
{
  EErrorCode result = ERROR_NONE;
  // MO2 Revamped: a texture whose first chunk is stored has m_FileSize 0 too
  if (file->m_FileSize == 0 && file->m_TextureChunks.empty()) {
    // don't try to read empty file
    return result;
  }

  m_File.clear();
  m_File.seekg(static_cast<std::ifstream::pos_type>(file->m_DataOffset), std::ios::beg);

  if (m_Type == TYPE_FALLOUT4 || m_Type == TYPE_STARFIELD ||
      m_Type == TYPE_STARFIELD_LZ4_TEXTURE || m_Type == TYPE_FALLOUT4NG_7 ||
      m_Type == TYPE_FALLOUT4NG_8) {
    if (!file->m_TextureChunks.size()) {
      BSAULong inSize = file->m_FileSize;
      if (!remains(inSize)) {
        return ERROR_INVALIDDATA;
      }
      std::unique_ptr<unsigned char[]> inBuffer(new unsigned char[inSize]);
      m_File.read(reinterpret_cast<char*>(inBuffer.get()), inSize);
      BSAULong length = file->m_UncompressedFileSize;
      boost::shared_array<unsigned char> buffer =
          decompress(inBuffer.get(), inSize, result, length);
      if (result == ERROR_NONE) {
        outFile.write(reinterpret_cast<char*>(buffer.get()), length);
      }
    } else {
      bool isDX10                              = false;
      DirectX::DDS_HEADER_DXT10 DX10HeaderData = {};
      DirectX::DDS_HEADER DDSHeaderData = getDDSHeader(file, DX10HeaderData, isDX10);

      outFile.write("DDS ", 4);
      char* DDSHeader = new char[sizeof(DDSHeaderData)];
      memcpy(DDSHeader, &DDSHeaderData, sizeof(DDSHeaderData));
      outFile.write(DDSHeader, sizeof(DDSHeaderData));
      delete[] DDSHeader;

      if (isDX10) {
        getDX10Header(DX10HeaderData, file, DDSHeaderData);
        char* DX10Header = new char[sizeof(DX10HeaderData)];
        memcpy(DX10Header, &DX10HeaderData, sizeof(DX10HeaderData));
        outFile.write(DX10Header, sizeof(DX10HeaderData));
        delete[] DX10Header;
      }

      for (BSAUInt i = 0; i < file->m_TextureChunks.size(); ++i) {
        BSAULong length = file->m_TextureChunks[i].unpackedSize;
        // MO2 Revamped: each chunk from its own offset (see extractDirect)
        m_File.seekg(static_cast<std::streamoff>(file->m_TextureChunks[i].offset));
        if (file->m_TextureChunks[i].packedSize > 0) {
          if (!remains(file->m_TextureChunks[i].packedSize) ||
              !plausibleUnpacked(file->m_TextureChunks[i].packedSize, length)) {
            return ERROR_INVALIDDATA;
          }
          std::unique_ptr<unsigned char[]> chunkData(
              new unsigned char[file->m_TextureChunks[i].packedSize]);
          unsigned char* chunk = chunkData.get();
          m_File.read(reinterpret_cast<char*>(chunk),
                      file->m_TextureChunks[i].packedSize);
          if (m_File.gcount() !=
              static_cast<std::streamsize>(file->m_TextureChunks[i].packedSize)) {
            return ERROR_INVALIDDATA;
          }
          if (m_Type == TYPE_STARFIELD_LZ4_TEXTURE) {
            char* unpackedChunk = new char[length];
            const int unpacked =
                LZ4_decompress_safe(reinterpret_cast<char*>(chunk), unpackedChunk,
                                    file->m_TextureChunks[i].packedSize, length);
            // MO2 Revamped: a chunk that doesn't decode to its declared size
            // (damaged, or a negative error) was written out uninitialised
            if (unpacked < 0 || static_cast<BSAULong>(unpacked) != length) {
              result = ERROR_INVALIDDATA;
            } else {
              outFile.write(unpackedChunk, length);
            }
            delete[] unpackedChunk;
          } else {
            boost::shared_array<unsigned char> unpackedChunk =
                decompress(chunk, file->m_TextureChunks[i].packedSize, result, length);
            if (result == ERROR_NONE) {
              outFile.write(reinterpret_cast<char*>(unpackedChunk.get()), length);
            }
          }
        } else {
          if (!remains(length)) {
            return ERROR_INVALIDDATA;
          }
          std::unique_ptr<char[]> chunk(new char[length]);
          m_File.read(chunk.get(), length);
          // MO2 Revamped: a short read (the archive was cut short after it was
          // opened) wrote the rest of the buffer out uninitialised
          if (m_File.gcount() != static_cast<std::streamsize>(length)) {
            return ERROR_INVALIDDATA;
          }
          outFile.write(chunk.get(), length);
        }
      }
    }
  } else if (m_Type == TYPE_SKYRIMSE) {
    BSAULong inSize = file->m_FileSize;
    if (namePrefixed()) {
      std::string fullName = readBString(m_File);
      if (inSize <= fullName.length()) {
        // MO2 Revamped: the record is shorter than the name it starts
        // with: an error, not an empty file reported as extracted
        return ERROR_INVALIDDATA;
      }
      inSize -= fullName.length() + 1;
    }
    // the record holds the unpacked size first: a shorter one wrapped inSize
    // around to 4 GB
    if (inSize < sizeof(BSAULong) || !remains(inSize)) {
      return ERROR_INVALIDDATA;
    }
    BSAULong outSize = readType<BSAULong>(m_File);
    inSize -= sizeof(BSAULong);
    if (!plausibleUnpacked(inSize, outSize)) {
      return ERROR_INVALIDDATA;
    }
    std::unique_ptr<unsigned char[]> inBuffer(new unsigned char[inSize]);
    m_File.read(reinterpret_cast<char*>(inBuffer.get()), inSize);
    if (m_File.gcount() != static_cast<std::streamsize>(inSize)) {
      return ERROR_INVALIDDATA;
    }

    LZ4F_decompressionContext_t dcContext = nullptr;
    LZ4F_decompressOptions_t options      = {};
    LZ4F_createDecompressionContext(&dcContext, LZ4F_VERSION);
    size_t lzOutSize = outSize;
    size_t lzInSize  = inSize;

    std::unique_ptr<unsigned char[]> outBuffer(new unsigned char[outSize]);
    const size_t lzResult = LZ4F_decompress(dcContext, outBuffer.get(), &lzOutSize,
                                            inBuffer.get(), &lzInSize, &options);
    LZ4F_freeDecompressionContext(dcContext);

    // MO2 Revamped: the frame must decode whole (0) to exactly the declared
    // size. A truncated or damaged frame passed, and the buffer was written
    // out uninitialised; the context leaked on every file
    if (lzResult != 0 || lzOutSize != outSize) {
      return ERROR_INVALIDDATA;
    }
    outFile.write(reinterpret_cast<char*>(outBuffer.get()), outSize);
  } else {
    BSAULong inSize = file->m_FileSize;
    if (namePrefixed()) {
      std::string fullName = readBString(m_File);
      if (inSize <= fullName.length()) {
        // MO2 Revamped: the record is shorter than the name it starts
        // with: an error, not an empty file reported as extracted
        return ERROR_INVALIDDATA;
      }
      inSize -= fullName.length() + 1;
    }
    if (!remains(inSize)) {
      return ERROR_INVALIDDATA;
    }
    std::unique_ptr<unsigned char[]> inBuffer(new unsigned char[inSize]);
    m_File.read(reinterpret_cast<char*>(inBuffer.get()), inSize);
    if (m_File.gcount() != static_cast<std::streamsize>(inSize)) {
      return ERROR_INVALIDDATA;
    }
    BSAULong length = 0UL;
    boost::shared_array<unsigned char> buffer =
        decompress(inBuffer.get(), inSize, result, length);
    if (result == ERROR_NONE) {
      outFile.write(reinterpret_cast<char*>(buffer.get()), length);
    }
  }

  return result;
}

EErrorCode Archive::extract(File::Ptr file,
                            const std::filesystem::path& outputDirectory) const
{
  const std::filesystem::path fileName =
      archiveTarget(outputDirectory, file->getName());
  std::ofstream outputFile(fileName, fstream::out | fstream::binary | fstream::trunc);
  if (!outputFile.is_open()) {
    return ERROR_ACCESSFAILED;
  }

  EErrorCode result = ERROR_NONE;
  // MO2 Revamped: BA2 textures always go chunk by chunk through
  // extractCompressed, which handles stored and packed chunks alike;
  // compressed() only looks at the first chunk, so a texture with a stored
  // first chunk and packed later ones was read raw and came out corrupt
  if (compressed(file) || !file->m_TextureChunks.empty()) {
    result = extractCompressed(file, outputFile);
  } else {
    result = extractDirect(file, outputFile);
  }
  outputFile.close();
  return result;
}

void Archive::readFiles(std::queue<FileInfo>& queue, boost::mutex& mutex,
                        boost::interprocess::interprocess_semaphore& bufferCount,
                        boost::interprocess::interprocess_semaphore& queueFree,
                        std::vector<File::Ptr>::iterator begin,
                        std::vector<File::Ptr>::iterator end)
{
  for (; begin != end && !boost::this_thread::interruption_requested(); ++begin) {
    queueFree.wait();

    FileInfo fileInfo;
    fileInfo.file = *begin;
    size_t size   = static_cast<size_t>(fileInfo.file->m_FileSize);

    // MO2 Revamped: this runs on a thread of its own. An exception here (a
    // name or a size read past the end of a damaged archive, a texture chunk
    // that doesn't unpack) left the thread and ended MO2 through
    // std::terminate; a file skipped with `continue` was never queued, so the
    // extraction thread waited for it forever; a short read wrote the rest of
    // the buffer out uninitialised; and a chunk that didn't unpack was copied
    // from a null pointer. Such a file is now queued as failed, and counted
    // as a failure by the extraction thread.
    try {
    m_File.clear();
    m_File.seekg(fileInfo.file->m_DataOffset);
    if (m_Type != TYPE_FALLOUT4 && m_Type != TYPE_STARFIELD &&
        m_Type != TYPE_STARFIELD_LZ4_TEXTURE && m_Type != TYPE_FALLOUT4NG_7 &&
        m_Type != TYPE_FALLOUT4NG_8) {
      if (namePrefixed()) {
        std::string fullName = readBString(m_File);
        if (size <= fullName.length()) {
          throw data_invalid_exception("file shorter than its embedded name");
        }
        size -= fullName.length() + 1;
      }
      if (m_Type == TYPE_SKYRIMSE && compressed(fileInfo.file)) {
        if (size < sizeof(BSAULong)) {
          throw data_invalid_exception("record shorter than its size");
        }
        fileInfo.file->m_UncompressedFileSize = readType<BSAULong>(m_File);
        size -= 4;
        if (!plausibleUnpacked(size, fileInfo.file->m_UncompressedFileSize)) {
          throw data_invalid_exception("invalid unpacked size");
        }
      }
      if (!remains(size)) {
        throw data_invalid_exception("file past the end of the archive");
      }
      if (!fileInfo.file->m_TextureChunks.size()) {
        fileInfo.data =
            std::make_pair(boost::shared_array<unsigned char>(new unsigned char[size]),
                           static_cast<BSAULong>(size));
        readExactly(m_File, fileInfo.data.first.get(), size);
      }
    } else {
      if (!fileInfo.file->m_TextureChunks.size()) {
        if (size == 0)
          size = fileInfo.file->m_UncompressedFileSize;
        if (!remains(size)) {
          throw data_invalid_exception("file past the end of the archive");
        }
        fileInfo.data =
            std::make_pair(boost::shared_array<unsigned char>(new unsigned char[size]),
                           static_cast<BSAULong>(size));
        readExactly(m_File, fileInfo.data.first.get(), size);
      } else {
        fileInfo.file->m_UncompressedFileSize = 0L;
        // the sum wrapped around past 4 GB, and the chunks were then copied
        // past the end of a small buffer
        uint64_t total = 0;
        for (const FO4TextureChunk& chunk : fileInfo.file->m_TextureChunks) {
          const bool fits = chunk.packedSize > 0
                                ? plausibleUnpacked(chunk.packedSize, chunk.unpackedSize)
                                : chunk.unpackedSize <= m_ArchiveSize;
          if (!fits) {
            throw data_invalid_exception("invalid texture chunk size");
          }
          total += chunk.unpackedSize;
        }
        if (total > UINT32_MAX) {
          throw data_invalid_exception("invalid texture size");
        }
        BSAULong totalSize = static_cast<BSAULong>(total);
        std::unique_ptr<char[]> chunkData(new char[totalSize]);
        BSAULong currentPos = 0U;
        for (BSAUInt i = 0; i < fileInfo.file->m_TextureChunks.size(); ++i) {
          BSAULong length = fileInfo.file->m_TextureChunks[i].unpackedSize;
          // cov-exclude-begin: totalSize is the sum of these very chunks, so none can exceed what is left
          if (length > totalSize - currentPos) {
            throw data_invalid_exception("texture chunks larger than the texture");
          }
          // cov-exclude-end
          // MO2 Revamped: each chunk from its own offset. Packers that share
          // identical mips between textures don't store a texture's chunks one
          // after the other; reading on from the first chunk unpacked another
          // texture's data (and crashed beta 15)
          m_File.seekg(
              static_cast<std::streamoff>(fileInfo.file->m_TextureChunks[i].offset));
          if (!remains(fileInfo.file->m_TextureChunks[i].packedSize > 0
                           ? fileInfo.file->m_TextureChunks[i].packedSize
                           : length)) {
            throw data_invalid_exception("texture chunk past the end of the archive");
          }
          if (fileInfo.file->m_TextureChunks[i].packedSize > 0) {
            std::unique_ptr<char[]> chunk(
                new char[fileInfo.file->m_TextureChunks[i].packedSize]);
            readExactly(m_File, chunk.get(), fileInfo.file->m_TextureChunks[i].packedSize);
            if (m_Type == TYPE_FALLOUT4 || m_Type == TYPE_STARFIELD || m_Type == TYPE_FALLOUT4NG_7 || m_Type == TYPE_FALLOUT4NG_8) {
              EErrorCode result = ERROR_NONE;
              BSAULong unpacked = length;
              boost::shared_array<unsigned char> unpackedChunk = decompress(
                  reinterpret_cast<unsigned char*>(chunk.get()),
                  fileInfo.file->m_TextureChunks[i].packedSize, result, unpacked);
              if (result != ERROR_NONE || unpackedChunk.get() == nullptr ||
                  unpacked != length) {
                throw data_invalid_exception("texture chunk doesn't unpack");
              }
              memcpy(chunkData.get() + currentPos,
                     reinterpret_cast<char*>(unpackedChunk.get()), length);
            } else {
              std::unique_ptr<char[]> unpackedChunk(new char[length]);
              const int unpacked =
                  LZ4_decompress_safe(chunk.get(), unpackedChunk.get(),
                                      fileInfo.file->m_TextureChunks[i].packedSize, length);
              // MO2 Revamped: checked, as in extractCompressed()
              if (unpacked < 0 || static_cast<BSAULong>(unpacked) != length) {
                throw data_invalid_exception("texture chunk doesn't unpack");
              }
              memcpy(chunkData.get() + currentPos, unpackedChunk.get(), length);
            }
            fileInfo.file->m_UncompressedFileSize += length;
          } else {
            readExactly(m_File, chunkData.get() + currentPos, length);
          }
          currentPos += length;
        }
        fileInfo.file->m_FileSize = 0;
        fileInfo.data             = std::make_pair(boost::shared_array<unsigned char>(
                                           reinterpret_cast<unsigned char*>(chunkData.release())),
                                                   static_cast<BSAULong>(totalSize));
      }
    }
    } catch (const std::exception&) {
      fileInfo.data   = DataBuffer();
      fileInfo.failed = true;
    }

    {
      boost::interprocess::scoped_lock<boost::mutex> lock(mutex);
      queue.push(fileInfo);
    }
    bufferCount.post();
  }
}

inline bool fileExists(const std::filesystem::path& name)
{
  return ::GetFileAttributesW(name.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void Archive::extractFiles(const std::filesystem::path& targetDirectory,
                           std::queue<FileInfo>& queue, boost::mutex& mutex,
                           boost::interprocess::interprocess_semaphore& bufferCount,
                           boost::interprocess::interprocess_semaphore& queueFree,
                           int totalFiles, bool overwrite, int& filesDone,
                           int& failures)
{
  for (int i = 0; i < totalFiles; ++i) {
    bufferCount.wait();
    if (boost::this_thread::interruption_requested()) {
      break;
    }

    FileInfo fileInfo;

    {
      boost::interprocess::scoped_lock<boost::mutex> lock(mutex);
      fileInfo = queue.front();
      ++filesDone;
      queue.pop();
    }
    queueFree.post();

    if (fileInfo.failed) {
      ++failures;
      continue;
    }

    DataBuffer dataBuffer = fileInfo.data;

    const std::filesystem::path fileName =
        archiveTarget(targetDirectory, fileInfo.file->getFilePath());
    if (!overwrite && fileExists(fileName)) {
      continue;
    }

    std::ofstream outputFile(fileName, fstream::out | fstream::binary | fstream::trunc);

    // MO2 Revamped: counted, so extractAll() reports an incomplete extraction
    if (!outputFile.is_open()) {
      ++failures;
      continue;
    }

    if (m_Type != TYPE_FALLOUT4 && m_Type != TYPE_STARFIELD &&
        m_Type != TYPE_STARFIELD_LZ4_TEXTURE && m_Type != TYPE_FALLOUT4NG_7 &&
        m_Type != TYPE_FALLOUT4NG_8) {
      // BSA extraction
      if (compressed(fileInfo.file)) {
        // Decompress data
        if (m_Type != TYPE_SKYRIMSE) {
          // Oblivion - Skyrim LE use gzip compression
          EErrorCode result = ERROR_NONE;
          try {
            BSAULong length = 0UL;
            boost::shared_array<unsigned char> buffer =
                decompress(dataBuffer.first.get(), dataBuffer.second, result, length);
            if (buffer.get() != nullptr) {
              outputFile.write(reinterpret_cast<char*>(buffer.get()), length);
              buffer.reset();
            } else if (result == ERROR_NONE && length == 0) {
              // MO2 Revamped: an empty file stored compressed (just its size,
              // 0) is extracted as such: Fallout 3's Fallout - Meshes.bsa and
              // New Vegas' Fallout - Misc.bsa have placeholders like that
            } else {
              ++failures;
            }
          // cov-exclude-begin: decompress() catches its own errors; only an out-of-memory exception gets here
          } catch (const std::exception&) {
#pragma message("report error!")
            ++failures;
            dataBuffer.first.reset();
            fileInfo.data.first.reset();
            continue;
          }
          // cov-exclude-end
        } else {
          // Skyrim SE uses LZ4 Frame compression
          if (!fileInfo.file->m_TextureChunks.size()) {
            std::unique_ptr<char[]> outBuffer(
                new char[fileInfo.file->m_UncompressedFileSize]);

            LZ4F_decompressionContext_t dcContext = nullptr;
            LZ4F_decompressOptions_t options      = {};
            LZ4F_createDecompressionContext(&dcContext, LZ4F_VERSION);
            size_t outSize = fileInfo.file->m_UncompressedFileSize;
            size_t inSize  = dataBuffer.second;

            const size_t lzResult = LZ4F_decompress(dcContext, outBuffer.get(), &outSize,
                                                    dataBuffer.first.get(), &inSize, &options);
            LZ4F_freeDecompressionContext(dcContext);
            // MO2 Revamped: a frame that doesn't decode whole to the declared
            // size is a failure, not a file of uninitialised memory
            if (lzResult != 0 || outSize != fileInfo.file->m_UncompressedFileSize) {
              ++failures;
            } else {
              outputFile.write(outBuffer.get(), fileInfo.file->m_UncompressedFileSize);
            }
          }
        }
      } else {
        // No compression - just write the data.
        outputFile.write(reinterpret_cast<char*>(dataBuffer.first.get()),
                         dataBuffer.second);
      }
    } else {
      // BA2 format
      if (fileInfo.file->m_TextureChunks.size()) {
        // Texture stream format - requires building the header data for the DDS file
        bool isDX10                              = false;
        DirectX::DDS_HEADER_DXT10 DX10HeaderData = {};
        DirectX::DDS_HEADER DDSHeaderData =
            getDDSHeader(fileInfo.file, DX10HeaderData, isDX10);

        outputFile.write("DDS ", 4);
        char* DDSHeader = new char[sizeof(DDSHeaderData)];
        memcpy(DDSHeader, &DDSHeaderData, sizeof(DDSHeaderData));
        outputFile.write(DDSHeader, sizeof(DDSHeaderData));
        delete[] DDSHeader;

        if (isDX10) {
          // This format requires DX10 header info
          getDX10Header(DX10HeaderData, fileInfo.file, DDSHeaderData);

          char* DX10Header = new char[sizeof(DX10HeaderData)];
          memcpy(DX10Header, &DX10HeaderData, sizeof(DX10HeaderData));
          outputFile.write(DX10Header, sizeof(DX10HeaderData));
          delete[] DX10Header;
        }
      }

      EErrorCode result = ERROR_NONE;
      try {
        BSAULong length = fileInfo.file->m_UncompressedFileSize;
        if (fileInfo.file->m_FileSize > 0 && !fileInfo.file->m_TextureChunks.size()) {
          BSAULong length = fileInfo.file->m_UncompressedFileSize;
          boost::shared_array<unsigned char> buffer =
              decompress(dataBuffer.first.get(), dataBuffer.second, result, length);
          if (buffer.get() != nullptr) {
            outputFile.write(reinterpret_cast<char*>(buffer.get()), length);
            buffer.reset();
          } else {
            ++failures;
          }
        } else {
          outputFile.write(reinterpret_cast<char*>(dataBuffer.first.get()),
                           dataBuffer.second);
        }
      // cov-exclude-begin: decompress() catches its own errors; only an out-of-memory exception gets here
      } catch (const std::exception&) {
#pragma message("report error!")
        ++failures;
        dataBuffer.first.reset();
        fileInfo.data.first.reset();
        continue;
      }
      // cov-exclude-end
    }
    outputFile.flush();
    if (!outputFile) {
      ++failures;  // cov-exclude: the write failed after the file opened (a full disk)
    }
    dataBuffer.first.reset();
    fileInfo.data.first.reset();
  }
}

void Archive::createFolders(const std::filesystem::path& targetDirectory,
                            Folder::Ptr folder)
{
  // each folder from its whole path in the archive, always below the same
  // target: the folder tree splits names on the byte '\', which can be the
  // second byte of a double-byte character (Shift-JIS 表 is 95 5C), and only
  // the whole name converts back to the right folder
  for (std::vector<Folder::Ptr>::iterator iter = folder->m_SubFolders.begin();
       iter != folder->m_SubFolders.end(); ++iter) {
    const std::filesystem::path subDirName =
        archiveTarget(targetDirectory, (*iter)->getFullPath());
    ::CreateDirectoryW(subDirName.c_str(), nullptr);
    createFolders(targetDirectory, *iter);
  }
}

EErrorCode Archive::extractAll(
    const std::filesystem::path& outputDirectory,
    const boost::function<bool(int value, std::string fileName)>& progress,
    bool overwrite)
{
#pragma message("report errors")
  createFolders(outputDirectory, m_RootFolder);

  std::vector<File::Ptr> fileList;
  m_RootFolder->collectFiles(fileList);
  // MO2 Revamped: an archive without files read the first of none below (and
  // divided the progress by zero): MO2 crashed extracting an empty BSA or BA2
  if (fileList.empty()) {
    return ERROR_NONE;
  }
  std::sort(fileList.begin(), fileList.end(), ByOffset);
  m_File.seekg((*(fileList.begin()))->m_DataOffset);

  std::queue<FileInfo> buffers;
  boost::mutex queueMutex;
  int filesDone = 0;
  int failures  = 0;
  boost::interprocess::interprocess_semaphore bufferCount(0);
  boost::interprocess::interprocess_semaphore queueFree(100);

  boost::thread readerThread(boost::bind(&Archive::readFiles, this, boost::ref(buffers),
                                         boost::ref(queueMutex),
                                         boost::ref(bufferCount), boost::ref(queueFree),
                                         fileList.begin(), fileList.end()));

  // a lambda: boost::bind takes no more than nine arguments
  const int totalFiles = static_cast<int>(fileList.size());
  boost::thread extractThread([&, totalFiles] {
    extractFiles(outputDirectory, buffers, queueMutex, bufferCount, queueFree, totalFiles,
                 overwrite, filesDone, failures);
  });

  bool readerDone  = false;
  bool extractDone = false;
  bool canceled    = false;
  while (!readerDone || !extractDone) {
    if (!readerDone) {
      readerDone = readerThread.timed_join(boost::posix_time::millisec(100));
    }
    if (readerDone) {
      extractDone = extractThread.timed_join(boost::posix_time::millisec(100));
      // don't cancel extractor before reader is done or else reader may be stuck trying
      // to write to a queue
      if (canceled) {
        // ensure the extract thread wakes up.
        extractThread.interrupt();
        bufferCount.post();
      }
    }
    size_t index = (std::min)(static_cast<size_t>(filesDone), fileList.size() - 1);
    if (!progress((filesDone * 100) / static_cast<int>(fileList.size()),
                  fileList[index]->getName()) &&
        !canceled) {
      readerThread.interrupt();
      canceled = true;  // don't interrupt repeatedly
    }
  }

  // MO2 Revamped: files that couldn't be written or unpacked (a full disk)
  return failures > 0 ? ERROR_ACCESSFAILED : ERROR_NONE;
}

bool Archive::compressed(const File::Ptr& file) const
{
  if (m_Type != TYPE_FALLOUT4 && m_Type != TYPE_FALLOUT4NG_7 && m_Type != TYPE_FALLOUT4NG_8)
    return file->compressToggled() ^ defaultCompressed();
  return (file->m_FileSize > 0);
}

File::Ptr Archive::createFile(const std::string& name,
                              const std::filesystem::path& sourceName, bool compressed)
{
  // MO2 Revamped: the data is copied as it is (compressing isn't supported), so
  // the file is compressed only if that is the default of the archive; asking
  // for `compressed` wrote a record that claimed zlib over raw bytes
  (void)compressed;
  return File::Ptr(new File(name, sourceName, nullptr, defaultCompressed()));
}

void Archive::cleanFolder(Folder::Ptr folder)
{
  std::vector<Folder::Ptr> folders;
  folder->collectFolders(folders);
  for (Folder::Ptr subFolder : folders) {
    cleanFolder(subFolder);
  }
  std::vector<File::Ptr> files;
  folder->collectFiles(files);
  for (File::Ptr file : files) {
    file.reset();
  }
  folder.reset();
}

}  // namespace BSA
