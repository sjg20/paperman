/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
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


#include <QJsonArray>
#include <QJsonObject>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QUndoCommand>


#include "desktopmodel.h"
#include "desktopundo.h"
#include "mainwidget.h"
#include "maxview.h"
#include "pagecover.h"
#include "utils.h"


Desktopundostack::Desktopundostack (QObject *parent)
      : QUndoStack (parent)
   {
   _index = 0;
   _pushing = false;
   connect (this, &QUndoStack::indexChanged, this,
            [this] (int index) { noteIndex (index); });
   }


Desktopundostack::~Desktopundostack ()
   {
   /* QUndoStack empties itself as it goes, which says that its place has
      changed. That comes to noteIndex() after what it uses has gone, so
      empty it here, while this is still whole */
   clear ();
   }


void Desktopundostack::push (QUndoCommand *cmd)
   {
   qCDebug (logUndo).noquote () << QString ("undo: do '%1' (%2 done)")
      .arg (cmd->text ()).arg (index () + 1);

   /* a command which joins the one before it is deleted by the push, so
      it must be asked nothing afterwards; those are small moves about the
      desk, which are not recorded */
   Desktopundocmd *ours = cmd->id () == -1
         ? dynamic_cast<Desktopundocmd *> (cmd) : nullptr;
   QString text = cmd->text ();

   _pushing = true;
   QUndoStack::push (cmd);
   _pushing = false;
   _index = index ();
   if (ours)
      record (ours->activity (), text);
   if (!_macro_depth)
      noteDone ();
   }


void Desktopundostack::beginMacro (const QString &text)
   {
   if (!_macro_depth++)
      _macro_text = text;
   _pushing = true;
   QUndoStack::beginMacro (text);
   _pushing = false;
   }


void Desktopundostack::endMacro ()
   {
   _pushing = true;
   QUndoStack::endMacro ();
   _pushing = false;
   _index = index ();
   if (_macro_depth && !--_macro_depth)
      {
      _macro_text.clear ();
      noteDone ();
      }
   }


void Desktopundostack::record (QList<Activity> acts, const QString &text)
   {
   if (acts.isEmpty () || !_model)
      return;

   /* everything a command does is in one repository, which is found
      from where the first stack is, or was. A repository on a server
      keeps no record yet */
   QString where = acts [0].from.isEmpty () ? acts [0].path : acts [0].from;
   QString root = _model->activityRoot (QFileInfo (where).path ());

   if (root.isEmpty ())
      return;

   ActivityLog log (root);
   QDir top (root);
   bool grouped = _macro_depth || acts.size () > 1;

   /* several things done as one go under an entry for the whole, which
      is what an undo of them names. A macro's is made when the first
      thing in it is recorded, as that is when its repository is known */
   if (grouped && (!_current.id || _current.root != root))
      {
      Activity group;

      group.action = Activity::A_group;
      group.who = _who;
      group.note = _macro_depth ? _macro_text : text;
      group.path = top.relativeFilePath (QFileInfo (where).path ());
      if (group.path == ".")
         group.path.clear ();
      if (log.add (group))
         return;
      _current.id = group.id;
      _current.root = root;
      _current.text = group.describe ();
      }

   for (Activity &act : acts)
      {
      act.who = _who;
      act.path = top.relativeFilePath (act.path);
      if (!act.from.isEmpty ())
         act.from = top.relativeFilePath (act.from);
      if (grouped)
         act.group = _current.id;
      if (log.add (act))
         return;
      if (!grouped)
         {
         _current.id = act.id;
         _current.root = root;
         _current.text = act.describe ();
         }
      }
   emit _model->activityRecorded (root);
   }


void Desktopundostack::noteDone ()
   {
   /* the command just done is the last on the stack. Anything which
      was after it, to be done again, has gone */
   int place = index () - 1;

   if (place >= 0)
      {
      _done.resize (place);
      _done << _current;
      }
   _current = Done ();
   }


void Desktopundostack::recordAgain (int index, Activity::e_action action)
   {
   Done done = _done.value (index);
   Activity act;

   if (!done.id)
      return;
   act.action = action;
   act.who = Activity::W_user;
   act.ref = done.id;
   act.note = done.text;
   ActivityLog (done.root).add (act);
   if (_model)
      emit _model->activityRecorded (done.root);
   }


void Desktopundostack::noteIndex (int index)
   {
   /* push() says what it does, and a stack being emptied undoes nothing */
   if (_pushing)
      return;
   if (!count ())
      {
      qCDebug (logUndo).noquote () << "undo: stack cleared";
      _done.clear ();
      }
   else if (index < _index)
      for (int i = _index - 1; i >= index; i--)
         {
         qCDebug (logUndo).noquote () << QString ("undo: undo '%1' (%2 done)")
            .arg (text (i)).arg (i);
         recordAgain (i, Activity::A_undo);
         }
   else
      for (int i = _index; i < index; i++)
         {
         qCDebug (logUndo).noquote () << QString ("undo: redo '%1' (%2 done)")
            .arg (text (i)).arg (i + 1);
         recordAgain (i, Activity::A_redo);
         }
   _index = index;
   }


Desktopundocmd::Desktopundocmd (Desktopmodel *model)
      : QUndoCommand ()
   {
   _seq = 1;  // need to global alloc
   _model = model;
   _model->resetAdded ();
   }


Desktopundocmd::~Desktopundocmd ()
   {
   }


QString Desktopundocmd::fullPath (const QString &dir, const QString &name)
   {
   return dir.endsWith ('/') || dir.isEmpty () ? dir + name
                                               : dir + "/" + name;
   }


Activity Desktopundocmd::entry (Activity::e_action action, const QString &dir,
                                const QString &name)
   {
   Activity act;

   act.action = action;
   act.path = fullPath (dir, name);
   return act;
   }


void Desktopundocmd::aboutToAdd (QModelIndex parent)
   {
   // we are about to add some items
   _model->aboutToAdd (parent);
   }

void Desktopundocmd::complain(err_info *err)
{
   Mainwidget::singleton()->complain(err);
}


void Desktopundocmd::deleteMade (const QString &dir,
                                 std::shared_ptr<QStringList> names)
{
   Desktopmodel *model = _model;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (*names, parent);

      model->opDeleteStacks (list, parent, done);
   });
}


void Desktopundocmd::queue (const QString &dir,
                            std::function<void (Desktopmodel::OpDone)> op,
                            bool server)
{
   _model->queueOp (op, [] (err_info *err) {
      Mainwidget::singleton ()->complain (err);
   }, server || _model->isRemoteDir (dir));
}

