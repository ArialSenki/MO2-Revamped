// MO2 Revamped: tests for the About window (aboutdialog.cpp) (not shipped): the name, version
// and build, the program's card and the facts, Copy for a bug report, the web buttons, the
// license of each component (the notices and their links among them) and About Qt.
// aboutdialog.cpp is part of this source (the browser is a stand-in), with a stand-in Fluent
// content dialog and usvfs version. The license files are written beside this exe, which has a
// folder of its own. Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests aboutdialog_test
#include "aboutdialog.h"

#include "fluenticons.h"
#include "fluentnavigation.h"
#include "fluentpanels.h"
#include "shared/util.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_aboutdialog.h"

#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSysInfo>
#include <QTabWidget>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

// ---- the stand-ins for the browser, the Fluent dialog and usvfs

namespace
{
QStringList g_opened;
}

namespace MOBase::testshell
{
void Open(const QString& path)
{
  g_opened << path;
}
void Open(const QUrl& url)
{
  g_opened << url.toString();
}
}  // namespace MOBase::testshell

#define FLUENTDIALOGS_H

class FluentContentDialog : public QDialog
{
public:
  FluentContentDialog(QWidget* parent, const QString& objectName, const QString& title,
                      const QString& text = {})
      : QDialog(parent), m_body(new QVBoxLayout(this))
  {
    setObjectName(objectName);
    setWindowTitle(title);
    auto* label = new QLabel(text, this);
    label->setObjectName("standInText");
    m_body->addWidget(label);
  }
  QVBoxLayout* body() const { return m_body; }
  QPushButton* addButton(const QString& text, bool primary = false)
  {
    auto* button = new QPushButton(text, this);
    button->setDefault(primary);
    m_body->addWidget(button);
    return button;
  }

private:
  QVBoxLayout* m_body;
};

namespace MOShared
{
QString getUsvfsVersionString()
{
  return QStringLiteral("9.8.7.6");
}
}  // namespace MOShared

#define shell testshell
#include "aboutdialog.cpp"
#undef shell

