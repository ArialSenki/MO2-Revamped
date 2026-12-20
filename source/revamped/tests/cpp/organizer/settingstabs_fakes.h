// MO2 Revamped: for settingstabs_test (not shipped). Force-included by coverage.ps1: the
// Settings window's color table (the Theme page's) stands in, so its delegates aren't built.
#pragma once

#define COLORTABLE_H

#include <QTableWidget>

class Settings;

class ColorTable : public QTableWidget
{
public:
  ColorTable(QWidget* parent = nullptr) : QTableWidget(parent) {}
  void load(Settings&) {}
  void resetColors() {}
  void commitColors() {}
};