UCTrashStacks::UCTrashStacks (Desktopmodel *model,
         QModelIndexList &list, QModelIndex &parent, QString dir, bool copy)
      : Desktopundocmd (model)
   {
   QModelIndex ind;

   _dir = model->deskToDirname (parent);
   _filenames = std::make_shared<QStringList> (model->listToFilenames (list));
   _trashlist = std::make_shared<QStringList> ();
   _kept = std::make_shared<QStringList> ();
   _destdir = dir;
   _copy = copy;
   foreach (ind, list)
      if (ind.isValid ())
         _files << model->getPosData (ind);
   setText (QApplication::translate(dir.isEmpty () ? "UCDeleteStacks" : "UCMoveStacksToDir",
      dir.isEmpty () ? "Delete stacks (%1)" : "Move stacks to dir (%1)").arg (list.size ()));
   }


QList<Activity> UCTrashStacks::activity () const
   {
   QList<Activity> acts;

   for (int i = 0; i < _filenames->size (); i++)
      {
      // to the trash, or to another folder, where it may get a new name
      if (_destdir.isEmpty ())
         {
         Activity act = entry (Activity::A_trash, _dir, _filenames->at (i));

         // its name there, so that it can be found and put back
         act.kept = _trashlist->value (i);
         acts << act;
         continue;
         }

      Activity act = entry (_copy ? Activity::A_duplicate : Activity::A_move,
            _destdir, _trashlist->value (i, _filenames->at (i)));

      act.from = fullPath (_dir, _filenames->at (i));
      acts << act;
      }
   return acts;
   }


void UCTrashStacks::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   auto filenames = _filenames;
   auto trashlist = _trashlist;
   auto kept = _kept;
   QString destdir = _destdir;
   bool copy = _copy;

   // stacks on this machine go up to a folder on a server
   bool send = model->sendsToServer (dir, destdir);

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (*filenames, parent);

      trashlist->clear ();
      if (send)
         {
         kept->clear ();
         model->opSendStacks (list, parent, trashlist, kept, destdir, copy,
                              done);
         }
      else
         model->opTrashStacks (list, parent, trashlist, destdir, copy, done);
   }, send);
   }


void UCTrashStacks::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   auto filenames = _filenames;
   auto trashlist = _trashlist;
   auto kept = _kept;
   QList<pagepos_info> files = _files;
   QString destdir = _destdir;
   bool copy = _copy;
   bool send = model->sendsToServer (dir, destdir);

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);

      if (send)
         model->opUnsendStacks (*trashlist, *kept, parent, filenames, files,
                                destdir, copy, done);
      else
         model->opUntrashStacks (*trashlist, parent, filenames, files, true,
                                 destdir, copy, done);
   }, send);
   }


UCRestoreStack::UCRestoreStack (Desktopmodel *model,
      const QModelIndex &parent, const QString &trashname,
      const QString &filename, qint64 deleted)
      : Desktopundocmd (model), _deleted (deleted)
   {
   _dir = model->deskToDirname (parent);
   _filenames = std::make_shared<QStringList> (filename);
   _trashlist = std::make_shared<QStringList> (trashname);
   setText (QApplication::translate ("UCRestoreStack", "Put back stack"));
   }


QList<Activity> UCRestoreStack::activity () const
   {
   Activity act = entry (Activity::A_restore, _dir, _filenames->value (0));

   act.ref = _deleted;
   return {act};
   }


void UCRestoreStack::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   auto filenames = _filenames;
   auto trashlist = _trashlist;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);

      // it goes where the desk puts a new stack
      model->opUntrashStacks (*trashlist, parent, filenames,
                              QList<pagepos_info> (), false, QString (),
                              false, done);
   });
   }


void UCRestoreStack::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   auto filenames = _filenames;
   auto trashlist = _trashlist;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (*filenames, parent);

      trashlist->clear ();
      model->opTrashStacks (list, parent, trashlist, QString (), false, done);
   });
   }


UCMakeFolders::UCMakeFolders (Desktopmodel *model, const QStringList &paths)
      : Desktopundocmd (model), _paths (paths)
   {
   setText (paths.size () == 1
      ? QApplication::translate ("UCMakeFolders", "Make folder")
      : QApplication::translate ("UCMakeFolders", "Make folders (%1)")
           .arg (paths.size ()));
   }


QList<Activity> UCMakeFolders::activity () const
   {
   QList<Activity> acts;

   for (const QString &path : _made)
      acts << entry (Activity::A_folder_new, QFileInfo (path).path (),
                     QFileInfo (path).fileName ());
   return acts;
   }


void UCMakeFolders::redo (void)
   {
   _made.clear ();
   for (const QString &path : _paths)
      if (_model->opMakeFolder (path))
         _made << path;
   }


void UCMakeFolders::undo (void)
   {
   for (int i = _made.size () - 1; i >= 0; i--)
      _model->opRemoveFolder (_made [i]);
   }


UCServerChanges::UCServerChanges (Desktopmodel *model, const QString &root,
                                  const QList<serverchanges::Step> &steps,
                                  serverchanges::Done first)
      : Desktopundocmd (model), _root (root), _state (new State {steps, first})
   {
   setText (QApplication::translate ("UCServerChanges", "Arrange stacks"));
   }


void UCServerChanges::go (void)
   {
   Desktopmodel *model = _model;
   const QString root = _root;
   std::shared_ptr<State> state = _state;

   // nothing could be done, or nothing of it can be undone
   if (!state->first && state->todo.isEmpty ())
      return;

   queue (root, [model, root, state] (Desktopmodel::OpDone done) {
      // it is only the first time that this is the assistant's doing
      model->opServerSteps (root, state->todo, state->first
                               ? Activity::W_assistant : Activity::W_user,
                            [state, done] (
                               const serverchanges::Report &report) {
         const serverchanges::Done first = state->first;

         state->todo = report.back;
         state->first = nullptr;
         if (first)
            first (report);
         done (first || report.error.isEmpty () ? nullptr
                  : err_make (ERRFN, ERR_remote_op_failed2, "change",
                              qPrintable (report.error)));
      });
   }, true);
   }


void UCServerChanges::redo (void)
   {
   go ();
   }


void UCServerChanges::undo (void)
   {
   go ();
   }


