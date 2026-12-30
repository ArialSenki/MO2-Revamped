// MO2 Revamped: the main window's tests of the language, the update notice, supporting
// MO2 Revamped on Nexus and what Nexus answers (mods, endorsements, tracked mods,
// servers, categories, refusals), and what the log says about drag and drop (not
// shipped). Part of mainwindow_test.cpp, after mainwindow_menus.inc; uses
// mainwindow_window.inc's helpers and Dialogs. Nexus is the stand-in: its answers are
// given to the window as NexusInterface would.

MAINWINDOW_MEMBER(logDragDropState, void (MainWindow::*)())
MAINWINDOW_MEMBER(m_fluentOverflowAction, QAction* MainWindow::*)
MAINWINDOW_MEMBER(m_endorseBarAction, QAction* MainWindow::*)
MAINWINDOW_MEMBER(m_UpdateNotice, QPointer<QDialog> MainWindow::*)
MAINWINDOW_MEMBER(m_FilterOptionsDialog, QDialog* MainWindow::*)

// ---- helpers

QDialog* updateNotice(MainWindow& win)
{
  return (win.*member(m_UpdateNoticeMember{})).data();
}

int openNotices(MainWindow& win)
{
  int n = 0;
  for (auto* d : win.findChildren<UpdateNoticeDialog*>()) {
    n += d->isVisible() ? 1 : 0;
  }
  return n;
}

const auto GitHubRepository = "shell https://github.com/ArialSenki/MO2-Revamped";

// a mod of the instance, with its meta.ini
void nexusMod(World& w, const QString& name, const QString& game, int modID,
              const QString& more = {})
{
  kit::write(w.instance + "/mods/" + name + "/meta.ini",
             QString("[General]\ngameName=%1\nmodid=%2\n%3")
                 .arg(game)
                 .arg(modID)
                 .arg(more)
                 .toUtf8());
}

void readMods(World& w)
{
  ModInfo::updateFromDisc(w.instance + "/mods", *w.core, false, 1);
}

ModInfo::Ptr mod(const char* name)
{
  ModInfo::Ptr found = ModInfo::getByName(name);
  if (found == nullptr) {
    std::printf("FAIL no mod %s\n", name);
    ++kit::failed;
    found = ModInfo::getByIndex(0);
  }
  return found;
}

// another game plugin beside the managed one
std::unique_ptr<Game> otherGame(World& w, const QString& shortName, const QString& domain)
{
  auto game         = std::make_unique<Game>();
  game->m_shortName = shortName;
  game->m_nexus     = domain;
  w.plugins.games.push_back(game.get());
  return game;
}

QString daysAgo(int days)
{
  return QDateTime::currentDateTimeUtc().addDays(-days).toString(Qt::ISODate);
}

// what Nexus answers, given to the window
void endorsementsAnswer(MainWindow& win, const QVariantList& list)
{
  CHECK(QMetaObject::invokeMethod(&win, "nxmEndorsementsAvailable", Qt::DirectConnection,
                                  Q_ARG(QVariant, QVariant()),
                                  Q_ARG(QVariant, QVariant(list)), Q_ARG(int, 1)));
}

QVariantMap endorsement(const char* domain, int modID, const char* status)
{
  return {{"domain_name", domain}, {"mod_id", modID}, {"status", status}};
}

void updateInfoAnswer(MainWindow& win, const QString& domain, const QVariantList& list,
                      bool oldToo = false)
{
  CHECK(QMetaObject::invokeMethod(&win, "nxmUpdateInfoAvailable", Qt::DirectConnection,
                                  Q_ARG(QString, domain), Q_ARG(QVariant, QVariant(oldToo)),
                                  Q_ARG(QVariant, QVariant(list)), Q_ARG(int, 1)));
}

void updatesAnswer(MainWindow& win, const QString& domain, int modID,
                   const QVariantList& files, const QVariantList& chain = {},
                   const QVariant& tag = {})
{
  const QVariantMap result{{"files", files}, {"file_updates", chain}};
  CHECK(QMetaObject::invokeMethod(&win, "nxmUpdatesAvailable", Qt::DirectConnection,
                                  Q_ARG(QString, domain), Q_ARG(int, modID),
                                  Q_ARG(QVariant, tag),
                                  Q_ARG(QVariant, QVariant(result)), Q_ARG(int, 1)));
}

QVariantMap file(const char* name, int id, int category, const char* version)
{
  return {{"file_name", name},
          {"file_id", id},
          {"category_id", category},
          {"version", version}};
}

QVariantMap replaced(const char* oldName, int oldID, int newID)
{
  return {{"old_file_name", oldName}, {"old_file_id", oldID}, {"new_file_id", newID}};
}

void modInfoAnswer(MainWindow& win, const QString& domain, int modID,
                   const QVariantMap& result, const QVariant& tag = {})
{
  CHECK(QMetaObject::invokeMethod(&win, "nxmModInfoAvailable", Qt::DirectConnection,
                                  Q_ARG(QString, domain), Q_ARG(int, modID),
                                  Q_ARG(QVariant, tag),
                                  Q_ARG(QVariant, QVariant(result)), Q_ARG(int, 1)));
}

void trackedAnswer(MainWindow& win, const QVariantList& list)
{
  CHECK(QMetaObject::invokeMethod(&win, "nxmTrackedModsAvailable", Qt::DirectConnection,
                                  Q_ARG(QVariant, QVariant()),
                                  Q_ARG(QVariant, QVariant(list)), Q_ARG(int, 1)));
}

QVariantMap trackedMod(const char* domain, int modID)
{
  return {{"domain_name", domain}, {"mod_id", modID}};
}

void gameInfoAnswer(MainWindow& win, const QString& domain, const QVariantList& categories,
                    int request)
{
  const QVariantMap result{{"categories", categories}};
  CHECK(QMetaObject::invokeMethod(&win, "nxmGameInfoAvailable", Qt::DirectConnection,
                                  Q_ARG(QString, domain), Q_ARG(QVariant, QVariant()),
                                  Q_ARG(QVariant, QVariant(result)), Q_ARG(int, request)));
}

QVariantMap category(const char* name, int id)
{
  return {{"name", name}, {"category_id", id}};
}

void failure(MainWindow& win, int request, int code, const QString& text,
             const QString& domain = "fallout4", int modID = 0, int fileID = 0)
{
  CHECK(QMetaObject::invokeMethod(&win, "nxmRequestFailed", Qt::DirectConnection,
                                  Q_ARG(QString, domain), Q_ARG(int, modID),
                                  Q_ARG(int, fileID), Q_ARG(QVariant, QVariant()),
                                  Q_ARG(int, request), Q_ARG(int, code),
                                  Q_ARG(QString, text)));
}

// =============================================================================
// the language changed while the window is up

void languageChanged()
{
  World w("language");
  w.plugins.fileNames = {"plugins/one.py", "plugins/two.dll"};
  MainWindow& win     = w.open();
  win.show();
  QTest::qWait(60);
  w.core->selfUpdater.releases = {{"v9.0.0", "Nine", "New"}};
  emit w.core->selfUpdater.updateAvailable();
  closeAll<UpdateNoticeDialog>(win);

  auto* update   = act(win, "actionUpdate");
  auto* overflow = win.*member(m_fluentOverflowActionMember{});
  auto* filters  = win.*member(m_FilterOptionsDialogMember{});
  CHECK(overflow != nullptr && filters != nullptr);
  if (overflow == nullptr || filters == nullptr) {
    return;
  }
  const QStringList labels = {"filterCriteriaHeading", "filterActionsHeading",
                              "filterBehaviorHeading", "filterMatchLabel",
                              "filterSeparatorsLabel"};
  QStringList before;
  for (const QString& name : labels) {
    auto* label = filters->findChild<QLabel*>(name);
    CHECK(label != nullptr);
    before << (label ? label->text() : QString());
    if (label != nullptr) {
      label->setText("other");
    }
  }
  filters->setWindowTitle("other");
  auto* box = filters->findChild<QDialogButtonBox*>();
  CHECK(box != nullptr);
  box->button(QDialogButtonBox::Close)->setText("other");
  overflow->setText("other");
  auto* profiles = child<QComboBox>(win, "profileBox");
  profiles->setItemText(0, "other");
  auto* options = child<QPushButton>(win, "listOptionsBtn");
  auto* folders = child<QPushButton>(win, "openFolderMenu");
  QPointer<QMenu> oldOptions = options->menu(), oldFolders = folders->menu();
  CHECK(oldOptions != nullptr && oldFolders != nullptr);
  auto* start = child<QAbstractButton>(win, "startButton");

  mw::calls.clear();
  kit::logLines().clear();
  CHECK(QMetaObject::invokeMethod(&win, "languageChange", Qt::DirectConnection,
                                  Q_ARG(QString, "en_US")));
  CHECK(kit::logHas("loaded language en_US"));
  for (int i = 0; i < labels.size(); ++i) {
    auto* label = filters->findChild<QLabel*>(labels[i]);
    CHECK(label != nullptr && label->text() == before[i]);
  }
  CHECK(filters->windowTitle() == "Filter options");
  CHECK(box->button(QDialogButtonBox::Close)->text() == "Close");
  CHECK(overflow->text() == "More");
  CHECK(overflow->toolTip() == "Links, updates and help");
  CHECK(profiles->itemText(0) == QString::fromUtf8("Manage profiles\xe2\x80\xa6"));
  CHECK(start->text() == "Run");
  // a waiting update's command keeps saying it
  CHECK(update->text() == "MO2 Revamped 9.0.0 is out");
  // the endorse menu is built again, and the downloads and the dashboard retranslated
  CHECK(child<QAction>(win, "revampedWontEndorseAction") != nullptr);
  CHECK(mw::called("dashboard retranslated"));
  CHECK(mw::called("downloads tab update"));
  // the buttons' menus are new ones; the old ones go
  CHECK(options->menu() != nullptr && options->menu() != oldOptions);
  CHECK(folders->menu() != nullptr && folders->menu() != oldFolders);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(oldOptions.isNull() && oldFolders.isNull());

  // the releases gone with no word yet: the command keeps its own text
  w.core->selfUpdater.releases.clear();
  emit w.settings->languageChanged("en_US");
  CHECK(update->text() == "MO2 Revamped on &GitHub");
  // the update gone, then the language changed
  emit w.core->selfUpdater.updateAvailable();
  emit w.settings->languageChanged("en_US");
  CHECK(update->text() == "MO2 Revamped on &GitHub");
}

