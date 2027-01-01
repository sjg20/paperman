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
/*
   Project:    Maxview
   Author:     Simon Glass
   Copyright:  2001-2009 Bluewater Systems Ltd, www.bluewatersys.com
   File:       dmuserop.cpp
   Started:    26/6/09

   This file contains user operations (which can be undone) relating to Desktopmodel.
   Each of these operations is invoked from the user interface. Each is implemented
   by the Desktopundo file, which in turn calls the opXXX functions in dmop.cpp
*/


#include <QDir>
#include <QFileInfo>

#include "desktopmodel.h"
#include "desktopundo.h"
#include "activitylog.h"
#include "dirmodel.h"
#include "file.h"
#include "pagecover.h"
#include "utils.h"


err_info *Desktopmodel::stackItems (QModelIndex dest, QModelIndexList &list,
         QList<QPoint> *poslist, int pagenum)
   {
   _modelconv->assertIsSource (0, &dest, &list);
   if (checkScanStack (list, dest.parent ()))
      _undo->push (new UCStackStacks (this, dest, list, pagenum, poslist));
   return NULL;
   }


err_info *Desktopmodel::unstackStacks (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCUnstackStacks (this, list, parent));
   return NULL;
   }


err_info *Desktopmodel::duplicate (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCDuplicate (this, list, parent, File::Type_other));
   return NULL;
   }


bool Desktopmodel::canAddFile (const QString &path)
   {
   return File::typeFromName (path) != File::Type_other
      && QFileInfo (path).isFile ();
   }


bool Desktopmodel::canStackOnto (const QModelIndex &dest)
   {
   File *f = getFile (dest);

   return f && (f->type () == File::Type_max || f->type () == File::Type_pdf);
   }


void Desktopmodel::addFiles (const QStringList &paths, QModelIndex parent,
                             QPoint pos, QModelIndex dest, int pagenum)
   {
   QModelIndexList none;
   QStringList wanted;

   _modelconv->assertIsSource (0, &parent, 0);
   for (const QString &path : paths)
      if (canAddFile (path))
         wanted << path;
   if (wanted.isEmpty () || !checkScanStack (none, parent))
      return;
   if (dest.isValid () && !canStackOnto (dest))
      dest = QModelIndex ();
   _undo->push (new UCAddFiles (this, wanted, parent, pos, dest, pagenum));
   }


void Desktopmodel::addFilesFrom (const QStringList &paths,
                                 const QStringList &from, QModelIndex parent,
                                 FilesAdded added)
   {
   QModelIndexList none;

   _modelconv->assertIsSource (0, &parent, 0);
   if (!getDesk (parent) || !checkScanStack (none, parent))
      {
      added (QStringList (), tr ("nothing can be added to this folder now"));
      return;
      }

   UCAddFiles *op = new UCAddFiles (this, paths, parent, next_free,
                                    QModelIndex ());

   op->setFrom (from);
   op->setAdded ([added] (const QStringList &names, err_info *err) {
      added (names, err ? QString::fromUtf8 (err->errstr) : QString ());
   });
   _undo->push (op);
   }


void Desktopmodel::duplicateMax (QModelIndexList &list, QModelIndex parent, int odd_even)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCDuplicate (this, list, parent, File::Type_max, odd_even));
   }


void Desktopmodel::duplicatePdf (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCDuplicate (this, list, parent, File::Type_pdf));
   }


void Desktopmodel::duplicateJpeg (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCDuplicate (this, list, parent, File::Type_jpeg));
   }


void Desktopmodel::unfoldBooklet (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCUnfoldBooklet (this, list, parent));
   }


void Desktopmodel::trashStacks (QModelIndexList &list, QModelIndex parent)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      _undo->push (new UCTrashStacks (this, list, parent, "", false));
   }


QString Desktopmodel::restoreStack (const QModelIndex &parent,
      const QString &trashname, const QString &filename, qint64 deleted)
   {
   UCRestoreStack *op = new UCRestoreStack (this, parent, trashname,
                                            filename, deleted);

   _undo->push (op);

   // a desk on this computer has it at once, under the name it now has
   QString name = op->filename ();

   return index (name, parent).isValid () ? name : QString ();
   }


