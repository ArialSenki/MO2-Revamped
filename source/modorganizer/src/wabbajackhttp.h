#ifndef WABBAJACKHTTP_H
#define WABBAJACKHTTP_H

#include <QByteArray>
#include <QHash>

namespace Wabbajack
{

// One HTTP/1.x GET response. The caller sees the final headers before writing
// any bytes and handles redirects and errors without downloading their bodies.
class DownloadResponse
{
public:
  enum class Event { NeedMore, Headers, Body, End, Invalid };

  int status() const { return m_status; }
  QByteArray header(const QByteArray& name) const
  {
    return m_headers.value(name.toLower());
  }
  qint64 length() const { return m_length; }  // -1 for chunked or close-delimited

  // Drain the input until NeedMore, End or Invalid. Only Body sets chunk.
  // A socket read may split any line or deliver several chunks together.
  Event next(QByteArray& wire, QByteArray& chunk, bool eof = false)
  {
    chunk.clear();
    m_eof |= eof;
    for (;;) {
      if (m_state == State::Failed) {
        return Event::Invalid;
      }
      if (m_state == State::Done) {
        return Event::End;
      }
      if (m_state == State::Body || m_state == State::Chunk) {
        if (wire.isEmpty()) {
          if (!m_eof) {
            return Event::NeedMore;
          }
          if (m_remaining >= 0) {
            return invalid();
          }
          m_state = State::Done;
          return Event::End;
        }
        if (m_remaining < 0 || m_remaining >= wire.size()) {
          chunk.swap(wire);
        } else {
          chunk = wire.left(qsizetype(m_remaining));
          wire.remove(0, chunk.size());
        }
        if (m_remaining >= 0) {
          m_remaining -= chunk.size();
          if (m_remaining == 0) {
            m_state = m_state == State::Chunk ? State::ChunkEnd : State::Done;
          }
        }
        return Event::Body;
      }

      // Status, headers (including interim responses) and trailers share a
      // budget. Chunk sizes have a per-line limit independent of file size.
      const bool metadata = m_state != State::ChunkSize && m_state != State::ChunkEnd;
      const auto limit    = metadata ? m_headerBudget : MaxHeaderBytes;
      const auto lf       = wire.indexOf('\n');
      const auto n        = lf < 0 ? wire.size() : lf + 1;
      if (n > limit - m_line.size()) {
        return invalid();
      }
      m_line.append(wire.constData(), n);
      wire.remove(0, n);
      if (lf < 0) {
        return m_eof || m_line.size() == limit ? invalid() : Event::NeedMore;
      }
      if (!m_line.endsWith("\r\n")) {
        return invalid();
      }
      if (metadata) {
        m_headerBudget -= m_line.size();
      }
      m_line.chop(2);
      const auto event = readLine(m_line);
      m_line.clear();
      if (event != Event::NeedMore) {
        return event;
      }
    }
  }

private:
  enum class State
  {
    Status, Fields, Body, ChunkSize, Chunk, ChunkEnd, Trailers, Done, Failed
  };
  static constexpr qsizetype MaxHeaderBytes = 64 * 1024;

  qsizetype m_headerBudget = MaxHeaderBytes;
  State m_state            = State::Status;
  int m_status             = 0;
  qint64 m_length          = -1;
  qint64 m_remaining       = -1;
  bool m_eof               = false;
  QByteArray m_line;
  QHash<QByteArray, QByteArray> m_headers;

  Event invalid()
  {
    m_state = State::Failed;
    return Event::Invalid;
  }

  static bool number(const QByteArray& digits, int base, qint64& value)
  {
    for (char c : digits) {
      if (c >= '0' && c <= '9') {
        continue;
      }
      if (base != 16 || !((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
        return false;
      }
    }
    bool ok;
    value = digits.toLongLong(&ok, base);
    return ok;
  }

  Event readLine(const QByteArray& line)
  {
    for (unsigned char c : line) {
      if ((c < 32 && c != '\t') || c == 127) {
        return invalid();
      }
    }
    if (m_state == State::Status) {
      qint64 code;
      if ((!line.startsWith("HTTP/1.1 ") && !line.startsWith("HTTP/1.0 ")) ||
          line.size() < 12 || (line.size() > 12 && line[12] != ' ') ||
          !number(line.mid(9, 3), 10, code) || code < 100 || code > 599 ||
          code == 101) {
        return invalid();
      }
      m_status = int(code);
      m_state  = State::Fields;
    } else if (m_state == State::ChunkSize) {
      const auto ext  = line.indexOf(';');
      const auto size = ext < 0 ? line : line.left(ext).trimmed();
      if (!number(size, 16, m_remaining)) {
        return invalid();
      }
      m_state = m_remaining ? State::Chunk : State::Trailers;
    } else if (m_state == State::ChunkEnd) {
      if (!line.isEmpty()) {
        return invalid();
      }
      m_state = State::ChunkSize;
    } else if (!line.isEmpty()) {
      if (!readField(line)) {
        return invalid();
      }
    } else if (m_state == State::Trailers) {
      m_state = State::Done;
      return Event::End;
    } else if (m_status < 200) {
      // For example, 103 Early Hints precedes the real response.
      m_headers.clear();
      m_state = State::Status;
    } else {
      return beginBody();
    }
    return Event::NeedMore;
  }

  bool readField(const QByteArray& line)
  {
    const auto colon = line.indexOf(':');
    if (colon <= 0) {
      return false;
    }
    const auto name = line.left(colon).toLower();
    for (char c : name) {
      if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') &&
          !QByteArrayLiteral("!#$%&'*+-.^_`|~").contains(c)) {
        return false;
      }
    }
    const bool single = name == "content-length" || name == "transfer-encoding" ||
                        name == "content-encoding" || name == "content-range" ||
                        name == "content-type" || name == "location";
    if (m_state == State::Trailers) {
      return !single;  // Trailers cannot change decisions made at Headers.
    }
    if (single && m_headers.contains(name)) {
      return false;
    }
    m_headers.insert(name, line.mid(colon + 1).trimmed());
    return true;
  }

  Event beginBody()
  {
    if (m_headers.contains("content-length") &&
        !number(m_headers.value("content-length"), 10, m_length)) {
      return invalid();
    }
    if (m_status >= 300) {
      m_state = State::Done;
      return Event::Headers;
    }
    if ((m_status != 200 && m_status != 206) ||
        m_headers.value("content-encoding", "identity").toLower() != "identity") {
      return invalid();
    }
    if (m_headers.contains("transfer-encoding")) {
      if (m_length >= 0 ||
          m_headers.value("transfer-encoding").toLower() != "chunked") {
        return invalid();
      }
      m_state = State::ChunkSize;
    } else {
      m_remaining = m_length;
      m_state     = m_length == 0 ? State::Done : State::Body;
    }
    return Event::Headers;
  }
};

}  // namespace Wabbajack

#endif  // WABBAJACKHTTP_H
