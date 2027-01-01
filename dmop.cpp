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
   File:       dmop.cpp
   Started:    26/6/09

   This file contains operations relating to Desktopmodel.
   These operations are typically invoked by the undo system in desktopundo
*/

#include <QApplication>
#include <QClipboard>
#include <QDataStream>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>
#include <QJsonObject>
#include <QMimeData>
#include "wasm/noprocess.h"
#include <QUrl>

#include "blockwatch.h"
#include "desklayout.h"
#include "desktopmodel.h"
#include "desk.h"
#include "file.h"
#include "backgroundwork.h"
#include "ocr.h"
#include "ocrpage.h"
#include "pagecover.h"
#include "dirmodel.h"
#include "searchindex.h"
#include <QDir>

#include "op.h"
#include "filemax.h"
#include "mailer.h"
#include "remotebackend.h"
#include "utils.h"


err_info *Desktopmodel::opUnstackFromStack (QModelIndex &src, QStringList &newnames,
      int srcpagenum, QList<pagepos_info> &pagepos)
   {
   QString newname;
   err_info *e = NULL;
   File *f = getFile (src);
   File *fnew;
   QList<File *> flist;
   int upto = 0, row;

   // remove every page from the stack except the first
   foreach (newname, newnames)
      {
      pagepos_info &pp = pagepos [upto++];

      // unstack the right number of pages from the source into a fresh stack
      CALLB (f->unstackItems (srcpagenum, pp.pagecount, true, newname, fnew, row));

      // the name asked for may be taken, or be none at all
      newnames [upto - 1] = fnew->filename ();
      if (pp.pos != pos_at_end)
         fnew->setPos (pp.pos);
      fnew->setPagenum (pp.pagenum);
      flist << fnew;
      }

   pagesLeft (f);
   buildItem (src);
   insertRows (flist, src.parent ());
   return e;
   }


err_info *Desktopmodel::opUnstackStacks (QModelIndexList &list, QModelIndex parent,
      QList<QStringList> &_newnames)
   {
   QModelIndexList newlist;
   QModelIndex ind;
   err_info *err = NULL;

   Desk *rdesk = getDesk (parent);
   if (rdesk && dynamic_cast<RemoteBackend *> (rdesk->backend ()))
      {
      auto names = std::make_shared<QList<QStringList> > ();

      err = waitForOp ("unstack", [&] (OpDone done) {
         opUnstackStacks (list, parent, names, done);
      });
      _newnames << *names;
      return err;
      }

   // work through each stack in the list
   // note that some items might only have one page, in which case we do nothing
   foreach (ind, list)
      {
      File *f = getFile (ind);
      File *fnew;
      int pagenum = 1, row;

//       printf ("unstack %s, row %d\n", f->filename ().latin1 (), ind.row ());

      QList<File *> flist;
      QStringList stack_names;

      CALL(f->load());
      // remove every page from the stack except the first
      while (f->pagecount () > 1)
         {
         // for each new page, create a fresh stack
         err = f->unstackItems (0, 1, true, "", fnew, row, pagenum++);
         if (err)
            break;
         stack_names << fnew->filename ();
         flist << fnew;
         }

      // we leave one page on the original stack
//       printf ("unstack done, row %d, flist size = %d\n", ind.row (), flist.size ());
      if (flist.size ())   // any pages unstacked?
         {
         pagesLeft (f);
         buildItem (ind);
         insertRows (flist, parent);
         }
      _newnames << stack_names;
      }
   return err;
   }


err_info *Desktopmodel::opStackStacks (QModelIndex &index, QModelIndexList &list, int &pagenum)
   {
   QList<QModelIndexList> pages_list;
   QModelIndexList dest;

   dest << index;
   pages_list << list;
   return opRestackStacks (dest, index.parent (), pages_list, pagenum);
   }



err_info *Desktopmodel::opRestackStacks (QModelIndexList &list, QModelIndex parent,
      QList<QModelIndexList> &pages_list, int &in_destpage)
   {
   QModelIndexList delete_list;
   QModelIndex ind;
   QString fname;
   err_info *e = NULL;
   int upto = 0;
   QModelIndex pind;
   int out_destpage = in_destpage; // destination page for first stack

   Desk *rdesk = getDesk (parent);
   RemoteBackend *remote = rdesk
         ? dynamic_cast<RemoteBackend *> (rdesk->backend ()) : nullptr;

   if (remote)
      {
      auto page = std::make_shared<int> (in_destpage);

      e = waitForOp ("stack", [&] (OpDone done) {
         opRestackStacks (list, parent, pages_list, page, done);
      });
      in_destpage = *page;
      return e;
      }


   // work through each stack in the list
   foreach (ind, list)
      {
      File *f = getFile (ind);
//       File *fnew;
//       int pagenum = 1;
      int destpage = in_destpage == -1 ? f->pagenum () : in_destpage;

      if (out_destpage == -1)
         out_destpage = destpage;
      QList<File *> flist;

      // add each page back onto the stack
      int old_pagenum = f->pagenum ();
      foreach (pind, pages_list [upto])
         {
         if (pind != QModelIndex ())   // not empty
            {
            File *pdel = getFile (pind);

            // get page to stack to, and work out where the next lot will go
            f->setPagenum (destpage);
            destpage += pdel->pagecount ();

            // stack this page, and remember to remove from model later
            CALLB (f->stackItem (pdel));
            delete_list << pind;
            }
         }
      f->setPagenum (old_pagenum);

      buildItem (ind);
      upto++;
      }

   // record destination page
   in_destpage = out_destpage;

   // we lose the original error
   err_info *e2 = opDeleteStacks (delete_list, parent);

   if (!e)
      e = e2;
   return e;
   }


err_info *Desktopmodel::opDuplicateStacks (QModelIndexList &list, QModelIndex parent,
      QStringList &namelist, File::e_type type, int odd_even)
   {
   QModelIndexList newlist;
   QModelIndex ind;
   QList<File *> flist;
   err_info *err = NULL;
   File *fnew, *f;
   int count;

   Desk *rdesk = getDesk (parent);
   RemoteBackend *remote = rdesk
         ? dynamic_cast<RemoteBackend *> (rdesk->backend ()) : nullptr;

   /* a server converts or copies the stack in place, or else a copy is
      converted here and uploaded */
   if (remote)
      {
      auto names = std::make_shared<QStringList> ();

      err = waitForOp ("duplicate", [&] (OpDone done) {
         opDuplicateStacks (list, parent, names, type, odd_even, done);
      });
      namelist << *names;
      return err;
      }

   // duplicate each stack, creating a list of new files
   QString opname = type == File::Type_other ? tr ("Copy files") :
      QString (tr ("Convert to %1")).arg (File::typeName (type));
   count = type == File::Type_other ? list.size () : listPagecount (list);
   Operation op (opname, count, 0);

   // a conversion stops between pages; a plain copy is over too soon
   op.setCancellable (type != File::Type_other);
   foreach (ind, list)
      {
      f = getFile (ind);
      CALL(f->load());
      err = f->duplicateAny (type, odd_even, op, fnew);
      if (err)
         break;
      flist << fnew;
      namelist << fnew->filename ();
      }

   // insert the files
   insertRows (flist, parent);
   return err;
   }


err_info *Desktopmodel::opUnfoldBooklets (QModelIndexList &list,
      QModelIndex parent, QStringList &namelist)
   {
   QList<File *> flist;
   err_info *err = NULL;
   QModelIndex ind;
   File *fnew, *f;

   // each booklet page splits into two, so the work is twice the page count
   Operation op (tr ("Unfold booklet"), 2 * listPagecount (list), 0);

   op.setCancellable (true);
   Desk *rdesk = getDesk (parent);
   RemoteBackend *remote = rdesk
         ? dynamic_cast<RemoteBackend *> (rdesk->backend ()) : nullptr;

   /* a server which converts unfolds a booklet in place, or else a copy
      is unfolded here and uploaded */
   if (remote)
      {
      auto names = std::make_shared<QStringList> ();

      err = waitForOp ("unfold", [&] (OpDone done) {
         opUnfoldBooklets (list, parent, names, done);
      });
      namelist << *names;
      return err;
      }

   foreach (ind, list)
      {
      f = getFile (ind);
      CALL (f->load ());
      err = f->unfoldBooklet (op, fnew);
      if (err)
         break;
      flist << fnew;
      namelist << fnew->filename ();
      }

   // insert the files
   insertRows (flist, parent);
   return err;
   }


err_info *Desktopmodel::opDeleteStack (QModelIndex &index)
   {
   QModelIndexList list;   // list of indexes to delete

   list << index;
   return opDeleteStacks (list, index.parent ());
   }


err_info *Desktopmodel::opDeleteStacks (QModelIndexList &list, QModelIndex parent)
   {
   err_info *e = NULL;
   QModelIndex ind;
   QModelIndexList del_list;   // list of indexes to delete
//    Desk *desk = getDesk (parent);

   for (const QModelIndex &first : list)
      if (getFile (first))
         {
         if (remoteForFile (getFile (first)))
            return waitForOp ("delete", [&] (OpDone done) {
               opDeleteStacks (list, parent, done);
            });
         break;
         }
//    _model_invalid = true;
   foreach (ind, list) if (getFile (ind))
      {
      File *f = getFile (ind);

      CALLB (f->remove ());
      del_list << ind;
      }

   // sort in reverse order so the row numbers don't change on us
   sortForDelete (del_list);
   foreach (ind, del_list)
      removeRow (ind.row (), ind.parent ());
//       delete desk->takeAt (ind.row ());
//    _model_invalid = false;

   return e;
   }


err_info *Desktopmodel::opTrashStacks (QModelIndexList &list, QModelIndex parent,
      QStringList &trashlist, QString &dest, bool copy)
   {
   err_info *e = NULL;
   QModelIndex ind;
   Desk *desk = getDesk (parent);
   QModelIndexList del_list;   // list of indexes to delete

//    savePersistentIndexes ();
//    emit layoutAboutToBeChanged();

   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (remote)
      {
      auto names = std::make_shared<QStringList> ();

      e = waitForOp ("trash", [&] (OpDone done) {
         opTrashStacks (list, parent, names, dest, copy, done);
      });
      trashlist = *names;
      return e;
      }

   if (dest.isEmpty ())
      dest = desk->trashdir ();
   if (dest.isEmpty ())
      return err_make (ERRFN, ERR_no_trash_directory_is_defined);

   // we don't know how many rows will be removed, so let's say all of them for now
//    beginRemoveRows (parent, 0, rowCount (parent));
//    _model_invalid = true;
   foreach (ind, list)
      {
      File *f = getFile (ind);
      QString trashname;

      // skip missing items
      if (!ind.isValid ())
         continue;
      // printf ("   row %d: %p, delete %s\n", ind.row (), f,
                  // f->filename ().toLatin1 ().constData());
      QString from = f->pathname ();

      e = f->move (dest, trashname, copy);
      if (e)
         break;
      if (!copy)
         emit stackMoved (from, QDir (dest).filePath (trashname));
      del_list << ind;
//       removeRow (ind.row (), ind.parent ());
      trashlist << trashname;
      }
   if (!copy)
      {
      sortForDelete (del_list);
      foreach (ind, del_list)
         {
         Q_ASSERT (ind.isValid ());
         removeRows (ind.row (), 1, parent);
         }
      }

   /* if we have the destination desk loaded, alert it about the new files */
   addFilesToDesk (dest, trashlist);

   /** this seems to be a bad idea as it causes a crash in the proxy.We are not
       actually sorting the model, so perhaps we shouldn't emit it anyway. Not
       emitting it doesn't seem to cause any problem */
//    emit layoutChanged();
   return e;
   }


err_info *Desktopmodel::opUntrashStacks (QStringList &trashlist, QModelIndex parent,
         QStringList &filenames, QList<pagepos_info> *pagepos, QString &src, bool copy)
   {
   Desk *desk = getDesk (parent);
   QModelIndexList list;
   QString trashname;
   File *fnew;
   err_info *e = NULL;
   QList<File *> flist;
   int i;

   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (remote)
      {
      auto names = std::make_shared<QStringList> (filenames);

      e = waitForOp ("untrash", [&] (OpDone done) {
         opUntrashStacks (trashlist, parent, names,
                          pagepos ? *pagepos : QList<pagepos_info> (),
                          pagepos != nullptr, src, copy, done);
      });
      filenames = *names;
      return e;
      }

   /* the source desk, if loaded, still has the files open: let go of
      them so they can be renamed */
   if (!copy && !src.isEmpty ())
      releaseFilesInDesk (src, trashlist);

   /* first, move all the trashed files back into the current directory,
      creating a list of the new File * records thus created. If
      an error occurs, stop where we got up to (with the one that caused
      an error not added). For a copy, we just remove from the trash */
   for (i = 0; i < trashlist.size (); i++)
      {
      trashname = trashlist [i];
      QString fname = filenames [i];
      QString todir = pagepos ? (*pagepos) [i].dir : QString ();
      // printf ("undelete %s to %s\n", trashname.toLatin1 ().constData(),
              // fname.toLatin1 ().constData());
      if (src.isEmpty ())
         e = copy
            ? desk->deleteFromTrash (trashname)
            : desk->moveFromTrash (trashname, fname, fnew, todir);
      else
         e = copy
            ? desk->deleteFromDir (src, trashname)
            : desk->moveFromDir (src, trashname, fname, fnew, todir);
      if (e)
         break;
      if (!copy)
         emit stackMoved (QDir (src.isEmpty () ? desk->trashdir () : src)
                             .filePath (trashname), fnew->pathname ());

      // if we have position/page number information, restore it
      if (!copy && pagepos)
         {
         fnew->setPos ((*pagepos) [i].pos);
         fnew->setPagenum ((*pagepos) [i].pagenum);
         }
      filenames [i] = fname;  // update the filename
      flist << fnew;
      }

   if (!copy)
      insertRows (flist, parent);

   /* if we have the source desk loaded, alert it about the removed files */
   removeFilesFromDesk (src, trashlist);

   return e;
   }


void Desktopmodel::showMoved (const QString &path, const QPoint &pos,
                              int pagenum)
   {
   QFileInfo fi (path);
   QModelIndex parent = deskFromDirname (fi.path ());
   int row;

   // with its folder not loaded, there is just the record of its layout
   if (!parent.isValid ())
      {
      DeskLayout layout (fi.path ());

      if (pos != pos_at_end && layout.read ())
         {
         layout.setPos (fi.fileName (), pos);
         layout.write ();
         }
      return;
      }

   Desk *desk = getDesk (parent);

   if (desk->findFile (fi.fileName (), row))
      return;
   desk->advance ();

   File *fnew = desk->createFile (desk->dir (), fi.fileName ());

   // a JPEG stack's other pages are files of their own
   fnew->gatherPages ();
   desk->newFile (fnew);
   if (pos != pos_at_end)
      fnew->setPos (pos);
   fnew->setPagenum (pagenum);

   QList<File *> flist {fnew};

   insertRows (flist, parent);
   }


bool Desktopmodel::opMakeFolder (const QString &path)
   {
   return _dirmodel && _dirmodel->makeFolder (path);
   }


bool Desktopmodel::opRemoveFolder (const QString &path)
   {
   if (!_dirmodel || QDir::cleanPath (_dirPath) == path)
      return false;

   /* it may have been shown since it was made. Its desk stays, with nothing
      on it, in case the folder is made again */
   QModelIndex ind = deskFromDirname (path);

   if (ind.isValid ())
      getDesk (ind)->flush ();
   return _dirmodel->removeFolder (path);
   }