// =============================================================================
// a newer release: the status bar, the Update command and the notice

void updateNotices()
{
  World w("updates");
  MainWindow& win = w.open();
  auto* status    = static_cast<StatusBar*>(child<QStatusBar>(win, "statusBar"));
  auto* update    = act(win, "actionUpdate");
  auto& releases  = w.core->selfUpdater.releases;
  const QString text = update->text(), tip = update->toolTip();
  const auto newest  = [&](const char* tag) {
    releases = {{tag, "A release", "Changes"}};
    emit w.core->selfUpdater.updateAvailable();
  };
  // no release: the command opens the repository
  mw::calls.clear();
  update->trigger();
  CHECK(mw::called(GitHubRepository));
  CHECK(openNotices(win) == 0);
  // an answer with nothing newer, with nothing shown before
  emit w.core->selfUpdater.updateAvailable();
  CHECK(!status->updateAvailable);
  CHECK(update->text() == text);

  // while the window isn't up the notice waits, one wait for two answers
  mw::calls.clear();
  newest("v9.0.0");
  newest("v9.0.0");
  CHECK(status->updateAvailable);
  CHECK(update->isEnabled());
  CHECK(update->text() == "MO2 Revamped 9.0.0 is out");
  CHECK(update->toolTip() == "MO2 Revamped 9.0.0 is out. Click to see what it changes.");
  CHECK(update->statusTip() == update->toolTip());
  QTest::qWait(1200);
  CHECK(mw::count("update notice") == 0);
  win.show();
  waitFor([&] { return openNotices(win) > 0; }, 2500);
  QTest::qWait(1100);
  CHECK(mw::count("update notice 1.1.0-test") == 1);
  CHECK(openNotices(win) == 1);
  QDialog* first = updateNotice(win);
  CHECK(first != nullptr);
  // asked for while it is open: that one comes up
  update->trigger();
  CHECK(mw::count("update notice") == 1);
  CHECK(updateNotice(win) == first);

  // a new answer replaces it
  QPointer<QDialog> old = first;
  newest("V9.1.0");
  CHECK(mw::count("update notice") == 2);
  CHECK(old.isNull() || !old->isVisible());
  CHECK(update->text() == "MO2 Revamped 9.1.0 is out");

  // an answer with nothing newer: the notice, the status bar and the command go back
  old = updateNotice(win);
  releases.clear();
  emit w.core->selfUpdater.updateAvailable();
  QTest::qWait(30);
  CHECK(old.isNull() || !old->isVisible());
  CHECK(!status->updateAvailable);
  CHECK(update->text() == text && update->toolTip() == tip && update->statusTip() == tip);

  // a release the user skipped is only in the status bar, until asked for
  w.settings->setSkippedUpdate("v9.2.0");
  mw::calls.clear();
  kit::logLines().clear();
  newest("v9.2.0");
  CHECK(status->updateAvailable);
  CHECK(mw::count("update notice") == 0);
  CHECK(kit::logHas("v9.2.0 was skipped"));
  update->trigger();
  CHECK(mw::count("update notice") == 1);
  closeAll<UpdateNoticeDialog>(win);

  // while a question is open the notice waits for its answer
  w.settings->setSkippedUpdate({});
  QDialog question(&win);
  question.setModal(true);
  question.show();
  QTest::qWait(30);
  mw::calls.clear();
  newest("v9.3.0");
  QTest::qWait(300);
  CHECK(mw::count("update notice") == 0);
  question.close();
  waitFor([&] { return openNotices(win) > 0; }, 2500);
  CHECK(mw::count("update notice") == 1);
  closeAll<UpdateNoticeDialog>(win);

  // A manual open and close supersedes the deferred automatic notice.
  question.show();
  QTest::qWait(30);
  mw::calls.clear();
  newest("v9.4.0");
  CHECK(openNotices(win) == 0);
  question.close();
  QTest::qWait(30);
  update->trigger();
  CHECK(openNotices(win) == 1);
  closeAll<UpdateNoticeDialog>(win);
  QTest::qWait(1200);
  CHECK(openNotices(win) == 0 && mw::count("update notice") == 1);
  closeAll<UpdateNoticeDialog>(win);

  // A running application can lock the UI without a modal dialog.
  mw::calls.clear();
  UILocker::instance().isLocked = true;
  newest("v9.5.0");
  QTest::qWait(1100);
  CHECK(openNotices(win) == 0);
  UILocker::instance().isLocked = false;
  waitFor([&] { return openNotices(win) > 0; }, 2500);
  CHECK(openNotices(win) == 1 && mw::count("update notice") == 1);
  closeAll<UpdateNoticeDialog>(win);
}

// the Sort button of a game with a sorting tool, and of one without
void sortButton()
{
  World w("sort");
  MainWindow& win = w.open();
  auto* sort      = child<QPushButton>(win, "sortButton");
  CHECK(!sort->isEnabled());
  CHECK(sort->toolTip().startsWith("There is no supported sort mechanism"));
  w.game.m_sort = MOBase::IPluginGame::SortMechanism::LOOT;
  emit w.core->refreshTriggered();
  CHECK(sort->isEnabled());
  CHECK(sort->toolTip() == "Sort the plugins using LOOT.");
}

// =============================================================================
// supporting MO2 Revamped: the Endorse button and menu