namespace
{
QString g_licenses;

// the file of each component's license, as the About window lists them
const std::pair<const char*, const char*> Components[] = {
    {"MO2 Revamped third-party notices", "MO2-Revamped-THIRD-PARTY-NOTICES.md"},
    {"Mod Organizer 2 / usvfs", "GPL-v3.0.txt"},
    {"Qt", "LGPL-v3.0.txt"},
    {"Qt Json", "GPL-v3.0.txt"},
    {"Boost Library", "boost.txt"},
    {"7-zip", "7zip.txt"},
    {"ZLib", "zlib.txt"},
    {"Tango Icon Theme", nullptr},
    {"Fluent UI System Icons", "FluentUISystemIcons-MIT.txt"},
    {"Castle Core", "Castle.txt"},
    {"ANTLR", "AntlrBuildTask.txt"},
    {"LOOT", "GPL-v3.0.txt"},
    {"Python", "python.txt"},
    {"OpenSSL", "openssl.txt"},
    {"cpptoml", "cpptoml.txt"},
    {"Udis86", "udis86.txt"},
    {"spdlog", "spdlog.txt"},
    {"{fmt}", "fmt.txt"},
    {"SIP", "sip.txt"},
    {"DXTex Headers", "DXTex.txt"},
    {"Valve File VDF Reader", "ValveFileVDF.txt"},
    {"MinHook", "MinHook-BSD-2-Clause.txt"},
    {"YAFSML (Elden Ring path resolver)", "YAFSML-MIT.txt"},
};

const char* Notices =
    "# Third-party notices\n\n"
    "Read the [upstream project](https://example.invalid/upstream) page.\n\n"
    "Read the [license file](licenses/boost.txt) beside it.\n\n"
    "Read the [license folder](licenses/) beside it.\n\n"
    "Read the [source file](source/usvfs/LICENSE) of the sources.\n\n"
    "Read the [outside file](licenses/../outside.txt) too.\n\n"
    "Read the [missing file](licenses/none.txt) as well.\n";

// text that Markdown or HTML would change
QByteArray licenseText(const QString& file)
{
  return ("License text of " + file + "\n# not a heading\n*not italic* <not a tag>\n")
      .toUtf8();
}

void writeLicenses()
{
  for (const auto& [name, file] : Components) {
    if (file != nullptr) {
      kit::write(g_licenses + "/" + file, licenseText(file));
    }
  }
  kit::write(g_licenses + "/MO2-Revamped-THIRD-PARTY-NOTICES.md", Notices);
  kit::write(g_licenses + "/../outside.txt", "outside");
}

QLabel* label(QWidget& w, const char* name)
{
  return w.findChild<QLabel*>(name);
}

QPushButton* button(QWidget& w, const QString& text)
{
  for (auto* b : w.findChildren<QPushButton*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  return nullptr;
}

QStringList facts(QWidget& w)
{
  QStringList out;
  for (auto* l : w.findChildren<QLabel*>()) {
    if (auto* value = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
      out << value->fullText();
    }
  }
  return out;
}

void testIdentity()
{
  AboutDialog dialog("1.2.3 (MO2 2.5.2)");
  CHECK(label(dialog, "nameLabel")
            ->text()
            .contains("Mod Organizer 2: Revamped 1.2.3 (MO2 2.5.2)</span>"));
  CHECK(!label(dialog, "nameLabel")->text().contains("Elden Ring"));
  CHECK(label(dialog, "revisionLabel")->text() == "Revision: unknown");
  CHECK(label(dialog, "usvfsLabel")->text() == "usvfs: 9.8.7.6");

  // the Fluent layout: the pages on the left under the program's card
  CHECK(dialog.findChild<QFrame*>("aboutHeaderCard")->isHidden());
  auto* nav = dialog.findChild<QListWidget*>("fluentNav");
  CHECK(nav != nullptr && nav->count() == 3);
  auto* card = dialog.findChild<QFrame*>("aboutProgramCard");
  CHECK(card != nullptr);
  CHECK(card->findChild<QLabel*>("instanceDetailName")->text() ==
        "Mod Organizer 2: Revamped");
  CHECK(card->findChild<QLabel*>("instanceDetailCaption")->text() ==
        "Version 1.2.3 (MO2 2.5.2)");
  bool logo = false;
  for (auto* l : card->findChildren<QLabel*>()) {
    logo = logo || l->pixmap().size() == QSize(48, 48);
  }
  CHECK(logo);
  CHECK(dialog.minimumSize() == QSize(900, 600));

  const QStringList values = facts(dialog);
  CHECK(values.size() == 5);
  CHECK(values.value(0) == "1.2.3 (MO2 2.5.2)");
  CHECK(values.value(1) == "unknown");
  CHECK(values.value(2) == "usvfs 9.8.7.6");
  CHECK(values.value(3) == qVersion());
  CHECK(values.value(4) == QSysInfo::prettyProductName() + " (" +
                               QSysInfo::kernelVersion() + ")");

  AboutDialog elden("2.0", nullptr, true);
  CHECK(label(elden, "nameLabel")->text().contains("Elden Ring Edition 2.0"));
}

void testButtons()
{
  AboutDialog dialog("1.2.3");
  dialog.show();
  QPushButton* copy = button(dialog, "Copy for a bug report");
  CHECK(copy != nullptr);
  QApplication::clipboard()->setText("before");
  copy->click();
  CHECK(QApplication::clipboard()->text() ==
        QString("Mod Organizer 2: Revamped 1.2.3\nBuild: unknown\nusvfs 9.8.7.6\nQt %1\n"
                "%2 (%3)")
            .arg(QString::fromLatin1(qVersion()), QSysInfo::prettyProductName(),
                 QSysInfo::kernelVersion()));
  CHECK(copy->text() == "Copied");
  QTest::qWait(2300);
  CHECK(copy->text() == "Copy for a bug report");

  g_opened.clear();
  for (const char* name :
       {"MO2 Revamped on GitHub", "MO2 Revamped on Nexus Mods", "Report a problem"}) {
    QPushButton* b = button(dialog, name);
    CHECK(b != nullptr);
    if (b != nullptr) {
      b->click();
    }
  }
  CHECK(g_opened ==
        QStringList{"https://github.com/ArialSenki/MO2-Revamped",
                    "https://www.nexusmods.com/site/mods/2612",
                    "https://github.com/ArialSenki/MO2-Revamped/issues/new/choose"});

  g_opened.clear();
  emit label(dialog, "sourceText")->linkActivated("https://example.invalid/source");
  CHECK(g_opened == QStringList{"https://example.invalid/source"});

  button(dialog, "Close")->click();
  CHECK(!dialog.isVisible() && dialog.result() == QDialog::Accepted);
}

void testLicenses()
{
  AboutDialog dialog("1");
  auto* list = dialog.findChild<QListWidget*>("creditsList");
  auto* text = dialog.findChild<QTextBrowser*>("licenseText");
  CHECK(list != nullptr && text != nullptr);
  CHECK(list->count() == int(std::size(Components)));
  CHECK(text->toPlainText().isEmpty());

  // every component, twice over: a license after the notices reads as it did
  for (int round = 0; round < 2; ++round) {
    for (int i = 0; i < int(std::size(Components)) && i < list->count(); ++i) {
      const auto& [name, file] = Components[i];
      CHECK(list->item(i)->text() == name);
      list->setCurrentRow(i);
      const QString shown = text->toPlainText();
      if (file == nullptr) {
        CHECK(shown == "No license");
      } else if (QString(file).endsWith(".md")) {
        // Markdown, shown formatted
        CHECK(shown.startsWith("Third-party notices"));
        CHECK(shown.contains("upstream project") && !shown.contains("]("));
      } else {
        const bool same = shown == QString::fromUtf8(licenseText(file));
        if (!same) {
          std::printf("license %s\n", file);
        }
        CHECK(same);
      }
    }
  }

  // a file that isn't there shows nothing
  QFile::remove(g_licenses + "/boost.txt");
  list->setCurrentRow(1);
  list->setCurrentRow(4);
  CHECK(text->toPlainText().isEmpty());
  kit::write(g_licenses + "/boost.txt", licenseText("boost.txt"));
}

// where the notices show a link
QPoint linkAt(QTextBrowser* text, const QString& href)
{
  for (QTextBlock block = text->document()->begin(); block.isValid();
       block            = block.next()) {
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment fragment = it.fragment();
      if (fragment.charFormat().anchorHref() != href) {
        continue;
      }
      QTextCursor cursor(text->document());
      cursor.setPosition(fragment.position() + fragment.length() / 2);
      text->setTextCursor(cursor);
      text->ensureCursorVisible();
      return text->cursorRect(cursor).center();
    }
  }
  return QPoint(-1, -1);
}

void testNoticeLinks()
{
  AboutDialog dialog("1");
  auto* tabs = dialog.findChild<QTabWidget*>("tabWidget");
  auto* list = dialog.findChild<QListWidget*>("creditsList");
  auto* text = dialog.findChild<QTextBrowser*>("licenseText");
  dialog.show();
  tabs->setCurrentIndex(1);
  list->setCurrentRow(0);
  QTest::qWait(50);
  const QString notices = text->toPlainText();
  CHECK(notices.startsWith("Third-party notices"));

  const auto click = [&](const QString& href) {
    g_opened.clear();
    const QPoint at = linkAt(text, href);
    CHECK(at.x() >= 0 && text->anchorAt(at) == href);
    QTest::mouseClick(text->viewport(), Qt::LeftButton, {}, at);
    QTest::qWait(20);
    // the notices stay on screen, whatever the link is
    CHECK(text->toPlainText() == notices);
  };

  // a web page opens in the browser
  click("https://example.invalid/upstream");
  CHECK(g_opened == QStringList{"https://example.invalid/upstream"});
  // a license file beside the notices opens with its program
  click("licenses/boost.txt");
  CHECK(g_opened.size() == 1 &&
        QDir::cleanPath(g_opened.value(0)) == QDir::cleanPath(g_licenses + "/boost.txt"));
  // and so does the folder they are in
  click("licenses/");
  CHECK(g_opened.size() == 1 &&
        QDir::cleanPath(g_opened.value(0)) == QDir::cleanPath(g_licenses));
  // the sources aren't installed, nothing outside the licenses folder opens, and a
  // missing file opens nothing
  click("source/usvfs/LICENSE");
  CHECK(g_opened.isEmpty());
  click("licenses/../outside.txt");
  CHECK(g_opened.isEmpty());
  click("licenses/none.txt");
  CHECK(g_opened.isEmpty());
}

void testAboutQt()
{
  QWidget parent;
  bool ran = false;
  g_opened.clear();
  QTimer::singleShot(0, qApp, [&] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (dialog == nullptr) {
      return;
    }
    ran = true;
    CHECK(dialog->objectName() == "revampedAboutQtDialog");
    CHECK(dialog->windowTitle() == "About Qt");
    CHECK(dialog->parentWidget() == &parent);
    CHECK(dialog->findChild<QLabel*>("standInText")
              ->text()
              .contains(QString("built with Qt %1").arg(QString::fromLatin1(qVersion()))));
    auto* details = dialog->findChild<QLabel*>("fluentDialogText");
    CHECK(details != nullptr && details->text().contains("qt.io/licensing"));
    emit details->linkActivated("https://www.qt.io/licensing/");
    button(*dialog, "Close")->click();
  });
  // closes it if the check above didn't
  QTimer guard;
  guard.setSingleShot(true);
  QObject::connect(&guard, &QTimer::timeout, [] {
    if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
      dialog->reject();
    }
  });
  guard.start(5000);
  AboutDialog::showAboutQt(&parent);
  CHECK(ran);
  CHECK(guard.isActive());
  CHECK(g_opened == QStringList{"https://www.qt.io/licensing/"});
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  Q_INIT_RESOURCE(aboutdialog_test);
  kit::captureLog("aboutdialog_test");
  g_licenses = QCoreApplication::applicationDirPath() + "/licenses";
  QDir(g_licenses).removeRecursively();
  writeLicenses();

  testIdentity();
  testButtons();
  testLicenses();
  testNoticeLinks();
  testAboutQt();

  QDir(g_licenses).removeRecursively();
  QFile::remove(g_licenses + "/../outside.txt");
  return kit::finish("aboutdialog_test");
}