err_info *Desktopmodel::opFileStack (StackMove &move)
   {
   const QString from = QDir::cleanPath (move.from);
   const QFileInfo was (from), want (QDir::cleanPath (move.to));
   const QString dir = was.path (), dest = want.path ();
   const bool same = dir == dest;
   QPoint pos = pos_at_end;     // where it was
   int pagenum = 0;

   if (!was.isFile ())
      return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (from));
   if (!QFileInfo (dest).isDir ())
      return err_make (ERRFN, ERR_directory_not_found1, qPrintable (dest));

   /* the stack as it is on the disk, with every file it is held in: one
      which is shown may not have been looked through yet */
   File::e_type type = File::typeFromName (was.fileName ());
   std::unique_ptr<File> disk (File::createFile (dir + "/", was.fileName (),
                                                 nullptr, type));

   disk->gatherPages ();

   const QStringList names = disk->files ();
   QString ext, base = removeExtension (want.fileName (), ext);
   QString stem, page_ext;
   int page;
   bool taken = false;

   // a JPEG stack's name does not include the number of its page
   if (type == File::Type_jpeg
       && File::decodePageNumber (want.fileName (), stem, page, page_ext))
      base = stem;

   // see if there is one there with the name wanted, as moveFiles() gives it
   for (const QString &name : names)
      {
      QString file = type == File::Type_jpeg
            && File::decodePageNumber (name, stem, page, page_ext)
         ? QString ("%1" UTIL_PAGE_PREFIX "%2.%3").arg (base).arg (page + 1)
              .arg (page_ext)
         : base + ext;

      taken |= QFileInfo::exists (dest + "/" + file);
      }
   if (taken)
      base = util_findNextFilename (base, dest + "/", ext);
   disk.reset ();

   // each desk which has it: its folder's, and the results of a search
   QList<File *> files;

   for (Desk *desk : _desks)
      for (File *f : desk->files ())
         if (f->filename () == was.fileName ()
             && QDir::cleanPath (f->pathname ()) == from)
            files << f;

   QStringList moved;

      {
      // the render thread may be reading from it
      QMutexLocker locker (&_imageMutex);

      for (File *f : files)
         CALL (f->release ());
      CALL (File::moveFiles (names, dir, dest, base, false, moved));

      // a JPEG stack knows the name of each page, so is made again below
      if (type != File::Type_jpeg)
         for (File *f : files)
            if (same || f->desk ()->isResults ())
               f->movedTo (dest + "/", moved.first ());
      }

   move.to = dest + "/" + moved.first ();

   bool loaded = false;

   for (File *f : files)
      {
      Desk *desk = f->desk ();
      QModelIndex parent = index (_desks.indexOf (desk), 0, QModelIndex ());
      int row = desk->files ().indexOf (f);

      if (!desk->isResults ())
         {
         loaded = true;
         pos = f->pos ();
         pagenum = f->pagenum ();
         if (!same)
            {
            removeRows (row, 1, parent);
            continue;
            }
         }
      if (type != File::Type_jpeg)
         {
         buildItem (index (row, 0, parent));
         desk->dirty ();
         continue;
         }

      renewFile (desk, row, dest + "/", moved.first (), f->pagenum ());
      }

   // where a folder is not loaded, there is just the record of its layout
   if (!loaded)
      {
      DeskLayout layout (dir);

      if (layout.read ())
         {
         if (!layout.pos (was.fileName (), &pos))
            pos = pos_at_end;
         if (same)
            {
            layout.rename (was.fileName (), moved.first ());
            layout.write ();
            }
         }
      }
   if (!same)
      showMoved (move.to, move.pos, pagenum);
   move.pos = pos;
   emit stackMoved (from, move.to);
   return NULL;
   }


void Desktopmodel::renewFile (Desk *desk, int row, const QString &dir,
                              const QString &name, int pagenum)
   {
   QModelIndex parent = index (_desks.indexOf (desk), 0, QModelIndex ());
   File *fnew = desk->createFile (dir, name);

   fnew->gatherPages ();
   fnew->setPos (desk->getFile (row)->pos ());
   fnew->setPagenum (pagenum);
   removeRows (row, 1, parent);
   desk->insertAt (row, fnew);
   beginInsertRows (parent, row, row);
   desk->updateRowCount ();
   endInsertRows ();
   buildItem (index (row, 0, parent));
   }


void Desktopmodel::renewCopies (const QString &dir, const QStringList &names)
   {
   if (dir.isEmpty () || isRemoteDir (dir))
      return;

   const QString folder = QDir::cleanPath (dir);

   for (const QString &name : names)
      emit stackChanged (folder + "/" + name);
   for (Desk *desk : _desks)
      {
      if (QDir::cleanPath (desk->dir ()) == folder)
         continue;
      for (int row = desk->rowCount () - 1; row >= 0; row--)
         {
         File *f = desk->getFile (row);
         const QString name = f->filename ();

         if (!names.contains (name)
             || QFileInfo (QDir::cleanPath (f->pathname ())).path () != folder)
            continue;
         if (QFileInfo (folder + "/" + name).isFile ())
            renewFile (desk, row, folder + "/", name, 0);
         else
            removeRows (row, 1, index (_desks.indexOf (desk), 0,
                                       QModelIndex ()));
         }
      }
   }


QModelIndex Desktopmodel::loadDesk (const QString &dir)
   {
   const QString path = QDir::cleanPath (dir);
   QModelIndex ind = deskFromDirname (path);
   QString root = activityRoot (path);

   if (ind.isValid () || root.isEmpty () || !QFileInfo (path).isDir ())
      return ind;

   root = QDir::cleanPath (root);

   Desk *desk = new Desk (path + "/", root + "/");

   desk->setDebugLevel (_debug_level);
   desk->addFiles (path + "/", nullptr);
   beginInsertRows (QModelIndex (), _desks.size (), _desks.size ());
   _desks << desk;
   endInsertRows ();
   return index (_desks.size () - 1, 0, QModelIndex ());
   }


void Desktopmodel::opMoveStacks (QModelIndexList &list, QModelIndex parent,
      QList<QPoint> &newpos)
   {
   Desk *desk = getDesk (parent);
   QModelIndex ind;
   int i = 0;

   foreach (ind, list) if (ind.isValid ())
      {
      getFile (ind)->setPos (newpos [i++]);
      emit dataChanged (ind, ind);
      }
   desk->dirty ();

   /* positions on a remote desk are shared through the server's desk
      file; push them at once so other clients see the new layout */
   if (desk->isRemote ())
      desk->flush ();
   }


err_info *Desktopmodel::opUnstackPage (QModelIndex &ind, int &pagenum,
      bool remove, QString &newname)
   {
   File *fnew, *f = getFile (ind);
   err_info *e = NULL;
   int row;

   if (pagenum == -1)
      pagenum = f->pagenum ();

   if (remoteForFile (f))
      {
      auto page = std::make_shared<int> (pagenum);
      auto name = std::make_shared<QString> (newname);

      e = waitForOp ("unstack", [&] (OpDone done) {
         opUnstackPage (ind, page, remove, name, done);
      });
      pagenum = *page;
      newname = *name;
      return e;
      }

   if ((!remove || f->pagecount () > 1)
      && (e = f->unstackItems (pagenum, 1, remove, "", fnew, row, 1), !e))
      {
      newname = fnew->filename ();
      // if removing, update the view of the source stack
      if (remove)
         {
         pagesLeft (f);
         buildItem (ind);
         }
      QModelIndexList list;
      newItem (row, ind.parent (), list);
      }
   return e;
   }


err_info *Desktopmodel::opUpdateAnnot (QModelIndex &ind, QHash<int, QString> &updates)
   {
   return waitForOp ("annotation", [&] (OpDone done) {
      opUpdateAnnot (ind, updates, done);
   });
   }


void Desktopmodel::opUpdateAnnot (const QModelIndex &ind,
                                  const QHash<int, QString> &updates,
                                  OpDone done)
   {
   _modelconv->assertIsSource (ind.model (), &ind, 0);
   File *f = getFile (ind);
   QHash<int, QString> changes = updates;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         Desk *desk = f->desk ();
         QString dir = desk->dir ();
         QString fname = f->filename ();
         QJsonObject wire;

         for (auto it = updates.constBegin (); it != updates.constEnd ();
              ++it)
            wire [File::annotWireName ((File::e_annot)it.key ())]
                  = it.value ();
         remote->updateAnnotations (desk->repoName (),
                                    remoteStackPath (desk, f), wire, this,
                                    [this, dir, fname, changes, done] (
                                       const RemoteBackend::Result &result) {
            if (_closing)
               return;      // the model is going, with what it showed
            if (!result.ok)
               {
               done (err_make (ERRFN, ERR_remote_op_failed2, "annotation",
                               qPrintable (result.error)));
               return;
               }

            /* A stack held a page at a time keeps its annotations in
               info.json, so fetch that again: 50KB, and it cannot drift
               from the server.  A stack fetched whole is mirrored, so the
               annotations pane shows the new values without a refetch. */
            QModelIndex ind = stackFor (dir, fname);
            File *f = getFile (ind);
            QHash<int, QString> updates = changes;

            if (f && sparseFor (f, remoteForFile (f), f->desk ()))
               stackChangedLater (ind, QList<int> () << -1);
            else if (f && f->remoteChecked ())
               {
               f->putAnnot (updates);
               f->flush ();
               }
            done (NULL);
         });
         return;
         }

      f->putAnnot (changes);
      f->flush ();
      }
   done (NULL);
   }



err_info *Desktopmodel::opDeletePages (QModelIndex &ind, QBitArray &pages,
      QByteArray &del_info, int &count)
   {
   auto info = std::make_shared<QByteArray> (del_info);
   auto num = std::make_shared<int> (count);
   err_info *e = waitForOp ("page delete", [&] (OpDone done) {
      opDeletePages (ind, pages, info, num, done);
   });

   del_info = *info;
   count = *num;
   return e;
   }


void Desktopmodel::opDeletePages (const QModelIndex &ind,
                                  const QBitArray &pages,
                                  std::shared_ptr<QByteArray> del_info,
                                  std::shared_ptr<int> count, OpDone done)
   {
   File *f = getFile (ind);
   err_info *e = NULL;
   QBitArray which = pages;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         Desk *desk = f->desk ();
         QString dir = desk->dir ();
         QString fname = f->filename ();
         QList<int> pageList;

         for (int i = 0; i < pages.size (); i++)
            if (pages.testBit (i))
               pageList << i + 1;

         remote->deletePages (desk->repoName (), remoteStackPath (desk, f),
                              pageList, this,
                              [this, dir, fname, which, pageList, del_info,
                               count, done] (
                                 const RemoteBackend::Result &result) {
            if (_closing)
               return;      // the model is going, with what it showed
            if (!result.ok)
               {
               done (err_make (ERRFN, ERR_remote_op_failed2, "page delete",
                               qPrintable (result.error)));
               return;
               }

            /* The undo record's blob carries the server's token alongside
               any local recovery data, so opUndeletePages() can restore
               both sides */
            QString undoId = result.json ().value ("undoId").toString ();
            QModelIndex ind = stackFor (dir, fname);
            File *f = getFile (ind);
            RemoteBackend *remote = f ? remoteForFile (f) : nullptr;
            QByteArray localInfo;
            err_info *e = NULL;

            *count = pageList.size ();
            if (f && remote)
               {
               pagesLeft (f);
               /* A stack held a page at a time is fetched again, since its
                  pages have been renumbered.  A stack fetched whole has
                  the removal mirrored onto the cached copy, so the view
                  stays in step without a refetch; one not fetched yet is
                  fetched afresh when next read */
               if (sparseFor (f, remote, f->desk ()))
                  stackChangedLater (ind, QList<int> ());
               else if (f->remoteChecked () && f->pagecount ())
                  {
                  QBitArray bits = which;

                  e = f->removePages (bits, localInfo, *count);
                  buildItem (ind);
                  }
               else
                  {
                  remote->invalidateCachedFile (f->desk ()->repoName (),
                                                remoteStackPath (f->desk (),
                                                                 f));
                  f->setRemoteChecked (false);
                  }
               }
            del_info->clear ();
            QDataStream ds (del_info.get (), QIODevice::WriteOnly);
            ds << undoId << localInfo;
            done (e);
         });
         return;
         }

      e = f->removePages (which, *del_info, *count);
      pagesLeft (f);
      buildItem (ind);
      getDesk (ind.parent ())->dirty ();
      }
   done (e);
   }


void Desktopmodel::opReorderPages (const QModelIndex &ind,
                                   const QVector<int> &order, OpDone done)
   {
   File *f = getFile (ind);
   err_info *e = NULL;

   if (f && remoteForFile (f))
      e = err_make (ERRFN, ERR_remote_op_failed2, "page reorder",
                    "the server cannot reorder pages");
   else if (f)
      {
      e = f->reorderPages (order);
      if (!e)
         {
         /* whoever shows the pages moves them; the stack itself only needs
            its preview brought up to date */
         emit pagesReordered (ind, order);
         _minor_change = true;
         buildItem (ind);
         _minor_change = false;
         getDesk (ind.parent ())->dirty ();
         }
      }
   done (e);
   }


err_info *Desktopmodel::opUndeletePages (QModelIndex &ind, QBitArray &pages,
      QByteArray &del_info, int count)
   {
   auto info = std::make_shared<QByteArray> (del_info);

   return waitForOp ("page undelete", [&] (OpDone done) {
      opUndeletePages (ind, pages, info, count, done);
   });
   }


void Desktopmodel::opUndeletePages (const QModelIndex &ind,
                                    const QBitArray &pages,
                                    std::shared_ptr<QByteArray> del_info,
                                    int count, OpDone done)
   {
   File *f = getFile (ind);
   err_info *e = NULL;
   QBitArray which = pages;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         Desk *desk = f->desk ();
         QString dir = desk->dir ();
         QString fname = f->filename ();
         QString undoId;
         QByteArray localInfo;
         QDataStream ds (del_info.get (), QIODevice::ReadOnly);

         ds >> undoId >> localInfo;
         remote->undeletePages (desk->repoName (), remoteStackPath (desk, f),
                                undoId, this,
                                [this, dir, fname, which, localInfo, count,
                                 done] (
                                   const RemoteBackend::Result &result) {
            if (_closing)
               return;      // the model is going, with what it showed
            if (!result.ok)
               {
               done (err_make (ERRFN, ERR_remote_op_failed2,
                               "page undelete", qPrintable (result.error)));
               return;
               }

            QModelIndex ind = stackFor (dir, fname);
            File *f = getFile (ind);
            RemoteBackend *remote = f ? remoteForFile (f) : nullptr;
            err_info *e = NULL;

            // as in opDeletePages()
            if (f && remote)
               {
               if (sparseFor (f, remote, f->desk ()))
                  stackChangedLater (ind, QList<int> ());
               else if (f->remoteChecked () && !localInfo.isEmpty ())
                  {
                  QBitArray bits = which;
                  QByteArray info = localInfo;

                  e = f->restorePages (bits, info, count);
                  buildItem (ind);
                  }
               else
                  {
                  remote->invalidateCachedFile (f->desk ()->repoName (),
                                                remoteStackPath (f->desk (),
                                                                 f));
                  f->setRemoteChecked (false);
                  }
               }
            done (e);
         });
         return;
         }

      e = f->restorePages (which, *del_info, count);
      buildItem (ind);
      }
   done (e);
   }


void Desktopmodel::opChangeDir (QString &dirPath, QString &rootPath)
   {
   QModelIndex ind = showDir(dirPath, rootPath, nullptr);
   emit dirChanged (dirPath, ind);
   }


err_info *Desktopmodel::opRenameStack (const QModelIndex &index, QString &newname)
   {
   return waitForOp ("rename", [&] (OpDone done) {
      opRenameStack (index, newname, done);
   });
   }


void Desktopmodel::opRenameStack (const QModelIndex &index,
                                  const QString &newname, OpDone done)
   {
   File *f = getFile (index);
   err_info *e = NULL;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         Desk *desk = f->desk ();
         QString dir = desk->dir ();
         QString oldname = f->filename ();

         remote->renameStack (desk->repoName (), remoteStackPath (desk, f),
                              newname, true, this,
                              [this, dir, oldname, newname, done] (
                                 const RemoteBackend::Result &result) {
            if (_closing)
               return;      // the model is going, with what it showed
            if (!result.ok)
               {
               done (err_make (ERRFN, ERR_remote_op_failed2, "rename",
                               qPrintable (result.error)));
               return;
               }

            /* carry the cached copy (and its validator) over to the new
               name, then update the file object to match the server */
            QModelIndex ind = stackFor (dir, oldname);
            File *f = getFile (ind);

            if (f)
               {
               QString oldCache = f->pathname ();

               f->updateFilename (result.json ().value ("name")
                                     .toString (newname));
               QFile::rename (oldCache, f->pathname ());
               QFile::rename (oldCache + ".etag", f->pathname () + ".etag");
               buildItem (ind);
               }
            done (NULL);
         });
         return;
         }

      QString name = newname;

      e = f->rename (name, true);
      buildItem (index);
      getDesk (index.parent ())->dirty ();
      }
   done (e);
   }


