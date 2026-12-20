// MO2 Revamped: what wabbajacklist_test and wabbajackinstaller_test build their lists from (not
// shipped): a stored zip writer, an OctoDiff writer, and a builder of .wabbajack files (the list's
// JSON, the files it carries and its image) with helpers for archives and directives.
#pragma once

#include "wabbajacklist.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdint>
#include <vector>

namespace wjkit
{
struct ZipFile
{
  QString name;  // ends with "/" for a folder
  QByteArray data;
};

inline quint32 crc32Of(const QByteArray& data)
{
  static quint32 table[256];
  static bool ready = false;
  if (!ready) {
    for (quint32 i = 0; i < 256; ++i) {
      quint32 c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      table[i] = c;
    }
    ready = true;
  }
  quint32 crc = ~quint32(0);
  for (char b : data) {
    crc = table[(crc ^ static_cast<quint8>(b)) & 0xff] ^ (crc >> 8);
  }
  return ~crc;
}

inline void put16(QByteArray& out, quint16 v)
{
  out.append(static_cast<char>(v & 0xff));
  out.append(static_cast<char>(v >> 8));
}
inline void put32(QByteArray& out, quint32 v)
{
  put16(out, v & 0xffff);
  put16(out, v >> 16);
}

// a zip of stored entries
inline QByteArray zipOf(const std::vector<ZipFile>& files)
{
  QByteArray out, central;
  for (const ZipFile& f : files) {
    const bool folder     = f.name.endsWith('/');
    const QByteArray name = f.name.toUtf8();
    const quint32 crc     = folder ? 0 : crc32Of(f.data);
    const quint32 offset  = static_cast<quint32>(out.size());
    put32(out, 0x04034b50);
    put16(out, 20);
    put16(out, 0x800);
    put16(out, 0);
    put16(out, 0x6000);
    put16(out, 0x5821);
    put32(out, crc);
    put32(out, static_cast<quint32>(f.data.size()));
    put32(out, static_cast<quint32>(f.data.size()));
    put16(out, static_cast<quint16>(name.size()));
    put16(out, 0);
    out.append(name);
    out.append(f.data);

    put32(central, 0x02014b50);
    put16(central, 20);
    put16(central, 20);
    put16(central, 0x800);
    put16(central, 0);
    put16(central, 0x6000);
    put16(central, 0x5821);
    put32(central, crc);
    put32(central, static_cast<quint32>(f.data.size()));
    put32(central, static_cast<quint32>(f.data.size()));
    put16(central, static_cast<quint16>(name.size()));
    put16(central, 0);
    put16(central, 0);
    put16(central, 0);
    put16(central, 0);
    put32(central, folder ? 0x10 : 0);
    put32(central, offset);
    central.append(name);
  }
  const quint32 centralOffset = static_cast<quint32>(out.size());
  out.append(central);
  put32(out, 0x06054b50);
  put16(out, 0);
  put16(out, 0);
  put16(out, static_cast<quint16>(files.size()));
  put16(out, static_cast<quint16>(files.size()));
  put32(out, static_cast<quint32>(central.size()));
  put32(out, centralOffset);
  put16(out, 0);
  return out;
}

inline bool write(const QString& path, const QByteArray& data)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

inline QByteArray read(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

inline uint64_t hash64(const QByteArray& d)
{
  return Wabbajack::XxHash64::of(d.constData(), std::size_t(d.size()));
}
inline QString b64(const QByteArray& d)
{
  return Wabbajack::hashToBase64(hash64(d));
}

// ---- OctoDiff ----------------------------------------------------------------------------
inline void putInt64(QByteArray& out, qint64 v)
{
  out.append(reinterpret_cast<const char*>(&v), 8);
}

// a delta from basis to target, as OctoDiff's BinaryDeltaWriter writes it
inline QByteArray octoDelta(const QByteArray& basis, const QByteArray& target, int chunk = 16)
{
  QByteArray out("OCTODELTA");
  out.append(char(1));
  const QByteArray algorithm("SHA1");
  out.append(char(algorithm.size()));
  out.append(algorithm);
  const QByteArray basisHash = QCryptographicHash::hash(basis, QCryptographicHash::Sha1);
  const qint32 hashLength    = qint32(basisHash.size());
  out.append(reinterpret_cast<const char*>(&hashLength), 4);
  out.append(basisHash);
  out.append(">>>");
  QHash<QByteArray, qint64> chunks;
  for (qint64 at = 0; at + chunk <= basis.size(); at += chunk) {
    const QByteArray c = basis.mid(at, chunk);
    if (!chunks.contains(c)) {
      chunks.insert(c, at);
    }
  }
  QByteArray pending;
  qint64 copyStart = -1, copyLength = 0;
  auto flushData = [&] {
    if (!pending.isEmpty()) {
      out.append(char(0x80));
      putInt64(out, pending.size());
      out.append(pending);
      pending.clear();
    }
  };
  auto flushCopy = [&] {
    if (copyLength > 0) {
      out.append(char(0x60));
      putInt64(out, copyStart);
      putInt64(out, copyLength);
      copyStart  = -1;
      copyLength = 0;
    }
  };
  qint64 i = 0;
  while (i < target.size()) {
    const auto it = i + chunk <= target.size() ? chunks.constFind(target.mid(i, chunk))
                                                : chunks.constEnd();
    if (it != chunks.constEnd()) {
      flushData();
      if (copyLength > 0 && copyStart + copyLength == it.value()) {
        copyLength += chunk;
      } else {
        flushCopy();
        copyStart  = it.value();
        copyLength = chunk;
      }
      i += chunk;
    } else {
      flushCopy();
      pending.append(target.at(i));
      ++i;
    }
  }
  flushCopy();
  flushData();
  return out;
}

// ---- a .wabbajack ------------------------------------------------------------------------
inline QJsonObject withType(const char* type, QJsonObject o)
{
  o.insert("$type", QString::fromLatin1(type));
  return o;
}

struct Spec
{
  QJsonObject top = {{"Name", "Test List"},
                     {"Author", "Tester"},
                     {"Description", "A list for tests"},
                     {"Version", "1.2.3"},
                     {"WabbajackVersion", "4.0"},
                     {"GameType", "SkyrimSpecialEdition"},
                     {"Website", "https://example.test"},
                     {"Readme", "https://example.test/readme"},
                     {"Community", "https://example.test/chat"},
                     {"IsNSFW", false}};
  QJsonArray archives;
  QJsonArray directives;
  std::vector<ZipFile> blobs;  // the files the list carries, by id
  QByteArray image;
  // used as the modlist as it is when set
  QByteArray rawModlist;
  bool useRaw       = false;
  QString modlistName = "modlist";

  void blob(const QString& id, const QByteArray& data) { blobs.push_back({id, data}); }

  QByteArray json() const
  {
    if (useRaw) {
      return rawModlist;
    }
    QJsonObject root = top;
    root.insert("Archives", archives);
    root.insert("Directives", directives);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
  }

  QByteArray zip() const
  {
    std::vector<ZipFile> files;
    files.push_back({modlistName, json()});
    if (!image.isEmpty()) {
      files.push_back({"modlist-image.png", image});
    }
    for (const ZipFile& b : blobs) {
      files.push_back(b);
    }
    return zipOf(files);
  }

  QString write(const QString& path) const
  {
    wjkit::write(path, zip());
    return path;
  }
};

// archives
inline QJsonObject archiveOf(const QByteArray& content, const QString& name,
                             const QJsonObject& state, const QString& meta = {})
{
  QJsonObject o = {{"Hash", b64(content)}, {"Name", name}, {"Size", content.size()}, {"State", state}};
  if (!meta.isEmpty()) {
    o.insert("Meta", meta);
  }
  return o;
}

// directives
inline QJsonObject fromArchive(const QByteArray& archive, const QStringList& inner,
                               const QString& to, const QByteArray& content,
                               const char* type = "FromArchive, Wabbajack.Lib")
{
  QJsonArray path = {b64(archive)};
  for (const QString& p : inner) {
    path.append(p);
  }
  return {{"$type", QString::fromLatin1(type)},
          {"Hash", b64(content)},
          {"Size", content.size()},
          {"To", to},
          {"ArchiveHashPath", path}};
}

inline QJsonObject inlineFile(const QString& id, const QString& to, const QByteArray& content,
                              const char* type = "InlineFile, Wabbajack.Lib")
{
  return {{"$type", QString::fromLatin1(type)},
          {"Hash", b64(content)},
          {"Size", content.size()},
          {"To", to},
          {"SourceDataID", id}};
}
}  // namespace wjkit
