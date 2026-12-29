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

#include "bsafile.h"
#include "bsaexception.h"
#include "bsafolder.h"
#include "filehash.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <memory>
#include <stdexcept>

using std::fstream;
using std::ifstream;
using std::ofstream;

namespace BSA
{

bool ByOffset(const File::Ptr& LHS, const File::Ptr& RHS)
{
  return LHS->getDataOffset() < RHS->getDataOffset();
}

File::File(std::fstream& file, Folder* folder)
    : m_Folder(folder), m_FileSize(0), m_UncompressedFileSize(0)
{
  m_NameHash         = readType<BSAHash>(file);
  m_FileSize         = readType<BSAULong>(file);
  m_DataOffset       = readType<BSAULong>(file);
  m_ToggleCompressed = m_FileSize & COMPRESSMASK;
  m_FileSize         = m_FileSize & SIZEMASK;
}

File::File(const std::string& name, Folder* folder, BSAULong fileSize,
           BSAHash dataOffset, BSAULong uncompressedFileSize, FO4TextureHeader header,
           std::vector<FO4TextureChunk>& texChunks)
    : m_Folder(folder), m_Name(name), m_FileSize(fileSize),
      m_UncompressedFileSize(uncompressedFileSize), m_DataOffset(dataOffset),
      m_TextureHeader(header), m_TextureChunks(texChunks)
{
  m_NameHash         = calculateBSAHash(name);
  m_ToggleCompressed = false;
  if (m_FileSize > 0 && m_UncompressedFileSize > 0)
    m_ToggleCompressed = true;
}

std::string File::getFilePath() const
{
  return m_Folder->getFullPath() + "\\" + m_Name;
}

void File::readFileName(fstream& file, bool testHashes)
{
  m_Name = readZString(file);
  if (testHashes) {
    if (calculateBSAHash(m_Name) != m_NameHash) {
      throw data_invalid_exception(
          makeString("invalid name hash for \"%s\" (%lx vs %lx)", m_Name.c_str(),
                     calculateBSAHash(m_Name), m_NameHash));
    }
  }
}

}  // namespace BSA