err_info *Desktopmodel::opRenamePage (const QModelIndex &index, int pagenum, QString &newname)
   {
   return waitForOp ("rename page", [&] (OpDone done) {
      opRenamePage (index, pagenum, newname, done);
   });
   }


void Desktopmodel::opRenamePage (const QModelIndex &index, int pagenum,
                                 const QString &newname, OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;
   QString name = newname;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         Desk *desk = f->desk ();
         QString dir = desk->dir ();
         QString fname = f->filename ();

         remote->renamePage (desk->repoName (), remoteStackPath (desk, f),
                             pagenum + 1, newname, this,
                             [this, dir, fname, pagenum, newname, done] (
                                const RemoteBackend::Result &result) {
            if (_closing)
               return;      // the model is going, with what it showed
            if (!result.ok)
               {
               done (err_make (ERRFN, ERR_remote_op_failed2, "page rename",
                               qPrintable (result.error)));
               return;
               }

            QModelIndex ind = stackFor (dir, fname);
            File *f = getFile (ind);
            QString name = newname;

            if (!f)
               {
               done (NULL);
               return;
               }

            /* a stack held a page at a time has the title in both the
               page file and info.json, so both are fetched again */
            if (sparseFor (f, remoteForFile (f), f->desk ()))
               {
               stackChangedLater (ind, QList<int> () << pagenum);
               f->setPagenum (pagenum);
               done (NULL);
               return;
               }

            /* mirror the change onto the cached copy so the page view
               stays in step without a refetch */
            if (pagenum >= 0 && pagenum < f->pagecount ())
               {
               f->renamePage (pagenum, name);
               f->setPagenum (pagenum);
               }
            buildItem (ind);
            done (NULL);
         });
         return;
         }

      if (pagenum >= 0 && pagenum < f->pagecount ()) // which it should be!
         {
         e = f->renamePage (pagenum, name);
         f->setPagenum (pagenum);
         }
      buildItem (index);
      }
   done (e);
   }


err_info *Desktopmodel::opTransformPage (const QModelIndex &index,
      int pagenum, File::e_transform op)
   {
   return waitForOp ("transform", [&] (OpDone done) {
      opTransformPage (index, pagenum, op, done);
   });
   }


void Desktopmodel::opTransformPage (const QModelIndex &index, int pagenum,
                                    File::e_transform op, OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;

   /* A remote stack opens as a stub whose pages aren't reachable here,
      so ask the server that holds it to do the transform instead. */
   Desk *desk = f ? f->desk () : NULL;
   if (desk)
      {
      RemoteBackend *remote = dynamic_cast<RemoteBackend *> (desk->backend ());
      if (remote)
         {
         opTransformPageRemote (f, desk, remote, pagenum, op, done);
         return;
         }
      }

   if (f)
      {
      /* the file may not have been loaded yet, in which case it reports
         no pages and the transform would be silently skipped */
      f->load ();
      if (!f->pagecount ())
         /* an empty stack has nothing to transform; this also happens
            for stacks whose pages are not accessible, such as those in
            a remote repository */
         e = err_make (ERRFN, ERR_stack_has_no_pages);
      else if (pagenum == -1)
         {
         // transform every page of the stack
         for (int page = 0; !e && page < f->pagecount (); page++)
            e = f->transformPage (page, op);

         /* the page view refreshes through pageContentChanged(), so
            mark the item update as minor to avoid it also doing a full
            rebuild, which loses the page selection */
         _minor_change = true;
         buildItem (index);
         _minor_change = false;
         if (!e)
            emit pageContentChanged (index, -1);
         }
      else if (pagenum >= 0 && pagenum < f->pagecount ())
         {
         e = f->transformPage (pagenum, op);
         f->setPagenum (pagenum);
         _minor_change = true;
         buildItem (index);
         _minor_change = false;
         if (!e)
            emit pageContentChanged (index, pagenum);
         }
      else
         e = f->not_impl ();
      }
   done (e);
   }


void Desktopmodel::opCropPage (const QModelIndex &index, int pagenum,
                               const QRectF &area, bool whole,
                               std::shared_ptr<QByteArray> undo, OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         opCropPageRemote (f, f->desk (), remote, pagenum, area, whole,
                           undo, done);
         return;
         }
      f->load ();
      if (!f->pagecount ())
         e = err_make (ERRFN, ERR_stack_has_no_pages);
      else if (pagenum >= f->pagecount ())
         e = f->not_impl ();
      else
         {
         e = f->cropPages (pagenum, area, *undo, whole);
         if (pagenum >= 0)
            f->setPagenum (pagenum);

         // as in opTransformPage()
         _minor_change = true;
         buildItem (index);
         _minor_change = false;
         if (!e)
            emit pageContentChanged (index, pagenum);
         }
      }
   done (e);
   }


void Desktopmodel::opUncropPage (const QModelIndex &index, int pagenum,
                                 std::shared_ptr<QByteArray> undo, OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;

   if (f)
      {
      RemoteBackend *remote = remoteForFile (f);

      if (remote)
         {
         opUncropPageRemote (f, f->desk (), remote, pagenum, undo, done);
         return;
         }
      e = f->uncropPages (*undo);
      _minor_change = true;
      buildItem (index);
      _minor_change = false;
      if (!e)
         emit pageContentChanged (index, pagenum);
      }
   done (e);
   }


err_info *Desktopmodel::getPageCrop (const QModelIndex &index, int pagenum,
                                     QRect &rect) const
   {
   File *f = getFile (index);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   rect = QRect ();
   if (!f)
      return File::not_impl ();

   /* a stack on a server is a copy here, which shows what the server's
      does, so it says whether the page is cropped; but the server must
      be able to crop it afresh, and a page not yet fetched is not asked
      for */
   if (remote)
      {
      Filemax *max = dynamic_cast<Filemax *> (f);

      if (!remote->hasRecrop () || !f->valid ()
          || (max && max->isSparse () && !max->hasPage (pagenum)))
         return File::not_impl ();
      }
   return f->getPageCrop (pagenum, rect);
   }


err_info *Desktopmodel::getWholeImage (const QModelIndex &index, int pagenum,
                                       QImage &image, QSize &size) const
   {
   QMutexLocker locker (&_imageMutex);
   File *f = getFile (index);
   QSize true_size;
   int bpp;

   if (!f || !f->valid ())
      return File::not_impl ();
   return f->getWholeImage (pagenum, image, size, true_size, bpp);
   }


err_info *Desktopmodel::getPageCover (const QModelIndex &index, int pagenum,
                                      Pagecover &cover) const
   {
   File *f = getFile (index);
   QMap<QString, QString> props;

   cover = Pagecover ();

   /* a stack on a server is a copy here, so what it holds is not
      necessarily what the server has */
   if (!f || remoteForFile (f))
      return File::not_impl ();
   CALL (f->getPageProps (pagenum, props));
   cover = Pagecover::fromProps (props);
   return NULL;
   }


bool Desktopmodel::canKeepPageProps (const QModelIndex &index,
                                     QString *why) const
   {
   File *f = getFile (index);
   QMap<QString, QString> props;
   err_info *err = NULL;

   if (f && remoteForFile (f))
      {
      if (why)
         *why = tr ("A stack on a server cannot have a cover yet");
      return false;
      }
   if (f)
      {
      f->load ();
      err = f->pagecount () ? f->getPageProps (0, props) : NULL;
      }
   if (!f || (err && err->errnum == ERR_no_available_for_this_file_type))
      {
      if (why)
         *why = tr ("Only a .max stack can have a cover");
      return false;
      }
   return true;
   }


err_info *Desktopmodel::putPageProps (File *f, const QModelIndex &index,
                                      const PagePropsMap &props)
   {
   err_info *err = NULL;

   for (auto it = props.constBegin (); !err && it != props.constEnd (); ++it)
      {
      err = f->putPageProps (it.key (), it.value ());
      if (!err)
         emit pagePropsChanged (index, it.key ());
      }

   /* the desk shows a stack by its cover, so look for it again now,
      rather than leave the stack as it was until later */
   if (!props.isEmpty ())
      {
      checkCover (index, f, true);
      if (f->pagenum () < f->pagecount ())
         updatePixmap (f);
      _minor_change = true;
      emit dataChanged (index, index);
      _minor_change = false;
      }
   return err;
   }


void Desktopmodel::opSetCover (const QModelIndex &index, int pagenum,
                               const QString &cover,
                               std::shared_ptr<PagePropsMap> old,
                               OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;

   old->clear ();
   if (f)
      {
      // see getPageCover()
      if (remoteForFile (f))
         {
         done (f->not_impl ());
         return;
         }
      f->load ();
      if (pagenum < 0 || pagenum >= f->pagecount ())
         e = err_make (ERRFN, ERR_page_number_out_of_range2, pagenum,
                       f->pagecount () - 1);

      // the cover goes on this page, and off any other
      PagePropsMap now;

      for (int page = 0; !e && page < f->pagecount (); page++)
         {
         QMap<QString, QString> props;

         e = f->getPageProps (page, props);
         if (e)
            break;

         QMap<QString, QString> want = props;

         if (page == pagenum && !cover.isEmpty ())
            want.insert (Pagecover::key, cover);
         else
            want.remove (Pagecover::key);
         if (want != props)
            {
            old->insert (page, props);
            now.insert (page, want);
            }
         }
      if (!e)
         e = putPageProps (f, index, now);

      // leave the stack as it was if that cannot be done
      if (e)
         {
         (void)putPageProps (f, index, *old);
         old->clear ();
         }
      }
   done (e);
   }


void Desktopmodel::opPutPageProps (const QModelIndex &index,
                                   std::shared_ptr<PagePropsMap> props,
                                   OpDone done)
   {
   _modelconv->assertIsSource (0, &index, 0);
   File *f = getFile (index);
   err_info *e = NULL;

   if (f && remoteForFile (f))
      e = f->not_impl ();
   else if (f)
      e = putPageProps (f, index, *props);
   done (e);
   }


RemoteBackend *Desktopmodel::remoteForFile (File *file) const
   {
   Desk *desk = file ? file->desk () : NULL;

   return desk ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;
   }


QString Desktopmodel::remoteRelDir (Desk *desk, QString dir) const
   {
   QString root = desk->rootDir ();

   if (dir.startsWith (root))
      dir = dir.mid (root.length ());
   while (dir.endsWith ('/'))
      dir.chop (1);
   if (dir.startsWith ('/'))
      dir = dir.mid (1);
   return dir;
   }


QString Desktopmodel::stackLocation (File *file) const
   {
   /* a stack on a server is where it is there, as the folder tree names
      the server, not where its copy is kept here */
   RemoteBackend *remote = remoteForFile (file);
   Desk *desk = file->desk ();

   if (!remote || !desk)
      return file->pathname ();
   return tr ("%1/%2 on %3").arg (desk->repoName (),
                                  remoteStackPath (desk, file),
                                  remote->baseUrl ().authority ());
   }


void Desktopmodel::opServerSteps (const QString &root,
                                  const QList<serverchanges::Step> &steps,
                                  Activity::e_who who,
                                  serverchanges::Done done)
   {
   QString repo, rel;
   RemoteBackend *remote = serverForDir (root, repo, rel);

   if (!remote)
      {
      serverchanges::Report report;

      report.error = tr ("The server is not connected any more");
      done (report);
      return;
      }
   serverchanges::run (remote, repo, steps, who, this,
                       [this, remote, root, repo, done] (
                          const serverchanges::Report &report) {
      if (_closing)
         return;      // the model is going, with what it showed

      QStringList folders;

      for (const serverchanges::Step &step : report.done)
         {
         if (step.kind == serverchanges::Step::S_folder)
            continue;
         for (const QString &path : {step.path, step.to})
            {
            // the copy kept here is of what it was
            remote->invalidateCachedFile (repo, path);
            remote->invalidatePageDir (repo, path);
            folders << path.section ('/', 0, -2);
            }
         }
      refreshServerDesks (remote, repo, folders);
      emit serverStepsDone (root, report.done);
      done (report);
   });
   }


QString Desktopmodel::fullPath (const QModelIndex &index) const
   {
   File *file = index.isValid () ? getFile (index) : nullptr;
   RemoteBackend *remote = file ? remoteForFile (file) : nullptr;

   if (!file)
      return QString ();
   if (!remote)
      return QDir::cleanPath (file->pathname ());
   return remote->baseUrl ().toString () + "/" + file->desk ()->repoName ()
      + "/" + remoteStackPath (file->desk (), file);
   }


QString Desktopmodel::remoteStackPath (Desk *desk, File *file) const
   {
   /* the stack's file is in the backend's cache, at its path within the
      repository; this holds whichever folder it is in, which is not the
      desk's when the desk holds the stacks a search found */
   RemoteBackend *remote = dynamic_cast<RemoteBackend *> (desk->backend ());
   QString cache = remote ? remote->cacheDirFor (desk->repoName (), QString ())
                          : QString ();
   QString path = file->pathname ();

   if (!cache.isEmpty () && path.startsWith (cache + "/"))
      return path.mid (cache.length () + 1);

   /* otherwise it is a stub at its place below the repository's root,
      or failing that, in the desk's folder.  desk->dir() and
      desk->rootDir() are absolute and both end in '/' */
   QString root = desk->rootDir ();

   if (!root.isEmpty () && path.startsWith (root))
      return path.mid (root.length ());

   QString dirInRepo = desk->dir ();
   if (dirInRepo.startsWith (root))
      dirInRepo = dirInRepo.mid (root.length ());
   if (dirInRepo.endsWith ('/'))
      dirInRepo.chop (1);
   return dirInRepo.isEmpty () ? file->filename ()
                               : dirInRepo + "/" + file->filename ();
   }


void Desktopmodel::refreshRemoteThumbnail (Desk *desk, RemoteBackend *backend,
      File *file)
   {
   connectServerSignals (backend);
   /* the page the stack is turned to, if it is known to have it */
   int pagenum = qMax (file->pagenum (), 0);
   int page = pagenum < file->knownPagecount () ? pagenum + 1 : 1;
   quint64 token = backend->fetchThumbnailAsync (desk->repoName (),
         remoteStackPath (desk, file), page, /*size=*/"small");
   _pendingThumbnails.insert (token, file);
   }


bool Desktopmodel::fetchRemoteThumbnail (File *file)
   {
   RemoteBackend *remote = remoteForFile (file);

   if (!remote)
      return false;
   Desk *desk = file->desk ();
   if (file->remoteChecked ())
      {
      Filemax *max = sparseFor (file, remote, desk);

      if (!max || max->hasPage (file->pagenum ()))
         return false;      // here to draw from
      }
   refreshRemoteThumbnail (desk, remote, file);
   return true;
   }


err_info *Desktopmodel::ocrPage (const QModelIndex &ind, int pagenum,
      QString &text)
   {
   return waitForOp ("ocr", [&] (OpDone done) {
      ocrPageLater (ind, pagenum, [&text, done] (err_info *err,
                                                 const QString &str) {
         text = str;
         done (err);
      });
   });
   }


err_info *Desktopmodel::ocrLocalPage (const QModelIndex &ind, int pagenum,
                                      QString &text)
   {
   File *f = getFile (ind);

   if (!f)
      return NULL;

   CALL (ensureContent (ind));

   QImage image;
   QSize size, trueSize;
   int bpp;
   CALL (getImage (ind, pagenum, false, image, size, trueSize, bpp));

   err_info *err;
   Ocr *ocr = Ocr::getOcr (err);

   if (!ocr)
      return err;

   // keep the page's words with it, where the stack can
   OcrPage page;

   CALL (ocr->imageToPage (image, page));
   text = page.text ();
   if (keepsOcr (f))
      {
      Activity act;

      CALL (f->putPageOcr (pagenum, page));
      act.action = Activity::A_read;
      act.path = f->pathname ();
      act.page = pagenum;
      recordActivity (act);
      }
   return NULL;
   }