void endorsing()
{
  World w("endorsing");
  auto& nexus = NexusInterface::instance();
  forgetListing();
  nexus.user               = APIUserAccount();
  nexus.access.isValidated = true;
  s_endorseRequest         = -1;
  w.settings->nexus().setEndorsementIntegration(true);
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  MainWindow& win = w.open();
  win.show();
  QTest::qWait(60);
  auto* menuAction = act(win, "actionEndorseMO");
  auto* bar        = win.*member(m_endorseBarActionMember{});
  CHECK(bar != nullptr);
  auto* endorse = child<QAction>(win, "revampedEndorseAction");
  auto* second  = child<QAction>(win, "revampedWontEndorseAction");
  auto* menu    = menuAction->menu();
  const auto state = [&] { return w.settings->nexus().endorsementState(); };
  CHECK(menuAction->isVisible() && bar->isVisible());
  CHECK(second->text() == "Won't Endorse");
  // each press on its own, past the double click's moment
  const auto trigger = [&](QAction* a) {
    s_lastEndorsePress.invalidate();
    mw::calls.clear();
    MessageDialog::shown.clear();
    a->trigger();
  };
  const QString asked =
      QString("nexus endorse site %1 1.1.0-test ").arg(MO2R_NEXUS_MOD_ID);
  const auto answer = [&](const QVariantMap& result, int modID = MO2R_NEXUS_MOD_ID,
                          const char* domain = "site") {
    emit nexus.nxmEndorsementToggled(domain, modID, QVariant(), result, s_endorseRequest);
  };

  // cancelled: nothing sent
  {
    Dialogs d({press("Cancel")});
    trigger(endorse);
    CHECK(d.done() && d.saw("Support MO2 Revamped"));
    CHECK(mw::count("nexus endorse") == 0);
  }
  // a double click asks once
  {
    Dialogs d;
    mw::calls.clear();
    endorse->trigger();
    second->trigger();
    QTest::qWait(60);
    CHECK(d.extra == 0);
    CHECK(mw::count("nexus endorse") == 0);
  }
  // endorsed: the buttons wait for the answer
  {
    Dialogs d({press("Endorse")});
    trigger(endorse);
    CHECK(d.done());
  }
  CHECK(mw::called(asked + "1"));
  CHECK(!menu->isEnabled() && !bar->isEnabled());
  {
    Dialogs d;
    trigger(endorse);
    trigger(second);
    QTest::qWait(60);
    CHECK(d.extra == 0 && mw::count("nexus endorse") == 0);
  }
  // another mod's endorsement, on any page, isn't MO2 Revamped's
  const int waiting = s_endorseRequest;
  answer({{"status", "Endorsed"}}, MO2R_NEXUS_MOD_ID + 1);
  answer({{"status", "Endorsed"}}, MO2R_NEXUS_MOD_ID, "fallout4");
  CHECK(s_endorseRequest == waiting);
  CHECK(state() == EndorsementState::NoDecision);
  {
    Dialogs d({press("OK")});
    kit::logLines().clear();
    answer({{"status", "Endorsed"}}, MO2R_NEXUS_MOD_ID, "SITE");
    CHECK(d.done() && d.saw("Thank you for your endorsement!"));
    CHECK(!kit::logHas("failed to disconnect"));
  }
  CHECK(state() == EndorsementState::Accepted);
  CHECK(menu->isEnabled() && !bar->isVisible());
  CHECK(second->text() == "Withdraw endorsement");
  CHECK(menuAction->toolTip() == "Thank you for endorsing MO2 Revamped! :)");
  // the answer's slot is gone until the next press
  MessageDialog::shown.clear();
  emit nexus.nxmEndorsementToggled("site", MO2R_NEXUS_MOD_ID, QVariant(),
                                   QVariantMap{{"status", "Abstained"}}, 0);
  CHECK(state() == EndorsementState::Accepted);

  // endorsing again: only said
  trigger(endorse);
  CHECK(MessageDialog::shown ==
        QStringList({"You've already endorsed MO2 Revamped. Thank you!"}));
  CHECK(mw::count("nexus endorse") == 0);

  // taken back
  {
    Dialogs d({press("Cancel")});
    trigger(second);
    CHECK(d.done() && d.saw("Withdraw your endorsement"));
    CHECK(mw::count("nexus endorse") == 0);
  }
  {
    Dialogs d({press("Withdraw")});
    trigger(second);
    CHECK(d.done());
  }
  CHECK(mw::called(asked + "0"));
  MessageDialog::shown.clear();
  answer({{"status", "Abstained"}});
  CHECK(MessageDialog::shown ==
        QStringList({"Your endorsement of MO2 Revamped was withdrawn."}));
  CHECK(state() == EndorsementState::Refused);
  CHECK(second->text() == "Won't Endorse");
  CHECK(menuAction->statusTip() ==
        "You chose not to endorse MO2 Revamped on Nexus Mods.");
  trigger(second);
  CHECK(MessageDialog::shown.value(0).startsWith(
      "You already chose not to endorse MO2 Revamped."));
  CHECK(mw::count("nexus endorse") == 0);

  // not decided: "won't endorse" is recorded, with no further notice
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  {
    Dialogs d({press("Won't Endorse")});
    trigger(second);
    CHECK(d.done() && d.saw("Don't endorse MO2 Revamped"));
  }
  CHECK(mw::called(asked + "0"));
  MessageDialog::shown.clear();
  kit::logLines().clear();
  answer({{"status", "Abstained"}});
  CHECK(MessageDialog::shown.isEmpty());
  CHECK(kit::logHas("will not be endorsed"));
  CHECK(state() == EndorsementState::Refused);

  // endorsed after all; Nexus says it already was
  {
    Dialogs d({press("Endorse")});
    trigger(endorse);
    CHECK(d.done());
  }
  {
    Dialogs d;
    MessageDialog::shown.clear();
    answer({{"status", "Endorsed"}, {"message", "ALREADY_ENDORSED"}});
    QTest::qWait(40);
    CHECK(d.extra == 0);
    CHECK(MessageDialog::shown ==
          QStringList({"You've already endorsed MO2 Revamped. Thank you!"}));
  }
  CHECK(state() == EndorsementState::Accepted);

  // answers that say nothing usable leave the decision alone
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  for (const QVariantMap& bad : {QVariantMap{}, QVariantMap{{"status", "Perhaps"}}}) {
    {
      Dialogs d({press("Endorse")});
      trigger(endorse);
      CHECK(d.done());
    }
    kit::logLines().clear();
    answer(bad);
    CHECK(kit::logHas(bad.isEmpty() ? "endorsement response has no status"
                                    : "bad status 'Perhaps'"));
    CHECK(s_endorseRequest == -1);
    CHECK(menu->isEnabled());
    CHECK(state() == EndorsementState::NoDecision);
  }
  // an answer that came without its sender: there is nothing to disconnect
  kit::logLines().clear();
  CHECK(QMetaObject::invokeMethod(
      &win, "nxmEndorsementToggled", Qt::DirectConnection, Q_ARG(QString, "site"),
      Q_ARG(int, MO2R_NEXUS_MOD_ID), Q_ARG(QVariant, QVariant()),
      Q_ARG(QVariant, QVariant(QVariantMap{{"status", "Abstained"}})), Q_ARG(int, 0)));
  CHECK(kit::logHas("failed to disconnect endorsement slot"));

  // not signed in
  nexus.access.isValidated = false;
  trigger(endorse);
  CHECK(MessageDialog::shown == QStringList({"known problem UNAUTHORIZED"}));
  CHECK(mw::count("nexus endorse") == 0);
  nexus.access.isValidated = true;
  // the account that uploaded the page: no button, and the menu entry goes
  nexus.user = account("5", "Author");
  rememberListingOwner("5", true);
  trigger(endorse);
  CHECK(MessageDialog::shown == QStringList({"known problem IS_OWN_MOD"}));
  CHECK(mw::count("nexus endorse") == 0);
  emit nexus.access.credentialsReceived(nexus.user);
  CHECK(!menuAction->isVisible() && !bar->isVisible());
  forgetListing();
  nexus.user = APIUserAccount();
  // the endorsement integration off: nothing to see
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  emit nexus.access.credentialsReceived(APIUserAccount());
  CHECK(menuAction->isVisible() && bar->isVisible());
  w.settings->nexus().setEndorsementIntegration(false);
  emit nexus.access.credentialsReceived(APIUserAccount());
  CHECK(!menuAction->isVisible() && !bar->isVisible());
  w.settings->nexus().setEndorsementIntegration(true);
  nexus.access.isValidated = false;
  s_endorseRequest         = -1;
}

// =============================================================================
// the account's endorsements

void nexusEndorsements()
{
  World w("nexusendorsements");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  // one of the games it takes mods from has no plugin
  w.game.m_valid = {"NotLoaded"};
  nexusMod(w, "Liked", "Fallout4", 10);
  nexusMod(w, "Never", "Fallout4", 11);
  nexusMod(w, "Undecided", "Fallout4", 12, "endorsed=1\n");
  nexusMod(w, "Unlisted", "Fallout4", 13);
  readMods(w);
  w.settings->nexus().setEndorsementIntegration(true);
  w.settings->nexus().setEndorsementState(EndorsementState::Accepted);
  MainWindow& win  = w.open();
  const auto state = [&] { return w.settings->nexus().endorsementState(); };
  const auto before = mod("Unlisted")->endorsedState();

  // no word about MO2 Revamped: not decided
  endorsementsAnswer(win, {endorsement("fallout4", 10, "Endorsed"),
                           endorsement("fallout4", 11, "Abstained"),
                           endorsement("fallout4", 12, "Undecided"),
                           endorsement("skyrim", 13, "Endorsed")});
  CHECK(state() == EndorsementState::NoDecision);
  CHECK(mod("Liked")->endorsedState() == MOBase::EndorsedState::ENDORSED_TRUE);
  CHECK(mod("Never")->endorsedState() == MOBase::EndorsedState::ENDORSED_NEVER);
  CHECK(mod("Undecided")->endorsedState() == MOBase::EndorsedState::ENDORSED_FALSE);
  CHECK(mod("Unlisted")->endorsedState() == before);
  // the old page's decision counts; the Modding Tools page's decides over it
  const QVariantMap old =
      endorsement(MO2R_NEXUS_OLD_DOMAIN, MO2R_NEXUS_OLD_MOD_ID, "Abstained");
  endorsementsAnswer(win, {old});
  CHECK(state() == EndorsementState::Refused);
  endorsementsAnswer(
      win, {old, endorsement(MO2R_NEXUS_DOMAIN, MO2R_NEXUS_MOD_ID, "Endorsed")});
  CHECK(state() == EndorsementState::Accepted);
  // with the integration off the setting stays
  w.settings->nexus().setEndorsementIntegration(false);
  endorsementsAnswer(win, {old});
  CHECK(state() == EndorsementState::Accepted);
  w.settings->nexus().setEndorsementIntegration(true);
}

// =============================================================================
// the check for mod updates

void nexusUpdateInfo()
{
  World w("nexusupdateinfo");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  const auto other   = otherGame(w, "Oblivion", "oblivion");
  const QString recent =
      QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate);
  nexusMod(w, "Stale", "Fallout4", 20, "lastNexusUpdate=" + daysAgo(10) + "\n");
  nexusMod(w, "Fresh", "Fallout4", 21, "lastNexusUpdate=" + recent + "\n");
  readMods(w);
  MainWindow& win = w.open();
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  const auto listed = [&](int modID) {
    return QVariantMap{{"mod_id", modID}, {"latest_file_update", now}};
  };
  const auto waitLog = [](const char* text) {
    waitFor([&] { return kit::logHas(text, false); }, 3000);
    return kit::logHas(text, false);
  };

  // a mod with a newer file is asked about
  mw::calls.clear();
  updateInfoAnswer(win, "fallout4", {listed(20)});
  CHECK(mw::called("modlist invalidate"));
  waitFor([] { return mw::count("nexus updates") > 0; }, 3000);
  CHECK(mw::count("nexus updates") == 1);
  CHECK(mw::called("nexus updates fallout4 20"));
  // only mods looked at a moment ago
  kit::logLines().clear();
  mw::calls.clear();
  updateInfoAnswer(win, "fallout4", {listed(21)});
  CHECK(waitLog("All of your mods have been checked recently."));
  CHECK(mw::count("nexus updates") == 0);
  // nothing listed
  kit::logLines().clear();
  updateInfoAnswer(win, "fallout4", {});
  CHECK(waitLog("None of your Fallout4 mods appear to have had recent file updates."));
  CHECK(mw::count("nexus updates") == 0);
  // a domain no plugin has: no mod of anyone's
  kit::logLines().clear();
  mw::calls.clear();
  updateInfoAnswer(win, "unknown", {listed(20)});
  CHECK(waitLog("mods appear to have had recent file updates."));
  CHECK(mw::count("nexus updates") == 0);
}

