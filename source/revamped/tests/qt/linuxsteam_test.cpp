#include "../../wine/linuxsteam.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QTextStream>

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  if (!mo2r::wine::nativeWine()) {
    return mo2r::wine::LinuxSteam().empty() ? 0 : 1;
  }
  QTemporaryDir tmp("Z:" + qEnvironmentVariable("WINEPREFIX") + "/drive_c/steamXXXXXX");
  if (!tmp.isValid()) return 2;
  const auto base = tmp.path().mid(2);
  const auto library = base + QStringLiteral("/Juegos en español");
  const auto apps = library + "/steamapps/";
  const auto prefix = apps + "compatdata/987654321/pfx";
  auto write = [](const QString& name, const QString& content) {
    QFile f("Z:" + name);
    const auto data = content.toUtf8();
    if (!QDir().mkpath(QFileInfo(f).path()) || !f.open(QIODevice::WriteOnly) ||
        f.write(data) != data.size()) qFatal("fixture");
  };
  const auto vdf = base + "/steamapps/libraryfolders.vdf";
  write(vdf, "\"path\" \"" + library + "\"\n\"2\" \"" + library + "\"");
  const auto manifest = apps + "appmanifest_987654321.acf";
  write(manifest, "\"appid\" \"987654321\"\n\"installdir\" \"Demo\"");
  write(apps + "common/Demo/game.exe", "");
  _wputenv_s(L"STEAM_COMPAT_CLIENT_INSTALL_PATH", base.toStdWString().c_str());
  _wputenv_s(L"WINEPREFIX", prefix.toStdWString().c_str());
  _wputenv_s(L"HOME", base.toStdWString().c_str());
  mo2r::wine::LinuxSteam steam;
  const auto find = [&]() { return steam.find("987654321"); };
  auto found = find();
  if (found.size() != 1 || !found.front().prefix.isEmpty() || found.front().active) return 3;
  write(prefix + "/system.reg", "");
  write(prefix + "/drive_c/test", "");
  found = find();
  if (found.size() != 1 || !found.front().active) return 4;
  if (!steam.find("../987654321").empty() || !steam.find("987654321", "TTW").empty()) return 5;
  write(apps + "common/Demo/Data/TaleOfTwoWastelands.esm", "");
  if (steam.find("987654321", "TTW").size() != 1) return 6;
  write(manifest, "\"appid\" \"123\"\n\"installdir\" \"Demo\"");
  if (!find().empty()) return 7;
  write(manifest, "\"appid\" \"987654321\"\n\"installdir\" \"../common/Demo\"");
  if (!find().empty()) return 8;
  QTextStream(stdout) << "PASS\n";
  return 0;
}