err_info *Desktopmodel::askServerToRead (const QModelIndex &ind)
   {
   return waitForOp ("read", [&] (OpDone done) {
      askServerToReadLater (ind, done);
   });
   }


bool Desktopmodel::keepsOcr (File *f) const
   {
   return f && f->type () == File::Type_max && !remoteForFile (f);
   }


bool Desktopmodel::keepsFacts (File *f) const
   {
   return f && !remoteForFile (f)
      && (f->type () == File::Type_max || f->type () == File::Type_pdf);
   }


err_info *Desktopmodel::opSetFacts (const QModelIndex &index,
                                    const Docfacts &facts)
   {
   File *f = index.isValid () ? getFile (index) : nullptr;

   if (!keepsFacts (f))
      return File::not_impl ();
   CALL (f->load ());
   CALL (Docfacts::write (f, facts));

   // the index copies them when it next looks at the stack
   emit dataChanged (index, index);
   return NULL;
   }


err_info *Desktopmodel::findText (const QString &path,
      const QString &rootPath, const QString &text, Measure *meas,
      QModelIndex &found, int &count, Operation *op, bool *complete)
   {
   return waitForOp ("search", [&] (OpDone done) {
      findTextLater (path, rootPath, text, meas, op,
                     [&found, &count, complete, done] (err_info *err,
                        const QModelIndex &ind, int num, bool all) {
         found = ind;
         count = num;
         if (complete)
            *complete = all;
         done (err);
      });
   });
   }


/** Set @p root to @p rootPath without a trailing slash, and return the
    folder @p path relative to it, with no slash at either end */
static QString folderInRepo (const QString &path, const QString &rootPath,
                             QString &root)
   {
   root = rootPath;
   while (root.endsWith ('/'))
      root.chop (1);

   QString dirRel = path;

   if (dirRel.startsWith (root))
      dirRel = dirRel.mid (root.length ());
   while (dirRel.startsWith ('/'))
      dirRel.remove (0, 1);
   while (dirRel.endsWith ('/'))
      dirRel.chop (1);
   return dirRel;
   }


bool Desktopmodel::findNamesLater (const QString &path,
      const QString &rootPath, const QString &text, Measure *meas,
      Found done)
   {
   QString root;
   QString dirRel = folderInRepo (path, rootPath, root);
   RemoteBackend *remote = _dirmodel ? dynamic_cast<RemoteBackend *> (
         _dirmodel->backendForRoot (root)) : nullptr;

   if (!remote)
      return false;

   QString prefix = dirRel.isEmpty () ? QString () : dirRel + "/";

   remote->searchNames (QFileInfo (root).fileName (), text, dirRel, this,
                        [this, path, rootPath, prefix, meas, done] (
                           const QString &error, const QStringList &paths) {
      if (_closing)
         return;
      if (!error.isEmpty ())
         {
         done (err_make (ERRFN, ERR_remote_op_failed2, "search",
                         qPrintable (error)), QModelIndex (), 0, true);
         return;
         }

      // the stacks found, relative to the folder searched
      QStringList matches;

      for (const QString &found : paths)
         if (found.startsWith (prefix))
            matches << found.mid (prefix.length ());

      QModelIndex desk = finishFileSearch (path, rootPath, matches, meas);

      done (NULL, desk, matches.size (), true);
   });
   return true;
   }


void Desktopmodel::findTextLater (const QString &path,
      const QString &rootPath, const QString &text, Measure *meas,
      Operation *op, Found done)
   {
   QString root;

   // the folder searched, relative to the repository
   QString dirRel = folderInRepo (path, rootPath, root);

   RemoteBackend *remote = _dirmodel ? dynamic_cast<RemoteBackend *> (
         _dirmodel->backendForRoot (root)) : nullptr;
   QString query = SearchIndex::matchQuery (text);
   QString prefix = dirRel.isEmpty () ? QString () : dirRel + "/";

   if (!remote)
      {
      QModelIndex found;
      int count = 0;
      err_info *err = findLocalText (path, root, rootPath, query, meas, op,
                                     found, count);

      done (err, found, count, true);
      return;
      }

   // the stacks found, relative to the folder searched
   auto finish = [this, path, rootPath, prefix, meas, done] (
                    const QList<RemoteBackend::TextHit> &hits, bool complete) {
      QStringList matches;
      QHash<QString, int> pages;    // by the stack's path in the repository

      for (const RemoteBackend::TextHit &hit : hits)
         if (!pages.contains (hit.path) && hit.path.startsWith (prefix))
            {
            pages.insert (hit.path, hit.page);
            matches << hit.path.mid (prefix.length ());
            }
      QModelIndex found = finishFileSearch (path, rootPath, matches, meas,
                                            pages);

      done (NULL, found, matches.size (), complete);
   };

   if (query.isEmpty ())
      {
      finish (QList<RemoteBackend::TextHit> (), true);
      return;
      }

   bool can = remote->hasTextSearch ();

   remote->searchText (QFileInfo (root).fileName (), text, dirRel, 1000, this,
                       [this, can, finish, done] (const QString &error,
                          const QList<RemoteBackend::TextHit> &hits,
                          bool complete) {
      if (_closing)
         return;
      if (!error.isEmpty ())
         {
         done (err_make (ERRFN, ERR_remote_op_failed2, "search",
               qPrintable (can ? error
                  : tr ("the server does not search the text on the pages; "
                        "it needs a newer paperman-server, run with "
                        "--index"))), QModelIndex (), 0, true);
         return;
         }
      finish (hits, complete);
   });
   }


err_info *Desktopmodel::findLocalText (const QString &path,
      const QString &root, const QString &rootPath, const QString &query,
      Measure *meas, Operation *op, QModelIndex &found, int &count)
   {
   QStringList matches;          // relative to the folder searched
   QHash<QString, int> pages;    // by the stack's path in the repository

   count = 0;

   // a local repository keeps its index at the top, next to the stacks
   if (!QFileInfo (root).isDir ())
      return err_make (ERRFN, ERR_remote_op_failed2, "search",
            qPrintable (tr ("cannot search the text in %1").arg (root)));

   SearchIndex search;
   QList<SearchResult> results;

   CALL (search.init (root));
   if (!query.isEmpty ())
      {
      CALL (search.sync (path, [op] (int done, int total) {
         if (!op)
            return true;
         op->setCount (total);
         return !op->setProgress (done);
         }));
      CALL (search.search (query, results, 1000, path));
      }

   QString top = QDir (root).absolutePath () + "/";
   QString dir = QDir (path).absolutePath () + "/";

   for (const SearchResult &res : results)
      {
      QString rel = res.filepath.mid (top.length ());

      if (pages.contains (rel) || !res.filepath.startsWith (dir))
         continue;
      pages.insert (rel, res.pagenum);
      matches << res.filepath.mid (dir.length ());
      }

   found = finishFileSearch (path, rootPath, matches, meas, pages);

   // a local stack is read, which makes its preview, and turned to its page
   for (int row = 0; row < rowCount (found); row++)
      {
      QModelIndex ind = index (row, 0, found);
      File *f = getFile (ind);
      QString rel = f ? QFileInfo (f->pathname ()).absoluteFilePath ()
                           .mid (top.length ()) : QString ();

      if (pages.contains (rel))
         showAtPage (ind, pages.value (rel));
      }
   count = matches.size ();
   return NULL;
   }


void Desktopmodel::showAtPage (const QModelIndex &ind, int pagenum)
   {
   File *f = getFile (ind);

   // a stack not read yet has no pages, and is not turned to one
   if (f && !f->valid ())
      buildItem (ind);
   setData (ind, pagenum, Role_pagenum);
   }


void Desktopmodel::getPageOcr (const QModelIndex &ind, int pagenum,
                               OcrPage &page)
   {
   File *f = getFile (ind);

   page = OcrPage ();
   /* a remote stack may not have been fetched yet, nor this page of it;
      the page view asks again once it has */
   if (f && pageHere (ind, pagenum) && !ensureContent (ind)
       && !ensurePage (ind, pagenum))
      f->getPageOcr (pagenum, page);
   }


bool Desktopmodel::pageHere (const QModelIndex &ind, int pagenum)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      return true;
   if (!f->remoteChecked ())
      return false;

   Filemax *max = sparseFor (f, remote, f->desk ());
   return !max || max->hasPage (pagenum);
   }


void Desktopmodel::dropWorkCopy (File *copy)
   {
   if (!copy)
      return;

   QString pathname = copy->pathname ();

   delete copy;
   QFile::remove (pathname);
   }


void Desktopmodel::uploadScanStack (File *f, OpDone done)
   {
   QPointer<RemoteBackend> remote (remoteForFile (f));

   /* the stack is followed rather than its name, since a listing of its
      folder which comes meanwhile can find it a name of its own */
   QPointer<File> stack (f);

   // the stack is all here, so nothing need fetch it while it goes up
   f->setRemoteChecked (true);

   queueOp ([this, remote, stack] (OpDone opDone) {
      auto upload = [this, remote, stack, opDone] () {
         if (!remote || !stack)
            {
            opDone (NULL);
            return;
            }

         Desk *desk = stack->desk ();
         QString cached = stack->pathname ();
         QFile in (cached);

         if (!in.open (QIODevice::ReadOnly))
            {
            opDone (err_make (ERRFN, ERR_cannot_open_file1,
                              qPrintable (cached)));
            return;
            }
         remote->uploadFile (desk->repoName (), remoteStackPath (desk, stack),
                             in.readAll (), false, this,
                             [this, stack, opDone] (
                                const RemoteBackend::Result &result) {
            uploadedScanStack (stack, result.ok, result.error,
                               result.json (), opDone);
         });
      };

      /* a scan quicker than the listing of its folder waits for it, so
         that it has a name of its own if the folder has a stack of its
         name, which the listing could not tell from it once uploaded */
      Desk *desk = stack ? stack->desk () : nullptr;

      if (!desk || !_listing.contains (desk))
         {
         upload ();
         return;
         }

      auto started = std::make_shared<bool> (false);
      auto listed = std::make_shared<QMetaObject::Connection> ();
      auto once = [started, listed, upload] () {
         if (*started)
            return;
         *started = true;
         QObject::disconnect (*listed);
         upload ();
      };

      *listed = connect (this, &Desktopmodel::deskListed, this,
                         [this, desk, once] (const QModelIndex &) {
         if (!_listing.contains (desk))
            once ();
      });

      // nor does it wait for ever, should the listing never come
      QTimer::singleShot (kListingWaitMs, this, once);
   }, done, true);
   }


void Desktopmodel::uploadedScanStack (QPointer<File> stack, bool ok,
                                      const QString &error,
                                      const QJsonObject &reply, OpDone opDone)
   {
   if (!ok)
      {
      opDone (err_make (ERRFN, ERR_remote_op_failed2, "upload",
                        qPrintable (error)));
      return;
      }

   QString finalName = reply.value ("name").toString ();
   QString etag = reply.value ("etag").toString ();
   File *f = stack.data ();

   if (_closing || !f)
      {
      opDone (NULL);
      return;
      }

   // the server has it now
   f->setLocalOnly (false);
   if (!finalName.isEmpty () && finalName != f->filename ())
      {
      QString oldCache = f->pathname ();

      f->updateFilename (finalName);
      QFile::rename (oldCache, f->pathname ());

      // the view shows its new name
      QModelIndex ind = indexForFile (f);

      if (ind.isValid ())
         emit dataChanged (ind, ind, {Qt::DisplayRole});
      }

   // record the server's validator so the next open costs a 304
   if (!etag.isEmpty ())
      {
      QFile ef (f->pathname () + ".etag");

      if (ef.open (QIODevice::WriteOnly))
         ef.write (etag.toUtf8 ());
      }

   // the server put it after the others; it goes where it is here
   if (f->desk () && f->desk ()->serverLayout ())
      f->desk ()->sendMoves (false);
   opDone (NULL);
   }


void Desktopmodel::finishOps (int timeoutMs)
   {
   if (!opsPending ())
      return;

   QElapsedTimer timer;
   QEventLoop loop;
   QTimer poll;

   timer.start ();
   connect (&poll, &QTimer::timeout, &loop, [&] () {
      if (!opsPending () || timer.elapsed () >= timeoutMs)
         loop.quit ();
   });
   poll.start (20);
   BlockWatch::note ("finish changes");
   loop.exec ();
   }


err_info *Desktopmodel::ensureContent (const QModelIndex &ind)
   {
   File *f = getFile (ind);

   if (!f)
      return NULL;
   Desk *desk = f->desk ();
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;
   if (!remote)
      return NULL;   // local desk: buildItem() has already loaded it

   // checked once already this session; the parsed state is current
   if (f->remoteChecked ())
      return NULL;

   /* A server that serves pages needs only the stack's structure
      fetched here; a page is fetched when something reads it.  This is
      the blocking path, used by operations that run on the GUI thread
      and can wait; the view uses requestContent() instead. */
   if (sparseFor (f, remote, desk))
      {
      if (remote->fetchStackInfo (desk->repoName (),
                                  remoteStackPath (desk, f)).isEmpty ())
         return err_make (ERRFN, ERR_remote_fetch_failed1,
                          qPrintable (remote->lastError ()));
      CALL (f->reload ());
      f->setValid (true);
      _minor_change = true;
      buildItem (ind);
      _minor_change = false;
      f->setRemoteChecked (true);
      return NULL;
      }

   bool refreshed = false;

   if (remote->ensureCachedFile (desk->repoName (),
                                 remoteStackPath (desk, f),
                                 &refreshed).isEmpty ())
      return err_make (ERRFN, ERR_remote_fetch_failed1,
                       qPrintable (remote->lastError ()));

   /* Parse the cached bytes.  A stack shown before ever being fetched
      is a valid-but-empty shell (see buildItem()), and one cached by
      an earlier session may have been parsed before this revalidation
      replaced the bytes: reload() covers both, discarding any stale
      state.  If the copy was already current and parsed, it's a
      no-op-ish re-read of an unchanged local file. */
   if (refreshed || !f->pagecount ())
      {
      CALL (f->reload ());
      f->setValid (true);

      /* the grid item now knows its page count and can render its
         own preview; refresh it without disturbing any selection */
      _minor_change = true;
      buildItem (ind);
      _minor_change = false;
      }
   f->setRemoteChecked (true);
   return NULL;
   }


/* Fetch one page of a stack held a page at a time, if it is not here.
   The blocking companion of requestPage(), for readers on the GUI
   thread that need the page now; the render thread must never get
   here, and getScaledImageData() sees to that. */
err_info *Desktopmodel::ensurePage (const QModelIndex &ind, int pagenum)
   {
   File *f = getFile (ind);

   if (!f)
      return NULL;
   Desk *desk = f->desk ();
   RemoteBackend *remote = remoteForFile (f);
   Filemax *max = sparseFor (f, remote, desk);
   if (!max || max->hasPage (pagenum))
      return NULL;

   if (remote->fetchPage (desk->repoName (), remoteStackPath (desk, f),
                          pagenum + 1).isEmpty ())
      return err_make (ERRFN, ERR_remote_fetch_failed1,
                       qPrintable (remote->lastError ()));
   max->pageArrived (pagenum);
   return NULL;
   }


err_info *Desktopmodel::remoteStackChanged (const QModelIndex &ind,
                                            const QList<int> &pages)
   {
   File *f = getFile (ind);

   if (!f)
      return NULL;
   Desk *desk = f->desk ();
   RemoteBackend *remote = remoteForFile (f);
   Filemax *max = sparseFor (f, remote, desk);
   if (!max)
      return NULL;

   // as in stackChangedLater()
   f->setListedVersion (QString ());

   QString path = remoteStackPath (desk, f);

   if (pages.isEmpty ())
      remote->invalidatePageDir (desk->repoName (), path);
   else
      for (int page : pages)
         remote->invalidatePage (desk->repoName (), path, page + 1);

   if (remote->fetchStackInfo (desk->repoName (), path).isEmpty ())
      {
      f->setRemoteChecked (false);   // fetched again on the next read
      return err_make (ERRFN, ERR_remote_fetch_failed1,
                       qPrintable (remote->lastError ()));
      }
      {
      QMutexLocker locker (&_imageMutex);

      CALL (max->reload ());
      }
   f->setRemoteChecked (true);
   _minor_change = true;
   buildItem (ind);
   _minor_change = false;
   return NULL;
   }