// a mod's files, as Nexus lists them
void nexusUpdatedFiles()
{
  World w("nexusfiles");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  const auto other   = otherGame(w, "Oblivion", "oblivion");
  const auto installed = [&](const QString& name, int modID, const QString& archive) {
    nexusMod(w, name, "Fallout4", modID,
             archive.isEmpty()
                 ? QString("version=1.0\n")
                 : QString("version=1.0\ninstallationFile=%1\n").arg(archive));
  };
  installed("No file", 30, {});
  installed("Main", 31, "C:/downloads/Main-1.7z");
  installed("Optional", 32, "opt.7z");
  installed("Misc", 33, "misc.7z");
  installed("Gone", 34, "gone.7z");
  installed("Chain", 35, "chain1.7z");
  installed("Dead end", 36, "dead1.7z");
  installed("Archived", 37, "arch.7z");
  nexusMod(w, "Other source", "Fallout4", 32,
           "repository=Other\nversion=1.0\ninstallationFile=opt.7z\n");
  readMods(w);
  MainWindow& win = w.open();
  const auto info = [](int id) { return QString("nexus mod info Fallout4 %1").arg(id); };
  const auto version = [](const char* name) {
    return mod(name)->newestVersion().canonicalString();
  };
  const auto status = [](const char* name) { return mod(name)->getNexusFileStatus(); };
  using Nexus       = NexusInterface;

  // installed from no file: only the mod's own version tells
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 30, {file("a.7z", 1, Nexus::MAIN, "2.0")});
  CHECK(mw::called(info(30)));
  CHECK(mw::called("modlist invalidate"));
  // the main file, still current: its version, and the mod's page is asked
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 31, {file("main-1.7z", 2, Nexus::MAIN, "1.5")});
  CHECK(version("Main") == VersionInfo("1.5").canonicalString());
  CHECK(status("Main") == Nexus::MAIN);
  CHECK(mod("Main")->getLastNexusUpdate().secsTo(QDateTime::currentDateTimeUtc()) < 30);
  CHECK(mw::called(info(31)));
  // optional and miscellaneous files keep to themselves
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 32, {file("opt.7z", 3, Nexus::OPTIONAL_FILE, "1.1")});
  updatesAnswer(win, "fallout4", 33, {file("misc.7z", 4, Nexus::MISCELLANEOUS, "1.2")});
  CHECK(status("Optional") == Nexus::OPTIONAL_FILE);
  CHECK(status("Misc") == Nexus::MISCELLANEOUS);
  CHECK(version("Optional") == VersionInfo("1.1").canonicalString());
  CHECK(mw::count("nexus mod info") == 0);
  // A manual check repairs missing metadata once, without using the
  // optional file status (3) as its category or adopting the page version.
  const auto manual = QStringLiteral("manualUpdateCheck");
  const auto metadata = QStringLiteral("missingModCategory");
  updatesAnswer(win, "fallout4", 32, {file("opt.7z", 3, Nexus::OPTIONAL_FILE, "1.1")},
                {}, manual);
  CHECK(mw::called(info(32)));
  modInfoAnswer(win, "fallout4", 32, {{"category_id", 42}, {"version", "9.0"}}, metadata);
  CHECK(mod("Optional")->getNexusCategory() == 42);
  CHECK(version("Optional") == VersionInfo("1.1").canonicalString());
  CHECK(mod("Other source")->getNexusCategory() <= 0);
  CHECK(version("Other source") != VersionInfo("1.1").canonicalString());
  CHECK(status("Other source") != Nexus::OPTIONAL_FILE);
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 32, {file("opt.7z", 3, Nexus::OPTIONAL_FILE, "1.1")},
                {}, manual);
  CHECK(mw::count("nexus mod info") == 0);
  // not listed at all: hidden as archived
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 34, {file("other.7z", 5, Nexus::MAIN, "9.0")});
  CHECK(status("Gone") == Nexus::ARCHIVED_HIDDEN);
  CHECK(version("Gone") != VersionInfo("9.0").canonicalString());
  CHECK(mw::called(info(34)));
  // replaced twice: the newest file that is still there
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 35,
                {file("chain1.7z", 10, Nexus::OLD_VERSION, "1.0"),
                 file("chain2.7z", 11, Nexus::REMOVED, "2.0"),
                 file("chain3.7z", 12, Nexus::MAIN, "3.0")},
                {replaced("other.7z", 90, 91), replaced("Chain1.7z", 10, 11),
                 replaced("chain2.7z", 11, 12)});
  CHECK(status("Chain") == Nexus::OLD_VERSION);
  CHECK(version("Chain") == VersionInfo("3.0").canonicalString());
  CHECK(mw::count("nexus mod info") == 0);
  modInfoAnswer(win, "fallout4", 35, {{"category_id", 42}, {"version", "9.0"}}, metadata);
  CHECK(version("Chain") == VersionInfo("3.0").canonicalString());
  CHECK(mod("Chain")->getNexusCategory() == 42);
  modInfoAnswer(win, "fallout4", 35, {{"category_id", 0}});
  CHECK(mod("Chain")->getNexusCategory() == 42);
  // replaced by files that are gone too: the mod's page is asked
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 36,
                {file("dead1.7z", 20, Nexus::OLD_VERSION, "1.0"),
                 file("dead2.7z", 21, Nexus::ARCHIVED, "2.0"),
                 file("dead3.7z", 22, Nexus::OLD_VERSION, "3.0")},
                {replaced("dead1.7z", 20, 21), replaced("dead2.7z", 21, 22),
                 replaced("dead3.7z", 22, 23)});
  CHECK(version("Dead end") != VersionInfo("3.0").canonicalString());
  CHECK(version("Dead end") != VersionInfo("2.0").canonicalString());
  CHECK(mw::called(info(36)));
  // archived, with nothing in its place
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 37, {file("arch.7z", 30, Nexus::ARCHIVED, "4.0")});
  CHECK(status("Archived") == Nexus::ARCHIVED);
  CHECK(version("Archived") != VersionInfo("4.0").canonicalString());
  CHECK(mw::called(info(37)));
}

void nexusModInfo()
{
  World w("nexusmodinfo");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  const auto other   = otherGame(w, "Oblivion", "oblivion");
  nexusMod(w, "Main", "Fallout4", 40, "version=1.0\n");
  nexusMod(w, "Optional", "Fallout4", 40, "version=1.0\nnexusFileStatus=3\n");
  nexusMod(w, "Misc", "Fallout4", 40, "version=1.0\nnexusFileStatus=5\n");
  nexusMod(w, "Never", "Fallout4", 40, "version=1.0\n");
  nexusMod(w, "Elsewhere", "Fallout4", 40, "version=1.0\nrepository=Other\n");
  readMods(w);
  mod("Never")->setNeverEndorse();
  MainWindow& win = w.open();
  const auto answer = [&](const QString& version, const char* endorsed) {
    QVariantMap result{{"version", version},
                       {"description", "About it"},
                       {"category_id", 7},
                       {"updated_timestamp", 1700000000}};
    if (endorsed != nullptr) {
      result["endorsement"] = QVariantMap{{"endorse_status", endorsed}};
    }
    mw::calls.clear();
    modInfoAnswer(win, "fallout4", 40, result);
  };
  using MOBase::EndorsedState;
  answer("2.0", "Endorsed");
  CHECK(mod("Main")->newestVersion().canonicalString() ==
        VersionInfo("2.0").canonicalString());
  CHECK(mod("Optional")->newestVersion().canonicalString() !=
        VersionInfo("2.0").canonicalString());
  CHECK(mod("Misc")->newestVersion().canonicalString() !=
        VersionInfo("2.0").canonicalString());
  for (const char* name : {"Main", "Optional", "Misc", "Never"}) {
    CHECK(mod(name)->getNexusDescription() == "About it");
    CHECK(mod(name)->getNexusCategory() == 7);
    CHECK(mod(name)->getNexusLastModified().toSecsSinceEpoch() == 1700000000);
    CHECK(mod(name)->getLastNexusQuery().secsTo(QDateTime::currentDateTimeUtc()) < 30);
    CHECK(mod(name)->getLastNexusUpdate().secsTo(QDateTime::currentDateTimeUtc()) < 30);
  }
  CHECK(mod("Main")->endorsedState() == EndorsedState::ENDORSED_TRUE);
  CHECK(mod("Never")->endorsedState() == EndorsedState::ENDORSED_NEVER);
  CHECK(mw::count("modlist change") == 4);
  CHECK(mw::called("modlist invalidate"));
  CHECK(mod("Elsewhere")->getNexusCategory() <= 0);
  CHECK(mod("Elsewhere")->getNexusDescription() != "About it");
  // Returned IDs and category numbers must belong to this response.
  modInfoAnswer(win, "fallout4", 40, {{"mod_id", 41}, {"category_id", 42}});
  CHECK(mod("Main")->getNexusCategory() == 7);
  modInfoAnswer(win, "fallout4", 40, {{"category_id", 42.8}});
  CHECK(mod("Main")->getNexusCategory() == 7);
  modInfoAnswer(win, "fallout4", 40, {{"category_id", true}});
  CHECK(mod("Main")->getNexusCategory() == 7);
  answer("", "Undecided");
  CHECK(mod("Main")->endorsedState() == EndorsedState::ENDORSED_FALSE);
  CHECK(!mw::called("modlist invalidate"));
  answer("", nullptr);
  CHECK(mod("Main")->endorsedState() == EndorsedState::ENDORSED_FALSE);
  answer("", "Abstained");
  CHECK(mod("Main")->endorsedState() == EndorsedState::ENDORSED_NEVER);
  // a domain no plugin has
  mw::calls.clear();
  modInfoAnswer(win, "unknown", 40, {{"version", "9.0"}});
  CHECK(mw::count("modlist change") == 0);
}

