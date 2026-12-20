#ifndef SETTINGSDIALOGPLUGINS_H
#define SETTINGSDIALOGPLUGINS_H

#include "filterwidget.h"

#include "settings.h"
#include "settingsdialog.h"

class QLabel;

class PluginsSettingsTab : public SettingsTab
{
public:
  PluginsSettingsTab(Settings& settings, PluginContainer* pluginContainer,
                     SettingsDialog& dialog);

  void update();
  void closing() override;

private:
  QLabel* m_pluginName    = nullptr;
  QLabel* m_pluginCaption = nullptr;

  void on_pluginsList_currentItemChanged(QTreeWidgetItem* current,
                                         QTreeWidgetItem* previous);
  void on_checkboxEnabled_clicked(bool checked);
  void deleteBlacklistItem();
  void storeSettings(QTreeWidgetItem* pluginItem);

private slots:

  /**
   * @brief Update the list item to display inactive plugins.
   */
  void updateListItems();

  /**
   * @brief Filter the plugin list according to the filter widget.
   *
   */
  void filterPluginList();

  /**
   * @brief Retrieve the plugin associated to the given item in the list.
   *
   */
  MOBase::IPlugin* plugin(QTreeWidgetItem* pluginItem) const;
  // whether the plugin has anything to do with the managed game
  bool appliesToGame(MOBase::IPlugin* plugin);

  enum
  {
    PluginRole       = Qt::UserRole,
    SettingsRole     = Qt::UserRole + 1,
    DescriptionsRole = Qt::UserRole + 2
  };

private:
  PluginContainer* m_pluginContainer;

  MOBase::FilterWidget m_filter;

  // MO2 Revamped: plugins turned on or off in this dialog, in order; applied
  // by update() (OK), forgotten on Cancel
  struct PendingEnabled
  {
    MOBase::IPlugin* plugin;
    bool enabled;
    // the plugin whose switching off took this one along, none for its own switch
    MOBase::IPlugin* cause = nullptr;
  };
  std::vector<PendingEnabled> m_pendingEnabled;

  // whether the plugin is enabled, with the changes made in this dialog
  bool isEnabledHere(MOBase::IPlugin* plugin) const;
};

#endif  // SETTINGSDIALOGPLUGINS_H