UCFileStacks::UCFileStacks (Desktopmodel *model,
                            const QList<StackMove> &moves)
      : Desktopundocmd (model), _todo (moves)
   {
   bool names = true;

   bool trash = !moves.isEmpty ();

   for (const StackMove &move : moves)
      {
      names &= QFileInfo (move.from).path () == QFileInfo (move.to).path ();
      trash &= isTrash (move.to);
      }
   if (trash)
      setText (QApplication::translate ("UCDeleteStacks",
                                        "Delete stacks (%1)")
                  .arg (moves.size ()));
   else if (moves.size () == 1)
      setText (names ? QApplication::translate ("UCFileStacks", "Rename stack")
                     : QApplication::translate ("UCFileStacks", "File stack"));
   else
      setText ((names
         ? QApplication::translate ("UCFileStacks", "Rename stacks (%1)")
         : QApplication::translate ("UCFileStacks", "File stacks (%1)"))
               .arg (moves.size ()));
   }


bool UCFileStacks::isTrash (const QString &path)
   {
   return QFileInfo (QFileInfo (path).path ()).fileName ()
             == ActivityLog::trashName ();
   }


QList<StackMove> UCFileStacks::moves () const
   {
   return _done;
   }


QList<Activity> UCFileStacks::activity () const
   {
   QList<Activity> acts;

   for (const StackMove &move : _done)
      {
      QFileInfo from (move.from), to (move.to);

      if (isTrash (move.to))
         {
         // where it was, and its name there, so that it can be put back
         Activity act = entry (Activity::A_trash, from.path (),
                               from.fileName ());

         act.kept = to.fileName ();
         acts << act;
         continue;
         }

      Activity act = entry (from.path () == to.path () ? Activity::A_rename
                               : Activity::A_move, to.path (), to.fileName ());

      act.from = move.from;
      acts << act;
      }
   return acts;
   }


err_info *UCFileStacks::doMoves (QList<StackMove> &moves)
   {
   QList<StackMove> back;

   _done.clear ();
   _error.clear ();
   for (StackMove move : moves)
      {
      err_info *err = _model->opFileStack (move);

      if (err)
         {
         if (_error.isEmpty ())
            {
            // the next error is put in the same place, so keep a copy
            _err = *err;
            _error = err->errstr;
            }
         continue;
         }
      _done << move;

      // the last to be done is the first to be put back
      back.prepend (StackMove {move.to, move.from, move.pos});
      }
   moves = back;
   return _error.isEmpty () ? nullptr : &_err;
   }


void UCFileStacks::redo (void)
   {
   err_info *err = doMoves (_todo);

   // whoever asked for this says what went wrong the first time
   if (err && !_first)
      complain (err);
   _first = false;
   }


void UCFileStacks::undo (void)
   {
   err_info *err = doMoves (_todo);

   if (err)
      complain (err);
   }


UCMove::UCMove (Desktopmodel *model, QModelIndexList &list, QModelIndex &parent,
      QList<QPoint> &oldpos, QList<QPoint> &newpos, bool nudge)
      : Desktopundocmd (model), _nudge (nudge)
   {
   _dir = model->deskToDirname (parent);
   _filenames = model->listToFilenames (list);
   _oldpos = oldpos;
   _newpos = newpos;
   setText (QApplication::translate("UCMove",
      "Move stacks (%1)").arg (list.size ()));
   }


bool UCMove::mergeWith (const QUndoCommand *command)
   {
   const UCMove *other = static_cast<const UCMove *> (command);

   // only a nudge of the very same stacks carries on from this one
   if (!_nudge || !other->_nudge || other->_dir != _dir
       || other->_filenames != _filenames)
      return false;
   _newpos = other->_newpos;
   return true;
   }


void UCMove::redo (void)
   {
   QModelIndex parent = _model->deskFromDirname (_dir);
   QModelIndexList list = _model->listFromFilenames (_filenames, parent);

   _model->opMoveStacks (list, parent, _newpos);
   }


void UCMove::undo (void)
   {
   QModelIndex parent = _model->deskFromDirname (_dir);
   QModelIndexList list = _model->listFromFilenames (_filenames, parent);

   _model->opMoveStacks (list, parent, _oldpos);
   }


UCDuplicate::UCDuplicate (Desktopmodel *model, QModelIndexList &list,
      QModelIndex &parent, File::e_type type, int odd_even)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (parent);
   _filenames = model->listToFilenames (list);
   _newnames = std::make_shared<QStringList> ();
   _type = type;
   _odd_even = odd_even;

   QString str = type == File::Type_other
      ? QApplication::translate("UCDuplicate1", "Duplicate stacks %1").arg (list.size ())
      : QApplication::translate("UCDuplicate2", "Duplicate stacks as %1 (%2)")
            .arg (File::typeName (type)).arg (list.size ());
   setText (str);
   }


QList<Activity> UCDuplicate::activity () const
   {
   QList<Activity> acts;

   for (int i = 0; i < _newnames->size () && i < _filenames.size (); i++)
      {
      Activity act = entry (Activity::A_duplicate, _dir, _newnames->at (i));

      act.from = fullPath (_dir, _filenames [i]);
      acts << act;
      }
   return acts;
   }


void UCDuplicate::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QStringList filenames = _filenames;
   auto newnames = _newnames;
   File::e_type type = _type;
   int odd_even = _odd_even;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (filenames, parent);

      newnames->clear ();
      model->aboutToAdd (parent);
      model->opDuplicateStacks (list, parent, newnames, type, odd_even, done);
   });
   }


void UCDuplicate::undo (void)
   {
   deleteMade (_dir, _newnames);
   }


UCAddFiles::UCAddFiles (Desktopmodel *model, const QStringList &paths,
                        QModelIndex &parent, QPoint pos,
                        const QModelIndex &dest, int pagenum)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (parent);
   _paths = paths;
   _pos = pos;
   if (dest.isValid ())
      _destname = model->data (dest, Desktopmodel::Role_filename).toString ();
   _newnames = std::make_shared<QStringList> ();
   _pagenum = std::make_shared<int> (pagenum);
   _pagepos = std::make_shared<QList<pagepos_info> > ();

   // how many pages they come to, which is how many undo takes out
   _count = 0;
   if (dest.isValid ())
      for (const QString &path : paths)
         {
         QFileInfo fi (path);
         File::e_type type = File::typeFromName (path);
         int pages = 1;

         if (type != File::Type_jpeg)
            {
            File *f = File::createFile (fi.path () + "/", fi.fileName (),
                                        nullptr, type);

            pages = f->load () ? 0 : f->pagecount ();
            delete f;
            }
         _count += pages;
         }
   setText (dest.isValid ()
      ? QApplication::translate ("UCAddFiles", "Add files to stack (%1)")
            .arg (paths.size ())
      : QApplication::translate ("UCAddFiles", "Add files (%1)")
            .arg (paths.size ()));
   }


