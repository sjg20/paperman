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

#include <QRegularExpression>
#include <QSettings>

#include "stackname.h"

//! where the pattern is kept in the settings
static const char *const key = "files/stackName";

QString StackName::defaultPattern ()
   {
   return "dd-MMM-yy";
   }


QString StackName::pattern ()
   {
   QString pat = QSettings ().value (key).toString ();

   return pat.trimmed ().isEmpty () ? defaultPattern () : pat;
   }


void StackName::setPattern (const QString &pattern)
   {
   QSettings qs;

   if (pattern.trimmed ().isEmpty () || pattern == defaultPattern ())
      qs.remove (key);
   else
      qs.setValue (key, pattern);
   }


QString StackName::make (const QString &pattern, const QDateTime &when)
   {
   static const QRegularExpression bad ("[/\\\\:*?\"<>|\\x00-\\x1f]");
   static const QRegularExpression lead ("^[.\\s]+");
   QString name = when.toString (pattern).replace (bad, "-");

   // a name starting with a dot would be hidden
   name = name.remove (lead).trimmed ();
   if (name.isEmpty ())
      return make (defaultPattern (), when);
   return name;
   }


QString StackName::make ()
   {
   return make (pattern (), QDateTime::currentDateTime ());
   }
