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

#include <QJsonObject>
#include <QPointer>
#include <QSet>

#include <memory>

#include "remotebackend.h"
#include "serverchanges.h"

using serverchanges::Report;
using serverchanges::Step;


//! the folder which something is in, which is empty for the top
static QString folderOf (const QString &path)
   {
   return path.section ('/', 0, -2);
   }


static QString nameOf (const QString &path)
   {
   return path.section ('/', -1);
   }


static QString pathIn (const QString &folder, const QString &name)
   {
   return folder.isEmpty () ? name : folder + "/" + name;
   }


QList<Step> serverchanges::stepsFor (const QList<Asker::Change> &changes)
   {
   QList<Step> folders, pages, moves, trash;

   for (int i = 0; i < changes.size (); i++)
      {
      const Asker::Change &change = changes [i];

      switch (change.kind)
         {
         case Asker::C_folder :
            folders << Step {Step::S_folder, change.to, QString (), -1, 0, i};
            continue;
         case Asker::C_trash :
            trash << Step {Step::S_move, change.stack,
                           pathIn (RemoteBackend::trashDirName (),
                                   nameOf (change.stack)), -1, 0, i};
            continue;
         case Asker::C_join :
            for (const QString &other : change.others)
               pages << Step {Step::S_stack, change.stack, other, -1, 0, i};
            break;
         case Asker::C_split :

            // from the last, so that the pages before it stay as they are
            for (int part = change.parts.size () - 1; part >= 0; part--)
               {
               const int first = change.parts [part].page;
               const int next = part + 1 < change.parts.size ()
                  ? change.parts [part + 1].page : change.pages;

               pages << Step {Step::S_unstack, change.stack,
                              change.parts [part].to, first, next - first, i,
                              part};
               }
            break;
         case Asker::C_move :
            break;
         }
      if (change.to != change.stack)
         moves << Step {Step::S_move, change.stack, change.to, -1, 0, i};
      }
   return folders + pages + moves + trash;
   }


namespace {

//! some steps on their way to a server
struct Run : public std::enable_shared_from_this<Run>
   {
   //! called once a step is done, with why not if so
   typedef std::function<void (const QString &error)> Stepped;

   //! do the next step, or say what was done if there are no more
   void next ();

   //! note that a step is done, or why it is not, and go on
   void stepped (const Step &step, const QList<Step> &back,
                 const QString &error);

   void move (Step step);
   void stack (Step step);
   void unstack (Step step);

   /** move a stack to another folder, give it another name, or both. Calls
       @p moved with the path which it got, even if there is an error, as
       just one of the two may have worked */
   void moveTo (const QString &from, const QString &to,
                std::function<void (const QString &now,
                                    const QString &error)> moved);

   QPointer<RemoteBackend> server;
   QString repo;
   QList<Step> steps;
   int upto = 0;
   Activity::e_who who = Activity::W_user;
   QPointer<QObject> context;
   QSet<int> failed;             //!< the changes which cannot be done
   Report report;
   serverchanges::Done done;
   };

}


void Run::next ()
   {
   // the rest of a change which has failed would be done to the wrong thing
   while (upto < steps.size () && steps [upto].change != -1
          && failed.contains (steps [upto].change))
      upto++;
   if (!context)
      return;
   if (upto == steps.size ())
      {
      done (report);
      return;
      }

   const Step step = steps [upto++];

   if (!server)
      {
      stepped (step, {}, QObject::tr ("The server is not connected any more"));
      return;
      }

   /* this holds for each request made now, which is before this returns;
      one made later, in a reply, has to say so again */
   server->setWho (who);
   switch (step.kind)
      {
      case Step::S_folder :
         {
         auto self = shared_from_this ();

         // a folder is left there, as there may be something in it by then
         server->makeFolder (repo, step.path, context,
                             [self, step] (const QString &error) {
            self->stepped (step, {}, error);
         });
         break;
         }
      case Step::S_move :
         move (step);
         break;
      case Step::S_stack :
         stack (step);
         break;
      case Step::S_unstack :
         unstack (step);
         break;
      }
   if (server)
      server->setWho (Activity::W_user);
   }


void Run::stepped (const Step &step, const QList<Step> &back,
                   const QString &error)
   {
   if (!error.isEmpty ())
      {
      if (report.error.isEmpty ())
         report.error = QObject::tr ("%1: %2").arg (step.path, error);
      failed << step.change;
      }

   // half of it may have been done, and has to be put back all the same
   if (error.isEmpty () || !back.isEmpty ())
      {
      report.done << step;
      report.back = back + report.back;
      }

   // not from inside the reply to the last request
   auto self = shared_from_this ();

   if (context)
      QMetaObject::invokeMethod (context, [self] () { self->next (); },
                                 Qt::QueuedConnection);
   }


