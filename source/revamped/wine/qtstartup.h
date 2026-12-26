#pragma once

#include <QFileInfo>
#include <QFontDatabase>
#include <QString>
#include <QtGlobal>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mo2r::wine
{
// New defaults require Wine's own ntdll export, never a registry hint.
inline bool nativeWine()
{
#ifdef Q_OS_WIN
  static const bool result = [] {
    const auto module = GetModuleHandleW(L"ntdll.dll");
    return module && GetProcAddress(module, "wine_get_version") != nullptr;
  }();
  return result;
#else
  return false;
#endif
}

inline int defaultScale(bool wine)
{
  return wine ? 110 : 100;
}

inline int lightThemeDefault(bool wine)
{
  return wine ? 0 : 1;
}

// Set only missing process-local options. Undo them immediately after Qt
// starts so tools, games and subsequent launches keep their own defaults.
class QtStartup
{
public:
  explicit QtStartup(bool wine, bool scaleHelper = false)
  {
    if (!wine) {
      return;
    }
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
      platform = qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
    }
    if (scaleHelper && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
      scale = qputenv("QT_SCALE_FACTOR", "1.10");
    }
  }

  QtStartup(const QtStartup&) = delete;
  QtStartup& operator=(const QtStartup&) = delete;

  void restore()
  {
    if (platform) {
      qunsetenv("QT_QPA_PLATFORM");
      platform = false;
    }
    if (scale) {
      qunsetenv("QT_SCALE_FACTOR");
      scale = false;
    }
  }

  ~QtStartup() { restore(); }

private:
  bool platform = false;
  bool scale = false;
};

// Scoped to the instance wizard. Leave the theme's icons and geometry alone.
inline QString wizardText(bool dark)
{
  QString rules = QStringLiteral(
      "QLabel[wizardPageTitle=\"true\"] { font-weight: 700; }"
      "QLabel#fluentSettingTitle { font-size: 13px; font-weight: 500; }"
      "QLabel#fluentSettingDescription, QLabel[wizardRowText=\"true\"] { font-size: 12px; }"
      "QLabel[wizardPageText=\"true\"] { font-size: 13px; }");
  if (dark) {
    rules += QStringLiteral(
        "QLabel#fluentSettingDescription, QLabel[wizardRowText=\"true\"] { color: #bfc2c7; }"
        "QLabel[wizardPageText=\"true\"] { color: #ced1d5; }");
  }
  return rules;
}

// FreeType may only see the prefix's fonts. Register host faces privately
// with Qt. Neither Z: nor a particular distribution's layout is required.
inline QString notoSans()
{
  static const QString face = [] {
    const auto family = QStringLiteral("Noto Sans");
    if (QFontDatabase::hasFamily(family)) {
      return family;
    }
    for (const auto& dir : {QStringLiteral("Z:/usr/share/fonts/noto/"),
                            QStringLiteral("Z:/usr/share/fonts/truetype/noto/"),
                            QStringLiteral("Z:/usr/share/fonts/google-noto-sans/"),
                            QStringLiteral("Z:/usr/share/fonts/TTF/")}) {
      const auto regular = dir + QStringLiteral("NotoSans-Regular.ttf");
      if (QFileInfo::exists(regular) && QFontDatabase::addApplicationFont(regular) >= 0) {
        QFontDatabase::addApplicationFont(dir + QStringLiteral("NotoSans-Bold.ttf"));
        if (QFontDatabase::hasFamily(family)) {
          return family;
        }
      }
    }
    return QString();
  }();
  return face;
}
}  // namespace mo2r::wine