QList<Activity> UCAddFiles::activity () const
   {
   QList<Activity> acts;
   const QStringList &from = _from.isEmpty () ? _paths : _from;

   // into a stack which is there, or each as a stack of its own
   if (!_destname.isEmpty ())
      {
      Activity act = entry (Activity::A_import, _dir, _destname);

      act.count = _count;
      act.more ["from"] = QJsonArray::fromStringList (from);
      acts << act;
      }
   else for (int i = 0; i < _newnames->size (); i++)
      {
      Activity act = entry (Activity::A_import, _dir, _newnames->at (i));

      // each file makes a stack, so each stack has the file it came from
      if (_newnames->size () == _paths.size ())
         act.more ["from"] = QJsonArray::fromStringList ({from.value (i)});
      acts << act;
      }
   return acts;
   }


/** make a completion which says that a stack has new pages, once they
    are in, then passes on to another

   \param model     model the stack is in
   \param dir       directory of the stack
   \param destname  filename of the stack
   \param done      completion to pass on to
   \returns the completion */
static Desktopmodel::OpDone joined (Desktopmodel *model, const QString &dir,
                                    const QString &destname,
                                    Desktopmodel::OpDone done)
   {
   return [=] (err_info *err) {
      QModelIndex dest = model->index (destname,
                                       model->deskFromDirname (dir));

      if (!err && dest.isValid ())
         emit model->stackJoined (dest);
      done (err);
   };
   }


void UCAddFiles::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QStringList paths = _paths;
   QPoint pos = _pos;
   QString destname = _destname;
   auto newnames = _newnames;
   auto pagenum = _pagenum;
   auto pagepos = _pagepos;
   auto added = _added;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QModelIndex parent = model->deskFromDirname (dir);

      newnames->clear ();
      pagepos->clear ();
      model->aboutToAdd (parent);
      if (destname.isEmpty ())
         {
         model->opAddFiles (paths, parent, pos, newnames,
                            [newnames, added, done] (err_info *err) {
            if (added)
               added (*newnames, err);
            done (err);
         });
         return;
         }

      /* once they are stacks, they go into the one they are for. Those
         of another type than it are converted to its type first, as a
         stack takes only pages of its own type */
      auto stack = [=] (err_info *err) {
         QModelIndex parent = model->deskFromDirname (dir);
         QModelIndex dest = model->index (destname, parent);
         QModelIndexList list = model->listFromFilenames (*newnames, parent);

         if (err || !dest.isValid () || list.isEmpty ())
            {
            done (err);
            return;
            }
         for (const QModelIndex &ind : list)
            *pagepos << model->getPosData (ind);
         model->opRestackStacks (QModelIndexList () << dest, parent,
                                 QList<QModelIndexList> () << list, pagenum,
                                 joined (model, dir, destname, done));
      };

      model->opAddFiles (paths, parent, pos, newnames, [=] (err_info *err) {
         QModelIndex parent = model->deskFromDirname (dir);
         QModelIndex dest = model->index (destname, parent);
         File *fdest = model->getFile (dest);
         QStringList others;

         if (err || !fdest)
            {
            done (err);
            return;
            }

         File::e_type type = fdest->type ();

         for (const QString &name : *newnames)
            if (File::typeFromName (name) != type)
               others << name;
         if (others.isEmpty ())
            {
            stack (NULL);
            return;
            }

         // each is replaced by a copy of the stack's type
         auto copies = std::make_shared<QStringList> ();
         QModelIndexList list = model->listFromFilenames (others, parent);

         model->opDuplicateStacks (list, parent, copies, type, 3,
                                   [=] (err_info *err) {
            QModelIndex parent = model->deskFromDirname (dir);
            QModelIndexList list = model->listFromFilenames (others, parent);

            if (err || copies->size () != others.size ())
               {
               done (err);
               return;
               }
            for (int i = 0; i < others.size (); i++)
               (*newnames) [newnames->indexOf (others [i])] = (*copies) [i];
            model->opDeleteStacks (list, parent, stack);
         });
      });
   });
   }


void UCAddFiles::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString destname = _destname;
   auto newnames = _newnames;
   auto pagenum = _pagenum;
   auto pagepos = _pagepos;

   // the stacks made are still there, unless they went into another
   if (destname.isEmpty ())
      {
      deleteMade (_dir, _newnames);
      return;
      }

   /* they are pages of that stack now. On a server those pages are
      deleted from it, which leaves nothing else of them */
   int count = _count;

   if (model->isRemoteDir (dir))
      {
      queue (dir, [=] (Desktopmodel::OpDone done) {
         QModelIndex parent = model->deskFromDirname (dir);
         QModelIndex dest = model->index (destname, parent);

         if (!dest.isValid () || !count || pagepos->isEmpty ()
             || *pagenum < 0)
            {
            done (NULL);
            return;
            }

         QBitArray pages (*pagenum + count);

         pages.fill (true, *pagenum, *pagenum + count);
         model->opDeletePages (dest, pages, std::make_shared<QByteArray> (),
                               std::make_shared<int> (count), done);
      });
      return;
      }

   /* here they come out as the stacks they were, as when stacking is
      undone, and those are removed */
   queue (dir, [=] (Desktopmodel::OpDone done) {
      QModelIndex parent = model->deskFromDirname (dir);
      QModelIndex dest = model->index (destname, parent);
      QStringList names = *newnames;
      QList<pagepos_info> pos = *pagepos;

      if (!dest.isValid () || pos.isEmpty ())
         {
         done (NULL);
         return;
         }

      err_info *err = model->opUnstackFromStack (dest, names, *pagenum, pos);

      if (err)
         {
         done (err);
         return;
         }

      QModelIndexList list = model->listFromFilenames (names, parent);

      model->opDeleteStacks (list, parent, done);
   });
   }


UCUnfoldBooklet::UCUnfoldBooklet (Desktopmodel *model, QModelIndexList &list,
      QModelIndex &parent)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (parent);
   _filenames = model->listToFilenames (list);
   _newnames = std::make_shared<QStringList> ();
   setText (QApplication::translate ("UCUnfoldBooklet",
      "Unfold booklet (%1)").arg (list.size ()));
   }


QList<Activity> UCUnfoldBooklet::activity () const
   {
   QList<Activity> acts;

   for (int i = 0; i < _newnames->size () && i < _filenames.size (); i++)
      {
      Activity act = entry (Activity::A_unfold, _dir, _newnames->at (i));

      act.from = fullPath (_dir, _filenames [i]);
      acts << act;
      }
   return acts;
   }