void Desktopmodel::opCropPageRemote (File *file, Desk *desk,
      RemoteBackend *backend, int pagenum, const QRectF &area, bool whole,
      std::shared_ptr<QByteArray> undo, OpDone done)
   {
   QString dir = desk->dir ();
   QString fname = file->filename ();

   backend->cropPages (desk->repoName (), remoteStackPath (desk, file),
                       pagenum < 0 ? 0 : pagenum + 1, area, this,
                       [this, dir, fname, pagenum, area, whole, undo, done] (
                          const RemoteBackend::Result &result) {
      if (_closing)
         return;      // the model is going, with what it showed
      if (!result.ok)
         {
         done (err_make (ERRFN, ERR_remote_op_failed2, "crop",
                         qPrintable (result.error)));
         return;
         }

      QModelIndex index = stackFor (dir, fname);
      File *file = getFile (index);
      QByteArray local;

      undo->clear ();
      if (file)
         {
         Desk *desk = file->desk ();
         RemoteBackend *backend = remoteForFile (file);

         // as in opTransformPageRemote()
         if (sparseFor (file, backend, desk))
            {
            QList<int> pages;

            if (pagenum >= 0)
               pages << pagenum;
            stackChangedLater (index, pages);
            }
         else if (!file->valid () || !file->pagecount ()
                  || file->cropPages (pagenum, area, local, whole))
            {
            local.clear ();
            backend->invalidateCachedFile (desk->repoName (),
                                           remoteStackPath (desk, file));
            file->setRemoteChecked (false);
            }
         refreshRemoteThumbnail (desk, backend, file);
         emit pageContentChanged (index, pagenum);
         }

      QDataStream out (undo.get (), QIODevice::WriteOnly);

      out << result.json ().value ("undoId").toString () << local;
      done (NULL);
   }, whole);
   }


void Desktopmodel::opUncropPageRemote (File *file, Desk *desk,
      RemoteBackend *backend, int pagenum, std::shared_ptr<QByteArray> undo,
      OpDone done)
   {
   QString dir = desk->dir ();
   QString fname = file->filename ();
   QString undoId;
   QByteArray local;
   QDataStream in (undo.get (), QIODevice::ReadOnly);

   in >> undoId >> local;
   backend->uncropPages (desk->repoName (), remoteStackPath (desk, file),
                         undoId, this,
                         [this, dir, fname, pagenum, local, done] (
                            const RemoteBackend::Result &result) {
      if (_closing)
         return;      // the model is going, with what it showed
      if (!result.ok)
         {
         done (err_make (ERRFN, ERR_remote_op_failed2, "crop undo",
                         qPrintable (result.error)));
         return;
         }

      QModelIndex index = stackFor (dir, fname);
      File *file = getFile (index);

      if (file)
         {
         Desk *desk = file->desk ();
         RemoteBackend *backend = remoteForFile (file);

         if (sparseFor (file, backend, desk))
            {
            QList<int> pages;

            if (pagenum >= 0)
               pages << pagenum;
            stackChangedLater (index, pages);
            }
         else if (local.isEmpty () || file->uncropPages (local))
            {
            backend->invalidateCachedFile (desk->repoName (),
                                           remoteStackPath (desk, file));
            file->setRemoteChecked (false);
            }
         refreshRemoteThumbnail (desk, backend, file);
         emit pageContentChanged (index, pagenum);
         }
      done (NULL);
   });
   }


void Desktopmodel::opTransformPageRemote (File *file, Desk *desk,
      RemoteBackend *backend, int pagenum, File::e_transform op, OpDone done)
   {
   /* The wire page number is 1-based; a value below 1 means every page,
      which is how the all-pages case (pagenum == -1) is expressed. */
   int wirePage = pagenum < 0 ? 0 : pagenum + 1;
   QString dir = desk->dir ();
   QString fname = file->filename ();

   backend->transformPage (desk->repoName (), remoteStackPath (desk, file),
                           wirePage, File::transformName (op), this,
                           [this, dir, fname, pagenum, op, done] (
                              const RemoteBackend::Result &result) {
      if (_closing)
         return;      // the model is going, with what it showed
      if (!result.ok)
         {
         done (err_make (ERRFN, ERR_remote_transform_failed1,
                         qPrintable (result.error)));
         return;
         }

      QModelIndex index = stackFor (dir, fname);
      File *file = getFile (index);
      if (!file)
         {
         done (NULL);
         return;
         }
      Desk *desk = file->desk ();
      RemoteBackend *backend = remoteForFile (file);
      QString stackPath = remoteStackPath (desk, file);

      /* A stack held a page at a time cannot be turned locally: its
         changed page comes back from the server on the next read. */
      if (sparseFor (file, backend, desk))
         {
         QList<int> pages;

         if (pagenum >= 0)
            pages << pagenum;
         stackChangedLater (index, pages);
         refreshRemoteThumbnail (desk, backend, file);
         done (NULL);
         return;
         }

      /* Keep the cached copy in step with the server so an open page
         view shows the turn at once: apply the same transform to the
         already-parsed local bytes.  If the stack hasn't been fetched
         (or the local apply fails), drop any cached copy instead; the
         next ensureContent() downloads the transformed file. */
      if (file->valid () && file->pagecount ())
         {
         err_info *e = NULL;

         if (pagenum == -1)
            {
            for (int page = 0; !e && page < file->pagecount (); page++)
               e = file->transformPage (page, op);
            }
         else
            e = file->transformPage (pagenum, op);
         if (e)
            {
            qInfo () << "local cache transform failed:" << e->errstr;
            backend->invalidateCachedFile (desk->repoName (), stackPath);
            file->setRemoteChecked (false);
            }
         }
      else
         {
         backend->invalidateCachedFile (desk->repoName (), stackPath);
         file->setRemoteChecked (false);
         }

      /* refresh the grid thumbnail from the server, and let any open page
         view know the content changed */
      refreshRemoteThumbnail (desk, backend, file);
      emit pageContentChanged (index, pagenum);
      done (NULL);
   });
   }


/** give a file made in the temporary folder the name it should go by

   A file made there is given a number when another of the same name is
   there already, so that a stack sent twice goes as "power bill2.pdf".
   Move it into a folder of its own, under @p name, unless it has that
   name already

   \param path   the file
   \param name   the name it should go by
   \returns the file's path now */
static QString nameInFolder (const QString &path, const QString &name)
{
   if (QFileInfo (path).fileName () == name)
      return path;

   QTemporaryDir dir (QDir::tempPath () + "/paperman-XXXXXX");

   if (!dir.isValid ())
      return path;
   QString dest = dir.path () + "/" + name;

   // Windows cannot rename a file which something still has open
   if (!QFile::rename (path, dest))
      {
      if (!QFile::copy (path, dest))
         return path;
      QFile::remove (path);
      }
   dir.setAutoRemove (false);   // the file is wanted until it is sent
   return dest;
}


//! remove a file made for sending, with its folder if it had its own
static void removeSent (const QString &path)
{
   QFileInfo info (path);

   QFile::remove (path);
   if (info.dir ().dirName ().startsWith ("paperman-"))
      QDir ().rmdir (info.absolutePath ());
}


err_info *Desktopmodel::copyFilesToClipboard (QString &fname,
      QStringList &fnamelist, bool &can_delete)
{
   can_delete = true;

// if we have more than one file, use a zip
   if (fnamelist.size () == 1)
      {
      fname = fnamelist [0];
      can_delete = false;   // we need to keep the file on the clipboard
      }
   else
      {
      QString name = QFileInfo (fname).completeBaseName () + ".zip";

      CALL (util_buildZip (fname, fnamelist));
      fname = nameInFolder (fname, name);
      }

   QUrl url = QUrl::fromLocalFile (fname);

   // Put the file on the clipboard as a text/uri-list so that a message
   // being written in a mail program or in webmail, such as Gmail's
   // compose page, takes Ctrl+V as attaching it.  mailto: URLs cannot
   // carry attachments per RFC 6068, so this is the only way to attach
   // the file to a message which a mail program cannot be given it for.
   QMimeData *mime = new QMimeData ();
   mime->setUrls (QList<QUrl> () << url);

   /* A bare text/uri-list is enough for a browser, but file managers
      need a copy/cut marker to paste the file.  Provide both the GNOME
      and KDE flavours so Files, Nautilus, Dolphin and the like treat
      Ctrl+V as a file copy. */
   mime->setData ("x-special/gnome-copied-files",
         QByteArray ("copy\n") + url.toEncoded ());
   mime->setData ("application/x-kde-cutselection", QByteArray ("0"));

   QApplication::clipboard ()->setMimeData (mime);

   return NULL;
}


err_info *Desktopmodel::emailFiles (QString &fname, QStringList &fnamelist, bool &can_delete)
{
   /* the file goes on the clipboard however the message is started, to
      paste into it where it cannot be attached */
   CALL (copyFilesToClipboard (fname, fnamelist, can_delete));
   Mailer::compose (fname, QFileInfo (fname).completeBaseName ());

   return NULL;
}


err_info *Desktopmodel::packageFiles (QModelIndexList &slist,
      File::e_type type, const QHash<QString, QString> &copies,
      Operation &op, QString &fname, QStringList &fname_list,
      QStringList &tmp_list)
{
   int upto = 0;

   // name of first file will be used for the zip name
   fname = getFile (slist [0])->filename ();
   QString dir = QDir::tempPath () + "/";

   // put the path on front of each file
   foreach (QModelIndex ind, slist)
   {
      File *f = getFile (ind);
      File *fnew = nullptr;
      File *copy = nullptr;
      QString leaf = f->leaf ();   // the stack's name, without the type

      /* a remote stack may not be here, or only some of its pages, so
         work from the copy of the whole of it fetched first */
      if (remoteForFile (f))
         {
         QFileInfo fi (copies.value (f->pathname ()));

         if (fi.fileName ().isEmpty ())
            return err_make (ERRFN, ERR_cannot_open_file1,
                             qPrintable (f->filename ()));
         copy = File::createFile (fi.absolutePath () + "/", fi.fileName (),
                                  nullptr, File::typeFromName (fi.fileName ()));
         if (!copy)
            return err_make (ERRFN, ERR_cannot_open_file1,
                             qPrintable (fi.filePath ()));
         tmp_list << copy->pathname ();
         if (type != File::Type_other)
            {
            err_info *err = copy->load ();

            if (err)
               {
               delete copy;
               return err;
               }
            f = copy;
            }
         }

      // if just copying, then get the filename
      if (type == File::Type_other)
         {
         if (copy)
            {
            QString named = nameInFolder (copy->pathname (), f->filename ());

            tmp_list.replace (tmp_list.indexOf (copy->pathname ()), named);
            fname_list << named;
            }
         else
            fname_list << f->pathname ();
         delete copy;   // the file stays, until it has been sent
         }

      // else convert this file into a temporary one of the right type
      else
      {
         QString uniq;

         QString ext = File::typeExt (type);
         uniq = util_findNextFilename (f->leaf (), dir, ext);
         err_info *err = f->duplicateToDesk (0, type, uniq, 3, op, fnew);

         if (copy)
            dropWorkCopy (copy);
         CALL (err);

         // let go of the new file, which may hold it open
         delete fnew;
         uniq = nameInFolder (uniq, leaf + ext);
         fname_list << uniq;
         tmp_list << uniq;
      }
      op.setProgress (upto++);
   }
   return NULL;
}


void Desktopmodel::workCopiesLater (const QModelIndexList &list,
      std::function<void (err_info *err,
                          const QHash<QString, QString> &copies)> done)
   {
   struct Want
      {
      QString pathname;    //!< the stack, as the model knows it
      QString repo;
      QString path;        //!< in the repository
      QString leaf;
      QString ext;
      };
   QPointer<RemoteBackend> server;
   auto wants = std::make_shared<QList<Want> > ();
   auto copies = std::make_shared<QHash<QString, QString> > ();

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);
      RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

      if (!remote)
         continue;
      server = remote;
      *wants << Want {f->pathname (), f->desk ()->repoName (),
                      remoteStackPath (f->desk (), f), f->leaf (), f->ext ()};
      }

   /* one at a time, so that each copy is there before the next is
      named, and two stacks of the same name get copies of their own.
      Each download holds the chain until it is done */
   auto next = std::make_shared<std::function<void ()> > ();
   std::weak_ptr<std::function<void ()> > weak = next;

   *next = [this, server, wants, copies, done, weak] () {
      auto self = weak.lock ();

      if (wants->isEmpty ())
         {
         done (NULL, *copies);
         return;
         }
      if (!server)
         {
         done (err_make (ERRFN, ERR_remote_fetch_failed1,
                         "the server has gone"), *copies);
         return;
         }

      Want want = wants->takeFirst ();
      QString dir = QDir::tempPath () + "/";
      QString dest = dir + util_findNextFilename (want.leaf, dir, want.ext)
                     + want.ext;

      /* hold the file's name, so the next copy does not take it; should
         that fail, the download says why */
      (void) QFile (dest).open (QIODevice::WriteOnly);
      copies->insert (want.pathname, dest);
      server->downloadFile (want.repo, want.path, dest, this,
                            [copies, done, self] (
                               const RemoteBackend::Result &result) {
         if (!result.ok)
            done (err_make (ERRFN, ERR_remote_fetch_failed1,
                            qPrintable (result.error)), *copies);
         else
            (*self) ();
      });
   };
   (*next) ();
   }


err_info *Desktopmodel::sendFiles (QModelIndexList &slist, File::e_type type,
      const QHash<QString, QString> &copies, bool clipboard)
{
   QString fname;
   QStringList fname_list, tmp_list;
   Operation op ("Packaging", slist.size (), 0);

   err_info *e = packageFiles (slist, type, copies, op, fname, fname_list,
                               tmp_list);
   bool can_delete = true;

   if (!e)
      e = clipboard ? copyFilesToClipboard (fname, fname_list, can_delete)
                    : emailFiles (fname, fname_list, can_delete);

   /* delete the files if we are allowed, with any copy fetched from a
      server which was not used */
   if (can_delete)
      for (const QString &name : tmp_list)
         removeSent (name);
   for (const QString &copy : copies)
      if (!tmp_list.contains (copy))
         QFile::remove (copy);
   return e;
}


void Desktopmodel::sendFilesLater (const QModelIndexList &slist,
      File::e_type type, bool clipboard, OpDone done)
   {
   QList<QPersistentModelIndex> stacks;

   for (const QModelIndex &ind : slist)
      stacks << QPersistentModelIndex (ind);
   workCopiesLater (slist, [this, stacks, type, clipboard, done] (
                       err_info *err, const QHash<QString, QString> &copies) {
      QModelIndexList list;

      for (const QPersistentModelIndex &ind : stacks)
         if (ind.isValid ())
            list << ind;
      if (err || list.isEmpty ())
         {
         for (const QString &copy : copies)
            QFile::remove (copy);
         done (err);
         return;
         }
      done (sendFiles (list, type, copies, clipboard));
   });
   }


err_info *Desktopmodel::opEmailFiles (QModelIndex parent, QModelIndexList &slist,
      File::e_type type)
{
   UNUSED (parent);
   return waitForOp ("email", [&] (OpDone done) {
      sendFilesLater (slist, type, false, done);
   });
}


err_info *Desktopmodel::opCopyFiles (QModelIndex parent, QModelIndexList &slist,
      File::e_type type)
{
   UNUSED (parent);
   return waitForOp ("copy", [&] (OpDone done) {
      sendFilesLater (slist, type, true, done);
   });
}


void Desktopmodel::opUpdateRepositoryList (QString &dirpath, bool add_not_delete)
   {
   // Tell our controller (Desktopwidget) what to do
   emit updateRepositoryList (dirpath, add_not_delete);
   }


