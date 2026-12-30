// Qt-only checks of the actual C# prompt and wizard input limits.
// No archive or executable script is loaded.
// From source/ with Qt 6 on Linux:
//   root=upstream/modorganizer_super
//   src=revamped/tests/stability/fomod_consent_test.cpp
//   out=$(mktemp -d)
//   moc="$(pkg-config --variable=libexecdir Qt6Core)/moc"
//   "$moc" "$root/installer_fomod_csharp/src/installer_fomod_predialog.h" -o "$out/dialog.cpp"
//   "$moc" "$src" -o "$out/fomod_consent_test.moc"
//   c++ -fPIC -std=c++20 -I"$root/revamped_fluent" -I"$root/uibase/src" -I"$out" "$src" "$out/dialog.cpp" $(pkg-config --cflags --libs Qt6Widgets Qt6Test) -o "$out/consent"
//   QT_QPA_PLATFORM=offscreen "$out/consent"
#include <QtWidgets>
#include <QTest>
#include "../../../upstream/modorganizer_super/installer_fomod_csharp/src/fomodlimits.h"
#include "../../../upstream/modorganizer_super/installer_fomod_csharp/src/installer_fomod_predialog.h"

class ChangingSizeBuffer : public QBuffer
{
public:
  qint64 size() const override { return QBuffer::size() + (pos() > 0 ? 1 : 0); }
};

class ConsentTest : public QObject
{
  Q_OBJECT

private slots:
  void wizardInputs()
  {
    using namespace FomodLimits;
    QCOMPARE(limitFor("outer/FOMOD\\INFO.xml"), infoBytes);
    QCOMPARE(limitFor("fomod/ModuleConfig.XML"), moduleBytes);
    QCOMPARE(limitFor("fomod/Install.Cs"), scriptBytes);
    for (const auto path : {"one.PNG", "sub/Two.Jpeg", "Three.jpg", "x.BMP", "y.gif"})
      QCOMPARE(limitFor(path), imageBytes);
    QCOMPARE(limitFor("fomod/info.xml/texture.dds"), quint64(0));
    QCOMPARE(limitFor("ModuleConfig.xml.bak"), quint64(0));
    QCOMPARE(limitFor("scripts/Test.cs.txt"), quint64(0));

    for (const auto path : {"info.xml", "moduleconfig.xml", "run.cs", "preview.png"}) {
      Batch one(maxBatchBytes, 1);
      QVERIFY(!one.admit(path, limitFor(path) + 1));
      QVERIFY(one.admit(path, limitFor(path)));
      QVERIFY(!one.admit(path, 0));
    }
  }

  void wizardBatch()
  {
    FomodLimits::Batch batch(7, 3);
    QVERIFY(batch.admit("asset.bsa", FomodLimits::maxBatchBytes + 1));
    QVERIFY(batch.admit("info.xml", 3));
    QVERIFY(!batch.admit("ModuleConfig.xml", 5));
    QVERIFY(batch.admit("a.png", 4));
    QVERIFY(!batch.admit("b.jpg", 1));
    QVERIFY(batch.admit("c.cs", 0));
    QVERIFY(!batch.admit("d.cs", 0));
    QVERIFY(batch.admit("mesh.nif", 3));
  }

  void boundedRead()
  {
    using FomodLimits::readBounded;
    QBuffer input;
    input.setData("abcd");
    QVERIFY(!readBounded(input, 4));
    QVERIFY(input.open(QIODevice::ReadOnly));
    QVERIFY(!readBounded(input, 3));
    QCOMPARE(input.pos(), qint64(0));
    const auto exact = readBounded(input, 4);
    QVERIFY(exact.has_value());
    QCOMPARE(*exact, QByteArray("abcd"));
    QVERIFY(!readBounded(input, 4));
    QVERIFY(input.seek(0));
    QCOMPARE(readBounded(input, 5).value_or(QByteArray()), *exact);

    ChangingSizeBuffer changing;
    changing.setData("same");
    QVERIFY(changing.open(QIODevice::ReadOnly));
    QVERIFY(!readBounded(changing, 4));
  }

