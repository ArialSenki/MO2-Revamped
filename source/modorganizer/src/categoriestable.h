/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef CATEGORIESTABLE_H
#define CATEGORIESTABLE_H

#include <QTableWidget>
#include <log.h>

class QDropEvent;
class QListWidget;

class CategoriesTable : public QTableWidget
{
  Q_OBJECT
public:
  CategoriesTable(QWidget* parent = 0);

  // the list the Nexus categories are dragged from, given the source of a drop (the list or
  // a widget in it); null for anything else
  static QListWidget* nexusCategoryList(QObject* dragSource);

  // gives the selected, valid Nexus categories of the list to the given row: they leave the
  // rows that had them and are added to the row's mapping once; false when none is usable
  bool assignNexusCategories(const QListWidget* source, int row);

protected:
  void dropEvent(QDropEvent* event) override;
};

#endif  // CATEGORIESTABLE_H