void UCUnfoldBooklet::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QStringList filenames = _filenames;
   auto newnames = _newnames;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (filenames, parent);

      newnames->clear ();
      model->aboutToAdd (parent);
      model->opUnfoldBooklets (list, parent, newnames, done);
   });
   }


void UCUnfoldBooklet::undo (void)
   {
   deleteMade (_dir, _newnames);
   }


UCUnstackStacks::UCUnstackStacks (Desktopmodel *model, QModelIndexList &list,
      QModelIndex &parent)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (parent);
   _filenames = model->listToFilenames (list);
   _newnames = std::make_shared<QList<QStringList> > ();
   setText (QApplication::translate("UCUnstackStacks",
      "Unstack stacks (%1)").arg (list.size ()));
   }


QList<Activity> UCUnstackStacks::activity () const
   {
   QList<Activity> acts;

   for (int i = 0; i < _newnames->size () && i < _filenames.size (); i++)
      {
      const QStringList &names = _newnames->at (i);

      // the pages are taken off the front, one at a time, in order
      for (int page = 0; page < names.size (); page++)
         {
         Activity act = entry (Activity::A_unstack, _dir, names [page]);

         act.from = fullPath (_dir, _filenames [i]);
         act.page = page;
         act.count = 1;
         acts << act;
         }
      }
   return acts;
   }


void UCUnstackStacks::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QStringList filenames = _filenames;
   auto newnames = _newnames;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (filenames, parent);

      newnames->clear ();
      model->aboutToAdd (parent);
      model->opUnstackStacks (list, parent, newnames, done);
   });
   }


void UCUnstackStacks::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QStringList filenames = _filenames;
   auto newnames = _newnames;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndexList list = model->listFromFilenames (filenames, parent);
      QList<QModelIndexList> pages;

      for (const QStringList &fname_list : *newnames)
         {
         QModelIndexList plist;

         for (const QString &fname : fname_list)
            plist << model->index (fname, parent);
         pages << plist;
         }

      /* restack to page 1, since we know that the destination stack has
         only 1 page */
      model->opRestackStacks (list, parent, pages,
                              std::make_shared<int> (1), done);
   });
   }


UCUnstackPage::UCUnstackPage (Desktopmodel *model, QModelIndex &ind,
      int pagenum, bool remove)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _filename = model->data (ind, Desktopmodel::Role_filename).toString ();
   _pagenum = std::make_shared<int> (pagenum);
   _newname = std::make_shared<QString> ();
   _remove = remove;
   setText (QApplication::translate("UCUnstackPage",
      "Unstack page"));
   }


QList<Activity> UCUnstackPage::activity () const
   {
   Activity act = entry (Activity::A_unstack, _dir, *_newname);

   act.from = fullPath (_dir, _filename);
   act.page = *_pagenum;
   act.count = 1;
   if (!_remove)
      act.more ["copy"] = true;
   return _newname->isEmpty () ? QList<Activity> () : QList<Activity> () << act;
   }


void UCUnstackPage::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   auto pagenum = _pagenum;
   auto newname = _newname;
   bool remove = _remove;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex ind = model->index (fname, parent);

      model->aboutToAdd (parent);
      model->opUnstackPage (ind, pagenum, remove, newname, done);
   });
   }


void UCUnstackPage::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   auto pagenum = _pagenum;
   auto newname = _newname;
   bool remove = _remove;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex ind = model->index (fname, parent);
      QModelIndex page = model->index (*newname, parent);

      // if we can't find something, skip
      if (ind == QModelIndex () || page == QModelIndex ())
         {
         done (NULL);
         return;
         }

      /* if we removed the page, then to undo we must stack it back; but if
         we just copied the page, then the stack can be left alone, and
         we just need to delete the page */
      if (remove)
         model->opRestackStacks (QModelIndexList () << ind, parent,
                                 QList<QModelIndexList> ()
                                    << (QModelIndexList () << page),
                                 std::make_shared<int> (*pagenum), done);
      else
         model->opDeleteStacks (QModelIndexList () << page, parent, done);
   });
   }


UCDeletePages::UCDeletePages (Desktopmodel *model, QModelIndex &ind, QBitArray &pages)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _filename = model->data (ind, Desktopmodel::Role_filename).toString ();
   int pagecount = model->data (ind, Desktopmodel::Role_pagecount).toInt ();
   _pages = pages;
   _del_info = std::make_shared<QByteArray> ();
   _count = std::make_shared<int> (0);
   for (int i = 0; i < pagecount; i++)
      if (pages.testBit (i))
         (*_count)++;
   setText (QApplication::translate("UCDeletePages",
      "Delete pages"));
   }


QList<Activity> UCDeletePages::activity () const
   {
   Activity act = entry (Activity::A_remove_pages, _dir, _filename);
   QJsonArray pages;

   for (int i = 0; i < _pages.size (); i++)
      if (_pages.testBit (i))
         pages << i;
   act.count = *_count;
   act.more ["pages"] = pages;
   return QList<Activity> () << act;
   }


void UCDeletePages::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   QBitArray pages = _pages;
   auto del_info = _del_info;
   auto count = _count;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opDeletePages (ind, pages, del_info, count, done);
   });
   }


void UCDeletePages::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   QBitArray pages = _pages;
   auto del_info = _del_info;
   auto count = _count;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opUndeletePages (ind, pages, del_info, *count, done);
   });
   }


UCSplitStack::UCSplitStack (Desktopmodel *model, QModelIndex &ind,
                            const QList<int> &firsts,
                            const QStringList &names,
                            const QList<Docfacts> &facts)
      : Desktopundocmd (model), _facts (facts)
   {
   File *f = model->getFile (ind);
   int pagecount = f ? f->knownPagecount () : 0;

   _dir = model->deskToDirname (ind.parent ());
   _filename = model->data (ind, Desktopmodel::Role_filename).toString ();
   _first = firsts.value (0);
   _newnames = std::make_shared<QStringList> ();
   for (int i = 0; i < firsts.size (); i++)
      {
      int end = i + 1 < firsts.size () ? firsts [i + 1] : pagecount;
      pagepos_info pp;
      _names << names.value (i);
      pp.pos = pos_at_end;
      pp.pagenum = 0;
      pp.pagecount = end - firsts [i];
      _pagepos << pp;
      }
   setText (QApplication::translate ("UCSplitStack", "Split stack"));
   }