void Desktopmodel::trashStack (QModelIndex &ind)
   {
   QModelIndexList list;

   list << ind;
   trashStacks (list, ind.parent ());
   }


void Desktopmodel::move (QModelIndexList &list, QModelIndex parent,
      QList<QPoint> &oldplist, QList<QPoint> &plist, bool nudge)
   {
//    int i;

//    qDebug () << "move items" << list.size ();
//    for (i = 0; i < list.size (); i++)
//       qDebug () << "row" << list [i].row () << "oldpos" << oldplist [i] << "newpos" << plist [i];
   _modelconv->assertIsSource (0, &parent, &list);

   /* the places of stacks which a search found last only as long as they are
      shown, so they can do without undo if it cannot tell them apart */
   if (canTellApart (list, false))
      _undo->push (new UCMove (this, list, parent, oldplist, plist, nudge));
   else
      opMoveStacks (list, parent, plist);
   }


void Desktopmodel::unstackPage (QModelIndex &ind, int pagenum, bool remove)
   {
   QModelIndexList list;

   _modelconv->assertIsSource (ind.model (), &ind, 0);
   list << ind;
   if (checkScanStack (list, ind.parent ()))
      _undo->push (new UCUnstackPage (this, ind, pagenum, remove));
   }


void Desktopmodel::updateAnnot (QModelIndex &ind, QHash<int, QString> &updates)
   {
   _modelconv->assertIsSource (ind.model (), &ind, 0);

   if (canTellApart (QModelIndexList () << ind))
      _undo->push (new UCUpdateAnnot (this, ind, updates));
   }


void Desktopmodel::deletePages (QModelIndex &ind, QBitArray &pages)
   {
   QModelIndexList list;

   _modelconv->assertIsSource (ind.model (), &ind, 0);
   list << ind;
   if (checkScanStack (list, ind.parent ()))
      _undo->push (new UCDeletePages (this, ind, pages));
   }


void Desktopmodel::reorderPages (QModelIndex &ind, const QVector<int> &order)
   {
   QModelIndexList list;

   _modelconv->assertIsSource (ind.model (), &ind, 0);
   list << ind;
   if (checkScanStack (list, ind.parent ()))
      _undo->push (new UCReorderPages (this, ind, order));
   }


bool Desktopmodel::splitStack (QModelIndex &ind, const QList<int> &firsts,
                               const QStringList &names, const QString &name,
                               const QList<Docfacts> &facts,
                               QStringList *made)
   {
   QModelIndexList list;

   _modelconv->assertIsSource (ind.model (), &ind, 0);
   list << ind;
   if (!checkScanStack (list, ind.parent ()))
      return false;

   File *f = getFile (ind);

   /* a stack not read yet does not know how many pages it has; for one
      on a server, the server's listing says */
   if (f && !remoteForFile (f))
      f->load ();
   if (!f || firsts.isEmpty () || firsts.size () != names.size ())
      return false;

   // each new stack needs a page of its own, and so does what is left
   int prev = 0;

   for (int first : firsts)
      {
      if (first <= prev || first >= f->knownPagecount ())
         return false;
      prev = first;
      }

   /* the stack keeps its own facts along with its new name; those of the
      new stacks are written as each is made */
   QPersistentModelIndex stack (ind);
   Docfacts own = facts.value (0);

   _undo->beginMacro (tr ("Split stack"));

   UCSplitStack *cmd = new UCSplitStack (this, ind, firsts, names,
                                         facts.mid (1));

   _undo->push (cmd);
   if (made)
      *made = cmd->newnames ();
   if (!name.isEmpty () || !own.isEmpty ())
      renameStacks (QModelIndexList () << QModelIndex (stack),
                    QStringList () << name, QList<Docfacts> () << own);
   _undo->endMacro ();
   return true;
   }


