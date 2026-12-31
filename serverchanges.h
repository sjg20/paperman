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

#include <QList>
#include <QString>

#include <functional>

#include "activitylog.h"
#include "asker.h"

class QObject;
class RemoteBackend;

/** Changes several stacks on a server, one after another, without waiting.

    The assistant can suggest many things at once: folders to make, stacks to
    name, file, split, put together and throw away. On this computer each is
    done in a moment, but a server is asked for each of them, and any can
    fail while others work, perhaps as someone else has moved a stack.

    So each thing is turned into steps, each of which is one that a server
    does. What was done comes back with the steps which put it back as it
    was, using the names which the stacks really got. To do those gives the
    steps to do it all again, and so on */
namespace serverchanges
   {
   //! something which a server does
   struct Step
      {
      enum e_kind
         {
         S_folder,     //!< make the folder 'path'
         S_move,       //!< give the stack 'path' the path 'to'
         S_stack,      //!< put the stack 'to' into 'path', at 'page'
         S_unstack     //!< take 'count' pages out of 'path', from 'page', to
                       //!< be the stack 'to'
         };

      e_kind kind;
      QString path;
      QString to;
      int page = -1;      //!< from 0; -1 is after the last
      int count = 0;
      int change = -1;    //!< which of the changes it is for, if any
      int part = -1;      //!< which part of a split it makes, if it does
      };

   //! what came of some steps
   struct Report
      {
      QList<Step> done;   //!< those which were done, with the paths which the
                          //!< stacks really got
      QList<Step> back;   //!< the steps which undo them, in order
      QString error;      //!< the first thing which went wrong, if any did
      };

   typedef std::function<void (const Report &report)> Done;

   /** the steps for what the assistant suggested: first the folders, then
       what goes in and out of stacks, then where each goes, and last the
       trash */
   QList<Step> stepsFor (const QList<Asker::Change> &changes);

   /** do some steps, one after another. One which cannot be done is left
       out, with any others for the same change

      \param server   the server
      \param repo     the name of the repository there
      \param who      whose doing it is, for the record of activity
      \param context  @p done is not called once this has gone */
   void run (RemoteBackend *server, const QString &repo,
             const QList<Step> &steps, Activity::e_who who, QObject *context,
             Done done);

   /** what was done of the changes suggested, with the path each stack got

      \param changes  the changes, as given to stepsFor()
      \param done     the steps which were done */
   QList<Asker::Change> resultOf (const QList<Asker::Change> &changes,
                                  const QList<Step> &done);

   /** where a stack is after some steps

      \returns its path, or empty if it is in the trash, or in another */
   QString whereNow (const QString &path, const QList<Step> &done);
   }
