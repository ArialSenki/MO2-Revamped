/*
Mod Organizer shared UI functionality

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

#include "versioninfo.h"
#include <QRegularExpression>
#include <QVersionNumber>

namespace
{
// from MO2 uibase 1388eb0 (#169)
const QRegularExpression VERSION_REGEX("^(\\d+)(\\.(\\d+))?(\\.(\\d+))?(\\.(\\d+))?");
}  // namespace

namespace MOBase
{

VersionInfo::VersionInfo()
    : m_Scheme(SCHEME_REGULAR), m_Valid(false), m_ReleaseType(RELEASE_FINAL),
      m_Major(0), m_Minor(0), m_SubMinor(0), m_SubSubMinor(0), m_DecimalPositions(0),
      m_Rest()
{}

VersionInfo::VersionInfo(int major, int minor, int subminor, int subsubminor,
                         ReleaseType releaseType)
    : m_Scheme(SCHEME_REGULAR), m_Valid(true), m_ReleaseType(releaseType),
      m_Major(major), m_Minor(minor), m_SubMinor(subminor), m_SubSubMinor(subsubminor),
      m_DecimalPositions(0), m_Rest()
{}

VersionInfo::VersionInfo(int major, int minor, int subminor, ReleaseType releaseType)
    : m_Scheme(SCHEME_REGULAR), m_Valid(true), m_ReleaseType(releaseType),
      m_Major(major), m_Minor(minor), m_SubMinor(subminor), m_SubSubMinor(0),
      m_DecimalPositions(0), m_Rest()
{}

VersionInfo::VersionInfo(const QString& versionString, VersionScheme scheme)
    : m_Valid(true), m_ReleaseType(RELEASE_FINAL), m_Major(0), m_Minor(0),
      m_SubMinor(0), m_SubSubMinor(0), m_DecimalPositions(0), m_Rest()
{
  parse(versionString, scheme);
}

VersionInfo::VersionInfo(const QString& versionString,
                         VersionInfo::VersionScheme scheme, bool manualInput)
    : m_Valid(true), m_ReleaseType(RELEASE_FINAL), m_Major(0), m_Minor(0),
      m_SubMinor(0), m_SubSubMinor(0), m_DecimalPositions(0), m_Rest()
{
  parse(versionString, scheme, manualInput);
}

void VersionInfo::clear()
{
  m_Scheme      = SCHEME_REGULAR;
  m_Valid       = false;
  m_ReleaseType = RELEASE_FINAL;
  m_Major = m_Minor = m_SubMinor = m_SubSubMinor = m_DecimalPositions = 0;
  m_Rest.clear();
}

QString VersionInfo::canonicalString() const
{
  if (!isValid()) {
    return QString();
  }

  QString result;
  if (m_Scheme == SCHEME_REGULAR) {
    result = QString("%1.%2.%3.%4")
                 .arg(m_Major)
                 .arg(m_Minor)
                 .arg(m_SubMinor)
                 .arg(m_SubSubMinor);
  } else if (m_Scheme == SCHEME_DECIMALMARK) {
    result = QString("f%1.%2").arg(m_Major).arg(
        QString("%1").arg(m_Minor).rightJustified(m_DecimalPositions, '0'));
  } else if (m_Scheme == SCHEME_NUMBERSANDLETTERS) {
    result = QString("n%1.%2.%3.%4")
                 .arg(m_Major)
                 .arg(m_Minor)
                 .arg(m_SubMinor)
                 .arg(m_SubSubMinor);
  } else if (m_Scheme == SCHEME_DATE) {
    // year.month.day was stored in the version fields
    result = QString("d%1.%2.%3.%4")
                 .arg(m_Major)
                 .arg(m_Minor)
                 .arg(m_SubMinor)
                 .arg(m_SubSubMinor);
  }
  switch (m_ReleaseType) {
  case RELEASE_PREALPHA: {
    result.append(" pre-alpha");
  } break;
  case RELEASE_ALPHA: {
    result.append("a");
  } break;
  case RELEASE_BETA: {
    result.append("b");
  } break;
  case RELEASE_CANDIDATE: {
    // MO2 Revamped: "rc" is read back only before a number or at the end
    // (parseReleaseType). A rest that starts otherwise ("2.0-SE-RC1" leaves
    // "-SE-1") goes first, with " rc" at the end: written as "rc-SE-1" the
    // version came back from meta.ini as a final one, newer than the same
    // version from Nexus
    static const QRegularExpression afterRc(QStringLiteral("^[-._ ]*[0-9]"));
    if (!m_Rest.isEmpty() && !afterRc.match(m_Rest).hasMatch()) {
      return result + m_Rest + QStringLiteral(" rc");
    }
    result.append("rc");
  } break;
  case RELEASE_FINAL:  // fall-through
  default: {
    // nop
  } break;
  }

  if (!m_Rest.isEmpty()) {
    result.append(QString("%1").arg(m_Rest));
  }

  return result;
}

QString VersionInfo::displayString(int forcedVersionSegments) const
{
  if (!isValid()) {
    return QString();
  }

  QString result;
  if (m_Scheme == SCHEME_REGULAR) {
    if (forcedVersionSegments >= 4 || m_SubSubMinor != 0) {
      result = QString("%1.%2.%3.%4")
                   .arg(m_Major)
                   .arg(m_Minor)
                   .arg(m_SubMinor)
                   .arg(m_SubSubMinor);
    } else if (forcedVersionSegments == 3 || m_SubMinor != 0) {
      result = QString("%1.%2.%3").arg(m_Major).arg(m_Minor).arg(m_SubMinor);
    } else {
      result = QString("%1.%2").arg(m_Major).arg(m_Minor);
    }
  } else if (m_Scheme == SCHEME_DECIMALMARK) {
    result = QString("%1.%2").arg(m_Major).arg(
        QString("%1").arg(m_Minor).rightJustified(m_DecimalPositions, '0'));
  } else if (m_Scheme == SCHEME_NUMBERSANDLETTERS) {
    result = QString("%1.%2.%3.%4")
                 .arg(m_Major)
                 .arg(m_Minor)
                 .arg(m_SubMinor)
                 .arg(m_SubSubMinor);
  } else if (m_Scheme == SCHEME_DATE) {
    // year.month.day was stored in the version fields
    const auto year  = m_Major;
    const auto month = m_Minor;
    const auto day   = m_SubMinor;

    const QDate date(year, month, day);
    if (date.isValid()) {
      return QLocale::system().toString(date, QLocale::FormatType::ShortFormat);
    }
    // not a date ("d2023.13.40"): the numbers, not an empty string
    result = QString("%1.%2.%3").arg(year).arg(month).arg(day);
  }
  switch (m_ReleaseType) {
  case RELEASE_PREALPHA: {
    result.append(" pre-alpha");
  } break;
  case RELEASE_ALPHA: {
    result.append("alpha");
  } break;
  case RELEASE_BETA: {
    result.append("beta");
  } break;
  case RELEASE_CANDIDATE: {
    result.append("rc");
  } break;
  case RELEASE_FINAL:  // fall-through
  default: {
    // nop
  } break;
  }

  if (!m_Rest.isEmpty()) {
    result.append(QString("%1").arg(m_Rest));
  }

  return result;
}

QVersionNumber VersionInfo::asQVersionNumber() const
{
  return QVersionNumber::fromString(displayString()).normalized();
}

QString VersionInfo::parseReleaseType(QString versionString)
{
  // release types are often followed by a number (i.e. "beta4"). This needs to be
  // extracted now, otherwise the outer parser will think it's the subminor version and
  // then 1.0.0rc1 would be interpreted as newer than 1.0.0

  // MO2 Revamped: searched in this order, pre-alpha before the "alpha" inside
  // it (a std::map searched "alpha" first: "1.0prealpha" was an alpha with
  // "pre" left over, and canonicalString()'s " pre-alpha" didn't parse back)
  static const std::pair<QString, ReleaseType> typeStrings[] = {
      {"pre-alpha", RELEASE_PREALPHA},
      {"prealpha", RELEASE_PREALPHA},
      {"alpha", RELEASE_ALPHA},
      {"beta", RELEASE_BETA},
      {"rc", RELEASE_CANDIDATE}};

  m_ReleaseType = RELEASE_FINAL;

  int offset = -1;
  int length = 0;

  // MO2 Revamped: "rc" only as a word of its own, at the start or after a
  // separator and before a number, a separator or the end ("1.0rc1",
  // "1.1.0-rc.2", "1.0 RC"): any "rc" inside the rest ("1.0source", "-src")
  // made a release candidate, with the "rc" cut out of the text
  // Not after a letter rather than only after "-._ ": "1.0~rc1", "1.0+rc1"
  // and "1.0 (RC1)" are candidates too, as they were
  static const QRegularExpression rcToken(
      QStringLiteral("(?<![a-z])(rc)(?=[-._ ]*(?:[0-9]|$))"),
      QRegularExpression::CaseInsensitiveOption);

  for (const auto& [name, type] : typeStrings) {
    if (type == RELEASE_CANDIDATE) {
      const auto match = rcToken.match(versionString);
      offset           = match.hasMatch() ? (int)match.capturedStart(1) : -1;
    } else {
      offset = (int)versionString.indexOf(name, Qt::CaseInsensitive);
    }
    if (offset != -1) {
      m_ReleaseType = type;
      length        = (int)name.length();
      break;
    }
  }

  if (m_Scheme == SCHEME_REGULAR) {
    // also interpret the a/b letters, but only if they follow immediately on the
    // version number, otherwise the margin for error is too big
    if ((offset == -1) && (versionString.length() > 0)) {
      if (versionString.at(0) == 'a') {
        m_ReleaseType = RELEASE_ALPHA;
        offset        = 0;
        length        = 1;
      } else if (versionString.at(0) == 'b') {
        m_ReleaseType = RELEASE_BETA;
        offset        = 0;
        length        = 1;
      }
    }
  }

  if (offset != -1) {
    versionString.remove(offset, length);
  }
  return versionString.trimmed();
}

void VersionInfo::parse(const QString& versionString, VersionScheme scheme,
                        bool manualInput)
{
  m_Valid       = false;
  m_Scheme      = scheme == SCHEME_LITERAL    ? SCHEME_REGULAR
                  : scheme != SCHEME_DISCOVER ? scheme
                                              : SCHEME_REGULAR;
  m_ReleaseType = RELEASE_FINAL;
  // MO2 Revamped: the decimal positions too; a reused VersionInfo kept the
  // previous version's ("1.05" then "f1.5" gave "f1.05")
  m_Major = m_Minor = m_SubMinor = m_SubSubMinor = m_DecimalPositions = 0;
  m_Rest.clear();
  if (versionString.length() == 0) {
    return;
  }

  if (QString::compare(versionString, "final", Qt::CaseInsensitive) == 0) {
    m_Major = 1;
    m_Valid = true;
    return;
  }

  QString temp = versionString;
  // first, determine the versioning scheme if there is a hint
  VersionScheme newScheme = m_Scheme;
  if (!manualInput) {
    if (temp.startsWith('f')) {
      newScheme = SCHEME_DECIMALMARK;
      temp.remove(0, 1);
    } else if (temp.startsWith('n')) {
      newScheme = SCHEME_NUMBERSANDLETTERS;
      temp.remove(0, 1);
    } else if (temp.startsWith('d')) {
      newScheme = SCHEME_DATE;
      temp.remove(0, 1);
    }
  }

  if (scheme == SCHEME_DISCOVER) {
    m_Scheme = newScheme;
  }

  if (temp.startsWith('v', Qt::CaseInsensitive)) {
    // v is often prepended to versions
    temp.remove(0, 1);
  }

  auto match = VERSION_REGEX.match(temp);
  // MO2 Revamped: a number past int isn't read (toInt() made it 0, and
  // "99999999999" was 0.0): the version is kept as text, as one without any
  // number is (SCHEME_LITERAL below)
  bool numbersFit = match.hasMatch();
  for (int group : {1, 3, 5, 7}) {
    if (numbersFit && !match.captured(group).isEmpty()) {
      match.captured(group).toInt(&numbersFit);
    }
  }
  if (numbersFit) {
    m_Major             = match.captured(1).toInt();
    m_Minor             = match.captured(3).toInt();
    QString subMinor    = match.captured(5);
    QString subSubMinor = match.captured(7);
    if (!subMinor.isEmpty() && (m_Scheme == SCHEME_DECIMALMARK)) {
      // nooooope, if there are two dots it can't be a decimal mark
      m_Scheme = SCHEME_REGULAR;
    }
    if (m_Scheme != SCHEME_DECIMALMARK) {
      m_SubMinor    = subMinor.toInt();
      m_SubSubMinor = subSubMinor.toInt();
    }
    if (subMinor.isEmpty() && (match.captured(3).size() > 1) &&
        match.captured(3).startsWith('0')) {
      // this indicates a decimal scheme
      m_Scheme           = SCHEME_DECIMALMARK;
      m_DecimalPositions = (int)match.captured(3).size();
    }
    temp.remove(VERSION_REGEX);
  } else {
    m_Scheme = SCHEME_LITERAL;
    // the numbers before the one that doesn't fit still order it against other
    // versions: "1.6.2511221530" (a date and time as its build) is after 1.5
    // and before 1.10.x, not a 0.0 older than everything. Its text stays whole
    if (match.hasMatch()) {
      int* const fields[] = {&m_Major, &m_Minor, &m_SubMinor, &m_SubSubMinor};
      int field           = 0;
      for (int group : {1, 3, 5, 7}) {
        bool fits       = false;
        const int value = match.captured(group).toInt(&fits);
        if (!fits) {
          break;
        }
        *fields[field++] = value;
      }
    }
  }

  if (m_Scheme == SCHEME_REGULAR) {
    temp = parseReleaseType(temp);
  }

  if ((m_Scheme == SCHEME_DATE) && (m_Major < 1900)) {
    m_Scheme = SCHEME_REGULAR;
  }
  m_Rest  = temp.trimmed();
  m_Valid = true;
}

// text order, with each run of digits compared as a number (leading zeros ignored)
static int compareRest(const QString& a, const QString& b)
{
  const auto isDigit = [](QChar c) {
    return c >= u'0' && c <= u'9';
  };
  qsizetype i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (isDigit(a[i]) && isDigit(b[j])) {
      const qsizetype si = i, sj = j;
      while (i < a.size() && isDigit(a[i])) {
        ++i;
      }
      while (j < b.size() && isDigit(b[j])) {
        ++j;
      }
      QStringView na = QStringView(a).sliced(si, i - si);
      QStringView nb = QStringView(b).sliced(sj, j - sj);
      while (na.size() > 1 && na[0] == u'0') {
        na = na.sliced(1);
      }
      while (nb.size() > 1 && nb[0] == u'0') {
        nb = nb.sliced(1);
      }
      if (na.size() != nb.size()) {
        return na.size() < nb.size() ? -1 : 1;
      }
      if (const int c = na.compare(nb); c != 0) {
        return c < 0 ? -1 : 1;
      }
      continue;
    }
    if (a[i] != b[j]) {
      return a[i] < b[j] ? -1 : 1;
    }
    ++i;
    ++j;
  }
  if (i < a.size()) {
    return 1;
  }
  return j < b.size() ? -1 : 0;
}

QDLLEXPORT bool operator<(const VersionInfo& LHS, const VersionInfo& RHS)
{
  if (!LHS.isValid() && RHS.isValid())
    return true;
  if (!RHS.isValid() && LHS.isValid())
    return false;

  // date-releases are lower than regular versions
  if ((LHS.m_Scheme == VersionInfo::SCHEME_DATE) &&
      (RHS.m_Scheme != VersionInfo::SCHEME_DATE)) {
    return true;
  } else if ((LHS.m_Scheme != VersionInfo::SCHEME_DATE) &&
             (RHS.m_Scheme == VersionInfo::SCHEME_DATE)) {
    return false;
  } else if ((LHS.m_Scheme == VersionInfo::SCHEME_DECIMALMARK) ||
             (RHS.m_Scheme == VersionInfo::SCHEME_DECIMALMARK)) {
    // use decimal versioning if either version is a decimal. The parser interprets
    // versions as regular if in doubt so if the scheme is "decimal" it is definitively
    // a decimal version number whereas SCHEME_REGULAR means "probably regular"

    float leftVal = QString("%1.%2")
                        .arg(LHS.m_Major)
                        .arg(QString("%1")
                                 .arg(LHS.m_Minor)
                                 .rightJustified(LHS.m_DecimalPositions, '0'))
                        .toFloat();
    float rightVal = QString("%1.%2")
                         .arg(RHS.m_Major)
                         .arg(QString("%1")
                                  .arg(RHS.m_Minor)
                                  .rightJustified(RHS.m_DecimalPositions, '0'))
                         .toFloat();
    if (fabs(leftVal - rightVal) > 0.001f) {
      return leftVal < rightVal;
    }
  } else {
    // if in doubt, use the sane choice. regular and numbers+letters can be treated the
    // same way
    if (LHS.m_Major != RHS.m_Major)
      return LHS.m_Major < RHS.m_Major;
    if (LHS.m_Minor != RHS.m_Minor)
      return LHS.m_Minor < RHS.m_Minor;
    if (LHS.m_SubMinor != RHS.m_SubMinor)
      return LHS.m_SubMinor < RHS.m_SubMinor;
    if (LHS.m_SubSubMinor != RHS.m_SubSubMinor)
      return LHS.m_SubSubMinor < RHS.m_SubSubMinor;
  }

  // subminor, release-type and rest are treated the same for all versioning schemes,
  // but on parsing they may still differ, i.e. a b-suffix is only interpreted to mean
  // "beta" in the regular scheme
  if (LHS.m_ReleaseType != RHS.m_ReleaseType)
    return LHS.m_ReleaseType < RHS.m_ReleaseType;

  // if the rest contains only integers, compare them numerically
  // MO2 Revamped: after the separators that lead it: "1.1.0-beta.9" leaves
  // "-.9", "1.2.3.4.10" leaves ".10" and "1.0-2" leaves "-2", and as text (or
  // as -2) they sorted beta.9 after beta.10
  const auto number = [](const QString& rest) {
    qsizetype i = 0;
    while (i < rest.size() && QStringView(u"-._ ").contains(rest[i])) {
      ++i;
    }
    return QStringView(rest).sliced(i);
  };
  bool LHS_ok, RHS_ok;
  int LHS_int, RHS_int;
  LHS_int = number(LHS.m_Rest).toInt(&LHS_ok);
  RHS_int = number(RHS.m_Rest).toInt(&RHS_ok);
  if (LHS_ok && RHS_ok) {
    return LHS_int < RHS_int;
  }

  // give up and compare lexically, but numbers inside the text as numbers:
  // "-dev.3" is before "-dev.10", as "-beta.9" is before "-beta.10"
  return compareRest(LHS.m_Rest, RHS.m_Rest) < 0;
}

QDLLEXPORT bool operator>(const VersionInfo& LHS, const VersionInfo& RHS)
{
  return !(LHS <= RHS);
}

QDLLEXPORT bool operator<=(const VersionInfo& LHS, const VersionInfo& RHS)
{
  // TODO not exactly optimized...
  if (LHS < RHS) {
    return true;
  } else {
    return !(RHS < LHS);
  }
}

QDLLEXPORT bool operator>=(const VersionInfo& LHS, const VersionInfo& RHS)
{
  return RHS <= LHS;
}

QDLLEXPORT bool operator!=(const VersionInfo& LHS, const VersionInfo& RHS)
{
  return (LHS < RHS) || (RHS < LHS);
}

QDLLEXPORT bool operator==(const VersionInfo& LHS, const VersionInfo& RHS)
{
  return !(LHS < RHS) && !(RHS < LHS);
}

}  // namespace MOBase