int Desktopmodel::reversePages (QModelIndexList &list, QModelIndex parent)
   {
   QModelIndexList stacks;

   _modelconv->assertIsSource (0, &parent, &list);
   if (!checkScanStack (list, parent))
      return 0;
   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      // a stack not read yet does not know how many pages it has
      if (f && !remoteForFile (f))
         f->load ();
      if (canReorderPages (ind))
         stacks << ind;
      }

   if (stacks.size () > 1)
      _undo->beginMacro (tr ("Reverse pages (%1)").arg (stacks.size ()));
   for (QModelIndex ind : stacks)
      {
      int count = getFile (ind)->pagecount ();
      QVector<int> order (count);

      for (int i = 0; i < count; i++)
         order [i] = count - 1 - i;

      UCReorderPages *cmd = new UCReorderPages (this, ind, order);

      cmd->setText (tr ("Reverse pages"));
      _undo->push (cmd);
      }
   if (stacks.size () > 1)
      _undo->endMacro ();
   return stacks.size ();
   }


int Desktopmodel::deleteAlternatePages (QModelIndexList &list,
                                        QModelIndex parent, bool even)
   {
   QModelIndexList stacks;

   _modelconv->assertIsSource (0, &parent, &list);
   if (!checkScanStack (list, parent))
      return 0;
   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      // a stack not read yet does not know how many pages it has
      if (f && !remoteForFile (f))
         f->load ();
      if (data (ind, Role_pagecount).toInt () > 1)
         stacks << ind;
      }

   QString text = even ? tr ("Remove even pages") : tr ("Remove odd pages");

   if (stacks.size () > 1)
      _undo->beginMacro (QString ("%1 (%2)").arg (text).arg (stacks.size ()));
   for (QModelIndex ind : stacks)
      {
      int count = data (ind, Role_pagecount).toInt ();
      QBitArray pages (count);

      for (int i = even ? 1 : 0; i < count; i += 2)
         pages.setBit (i);

      UCDeletePages *cmd = new UCDeletePages (this, ind, pages);

      cmd->setText (text);
      _undo->push (cmd);
      }
   if (stacks.size () > 1)
      _undo->endMacro ();
   return stacks.size ();
   }


bool Desktopmodel::canReorderPages (const QModelIndex &ind)
   {
   File *f = getFile (ind);

   if (!f || remoteForFile (f) || f->pagecount () < 2)
      return false;
   return f->type () == File::Type_max || f->type () == File::Type_pdf
       || f->type () == File::Type_jpeg;
   }


void Desktopmodel::moveToDir (QModelIndexList &list, QModelIndex parent, QString &dir,
         QStringList &trashlist, bool copy)
   {
   _modelconv->assertIsSource (0, &parent, &list);
   if (checkScanStack (list, parent))
      {
      UCTrashStacks *op = new UCTrashStacks (this, list, parent, dir, copy);

      _undo->push (op);
      trashlist = op->trashlist ();
      }
   }


int Desktopmodel::fileStacks (QList<StackMove> &moves, QString *error)
   {
   QList<StackMove> todo;
   QString why;

   if (_scan_desk)
      why = tr ("Stacks cannot be changed while scanning");
   else
      for (const StackMove &move : moves)
         {
         const QString from = QDir::cleanPath (move.from);
         const QString to = QDir::cleanPath (move.to);
         const QString folder = QFileInfo (to).path ();

         if (from == to)
            continue;
         if (Dirmodel::isServerPath (from) || Dirmodel::isServerPath (to))
            why = tr ("Stacks on a server cannot be changed in this way");
         else if (!QFileInfo (from).isFile ())
            why = tr ("There is no stack at %1 any more").arg (from);
         else if (!QFileInfo (folder).isDir ())
            why = tr ("There is no folder %1").arg (folder);
         else
            todo << StackMove {from, to};
         }
   moves.clear ();
   if (!todo.isEmpty ())
      {
      UCFileStacks *cmd = new UCFileStacks (this, todo);

      _undo->push (cmd);
      moves = cmd->moves ();
      if (!cmd->error ().isEmpty ())
         why = cmd->error ();
      }
   if (error)
      *error = why;
   return moves.size ();
   }


