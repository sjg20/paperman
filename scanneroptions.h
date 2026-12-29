/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
 .
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/


#pragma once

#include <QDialog>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScanner;
class QScrollArea;
class QSlider;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

/** A window showing every one of the scanner's options, for those the
    scan panel does not have.

    The settings the panel shows come first, under Main, then the rest in
    the groups the scanner puts them in, each folded until opened. Each
    option has the scanner's description of it, shown when the pointer or
    the focus is on it, and the box at the top finds options by their
    names and descriptions.

    An option changed from the scanner's default has its name in bold.
    Revert puts back the settings as they were when the window was
    opened, and Scanner defaults those the scanner had when opened.

    The controls are made when the window is first shown, since it may
    never be.

    A change made during a scan reaches the scanner once the scan is over.
    Lists of values, such as gamma tables, are shown but cannot be changed
    here */
class ScannerOptions : public QDialog
{
   Q_OBJECT

public:
   ScannerOptions(QScanner *scanner, QWidget *parent = nullptr);
   ~ScannerOptions();

   //! show the scanner's settings as they are now
   void refresh();

   //! find the options whose names or descriptions hold this text
   void setFilter(const QString &text);

   //! the row showing an option, for tests, or null if there is none
   QWidget *rowFor(const QString &name);

   //! the control for an option, for tests, or null if there is none
   QWidget *editorFor(const QString &name);

   //! true if a group, by its title, is open
   bool groupOpen(const QString &title);

   //! open or fold a group by its title
   void setGroupOpen(const QString &title, bool open);

public slots:
   void revert();
   void scannerDefaults();

protected:
   void showEvent(QShowEvent *event) override;
   void done(int result) override;
   bool eventFilter(QObject *obj, QEvent *event) override;

private:
   enum Kind
   {
      Check,      // a boolean
      Range,      // a number in a range, with a slider
      Number,     // a number with no limits
      Choice,     // a number or string from a list
      Text,       // a string of any value
      Button,     // something the scanner does when asked
      Shown,      // a value which cannot be changed here
   };

   struct Group;

   struct Row
   {
      int opt = -1;
      QString name;
      Kind kind = Shown;
      bool fixed = false;        // SANE_TYPE_FIXED, so a double
      Group *group = nullptr;
      bool active = true;
      QWidget *widget = nullptr; // the whole row
      QLabel *label = nullptr;
      QLabel *unit = nullptr;
      QCheckBox *check = nullptr;
      QSlider *slider = nullptr;
      QSpinBox *spin = nullptr;
      QDoubleSpinBox *dspin = nullptr;
      QComboBox *combo = nullptr;
      QLineEdit *edit = nullptr;
      QPushButton *button = nullptr;
      QLabel *value = nullptr;
      QToolButton *autoButton = nullptr;  // has the scanner choose it
      QWidget *autoSlot = nullptr;        // that button, or a space for it
      QString help;              // the description, for the help box
      QString search;            // what the find box looks through
   };

   struct Group
   {
      QString title;
      QToolButton *header = nullptr;
      QWidget *body = nullptr;
      QVBoxLayout *rows = nullptr;
      bool open = false;
   };

   //! make the controls, the first time they are needed
   void build();
   Group *addGroup(const QString &title, bool open);
   void addRow(Group *group, int opt);
   Kind kindOf(int opt) const;
   void makeEditor(Row &row, QWidget *parent);
   void updateRow(Row &row);
   void updateChoices(Row &row);
   void updateRange(Row &row);
   void updateVisible();
   void updateButtons();
   void apply(Row &row);

   //! keep the window wide enough for every row
   void fitWidth();

   //! have the scanner choose a row's setting itself
   void chooseAuto(Row &row);

   //! the scanner has a new setting: show what it did with it
   void applied();

   //! a change is about to be made here, to an option or, if -1, to any
   void asking(int opt);

   //! the scanner has been given the changes made here
   void asked();

   //! say that the scanner did not take a change, and why
   void showRefused(int opt, int status);
   void showHelp(const Row &row);
   void openGroup(Group *group, bool open);
   QString formatWord(int opt, int value) const;
   QString valueText(int opt) const;
   QString settingText(int opt, const QString &value) const;
   Row *rowOf(QObject *obj);
   static QWidget *editorOf(const Row &row);

   QScanner *_scanner;
   QList<Row *> _rows;
   QList<Group *> _groups;
   QScrollArea *_scroll;
   QWidget *_content;
   QVBoxLayout *_layout;
   QLineEdit *_find;
   QLabel *_help;
   QLabel *_status;

   //! the options which the scanner is to change for this, -1 for any
   QSet<int> _asked;

   //! the scanner refused one of those, which _status says
   bool _refused = false;
   QPushButton *_revert;
   QPushButton *_defaults;
   QString _filter;

   //! the settings when the window was opened, which Revert puts back
   QMap<QString, QString> _opened;

   //! true while the controls are being set from the scanner
   bool _updating;

   //! true once build() has made the controls
   bool _built;
};