QList<Activity> UCSplitStack::activity () const
   {
   QList<Activity> acts;
   Activity split = entry (Activity::A_split, _dir, _filename);

   // the stack itself, then each stack taken out of it
   split.count = _newnames->size () + 1;
   acts << split;
   int page = _first;

   for (int i = 0; i < _newnames->size (); i++)
      {
      Activity act = entry (Activity::A_unstack, _dir, _newnames->at (i));

      // the pages it took, as they were numbered before the split
      act.from = fullPath (_dir, _filename);
      act.page = page;
      act.count = _pagepos.value (i).pagecount;
      page += act.count;
      acts << act;
      }
   return acts;
   }


void UCSplitStack::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   int first = _first;
   QStringList names = _names;
   QList<pagepos_info> pagepos = _pagepos;
   QList<Docfacts> facts = _facts;
   auto newnames = _newnames;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex ind = model->index (fname, parent);

      if (!ind.isValid ())
         {
         done (NULL);
         return;
         }

      // each run starts at the same page, as the one before it has gone
      *newnames = names;
      model->aboutToAdd (parent);
      model->opUnstackFromStack (ind, newnames, first, pagepos,
                                 [=] (err_info *err) {
         /* each new stack is made with its facts, so that undoing the
            split is all it takes to be rid of them. A stack which cannot
            keep facts goes without */
         for (int i = 0; !err && i < newnames->size (); i++)
            {
            QString dirpath = dir;
            QModelIndex made = model->index (newnames->at (i),
                                             model->deskFromDirname (dirpath));

            if (made.isValid () && !facts.value (i).isEmpty ())
               model->opSetFacts (made, facts.value (i));
            }
         model->renewCopies (dir, QStringList (fname) + *newnames);
         done (err);
      });
   });
   }


void UCSplitStack::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;
   int first = _first;
   auto newnames = _newnames;

   queue (dir, [=] (Desktopmodel::OpDone over) {
      QString path = dir;
      auto done = [=] (err_info *err) {
         model->renewCopies (dir, QStringList (fname) + *newnames);
         over (err);
      };
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex ind = model->index (fname, parent);
      QModelIndexList pages = model->listFromFilenames (*newnames, parent);

      // if we can't find something, skip
      if (!ind.isValid () || pages.isEmpty ())
         {
         done (NULL);
         return;
         }
      model->opRestackStacks (QModelIndexList () << ind, parent,
                              QList<QModelIndexList> () << pages,
                              std::make_shared<int> (first), done);
   });
   }


UCReorderPages::UCReorderPages (Desktopmodel *model, QModelIndex &ind,
                                const QVector<int> &order)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _filename = model->data (ind, Desktopmodel::Role_filename).toString ();
   _order = order;
   setText (QApplication::translate ("UCReorderPages", "Reorder pages"));
   }


QList<Activity> UCReorderPages::activity () const
   {
   Activity act = entry (Activity::A_reorder, _dir, _filename);
   QJsonArray order;

   for (int old : _order)
      order << old;
   act.more ["order"] = order;
   return QList<Activity> () << act;
   }


void UCReorderPages::reorder (const QVector<int> &order)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _filename;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opReorderPages (ind, order, done);
   });
   }


void UCReorderPages::redo (void)
   {
   reorder (_order);
   }


void UCReorderPages::undo (void)
   {
   // the page now at _order [i] goes back to place _order [i]
   QVector<int> back (_order.size ());

   for (int i = 0; i < _order.size (); i++)
      back [_order [i]] = i;
   reorder (back);
   }


UCStackStacks::UCStackStacks (Desktopmodel *model, QModelIndex &dest,
      QModelIndexList &list, int pagenum, QList<QPoint> *poslist)
      : Desktopundocmd (model)
   {
   QModelIndex ind;

   _dir = model->deskToDirname (dest.parent ());
   _destname = model->data (dest, Desktopmodel::Role_filename).toString ();
   _filenames = model->listToFilenames (list);
   _pagenum = std::make_shared<int> (pagenum);
   _stacked = std::make_shared<QStringList> ();
   _origs = std::make_shared<QStringList> ();
   _copies = std::make_shared<QStringList> ();
   _trashed = std::make_shared<QStringList> ();
   int upto = 0;
   foreach (ind, list)
      {
      pagepos_info pp = model->getPosData (ind);

      // override the position if required
      if (poslist)
         pp.pos = (*poslist) [upto++];
      _pagepos << pp;
      // qDebug () << "position" << pp.pos;
      }
   setText (QApplication::translate("UCStackStacks",
      "Stack pages (%1)").arg (list.size ()));
   }


QList<Activity> UCStackStacks::activity () const
   {
   QList<Activity> acts;

   int page = *_pagenum;

   for (int i = 0; i < _filenames.size (); i++)
      {
      Activity act = entry (Activity::A_stack, _dir, _destname);

      /* how many pages it brought, and where the first of them is in the
         stack it went onto: each goes in after the one before */
      act.from = fullPath (_dir, _filenames [i]);
      act.count = _pagepos.value (i).pagecount;
      if (page >= 0)
         {
         act.page = page;
         page += act.count;
         }
      acts << act;
      }
   return acts;
   }


void UCStackStacks::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString destname = _destname;
   QStringList filenames = _filenames;
   auto pagenum = _pagenum;
   auto stacked = _stacked;
   auto origs = _origs;
   auto copies = _copies;
   auto trashed = _trashed;

   queue (dir, [=] (Desktopmodel::OpDone over) {
      QString path = dir;

      // the results of a search may show these stacks too
      auto done = [=] (err_info *err) {
         model->renewCopies (dir, QStringList (destname) + filenames);
         over (err);
      };
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex dest = model->index (destname, parent);
      File *fdest = model->getFile (dest);

      *stacked = filenames;
      origs->clear ();
      copies->clear ();
      trashed->clear ();

      auto stack = [=] (err_info *err) {
         QModelIndex parent = model->deskFromDirname (dir);
         QModelIndex dest = model->index (destname, parent);
         QModelIndexList list = model->listFromFilenames (*stacked, parent);

         if (err)
            {
            done (err);
            return;
            }
         model->opRestackStacks (QModelIndexList () << dest, parent,
                                 QList<QModelIndexList> () << list, pagenum,
                                 joined (model, dir, destname, done));
      };

      // those of another type than the stack are converted to its type
      if (fdest && model->canStackOnto (dest))
         for (const QString &name : filenames)
            {
            File *f = model->getFile (model->index (name, parent));

            if (f && f->type () != fdest->type ())
               *origs << name;
            }
      if (origs->isEmpty ())
         {
         stack (NULL);
         return;
         }

      /* a copy of the stack's type goes in for each, which itself goes
         to the trash, for undo to bring back */
      QModelIndexList list = model->listFromFilenames (*origs, parent);

      model->opDuplicateStacks (list, parent, copies, fdest->type (), 3,
                                [=] (err_info *err) {
         QModelIndex parent = model->deskFromDirname (dir);
         QModelIndexList list = model->listFromFilenames (*origs, parent);

         if (err || copies->size () != origs->size ())
            {
            done (err);
            return;
            }
         for (int i = 0; i < origs->size (); i++)
            (*stacked) [stacked->indexOf ((*origs) [i])] = (*copies) [i];
         model->opTrashStacks (list, parent, trashed, QString (), false,
                               stack);
      });
   });
   }