int Desktopmodel::trashFiles (QList<StackMove> &moves, QString *error)
   {
   for (StackMove &move : moves)
      {
      const QFileInfo fi (QDir::cleanPath (move.from));
      QString root = activityRoot (fi.path ());

      // what is not in a repository has no trash here, so it goes nowhere
      move.to = move.from;
      if (root.isEmpty ())
         continue;

      root = QDir::cleanPath (root);

      const QString trash = root + "/" + ActivityLog::trashName ();

      if (QDir ().mkdir (trash))
         utilSetDirGroup (trash);
      move.to = trash + "/" + fi.fileName ();
      }
   return fileStacks (moves, error);
   }


QString Desktopmodel::splitFile (const QString &path, const QList<int> &firsts,
                                 const QStringList &names, QStringList &made)
   {
   const QFileInfo fi (QDir::cleanPath (path));
   QModelIndex ind = index (fi.fileName (), loadDesk (fi.path ()));

   made.clear ();
   if (!ind.isValid ())
      return tr ("There is no stack at %1 any more").arg (path);
   if (!splitStack (ind, firsts, names, QString (), {}, &made))
      return tr ("%1 does not have the pages to divide it in this way")
                .arg (path);
   for (QString &name : made)
      name = fi.path () + "/" + name;
   return made.size () == firsts.size () ? QString ()
      : tr ("%1 cannot be divided").arg (path);
   }


QString Desktopmodel::joinFiles (const QStringList &paths)
   {
   const QFileInfo first (QDir::cleanPath (paths.value (0)));
   const QString dir = first.path ();
   QStringList others;
   QList<StackMove> moves;

   // see that it can be done before anything is moved
   for (const QString &path : paths)
      if (!QFileInfo (path).isFile ())
         return tr ("There is no stack at %1 any more").arg (path);
   for (const QString &path : paths.mid (1))
      {
      const QFileInfo fi (QDir::cleanPath (path));

      if (!File::canJoin (first.fileName (), fi.fileName ()))
         return tr ("%1 cannot go into %2, which is another type of file")
                   .arg (fi.fileName (), first.fileName ());
      if (fi.path () != dir)
         moves << StackMove {fi.filePath (), dir + "/" + fi.fileName ()};
      }

   // they can only be put together on one desk
   QString error;

   if (!loadDesk (dir).isValid ())
      return tr ("%1 cannot be changed").arg (first.filePath ());

   const int wanted = moves.size ();

   if (wanted && fileStacks (moves, &error) != wanted)
      return error;
   for (const QString &path : paths.mid (1))
      {
      QString now = QDir::cleanPath (path);

      for (const StackMove &move : moves)
         if (move.from == now)
            now = move.to;
      others << QFileInfo (now).fileName ();
      }

   QModelIndex parent = loadDesk (dir);
   QModelIndex dest = index (first.fileName (), parent);
   QModelIndexList list = listFromFilenames (others, parent);

   if (!dest.isValid () || list.size () != others.size ()
       || !checkScanStack (list, parent))
      return tr ("%1 cannot be changed").arg (first.filePath ());

   // to undo this takes the number of pages which each has
   list.prepend (dest);
   for (const QModelIndex &ind : list)
      {
      err_info *err = getFile (ind)->load ();

      if (err)
         return err->errstr;
      }
   list.removeFirst ();
   _undo->push (new UCStackStacks (this, dest, list,
                                   getFile (dest)->pagecount (), nullptr));
   for (const QString &name : others)
      if (QFileInfo::exists (dir + "/" + name))
         return tr ("%1 cannot be changed").arg (first.filePath ());
   return QString ();
   }


