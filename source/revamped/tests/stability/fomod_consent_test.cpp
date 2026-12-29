// Qt-only check of the actual C# prompt. No archive or script is loaded.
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
#include "../../../upstream/modorganizer_super/installer_fomod_csharp/src/installer_fomod_predialog.h"

class ConsentTest : public QObject
{
  Q_OBJECT

private slots:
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