void Desktopmodel::queueOp (std::function<void (OpDone done)> op,
                            OpDone report, bool remote)
   {
   if (!remote)
      {
      op (report);
      return;
      }
   _ops.enqueue ([this, op, report] () {
      op ([this, report] (err_info *err) {
         // a window closing with an operation out has no one to tell
         if (!_closing)
            report (err);
         _opBusy = false;
         showOps ();

         // on to the next, though not from inside this one
         QMetaObject::invokeMethod (this, [this] () { runOps (); },
                                    Qt::QueuedConnection);
      });
   });
   runOps ();
   }


void Desktopmodel::runOps (void)
   {
   showOps ();
   if (_opBusy || _ops.isEmpty () || _closing)
      return;
   _opBusy = true;
   _ops.dequeue () ();
   showOps ();
   }


void Desktopmodel::showOps (void)
   {
   int waiting = _ops.size ();

   /* Changes go to a server one at a time, and each is something the
      user did, so they are shown but cannot be dropped: a change which
      cannot be made gives up by itself when the server does not answer */
   if (!opsPending () || _closing)
      {
      delete _opsJob;
      _opsJob = nullptr;
      return;
      }
   if (!_opsJob)
      _opsJob = new Backgroundjob (tr ("Sending changes to the server"), this);
   _opsJob->setDetail (waiting ? tr ("%1 more waiting").arg (waiting)
                               : QString ());
   }


err_info *Desktopmodel::waitForOp (const QString &what,
                                   std::function<void (OpDone done)> op)
   {
   err_info *err = NULL;
   bool finished = false;
   QEventLoop loop;

   op ([&] (err_info *e) {
      err = e;
      finished = true;
      loop.quit ();
   });
   if (!finished)
      {
      BlockWatch::note (what);
      loop.exec ();
      }
   return err;
   }


bool Desktopmodel::isRemoteDir (const QString &dir)
   {
   QString path = dir;
   QModelIndex parent = deskFromDirname (path);
   Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;

   return desk && dynamic_cast<RemoteBackend *> (desk->backend ());
   }


RemoteBackend *Desktopmodel::serverForDir (const QString &dir, QString &repo,
                                           QString &rel) const
   {
   QString path = dir;

   while (path.endsWith ('/'))
      path.chop (1);
   if (!_dirmodel || !Dirmodel::isServerPath (path))
      return nullptr;

   QString root = _dirmodel->rootForPath (path);
   RemoteBackend *remote = root.isEmpty () ? nullptr
         : dynamic_cast<RemoteBackend *> (_dirmodel->backendForRoot (root));

   if (!remote)
      return nullptr;
   while (root.endsWith ('/'))
      root.chop (1);
   repo = QFileInfo (root).fileName ();
   rel = path.mid (root.size ());
   while (rel.startsWith ('/'))
      rel.remove (0, 1);
   return remote;
   }


bool Desktopmodel::sendsToServer (const QString &from, const QString &to)
   {
   QString repo, rel;

   return !to.isEmpty () && !isRemoteDir (from)
      && !Dirmodel::isServerPath (from) && serverForDir (to, repo, rel);
   }


QModelIndex Desktopmodel::stackFor (const QString &dir, const QString &fname)
   {
   QString path = dir;
   QModelIndex parent = deskFromDirname (path);

   return parent.isValid () ? index (fname, parent) : QModelIndex ();
   }


void Desktopmodel::stackChangedLater (const QModelIndex &ind,
                                      const QList<int> &pages)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;
   Filemax *max = remote ? sparseFor (f, remote, f->desk ()) : nullptr;

   if (!max)
      return;

   /* the version the folder's listing gave is out of date, so images of
      its pages in the cache are too, until the folder is listed again */
   f->setListedVersion (QString ());

   Desk *desk = f->desk ();
   QString path = remoteStackPath (desk, f);

   if (pages.isEmpty ())
      remote->invalidatePageDir (desk->repoName (), path);
   else
      for (int page : pages)
         if (page >= 0)
            remote->invalidatePage (desk->repoName (), path, page + 1);

   /* the structure comes again, and onStackInfoReady() reads it and
      has the stack shown afresh */
   f->setRemoteChecked (false);
   requestContent (ind);
   }


/* A move of stacks on a server to or from the trash (or another folder),
   one stack at a time, keeping what it needs to finish once the last
   has gone, since the desks may have changed by then */
struct Desktopmodel::TrashJob
   {
   bool back = false;      //!< moving back from the trash
   QPointer<RemoteBackend> remote;
   QString repo;           //!< the repository
   QString dir;            //!< the desk the stacks are in, or go back to
   QString src;            //!< the folder they come back from (back)
   QString dest;           //!< the folder they go to, as a desk path
   QString destRel;        //!< and relative to the repository
   QStringList names;      //!< the stacks, by name in their folder
   QStringList paths;      //!< and by path in the repository
   bool copy = false;      //!< copy rather than move
   std::shared_ptr<QStringList> got;  //!< the names each gets
   QList<pagepos_info> pagepos;       //!< where each goes back to (back)
   bool havePagepos = false;
   QStringList done;       //!< the stacks moved so far, by name
   int next = 0;           //!< the next stack to move
   OpDone report;          //!< called once all have gone, or one fails
   };


void Desktopmodel::opTrashStacks (const QModelIndexList &list,
                                  const QModelIndex &parent,
                                  std::shared_ptr<QStringList> trashlist,
                                  const QString &dest, bool copy, OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (!remote)
      {
      QModelIndexList stacks = list;
      QString to = dest;

      done (opTrashStacks (stacks, parent, *trashlist, to, copy));
      return;
      }

   /* Trash and move-to-dir both become a server-side move; the shared
      trash is a directory at the repository root */
   auto job = std::make_shared<TrashJob> ();

   job->dest = dest.isEmpty () ? desk->rootDir () + RemoteBackend::trashDirName ()
                               : dest;
   if (!job->dest.startsWith (desk->rootDir ()))
      {
      done (err_make (ERRFN, ERR_cannot_move_between_repositories));
      return;
      }
   job->remote = remote;
   job->repo = desk->repoName ();
   job->dir = desk->dir ();
   job->destRel = remoteRelDir (desk, job->dest);
   job->copy = copy;
   job->got = trashlist;
   job->report = done;
   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      if (!f)
         continue;
      job->names << f->filename ();
      job->paths << remoteStackPath (desk, f);
      }
   trashNext (job);
   }


void Desktopmodel::opUntrashStacks (const QStringList &trashlist,
                                    const QModelIndex &parent,
                                    std::shared_ptr<QStringList> filenames,
                                    const QList<pagepos_info> &pagepos,
                                    bool havePagepos, const QString &src,
                                    bool copy, OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (!remote)
      {
      QStringList trash = trashlist;
      QList<pagepos_info> pos = pagepos;
      QString from = src;

      done (opUntrashStacks (trash, parent, *filenames,
                             havePagepos ? &pos : nullptr, from, copy));
      return;
      }

   /* Reverse of opTrashStacks(): move each file back from the source
      directory (the trash, unless this was a move-to-dir) into this
      desk, or for a copy just delete the copy again */
   auto job = std::make_shared<TrashJob> ();
   QString srcRel = src.isEmpty () ? QString (RemoteBackend::trashDirName ())
                                   : remoteRelDir (desk, src);

   job->back = true;
   job->remote = remote;
   job->repo = desk->repoName ();
   job->dir = desk->dir ();
   job->src = src;
   job->destRel = remoteRelDir (desk, desk->dir ());
   job->copy = copy;
   job->got = filenames;
   job->pagepos = pagepos;
   job->havePagepos = havePagepos;
   job->report = done;
   job->names = trashlist;
   for (const QString &name : trashlist)
      job->paths << (srcRel.isEmpty () ? name : srcRel + "/" + name);
   trashNext (job);
   }


void Desktopmodel::trashNext (std::shared_ptr<TrashJob> job)
   {
   if (!job->remote)
      return;      // the server has gone, and the desks with it
   if (job->next == job->paths.size ())
      {
      finishTrash (job, NULL);
      return;
      }

   int i = job->next++;
   RemoteBackend *remote = job->remote;
   QString path = job->paths [i];

   // taking a copy back is just deleting it
   if (job->back && job->copy)
      {
      remote->deleteStack (job->repo, path, this,
                           [this, job, path] (
                              const RemoteBackend::Result &result) {
         if (_closing)
            return;      // the model is going, with what it showed
         if (!result.ok)
            {
            finishTrash (job, err_make (ERRFN, ERR_remote_op_failed2,
                                        "delete", qPrintable (result.error)));
            return;
            }
         if (job->remote)
            job->remote->invalidateCachedFile (job->repo, path);
         job->done << job->names [job->next - 1];
         trashNext (job);
      });
      return;
      }

   remote->moveStack (job->repo, path, job->destRel, !job->back && job->copy,
                      this, [this, job, i, path] (
                         const RemoteBackend::Result &result) {
      if (_closing)
         return;      // the model is going, with what it showed
      if (!result.ok)
         {
         finishTrash (job, err_make (ERRFN, ERR_remote_op_failed2, "move",
                                     qPrintable (result.error)));
         return;
         }
      QString name = result.json ().value ("name").toString ();

      if (job->remote && (job->back || !job->copy))
         job->remote->invalidateCachedFile (job->repo, path);
      if (job->back)
         {
         if (i < job->got->size ())
            (*job->got) [i] = name;
         }
      else
         *job->got << name;
      job->done << job->names [i];
      trashNext (job);
   });
   }


void Desktopmodel::finishTrash (std::shared_ptr<TrashJob> job, err_info *err)
   {
   QString dir = job->dir;
   QModelIndex parent = deskFromDirname (dir);
   Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;

   if (!job->back)
      {
      /* take the stacks which went out of the desk, and show them where
         they went, if that desk is loaded */
      if (desk && !job->copy)
         {
         QModelIndexList del_list;

         for (const QString &name : job->done)
            {
            QModelIndex ind = index (name, parent);

            if (ind.isValid ())
               del_list << ind;
            }
         sortForDelete (del_list);
         for (const QModelIndex &ind : del_list)
            removeRows (ind.row (), 1, parent);
         }
      QStringList trashlist = *job->got;
      addFilesToDesk (job->dest, trashlist);
      job->report (err);
      return;
      }

   /* put back each stack which came back, where it was and at the page
      it was turned to */
   QList<File *> flist;

   if (desk && !job->copy)
      for (int i = 0; i < job->done.size (); i++)
         {
         File *fnew = desk->createFile (desk->dir (), (*job->got) [i]);

         desk->newFile (fnew);
         if (job->havePagepos && i < job->pagepos.size ())
            {
            fnew->setPos (job->pagepos [i].pos);
            fnew->setPagenum (job->pagepos [i].pagenum);
            }
         flist << fnew;
         if (job->remote)
            refreshRemoteThumbnail (desk, job->remote, fnew);
         }
   if (!flist.isEmpty ())
      insertRows (flist, parent);
   QString src = job->src;
   QStringList moved = job->done;
   removeFilesFromDesk (src, moved);
   job->report (err);
   }


/* Requests to a server for one operation, made one after another, each
   once the one before has been answered */
struct Desktopmodel::Steps
   {
   const char *what = "";   //!< the operation, for an error
   //! each request, which calls the function it is given with its result
   QList<std::function<void (RemoteBackend::Done)> > requests;
   //! takes each result in turn, by the request's position
   std::function<void (int i, const RemoteBackend::Result &)> each;
   //! called once all are done, or one fails, with how many succeeded
   std::function<void (int done, err_info *err)> finish;
   int next = 0;            //!< the next request to make
   };


void Desktopmodel::runSteps (std::shared_ptr<Steps> steps)
   {
   if (_closing)
      return;      // the model is going, with what it showed
   if (steps->next == steps->requests.size ())
      {
      steps->finish (steps->next, NULL);
      return;
      }

   int i = steps->next++;
   steps->requests [i] ([this, steps, i] (const RemoteBackend::Result &result) {
      if (_closing)
         return;
      if (!result.ok)
         {
         steps->finish (i, err_make (ERRFN, ERR_remote_op_failed2,
                                     steps->what, qPrintable (result.error)));
         return;
         }
      if (steps->each)
         steps->each (i, result);
      runSteps (steps);
   });
   }


//! a failed request, for a server which has gone before it could be made
static RemoteBackend::Result noServer ()
   {
   RemoteBackend::Result result;

   result.error = QObject::tr ("the server is no longer connected");
   return result;
   }


void Desktopmodel::opSendStacks (const QModelIndexList &list,
                                 const QModelIndex &parent,
                                 std::shared_ptr<QStringList> sent,
                                 std::shared_ptr<QStringList> kept,
                                 const QString &dest, bool copy, OpDone done)
   {
   Desk *desk = getDesk (parent);
   QString repo, rel;
   QPointer<RemoteBackend> server (serverForDir (dest, repo, rel));

   if (!desk || !server)
      {
      done (err_make (ERRFN, ERR_remote_op_failed2, "upload",
                      qPrintable (noServer ().error)));
      return;
      }

   QString dir = desk->dir ();
   QStringList names;
   auto steps = std::make_shared<Steps> ();

   // each goes up to the server, which names it afresh if the name is taken
   for (const QModelIndex &ind : list)
      {
      File *f = ind.isValid () ? getFile (ind) : nullptr;

      if (!f)
         continue;

      QString path = f->pathname ();
      QString to = rel + (rel.isEmpty () ? "" : "/") + f->filename ();

      names << f->filename ();
      steps->requests << [this, server, repo, path, to] (
                            RemoteBackend::Done d) {
         if (!server)
            {
            d (noServer ());
            return;
            }

         QFile in (path);

         if (!in.open (QIODevice::ReadOnly))
            {
            RemoteBackend::Result result;

            result.error = tr ("cannot read %1").arg (path);
            d (result);
            return;
            }
         server->uploadFile (repo, to, in.readAll (), false, this, d);
      };
      }
   steps->what = "upload";
   steps->each = [sent] (int, const RemoteBackend::Result &result) {
      *sent << result.json ().value ("name").toString ();
   };
   steps->finish = [this, dir, dest, names, sent, kept, copy, done] (
                      int count, err_info *err) {
      QString path = dir;
      QModelIndex parent = deskFromDirname (path);

      /* those which went leave this folder for its trash, where taking
         the move back finds them */
      if (!copy && count && parent.isValid ())
         {
         QModelIndexList gone = listFromFilenames (names.mid (0, count),
                                                   parent);
         QString trash;
         err_info *e = opTrashStacks (gone, parent, *kept, trash, false);

         // say that they went, or the user will send them again
         if (e && !err)
            {
            QString why = tr ("they are on the server now, but cannot be "
                              "taken out of %1: %2").arg (dir, e->errstr);

            err = err_make (ERRFN, ERR_remote_op_failed2, "move",
                            qPrintable (why));
            }
         }

      // show them in the folder they went to, if it is loaded
      QStringList made = *sent;

      addFilesToDesk (dest, made);
      done (err);
   };
   runSteps (steps);
   }


void Desktopmodel::opUnsendStacks (const QStringList &sent,
                                   const QStringList &kept,
                                   const QModelIndex &parent,
                                   std::shared_ptr<QStringList> filenames,
                                   const QList<pagepos_info> &pagepos,
                                   const QString &dest, bool copy,
                                   OpDone done)
   {
   Desk *desk = getDesk (parent);
   QString repo, rel;
   QPointer<RemoteBackend> server (serverForDir (dest, repo, rel));

   if (!desk || !server)
      {
      done (err_make (ERRFN, ERR_remote_op_failed2, "delete",
                      qPrintable (noServer ().error)));
      return;
      }

   QString dir = desk->dir ();
   auto steps = std::make_shared<Steps> ();

   for (const QString &name : sent)
      {
      QString path = rel + (rel.isEmpty () ? "" : "/") + name;

      steps->requests << [this, server, repo, path] (RemoteBackend::Done d) {
         if (!server)
            {
            d (noServer ());
            return;
            }
         server->deleteStack (repo, path, this, [server, repo, path, d] (
                                 const RemoteBackend::Result &result) {
            if (result.ok && server)
               server->invalidateCachedFile (repo, path);
            d (result);
         });
      };
      }
   steps->what = "delete";
   steps->finish = [this, dir, dest, sent, kept, filenames, pagepos, copy,
                    done] (int count, err_info *err) {
      QStringList deleted = sent.mid (0, count);

      removeFilesFromDesk (dest, deleted);

      /* the stacks come back from the trash even if the copies on the
         server could not all be deleted, so that none is lost */
      QString path = dir;
      QModelIndex parent = deskFromDirname (path);

      if (!copy && !kept.isEmpty () && parent.isValid ())
         {
         QStringList trash = kept;
         QList<pagepos_info> pos = pagepos;
         QString src;
         err_info *e = opUntrashStacks (trash, parent, *filenames, &pos, src,
                                        false);

         if (!err)
            err = e;
         }
      done (err);
   };
   runSteps (steps);
   }


