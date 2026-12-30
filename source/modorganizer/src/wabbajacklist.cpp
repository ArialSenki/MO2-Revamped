#include "wabbajacklist.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <archive.h>
#include <iplugingame.h>
#include <log.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <QTemporaryDir>

#include <array>
#include <cstring>
#include <limits>

// boost::json, header-only: its sources are compiled here, once. It uses only
// Boost.Container's memory_resource class, which needs none of that library's
// compiled parts, so nothing is linked for it
#define BOOST_CONTAINER_NO_LIB
#include <boost/json/src.hpp>

using namespace MOBase;
namespace json = boost::json;

namespace Wabbajack
{

// ---- types ----------------------------------------------------------------

namespace
{

// "FromArchive, Wabbajack.Lib", "FromArchive", "MediaFireDownloader+State, ..."
QString baseType(QString t)
{
  const int comma = t.indexOf(u',');
  if (comma >= 0) {
    t.truncate(comma);
  }
  t = t.trimmed();
  if (t.endsWith(u"+State")) {
    t.chop(6);
  }
  return t;
}

DirectiveType directiveType(const QString& t)
{
  static const QHash<QString, DirectiveType> types = {
      {"FromArchive", DirectiveType::FromArchive},
      {"PatchedFromArchive", DirectiveType::PatchedFromArchive},
      {"TransformedTexture", DirectiveType::TransformedTexture},
      {"InlineFile", DirectiveType::InlineFile},
      {"RemappedInlineFile", DirectiveType::RemappedInlineFile},
      {"ArchiveMeta", DirectiveType::ArchiveMeta},
      {"PropertyFile", DirectiveType::PropertyFile},
      {"CreateBSA", DirectiveType::CreateBSA},
      {"MergedPatch", DirectiveType::MergedPatch},
  };
  return types.value(t, DirectiveType::Unknown);
}

Source sourceType(const QString& t)
{
  static const QHash<QString, Source> types = {
      {"NexusDownloader", Source::Nexus},
      {"Nexus", Source::Nexus},
      {"GameFileSourceDownloader", Source::GameFile},
      {"GameFileSource", Source::GameFile},
      {"HttpDownloader", Source::Http},
      {"HTTPDownloader", Source::Http},
      {"Http", Source::Http},
      {"WabbajackCDNDownloader", Source::WabbajackCdn},
      {"WabbajackCDN", Source::WabbajackCdn},
      {"GoogleDriveDownloader", Source::GoogleDrive},
      {"GoogleDrive", Source::GoogleDrive},
      {"MegaDownloader", Source::Mega},
      {"Mega", Source::Mega},
      {"MediaFireDownloader", Source::MediaFire},
      {"MediaFire", Source::MediaFire},
      {"ModDBDownloader", Source::ModDB},
      {"ModDB", Source::ModDB},
      {"LoversLabOAuthDownloader", Source::LoversLab},
      {"LoversLabDownloader", Source::LoversLab},
      {"LoversLab", Source::LoversLab},
      {"VectorPlexusOAuthDownloader", Source::LoversLab},
      {"VectorPlexusDownloader", Source::LoversLab},
      {"VectorPlexus", Source::LoversLab},
      {"TESAllianceDownloader", Source::LoversLab},
      {"TESAlliance", Source::LoversLab},
      {"ManualDownloader", Source::Manual},
      {"Manual", Source::Manual},
      {"BethesdaNetDownloader", Source::Bethesda},
      {"Bethesda", Source::Bethesda},
  };
  return types.value(t, Source::Unknown);
}

// ---- reading the JSON as a stream -----------------------------------------
//
// boost::json's basic_parser calls the handler for every token. The values at
// the top of the list (Name, Author...) and each element of Archives and
// Directives are built one at a time with a value_stack and handed over, so
// at no time is more than one element held as JSON.

class StreamHandler
{
public:
  static constexpr std::size_t maxDepth        = 256;
  static constexpr std::size_t max_array_size  = ListReadLimits{}.maxDirectives;
  static constexpr std::size_t max_object_size = ListReadLimits{}.maxObjectMembers;
  static constexpr std::size_t max_string_size = ListReadLimits{}.maxStringBytes;
  static constexpr std::size_t max_key_size    = ListReadLimits{}.maxKeyBytes;

  StreamHandler(const ListReadLimits& limits, QString& error)
      : m_limits(limits), m_error(error),
        m_directivesLeft(qMin(limits.maxDirectives, max_array_size)),
        m_metadataLeft(qMin(limits.maxMetadataBytes, ListReadLimits{}.maxMetadataBytes))
  {
    // Boost applies the hard string, key and object limits above directly.
    m_limits.maxArrayElements =
        qMin(limits.maxArrayElements, ListReadLimits{}.maxArrayElements);
    m_limits.maxElementBytes =
        qMin(limits.maxElementBytes, ListReadLimits{}.maxElementBytes);
    m_elementLeft = m_limits.maxElementBytes;
  }

