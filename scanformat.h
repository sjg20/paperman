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

/** Whether a new scan is kept as a PDF or as a .max, as the user chooses
    in the Options dialog or the scan panel. A scan is always made as a .max, so that its
    pages can be shown as they arrive, and one to be kept as a PDF is
    turned into one once it is finished */
namespace ScanFormat
   {
   //! true if new scans are kept as PDFs, which is the default
   bool pdf ();

   //! chooses whether new scans are kept as PDFs
   void setPdf (bool pdf);
   }
