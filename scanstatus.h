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

#include <QString>

#include <sane/sane.h>

class QWidget;

/** Says what a status from a scanner means to the person scanning */
namespace ScanStatus
   {
   /** Returns a sentence about @p status, which says what to do about it
       where there is something to do */
   QString text (SANE_Status status);

   /** Shows text() for @p status in a box over @p parent, with @p detail,
       what Paperman was doing, below it if there is any */
   void show (QWidget *parent, SANE_Status status, const QString &detail);

   //! what the person says to askScannerOn()
   enum Answer
      {
      Retry,      //!< look for the scanner again
      Choose,     //!< choose another scanner
      Cancel      //!< leave it
      };

   /** Asks whether the scanner is turned on and connected, since Paperman
       cannot reach it, in a box over @p parent. Its object name is
       "scannerOff"

      \param scanner  its make and model, or empty if not known
      \param choose   true to offer to choose another scanner
      \returns the answer */
   Answer askScannerOn (QWidget *parent, const QString &scanner, bool choose);
   }
