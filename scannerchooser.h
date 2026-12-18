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
#include <QFutureWatcher>
#include <QList>
#include <QString>

class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QScanner;
class QTreeWidget;
class QTreeWidgetItem;

/** A window for choosing the scanner to scan with.

    The scanner used last is listed at once, and chosen, while the window
    looks for the others. That can take seconds, as some back ends look
    on the network, so it is done in the background. Choosing a scanner
    before the search is over waits for it, as SANE takes one call at a
    time.

    The window says in itself if no scanner is found, or the one chosen
    cannot be opened, and stays open so that another can be tried. A
    scanner opened from here, or by openLast(), is given the settings it
    had when the program last closed.

    SANE is started afresh for the window, with a scanner of its own,
    which the caller takes with takeScanner() */
class ScannerChooser : public QDialog
   {
   Q_OBJECT

public:
   explicit ScannerChooser (QWidget *parent = nullptr);
   ~ScannerChooser ();

   /** open the scanner used last, without asking, as at start-up. The
       list of scanners is looked for only if it cannot simply be opened,
       since a back end may only know a scanner once it has looked

      \returns true if it is open */
   bool openLast ();

   /** \returns the make and model of the scanner used last, or its
                name if they are not known, or an empty string if no
                scanner has been used */
   QString lastScanner () const;

   /** take the scanner, open once one is chosen or openLast() works

      \returns the scanner, which is then the caller's, or nullptr if
               there is none */
   QScanner *takeScanner ();

   //! start looking for scanners, unless already looking
   void look ();

   //! true while looking for scanners, until what is found is listed
   bool looking () const;

   //! what the window says about the search or the scanner chosen
   QString status () const;

   //! the list of scanners
   QTreeWidget *list () const { return _list; }

public slots:
   //! open the scanner chosen, closing the window if it opens
   void accept () override;

protected:
   void showEvent (QShowEvent *event) override;

private:
   //! a scanner, as SANE lists it
   struct Found
      {
      QString name, vendor, model, type;
      };

   //! the columns of the list
   enum Column
      {
      Col_scanner,
      Col_kind,
      Col_device,
      Col_count
      };

   //! the scanner used last, as it was kept
   Found lastFound () const;

   //! add a scanner to the list, marking the one used last
   QTreeWidgetItem *addItem (const Found &found, bool last);

   //! the search is over: list what it found
   void listFound ();

   //! open a scanner from the list, saying why not if it will not open
   bool openItem (QTreeWidgetItem *item);

   //! open a scanner, giving it the settings it had last
   bool openFound (const Found &found);

   //! update the buttons and the status from what is chosen and found
   void updateButtons ();

   //! say something about the search or the scanner chosen
   void setStatus (const QString &text);

   QScanner *_scanner = nullptr;
   QTreeWidget *_list;
   QLabel *_status;
   QProgressBar *_busy;
   QCheckBox *_network;
   QPushButton *_again;
   QPushButton *_use;

   //! the search for scanners, run in the background
   QFutureWatcher<void> _search;

   //! true from starting a search until what it found is listed
   bool _looking = false;

   //! what the last search found
   QList<Found> _found;

   //! true once the window has been shown, and the search started
   bool _shown = false;

   //! open the chosen scanner once the search is over
   bool _pending = false;

   //! look again once the search is over, as what to look for changed
   bool _again_after = false;
   };
