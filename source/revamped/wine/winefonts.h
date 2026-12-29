// Under Wine and Proton: a sans-serif face in place of the Segoe UI families
// MO2's stylesheets and Qt Quick ask for. Shared by ModOrganizer.exe and
// nxmhandler.exe; call it once the QApplication exists. Nothing happens on
// Windows, which always has Segoe UI.
#pragma once

#include "winegaps.h"
#include "qtstartup.h"
#include "typography.h"

#include <QCoreApplication>

#include <QFont>
#include <QFontDatabase>
#include <QString>
#include <QStringList>

namespace mo2r::wine
{

// whether Wine's own font settings stand another face in for this family
// (HKCU\Software\Wine\Fonts\Replacements): Proton's prefix replaces "Segoe UI"
// with "Times New Roman", so Qt finds a "Segoe UI" family that draws a serif
inline bool replacedByWine(const wchar_t* family)
{
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\Fonts\\Replacements", 0,
                    KEY_READ, &key) != ERROR_SUCCESS) {
    return false;
  }
  const bool replaced =
      RegQueryValueExW(key, family, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
  RegCloseKey(key);
  return replaced;
}

// The face MO2 uses under Wine instead of Segoe UI, or empty when Segoe UI is
// really there (Windows, or a prefix where the user installed it). Wine has no
// Segoe UI: Qt fell back to the prefix's default face, and Proton's prefix even
// names Times New Roman "Segoe UI", so every label came out in a serif. Faces
// Wine's prefixes and Linux usually have, closest to Segoe UI first: Proton
// ships Tahoma and Arial, a plain Wine prefix has Wine's Tahoma and sees the
// system's Liberation, DejaVu or Noto. The families still missing get it as
// their Qt substitute, for what asks for them by name (Qt Quick, dialogs)
inline QString sansFamily()
{
  static const QString family = [] {
    if (!running()) {
      return QString();
    }
    if (QFontDatabase::hasFamily(QStringLiteral("Segoe UI")) &&
        !replacedByWine(L"Segoe UI")) {
      return QString();
    }

    // The Linux package supplies Inter. Other Wine installations can use
    // a system font even if Z: is unavailable.
    QString chosen;
    if (nativeWine()) {
      chosen = loadInter(QDir(QCoreApplication::applicationDirPath()));
      if (chosen.isEmpty()) chosen = notoSans();
    }
    for (const QString& candidate :
         {QStringLiteral("Tahoma"), QStringLiteral("Arial"),
          QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans"),
          QStringLiteral("Noto Sans")}) {
      if (!chosen.isEmpty()) {
        break;
      }
      if (QFontDatabase::hasFamily(candidate)) {
        chosen = candidate;
        break;
      }
    }
    if (chosen.isEmpty()) {
      return QString();
    }

    for (const QString& missing :
         {QStringLiteral("Segoe UI"), QStringLiteral("Segoe UI Variable Text"),
          QStringLiteral("Segoe UI Variable Display"),
          QStringLiteral("Segoe UI Semibold")}) {
      if (!QFontDatabase::hasFamily(missing)) {
        QFont::insertSubstitution(missing, chosen);
      }
    }
    return chosen;
  }();
  return family;
}

// a rule to put last in a stylesheet: the stylesheets name Segoe UI in QWidget
// rules (and nxmhandler's page titles), so a later rule of the same selectors
// wins by order; empty when nothing is to change
inline QString sansFamilyRule()
{
  const QString family = sansFamily();
  if (family.isEmpty()) {
    return QString();
  }
  return QStringLiteral("\nQWidget, QMenu, QToolTip, QLabel#pageTitle { font-family: \"%1\"; }\n")
      .arg(family);
}

// a CSS font-family list for HTML MO2 shows in its web views (the Nexus
// description): under Wine the stand-in face goes first. Chromium there does not
// find Segoe UI and its generic sans-serif ends in a serif under a plain Wine
// prefix, so a named face it does have is the only sure way; unchanged on Windows
inline QString cssFamilies(const QString& families)
{
  const QString family = sansFamily();
  if (family.isEmpty()) {
    return families;
  }
  return QStringLiteral("'%1', %2").arg(family, families);
}

}  // namespace mo2r::wine