void nexusTracked()
{
  World w("nexustracked");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  nexusMod(w, "Tracked", "Fallout4", 50);
  nexusMod(w, "Dropped", "Fallout4", 51, "tracked=true\n");
  nexusMod(w, "Own", "Fallout4", 0, "tracked=true\n");
  readMods(w);
  MainWindow& win = w.open();
  trackedAnswer(win, {trackedMod("fallout4", 50), trackedMod("skyrim", 51)});
  CHECK(mod("Tracked")->trackedState() == MOBase::TrackedState::TRACKED_TRUE);
  CHECK(mod("Dropped")->trackedState() == MOBase::TrackedState::TRACKED_FALSE);
  // without a Nexus page: left as it is
  CHECK(mod("Own")->trackedState() == MOBase::TrackedState::TRACKED_TRUE);
  const auto saved = [&](const char* name) {
    return QSettings(w.instance + "/mods/" + name + "/meta.ini", QSettings::IniFormat)
        .value("tracked")
        .toBool();
  };
  CHECK(saved("Tracked") && !saved("Dropped"));
}

// the download servers Nexus offers
void nexusServers()
{
  World w("nexusservers");
  MainWindow& win   = w.open();
  const auto answer = [&](const QVariantList& list) {
    CHECK(QMetaObject::invokeMethod(&win, "nxmDownloadURLs", Qt::DirectConnection,
                                    Q_ARG(QString, "skyrimspecialedition"), Q_ARG(int, 1),
                                    Q_ARG(int, 2), Q_ARG(QVariant, QVariant()),
                                    Q_ARG(QVariant, QVariant(list)), Q_ARG(int, 3)));
  };
  const auto server = [](const char* shortName, const char* name) {
    return QVariantMap{{"short_name", shortName}, {"name", name}};
  };
  answer({server("Nexus CDN", "Nexus Global Content Delivery Network"),
          server("Paris", "Paris (Premium)")});
  const auto find = [&](const char* name) -> std::optional<ServerInfo> {
    for (const auto& s : w.settings->network().servers()) {
      if (s.name() == name) {
        return s;
      }
    }
    return std::nullopt;
  };
  CHECK(w.settings->network().servers().size() == 2);
  CHECK(find("Nexus CDN") && find("Nexus CDN")->preferred() == 1 &&
        !find("Nexus CDN")->isPremium());
  CHECK(find("Paris") && find("Paris")->preferred() == 0 && find("Paris")->isPremium());
  CHECK(find("Paris") && find("Paris")->lastSeen() == QDate::currentDate());
  // known ones are brought up to date, not added again
  answer({server("Paris", "Paris"), server("London", "London")});
  CHECK(w.settings->network().servers().size() == 3);
  CHECK(find("Paris") && !find("Paris")->isPremium());
  CHECK(find("Nexus CDN") && find("Nexus CDN")->preferred() == 1);
}

#include "oldcategories_fixture.h"

void autoNexusCategories()
{
  auto& nexus   = NexusInterface::instance();
  auto& factory = CategoryFactory::instance();
  const QString local = CategoryFactory::categoriesFilePath();
  const QString links = CategoryFactory::nexusMappingFilePath();
  const QString game  = "skyrimspecialedition";
  const QVariantList answer{category("Skyrim Special Edition", 1),
                            category("User Interface", 42), category("Bug Fixes", 97)};
  const auto reset = [&] {
    QFile::remove(local);
    QFile::remove(links);
    factory.loadCategories();
  };
  reset();
  {
    World w("offline-ngio");
    nexus.access.isValidated = false;
    w.settings->network().setOfflineMode(true);
    w.settings->setFirstStart(true);
    factory.loadCategories(game);
    nexusMod(w, "NGIO NG 2.4.0 Beta 8", "SkyrimSE", 42161,
             "nexusCategory=95\ncategory=0\n");
    nexusMod(w, "Manual UI", "SkyrimSE", 123, "nexusCategory=95\ncategory=\"42,\"\n");
    readMods(w);
    MainWindow& win = w.open();
    win.show();
    waitFor([&] { return !w.settings->firstStart(); });
    CHECK(mw::count("nexus game info ") == 0);
    CHECK(factory.numCategories() == 49);
    CHECK(factory.getCategoryNameByID(95) == "Bug Fixes");
    CHECK(mod("NGIO NG 2.4.0 Beta 8")->primaryCategory() == 95);
    CHECK(mod("Manual UI")->primaryCategory() == 42);
    CHECK(kit::read(w.instance + "/mods/NGIO NG 2.4.0 Beta 8/meta.ini")
              .contains("category=\"95,\""));
    CHECK(!QFileInfo::exists(local) && !QFileInfo::exists(links));
  }
  reset();
  // The automatic save that retires the old template must not cancel the
  // first refresh, even if the account validates after the window opens.
  for (const bool connected : {true, false}) {
    World w(connected ? "migrate-connected" : "migrate-then-connect");
    kit::write(local, oldTemplate);
    kit::write(links, "-1|Bug Fixes|95\n-1|User Interface|42\n");
    factory.loadCategories(game);
    nexus.access.isValidated = connected;
    nexusMod(w, "Migrated", "SkyrimSE", 42161, "nexusCategory=95\ncategory=0\n");
    nexusMod(w, "Previous", "SkyrimSE", 7, "nexusCategory=95\ncategory=\"17,\"\n");
    readMods(w);
    MainWindow& win = w.open();
    QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
    win.show();
    waitFor([&] { return saved.count() == 1; });
    CHECK(saved.count() == 1 && factory.getCategoryID("Bug Fixes") == 24);
    CHECK(mod("Migrated")->primaryCategory() == 24);
    CHECK(mod("Previous")->primaryCategory() == 17);
    CHECK(mw::count("nexus game info ") == int(connected));
    nexus.access.isValidated = true;
    emit nexus.access.credentialsReceived(APIUserAccount());
    emit nexus.access.credentialsReceived(APIUserAccount());
    QTest::qWait(50);
    CHECK(mw::count("nexus game info ") == 1);
    if (mw::count("nexus game info ") == 1) {
      gameInfoAnswer(win, game, {category("New since snapshot", 137)},
                     nexus.nextRequest - 1);
      CHECK(factory.getCategoryID("New since snapshot") == 137 && saved.count() == 2);
      CHECK(factory.getCategoryID(factory.resolveNexusID(95)) == 24);
      CHECK(mod("Previous")->primaryCategory() == 17);
    }
    reset();
  }
  // An explicit empty list makes this independent of bundled game data.
  kit::write(local, "");
  nexus.access.isValidated = true;
  {
    World w("automatic-categories");
    const auto other = otherGame(w, "Fallout4", "fallout4");
    nexusMod(w, "Waiting", "SkyrimSE", 31, "nexusCategory=42\ncategory=0\n");
    nexusMod(w, "Cleared", "SkyrimSE", 32, "nexusCategory=42\ncategory=\"-1,\"\n");
    nexusMod(w, "Other source", "SkyrimSE", 33, "nexusCategory=42\nrepository=Other\n");
    nexusMod(w, "Other game", "Fallout4", 34, "nexusCategory=42\n");
    nexusMod(w, "Later", "SkyrimSE", 35);
    readMods(w);
    MainWindow& win = w.open();
    QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
    win.show();
    waitFor([] { return mw::count("nexus game info ") == 1; });
    const int request = nexus.nextRequest - 1;
    gameInfoAnswer(win, game, answer, request + 5);
    CHECK(saved.count() == 0 && factory.numCategories() == 1);
    gameInfoAnswer(win, game, answer, request);
    CHECK(saved.count() == 1 && factory.numCategories() == 3);
    CHECK(factory.getCategoryID("User Interface") == 42);
    CHECK(factory.getCategoryID("Bug Fixes") == 97);
    CHECK(mod("Waiting")->primaryCategory() == 42);
    CHECK(kit::read(w.instance + "/mods/Waiting/meta.ini").contains("category=\"42,\""));
    for (const char* name : {"Cleared", "Other source", "Other game", "Later"}) {
      CHECK(mod(name)->getCategories().empty());
    }

    mw::calls.clear();
    modInfoAnswer(win, game, 35, {{"category_id", 97}}, "missingModCategory");
    CHECK(mod("Later")->primaryCategory() == 97);
    CHECK(kit::read(w.instance + "/mods/Later/meta.ini").contains("category=\"97,\""));
    CHECK(mw::count("modlist change") == 1);
    modInfoAnswer(win, game, 35, {{"category_id", 42}}, "missingModCategory");
    CHECK(mw::count("modlist change") == 1 && mod("Later")->primaryCategory() == 97);
    gameInfoAnswer(win, game, {category("Stale", 137)}, request);
    emit nexus.access.credentialsReceived(APIUserAccount());
    QTest::qWait(30);
    CHECK(mw::count("nexus game info ") == 0 && saved.count() == 1);
  }
  // The saved catalogue is useful without a connection. Disabled mappings
  // still leave pending mods untouched even if the catalogue exists.
  for (const bool enabled : {false, true}) {
    World w(enabled ? "cached-categories" : "disabled-categories");
    w.settings->network().setOfflineMode(true);
    w.settings->nexus().setCategoryMappings(enabled);
    nexusMod(w, "Cached", "SkyrimSE", 31, "nexusCategory=42\n");
    readMods(w);
    MainWindow& win = w.open();
    QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
    win.show();
    QTest::qWait(50);
    CHECK(mw::count("nexus game info ") == 0 && saved.count() == 0);
    CHECK(mod("Cached")->primaryCategory() == (enabled ? 42 : -1));
  }
  // A stale or unsuccessful background response cannot update the catalogue
  // or open a message box, including while editing a private draft.
  const auto beforeLocal = kit::read(local);
  const auto beforeLinks = kit::read(links);
  for (const QString& mode : {"disabled", "offline", "editor", "empty", "failure",
                               "wrong-game", "locked"}) {
    World w("category-reply-" + mode);
    MainWindow& win = w.open();
    QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
    win.show();
    waitFor([] { return mw::count("nexus game info ") == 1; });
    CHECK(mw::count("nexus game info ") == 1);
    const int request = nexus.nextRequest - 1;
    MessageDialog::shown.clear();
    const QVariantList update{category("Later", 137)};
    if (mode == "editor") {
      CategoriesDialog draft;
      factory.refreshNexusCategories(&draft);
      gameInfoAnswer(win, game, update, request);
    } else if (mode == "failure") {
      failure(win, request, 403, "known problem FORBIDDEN", game);
    } else if (mode == "locked") {
      Held held(links);
      gameInfoAnswer(win, game, update, request);
    } else {
      w.settings->network().setOfflineMode(mode == "offline");
      w.settings->nexus().setCategoryMappings(mode != "disabled");
      gameInfoAnswer(win, mode == "wrong-game" ? "fallout4" : game,
                     mode == "empty" ? QVariantList{} : update, request);
    }
    gameInfoAnswer(win, game, update, request);
    CHECK(!factory.categoryExists(137) && saved.count() == 0);
    CHECK(MessageDialog::shown.isEmpty());
    CHECK(kit::read(local) == beforeLocal && kit::read(links) == beforeLinks);
  }
  reset();
  {
    World w("migrating-categories");
    kit::write(local, "1|Animations|0\n52|Poses|1\n5|Clothing|0\n42|Backpacks|5\n"
                      "17|UI|0\n24|Bugfixes|0\n");
    factory.loadCategories();
    nexusMod(w, "Old_backup", "SkyrimSE", 45, "category=\"52,\"\n");
    nexusMod(w, "Manual", "SkyrimSE", 46);
    readMods(w);
    MainWindow& win = w.open();
    win.show();
    waitFor([] { return mw::count("nexus game info ") == 1; });
    // The local choice happens after the request but before its reply.
    mod("Manual")->setCategory(42, true);
    gameInfoAnswer(win, game, answer, nexus.nextRequest - 1);
    CHECK(mod("Old_backup")->isBackup() && mod("Old_backup")->primaryCategory() == 52);
    CHECK(factory.categoryExists(52) && factory.categoryExists(1));
    CHECK(mod("Manual")->primaryCategory() == 42);
    CHECK(factory.getCategoryID("Backpacks") == 42 && factory.categoryExists(5));
    CHECK(factory.getCategoryID("User Interface") == 17);
    CHECK(factory.getCategoryID("Bug Fixes") == 24);
    CHECK(factory.getCategoryID(factory.resolveNexusID(42)) == 17);
  }
  nexus.access.isValidated = false;
  reset();
}

