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

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include "mailrecord.h"


QString Mailrecord::defaultPath ()
   {
   return QStandardPaths::writableLocation (
               QStandardPaths::GenericConfigLocation)
          + "/paperman/mail-papers.json";
   }


Mailrecord::Mailrecord (const QString &path)
   : _path (path.isEmpty () ? defaultPath () : path)
   {
   load ();
   }


void Mailrecord::load ()
   {
   QFile file (_path);

   if (!file.open (QIODevice::ReadOnly))
      return;

   QJsonObject accounts = QJsonDocument::fromJson (file.readAll ()).object ();

   for (const QString &account : accounts.keys ())
      {
      QJsonObject obj = accounts.value (account).toObject ();
      QHash<QString, e_state> &papers = _papers [account];

      for (const QJsonValue &val : obj.value ("shown").toArray ())
         papers [val.toString ()] = s_shown;
      for (const QJsonValue &val : obj.value ("added").toArray ())
         papers [val.toString ()] = s_added;
      }
   }


bool Mailrecord::save () const
   {
   QJsonObject accounts;

   for (auto it = _papers.begin (); it != _papers.end (); ++it)
      {
      QStringList shown, added;

      for (auto paper = it->begin (); paper != it->end (); ++paper)
         (paper.value () == s_added ? added : shown) << paper.key ();

      // in the same order each time
      std::sort (shown.begin (), shown.end ());
      std::sort (added.begin (), added.end ());
      accounts [it.key ()] = QJsonObject {
         {"shown", QJsonArray::fromStringList (shown)},
         {"added", QJsonArray::fromStringList (added)}};
      }
   QDir ().mkpath (QFileInfo (_path).path ());

   QSaveFile file (_path);

   return file.open (QIODevice::WriteOnly)
          && file.setPermissions (QFile::ReadOwner | QFile::WriteOwner)
          && file.write (QJsonDocument (accounts).toJson (
                            QJsonDocument::Compact)) > 0
          && file.commit ();
   }


Mailrecord::e_state Mailrecord::state (const QString &account,
                                       const QString &key) const
   {
   return _papers.value (account).value (key, s_new);
   }


bool Mailrecord::set (const QString &account, const QStringList &keys,
                      e_state state)
   {
   QHash<QString, e_state> &papers = _papers [account];
   bool changed = false;

   for (const QString &key : keys)
      if (papers.value (key, s_new) < state)
         {
         papers [key] = state;
         changed = true;
         }
   return !changed || save ();
   }