bool Desktopmodel::makeFolders (const QStringList &paths, QString *error)
   {
   QStringList todo;
   QString why;

   for (const QString &path : paths)
      {
      const QString want = QDir::cleanPath (path);
      const QString root = _dirmodel && !Dirmodel::isServerPath (want)
                              ? _dirmodel->rootForPath (want) : QString ();
      QStringList missing;

      if (root.isEmpty ())
         {
         why = tr ("The folder %1 cannot be made").arg (want);
         continue;
         }

      // each one on the way to it, from the top
      for (QString dir = want; dir.size () > root.size ()
              && !QFileInfo (dir).isDir (); dir = QFileInfo (dir).path ())
         missing.prepend (dir);
      for (const QString &dir : missing)
         if (!todo.contains (dir))
            todo << dir;
      }
   if (!todo.isEmpty ())
      {
      UCMakeFolders *cmd = new UCMakeFolders (this, todo);

      _undo->push (cmd);
      for (const QString &dir : todo)
         if (!cmd->made ().contains (dir) && why.isEmpty ())
            why = tr ("The folder %1 cannot be made").arg (dir);
      }
   if (error)
      *error = why;
   return why.isEmpty ();
   }


void Desktopmodel::changeDir (QString dirPath, QString rootPath,
         bool allow_undo)
   {
   if (allow_undo)
      _undo->push (new UCChangeDir (this, dirPath, rootPath, _dirPath, _rootPath));
   else
      opChangeDir (dirPath, rootPath);
   }


/* The file name for a stack @p f named @p name. The desktop shows the
   name of any stack but a .max with its extension, so the name given may
   have it already */
static QString withExt (const QString &name, File *f)
   {
   if (name.endsWith (f->ext (), Qt::CaseInsensitive))
      return name;
   return name + f->ext ();
   }


void Desktopmodel::renameStack (const QModelIndex &index, QString newname)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);

   /* facts offered with a name go with it, as one step. They are taken
      first, since that step comes back here for the name */
   if (_offered_stack.isValid () && _offered_stack == index)
      {
      Docfacts facts = _offered_facts;

      // the name, like the facts, is the assistant's, accepted
      ActivityBy by (_undo, Activity::W_assistant);

      offerFacts (QModelIndex (), Docfacts ());
      renameStacks (QModelIndexList () << index, QStringList (newname),
                    QList<Docfacts> () << facts);
      return;
      }

   newname = withExt (newname, f);
   if (f->filename () != newname && canTellApart (QModelIndexList () << index))
      _undo->push (new UCRenameStack (this, index, newname));
   }


void Desktopmodel::offerFacts (const QModelIndex &index, const Docfacts &facts)
   {
   _offered_stack = index;
   _offered_facts = facts;
   }


int Desktopmodel::renameStacks (const QModelIndexList &list,
                                const QStringList &names,
                                const QList<Docfacts> &facts)
   {
   // a rename can move the rows of the others, so keep hold of each stack
   struct Change
      {
      QPersistentModelIndex stack;
      QString name;        //!< the new name, or empty to keep the old
      Docfacts facts;      //!< the facts to keep, if 'keep' is set
      bool keep = false;
      };
   QList<Change> changes;

   for (int i = 0; i < list.size (); i++)
      {
      File *f = list [i].isValid () ? getFile (list [i]) : nullptr;
      Change change;

      if (!f)
         continue;
      change.stack = QPersistentModelIndex (list [i]);
      if (!names.value (i).isEmpty ()
          && f->filename () != withExt (names [i], f))
         change.name = names [i];
      if (i < facts.size () && !facts [i].isEmpty () && keepsFacts (f)
          && facts [i] != this->facts (list [i]))
         {
         change.facts = facts [i];
         change.keep = true;
         }
      if (!change.name.isEmpty () || change.keep)
         changes << change;
      }

   // a stack given a name and facts is two changes, so needs a macro too
   int steps = 0;

   for (const Change &change : changes)
      steps += !change.name.isEmpty () + change.keep;
   if (steps > 1)
      _undo->beginMacro (changes.size () == 1 ? tr ("Name stack")
            : tr ("Name stacks (%1)").arg (changes.size ()));
   for (const Change &change : changes)
      {
      if (!change.stack.isValid ())
         continue;
      if (!change.name.isEmpty ())
         renameStack (change.stack, change.name);

      // the facts go to the stack under the name it has now
      if (change.keep && change.stack.isValid ())
         setFacts (change.stack, change.facts);
      }
   if (steps > 1)
      _undo->endMacro ();
   return changes.size ();
   }