  void xmlSnapshot()
  {
    using namespace FomodLimits;
    for (const auto encoding : {QStringConverter::Utf8, QStringConverter::Utf16LE,
                                QStringConverter::Utf16BE, QStringConverter::Latin1}) {
      QStringEncoder encoder(encoding);
      const QByteArray declaration = encoder.encode(QStringLiteral("<?xml version=\"1.0\"?>"));
      const QByteArray body = encoder.encode(QStringLiteral("<Name>Café</Name>"));
      QByteArray bom;
      if (encoding == QStringConverter::Utf8) bom = "\xEF\xBB\xBF";
      if (encoding == QStringConverter::Utf16LE) bom = "\xFF\xFE";
      if (encoding == QStringConverter::Utf16BE) bom = "\xFE\xFF";
      for (const auto& prefix : {QByteArray(), bom}) {
        QBuffer input;
        input.setData(prefix + declaration + body);
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto snapshot = readBounded(input, input.size());
        QVERIFY(snapshot.has_value());
        input.close();
        input.setData("changed");
        QCOMPARE(withoutXmlDeclaration(*snapshot), body);
        QCOMPARE(withoutXmlDeclaration(prefix + body), body);
      }
    }
  }

  void previewDimensions()
  {
    using FomodLimits::validImageSize;
    QVERIFY(!validImageSize({}));
    QVERIFY(!validImageSize({64, 0}));
    QVERIFY(validImageSize({420, 240}));
    QVERIFY(validImageSize({8192, 4096}));
    QVERIFY(!validImageSize({8192, 4097}));
  }

  void check_data()
  {
    QTest::addColumn<bool>("collection");
    QTest::newRow("ordinary") << false;
    QTest::newRow("collection") << true;
  }

  void check()
  {
    QFETCH(bool, collection);
    qApp->setProperty("mo2r.collectionInstall", collection);
    MOBase::GuessedValue<QString> value(QStringLiteral("Fixture"), MOBase::GUESS_PRESET);

    enum Choice { Cancel, Escape, Close, Manual, Install };
    for (Choice choice : {Cancel, Escape, Close, Manual, Install}) {
      InstallerFomodPredialog dialog(value);
      dialog.show();
      QTRY_VERIFY(dialog.isActiveWindow());
      auto* warning = dialog.findChild<QLabel*>("fluentDialogText");
      QVERIFY(warning && warning->isVisible());
      QVERIFY(warning->text().contains("Windows account's permissions"));
      QVERIFY(warning->text().contains("read or change your files"));
      QCOMPARE(warning->text(), dialog.accessibleDescription());
      auto* name = dialog.findChild<QComboBox*>();
      QVERIFY(name != nullptr && name->lineEdit() != nullptr);
      QMap<QString, QPushButton*> buttons;
      for (auto* b : dialog.findChildren<QPushButton*>()) {
        buttons[b->text()] = b;
      }
      auto* run    = buttons.value("Install");
      auto* manual = buttons.value("Install manually");
      auto* cancel = buttons.value("Cancel");
      QVERIFY(run && manual && cancel);
      QVERIFY(!run->isDefault() && !run->autoDefault());
      QVERIFY(cancel->hasFocus());
      if (choice == Cancel) {
        QTest::keyClick(cancel, Qt::Key_Return);
      } else {
        name->setFocus();
        QTest::keyClick(name->lineEdit(), Qt::Key_Return);
        QVERIFY(dialog.isVisible() && dialog.result() != QDialog::Accepted);
        name->setEditText("  ");
        QVERIFY(!run->isEnabled());
        run->click();
        QVERIFY(dialog.isVisible());
        name->setEditText("  Edited  ");
        QCOMPARE(dialog.getName(), QStringLiteral("Edited"));
        if (choice == Escape) QTest::keyClick(&dialog, Qt::Key_Escape);
        if (choice == Close) dialog.close();
        if (choice == Manual) manual->click();
        if (choice == Install) run->click();
      }
      QVERIFY(!dialog.isVisible());
      QCOMPARE(dialog.result(), choice == Install ? QDialog::Accepted : QDialog::Rejected);
      QCOMPARE(dialog.manualRequested(), choice == Manual);
    }
  }
};

QTEST_MAIN(ConsentTest)
#include "fomod_consent_test.moc"