  std::function<void(std::string_view key, json::value&&)> onTop;
  std::function<void(json::value&&)> onArchive;
  std::function<void(json::value&&)> onDirective;

  bool on_document_begin(json::error_code&) { return true; }
  bool on_document_end(json::error_code&) { return true; }

  bool on_object_begin(json::error_code& ec)
  {
    return begin(m_limits.maxObjectMembers, ec);
  }
  bool on_array_begin(json::error_code& ec)
  {
    if (!begin(m_limits.maxArrayElements, ec)) {
      return false;
    }
    // Archives: [ ... ] and Directives: [ ... ] are walked, not built
    if (m_depth == 2 && (m_key == "Archives" || m_key == "Directives")) {
      m_list        = m_key == "Archives" ? List::Archives : List::Directives;
      m_elementLeft = m_limits.maxElementBytes;
    }
    return true;
  }

  bool on_object_end(std::size_t n, json::error_code&)
  {
    return end([&] {
      m_stack.push_object(n);
    });
  }

  bool on_array_end(std::size_t n, json::error_code&)
  {
    if (m_depth == 2 && m_list != List::None) {
      // the end of Archives or Directives
      m_list = List::None;
      --m_depth;
      return true;
    }
    return end([&] {
      m_stack.push_array(n);
    });
  }

  bool on_key_part(json::string_view s, std::size_t total, json::error_code& ec)
  {
    if (!text(s, total, m_limits.maxKeyBytes, ec)) {
      return false;
    }
    if (m_depth == 1) {
      newKey();
      m_key.append(s.data(), s.size());
    } else if (building()) {
      m_stack.push_chars(s);
    }
    return true;
  }

  bool on_key(json::string_view s, std::size_t total, json::error_code& ec)
  {
    if (!text(s, total, m_limits.maxKeyBytes, ec)) {
      return false;
    }
    if (m_depth == 1) {
      newKey();
      m_key.append(s.data(), s.size());
      m_haveKey = true;
    } else if (building()) {
      m_stack.push_key(s);
    }
    return true;
  }

  bool on_string_part(json::string_view s, std::size_t total, json::error_code& ec)
  {
    if ((!m_scalarStarted && !startValue(ec)) ||
        !text(s, total, m_limits.maxStringBytes, ec)) {
      return false;
    }
    m_scalarStarted = true;
    if (building() || topScalar()) {
      m_stack.push_chars(s);
    }
    return true;
  }

  bool on_string(json::string_view s, std::size_t total, json::error_code& ec)
  {
    if (!text(s, total, m_limits.maxStringBytes, ec)) {
      return false;
    }
    return scalar(ec, [&] {
      m_stack.push_string(s);
    });
  }

  bool on_number_part(json::string_view, json::error_code&) { return true; }
  bool on_int64(int64_t i, json::string_view, json::error_code& ec)
  {
    return scalar(ec, [&] {
      m_stack.push_int64(i);
    });
  }
  bool on_uint64(uint64_t u, json::string_view, json::error_code& ec)
  {
    return scalar(ec, [&] {
      m_stack.push_uint64(u);
    });
  }
  bool on_double(double d, json::string_view, json::error_code& ec)
  {
    return scalar(ec, [&] {
      m_stack.push_double(d);
    });
  }
  bool on_bool(bool b, json::error_code& ec)
  {
    return scalar(ec, [&] {
      m_stack.push_bool(b);
    });
  }
  bool on_null(json::error_code& ec)
  {
    return scalar(ec, [&] {
      m_stack.push_null();
    });
  }
  // cov-exclude-begin: the parser isn't given allow_comments, so it never reports one
  bool on_comment_part(json::string_view, json::error_code&) { return true; }
  bool on_comment(json::string_view, json::error_code&) { return true; }
  // cov-exclude-end

private:
  enum class List
  {
    None,
    Archives,
    Directives
  };

  ListReadLimits m_limits;
  QString& m_error;
  std::size_t m_directivesLeft;
  std::size_t m_archivesLeft = DownloadLimits::maxArchives;
  std::size_t m_metadataLeft;
  std::size_t m_elementLeft;
  std::array<std::size_t, maxDepth> m_membersLeft{};
  json::value_stack m_stack;
  std::size_t m_depth = 0;  // containers open
  std::string m_key;        // the key at the top of the list
  bool m_haveKey       = false;
  bool m_scalarStarted = false;
  List m_list          = List::None;

  // a key at the top after a value: the key before it is done with
  void newKey()
  {
    if (m_haveKey) {
      m_key.clear();
      m_haveKey = false;
    }
  }

  // the depth an element being built starts at
  std::size_t baseDepth() const { return m_list != List::None ? 2 : 1; }
  bool building() const { return m_depth > baseDepth(); }
  bool topScalar() const { return m_depth == baseDepth() && m_depth >= 1; }

  static bool tooLarge(json::error_code& ec)
  {
    ec = json::error::input_error;
    return false;
  }

