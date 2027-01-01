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

#include <QHash>
#include <QString>
#include <QStringList>

/** Remembers which of the papers in a mail account have been shown to the
    user, and which they have added, so that looking again shows what is new.

    Each is known by the name Gmail::Paper::key() gives it. Nothing else
    about the mail is kept: not who it is from, nor what it is about */
class Mailrecord
   {
public:
   //! what has become of a paper, each more than the one before
   enum e_state
      {
      s_new,         //!< not shown before
      s_shown,
      s_added
      };

   /**
      \param path  the file to keep it in; empty for defaultPath() */
   explicit Mailrecord (const QString &path = QString ());

   //! the file it is kept in, beside that of GoogleAuth
   static QString defaultPath ();

   //! what has become of a paper
   e_state state (const QString &account, const QString &key) const;

   /** note what has become of papers, and keep it. One which was added
       stays so, if it is shown again

      \returns false if it cannot be kept */
   bool set (const QString &account, const QStringList &keys,
             e_state state);

private:
   void load ();
   bool save () const;

   QString _path;

   //! for each account, what has become of each paper
   QHash<QString, QHash<QString, e_state> > _papers;
   };