Docfacts Desktopmodel::facts (const QModelIndex &index) const
   {
   File *f = index.isValid () ? getFile (index) : nullptr;
   Docfacts facts;

   if (!keepsFacts (f) || Docfacts::read (f, facts))
      return Docfacts ();
   return facts;
   }


bool Desktopmodel::setFacts (const QModelIndex &index, const Docfacts &facts)
   {
   _modelconv->assertIsSource (0, &index, 0);

   File *f = index.isValid () ? getFile (index) : nullptr;
   Docfacts clean = facts;

   clean.clean ();
   if (!keepsFacts (f) || clean == this->facts (index)
       || !canTellApart (QModelIndexList () << index))
      return false;
   _undo->push (new UCStackFacts (this, index, clean));
   return true;
   }


bool Desktopmodel::keepFacts (const QString &path, const Docfacts &facts,
                              bool &kept, QString &error)
   {
   File *f = fileForPath (path);
   Docfacts old, clean = facts;

   kept = false;
   if (!f)
      return false;
   if (!keepsFacts (f))
      return true;

   err_info *err = f->valid () ? nullptr : f->load ();

   if (!err)
      err = Docfacts::read (f, old);
   clean.clean ();
   if (!err && old.isEmpty () && !clean.isEmpty ())
      {
      QDateTime modified = QFileInfo (path).lastModified ();

      err = Docfacts::write (f, clean);
      if (!err)
         {
         QString why;

         kept = true;
         if (!utilSetFileDate (path, modified, &why))
            qWarning () << "cannot keep the date of" << path << ":" << why;

         QModelIndex ind = index (f->filename (),
                  deskFromDirname (QFileInfo (path).path () + "/"));

         if (ind.isValid ())
            emit dataChanged (ind, ind);
         }
      }
   if (err)
      error = err->errstr;
   return true;
   }


void Desktopmodel::recordActivity (const QString &root, Activity act)
   {
   ActivityLog log (root);

   if (!log.add (act))
      emit activityRecorded (root);
   }


void Desktopmodel::transformPage (const QModelIndex &index, int pagenum,
      File::e_transform op)
   {
   _modelconv->assertIsSource (0, &index, 0);

   if (canTellApart (QModelIndexList () << index))
      _undo->push (new UCTransformPage (this, index, pagenum, op));
   }


void Desktopmodel::cropPage (const QModelIndex &index, int pagenum,
      const QRectF &area, bool whole)
   {
   _modelconv->assertIsSource (0, &index, 0);

   if (canTellApart (QModelIndexList () << index))
      _undo->push (new UCCropPage (this, index, pagenum, area, whole));
   }


void Desktopmodel::setCover (const QModelIndex &index, int pagenum,
                             const Pagecover &cover)
   {
   _modelconv->assertIsSource (0, &index, 0);

   // nothing to do, nor to undo, if the page has that cover already
   Pagecover now;

   if (!getPageCover (index, pagenum, now) && now == cover)
      return;
   if (canTellApart (QModelIndexList () << index))
      _undo->push (new UCSetCover (this, index, pagenum, cover));
   }


void Desktopmodel::renamePage (const QModelIndex &index, QString newname)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);

   if (f && f->pageTitle (-1) != newname
       && canTellApart (QModelIndexList () << index))
      _undo->push (new UCRenamePage (this, index, newname));
   }


void Desktopmodel::addRepository (QString dir_path)
   {
   _undo->push (new UCAddRepository (this, dir_path));
   }

void Desktopmodel::removeRepository (QString dir_path)
   {
   _undo->push (new UCRemoveRepository (this, dir_path));
   }
