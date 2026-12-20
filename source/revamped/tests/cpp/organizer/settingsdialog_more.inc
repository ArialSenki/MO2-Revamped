// MO2 Revamped: more of settingsdialog_test.cpp (not shipped), which includes this file: the
// language and theme lists on a program folder with other files, a main window without its
// parts, an emptied base folder and the plugins page's odd rows.

// a stored language without a translation shows English also where the only English
// translation is named "en" (MO2's own organizer_en.qm): it comes first among the
// shipped languages, and the list starts there
void englishByShortName()
{
  const QString english = g_app + "/translations/organizer_en.qm";
  kit::write(english, "x");
  Rig r;
  r.settings->interface().setLanguage("xx");
  r.exec([&] {
    CHECK(r.combo("languageBox")->count() > 3);
    CHECK(r.combo("languageBox")->currentData().toString() == "en");
    r.cancel();
  });
  QFile::remove(english);
}

void themesWithoutBase()
{
  QFile::remove(g_app + "/stylesheets/dark.qss");
  Rig r;
  r.exec([&] {
    r.page("themeTab");
    auto* box = r.combo("styleBox");
    // without Dark there is no OLED Black, and no theme made on top of Dark
    CHECK(box->findData("Light.qss") >= 0 && box->findData("dark.qss") < 0);
    CHECK(box->findData(UserTheme::oledChoice()) < 0 && box->findData("Ember.qss") < 0);
    r.cancel();
  });
  prepareProgramFolder();
}

void bareMainWindow()
{
  Rig r;
  r.window = std::make_unique<QMainWindow>();
  r.exec([&] {
    r.page("themeTab");
    CHECK(!r.combo("toolbarIconSizeCombo")->isEnabled() &&
          !r.combo("toolbarButtonStyleCombo")->isEnabled());
    CHECK(!r.box("statusBarVisibleBox")->isEnabled() &&
          !r.box("logPanelVisibleBox")->isEnabled());
    r.ok();
  });
  CHECK(r.window->findChildren<QToolBar*>().isEmpty());
}

void emptiedBaseFolder()
{
  Rig r;
  r.settings->paths().setBase(r.dir + "/other base");
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("baseDirEdit")->clear();
          r.ok();
        }) == QDialog::Accepted);
  // an empty field is the instance's own folder
  CHECK(!g_boxes->said("This folder can't be created"));
  CHECK(QDir::cleanPath(r.settings->paths().base()) == QDir::cleanPath(r.dir));
}

void pluginOddRows()
{
  Plugins p;
  Rig r;
  p.add(r);
  r.plugins.disabled.insert(&p.broken);
  r.exec([&] {
    r.page("pluginsTab");
    auto* tree    = r.w<QTreeWidget>("pluginsList");
    auto* options = r.w<QTreeWidget>("pluginSettingsList");
    auto* enabled = r.box("enabledCheckbox");
    // a plugin that is off and can't be turned on says why, one reason or several
    tree->setCurrentItem(row(tree, "Broken"));
    CHECK(!enabled->isEnabled() && !enabled->isChecked() &&
          enabled->toolTip() == "needs another game");
    r.plugins.requirements(&p.broken).m_problems.push_back(
        IPluginRequirement::Problem("and a newer one"));
    tree->setCurrentItem(row(tree, "Core"));
    tree->setCurrentItem(row(tree, "Broken"));
    CHECK(enabled->toolTip() ==
          "<ul><li>needs another game</li><li>and a newer one</li></ul>");

    tree->setCurrentItem(row(tree, "Basic diagnosis plugin"));
    auto* font = row(options, "Missing fonts");
    const QModelIndex cell =
        options->model()->index(options->indexOfTopLevelItem(font), 1);
    // edited from the keyboard, a switch offers its two values, open at once
    std::unique_ptr<QWidget> editor(options->itemDelegateForIndex(cell)->createEditor(
        options->viewport(), QStyleOptionViewItem(), cell));
    auto* combo = qobject_cast<QComboBox*>(editor.get());
    CHECK(combo && combo->maxVisibleItems() == 2);
    pump(30);
    CHECK(combo && combo->view()->isVisible());
    if (combo) {
      combo->hidePopup();
    }
    editor.reset();
    // a double click on it is two clicks, not the list's editor
    const bool before = font->data(1, Qt::EditRole).toBool();
    const QPoint at   = options->visualRect(cell).center();
    QMouseEvent twice(QEvent::MouseButtonDblClick, at,
                      options->viewport()->mapToGlobal(at), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(options->viewport(), &twice);
    pump(30);
    CHECK(options->viewport()->findChildren<QComboBox*>().isEmpty() &&
          font->data(1, Qt::EditRole).toBool() == before);
    // the switch with no plugin chosen changes nothing
    tree->setCurrentItem(nullptr);
    enabled->setEnabled(true);
    enabled->click();
    r.ok();
  });
  CHECK(r.plugins.changes.isEmpty());
}

void pluginsWithoutAGame()
{
  Plugins p;
  Rig r;
  p.add(r);
  r.settings->game().setPlugin(nullptr);
  r.exec([&] {
    r.page("pluginsTab");
    auto* tree = r.w<QTreeWidget>("pluginsList");
    // before a game is managed, nothing is left out for its sake
    CHECK(!row(tree, "Other Game")->isHidden() &&
          !row(tree, "BSA Extractor")->isHidden());
    r.cancel();
  });
}