// An explicit import into an existing instance.
void nexusCategoryImport()
{
  World w("nexusimport");
  auto& nexus        = NexusInterface::instance();
  auto& factory      = CategoryFactory::instance();
  const QString data = qApp->property("dataPath").toString();
  kit::write(data + "/categories.dat", "5|Mine|0\n17|UI|0\n29|Nested|5\n");
  kit::write(data + "/nexuscatmap.dat", "29|Manual|77\n5|Earlier|78\n");
  factory.loadCategories();
  nexusMod(w, "Existing", "SkyrimSE", 64532, "category=\"29,5,\"\n");
  readMods(w);
  MainWindow& win = w.open();
  CHECK(mod("Existing")->primaryCategory() == 29);
  const QVariantList answer = {category("Skyrim Special Edition", 1),
                               category("Root", 0), category("Armour", 54),
                               category("Weapons", 55), category(" Weapons ", 55),
                               category("User Interface", 42), category("Custom", 77),
                               category("Different", 811), category("Conflict", 811)};
  const auto names = [&] {
    QStringList list;
    for (unsigned int i = 0; i < factory.numCategories(); ++i) {
      list << factory.getCategoryName(i);
    }
    list.sort();
    return list;
  };
  const QStringList mine = names();
  QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
  // nothing was asked: an answer is someone else's
  gameInfoAnswer(win, "skyrimspecialedition", answer, -1);
  CHECK(names() == mine);
  // Both files read correctly at startup. A lock imposed before the reply
  // can still prevent the first write or the second replacement.
  const QString localFile = data + "/categories.dat";
  const QString mapFile   = data + "/nexuscatmap.dat";
  const auto localBefore  = kit::read(localFile);
  const auto mapBefore    = kit::read(mapFile);
  for (const auto& path : {localFile, mapFile}) {
    importFromNexus(win);
    const int blocked = nexus.nextRequest - 1;
    mw::calls.clear();
    {
      Held held(path);
      Dialogs d({[&](QDialog* dlg) {
        // The modal error itself processes events, including timers which
        // can save mod metadata. Only the original list may be visible.
        CHECK(names() == mine && factory.resolveNexusID(42) == 0);
        CHECK(factory.getCategoryID(factory.resolveNexusID(77)) == 29);
        CHECK(mod("Existing")->primaryCategory() == 29);
        dlg->accept();
      }});
      gameInfoAnswer(win, "skyrimspecialedition", answer, blocked);
      CHECK(d.done() && d.extra == 0 && d.saw("Failed to save"));
    }
    CHECK(saved.count() == 0 && !mw::called("modlist filters"));
    CHECK(mw::count("modlist change") == 0);
    CHECK(names() == mine && factory.resolveNexusID(42) == 0);
    CHECK(factory.getCategoryID(factory.resolveNexusID(77)) == 29);
    CHECK(factory.getCategoryID(factory.resolveNexusID(78)) == 5);
    CHECK(mod("Existing")->getCategories() == std::set<int>({5, 29}));
    CHECK(mod("Existing")->primaryCategory() == 29);
    CHECK(kit::read(localFile) == localBefore && kit::read(mapFile) == mapBefore);
    // The failure consumes the reply. A retry needs a new request.
    gameInfoAnswer(win, "skyrimspecialedition", answer, blocked);
    CHECK(saved.count() == 0 && names() == mine);
  }
  importFromNexus(win);
  const int request = nexus.nextRequest - 1;
  gameInfoAnswer(win, "skyrimspecialedition", answer, request + 100);
  CHECK(names() == mine);
  CHECK(saved.count() == 0);
  mw::calls.clear();
  gameInfoAnswer(win, "skyrimspecialedition", answer, request);
  const QStringList imported{"Armour", "Mine", "Nested", "None", "User Interface",
                             "Weapons"};
  CHECK(saved.count() == 1);
  CHECK(mw::count("modlist filters") == 1);
  CHECK(names() == imported);
  const auto linked = [&](int id) {
    return factory.getCategoryID(factory.resolveNexusID(id));
  };
  CHECK(linked(54) == factory.getCategoryID("Armour"));
  CHECK(linked(55) == factory.getCategoryID("Weapons"));
  CHECK(linked(42) == 17);
  CHECK(linked(77) == 29);
  CHECK(linked(78) == 5);
  CHECK(factory.resolveNexusID(811) == 0);
  CHECK(factory.isDescendantOf(29, 5));
  CHECK(mod("Existing")->getCategories() == std::set<int>({5, 29}));
  CHECK(mod("Existing")->primaryCategory() == 29);
  // answered once
  gameInfoAnswer(win, "skyrimspecialedition", {category("Later", 60)}, request);
  CHECK(saved.count() == 1);
  factory.loadCategories();
  CHECK(names() == imported);
  CHECK(linked(42) == 17 && linked(77) == 29 && linked(78) == 5);
  // A late reply to a failed request cannot change the instance.
  importFromNexus(win);
  const int failed = nexus.nextRequest - 1;
  failure(win, failed, 429, "Too Many Requests", "skyrimspecialedition");
  gameInfoAnswer(win, "skyrimspecialedition", {category("Later", 60)}, failed);
  CHECK(names() == imported && saved.count() == 1);
  // Neither can a reply for a different game.
  importFromNexus(win);
  gameInfoAnswer(win, "fallout4", {category("Other", 60)}, nexus.nextRequest - 1);
  CHECK(names() == imported && saved.count() == 1);
  QFile::remove(data + "/categories.dat");
  QFile::remove(data + "/nexuscatmap.dat");
  factory.loadCategories();
}

