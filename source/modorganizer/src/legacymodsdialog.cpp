#include "modlistviewactions.h"

#include "fluentdialogs.h"
#include "legacymoddestinations.h"
#include "modlist.h"
#include "modlistview.h"
#include "organizercore.h"
#include "profile.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <report.h>

void ModListViewActions::reviewLegacyMods() const
{
  QPointer<Profile> profile = m_core.currentProfile();
  if (!profile) {
    return;
  }
  const bool descending = m_view->sortColumn() == ModList::COL_PRIORITY &&
                          m_view->sortOrder() == Qt::DescendingOrder;
  const auto review = profile->reviewLegacyMods(descending);
  const auto title  = tr("Reposition legacy mods");
  const auto profilePath = profile->absolutePath();
  LegacyModDestinations destinations{QDir(profilePath)};
  const auto sameProfile = [&] {
    return profile && profile == m_core.currentProfile() &&
           profile->absolutePath() == profilePath;
  };
  const auto changed = tr("The profile or mod lists changed or are unavailable. "
                          "Reopen the preview before moving mods.");
  const auto resetText = tr("Reset suggestions");
  const auto resetCheckedText = tr("Reset checked");
  const auto undoText = tr("Undo reset");
  const auto undoTip = tr("Restore the destinations and check marks from before the last "
                          "reset in this preview.");
  const auto confirmChange = [](QWidget* parent, const QString& action,
                                const QString& message, bool undoing) {
    FluentContentDialog prompt(parent, undoing ? "legacyUndoDialog" : "legacyResetDialog",
                               action, message);
    auto* confirm = prompt.addButton(action, true);
    confirm->setObjectName(undoing ? "confirmLegacyUndo" : "confirmLegacyReset");
    auto* cancel = prompt.addButton(QCoreApplication::translate("QPlatformTheme", "Cancel"));
    connect(confirm, &QPushButton::clicked, &prompt, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &prompt, &QDialog::reject);
    prompt.askFirst(cancel);
    return prompt.exec() == QDialog::Accepted;
  };
  const auto stillCurrent = [&] {
    if (!sameProfile() || profile->reviewLegacyMods(descending) != review) {
      MOBase::reportError(changed);
      return false;
    }
    return true;
  };
  const auto confirmReset = [&](QWidget* parent,
                                const std::optional<QStringList>& names = std::nullopt,
                                int hidden = 0) {
    if (!sameProfile()) {
      MOBase::reportError(changed);
      return false;
    }
    const auto action = names ? resetCheckedText : resetText;
    const auto message = names
        ? tr("Profile “%1” · Checked: %2 · Hidden by filter: %3\n\n"
             "Only checked mods will return to automatic suggestions and be unchecked. "
             "Other destinations will be kept. No mods will move.")
              .arg(profile->name(), QString::number(names->size()), QString::number(hidden))
        : tr("This immediately clears all manual destinations in profile “%1”, including "
             "hidden mods. It restores automatic suggestions and unchecks all mods "
             "without moving them.").arg(profile->name());
    if (!confirmChange(parent, action, message, false) || !stillCurrent()) {
      return false;
    }
    const bool saved = names ? destinations.resetChecked(*names) : destinations.reset();
    if (!saved) {
      MOBase::reportError(tr("Could not clear manual destinations. The saved choices "
                             "were left unchanged."));
      return false;
    }
    return true;
  };

  const auto undoReset = [&](QWidget* parent, bool replaceChecks) {
    if (!destinations.canUndoReset() || !sameProfile()) {
      MOBase::reportError(changed);
      return false;
    }
    if (replaceChecks || destinations.undoWouldReplaceChoices()) {
      const auto message =
          tr("Restore the previous destinations and check marks in profile “%1”? "
             "This will replace newer choices for the same mods and the current check "
             "marks. No mods will move.").arg(profile->name());
      if (!confirmChange(parent, undoText, message, true)) {
        return false;
      }
    }
    if (!stillCurrent()) {
      return false;
    }
    if (!destinations.undoReset()) {
      MOBase::reportError(tr("Could not undo the reset. Destinations and check marks "
                             "were left unchanged."));
      return false;
    }
    return true;
  };
  const auto setupUndo = [&](QPushButton* undo) {
    undo->setObjectName("legacyUndoReset");
    undo->setToolTip(undoTip);
    undo->setAutoDefault(false);
    undo->setEnabled(false);
  };

  if (!review || review->rows.empty()) {
    const auto text = !review ? tr("This profile's mod list is read-only or unavailable.")
                      : review->targets.empty() ? tr("This profile has no separators.")
                      : tr("No mods without a recorded section have higher priority "
                           "than the last separator.");
    FluentContentDialog empty(m_parent, "legacyModsEmpty", title, text);
    if (review && destinations.canReset()) {
      auto* reset = empty.addButton(resetText);
      reset->setObjectName("legacyResetSuggestions");
      auto* undo = empty.addButton(undoText);
      setupUndo(undo);
      connect(reset, &QPushButton::clicked, &empty, [&, reset, undo] {
        if (confirmReset(&empty)) {
          reset->setEnabled(false);
          undo->setEnabled(true);
        }
      });
      connect(undo, &QPushButton::clicked, &empty, [&, reset, undo] {
        if (undoReset(&empty, false)) {
          undo->setEnabled(false);
          reset->setEnabled(true);
        }
      });
    }
    connect(empty.addButton(tr("Close")), &QPushButton::clicked, &empty, &QDialog::reject);
    empty.exec();
    return;
  }

  FluentContentDialog dialog(
      m_parent, "legacyModsDialog", tr("Reposition legacy mods · %1").arg(profile->name()),
      tr("These mods have higher priority than the last separator and no recorded "
         "section. Check the ones to move. Only this profile will change. "
         "Enabled states and the relative order of all other mods will stay the same."));
  dialog.resize(890, 600);
  auto* tools = new QHBoxLayout;
  auto* search = new QLineEdit(&dialog);
  search->setObjectName("legacySearch");
  search->setClearButtonEnabled(true);
  search->setPlaceholderText(tr("Filter by mod name"));
  auto* checkedOnly = new QCheckBox(tr("Show checked only"), &dialog);
  checkedOnly->setObjectName("legacyCheckedOnly");
  auto* checkSuggested = new QPushButton(&dialog);
  checkSuggested->setObjectName("legacyCheckSuggested");
  checkSuggested->setAutoDefault(false);
  checkSuggested->setToolTip(
      tr("Check all mods using a suggested destination, including hidden rows. "
         "Uncheck the rest without changing their destinations."));
  auto* uncheckAll = new QPushButton(tr("Uncheck all"), &dialog);
  uncheckAll->setObjectName("legacyUncheckAll");
  uncheckAll->setAutoDefault(false);
  uncheckAll->setToolTip(
      tr("Uncheck all mods, including hidden rows. Keep all chosen destinations."));
  tools->addWidget(search, 1);
  tools->addWidget(checkSuggested);
  tools->addWidget(uncheckAll);
  tools->addWidget(checkedOnly);
  dialog.body()->addLayout(tools);

  enum Column { Mod, State, Priority, Destination, After };
  auto* table = new QTreeWidget(&dialog);
  table->setObjectName("legacyModsTable");
  table->setHeaderLabels({tr("Mod"), tr("State"), tr("Priority"), tr("Destination"),
                          tr("New priority")});
  table->setRootIsDecorated(false);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  table->header()->setStretchLastSection(false);
  table->header()->setSectionResizeMode(Mod, QHeaderView::Stretch);
  table->header()->setSectionResizeMode(Destination, QHeaderView::Stretch);
  table->header()->setMinimumSectionSize(82);
  for (int col : {State, Priority, After}) {
    table->header()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
  }
  dialog.body()->addWidget(table, 1);

  QStringList targets;
  for (const auto& target : review->targets) {
    targets << (target.separator.isEmpty() ? tr("Before the first separator")
                                           : target.separator);
  }
  const auto choose = tr("Choose a destination…");
  const auto destinationText = [&](int target, int suggestion) {
    if (target < 0) {
      return choose;
    }
    return target == suggestion ? tr("%1 (suggested)").arg(targets[target])
                                : targets[target];
  };
  const auto showTarget = [&](QTreeWidgetItem* item, int target, int suggestion) {
    item->setData(Destination, Qt::UserRole, target);
    item->setText(Destination, destinationText(target, suggestion));
    item->setToolTip(Destination, item->text(Destination).toHtmlEscaped());
  };
  const int height = qMax(36, table->fontMetrics().height() + 16);
  for (const auto& row : review->rows) {
    auto* item = new QTreeWidgetItem(table);
    item->setCheckState(Mod, Qt::Unchecked);
    item->setText(Mod, row.name);
    item->setToolTip(Mod, row.name.toHtmlEscaped());
    item->setSizeHint(Mod, QSize(0, height));
    item->setText(State, row.enabled ? tr("Enabled") : tr("Disabled"));
    item->setText(Priority, QString::number(row.priority));
    const int target = destinations.restore(row, review->targets);
    showTarget(item, target, row.suggestion);
    item->setTextAlignment(Priority, Qt::AlignCenter);
    item->setTextAlignment(After, Qt::AlignCenter);
  }

  auto* help = new QLabel(
      tr("Select a row to change its destination. Suggestions require matching "
         "separators in other profiles.") + " " +
          tr("Closing the preview saves manual destinations for this profile, "
             "but clears the check marks."), &dialog);
  help->setWordWrap(true);
  dialog.body()->addWidget(help);
  auto* summary = new QLabel(&dialog);
  summary->setObjectName("legacySummary");
  summary->setWordWrap(true);
  auto* resetChecked = new QPushButton(resetCheckedText, &dialog);
  resetChecked->setObjectName("legacyResetChecked");
  resetChecked->setAutoDefault(false);
  auto* reset = new QPushButton(tr("Reset all suggestions"), &dialog);
  reset->setObjectName("legacyResetSuggestions");
  reset->setAutoDefault(false);
  auto* undo = new QPushButton(undoText, &dialog);
  setupUndo(undo);
  auto* status = new QHBoxLayout;
  status->addWidget(summary, 1);
  status->addWidget(undo);
  status->addWidget(resetChecked);
  status->addWidget(reset);
  dialog.body()->addLayout(status);
  auto* apply = dialog.addButton(tr("Move checked mods"), true);
  apply->setObjectName("applyLegacyMods");
  auto* cancel = dialog.addButton(QCoreApplication::translate("QPlatformTheme", "Cancel"));
  connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
  connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);

  // Manual choices are valid for individual moves, but are never suggestions.
  const auto usesSuggestion = [&](int row) {
    const int suggestion = review->rows[row].suggestion;
    return suggestion >= 0 &&
           table->topLevelItem(row)->data(Destination, Qt::UserRole).toInt() == suggestion;
  };
  Profile::LegacyReview::Selection selected;
  auto refresh = [&] {
    const QSignalBlocker block(table);
    selected.clear();
    bool canResetChecked = false;
    int suggested = 0;
    int missing = 0;
    int hidden = 0;
    for (int i = 0; i < table->topLevelItemCount(); ++i) {
      auto* item = table->topLevelItem(i);
      suggested += usesSuggestion(i);
      const bool checked = item->checkState(Mod) == Qt::Checked;
      const bool visible = checkedOnly->isChecked() ? checked
          : item->text(Mod).contains(search->text(), Qt::CaseInsensitive);
      item->setHidden(!visible);
      if (checked) {
        const int target = item->data(Destination, Qt::UserRole).toInt();
        missing += target < 0;
        hidden += !visible;
        selected.emplace(i, target);
        canResetChecked |= destinations.canReset(review->rows[i].name);
      }
    }
    const auto moves = review->preview(selected);
    for (int i = 0; i < table->topLevelItemCount(); ++i) {
      auto it = moves.find(i);
      table->topLevelItem(i)->setText(After, it == moves.end() ? QStringLiteral("—")
                                                               : QString::number(it->second));
    }
    auto message = tr("Checked: %1 of %2").arg(selected.size()).arg(review->rows.size());
    if (missing) {
      message += tr(" · Missing a destination: %1").arg(missing);
    }
    if (hidden) {
      message += tr(" · Hidden by filter: %1").arg(hidden);
    }
    checkSuggested->setText(tr("Check suggested (%1)").arg(suggested));
    checkSuggested->setEnabled(suggested > 0);
    uncheckAll->setEnabled(!selected.empty());
    resetChecked->setEnabled(canResetChecked);
    reset->setEnabled(destinations.canReset());
    undo->setEnabled(destinations.canUndoReset());
    summary->setText(message);
    apply->setEnabled(!moves.empty());
  };

  // One live editor even for a list of thousands of mods. Keep the chosen
  // target on the item, separate from the check mark that authorizes a move.
  connect(table, &QTreeWidget::currentItemChanged, &dialog,
          [&, table](QTreeWidgetItem* item, QTreeWidgetItem* previous) {
    if (previous) {
      table->removeItemWidget(previous, Destination);
    }
    if (!item) {
      return;
    }
    const int row = table->indexOfTopLevelItem(item);
    const int suggestion = review->rows[row].suggestion;
    auto* combo = new QComboBox(table);
    combo->setObjectName("legacyDestination");
    combo->setAccessibleName(tr("Destination for %1").arg(item->text(Mod)));
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->addItem(choose);
    for (int i = 0; i < targets.size(); ++i) {
      combo->addItem(destinationText(i, suggestion));
    }
    combo->setCurrentIndex(item->data(Destination, Qt::UserRole).toInt() + 1);
    table->setItemWidget(item, Destination, combo);
    connect(combo, &QComboBox::currentIndexChanged, &dialog, [&, item, row](int value) {
      const QSignalBlocker block(table);
      destinations.choose(review->rows[row], review->targets, value - 1);
      showTarget(item, value - 1, review->rows[row].suggestion);
      refresh();
    });
  });
  // Change only check states, including hidden rows. Recompute the preview once.
  const auto setChecks = [&](bool suggested) {
    const QSignalBlocker block(table);
    for (int i = 0; i < table->topLevelItemCount(); ++i) {
      const bool check = suggested && usesSuggestion(i);
      table->topLevelItem(i)->setCheckState(Mod, check ? Qt::Checked : Qt::Unchecked);
    }
    refresh();
  };
  connect(checkSuggested, &QPushButton::clicked, &dialog, [&] { setChecks(true); });
  const auto clearChecks = [&] {
    // A checked-only view would now be empty. Return to the previous search.
    if (checkedOnly->isChecked()) {
      const QSignalBlocker block(checkedOnly);
      checkedOnly->setChecked(false);
      search->setEnabled(true);
    }
    setChecks(false);
  };
  connect(uncheckAll, &QPushButton::clicked, &dialog, clearChecks);
  // Check marks are local to the preview and never written to the profile.
  Profile::LegacyReview::Selection previousChecks;
  std::optional<QString> previousCheckedFilter;
  const auto syncDraft = [&](const Profile::LegacyReview::Selection& checks,
                             bool showChecked) {
    const QSignalBlocker block(table);
    const QSignalBlocker blockFilter(checkedOnly);
    checkedOnly->setChecked(showChecked);
    search->setEnabled(!showChecked);
    for (int i = 0; i < table->topLevelItemCount(); ++i) {
      auto* item = table->topLevelItem(i);
      item->setCheckState(Mod, checks.contains(i) ? Qt::Checked : Qt::Unchecked);
      const auto& row = review->rows[i];
      const int target = destinations.restore(row, review->targets);
      if (item->data(Destination, Qt::UserRole).toInt() != target) {
        showTarget(item, target, row.suggestion);
        if (auto* editor = qobject_cast<QComboBox*>(table->itemWidget(item, Destination))) {
          const QSignalBlocker blockEditor(editor);
          editor->setCurrentIndex(target + 1);
        }
      }
    }
    refresh();
  };
  const auto restoreSuggestions = [&](bool checkedModsOnly) {
    // Snapshot the checked rows before entering the confirmation dialog.
    const auto rows = selected;
    std::optional<QStringList> names;
    int hidden = 0;
    if (checkedModsOnly) {
      if (rows.empty()) {
        return;
      }
      names.emplace();
      for (const auto& [row, target] : rows) {
        names->append(review->rows[row].name);
        hidden += table->topLevelItem(row)->isHidden();
      }
    }
    if (!confirmReset(&dialog, names, hidden)) {
      return;
    }
    previousChecks = rows;
    previousCheckedFilter = checkedOnly->isChecked() ? std::optional{search->text()}
                                                    : std::nullopt;
    syncDraft({}, false);
  };
  connect(undo, &QPushButton::clicked, &dialog, [&] {
    if (!undoReset(&dialog, !selected.empty() && selected != previousChecks)) {
      return;
    }
    const bool showChecked = !previousChecks.empty() &&
        (checkedOnly->isChecked() || previousCheckedFilter == search->text());
    syncDraft(previousChecks, showChecked);
    previousChecks.clear();
    previousCheckedFilter.reset();
  });
  connect(resetChecked, &QPushButton::clicked, &dialog, [&] { restoreSuggestions(true); });
  connect(reset, &QPushButton::clicked, &dialog, [&] { restoreSuggestions(false); });
  connect(table, &QTreeWidget::itemChanged, &dialog, refresh);
  connect(search, &QLineEdit::textChanged, &dialog, refresh);
  connect(checkedOnly, &QCheckBox::toggled, &dialog, [&](bool on) {
    search->setEnabled(!on);
    refresh();
  });
  table->setCurrentItem(table->topLevelItem(0));
  refresh();
  const bool applyMoves = dialog.exec() == QDialog::Accepted && !selected.empty();
  if (!sameProfile()) {
    MOBase::reportError(changed);
    return;
  }
  if (applyMoves) {
    std::vector<unsigned int> indices;
    for (const auto& [row, target] : selected) {
      indices.push_back(review->rows[row].index);
    }
    try {
      if (m_core.modList()->applyPriorityBatch(indices, [&] {
            return sameProfile() && profile->applyLegacyMods(*review, selected);
          })) {
        for (const auto& [row, target] : selected) {
          destinations.forget(review->rows[row].name);
        }
      } else {
        MOBase::reportError(changed);
      }
    } catch (const std::exception& e) {
      MOBase::reportError(tr("Could not save the new mod order: %1").arg(e.what()));
    }
  }
  if (sameProfile() && !destinations.save()) {
    MOBase::reportError(tr("Could not save manual destinations for this profile. "
                           "Check the file or reopen the preview."));
  }
}