  bool charge(std::size_t bytes, json::error_code& ec)
  {
    if (bytes > m_metadataLeft || bytes > m_elementLeft) {
      return tooLarge(ec);
    }
    m_metadataLeft -= bytes;
    m_elementLeft -= bytes;
    return true;
  }

  // Boost supplies a running decoded length, including earlier fragments.
  // Charge just this fragment, allowing for conversion to UTF-16.
  bool text(json::string_view part, std::size_t total, std::size_t limit,
            json::error_code& ec)
  {
    if (total > limit) {
      return tooLarge(ec);
    }
    return charge(2 * part.size(), ec);
  }

  // Reserve a slot and a minimum metadata cost before pushing anything.
  // Count streamed entries across repeated keys, even ignored non-objects.
  // Size describes disk output and cannot pay for these in-memory records.
  bool startValue(json::error_code& ec)
  {
    if (m_depth == baseDepth() && !m_error.isEmpty()) {
      return tooLarge(ec);
    }
    std::size_t cost = 32;  // one JSON value, including empty containers
    if (m_depth == 2 && m_list != List::None) {
      const bool archive = m_list == List::Archives;
      auto& left         = archive ? m_archivesLeft : m_directivesLeft;
      if (!left) {
        m_error = archive ? QCoreApplication::translate(
                                "Wabbajack", "The list has too many archives.")
                          : QCoreApplication::translate(
                                "Wabbajack", "The list has too many directives.");
        return tooLarge(ec);
      }
      --left;
      cost = archive ? 512 : 256;  // record and its summary/index entries
    } else if (m_depth) {
      auto& left = m_membersLeft[m_depth - 1];
      if (!left) {
        return tooLarge(ec);
      }
      --left;
    }
    if (!charge(cost, ec)) {
      return false;
    }
    if (m_depth == baseDepth()) {
      m_stack.reset();
    }
    return true;
  }

  bool begin(std::size_t members, json::error_code& ec)
  {
    if (!startValue(ec)) {
      return false;
    }
    m_membersLeft[m_depth++] = members;  // parser stops at maxDepth
    if (m_depth == 1) {
      m_elementLeft = m_limits.maxElementBytes;  // first top-level value
    }
    return true;
  }

  template <class Push>
  bool end(Push push)
  {
    if (m_depth == 1) {
      // the end of the list
      m_depth = 0;
      return true;
    }
    push();
    --m_depth;
    if (m_depth == baseDepth()) {
      deliver();
    }
    return true;
  }

  template <class Push>
  bool scalar(json::error_code& ec, Push push)
  {
    if (!m_scalarStarted && !startValue(ec)) {
      return false;
    }
    m_scalarStarted = false;
    if (building()) {
      push();
    } else if (topScalar()) {
      push();
      deliver();
    }
    return true;
  }