// =============================================================================
// requests Nexus refused or that failed

void nexusFailures()
{
  World w("nexusfailures");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  forgetListing();
  auto& nexus = NexusInterface::instance();
  nexus.user  = account("9", "Nine");
  w.settings->nexus().setEndorsementIntegration(true);
  MainWindow& win  = w.open();
  const auto state = [&] { return w.settings->nexus().endorsementState(); };
  const auto quiet = [&](int request, int code, const QString& text) {
    MessageDialog::shown.clear();
    kit::logLines().clear();
    failure(win, request, code, text);
    return MessageDialog::shown.isEmpty();
  };

  // who uploaded the page: said in the log only
  s_ownerCheckRequest = 501;
  CHECK(quiet(501, 500, "server error"));
  CHECK(kit::logHas("couldn't ask Nexus who uploaded"));
  CHECK(s_ownerCheckRequest == -1);

  // MO2 Revamped's own endorsement
  const auto refused = [&](int code, const QString& text) {
    w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
    s_endorseRequest = 502;
    MessageDialog::shown.clear();
    kit::logLines().clear();
    failure(win, 502, code, text, "site", MO2R_NEXUS_MOD_ID);
    CHECK(s_endorseRequest == -1);
    CHECK(kit::logHas("MO2 Revamped endorsement:"));
    return MessageDialog::shown;
  };
  CHECK(refused(401, "Error transferring x - server replied: Unauthorized") ==
        QStringList({"known problem UNAUTHORIZED"}));
  CHECK(refused(403, "known problem NOT_DOWNLOADED_MOD") ==
        QStringList({"known problem NOT_DOWNLOADED_MOD"}));
  CHECK(refused(403, "known problem ALREADY_ENDORSED") ==
        QStringList({"You've already endorsed MO2 Revamped. Thank you!"}));
  CHECK(state() == EndorsementState::Accepted);
  CHECK(refused(403, "known problem ALREADY_ABSTAINED")
            .value(0)
            .startsWith("You already chose not to endorse MO2 Revamped."));
  CHECK(state() == EndorsementState::Refused);
  CHECK(refused(500, "Error transferring https://x - server replied: Try later ") ==
        QStringList({"Nexus didn't accept the endorsement: Try later"}));
  CHECK(refused(0, "empty response") ==
        QStringList({"Nexus didn't accept the endorsement: empty response"}));
  CHECK(!ownsRevampedListing());
  CHECK(refused(403, "known problem IS_OWN_MOD") ==
        QStringList({"known problem IS_OWN_MOD"}));
  CHECK(ownsRevampedListing());
  forgetListing();
  nexus.user = APIUserAccount();

  // another mod's refusal that Nexus explains: its sentence alone
  MessageDialog::shown.clear();
  failure(win, 600, 403, "known problem TOO_SOON_AFTER_DOWNLOAD", "fallout4", 12);
  CHECK(MessageDialog::shown ==
        QStringList({"known problem TOO_SOON_AFTER_DOWNLOAD"}));
  // the request limit had its notice already
  CHECK(quiet(601, 429, "too many"));
  CHECK(kit::logHas("Error 429: Request to Nexus failed: too many"));
  // anything else is shown
  MessageDialog::shown.clear();
  failure(win, 602, 500, "broken");
  CHECK(MessageDialog::shown ==
        QStringList({"Error 500: Request to Nexus failed: broken"}));
}

// =============================================================================
// what the log says about dragging files into the window

void dragDropState()
{
  World w("dragstate");
  MainWindow& win  = w.open();
  const auto state = [&] { (win.*member(logDragDropStateMember{}))(); };
  const auto said  = [](const char* text) { return kit::logHas(text, false); };
  // run as administrator
  mw::elevation = 1;
  kit::logLines().clear();
  state();
  CHECK(said("as administrator") && !said("may not work"));
  CHECK(said("elevated true"));
  // not elevated, in a thread like MO2's (single-threaded apartment, which the
  // offscreen platform of the test doesn't set up): nothing to say. In one that can't
  // take OLE's drops: said
  mw::elevation = 0;
  for (const DWORD model : {COINIT_APARTMENTTHREADED, COINIT_MULTITHREADED}) {
    kit::logLines().clear();
    std::thread([&] {
      CHECK(SUCCEEDED(::CoInitializeEx(nullptr, model)));
      state();
      ::CoUninitialize();
    }).join();
    CHECK(!said("as administrator"));
    CHECK(said("may not work") == (model == COINIT_MULTITHREADED));
    CHECK(said("elevated false"));
  }
  mw::elevation = -1;
}

// =============================================================================
// Nexus names a game's domain its own way (lower case, "newvegas" for FalloutNV)

void endorsementsByDomain()
{
  World w("endorsementdomains");
  const auto oblivion = otherGame(w, "Oblivion", "Oblivion");
  const auto newVegas = otherGame(w, "FalloutNV", "newvegas");
  w.game.m_valid      = {"Oblivion", "FalloutNV"};
  nexusMod(w, "Special", "SkyrimSE", 60);
  nexusMod(w, "Older", "Oblivion", 61);
  nexusMod(w, "Vegas", "FalloutNV", 62);
  readMods(w);
  MainWindow& win = w.open();
  endorsementsAnswer(win, {endorsement("skyrimspecialedition", 60, "Endorsed"),
                           endorsement("oblivion", 61, "Endorsed"),
                           endorsement("newvegas", 62, "Abstained")});
  CHECK(mod("Special")->endorsedState() == MOBase::EndorsedState::ENDORSED_TRUE);
  CHECK(mod("Older")->endorsedState() == MOBase::EndorsedState::ENDORSED_TRUE);
  CHECK(mod("Vegas")->endorsedState() == MOBase::EndorsedState::ENDORSED_NEVER);
}

// ... and a domain may be several games' (the GTA trilogy)
void trackedByDomain()
{
  World w("trackeddomains");
  const auto oblivion = otherGame(w, "Oblivion", "Oblivion");
  const auto first    = otherGame(w, "gta3de", "grandtheftautothetrilogy");
  const auto second   = otherGame(w, "gtavcde", "grandtheftautothetrilogy");
  nexusMod(w, "Older", "Oblivion", 63, "tracked=true\n");
  nexusMod(w, "Liberty", "gta3de", 64);
  nexusMod(w, "Vice", "gtavcde", 65);
  readMods(w);
  MainWindow& win = w.open();
  trackedAnswer(win, {trackedMod("oblivion", 63),
                      trackedMod("grandtheftautothetrilogy", 64),
                      trackedMod("grandtheftautothetrilogy", 65)});
  for (const char* name : {"Older", "Liberty", "Vice"}) {
    CHECK(mod(name)->trackedState() == MOBase::TrackedState::TRACKED_TRUE);
  }
}

// the answers about a domain several games share are about the managed game's mods
void updatesBySharedDomain()
{
  World w("shareddomain");
  w.game.m_shortName = "gtasade";
  w.game.m_nexus     = "grandtheftautothetrilogy";
  auto first         = std::make_unique<Game>();
  first->m_shortName = "gta3de";
  first->m_nexus     = "grandtheftautothetrilogy";
  w.plugins.games    = {first.get(), &w.game};
  nexusMod(w, "Andreas", "gtasade", 66,
           "version=1.0\ninstallationFile=sa.7z\nlastNexusUpdate=" + daysAgo(10) + "\n");
  readMods(w);
  MainWindow& win = w.open();
  mw::calls.clear();
  updateInfoAnswer(
      win, "grandtheftautothetrilogy",
      {QVariantMap{{"mod_id", 66},
                   {"latest_file_update", QDateTime::currentSecsSinceEpoch()}}});
  waitFor([] { return mw::count("nexus updates") > 0; }, 3000);
  CHECK(mw::called("nexus updates gtasade 66"));
  updatesAnswer(win, "grandtheftautothetrilogy", 66,
                {file("sa.7z", 1, NexusInterface::MAIN, "1.5")});
  CHECK(mod("Andreas")->newestVersion().canonicalString() ==
        VersionInfo("1.5").canonicalString());
  CHECK(mw::called("nexus mod info gtasade 66"));
  modInfoAnswer(win, "grandtheftautothetrilogy", 66, {{"version", "2.0"}});
  CHECK(mod("Andreas")->newestVersion().canonicalString() ==
        VersionInfo("2.0").canonicalString());
  // a page left behind the file that is installed: the file's version stands
  modInfoAnswer(win, "grandtheftautothetrilogy", 66, {{"version", "0.9"}});
  CHECK(mod("Andreas")->newestVersion().canonicalString() ==
        VersionInfo("1.0").canonicalString());
}

// another game's domain: the game the managed one takes mods from, else the first
// that has it
void updatesByOtherDomain()
{
  World w("otherdomain");
  w.game.m_shortName = "SkyrimVR";
  w.game.m_nexus     = "";
  w.game.m_valid     = {"SkyrimSE"};
  const auto copy    = otherGame(w, "SkyrimCopy", "skyrimspecialedition");
  const auto special = otherGame(w, "SkyrimSE", "skyrimspecialedition");
  const auto first   = otherGame(w, "Oblivion", "Oblivion");
  const auto second  = otherGame(w, "OblivionCopy", "oblivion");
  nexusMod(w, "Special", "SkyrimSE", 67);
  nexusMod(w, "Older", "Oblivion", 68);
  readMods(w);
  MainWindow& win = w.open();
  modInfoAnswer(win, "skyrimspecialedition", 67, {{"version", "2.0"}});
  modInfoAnswer(win, "oblivion", 68, {{"version", "3.0"}});
  CHECK(mod("Special")->newestVersion().canonicalString() ==
        VersionInfo("2.0").canonicalString());
  CHECK(mod("Older")->newestVersion().canonicalString() ==
        VersionInfo("3.0").canonicalString());
}

