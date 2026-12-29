// Standalone Qt test. No Steam prefix, games or user configuration needed.
#include "../../wine/qtstartup.h"
#include "../../wine/typography.h"
#include <QFontInfo>
#include "../../../modorganizer/src/usertheme.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QDebug>
#include <QLabel>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) qFatal("Failed: %s", #condition); } while (false)

int main(int argc, char** argv)
{
  using namespace mo2r::wine;
  CHECK(argc == 2 || argc == 3);
  qunsetenv("QT_QPA_PLATFORM");
  qunsetenv("QT_SCALE_FACTOR");
  CHECK(defaultScale(false) == 100 && defaultScale(true) == 110);
  CHECK(lightThemeDefault(false) == 1 && lightThemeDefault(true) == 0);
  {
    QtStartup windows(false, true);
    CHECK(!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"));
    CHECK(!qEnvironmentVariableIsSet("QT_SCALE_FACTOR"));
  }
  {
    QtStartup wine(true, true);
    CHECK(qgetenv("QT_QPA_PLATFORM") == "windows:fontengine=freetype");
    CHECK(qgetenv("QT_SCALE_FACTOR") == "1.10");
    wine.restore();
    CHECK(!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"));
    CHECK(!qEnvironmentVariableIsSet("QT_SCALE_FACTOR"));
  }
  qputenv("QT_QPA_PLATFORM", "offscreen");
  qputenv("QT_SCALE_FACTOR", "1.25");
  {
    QtStartup respectOverrides(true, true);
    CHECK(qgetenv("QT_QPA_PLATFORM") == "offscreen");
    CHECK(qgetenv("QT_SCALE_FACTOR") == "1.25");
  }
  CHECK(qgetenv("QT_QPA_PLATFORM") == "offscreen");
  CHECK(qgetenv("QT_SCALE_FACTOR") == "1.25");
  QApplication app(argc, argv);
  CHECK(!wizardText(false).contains("color:"));
  QLabel description("Test");
  description.setObjectName("fluentSettingDescription");
  description.setStyleSheet(wizardText(true));
  description.ensurePolished();
  CHECK(description.font().pixelSize() == 12);
  CHECK(description.palette().color(QPalette::WindowText) == QColor("#bfc2c7"));
  const auto font = notoSans();
  CHECK(font.isEmpty() || QFontDatabase::hasFamily(font));
  const QDir root(QDir(QString::fromLocal8Bit(argv[1])).absolutePath());
  QTemporaryDir other;
  CHECK(other.isValid() && loadInter(QDir(other.path())).isEmpty());
  if (argc == 3) {
    const auto face = loadInter(QDir(QString::fromLocal8Bit(argv[2])));
    CHECK(face == QStringLiteral("Inter"));
    auto ui = textFont(app.font(), face);
    ui.setPixelSize(13);
    CHECK(ui.hintingPreference() == QFont::PreferVerticalHinting);
    CHECK((ui.styleStrategy() & QFont::PreferAntialias) != 0);
    for (auto weight : {QFont::Normal, QFont::Medium, QFont::DemiBold, QFont::Bold}) {
      ui.setWeight(weight);
      CHECK(QFontInfo(ui).family() == face && QFontInfo(ui).weight() == weight);
      for (auto c : QString::fromUtf8("Español · ¿ÁÉÍÓÚü?"))
        CHECK(QFontMetrics(ui).inFont(c));
    }
  }
  const auto previous = QDir::currentPath();
  CHECK(other.isValid() && QDir::setCurrent(other.path()));
  const auto sheets = root.entryList({"*.qss"}, QDir::Files);
  CHECK(sheets.size() >= 2);
  for (const auto& name : sheets) {
    QFile f(root.filePath(name));
    CHECK(f.open(QIODevice::ReadOnly));
    const auto original = QString::fromUtf8(f.readAll());
    const auto css = UserTheme::resolveStyleUrls(original, root.absolutePath());
    CHECK(!css.contains("url(./"));
    CHECK(UserTheme::resolveStyleUrls(css, root.absolutePath()) == css);
    QRegularExpression svg(R"rx(url\("([^"]+\.svg)"\))rx");
    auto matches = svg.globalMatch(css);
    int count = 0;
    while (matches.hasNext()) {
      const auto path = matches.next().captured(1);
      CHECK(QDir::isAbsolutePath(path));
      CHECK(!QImage(path).isNull());
      ++count;
    }
    CHECK(count > 0 && count == original.count(".svg"));
    std::printf("%s: %d SVG references decoded\n", qPrintable(name), count);
  }
  const QString resources = "url(:/x.svg) url(qrc:/x.svg) url(file:///x.svg)";
  CHECK(UserTheme::resolveStyleUrls(resources, root.absolutePath()) == resources);
  CHECK(QDir::setCurrent(previous));
  std::puts("Qt startup, overrides, wizard and theme tests passed");
}
