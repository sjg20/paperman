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

#include <QCoreApplication>
#include <QMessageBox>
#include <QPushButton>

#include "scanstatus.h"

static QString tr (const char *text)
{
   return QCoreApplication::translate ("ScanStatus", text);
}

QString ScanStatus::text (SANE_Status status)
{
   switch ((int)status)
      {
      case SANE_STATUS_GOOD:
         return tr ("The scan worked.");
      case SANE_STATUS_UNSUPPORTED:
         return tr ("The scanner cannot do what was asked of it.");
      case SANE_STATUS_CANCELLED:
         return tr ("The scan was stopped.");
      case SANE_STATUS_DEVICE_BUSY:
         return tr ("The scanner is busy, perhaps with another program. "
                    "Wait a moment and try again.");
      case SANE_STATUS_INVAL:
         return tr ("The scanner did not accept a setting. Check the scan "
                    "settings, or choose the scanner again.");
      case SANE_STATUS_EOF:
         return tr ("The scanner has no more to send.");
      case SANE_STATUS_JAMMED:
         return tr ("The paper is jammed. Clear the paper path and start the "
                    "scan again.");
      case SANE_STATUS_NO_DOCS:
         return tr ("There is no paper to scan. Put the pages in the feeder "
                    "and start the scan again.");
      case SANE_STATUS_COVER_OPEN:
         return tr ("The scanner's cover is open. Close it and start the "
                    "scan again.");
      case SANE_STATUS_IO_ERROR:
         return tr ("Paperman lost touch with the scanner. Check that it is "
                    "on and connected, then try again.");
      case SANE_STATUS_NO_MEM:
         return tr ("There is not enough memory for the scan. Try a lower "
                    "resolution, or close other programs.");
      case SANE_STATUS_ACCESS_DENIED:
         return tr ("The scanner refused access. It may need a user name and "
                    "password, or permission to use it.");
#ifdef SANE_STATUS_WARMING_UP
      case SANE_STATUS_WARMING_UP:
         return tr ("The scanner is warming up. Wait a moment and try "
                    "again.");
#endif
#ifdef SANE_STATUS_HW_LOCKED
      case SANE_STATUS_HW_LOCKED:
         return tr ("The scanner is locked for carrying. Unlock it and try "
                    "again.");
#endif
      }
   return tr ("The scanner reported a problem (status %1).").arg ((int)status);
}

void ScanStatus::show (QWidget *parent, SANE_Status status,
                       const QString &detail)
{
   QMessageBox box (QMessageBox::Warning, tr ("Scan problem"), text (status),
                    QMessageBox::Ok, parent);

   if (!detail.isEmpty ())
      box.setInformativeText (detail);
   box.exec ();
}


ScanStatus::Answer ScanStatus::askScannerOn (QWidget *parent,
                                             const QString &scanner,
                                             bool choose)
{
   QMessageBox box (QMessageBox::Question, tr ("Scanner"),
                    scanner.isEmpty ()
                    ? tr ("Paperman cannot reach the scanner. Is it turned on "
                          "and connected?")
                    : tr ("Paperman cannot reach the %1. Is it turned on and "
                          "connected?").arg (scanner),
                    QMessageBox::Retry | QMessageBox::Cancel, parent);
   QPushButton *other = nullptr;

   box.setObjectName ("scannerOff");
   box.setInformativeText (tr ("Turn it on or plug it in, then press Retry."));
   box.setDefaultButton (QMessageBox::Retry);
   if (choose)
      other = box.addButton (tr ("Choose Scanner..."),
                             QMessageBox::ActionRole);
   box.exec ();
   if (other && box.clickedButton () == other)
      return Choose;
   return box.clickedButton () == box.button (QMessageBox::Retry) ? Retry
                                                                  : Cancel;
}