  void deliver()
  {
    json::value v = m_stack.release();
    m_elementLeft = m_limits.maxElementBytes;
    if (m_list == List::Archives) {
      if (onArchive) {
        onArchive(std::move(v));
      }
    } else if (m_list == List::Directives) {
      if (onDirective) {
        onDirective(std::move(v));
      }
    } else {
      if (onTop) {
        onTop(m_key, std::move(v));
      }
      m_key.clear();
      m_haveKey = false;
    }
  }
};

QString str(const json::object& o, std::string_view key)
{
  const json::value* v = o.if_contains(key);
  if (v == nullptr) {
    return {};
  }
  if (v->is_string()) {
    const auto& s = v->get_string();
    return QString::fromUtf8(s.data(), qsizetype(s.size()));
  }
  if (v->is_int64()) {
    return QString::number(v->get_int64());
  }
  if (v->is_uint64()) {
    return QString::number(v->get_uint64());
  }
  return {};
}

qint64 num(const json::object& o, std::string_view key)
{
  const json::value* v = o.if_contains(key);
  if (v == nullptr) {
    return 0;
  }
  if (v->is_int64()) {
    return v->get_int64();
  }
  if (v->is_uint64()) {
    const uint64_t n = v->get_uint64();
    return n <= uint64_t(std::numeric_limits<qint64>::max()) ? qint64(n) : -1;
  }
  if (v->is_double()) {
    const double n = v->get_double();
    return n >= 0 && n < 0x1p63 && double(qint64(n)) == n ? qint64(n) : -1;
  }
  if (v->is_string()) {
    bool ok = false;
    const qint64 n = str(o, key).toLongLong(&ok);
    return ok ? n : -1;
  }
  return 0;
}

// a hash the list gives; *bad set when it gives one that isn't (not a string,
// or not 8 bytes of Base64). Absent or null: 0, nothing to check, as before
uint64_t hashOf(const json::object& o, std::string_view key, bool* bad)
{
  const json::value* v = o.if_contains(key);
  if (v == nullptr || v->is_null()) {
    return 0;
  }
  bool ok = false;
  const uint64_t h =
      v->is_string() ? hashFromBase64(QString::fromUtf8(v->get_string().data(),
                                                        qsizetype(v->get_string().size())),
                                      &ok)
                     : 0;
  if (!ok) {
    *bad = true;
  }
  return h;
}

QByteArray compact(const json::object& o, std::initializer_list<std::string_view> keys)
{
  json::object out;
  for (auto k : keys) {
    if (const json::value* v = o.if_contains(k)) {
      out[k] = *v;
    }
  }
  if (out.empty()) {
    return {};
  }
  const std::string s = json::serialize(out);
  return QByteArray(s.data(), qsizetype(s.size()));
}

Archive toArchive(const json::object& o)
{
  Archive a;
  a.hash = hashOf(o, "Hash", &a.badHash);
  a.name = str(o, "Name");
  // Unknown sizes remain usable for local/manual files verified by hash.
  a.size = qMax<qint64>(0, num(o, "Size"));
  a.meta = str(o, "Meta");

  const json::value* sv = o.if_contains("State");
  if (sv == nullptr || !sv->is_object()) {
    return a;
  }
  const json::object& s = sv->get_object();
  a.sourceType          = baseType(str(s, "$type"));
  a.source              = sourceType(a.sourceType);

  switch (a.source) {
  case Source::Nexus:
    a.nexusGame = str(s, "GameName");
    if (a.nexusGame.isEmpty()) {
      a.nexusGame = str(s, "Game");
    }
    a.modId   = num(s, "ModID");
    a.fileId  = num(s, "FileID");
    a.modName = str(s, "Name");
    a.author  = str(s, "Author");
    a.version = str(s, "Version");
    break;
  case Source::GameFile:
    a.game        = str(s, "Game");
    a.gameFile    = str(s, "GameFile");
    a.gameVersion = str(s, "GameVersion");
    break;
  case Source::GoogleDrive:
    a.url = str(s, "Id");
    break;
  case Source::LoversLab:
    a.url = str(s, "IPS4Url");
    if (a.url.isEmpty()) {
      a.url = str(s, "URL");
    }
    a.modName = str(s, "Name");
    a.author  = str(s, "Author");
    a.version = str(s, "Version");
    break;
  case Source::Manual:
    a.url    = str(s, "Url");
    a.prompt = str(s, "Prompt");
    break;
  case Source::Bethesda:
    a.modName = str(s, "Name");
    break;
  default:
    a.url = str(s, "Url");
    if (a.url.isEmpty()) {
      a.url = str(s, "URL");
    }
    if (a.source == Source::Http) {
      if (const json::value* h = s.if_contains("Headers"); h != nullptr && h->is_array()) {
        for (const auto& v : h->get_array()) {
          if (v.is_string()) {
            a.headers.append(
                QString::fromUtf8(v.get_string().data(), qsizetype(v.get_string().size())));
          }
        }
      }
    }
    break;
  }
  return a;
}

Directive toDirective(const json::object& o)
{
  Directive d;
  d.type = directiveType(baseType(str(o, "$type")));
  d.hash = hashOf(o, "Hash", &d.badHash);
  const json::value* size = o.if_contains("Size");
  d.hasSize = size != nullptr && !size->is_null();
  if (d.hasSize) {
    d.size = size->is_number() || size->is_string() ? num(o, "Size") : -1;
  }
  d.to   = str(o, "To");
  d.to.replace(u'/', u'\\');

  if (const json::value* p = o.if_contains("ArchiveHashPath"); p != nullptr && p->is_array()) {
    const json::array& parts = p->get_array();
    for (std::size_t i = 0; i < parts.size(); ++i) {
      if (!parts[i].is_string()) {
        // the archive's hash must be one: without it the file can't be found
        if (i == 0) {
          d.badHash = true;
        }
        continue;
      }
      const auto& s = parts[i].get_string();
      const QString part = QString::fromUtf8(s.data(), qsizetype(s.size()));
      if (i == 0) {
        bool ok       = false;
        d.archiveHash = hashFromBase64(part, &ok);
        if (!ok) {
          d.badHash = true;
        }
      } else {
        d.archivePath.append(part);
      }
    }
  }

  switch (d.type) {
  case DirectiveType::InlineFile:
  case DirectiveType::RemappedInlineFile:
  case DirectiveType::ArchiveMeta:
  case DirectiveType::PropertyFile:
    d.dataId = str(o, "SourceDataID");
    break;
  case DirectiveType::PatchedFromArchive:
    d.dataId = str(o, "PatchID");
    break;
  case DirectiveType::MergedPatch:
    d.dataId = str(o, "PatchID");
    d.extra  = compact(o, {"Sources"});
    break;
  case DirectiveType::CreateBSA:
    d.dataId = str(o, "TempID");
    d.extra  = compact(o, {"State", "FileStates"});
    break;
  case DirectiveType::TransformedTexture:
    d.extra = compact(o, {"ImageState"});
    break;
  default:
    break;
  }
  return d;
}

// the part of a relative path before its first backslash, lowercase
QString firstPart(const QString& path, QString* second = nullptr)
{
  const int slash = path.indexOf(u'\\');
  if (slash < 0) {
    if (second != nullptr) {
      second->clear();
    }
    return {};
  }
  if (second != nullptr) {
    const int next = path.indexOf(u'\\', slash + 1);
    *second        = next < 0 ? path.mid(slash + 1) : path.mid(slash + 1, next - slash - 1);
  }
  return path.left(slash).toLower();
}

// takes "modlist" (or "modlist.json") and the image out of the zip
bool extractEntries(const QString& path, const QString& into, QString* listFile,
                    QString* imageFile, QString* error, const std::atomic_bool* cancel)
{
  std::unique_ptr<::Archive> archive = CreateArchive();
  if (!archive->isValid()) {
    *error = QCoreApplication::translate("Wabbajack", "the archive library couldn't be loaded");
    return false;
  }
  if (!archive->open(path.toStdWString(), {})) {
    *error = QCoreApplication::translate("Wabbajack", "it couldn't be opened as a zip file");
    return false;
  }

  FileData* list     = nullptr;
  FileData* oldList  = nullptr;
  FileData* image    = nullptr;
  for (FileData* f : archive->getFileList()) {
    if (f->isDirectory()) {
      continue;
    }
    const QString name = QString::fromStdWString(f->getArchiveFilePath());
    if (name.compare(u"modlist", Qt::CaseInsensitive) == 0) {
      list = f;
    } else if (name.compare(u"modlist.json", Qt::CaseInsensitive) == 0) {
      oldList = f;
    } else if (name.compare(u"modlist-image.png", Qt::CaseInsensitive) == 0) {
      image = f;
    }
  }
  if (list == nullptr) {
    list = oldList;
  }
  if (list == nullptr) {
    archive->close();
    *error = QCoreApplication::translate("Wabbajack",
                                         "it has no modlist inside: it isn't a Wabbajack list");
    return false;
  }

  // MO2 Revamped: the biggest real lists' modlist is a few hundred MB; a far
  // larger one (a zip bomb) isn't written out
  constexpr uint64_t MaxModlistSize = uint64_t(4) << 30;
  if (list->getSize() > MaxModlistSize) {
    archive->close();
    *error = QCoreApplication::translate("Wabbajack", "its modlist is too large");
    return false;
  }
  list->addOutputFilePath(L"modlist");
  if (image != nullptr && image->getSize() > (uint64_t(64) << 20)) {
    image = nullptr;
  }
  if (image != nullptr) {
    image->addOutputFilePath(L"modlist-image.png");
  }
  // a modlist of hundreds of MB takes a while: stopping (closing the window,
  // quitting MO2) doesn't wait for its end
  ::Archive* raw = archive.get();
  auto progress  = [raw, cancel](::Archive::ProgressType, uint64_t, uint64_t) {
    if (cancel != nullptr && cancel->load()) {
      raw->cancel();
    }
  };
  const bool ok =
      archive->extract(QDir::toNativeSeparators(into).toStdWString(), progress, {}, {});
  archive->close();
  if (cancel != nullptr && cancel->load()) {
    *error = QCoreApplication::translate("Wabbajack", "stopped");
    return false;
  }
  if (!ok) {
    *error = QCoreApplication::translate("Wabbajack", "its modlist couldn't be extracted");
    return false;
  }
  *listFile  = QDir(into).filePath("modlist");
  *imageFile = image != nullptr ? QDir(into).filePath("modlist-image.png") : QString();
  return true;
}

}  // namespace

bool isListFile(const QString& path)
{
  return path.endsWith(u".wabbajack", Qt::CaseInsensitive) && QFileInfo(path).isFile();
}

std::optional<ModList> readModList(const QString& path, QString* error,
                                   bool keepDirectives, const std::atomic_bool* cancel,
                                   const ListReadLimits& limits)
{
  QString dummy;
  if (error == nullptr) {
    error = &dummy;
  }

  QTemporaryDir temp;
  if (!temp.isValid()) {
    *error = QCoreApplication::translate("Wabbajack", "no temporary folder could be made");
    return std::nullopt;
  }

  QString listFile, imageFile;
  if (!extractEntries(path, temp.path(), &listFile, &imageFile, error, cancel)) {
    return std::nullopt;
  }

  ModList list;
  QSet<QString> unknown;

  // what is needed after the whole list is read: which archives are Mod
  // Organizer's own, known only once every directive has been seen
  struct Use
  {
    uint64_t archive;
    qint64 size;
    bool installed;
  };
  std::vector<Use> uses;
  QSet<uint64_t> modOrganizerArchives;
  struct PluginUse
  {
    uint64_t archive;
    QString name;
  };
  std::vector<PluginUse> plugins;
  QSet<QString> profiles;
  // lower case -> as the list spells it (QMap: sorted, and one per file)
  QMap<QString, QString> gamePrograms;

  QString limitError;
  json::parse_options options;
  options.max_depth          = StreamHandler::maxDepth;
  options.allow_invalid_utf8 = true;
  json::basic_parser<StreamHandler> parser(options, limits, limitError);
  auto* handler = &parser.handler();

  handler->onTop = [&](std::string_view key, json::value&& v) {
    auto text = [&] {
      if (v.is_string()) {
        const auto& s = v.get_string();
        return QString::fromUtf8(s.data(), qsizetype(s.size()));
      }
      return QString();
    };
    if (key == "Name") {
      list.name = text();
    } else if (key == "Author") {
      list.author = text();
    } else if (key == "Description") {
      list.description = text();
    } else if (key == "Version") {
      list.version = text();
    } else if (key == "WabbajackVersion") {
      list.wabbajackVersion = text();
    } else if (key == "GameType") {
      list.game = text();
    } else if (key == "Website") {
      list.website = text();
    } else if (key == "Readme") {
      list.readme = text();
    } else if (key == "Community") {
      list.community = text();
    } else if (key == "IsNSFW") {
      list.nsfw = v.is_bool() && v.get_bool();
    }
  };

  qint64 archiveBytes   = 0;
  qint64 directiveBytes = 0;
  handler->onArchive = [&](json::value&& v) {
    if (!limitError.isEmpty() || !v.is_object()) {
      return;
    }
    Archive a = toArchive(v.get_object());
    // The summary adds sizes by source, including manual and game files.
    // The smaller automatic-transfer budget is applied by DownloadQueue.
    if (a.size > std::numeric_limits<qint64>::max() - archiveBytes) {
      limitError = QCoreApplication::translate("Wabbajack", "The archive sizes are too large.");
      return;
    }
    archiveBytes += a.size;
    if (a.source == Source::Unknown) {
      unknown.insert(a.sourceType.isEmpty() ? QStringLiteral("?") : a.sourceType);
    }
    list.archiveByHash.insert(a.hash, int(list.archives.size()));
    list.archives.push_back(std::move(a));
  };

  handler->onDirective = [&](json::value&& v) {
    if (!limitError.isEmpty() || !v.is_object()) {
      return;
    }
    const json::object& o = v.get_object();
    Directive d           = toDirective(o);
    if (d.size < 0 || d.size > DownloadLimits::maxArchiveBytes ||
        d.size > DownloadLimits::maxBytes - directiveBytes) {
      limitError = QCoreApplication::translate("Wabbajack", "The list has invalid or excessive file sizes.");
      return;
    }
    directiveBytes += d.size;
    if (d.type == DirectiveType::Unknown) {
      const QString type = baseType(str(o, "$type"));
      unknown.insert(type.isEmpty() ? QStringLiteral("?") : type);
    }

    ++list.directiveCount;
    TypeCount& c = list.byType[int(d.type)];
    ++c.count;
    c.size += d.size;

    if (d.archiveHash != 0) {
      uses.push_back({d.archiveHash, d.size, d.type != DirectiveType::ArchiveMeta});
      if (d.to.compare(u"ModOrganizer.exe", Qt::CaseInsensitive) == 0) {
        modOrganizerArchives.insert(d.archiveHash);
      }
    }

    QString second;
    const QString first = firstPart(d.to, &second);
    // profiles\<name>\<file>: a file straight in profiles\ names no profile
    if (first == u"profiles" && !second.isEmpty() && d.to.count(u'\\') >= 2) {
      profiles.insert(second);
    } else if (first == u"plugins" && !second.isEmpty()) {
      plugins.push_back({d.archiveHash, second});
    }

    // what ends on disk: not the .meta files (they go with the downloads)
    if (d.type != DirectiveType::ArchiveMeta) {
      list.installSize += d.size;
      list.longestPath = qMax(list.longestPath, int(d.to.size()));
      if (d.to.endsWith(u".exe", Qt::CaseInsensitive)) {
        list.programs.insert(QString(d.to).replace(u'/', u'\\').toLower());
      }
      // the folders whose files go into the game's folder (wabbajackinstance.cpp's
      // forGameFolder; its sources and debug symbols stay out, as there)
      const QString to = QString(d.to).replace(u'/', u'\\');
      const int slash  = to.indexOf(u'\\');
      if (slash > 0 && slash + 1 < to.size()) {
        const QString top  = to.left(slash);
        const QString rest = to.mid(slash + 1);
        const QString low  = rest.toLower();
        const bool forGame =
            top.compare(u"__Files Requiring Manual Install", Qt::CaseInsensitive) == 0 ||
            top.compare(u"Game Folder Files", Qt::CaseInsensitive) == 0 ||
            top.compare(u"Manual Game Files", Qt::CaseInsensitive) == 0;
        if (forGame && !low.startsWith(u"src\\") &&
            (low.endsWith(u".exe") || low.endsWith(u".dll") || low.endsWith(u".asi"))) {
          gamePrograms.insert(low, rest);
        }
      }
    }

    if (keepDirectives) {
      list.directives.push_back(std::move(d));
    }
  };

  QFile f(listFile);
  if (!f.open(QIODevice::ReadOnly)) {
    *error = QCoreApplication::translate("Wabbajack", "its modlist couldn't be read");
    return std::nullopt;
  }

  QByteArray chunk(4 * 1024 * 1024, Qt::Uninitialized);
  bool first = true;
  json::error_code ec;
  for (;;) {
    if (cancel != nullptr && cancel->load()) {
      *error = QStringLiteral("cancelled");
      return std::nullopt;
    }
    const qint64 n = f.read(chunk.data(), chunk.size());
    if (n < 0) {
      *error = QCoreApplication::translate("Wabbajack", "its modlist couldn't be read");
      return std::nullopt;
    }
    const char* data = chunk.constData();
    std::size_t size = std::size_t(n);
    if (first) {
      first = false;
      if (size >= 3 && std::memcmp(data, "\xEF\xBB\xBF", 3) == 0) {
        data += 3;
        size -= 3;
      }
    }
    const bool more = n > 0;
    parser.write_some(more, data, size, ec);
    if (!limitError.isEmpty()) {
      *error = limitError;
      return std::nullopt;
    }
    if (ec == json::error::input_error || ec == json::error::string_too_large ||
        ec == json::error::key_too_large || ec == json::error::object_too_large ||
        ec == json::error::array_too_large) {
      *error = QCoreApplication::translate("Wabbajack", "its modlist is too large");
      return std::nullopt;
    }
    if (ec) {
      *error = QCoreApplication::translate("Wabbajack", "its modlist is not valid JSON (%1)")
                   .arg(QString::fromStdString(ec.message()));
      return std::nullopt;
    }
    if (!more) {
      break;
    }
  }
  f.close();

  if (imageFile.isEmpty() == false) {
    QFile img(imageFile);
    if (img.open(QIODevice::ReadOnly) && img.size() < 32 * 1024 * 1024) {
      list.image = img.readAll();
    }
  }

  // Mod Organizer's own archives, and what the directives take from each
  for (const uint64_t h : modOrganizerArchives) {
    const int i = list.archiveByHash.value(h, -1);
    if (i >= 0) {
      list.archives[std::size_t(i)].isModOrganizer = true;
    }
  }
  for (const Use& u : uses) {
    const int i = list.archiveByHash.value(u.archive, -1);
    if (i >= 0) {
      ++list.archives[std::size_t(i)].uses;
    }
    if (modOrganizerArchives.contains(u.archive)) {
      ++list.modOrganizerFiles.count;
      list.modOrganizerFiles.size += u.size;
      if (u.installed) {
        list.installSize -= u.size;
      }
    }
  }
  if (keepDirectives) {
    for (Directive& d : list.directives) {
      d.modOrganizerFile = d.archiveHash != 0 && modOrganizerArchives.contains(d.archiveHash);
    }
  }

  // the files that go into BSAs are written once, as the BSA, and the BSA's own
  // size is 0 in the list: they stay counted, the BSA is not counted again
  QSet<QString> pluginNames;
  for (const PluginUse& p : plugins) {
    if (!modOrganizerArchives.contains(p.archive)) {
      pluginNames.insert(p.name);
    }
  }
  list.extraPlugins = pluginNames.values();
  list.extraPlugins.sort(Qt::CaseInsensitive);
  list.profiles = profiles.values();
  list.profiles.sort(Qt::CaseInsensitive);
  list.unknownTypes = unknown.values();
  list.unknownTypes.sort();
  list.gameFolderPrograms = gamePrograms.values();

  log::debug("wabbajack: read '{}': {} archives, {} directives", list.name,
             list.archives.size(), list.directiveCount);
  return list;
}

// ---- games ----------------------------------------------------------------

namespace
{

struct GameRow
{
  const char16_t* wabbajack;
  const char16_t* nexus;
  const char16_t* mo2;
};

// from Wabbajack's GameRegistry
constexpr GameRow Games[] = {
    {u"Morrowind", u"morrowind", u"Morrowind"},
    {u"Oblivion", u"oblivion", u"Oblivion"},
    {u"Fallout3", u"fallout3", u"Fallout 3"},
    {u"FalloutNewVegas", u"newvegas", u"New Vegas"},
    {u"Skyrim", u"skyrim", u"Skyrim"},
    {u"SkyrimSpecialEdition", u"skyrimspecialedition", u"Skyrim Special Edition"},
    {u"Fallout4", u"fallout4", u"Fallout 4"},
    {u"SkyrimVR", u"skyrimspecialedition", u"Skyrim VR"},
    {u"Enderal", u"enderal", u"Enderal"},
    {u"EnderalSpecialEdition", u"enderalspecialedition", u"Enderal Special Edition"},
    {u"Fallout4VR", u"fallout4", u"Fallout 4 VR"},
    {u"DarkestDungeon", u"darkestdungeon", u"Darkest Dungeon"},
    {u"Dishonored", u"dishonored", u"Dishonored"},
    {u"Witcher", u"witcher", u"The Witcher: Enhanced Edition"},
    {u"Witcher3", u"witcher3", u"The Witcher 3: Wild Hunt"},
    {u"StardewValley", u"stardewvalley", u"Stardew Valley"},
    {u"KingdomComeDeliverance", u"kingdomcomedeliverance", u"Kingdom Come: Deliverance"},
    {u"MechWarrior5Mercenaries", u"mechwarrior5mercenaries", u"Mechwarrior 5: Mercenaries"},
    {u"NoMansSky", u"nomanssky", u"No Man's Sky"},
    {u"DragonAgeOrigins", u"dragonage", u"Dragon Age: Origins"},
    {u"DragonAge2", u"dragonage2", u"Dragon Age 2"},
    {u"DragonAgeInquisition", u"dragonageinquisition", u"Dragon Age: Inquisition"},
    {u"KerbalSpaceProgram", u"kerbalspaceprogram", u"Kerbal Space Program"},
    {u"Terraria", u"", u"Terraria"},
    {u"Cyberpunk2077", u"cyberpunk2077", u"Cyberpunk 2077"},
    {u"Sims4", u"thesims4", u"The Sims 4"},
    {u"DragonsDogma", u"dragonsdogma", u"Dragon's Dogma: Dark Arisen"},
    {u"KarrynsPrison", u"", u"Karryn's Prison"},
    {u"Valheim", u"valheim", u"Valheim"},
    {u"MountAndBlade2Bannerlord", u"mountandblade2bannerlord", u"Mount & Blade II: Bannerlord"},
    {u"FinalFantasy7Remake", u"finalfantasy7remake", u"FINAL FANTASY VII REMAKE INTERGRADE"},
    {u"BaldursGate3", u"baldursgate3", u"Baldur's Gate 3"},
    {u"Starfield", u"starfield", u"Starfield"},
    {u"Stalker2", u"stalker2heartofchornobyl", u"S.T.A.L.K.E.R. 2"},
    {u"SevenDaysToDie", u"7daystodie", u"7 Days to Die"},
    {u"OblivionRemastered", u"oblivionremastered", u"Oblivion Remastered"},
    {u"Fallout76", u"fallout76", u"Fallout 76"},
    {u"Fallout4London", u"fallout4london", u"Fallout 4 London"},
    {u"Warhammer40kDarktide", u"warhammer40kdarktide", u"Warhammer 40,000: Darktide"},
    {u"Kotor2", u"kotor2", u"STAR WARS Knights of the Old Republic II The Sith Lords"},
    {u"VtMB", u"vampirebloodlines", u"Vampire - The Masquerade: Bloodlines"},
    {u"VtMB2", u"vtmbloodlines2", u"Vampire: The Masquerade - Bloodlines 2"},
    {u"AliceMadnessReturns", u"alicemadnessreturns", u"Alice: Madness Returns"},
    {u"AmericanMcGeesAlice", u"americanmcgeesalice", u"American McGee's Alice"},
    {u"KingdomComeDeliverance2", u"kingdomcomedeliverance2", u"Kingdom Come: Deliverance II"},
    {u"DragonsDogma2", u"dragonsdogma2", u"Dragon's Dogma 2"},
    {u"NieRAutomata", u"nierautomata", u"NieR:Automata"},
    {u"DuneAwakening", u"duneawakening", u"Dune: Awakening"},
    {u"ModdingTools", u"site", u"Modding Tools"},
};

}  // namespace

std::optional<GameInfo> gameInfo(const QString& wabbajackName)
{
  for (const GameRow& g : Games) {
    if (wabbajackName.compare(QString(g.wabbajack), Qt::CaseInsensitive) == 0) {
      return GameInfo{QString(g.wabbajack), QString(g.nexus), QString(g.mo2)};
    }
  }
  return std::nullopt;
}

IPluginGame* findGamePlugin(const QString& wabbajackName,
                            const std::vector<IPluginGame*>& plugins)
{
  const auto info = gameInfo(wabbajackName);
  if (!info) {
    return nullptr;
  }
  // by the name MO2's plugins give the game: VR and the flat game share their
  // Nexus site, so that comes second
  for (IPluginGame* g : plugins) {
    if (g->gameName().compare(info->mo2Name, Qt::CaseInsensitive) == 0) {
      return g;
    }
  }
  const bool vr = info->wabbajackName.endsWith(u"VR");
  for (IPluginGame* g : plugins) {
    if (!info->nexusDomain.isEmpty() &&
        g->gameNexusName().compare(info->nexusDomain, Qt::CaseInsensitive) == 0 &&
        g->gameName().contains(u"VR") == vr) {
      return g;
    }
  }
  return nullptr;
}

}  // namespace Wabbajack
