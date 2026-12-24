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

#include <functional>

class Filemax;
struct err_info;

/** Changes something kept in a stack's file, such as the words on its pages,
    without changing the papers.

    The change is made to a copy in the same folder, which then takes the
    stack's place in one step, so that a crash or a full disk cannot damage
    the stack. The copy has the stack's permissions, group and date: the
    papers are as they were, and the date says when they were scanned or
    last worked on.

    The system may not let the copy have the stack's group, even one the
    user is in, as over NFS, which takes notice of only 16 of a user's
    groups. Others may then no longer be able to read it. See
    setKeepGroup().

    prepare() does nearly all the work and may be called on any thread.
    commit() is quick.

    This is not for a stack which something in this program has open, as that
    would still go by what the file held before */
class StackEdit
   {
public:
   //! a stack's size and time of change, which tell when it changes
   struct Stamp
      {
      qint64 mtime = 0;
      qint64 size = -1;    //!< -1 if there is no such file

      bool operator== (const Stamp &o) const
         { return mtime == o.mtime && size == o.size; }
      bool operator!= (const Stamp &o) const { return !(*this == o); }
      };

   typedef std::function<err_info * (Filemax &max)> Change;

   /** \param path   the stack's full path; only a .max file can be changed
       \param tag    a word for the copy's name, different for each part of
                     Paperman which may change a stack
       \param stamp  the stack as it was when what is to be put in it was
                     found out */
   StackEdit (const QString &path, const QString &tag, const Stamp &stamp);

   //! removes the copy, unless it has taken the stack's place
   ~StackEdit ();

   static Stamp stampOf (const QString &path);

   /** if the copy cannot have the stack's group, make the change to the
       stack itself, once it has worked on the copy. That is how the desktop
       changes a stack. Without this the group is lost

      \param keep  true to do this */
   void setKeepGroup (bool keep) { _keep_group = keep; }

   //! act as if no copy can have its stack's group, for testing
   static void setGroupFails (bool fails);

   /** make the change to a copy

      \param change  makes it, given the copy, which has been loaded. With
                     setKeepGroup() it may be called again by commit()
      \param error   returns why it cannot be done
      \returns true if ok */
   bool prepare (const Change &change, QString *error);

   /** put the copy in the stack's place, or see setKeepGroup()

      \param changed  returns true if the stack has changed since @p stamp,
                      or has gone, so that it was left alone
      \param error    returns why it cannot be done, unless it changed
      \returns true if ok */
   bool commit (bool *changed, QString *error);

private:
   Q_DISABLE_COPY (StackEdit)

   /** make the change to a file in the stack's folder, and put its date back

      \param name    the file's name
      \param error   returns why it cannot be done
      \returns true if ok */
   bool changeFile (const QString &name, QString *error);

   QString _path;
   QString _dir;        //!< the folder, with a slash at the end
   QString _copy_name;
   Stamp _stamp;
   Change _change;
   bool _keep_group = false;
   bool _group_lost = false;  //!< the copy could not have the group
   };