// a mod Nexus no longer has (or hides) isn't an error to show, and isn't asked about
// again right away
void removedFromNexus()
{
  World w("removedfromnexus");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  nexusMod(w, "Removed", "Fallout4", 70, "lastNexusUpdate=" + daysAgo(10) + "\n");
  nexusMod(w, "Hidden", "Fallout4", 71);
  nexusMod(w, "Other", "Fallout4", 71, "repository=Other\n");
  readMods(w);
  MainWindow& win   = w.open();
  const auto recent = [](const QDateTime& when) {
    return when.isValid() && when.secsTo(QDateTime::currentDateTimeUtc()) < 30;
  };
  for (const auto& [name, modID, code] :
       {std::tuple<const char*, int, int>{"Removed", 70, 404}, {"Hidden", 71, 403}}) {
    MessageDialog::shown.clear();
    kit::logLines().clear();
    failure(win, 700 + modID, code, "Error transferring x - server replied: Gone",
            "fallout4", modID);
    CHECK(MessageDialog::shown.isEmpty());
    CHECK(kit::logHas(QString("Mod ID %1 no longer seems to be available on Nexus.")
                          .arg(modID)
                          .toStdString()));
    CHECK(recent(mod(name)->getLastNexusUpdate()));
    CHECK(recent(mod(name)->getLastNexusQuery()));
  }
  CHECK(!recent(mod("Other")->getLastNexusUpdate()));
  CHECK(!recent(mod("Other")->getLastNexusQuery()));
  // refused for a file (a download link), or about no mod at all: shown
  MessageDialog::shown.clear();
  failure(win, 800, 403, "Forbidden", "fallout4", 70, 5);
  failure(win, 801, 404, "Not Found");
  CHECK(MessageDialog::shown ==
        QStringList({"Error 403: Request to Nexus failed: Forbidden",
                     "Error 404: Request to Nexus failed: Not Found"}));
}

// an answer without categories to import keeps the ones there are
void emptyCategoryImport()
{
  World w("emptyimport");
  auto& nexus        = NexusInterface::instance();
  auto& factory      = CategoryFactory::instance();
  const QString data = qApp->property("dataPath").toString();
  kit::write(data + "/categories.dat", "5|Mine||0\n");
  factory.loadCategories();
  MainWindow& win = w.open();
  for (const QVariantList& answer :
       {QVariantList{}, QVariantList{category("Skyrim Special Edition", 1)},
        QVariantList{category("A", 42), category("B", 42)},
        QVariantList{QVariantMap{{"name", true}, {"category_id", 54}},
                     QVariantMap{{"name", "Broken"}, {"category_id", 17.8}},
                     QVariantMap{{"name", "Invalid"}, {"category_id", true}}}}) {
    importFromNexus(win);
    MessageDialog::shown.clear();
    gameInfoAnswer(win, "skyrimspecialedition", answer, nexus.nextRequest - 1);
    CHECK(factory.getCategoryID("Mine") == 5);
    CHECK(MessageDialog::shown ==
          QStringList({"Nexus returned no valid categories. The current list and "
                       "mappings were kept."}));
  }
  QFile::remove(data + "/categories.dat");
  QFile::remove(data + "/nexuscatmap.dat");
  factory.loadCategories();
}

// a notice still waiting for its turn goes with the update it was about
void waitingNoticeWithdrawn()
{
  // the check for updates switched off meanwhile
  {
    World w("noticeoff");
    w.settings->setCheckForUpdates(true);
    MainWindow& win              = w.open();
    w.core->selfUpdater.releases = {{"v9.0.0", "Nine", "New"}};
    mw::calls.clear();
    emit w.core->selfUpdater.updateAvailable();
    SettingsDialog::onExec = [](Settings& s) { s.setCheckForUpdates(false); };
    act(win, "actionSettings")->trigger();
    SettingsDialog::onExec = nullptr;
    win.show();
    QTest::qWait(2300);
    CHECK(mw::count("update notice") == 0);
    // The updater still remembers a release. The restored action is a
    // repository link, even when clicked after the pending timer fired.
    CHECK(!w.core->selfUpdater.releases.empty());
    mw::calls.clear();
    act(win, "actionUpdate")->trigger();
    CHECK(mw::called(GitHubRepository));
    CHECK(mw::count("update notice") == 0);
    closeAll<UpdateNoticeDialog>(win);
  }
  // another channel, where there is nothing newer: no browser opens by itself
  {
    World w("noticegone");
    MainWindow& win              = w.open();
    w.core->selfUpdater.releases = {{"v9.0.0-beta.1", "Nine", "New"}};
    emit w.core->selfUpdater.updateAvailable();
    w.core->selfUpdater.releases.clear();
    emit w.core->selfUpdater.updateAvailable();
    mw::calls.clear();
    win.show();
    QTest::qWait(2300);
    CHECK(!mw::called(GitHubRepository));
    CHECK(mw::count("update notice") == 0);
  }
}

// MO2 restarted while an endorsement was on its way: its answer never comes
void endorsementAfterRestart()
{
  World w("endorsementrestart");
  auto& nexus = NexusInterface::instance();
  forgetListing();
  nexus.user               = APIUserAccount();
  nexus.access.isValidated = true;
  s_endorseRequest         = -1;
  w.settings->nexus().setEndorsementIntegration(true);
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  const auto endorse = [&](MainWindow& win) {
    s_lastEndorsePress.invalidate();
    Dialogs d({press("Endorse")});
    child<QAction>(win, "revampedEndorseAction")->trigger();
    return d.done();
  };
  mw::calls.clear();
  CHECK(endorse(w.open()));
  CHECK(mw::count("nexus endorse") == 1);
  w.restart();
  MainWindow& win = w.open();
  CHECK(act(win, "actionEndorseMO")->menu()->isEnabled());
  CHECK((win.*member(m_endorseBarActionMember{}))->isEnabled());
  CHECK(endorse(win));
  CHECK(mw::count("nexus endorse") == 2);
  s_endorseRequest         = -1;
  nexus.access.isValidated = false;
}

// who uploaded the page couldn't be asked: the next sign-in asks again
void listingOwnerCheckFailed()
{
  World w("ownercheckfailed");
  auto& nexus = NexusInterface::instance();
  forgetListing();
  nexus.user               = APIUserAccount();
  nexus.access.isValidated = true;
  s_endorseRequest         = -1;
  w.settings->nexus().setEndorsementIntegration(true);
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  MainWindow& win = w.open();
  // as the real NexusInterface says it: it reaches no slot of the window unless an
  // earlier request of its own connected one
  const auto fail = [&](int request) {
    MessageDialog::shown.clear();
    emit nexus.nxmRequestFailed("site", 0, 0, QVariant(), request, 500, "server error");
    QCoreApplication::processEvents();
  };
  const auto signIn = [&](const char* id) {
    mw::calls.clear();
    emit nexus.access.credentialsReceived(account(id, id));
    return mw::count("nexus api /v1/games/") == 1;
  };
  CHECK(signIn("11"));
  // someone else's failure isn't this check's
  const int first = s_ownerCheckRequest;
  fail(first + 100);
  CHECK(s_ownerCheckRequest == first);
  fail(first);
  CHECK(s_ownerCheckRequest == -1);
  CHECK(MessageDialog::shown.isEmpty());
  CHECK(signIn("12"));
  // the window connected while the check waits (an endorsement sent): still quiet
  s_lastEndorsePress.invalidate();
  {
    Dialogs d({press("Endorse")});
    child<QAction>(win, "revampedEndorseAction")->trigger();
    CHECK(d.done());
  }
  fail(s_ownerCheckRequest);
  CHECK(s_ownerCheckRequest == -1);
  CHECK(MessageDialog::shown.isEmpty());
  // and connected before the next check
  CHECK(signIn("13"));
  fail(s_ownerCheckRequest);
  CHECK(s_ownerCheckRequest == -1);
  CHECK(MessageDialog::shown.isEmpty());
  CHECK(signIn("14"));
  forgetListing();
  s_endorseRequest         = -1;
  nexus.access.isValidated = false;
}

// a chain of file updates that comes back on itself ends
void updateChainLoop()
{
  World w("chainloop");
  w.game.m_shortName = "Fallout4";
  w.game.m_nexus     = "fallout4";
  nexusMod(w, "Loop", "Fallout4", 80, "version=1.0\ninstallationFile=one.7z\n");
  readMods(w);
  MainWindow& win = w.open();
  mw::calls.clear();
  updatesAnswer(win, "fallout4", 80,
                {file("one.7z", 1, NexusInterface::OLD_VERSION, "1.0"),
                 file("two.7z", 2, NexusInterface::MAIN, "2.0")},
                {replaced("one.7z", 1, 2), replaced("two.7z", 2, 1)});
  CHECK(mod("Loop")->newestVersion().canonicalString() ==
        VersionInfo("2.0").canonicalString());
}