void Desktopmodel::pagesLeft (File *f)
   {
   /* The size kept is that of the largest page seen, which may be one
      of those which went. Forget it, so that the stack takes the size of
      the pages it has as they are shown */
   if (f)
      f->setPreviewMaxsize (QSize ());
   }


void Desktopmodel::stackChangedOnServer (const QModelIndex &ind)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      return;

   // as in stackChangedLater()
   f->setListedVersion (QString ());
   pagesLeft (f);
   Desk *desk = f->desk ();

   if (sparseFor (f, remote, desk))
      stackChangedLater (ind, QList<int> ());
   else
      {
      remote->invalidateCachedFile (desk->repoName (),
                                    remoteStackPath (desk, f));
      f->setRemoteChecked (false);
      requestContent (ind);
      }
   refreshRemoteThumbnail (desk, remote, f);
   }


void Desktopmodel::opDeleteStacks (const QModelIndexList &list,
                                   const QModelIndex &parent, OpDone done)
   {
   File *first = list.isEmpty () ? nullptr : getFile (list.first ());
   RemoteBackend *remote = first ? remoteForFile (first) : nullptr;

   if (!remote)
      {
      QModelIndexList stacks = list;

      done (opDeleteStacks (stacks, parent));
      return;
      }

   Desk *desk = first->desk ();
   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QStringList names, paths;
   auto steps = std::make_shared<Steps> ();

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      if (!f)
         continue;
      names << f->filename ();
      paths << remoteStackPath (desk, f);
      }
   steps->what = "delete";
   for (const QString &path : paths)
      steps->requests << [this, server, repo, path] (RemoteBackend::Done d) {
         if (server)
            server->deleteStack (repo, path, this, d);
      };
   steps->finish = [this, server, repo, dir, names, paths, done] (int count,
                                                                  err_info *err) {
      QString path = dir;
      QModelIndex parent = deskFromDirname (path);
      QModelIndexList del_list;

      for (int i = 0; i < count; i++)
         {
         QModelIndex ind = parent.isValid () ? index (names [i], parent)
                                             : QModelIndex ();

         if (server)
            server->invalidateCachedFile (repo, paths [i]);
         if (ind.isValid ())
            del_list << ind;
         }
      sortForDelete (del_list);
      for (const QModelIndex &ind : del_list)
         removeRow (ind.row (), ind.parent ());
      done (err);
   };
   runSteps (steps);
   }


void Desktopmodel::opRestackStacks (const QModelIndexList &list,
                                    const QModelIndex &parent,
                                    const QList<QModelIndexList> &pages_list,
                                    std::shared_ptr<int> destpage, OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (!remote)
      {
      QModelIndexList dests = list;
      QList<QModelIndexList> pages = pages_list;

      done (opRestackStacks (dests, parent, pages, *destpage));
      return;
      }

   /* Stack on the server, which deletes the source files itself.  The
      destination is fetched afresh afterwards rather than mirrored,
      since the sources may not all be in the local cache */
   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QStringList dests;
   QList<QStringList> sourceNames;
   QList<QStringList> sourcePaths;
   QList<int> pages;
   int in_destpage = *destpage;
   int out_destpage = in_destpage;
   int upto = 0;

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);
      QStringList names, paths;

      if (!f)
         {
         upto++;
         continue;
         }
      int page = in_destpage == -1 ? f->pagenum () : in_destpage;

      if (out_destpage == -1)
         out_destpage = page;
      for (const QModelIndex &pind : pages_list.value (upto++))
         if (pind.isValid ())
            {
            names << getFile (pind)->filename ();
            paths << remoteStackPath (desk, getFile (pind));
            }
      if (paths.isEmpty ())
         continue;
      dests << f->filename ();
      sourceNames << names;
      sourcePaths << paths;
      pages << page;
      }
   *destpage = out_destpage;

   auto steps = std::make_shared<Steps> ();

   steps->what = "stack";
   for (int i = 0; i < dests.size (); i++)
      {
      QString destPath = remoteStackPath (desk, getFile (index (dests [i],
                                                                parent)));
      QStringList paths = sourcePaths [i];
      int page = pages [i] + 1;

      steps->requests << [this, server, repo, destPath, paths, page] (
                            RemoteBackend::Done d) {
         if (server)
            server->stackStacks (repo, destPath, paths, page, this, d);
      };
      }
   steps->finish = [this, server, repo, dir, dests, sourceNames, sourcePaths,
                    done] (int count, err_info *err) {
      QString path = dir;
      QModelIndex parent = deskFromDirname (path);
      QModelIndexList delete_list;

      for (int i = 0; parent.isValid () && i < count; i++)
         {
         stackChangedOnServer (index (dests [i], parent));

         /* the server has already deleted the source files; drop their
            cached copies and rows */
         for (int j = 0; j < sourceNames [i].size (); j++)
            {
            QModelIndex pind = index (sourceNames [i][j], parent);

            if (server)
               server->invalidateCachedFile (repo, sourcePaths [i][j]);
            if (pind.isValid ())
               delete_list << pind;
            }
         }
      sortForDelete (delete_list);
      for (const QModelIndex &pind : delete_list)
         removeRow (pind.row (), pind.parent ());
      done (err);
   };
   runSteps (steps);
   }


void Desktopmodel::opUnstackPage (const QModelIndex &ind,
                                  std::shared_ptr<int> pagenum, bool remove,
                                  std::shared_ptr<QString> newname,
                                  OpDone done)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      {
      QModelIndex stack = ind;
      int page = *pagenum;
      QString name = *newname;
      err_info *e = opUnstackPage (stack, page, remove, name);

      *pagenum = page;
      *newname = name;
      done (e);
      return;
      }

   if (*pagenum == -1)
      *pagenum = f->pagenum ();
   /* the last page stays, as for a local stack; what is shown may lag an
      earlier change, though, in which case the server refuses it */
   if (remove && f->remoteChecked () && f->pagecount () <= 1)
      {
      done (NULL);
      return;
      }

   Desk *desk = f->desk ();
   QString dir = desk->dir ();
   QString fname = f->filename ();

   /* the server picks the new stack's name, and the new stack is a shell
      which fetches on its first read; the source is fetched again if a
      page left it */
   remote->unstackStack (desk->repoName (), remoteStackPath (desk, f),
                         *pagenum + 1, 1, remove, "", this,
                         [this, dir, fname, remove, newname, done] (
                            const RemoteBackend::Result &result) {
      if (_closing)
         return;
      if (!result.ok)
         {
         done (err_make (ERRFN, ERR_remote_op_failed2, "unstack",
                         qPrintable (result.error)));
         return;
         }
      QString name = result.json ().value ("name").toString ();
      QModelIndex ind = stackFor (dir, fname);
      File *f = getFile (ind);

      *newname = name;
      if (f)
         {
         Desk *desk = f->desk ();
         File *fnew = desk->createFile (desk->dir (), name);
         int row = desk->newFile (fnew, f, 1);
         QModelIndexList list;

         if (remove)
            stackChangedOnServer (ind);
         newItem (row, ind.parent (), list);
         refreshRemoteThumbnail (desk, remoteForFile (f), fnew);
         }
      done (NULL);
   });
   }


void Desktopmodel::opUnstackFromStack (const QModelIndex &src,
                                       std::shared_ptr<QStringList> newnames,
                                       int srcpagenum,
                                       const QList<pagepos_info> &pagepos,
                                       OpDone done)
   {
   File *f = getFile (src);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      {
      QModelIndex stack = src;
      QList<pagepos_info> pos = pagepos;

      done (opUnstackFromStack (stack, *newnames, srcpagenum, pos));
      return;
      }

   /* Ask the server for each in turn: it takes the pages out into a new
      stack, with the name asked for where that is free. Each run of
      pages starts at the same page, as the one before it has gone */
   Desk *desk = f->desk ();
   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QString fname = f->filename ();
   QString path = remoteStackPath (desk, f);
   int count = qMin (newnames->size (), pagepos.size ());
   auto steps = std::make_shared<Steps> ();

   steps->what = "unstack";
   for (int i = 0; i < count; i++)
      steps->requests << [this, server, repo, path, srcpagenum, pagepos,
                           newnames, i] (RemoteBackend::Done d) {
         if (!server)
            {
            d (RemoteBackend::Result ());
            return;
            }
         server->unstackStack (repo, path, srcpagenum + 1,
                               qMax (pagepos [i].pagecount, 1), true,
                               (*newnames) [i], this, d);
      };
   steps->each = [=] (int i, const RemoteBackend::Result &result) {
      (*newnames) [i] = result.json ().value ("name").toString ();
   };
   steps->finish = [this, dir, fname, newnames, pagepos, server,
                    done] (int upto, err_info *err) {
      QModelIndex ind = stackFor (dir, fname);
      File *f = getFile (ind);
      QList<File *> flist;

      // show those which came out, each where it was
      if (f)
         {
         Desk *desk = f->desk ();

         for (int i = 0; i < upto; i++)
            {
            File *fnew = desk->createFile (desk->dir (), (*newnames) [i]);

            desk->newFile (fnew);
            if (pagepos [i].pos != pos_at_end)
               fnew->setPos (pagepos [i].pos);
            fnew->setPagenum (pagepos [i].pagenum);
            if (server)
               refreshRemoteThumbnail (desk, server, fnew);
            flist << fnew;
            }
         if (upto)
            stackChangedOnServer (ind);
         if (!flist.isEmpty ())
            {
            insertRows (flist, ind.parent ());
            desk->dirty ();

            // the server put them after the others
            if (desk->serverLayout ())
               desk->sendMoves (false);
            else if (desk->isRemote ())
               desk->flush ();
            }
         }
      done (err);
   };
   runSteps (steps);
   }


void Desktopmodel::opUnstackStacks (const QModelIndexList &list,
                                    const QModelIndex &parent,
                                    std::shared_ptr<QList<QStringList> > newnames,
                                    OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (!remote)
      {
      QModelIndexList stacks = list;
      QList<QStringList> names;
      err_info *e = opUnstackStacks (stacks, parent, names);

      *newnames << names;
      done (e);
      return;
      }

   /* Unstack all but one of each stack's pages on the server, one at a
      time, always taking the current first page, as the local path does.
      Ask the server how many pages each has first, since what is shown
      may not yet have caught up with an earlier change */
   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QStringList stacks, paths;
   auto steps = std::make_shared<Steps> ();
   auto made = std::make_shared<QList<QStringList> > ();
   auto owner = std::make_shared<QList<int> > ();  // the stack of each request

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      if (!f)
         continue;
      QString path = remoteStackPath (desk, f);

      stacks << f->filename ();
      paths << path;
      *made << QStringList ();
      *owner << -1;
      steps->requests << [this, server, repo, path] (RemoteBackend::Done d) {
         if (server)
            server->stackStructure (repo, path, this, d);
      };
      }
   steps->what = "unstack";
   Steps *run = steps.get ();
   steps->each = [this, run, server, repo, paths, made, owner] (
                    int i, const RemoteBackend::Result &result) {
      int k = (*owner) [i];

      if (k != -1)
         {
         (*made) [k] << result.json ().value ("name").toString ();
         return;
         }

      // a stack's page count has come: unstack all its pages but one
      k = 0;
      for (int j = 0; j < i; j++)
         if ((*owner) [j] == -1)
            k++;
      QString path = paths [k];
      int count = result.json ().value ("pagecount").toInt ();

      for (int p = 1; p < count; p++)
         {
         run->requests.insert (i + p, [this, server, repo, path] (
                                         RemoteBackend::Done d) {
            if (server)
               server->unstackStack (repo, path, 1, 1, true, "", this, d);
         });
         owner->insert (i + p, k);
         }
   };
   steps->finish = [this, dir, stacks, made, newnames, done] (int,
                                                             err_info *err) {
      QString path = dir;
      QModelIndex parent = deskFromDirname (path);
      Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;

      for (int k = 0; k < stacks.size (); k++)
         {
         QModelIndex ind = parent.isValid () ? index (stacks [k], parent)
                                             : QModelIndex ();
         File *f = getFile (ind);
         QList<File *> flist;
         int pagenum = 1;

         *newnames << (*made) [k];
         if (!f || !desk || (*made) [k].isEmpty ())
            continue;
         for (const QString &name : (*made) [k])
            {
            File *fnew = desk->createFile (desk->dir (), name);

            desk->newFile (fnew, f, pagenum++);
            refreshRemoteThumbnail (desk, remoteForFile (f), fnew);
            flist << fnew;
            }
         stackChangedOnServer (ind);
         insertRows (flist, parent);
         }
      done (err);
   };
   runSteps (steps);
   }


/* Makes a stack here from a copy of a remote one and uploads it, for a
   server which cannot convert stacks itself, as one step of an
   operation. It downloads the stack at @path, has @make turn the copy
   into a new stack, and uploads that as @dest, relative to the
   repository, or under the name the server chooses if that is taken,
   which the reply's JSON gives as "name", as a conversion's does. @leaf
   and @ext are the stack's name without its extension, and that, for the
   copy. @done is called with the upload's reply, or why it failed */
static void convertHere (QObject *context, QPointer<RemoteBackend> server,
      const QString &repo, const QString &path, const QString &leaf,
      const QString &ext, const QString &dest,
      std::function<err_info *(File *copy, File *&made)> make,
      RemoteBackend::Done done)
   {
   QString dir = QDir::tempPath () + "/";
   QString name = util_findNextFilename (leaf, dir, ext) + ext;

   if (!server)
      return;
   server->downloadFile (repo, path, dir + name, context,
                         [context, server, repo, dir, name, dest, make, done] (
                            const RemoteBackend::Result &result) {
      if (!result.ok)
         {
         QFile::remove (dir + name);
         done (result);
         return;
         }

      File *copy = File::createFile (dir, name, nullptr,
                                     File::typeFromName (name));
      File *made = nullptr;
      err_info *err = copy ? copy->load ()
            : err_make (ERRFN, ERR_cannot_open_file1, qPrintable (dir + name));
      QByteArray bytes;

      if (!err)
         err = make (copy, made);
      delete copy;
      QFile::remove (dir + name);
      if (!err && !made)
         err = err_make (ERRFN, ERR_cannot_find_any_pages_in_source_document1,
                         qPrintable (name));
      if (made)
         {
         QFile in (made->pathname ());

         if (!err && in.open (QIODevice::ReadOnly))
            bytes = in.readAll ();
         else if (!err)
            err = err_make (ERRFN, ERR_cannot_open_file1,
                            qPrintable (made->pathname ()));
         QString madePath = made->pathname ();

         delete made;
         QFile::remove (madePath);
         }
      if (err || !server)
         {
         RemoteBackend::Result out;

         out.error = err ? QString (err->errstr)
                         : Desktopmodel::tr ("the server has gone");
         done (out);
         return;
         }

      // the reply gives the name the server chose, as a conversion's does
      server->uploadFile (repo, dest, bytes, false, context, done);
   });
   }


