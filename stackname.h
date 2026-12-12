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

#include <QDateTime>
#include <QString>

/** The name a new stack takes when none is given, made from a pattern of
    the date and time, such as "yyyy-MM-dd hh.mm", as the user chooses in
    the Options dialog. The pattern takes the codes QDateTime::toString()
    does, with text in single quotes kept as it is */
namespace StackName
   {
   //! the pattern used if the user has not chosen one
   QString defaultPattern ();

   //! the pattern chosen, or defaultPattern() if none
   QString pattern ();

   //! chooses the pattern; an empty one goes back to defaultPattern()
   void setPattern (const QString &pattern);

   /** makes a name from a pattern for a time. Characters which a file
       name cannot have on some system, such as '/' and ':', become '-',
       and space at either end goes. A pattern which gives nothing gives
       what defaultPattern() does */
   QString make (const QString &pattern, const QDateTime &when);

   //! makes a name from the chosen pattern for the time now
   QString make ();
   }
