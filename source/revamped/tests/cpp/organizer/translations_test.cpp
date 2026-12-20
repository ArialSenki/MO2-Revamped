// MO2 Revamped: checks on the translation files (not shipped). The argument is the
// source folder: upstream\translations and revamped\translations are read.
// Build and run: run.ps1 in this folder.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>

#include <cstdio>

using namespace Qt::StringLiterals;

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

// the translations of one message, empty if the file doesn't have it
QStringList translationsOf(const QString& path, const QString& context,
                           const QString& message)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    check(false, path + " can't be read");
    return {};
  }
  QXmlStreamReader xml(&file);
  QString inContext, source;
  QStringList out;
  while (!xml.atEnd()) {
    if (xml.readNext() != QXmlStreamReader::StartElement) {
      continue;
    }
    if (xml.name() == u"name") {
      inContext = xml.readElementText();
    } else if (xml.name() == u"source") {
      // the 2.5.2 sources hold <byte .../> elements
      source = xml.readElementText(QXmlStreamReader::SkipChildElements);
    } else if (xml.name() == u"translation" && inContext == context &&
               source == message) {
      // plain text, or one <numerusform> per plural form
      while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isCharacters() && !xml.isWhitespace()) {
          out.append(xml.text().toString());
        } else if (xml.isEndElement() && xml.name() == u"translation") {
          return out;
        }
      }
    }
  }
  return out;
}

// what a Spanish interface shows: Revamped's translator answers before MO2's
QString spanish(const QString& source, const QString& context, const QString& message)
{
  for (const char* file :
       {"/revamped/translations/revamped_es.ts", "/upstream/translations/organizer_es.ts"}) {
    const QStringList found = translationsOf(source + file, context, message);
    if (!found.isEmpty()) {
      return found.first();
    }
  }
  return {};
}

QString contents(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    check(false, path + " can't be read");
    return {};
  }
  return QString::fromUtf8(file.readAll());
}

// offline mode is "modo sin conexión", turned off in "Ajustes", and said as tú
void offlineWords(const QString& source)
{
  const QString notice = spanish(
      source, "OrganizerCore",
      "Offline mode is on, so nothing was downloaded. Turn it off in Settings and "
      "click the download on Nexus again.");
  check(notice.contains(u"modo sin conexión") && notice.contains(u"en Ajustes") &&
            notice.contains(u"Desactívalo") && notice.contains(u"vuelve"),
        "offline notice: " + notice);
  const QString loot = spanish(
      source, "PluginListView",
      "Note: You are currently in offline mode and LOOT will not update the master list.");
  check(loot.contains(u"modo sin conexión"), "LOOT's offline note: " + loot);
  const QString title = spanish(source, "SettingsDialog", "Offline Mode");
  check(title == u"Modo sin conexión", "offline mode's name: " + title);
}

// the Plugins list's column is named as the mod list's
void flagsColumns(const QString& source)
{
  for (const char* context : {"ModList", "PluginList"}) {
    const QString flags = spanish(source, context, "Flags");
    check(flags == u"Indicadores", QString("%1's Flags column: %2").arg(context, flags));
  }
}

// Settings > Plugins shows localizedName(): the basic diagnosis plugin has one
void diagnosisName(const QString& source)
{
  check(contents(source + "/upstream/modorganizer_super/diagnose_basic/src/"
                          "diagnosebasic.cpp")
            .contains(u"tr(\"Basic diagnosis plugin\")"),
        "diagnose_basic doesn't translate its name");
  const QStringList name =
      translationsOf(source + "/revamped/translations/revamped_es.ts", "DiagnoseBasic",
                     "Basic diagnosis plugin");
  check(name == QStringList{"Diagnóstico básico"},
        "the basic diagnosis plugin's Spanish name: " + name.join(' '));
}

