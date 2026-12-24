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

#include <QDebug>
#include <QFile>
#include <QFileInfo>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "err.h"
#include "filemax.h"
#include "stackedit.h"
#include "utils.h"


static bool group_fails;

StackEdit::StackEdit (const QString &path, const QString &tag,
                      const Stamp &stamp)
      : _stamp (stamp)
   {
   QFileInfo fi (path);

   // a hidden file, so that nothing takes it for a stack
   _path = fi.absoluteFilePath ();
   _dir = fi.absolutePath () + "/";
   _copy_name = "." + fi.fileName () + "." + tag;
   }


StackEdit::~StackEdit ()
   {
   QFile::remove (_dir + _copy_name);
   }


void StackEdit::setGroupFails (bool fails)
   {
   group_fails = fails;
   }


StackEdit::Stamp StackEdit::stampOf (const QString &path)
   {
   QFileInfo fi (path);
   Stamp stamp;

   if (fi.exists ())
      {
      stamp.mtime = fi.lastModified ().toMSecsSinceEpoch ();
      stamp.size = fi.size ();
      }
   return stamp;
   }


bool StackEdit::prepare (const Change &change, QString *error)
   {
   QString copy = _dir + _copy_name;

   _change = change;
   QFile::remove (copy);
   if (!QFile::copy (_path, copy))
      {
      *error = "cannot copy the stack";
      return false;
      }

   _group_lost = group_fails;
#ifndef _WIN32
   /* the copy is the stack from now on, so it keeps the stack's
      permissions and, where the user may set it, its group */
   struct stat st;

   if (!::stat (QFile::encodeName (_path).constData (), &st))
      {
      QByteArray name = QFile::encodeName (copy);

      ::chmod (name.constData (), st.st_mode & 07777);

      // this fails for a group the user is not in
      struct stat now;

      (void)!::chown (name.constData (), (uid_t)-1, st.st_gid);
      if (::stat (name.constData (), &now) || now.st_gid != st.st_gid)
         _group_lost = true;
      }
#else
   QFile::setPermissions (copy, QFile::permissions (_path));
#endif

   return changeFile (_copy_name, error);
   }


bool StackEdit::changeFile (const QString &name, QString *error)
   {
   QDateTime modified = QFileInfo (_path).lastModified ();
   err_info *err;

      {
      Filemax max (_dir, name, nullptr);

      err = max.load ();
      if (!err)
         err = _change (max);
      if (!err)
         err = max.flush ();
      }

   /* its size tells anything which has a copy of what is in it that it has
      changed */
   QString why;

   if (!utilSetFileDate (_dir + name, modified, &why))
      qWarning () << "StackEdit: cannot keep the date of" << _path << ":"
                  << why;
   if (err)
      *error = err->errstr;
   return !err;
   }


bool StackEdit::commit (bool *changed, QString *error)
   {
   // the last moment to notice a change made while the copy was written
   *changed = stampOf (_path) != _stamp;
   if (*changed)
      return false;
   if (_group_lost && _keep_group)
      return changeFile (QFileInfo (_path).fileName (), error);
   return utilReplaceFile (_dir + _copy_name, _path, error);
   }