void Run::moveTo (const QString &from, const QString &to,
                  std::function<void (const QString &now,
                                      const QString &error)> moved)
   {
   auto self = shared_from_this ();
   auto rename = [self, to, moved] (const QString &now) {
      if (nameOf (now) == nameOf (to))
         {
         moved (now, QString ());
         return;
         }
      if (!self->server)
         {
         moved (now, QObject::tr ("The server is not connected any more"));
         return;
         }
      self->server->setWho (self->who);
      self->server->renameStack (self->repo, now, nameOf (to), true,
                                 self->context,
            [now, to, moved] (const RemoteBackend::Result &result) {
         const QString error = result.fault ();

         moved (!error.isEmpty () ? now
                   : pathIn (folderOf (now), result.json ().value ("name")
                                                .toString (nameOf (to))),
                error);
      });
      self->server->setWho (Activity::W_user);
   };

   if (folderOf (from) == folderOf (to))
      {
      rename (from);
      return;
      }
   server->setWho (who);
   server->moveStack (repo, from, folderOf (to), false, context,
                      [from, to, moved, rename] (
                         const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      // it gets another name if there is one with its own there
      if (error.isEmpty ())
         rename (pathIn (folderOf (to), result.json ().value ("name")
                                           .toString (nameOf (from))));
      else
         moved (from, error);
   });
   server->setWho (Activity::W_user);
   }


void Run::move (Step step)
   {
   auto self = shared_from_this ();

   moveTo (step.path, step.to, [self, step] (const QString &now,
                                             const QString &error) {
      Step did = step;
      QList<Step> back;

      did.to = now;
      if (now != step.path)
         back << Step {Step::S_move, now, step.path};
      self->stepped (did, back, error);
   });
   }


void Run::stack (Step step)
   {
   auto self = shared_from_this ();

   // to undo it takes where its pages go, and how many there are
   server->stackStructure (repo, step.to, context,
         [self, step] (const RemoteBackend::Result &result) {
      Step did = step;

      did.count = result.json ().value ("pagecount").toInt ();
      if (!result.fault ().isEmpty () || !self->server)
         {
         self->stepped (step, {}, result.fault ());
         return;
         }
      self->server->stackStructure (self->repo, step.path, self->context,
            [self, did] (const RemoteBackend::Result &result) mutable {
         if (did.page == -1)
            did.page = result.json ().value ("pagecount").toInt ();
         if (!result.fault ().isEmpty () || !self->server)
            {
            self->stepped (did, {}, result.fault ());
            return;
            }
         self->server->setWho (self->who);
         self->server->stackStacks (self->repo, did.path, {did.to},
                                    did.page + 1, self->context,
               [self, did] (const RemoteBackend::Result &result) {
            const QString error = result.fault ();
            QList<Step> back;

            if (error.isEmpty ())
               back << Step {Step::S_unstack, did.path, did.to, did.page,
                             did.count};
            self->stepped (did, back, error);
         });
         self->server->setWho (Activity::W_user);
      });
   });
   }


void Run::unstack (Step step)
   {
   auto self = shared_from_this ();

   server->unstackStack (repo, step.path, step.page + 1, step.count, true,
                         nameOf (step.to), context,
         [self, step] (const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      if (!error.isEmpty () || !self->server)
         {
         self->stepped (step, {}, error);
         return;
         }

      // it is made beside the stack which it comes out of
      const QString made = pathIn (folderOf (step.path),
                                   result.json ().value ("name").toString ());

      self->moveTo (made, step.to, [self, step] (const QString &now,
                                                 const QString &error) {
         Step did = step;

         did.to = now;
         self->stepped (did, {Step {Step::S_stack, step.path, now, step.page,
                                    step.count}}, error);
      });
   });
   }


void serverchanges::run (RemoteBackend *server, const QString &repo,
                         const QList<Step> &steps, Activity::e_who who,
                         QObject *context, Done done)
   {
   auto run = std::make_shared<Run> ();

   // it lasts as long as there is a request which has hold of it
   run->server = server;
   run->repo = repo;
   run->steps = steps;
   run->who = who;
   run->context = context;
   run->done = done;
   run->next ();
   }


QList<Asker::Change> serverchanges::resultOf (
      const QList<Asker::Change> &changes, const QList<Step> &done)
   {
   QList<Asker::Change> result;

   for (int i = 0; i < changes.size (); i++)
      {
      Asker::Change change = changes [i];
      bool any = false;

      if (change.kind != Asker::C_folder)
         change.to = change.stack;
      change.others.clear ();
      for (Asker::Part &part : change.parts)
         part.to.clear ();
      for (const Step &step : done)
         {
         if (step.change != i)
            continue;
         any = true;
         if (step.kind == Step::S_move)
            change.to = step.to;
         else if (step.kind == Step::S_stack)
            change.others << step.to;
         else if (step.kind == Step::S_unstack)
            change.parts [step.part].to = step.to;
         }

      // a part which was not taken out is not there
      for (int part = change.parts.size () - 1; part >= 0; part--)
         if (change.parts [part].to.isEmpty ())
            change.parts.removeAt (part);
      if (any)
         result << change;
      }
   return result;
   }


QString serverchanges::whereNow (const QString &path, const QList<Step> &done)
   {
   QString now = path;

   for (const Step &step : done)
      if (step.kind == Step::S_move && step.path == now)
         now = step.to;
      else if (step.kind == Step::S_stack && step.to == now)
         return QString ();
   return now.startsWith ('.') || now.contains ("/.") ? QString () : now;
   }
