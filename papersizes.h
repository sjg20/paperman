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

#include <QObject>
#include <QString>
#include <QVector>

class QScanner;

/** A paper size the scanner can take */
struct PaperSize
{
   QString name;

   /* the window, as parts of the scanner's reach from 0 to 1, or all -1
      for the user's own size, which has none */
   double tlx = -1, tly = -1, brx = -1, bry = -1;

   //! the size of the page in mm, for a scanner with one to set, else -1
   double width = -1, height = -1;

   /** true if the size is what the scanner takes, as Full size and Long
       are, rather than a sheet of paper. A sheet fed sideways is turned
       round to go through the scanner, but the scanner itself is not */
   bool scannerSized = false;
};

/** The paper sizes a scanner can take, and choosing one

    The sizes, numbered from 0, are those which fit in the scanner's
    window, or in the largest page it can be told of, as with a sheet
    feeder. The window shrinks to the page as the page is set, so the list
    changes, and is worked out afresh each time it is asked for: look a
    size up just before using it.

    Full size and User size come first. Long, for a sheet longer than any
    paper, is offered only where the scanner takes one longer than US
    legal */
class PaperSizes : public QObject
{
   Q_OBJECT

public:
   explicit PaperSizes(QScanner *scanner, QObject *parent = nullptr);

   int count();

   //! a size's name, or an empty string past the last
   QString name(int id);

   //! a size, or one with no name past the last
   PaperSize size(int id);

   //! these sizes' numbers, each -1 if it is not on offer
   int a4();
   int letter();
   int legal();
   int longSize();

   /** set the scanner's page and window to a size

       A sheet fed sideways goes through with its height across, so the
       page is told the other way round, except for a size the scanner
       takes, such as Full size

       \returns false if there is no such size, or it went away when the
       page was set */
   bool select(int id);

public slots:
   /** look at the scanner's options again, as when it says they have
       changed. When the page size comes into use, as on moving from a
       flatbed to a feeder, the page is made at least as large as the
       window was, since it holds the window */
   void reload();

private:
   struct List
   {
      QVector<PaperSize> sizes;
      int a4 = -1, letter = -1, legal = -1, lng = -1;
   };

   //! the scanner's sizes as things stand
   List build();

   //! an option with a range, or -1 if there is none
   int rangeOption(const char *name);

   //! the page-size options, or -1 for each if there are none
   void pageOptions(int *wnum, int *hnum);

   //! true if the page size is one the scanner is using
   bool pageActive();

   //! the largest a range option can be, in mm or pixels
   double rangeMax(int num);
   double rangeMin(int num);

   void setPageSize(double width, double height);

   //! set a window option to a part of the scanner's reach
   void setPart(int num, double part);

   QScanner *_scanner;
   bool _pageActive;      //!< whether the page size was in use last time
   bool _selecting;       //!< true while choosing a size
};