void UCStackStacks::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString destname = _destname;
   QStringList filenames = _filenames;
   auto pagenum = _pagenum;
   QList<pagepos_info> pagepos = _pagepos;
   auto stacked = _stacked;
   auto origs = _origs;
   auto copies = _copies;
   auto trashed = _trashed;

   queue (dir, [=] (Desktopmodel::OpDone over) {
      QString path = dir;

      // the results of a search may show these stacks too
      auto done = [=] (err_info *err) {
         model->renewCopies (dir, QStringList (destname) + filenames);
         over (err);
      };
      QModelIndex parent = model->deskFromDirname (path);
      QModelIndex dest = model->index (destname, parent);
      QStringList asked = stacked->isEmpty () ? filenames : *stacked;
      auto names = std::make_shared<QStringList> (asked);

      model->opUnstackFromStack (dest, names, *pagenum, pagepos,
                                 [=] (err_info *err) {
         QModelIndex parent = model->deskFromDirname (dir);

         if (err || origs->isEmpty () || trashed->size () != origs->size ())
            {
            done (err);
            return;
            }

         /* the copies made of stacks of another type have come out, each
            perhaps with a name of its own: remove them, and bring back
            the stacks they were made from, each to where it was */
         QList<pagepos_info> back;
         QStringList gone;

         for (const QString &name : *origs)
            back << pagepos [filenames.indexOf (name)];
         for (const QString &name : *copies)
            gone << names->value (asked.indexOf (name), name);

         QModelIndexList list = model->listFromFilenames (gone, parent);

         model->opDeleteStacks (list, parent, [=] (err_info *err) {
            QModelIndex parent = model->deskFromDirname (dir);

            if (err)
               {
               done (err);
               return;
               }
            model->opUntrashStacks (*trashed, parent, origs, back, true,
                                    QString (), false, done);
         });
      });
   });
   }


UCChangeDir::UCChangeDir (Desktopmodel *model, QString dirPath, QString rootPath,
         QString oldPath, QString oldRoot)
      : Desktopundocmd (model)
   {
   _oldpath = oldPath;
   _newpath = dirPath;
   _oldroot = oldRoot;
   _newroot = rootPath;
   setText (QApplication::translate("UCChangeDir",
      "Change Directory"));
   }


void UCChangeDir::redo (void)
   {
   _model->opChangeDir (_newpath, _newroot);
   }


void UCChangeDir::undo (void)
   {
   _model->opChangeDir (_oldpath, _oldroot);
   }


UCRenameStack::UCRenameStack (Desktopmodel *model, const QModelIndex &ind, QString newname)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _oldname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _newname = newname;
   setText (QApplication::translate("UCRenameStack",
      "Rename stack"));
   }


QList<Activity> UCRenameStack::activity () const
   {
   Activity act = entry (Activity::A_rename, _dir, _newname);

   act.from = fullPath (_dir, _oldname);
   return QList<Activity> () << act;
   }


void UCRenameStack::redo (void)
   {
   rename (_oldname, _newname);
   }


void UCRenameStack::undo (void)
   {
   rename (_newname, _oldname);
   }


void UCRenameStack::rename (const QString &from, const QString &to)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (from, model->deskFromDirname (path));

      model->opRenameStack (ind, to, done);
   });
   }


UCStackFacts::UCStackFacts (Desktopmodel *model, const QModelIndex &ind,
                            const Docfacts &facts)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _filename = model->data (ind, Desktopmodel::Role_filename).toString ();
   _old = model->facts (ind);
   _new = facts;
   setText (QApplication::translate("UCStackFacts", "Set facts"));
   }


QList<Activity> UCStackFacts::activity () const
   {
   Activity act = entry (Activity::A_facts, _dir, _filename);
   QJsonObject was = _old.toJson (), now = _new.toJson ();
   QJsonObject before, after;

   // only the facts which differ, with what each was and now is
   for (const QString &key : was.keys ())
      if (was.value (key) != now.value (key))
         before [key] = was.value (key);
   for (const QString &key : now.keys ())
      if (was.value (key) != now.value (key))
         after [key] = now.value (key);
   if (!before.isEmpty ())
      act.more ["was"] = before;
   if (!after.isEmpty ())
      act.more ["now"] = after;
   return QList<Activity> () << act;
   }


void UCStackFacts::redo (void)
   {
   write (_new);
   }


void UCStackFacts::undo (void)
   {
   write (_old);
   }


void UCStackFacts::write (const Docfacts &facts)
   {
   Desktopmodel *model = _model;
   QString dir = _dir, filename = _filename;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (filename, model->deskFromDirname (path));

      done (model->opSetFacts (ind, facts));
   });
   }


UCTransformPage::UCTransformPage (Desktopmodel *model, const QModelIndex &ind,
      int pagenum, File::e_transform op)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _fname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _pagenum = pagenum;
   _op = op;
   setText (QApplication::translate("UCTransformPage",
      pagenum == -1 ? "Transform stack" : "Transform page"));
   }


QList<Activity> UCTransformPage::activity () const
   {
   Activity act = entry (Activity::A_turn, _dir, _fname);

   act.page = _pagenum;
   act.more ["turn"] = Activity::turnName (_op);
   return QList<Activity> () << act;
   }


void UCTransformPage::redo (void)
   {
   transform (_op);
   }


void UCTransformPage::undo (void)
   {
   transform (File::transformInverse (_op));
   }


void UCTransformPage::transform (File::e_transform op)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   int pagenum = _pagenum;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opTransformPage (ind, pagenum, op, done);
   });
   }


UCCropPage::UCCropPage (Desktopmodel *model, const QModelIndex &ind,
      int pagenum, const QRectF &area, bool whole)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _fname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _pagenum = pagenum;
   _area = area;
   _whole = whole;
   _undo = std::make_shared<QByteArray> ();

   // all of the whole page is shown once it is uncropped
   const char *text = whole && area.isNull ()
      ? (pagenum == -1 ? "Uncrop stack" : "Uncrop page")
      : (pagenum == -1 ? "Crop stack" : "Crop page");

   setText (QApplication::translate ("UCCropPage", text));
   }


