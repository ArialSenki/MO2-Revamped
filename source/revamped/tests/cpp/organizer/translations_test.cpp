// MO2 Revamped: checks on the translation files (not shipped). The argument is the
// source folder: upstream\translations and revamped\translations are read.
// Build and run: run.ps1 in this folder.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

#include <cstdio>

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const QString& what)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL %s\n", qUtf8Printable(what));
  }
}

// no translation shows an XML tag as text: the 2.5.2 files had the line breaks of
// their sources written as the characters <byte value="xd"/>, which the question
// about restarting as administrator showed as they were
// returns how many translations the file holds (an English file may hold none)
int noTagsAsText(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    check(false, path + " can't be read");
    return 0;
  }
  QXmlStreamReader xml(&file);
  int translations = 0;
  int broken       = 0;
  bool inside      = false;
  QString text;
  while (!xml.atEnd()) {
    xml.readNext();
    if (xml.isStartElement() && xml.name() == u"translation") {
      inside = true;
      text.clear();
    } else if (xml.isCharacters() && inside) {
      text += xml.text();
    } else if (xml.isEndElement() && xml.name() == u"translation") {
      inside = false;
      ++translations;
      if (text.contains(u"<byte ")) {
        ++broken;
      }
    }
  }
  const QString name = QFileInfo(path).fileName();
  check(!xml.hasError(), name + ": " + xml.errorString());
  check(broken == 0,
        QString("%1: %2 translations show <byte .../> as text").arg(name).arg(broken));
  return translations;
}
}  // namespace

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  const QString source = app.arguments().value(1);
  for (const char* folder : {"upstream/translations", "revamped/translations"}) {
    const QDir dir(source + "/" + folder);
    const QStringList files = dir.entryList({"*.ts"}, QDir::Files);
    check(!files.isEmpty(), QString("no .ts files in ") + dir.path());
    int translations = 0;
    for (const QString& file : files) {
      translations += noTagsAsText(dir.filePath(file));
    }
    check(translations > 0, QString("no translations read in ") + dir.path());
  }
  std::printf("translations_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