// the content filters ("Contains Meshes"): the Bethesda plugins translate every
// name, in the context MO2's files have them under
void contentNames(const QString& source)
{
  const QString code =
      contents(source + "/revamped/games/bethesda/content/datachecker.cpp");
  check(code.contains(u"translate(\"GamebryoModDataContent\""),
        "the content names aren't translated");
  auto names = QRegularExpression(R"re(QT_TR_NOOP\("([^"]+)"\))re").globalMatch(code);
  int count  = 0;
  while (names.hasNext()) {
    const QString name = names.next().captured(1);
    const QString es   = spanish(source, "GamebryoModDataContent", name);
    check(!es.isEmpty() && es == es.trimmed(),
          QString("content \"%1\" in Spanish: \"%2\"").arg(name, es));
    ++count;
  }
  check(count == 17, QString("%1 content names read, not 17").arg(count));
}

// every language of revamped_<language>.ts
constexpr const char* LANGUAGES[] = {"cs",    "de", "es", "fr", "hu", "it",
                                     "ja",    "ko", "nl_NL", "pl_PL", "pt_BR", "ru",
                                     "sv",    "tr", "uk", "zh_CN", "zh_TW"};

// the dashboard's updates card says "1 disponible", not "1 disponibles"
void updatesPlural(const QString& source)
{
  check(contents(source + "/modorganizer/src/fluentdashboard.cpp")
            .contains(u"tr(\"%n available\", nullptr, updates)"),
        "the dashboard's count has no plural");
  for (const char* language : LANGUAGES) {
    const QStringList forms = translationsOf(
        source + "/revamped/translations/revamped_" + language + ".ts", "FluentDashboard",
        "%n available");
    const QString name = language;
    const qsizetype expected =
        QStringList{"ru", "uk", "pl_PL", "cs"}.contains(name)                      ? 3
        : QStringList{"tr", "hu", "ja", "ko", "zh_CN", "zh_TW"}.contains(name) ? 1
                                                                               : 2;
    check(forms.size() == expected && forms.filter("%n").size() == expected,
          QString("%1: plural forms of \"%n available\": %2")
              .arg(language, forms.join(" | ")));
  }
  const QStringList es =
      translationsOf(source + "/revamped/translations/revamped_es.ts", "FluentDashboard",
                     "%n available");
  check(es == QStringList{"%n disponible", "%n disponibles"},
        "Spanish: " + es.join(" | "));
}

// no word is glued to the bold or red "Sobrescribir" of the Overwrite notice
void overwriteSpaces(const QString& source)
{
  QFile file(source + "/upstream/translations/diagnose_basic_es.ts");
  check(file.open(QIODevice::ReadOnly), file.fileName() + " can't be read");
  QXmlStreamReader xml(&file);
  const QRegularExpression glued(R"re(\p{L}<span|</span>\p{L})re",
                                 QRegularExpression::UseUnicodePropertiesOption);
  int notices = 0;
  while (!xml.atEnd()) {
    if (xml.readNext() == QXmlStreamReader::StartElement &&
        xml.name() == u"translation") {
      const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
      if (text.contains(u"Sobrescribir</span>")) {
        ++notices;
      }
      const auto match = glued.match(text);
      check(!match.hasMatch(), "diagnose_basic_es.ts: words glued at \"" +
                                   text.mid(match.capturedStart() - 20, 50) + "\"");
    }
  }
  check(notices > 0, "diagnose_basic_es.ts: the Overwrite notice wasn't read");
}

// Settings > Nexus in offline mode doesn't say "Connected." over empty account fields
void offlineAccount(const QString& source)
{
  const QString message =
      "Offline mode is on: the saved Nexus account isn't checked.";
  check(contents(source + "/modorganizer/src/settingsdialognexus.cpp")
            .contains("tr(\"" + message + "\")"),
        "Settings > Nexus has no offline message");
  for (const char* language : LANGUAGES) {
    const QStringList found = translationsOf(
        source + "/revamped/translations/revamped_" + language + ".ts",
        "NexusConnectionUI", message);
    check(found.size() == 1, QString("%1: the offline account's message").arg(language));
  }
}

// the reason inside the "Starting save not copied" notice, when a save profile of
// the chosen name already exists, is in the interface's language
void saveProfileExists(const QString& source)
{
  const QString code =
      contents(source + "/revamped/plugins/eldenring_mo2_tools/save_isolation.py");
  check(code.contains(u"\"A game save profile named '{0}' already exists; \"") &&
            code.contains(u"\"MO2 kept it as it was.\""),
        "save_isolation.py has another text for the existing save profile");
  for (const char* language : LANGUAGES) {
    const QStringList found = translationsOf(
        source + "/revamped/translations/revamped_" + language + ".ts",
        "EldenRingSaveIsolation",
        "A game save profile named '{0}' already exists; MO2 kept it as it was.");
    check(found.size() == 1 && found.first().contains(u"{0}"),
          QString("%1: the existing save profile's message").arg(language));
  }
}

// a collection's mod the user deleted: the row names no button
void deletedRow(const QString& source)
{
  const QString es = spanish(source, "CollectionDialog",
                             "You deleted it: you'll be asked at the next start");
  check(es == u"Lo borraste: se preguntará al empezar", "the deleted mod's row: " + es);
}

// the "Mods you deleted" question says where Try again is
void deletedQuestion(const QString& source)
{
  const QStringList forms = translationsOf(
      source + "/revamped/translations/revamped_es.ts", "CollectionSession",
      "%n mod(s) that this collection installed were deleted since. Install them "
      "again, or leave them out of the collection? Left-out mods can be installed "
      "later with Try again in their row's right-click menu.");
  check(forms.size() == 2 &&
            forms.filter("Reintentar en el menú del clic derecho de su fila").size() == 2,
        "the deleted mods' question: " + forms.join(" | "));
}

// the Gideon question says what "Not now" leaves
void gideonQuestion(const QString& source)
{
  const QString es = spanish(
      source, "EldenRingGame",
      "Gideon is Reforged's own tool, in the mod's folder: {0}\n\n"
      "MO2 asks once for each version of the file. If you choose Not now, the mod "
      "stays installed; you can create the images later from Tools > Reforged UI "
      "images...");
  check(es.contains(u"Si eliges Ahora no, el mod queda instalado igualmente") &&
            es.contains(u"{0}"),
        "the Gideon question in Spanish: " + es);
}

// what every Spanish translation keeps to: Spanish opening marks, "archivo", "activar",
// "guardar", no doubled spaces the source doesn't have, and tú
void spanishStyle(const QString& source)
{
  using Re           = QRegularExpression;
  const auto options = Re::UseUnicodePropertiesOption | Re::CaseInsensitiveOption;
  // a mark that closes a word; the "?" of a list of characters stands alone
  const Re question(R"re((?<=[^\s\\])\?(?=\s|$|["'<)»”]))re", options);
  const Re exclamation(R"re((?<=\w)!(?=\s|$|["'<)»”]))re", options);
  const Re words(R"re(fichero|habilit|\bsalvar\b)re", options);
  const Re spaces(R"re((?<=\S) {2,}(?=\S))re");
  const Re formal(R"re(\b(usted|ustedes|Ingrese|Introduzca|Especifique|Utilice)\b)re",
                  options);
  const Re tags(R"re(<[^<>]*>)re");
  // "% 1" is shown as it is: the value never gets there
  const Re brokenPlaceholder(R"re(%\s+\d)re");

  QStringList files;
  const QDir upstream(source + "/upstream/translations");
  for (const QString& name : upstream.entryList({"*_es.ts"}, QDir::Files)) {
    files.append(upstream.filePath(name));
  }
  files.append(source + "/revamped/translations/revamped_es.ts");

  for (const QString& path : files) {
    QFile file(path);
    check(file.open(QIODevice::ReadOnly), path + " can't be read");
    QXmlStreamReader xml(&file);
    QString context, message;
    QStringList faults;
    while (!xml.atEnd()) {
      if (xml.readNext() != QXmlStreamReader::StartElement) {
        continue;
      }
      if (xml.name() == u"name") {
        context = xml.readElementText();
      } else if (xml.name() == u"source") {
        message = xml.readElementText(QXmlStreamReader::SkipChildElements);
      } else if (xml.name() == u"translation") {
        const auto type = xml.attributes().value("type").toString();
        const QString text =
            xml.readElementText(QXmlStreamReader::IncludeChildElements);
        // the tutorials' texts aren't shown any more; an untranslated one is English
        if (!type.isEmpty() || context.startsWith("tutorial") || text == message) {
          continue;
        }
        const QString plain = QString(text).replace(tags, " ");
        if (plain.count(question) > plain.count(u'¿')) {
          faults.append("no ¿: " + text);
        }
        if (plain.count(exclamation) > plain.count(u'¡')) {
          faults.append("no ¡: " + text);
        }
        if (text.contains(words)) {
          faults.append("word: " + text);
        }
        if (text.contains(spaces) && !message.contains(spaces)) {
          faults.append("spaces: " + text);
        }
        if (plain.contains(formal)) {
          faults.append("usted: " + text);
        }
        if (text.contains(brokenPlaceholder) && !message.contains(brokenPlaceholder)) {
          faults.append("placeholder: " + text);
        }
      }
    }
    check(faults.isEmpty(), QString("%1: %2 faults, first: %3")
                                .arg(QFileInfo(path).fileName())
                                .arg(faults.size())
                                .arg(faults.mid(0, 4).join(" || ").left(600)));
  }

  const auto is = [&](const char* context, const char* message, const QString& want) {
    const QString es = spanish(source, context, message);
    check(es == want, QString("%1 \"%2\": %3").arg(context, message, es));
  };
  is("QObject", "&Save", u"&Guardar"_s);
  is("MOBase::TextViewer", "Save", u"Guardar"_s);
  is("QObject", "Replace file?", u"¿Reemplazar el archivo?"_s);
  is("PluginListContextMenu", "Lock load order", u"Bloquear el orden de carga"_s);
  is("PluginListContextMenu", "Enable selected", u"Activar seleccionados"_s);
  is("PluginListContextMenu", "Disable selected", u"Desactivar seleccionados"_s);
  is("PluginListContextMenu", "Top", u"Parte superior"_s);
  is("ModInfoDialog", "Optional ESPs", u"ESP opcionales"_s);
  is("SettingsDialog", "Profile Defaults", u"Valores predeterminados del perfil"_s);
  // it showed the message about sTestFile instead
  const QString loot =
      translationsOf(
          source + "/upstream/translations/game_ttw_es.ts", "GameFalloutTTW",
          "While not recommended by the TTW modding community, enables LOOT sorting")
          .value(0);
  check(loot == u"Activa la ordenación con LOOT, aunque la comunidad de modding de "
                u"TTW no lo recomienda"_s,
        "TTW's LOOT sorting setting: " + loot);
  // the names Revamped adds for categories that come without one
  is("CategoryFactory", "None", u"Ninguna"_s);
  is("CategoriesDialog", "Unknown", u"Desconocida"_s);
}

// the install question's list of programs says what copies them
void gamePrograms(const QString& source)
{
  const QStringList forms = translationsOf(
      source + "/revamped/translations/revamped_es.ts", "WabbajackDialog",
      "Programs and DLLs this option copies into the game's folder (%n): %1");
  check(forms.size() == 2 &&
            forms.filter("Programas y DLL que esta opción copia").size() == 2,
        "the game folder's programs: " + forms.join(" | "));
}

// the collections' gallery in offline mode, and a downloads folder on a missing
// drive: in every language, the offline one with Spanish's words for offline mode
void offlineGalleryAndMissingDrive(const QString& source)
{
  const QString offline = "Offline mode: Nexus isn't asked for collections. Turn "
                          "offline mode off in Settings to browse them.";
  check(contents(source + "/modorganizer/src/collectionbrowser.cpp")
            .contains("tr(\"Offline mode: Nexus isn't asked for collections."),
        "the gallery has no offline message");
  const QStringList drive = {"Downloads folder unavailable", "Choose another folder…",
                             "Start without it", "Choose the downloads folder"};
  const QString core = contents(source + "/modorganizer/src/organizercore.cpp");
  for (const QString& text : drive) {
    check(core.contains("tr(\"" + text + "\")"), "organizercore.cpp: " + text);
  }
  for (const char* language : LANGUAGES) {
    const QString file = source + "/revamped/translations/revamped_" + language + ".ts";
    check(translationsOf(file, "CollectionBrowser", offline).size() == 1,
          QString("%1: the gallery's offline message").arg(language));
    for (const QString& text : drive) {
      check(translationsOf(file, "QObject", text).size() == 1,
            QString("%1: %2").arg(language, text));
    }
    const QStringList warning = translationsOf(
        file, "QObject",
        "The downloads folder \"%1\" is on a drive that isn't there right now "
        "(unplugged, or a letter no longer mapped).\n\nMod Organizer starts without "
        "it: your downloads aren't listed and new ones can't be saved until the drive "
        "is back or you choose another folder. The folder set in Settings > Paths "
        "stays as it is.");
    check(warning.size() == 1 && warning.first().contains("%1") &&
              warning.first().contains("\n\n"),
          QString("%1: the missing drive's warning").arg(language));
  }
  const QString es = spanish(source, "CollectionBrowser", offline);
  check(es.startsWith(u"Modo sin conexión") && es.contains(u"en Ajustes"),
        "the gallery's offline message: " + es);
}

// a collection's own window in offline mode, in every language
void offlineCollection(const QString& source)
{
  const QString offline = "Offline mode: Nexus isn't asked for collections. Turn "
                          "offline mode off in Settings, then open the collection again.";
  check(contents(source + "/modorganizer/src/collectionsession.cpp")
            .contains("tr(\"Offline mode: Nexus isn't asked for collections."),
        "a collection has no offline message");
  for (const char* language : LANGUAGES) {
    check(translationsOf(source + "/revamped/translations/revamped_" + language + ".ts",
                         "CollectionSession", offline)
                  .size() == 1,
          QString("%1: a collection's offline message").arg(language));
  }
  const QString es = spanish(source, "CollectionSession", offline);
  check(es.startsWith(u"Modo sin conexión") && es.contains(u"en Ajustes") &&
            es.contains(u"Desactiva"),
        "a collection's offline message: " + es);
}

// what a file that can't be read leaves unsaved, in every language
void unreadableFiles(const QString& source)
{
  const struct
  {
    const char* context;
    const char* text;
  } messages[] = {
      {"QObject", "Mod Organizer couldn't read \"%1\", so the plugin lists aren't saved "
                  "until it can be read. Close the program that is using the file and "
                  "refresh (F5)."},
      {"CategoryFactory",
       "The categories can't be read from %1, so changes to them aren't saved. Check "
       "that no other program has the file open, then restart Mod Organizer."},
      {"Nolvus", "%1 can't be read. Check that no other program has it open and try "
                 "again."},
      {"Wabbajack::Installer", "the patch can't be read"},
  };
  for (const char* language : LANGUAGES) {
    const QString file = source + "/revamped/translations/revamped_" + language + ".ts";
    for (const auto& m : messages) {
      const QStringList found = translationsOf(file, m.context, m.text);
      const bool placeholder = !QString(m.text).contains("%1") ||
                               (found.size() == 1 && found.first().contains("%1"));
      check(found.size() == 1 && placeholder,
            QString("%1: %2 %3").arg(language, m.context, m.text));
    }
  }
}

// the messages of a .ts that have a translation: "context|source|comment"
QSet<QString> translatedMessages(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    check(false, path + " can't be read");
    return {};
  }
  QXmlStreamReader xml(&file);
  QString context, message, comment;
  QSet<QString> out;
  while (!xml.atEnd()) {
    if (xml.readNext() != QXmlStreamReader::StartElement) {
      continue;
    }
    if (xml.name() == u"name") {
      context = xml.readElementText();
    } else if (xml.name() == u"message") {
      comment.clear();
    } else if (xml.name() == u"source") {
      message = xml.readElementText(QXmlStreamReader::SkipChildElements);
    } else if (xml.name() == u"comment") {
      comment = xml.readElementText();
    } else if (xml.name() == u"translation") {
      const bool done = xml.attributes().value("type").isEmpty();
      const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
      if (done && !text.trimmed().isEmpty()) {
        out.insert(context + "|" + message + "|" + comment);
      }
    }
  }
  return out;
}

// letters saved twice as UTF-8 ("\u00C3\u00A8" where an e with an accent was)
void brokenLetters(const QString& source)
{
  static const QRegularExpression broken(
      QStringLiteral("[\u00C2\u00C3][\u0080-\u00BF]|\u00E2\u20AC|\uFFFD"));
  for (const char* folder : {"/revamped/translations", "/revamped/installer/texts"}) {
    const QDir dir(source + folder);
    const QStringList files = dir.entryList({"*.ts", "*.json"}, QDir::Files);
    check(files.size() > 10, "too few files in " + dir.path());
    for (const QString& file : files) {
      const auto match = broken.match(contents(dir.filePath(file)));
      check(!match.hasMatch(), file + ": broken letters: " + match.captured());
    }
  }
}

// every message Revamped translates into Spanish is translated into its other
// languages too: a new text left out of one shows in English there. The ones
// upstream's own files already translate don't have to be repeated.
void sameMessagesAsSpanish(const QString& source)
{
  const QString folder = source + "/revamped/translations/revamped_";
  const QSet<QString> spanishOnes = translatedMessages(folder + "es.ts");
  check(spanishOnes.size() > 1000, "too few Spanish translations read");
  const QDir upstream(source + "/upstream/translations");
  for (const char* language : LANGUAGES) {
    QSet<QString> others = translatedMessages(folder + language + ".ts");
    for (const QString& file :
         upstream.entryList({QString("*_%1.ts").arg(language)}, QDir::Files)) {
      others += translatedMessages(upstream.filePath(file));
    }
    QStringList missing;
    for (const QString& key : spanishOnes) {
      if (!others.contains(key)) {
        missing.append(key);
      }
    }
    missing.sort();
    check(missing.isEmpty(), QString("%1: %2 messages translated into Spanish only, first: %3")
                                 .arg(language)
                                 .arg(missing.size())
                                 .arg(missing.mid(0, 3).join(" || ").left(400)));
  }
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
  brokenLetters(source);
  offlineWords(source);
  flagsColumns(source);
  diagnosisName(source);
  contentNames(source);
  updatesPlural(source);
  overwriteSpaces(source);
  offlineAccount(source);
  saveProfileExists(source);
  deletedRow(source);
  deletedQuestion(source);
  gideonQuestion(source);
  gamePrograms(source);
  offlineGalleryAndMissingDrive(source);
  offlineCollection(source);
  unreadableFiles(source);
  sameMessagesAsSpanish(source);
  spanishStyle(source);
  std::printf("translations_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