QList<Activity> UCCropPage::activity () const
   {
   Activity act = entry (Activity::A_crop, _dir, _fname);

   act.page = _pagenum;
   act.more ["box"] = QJsonArray {_area.left (), _area.top (),
                                  _area.width (), _area.height ()};
   if (_whole)
      act.more ["whole"] = true;
   if (_whole && _area.isNull ())
      act.more ["uncrop"] = true;
   return QList<Activity> () << act;
   }


void UCCropPage::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   int pagenum = _pagenum;
   QRectF area = _area;
   bool whole = _whole;
   auto undo = _undo;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opCropPage (ind, pagenum, area, whole, undo, done);
   });
   }


void UCCropPage::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   int pagenum = _pagenum;
   auto undo = _undo;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opUncropPage (ind, pagenum, undo, done);
   });
   }


UCSetCover::UCSetCover (Desktopmodel *model, const QModelIndex &ind,
      int pagenum, const Pagecover &cover)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _fname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _pagenum = pagenum;
   _cover = cover.toString ();
   _old = std::make_shared<Desktopmodel::PagePropsMap> ();
   setText (QApplication::translate ("UCSetCover",
      cover.isNull () ? "Clear cover" : "Set cover"));
   }


QList<Activity> UCSetCover::activity () const
   {
   Activity act = entry (Activity::A_cover, _dir, _fname);
   QJsonObject was;

   // the cover it is given, and the one any page had before
   act.page = _pagenum;
   act.more ["cover"] = _cover;
   for (auto it = _old->constBegin (); it != _old->constEnd (); ++it)
      {
      QString cover = it.value ().value (Pagecover::key);

      if (!cover.isEmpty ())
         was [QString::number (it.key ())] = cover;
      }
   if (!was.isEmpty ())
      act.more ["was"] = was;
   return QList<Activity> () << act;
   }


void UCSetCover::redo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   int pagenum = _pagenum;
   QString cover = _cover;
   auto old = _old;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opSetCover (ind, pagenum, cover, old, done);
   });
   }


void UCSetCover::undo (void)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   auto old = _old;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opPutPageProps (ind, old, done);
   });
   }


UCRenamePage::UCRenamePage (Desktopmodel *model, const QModelIndex &ind,
      QString newname)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _fname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _pagenum = model->data (ind, Desktopmodel::Role_pagenum).toInt ();
   _oldname = model->data (ind, Desktopmodel::Role_pagename).toString ();
   _newname = newname;
   setText (QApplication::translate("UCRenamePage",
      "Rename page"));
   }


QList<Activity> UCRenamePage::activity () const
   {
   Activity act = entry (Activity::A_rename_page, _dir, _fname);

   act.page = _pagenum;
   act.note = _newname;
   if (!_oldname.isEmpty ())
      act.more ["was"] = _oldname;
   return QList<Activity> () << act;
   }


void UCRenamePage::redo (void)
   {
   rename (_newname);
   }


void UCRenamePage::undo (void)
   {
   rename (_oldname);
   }


void UCRenamePage::rename (const QString &name)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;
   int pagenum = _pagenum;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opRenamePage (ind, pagenum, name, done);
   });
   }


UCUpdateAnnot::UCUpdateAnnot (Desktopmodel *model, const QModelIndex &ind,
      QHash<int, QString> &updates)
      : Desktopundocmd (model)
   {
   _dir = model->deskToDirname (ind.parent ());
   _fname = model->data (ind, Desktopmodel::Role_filename).toString ();
   _new = updates;
   QHashIterator<int, QString> i (updates);
   while (i.hasNext())
      {
      i.next();
      _old [i.key ()] = model->getAnnot (ind, (File::e_annot)i.key ());
//       qDebug () << "old" << i.key () << model->getAnnot (ind, i.key ());
      }
   setText (QApplication::translate("UCUpdateAnnot",
      "Update stack summary"));
   }


QList<Activity> UCUpdateAnnot::activity () const
   {
   static const QHash<int, QString> names = {
      {File::Annot_title, "title"}, {File::Annot_author, "author"},
      {File::Annot_keywords, "keywords"}, {File::Annot_notes, "notes"},
      {File::Annot_ocr, "text"},
   };
   Activity act = entry (Activity::A_details, _dir, _fname);
   QJsonObject was, now;
   QStringList fields;

   for (auto it = _new.constBegin (); it != _new.constEnd (); ++it)
      {
      QString name = names.value (it.key ());
      QString old = _old.value (it.key ());

      if (name.isEmpty () || old == it.value ())
         continue;
      fields << name;

      // the text read from a stack's pages is too long to keep twice
      if (it.key () == File::Annot_ocr)
         continue;
      was [name] = old;
      now [name] = it.value ();
      }
   fields.sort ();
   if (!fields.isEmpty ())
      act.more ["fields"] = QJsonArray::fromStringList (fields);
   if (!was.isEmpty ())
      {
      act.more ["was"] = was;
      act.more ["now"] = now;
      }
   return QList<Activity> () << act;
   }


void UCUpdateAnnot::redo (void)
   {
   update (_new);
   }


void UCUpdateAnnot::undo (void)
   {
   update (_old);
   }


void UCUpdateAnnot::update (const QHash<int, QString> &annots)
   {
   Desktopmodel *model = _model;
   QString dir = _dir;
   QString fname = _fname;

   queue (dir, [=] (Desktopmodel::OpDone done) {
      QString path = dir;
      QModelIndex ind = model->index (fname, model->deskFromDirname (path));

      model->opUpdateAnnot (ind, annots, done);
   });
   }


UCAddRepository::UCAddRepository (Desktopmodel *model, QString dirPath)
      : Desktopundocmd (model)
   {
   _dirpath = dirPath;
   setText (QApplication::translate("UCAddRepository", "Add Repository"));
   }


void UCAddRepository::redo (void)
   {
   _model->opUpdateRepositoryList (_dirpath, true);
   }


void UCAddRepository::undo (void)
   {
   _model->opUpdateRepositoryList (_dirpath, false);
   }


UCRemoveRepository::UCRemoveRepository (Desktopmodel *model, QString dirPath)
      : Desktopundocmd (model)
   {
   _dirpath = dirPath;
   setText (QApplication::translate("UCRemoveRepository", "Remove Repository"));
   }


void UCRemoveRepository::redo (void)
   {
   _model->opUpdateRepositoryList (_dirpath, false);
   }


void UCRemoveRepository::undo (void)
   {
   _model->opUpdateRepositoryList (_dirpath, true);
   }