void Desktopmodel::opDuplicateStacks (const QModelIndexList &list,
                                      const QModelIndex &parent,
                                      std::shared_ptr<QStringList> namelist,
                                      File::e_type type, int odd_even,
                                      OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;
   bool convert = type != File::Type_other || odd_even != 3;

   // a local desk does it at once
   if (!remote)
      {
      QModelIndexList stacks = list;
      QStringList names;
      err_info *e = opDuplicateStacks (stacks, parent, names, type, odd_even);

      *namelist << names;
      done (e);
      return;
      }

   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QString ext = type == File::Type_other ? QString ()
                 : File::typeExt (type).mid (1);
   QStringList sources;
   auto made = std::make_shared<QStringList> ();
   auto steps = std::make_shared<Steps> ();

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      if (!f)
         continue;
      QString path = remoteStackPath (desk, f);

      sources << f->filename ();

      /* a server without conversion has a copy of the stack converted
         here, which goes back up beside it */
      if (convert && !remote->hasConvert ())
         {
         QString dest = remoteRelDir (desk, desk->dir ());
         QString typeExt = File::typeExt (type);

         dest += (dest.isEmpty () ? "" : "/") + f->leaf () + "_copy"
                 + typeExt;
         steps->requests << [this, server, repo, path, dest, type, typeExt,
                             odd_even, leaf = f->leaf (), fext = f->ext ()] (
                               RemoteBackend::Done d) {
            convertHere (this, server, repo, path, leaf, fext, dest,
                         [type, typeExt, odd_even, leaf] (File *copy,
                                                          File *&made) {
               QString dir = QDir::tempPath () + "/";
               QString uniq = util_findNextFilename (leaf + "_copy", dir,
                                                     typeExt);
               Operation op (tr ("Convert to %1").arg (File::typeName (type)),
                             copy->pagecount (), 0);

               return copy->duplicateToDesk (0, type, uniq, odd_even, op,
                                             made);
            }, d);
         };
         continue;
         }
      steps->requests << [this, server, repo, path, convert, ext, odd_even] (
                            RemoteBackend::Done d) {
         if (!server)
            return;
         if (convert)
            server->convertStack (repo, path, ext, odd_even, this, d);
         else
            server->duplicateStack (repo, path, this, d);
      };
      }
   steps->what = convert ? "convert" : "duplicate";
   steps->each = [made] (int, const RemoteBackend::Result &result) {
      *made << result.json ().value ("name").toString ();
   };
   steps->finish = [this, dir, sources, made, namelist, done] (int,
                                                              err_info *err) {
      addMadeStacks (dir, sources, *made, namelist, err, done);
   };
   runSteps (steps);
   }


void Desktopmodel::opAddFiles (const QStringList &paths,
                               const QModelIndex &parent, const QPoint &pos,
                               std::shared_ptr<QStringList> namelist,
                               OpDone done)
   {
   Desk *desk = getDesk (parent);

   if (!desk)
      {
      done (NULL);     // the folder has gone
      return;
      }

   RemoteBackend *remote = dynamic_cast<RemoteBackend *> (desk->backend ());
   QString dir = desk->dir ();

   /* put the stacks made on the desk, the first where it was asked for
      and each of the others a little further on */
   auto show = [this, dir, pos, namelist] (const QStringList &made) {
      QModelIndex parent = deskFromDirname (dir);
      Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;
      QList<File *> flist;

      *namelist << made;
      if (!desk)
         return;

      RemoteBackend *remote = dynamic_cast<RemoteBackend *> (desk->backend ());
      QPoint step (16, 16);

      for (const QString &name : made)
         {
         File *fnew = desk->createFile (desk->dir (), name);

         desk->advance ();
         desk->newFile (fnew);
         if (pos != next_free)
            fnew->setPos (pos + step * int (flist.size ()));
         if (remote)
            refreshRemoteThumbnail (desk, remote, fnew);
         flist << fnew;
         }
      if (flist.isEmpty ())
         return;
      insertRows (flist, parent);
      desk->dirty ();

      // the server put them after the others; they go where they are here
      if (desk->serverLayout ())
         desk->sendMoves (false);
      else if (desk->isRemote ())
         desk->flush ();
   };

   /* showing them can meet errors of its own, which take the place of the
      one to report, so hold on to that */
   auto finish = [show, done] (const QStringList &made, err_info *err) {
      err_info kept;

      if (err)
         kept = *err;
      show (made);
      done (err ? err_copy (&kept) : NULL);
   };

   // a local desk takes a copy of each at once
   if (!remote)
      {
      QStringList made;
      err_info *err = NULL;

      for (const QString &path : paths)
         {
         QFileInfo fi (path);
         QString name = fi.fileName ();

         // a name which is taken gives way to one which is not
         if (QFile::exists (dir + name))
            {
            QString ext = "." + fi.suffix ();

            name = desk->findNextFilename (fi.completeBaseName (), dir, ext)
               + ext;
            }

         QString to = dir + name;

         if (!QFile::copy (path, to))
            {
            err = err_make (ERRFN, ERR_could_not_copy_file2,
                            qPrintable (path), qPrintable (to));
            break;
            }
         utilSetGroup (to);
         made << name;
         }
      finish (made, err);
      return;
      }

   /* each goes up to the server, which gives it a name of its own if
      the folder has one like it */
   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString rel = remoteRelDir (desk, dir);
   auto made = std::make_shared<QStringList> ();
   auto steps = std::make_shared<Steps> ();

   for (const QString &path : paths)
      {
      QString dest = rel + (rel.isEmpty () ? "" : "/")
         + QFileInfo (path).fileName ();

      steps->requests << [this, server, repo, path, dest] (
                            RemoteBackend::Done d) {
         if (!server)
            return;

         QFile in (path);

         if (!in.open (QIODevice::ReadOnly))
            {
            RemoteBackend::Result result;

            result.error = tr ("cannot read %1").arg (path);
            d (result);
            return;
            }
         server->uploadFile (repo, dest, in.readAll (), false, this, d);
      };
      }
   steps->what = "upload";
   steps->each = [made] (int, const RemoteBackend::Result &result) {
      *made << result.json ().value ("name").toString ();
   };
   steps->finish = [finish, made] (int, err_info *err) {
      finish (*made, err);
   };
   runSteps (steps);
   }


void Desktopmodel::opUnfoldBooklets (const QModelIndexList &list,
                                     const QModelIndex &parent,
                                     std::shared_ptr<QStringList> namelist,
                                     OpDone done)
   {
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   // a local desk does it at once
   if (!remote)
      {
      QModelIndexList stacks = list;
      QStringList names;
      err_info *e = opUnfoldBooklets (stacks, parent, names);

      *namelist << names;
      done (e);
      return;
      }

   QPointer<RemoteBackend> server (remote);
   QString repo = desk->repoName ();
   QString dir = desk->dir ();
   QStringList sources;
   auto made = std::make_shared<QStringList> ();
   auto steps = std::make_shared<Steps> ();

   for (const QModelIndex &ind : list)
      {
      File *f = getFile (ind);

      if (!f)
         continue;
      QString path = remoteStackPath (desk, f);

      sources << f->filename ();

      /* a server without conversion has a copy of the booklet unfolded
         here, which goes back up beside it */
      if (!remote->hasConvert ())
         {
         QString dest = remoteRelDir (desk, desk->dir ());

         dest += (dest.isEmpty () ? "" : "/") + f->leaf () + "_unfold.max";
         steps->requests << [this, server, repo, path, dest,
                             leaf = f->leaf (), fext = f->ext ()] (
                               RemoteBackend::Done d) {
            convertHere (this, server, repo, path, leaf, fext, dest,
                         [leaf] (File *copy, File *&made) {
               QString dir = QDir::tempPath () + "/";
               QString uniq = util_findNextFilename (leaf + "_unfold", dir,
                                                     ".max");
               // each page splits into two, so the work is twice the pages
               Operation op (tr ("Unfold booklet"), 2 * copy->pagecount (),
                             0);

               return copy->unfoldBookletTo (dir + uniq + ".max", op, made);
            }, d);
         };
         continue;
         }
      steps->requests << [this, server, repo, path] (RemoteBackend::Done d) {
         if (server)
            server->unfoldStack (repo, path, this, d);
      };
      }
   steps->what = "unfold";
   steps->each = [made] (int, const RemoteBackend::Result &result) {
      *made << result.json ().value ("name").toString ();
   };
   steps->finish = [this, dir, sources, made, namelist, done] (int,
                                                              err_info *err) {
      addMadeStacks (dir, sources, *made, namelist, err, done);
   };
   runSteps (steps);
   }


void Desktopmodel::addMadeStacks (const QString &dir,
                                  const QStringList &sources,
                                  const QStringList &made,
                                  std::shared_ptr<QStringList> namelist,
                                  err_info *err, OpDone done)
   {
   QString path = dir;
   QModelIndex parent = deskFromDirname (path);
   Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;
   QList<File *> flist;

   for (int i = 0; i < made.size (); i++)
      {
      QModelIndex ind = parent.isValid () ? index (sources [i], parent)
                                          : QModelIndex ();
      File *f = getFile (ind);

      *namelist << made [i];
      if (!desk || !f)
         continue;
      File *fnew = desk->createFile (desk->dir (), made [i]);

      desk->newFile (fnew, f);
      refreshRemoteThumbnail (desk, remoteForFile (f), fnew);
      flist << fnew;
      }
   if (!flist.isEmpty ())
      insertRows (flist, parent);

   // the server put them after the others; they go where they are here
   if (desk && desk->serverLayout ())
      desk->sendMoves (false);
   done (err);
   }


void Desktopmodel::ocrPageLater (const QModelIndex &ind, int pagenum,
                                 std::function<void (err_info *err,
                                                     const QString &text)> done)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      {
      QString text;
      err_info *err = ocrLocalPage (ind, pagenum, text);

      done (err, text);
      return;
      }

   QString dir = f->desk ()->dir ();
   QString fname = f->filename ();

   queueOp ([this, dir, fname, pagenum, done] (OpDone opDone) {
      QModelIndex ind = stackFor (dir, fname);
      File *f = getFile (ind);
      RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

      if (!remote)
         {
         opDone (NULL);
         return;
         }
      Desk *desk = f->desk ();

      remote->ocrPage (desk->repoName (), remoteStackPath (desk, f),
                       pagenum + 1, this,
                       [this, dir, fname, pagenum, done, opDone] (
                          const RemoteBackend::Result &result) {
         if (_closing)
            return;      // the model is going, with what it showed
         if (!result.ok)
            {
            done (err_make (ERRFN, ERR_remote_op_failed2, "ocr",
                            qPrintable (result.error)), QString ());
            opDone (NULL);
            return;
            }

         QJsonObject reply = result.json ();
         QString text = reply.value ("text").toString ();
         QJsonObject obj = reply.value ("words").toObject ();
         QByteArray words = obj.isEmpty () ? QByteArray ()
               : QJsonDocument (obj).toJson (QJsonDocument::Compact);
         QModelIndex ind = stackFor (dir, fname);
         File *f = getFile (ind);
         RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

         /* a stack held a page at a time fetches the page again, which
            now carries what was read; otherwise the server kept the
            page's words with it, or else stored the text in the stack's
            ocr annotation, so mirror it onto the parsed cached copy */
         if (remote && sparseFor (f, remote, f->desk ()))
            stackChangedLater (ind, QList<int> () << pagenum);
         else if (f && f->remoteChecked ())
            {
            OcrPage page;

            if (!words.isEmpty () && OcrPage::fromBytes (words, page))
               f->putPageOcr (pagenum, page);
            else
               {
               QHash<int, QString> updates;

               updates [File::Annot_ocr] = text;
               f->putAnnot (updates);
               f->flush ();
               }
            }
         done (NULL, text);
         opDone (NULL);
      });
   }, [] (err_info *) {}, true);
   }


void Desktopmodel::askServerToReadLater (const QModelIndex &ind,
                                         OpDone report)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote)
      {
      report (err_make (ERRFN, ERR_remote_op_failed2, "read",
                        "the stack is not on a server"));
      return;
      }
   Desk *desk = f->desk ();

   remote->readStack (desk->repoName (), remoteStackPath (desk, f), this,
                      [this, report] (const RemoteBackend::Result &result) {
      if (_closing)
         return;
      report (result.ok ? NULL
                        : err_make (ERRFN, ERR_remote_op_failed2, "read",
                                    qPrintable (result.error)));
   });
   }


/* Brings the pages of some stacks here, a stack at a time: first its
   structure, then each page not here yet. Each time something comes, or
   fails to, it looks again at what the stack still lacks */
struct Desktopmodel::FetchJob
   {
   QList<QPersistentModelIndex> stacks;
   int next = 0;              //!< the stack being fetched
   bool askedInfo = false;    //!< its structure has been asked for
   bool askedPages = false;   //!< and the pages it lacks
   QMetaObject::Connection conn;
   OpDone done;

   //! the fetch as the user sees it, once it has had to wait for anything
   QPointer<Backgroundjob> work;
   bool over = false;         //!< it has reported, one way or the other

   //! report, once, and take the fetch off the list of work going on
   void finish (Desktopmodel *model, err_info *err)
      {
      if (over)
         return;
      over = true;
      QObject::disconnect (conn);
      if (work)
         work->deleteLater ();
      Q_UNUSED (model);
      done (err);
      }
   };


void Desktopmodel::fetchStacksLater (const QModelIndexList &list,
                                     OpDone done)
   {
   auto job = std::make_shared<FetchJob> ();

   for (const QModelIndex &ind : list)
      job->stacks << QPersistentModelIndex (ind);
   job->done = done;
   job->conn = connect (this, &Desktopmodel::contentFetched, this,
                        [this, job] () { fetchNext (job); });
   fetchNext (job);
   }


void Desktopmodel::fetchWaiting (std::shared_ptr<FetchJob> job, File *f)
   {
   /* list it with the work going on, where it can be given up: what has
      been asked for still comes, but nothing more is, and whatever
      wanted the stacks is told that it was stopped */
   if (!job->work)
      {
      job->work = new Backgroundjob (tr ("Fetching from the server"), this);
      job->work->setStoppable (true);
      connect (job->work.data (), &Backgroundjob::stopAsked, this,
               [this, job] () {
         job->finish (this, err_make (ERRFN, ERR_operation_cancelled1,
                                      "fetch"));
      });
      }
   job->work->setDetail (f->stackLeaf ());
   job->work->setProgress (job->next, job->stacks.size ());
   }


void Desktopmodel::fetchNext (std::shared_ptr<FetchJob> job)
   {
   if (job->over)
      return;
   for (; job->next < job->stacks.size ();
        job->next++, job->askedInfo = false, job->askedPages = false)
      {
      QModelIndex ind (job->stacks [job->next]);
      File *f = ind.isValid () ? getFile (ind) : nullptr;

      if (!f || !remoteForFile (f))
         continue;               // gone, or local

      // wait for anything on its way for this stack
      for (const QPersistentModelIndex &other : _pendingContent)
         if (other.isValid () && getFile (QModelIndex (other)) == f)
            {
            fetchWaiting (job, f);
            return;
            }
      for (const auto &other : _pendingPages)
         if (other.first.isValid () && getFile (QModelIndex (other.first)) == f)
            {
            fetchWaiting (job, f);
            return;
            }

      err_info *err = NULL;

      if (!f->remoteChecked ())
         {
         if (!job->askedInfo)
            {
            job->askedInfo = true;
            if (requestContent (ind))
               {
               fetchWaiting (job, f);
               return;
               }
            }
         err = err_make (ERRFN, ERR_remote_fetch_failed1,
               qPrintable (tr ("cannot fetch %1").arg (f->filename ())));
         }
      else
         {
         QList<int> lack;

         for (int pagenum = 0; pagenum < f->pagecount (); pagenum++)
            if (!pageHere (ind, pagenum))
               lack << pagenum;
         if (lack.isEmpty ())
            continue;
         if (!job->askedPages)
            {
            job->askedPages = true;
            for (int pagenum : lack)
               requestPage (ind, pagenum);
            fetchWaiting (job, f);
            return;
            }
         err = err_make (ERRFN, ERR_remote_fetch_failed1,
               qPrintable (tr ("cannot fetch page %1 of %2")
                           .arg (lack.first () + 1).arg (f->filename ())));
         }
      job->finish (this, err);
      return;
      }
   job->finish (this, NULL);
   }
