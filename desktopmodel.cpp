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

#include <assert.h>

#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>

#include "config.h"
#include "backend.h"
#include "dirmodel.h"
#include "filemax.h"
#include "remotebackend.h"

#include "qapplication.h"
#include <QPainter>
#include "qcursor.h"
#include "qmessagebox.h"
#include "qtimer.h"

#include <QDateTime>
#include <QDebug>
#include <QScopeGuard>
#include <QEventLoop>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QKeyEvent>
#include <QMimeData>
#include <QPixmap>
#include <QMouseEvent>
#include <QUndoStack>

#include "err.h"
#include "mem.h"

#include "desktopmodel.h"
#include "blockwatch.h"
#include "desktopundo.h"
#include "desk.h"
#include "file.h"
#include "imagetrim.h"
#include "op.h"
#include "pagecover.h"
#include "paperstack.h"
#include "scanformat.h"
#include "utils.h"
#include <QMutex>


// time to delay between scanning each stack, should be 0 unless testing
#define DELAY_TIME 0  //1000


Desktopmodel::Desktopmodel(QObject *parent)
      : QAbstractItemModel (parent)
   {
//    _desk = 0;
   _updateTimer = new QTimer (this);
   _updateTimer->setSingleShot (true);
   _debug_level = 0;
   _op = 0;
   _subdirs = false;
   _forceVisible = QString();
   _drop_target = 0;
   QFont font;
   _fm = new QFontMetrics (font);
   _scan_desk = 0;
   _scan_file = 0;
   _model_invalid = false;
   _minor_change = false;
   _pagenum_change = false;
   _need_scaled_image = false;
   _cloned = false;

   _flushTimer = new QTimer (this);
   connect(_flushTimer, SIGNAL(timeout()), this, SLOT(flushAllDesks()));
   _flushTimer->start(1000 * 60);  // flush every minute

   /* with --log, say how the rows change, so that a log shows what the
      views were told before a problem */
   auto rows = [this] (const char *what, const QModelIndex &parent,
                       int first, int last) {
      QString where = parent.isValid () ? getDesk (parent)->dir ()
                                        : QString ("the folders");

      qCDebug (logModel).noquote ()
         << QString ("model: rows %1 to %2 %3 '%4', now %5").arg (first)
            .arg (last).arg (what).arg (where).arg (rowCount (parent));
   };
   connect (this, &QAbstractItemModel::rowsInserted, this,
            [rows] (const QModelIndex &parent, int first, int last) {
      rows ("added to", parent, first, last);
   });
   connect (this, &QAbstractItemModel::rowsRemoved, this,
            [rows] (const QModelIndex &parent, int first, int last) {
      rows ("removed from", parent, first, last);
   });
   connect (this, &QAbstractItemModel::modelReset, this, [] () {
      qCDebug (logModel).noquote () << "model: reset";
   });

   _undo = new Desktopundostack (this);
   _undo->setModel (this);
   connect (_undo, SIGNAL (undoTextChanged (const QString &)),
      this, SIGNAL (undoTextChanged (const QString &)));
   connect (_undo, SIGNAL (redoTextChanged (const QString &)),
      this, SIGNAL (redoTextChanged (const QString &)));
   connect (_undo, SIGNAL (canUndoChanged (bool)),
      this, SIGNAL (canUndoChanged (bool)));
   connect (_undo, SIGNAL (canRedoChanged (bool)),
      this, SIGNAL (canRedoChanged (bool)));

   connect (_undo, SIGNAL (undoTextChanged (const QString &)),
      this, SIGNAL (undoChanged ()));
   connect (_undo, SIGNAL (redoTextChanged (const QString &)),
      this, SIGNAL (undoChanged ()));
   connect (_undo, SIGNAL (canUndoChanged (bool)),
      this, SIGNAL (undoChanged ()));
   connect (_undo, SIGNAL (canRedoChanged (bool)),
      this, SIGNAL (undoChanged ()));

   connect (_updateTimer, SIGNAL (timeout()), this, SLOT (nextUpdate ()));
   connect (qApp, SIGNAL (aboutToQuit ()),
               this, SLOT (aboutToQuit ()));
   if (!_unknown)
      {
      _no_access = utilIconPixmap ("no_access", 64);
      _unknown = utilIconPixmap ("unknown", 64);
      Q_ASSERT (!_no_access.isNull ());
      Q_ASSERT (!_unknown.isNull ());
      }
   }


Desktopmodel::~Desktopmodel()
   {
   /* A desk on a server saves its layout there as it goes, waiting for
      the reply.  Whatever runs meanwhile must not reach a desk which is
      already gone: a reply to an earlier request, or a view asking for a
      page and getting its reply during the next desk's save */
   _closing = true;

   /* nor build a stack in a desk going, during the save of the desk: a
      desk is out of the list as it goes, so its stacks have no place */
   _updateTimer->stop ();
   _pendingThumbnails.clear ();
   _pendingContent.clear ();
   _pendingPages.clear ();

   delete _fm;
   if (!_cloned)
      while (!_desks.isEmpty ())
         delete _desks.takeFirst ();

   // ensure the maxdesk is correctly closed (writes the maxdesk.ini file)
//    if (_desk)
//       delete _desk;
   }


#define MAX_ID 10240  // maximum ID we can assign to a 'desk' node

bool Desktopmodel::isDeskId (quintptr id)
   {
   return id < MAX_ID;
   }

/** index points to a Desk */
#define IS_DESK(ind) (isDeskId ((ind).internalId ()))

/** index points to a File */
#define IS_FILE(ind) (!isDeskId ((ind).internalId ()))

#define DESK_INDEX(row) createIndex (row, 0, row + 10)

#define FILE_INDEX(row,f) createIndex (row, 0, (void *)f)


QVariant Desktopmodel::data(const QModelIndex &index, int role) const
   {
//    qDebug () << "data" << index << role;
   if (!index.isValid() || _model_invalid)
      return QVariant();

   if (!IS_FILE (index))
      return QVariant ();

   Q_ASSERT (IS_FILE (index));
   File *f = (File *)index.internalPointer ();

   /* if we don't have valid information for this stack, make a note to get
      it. Something else may have loaded it before it was first shown, in
      which case it still needs its picture */
   if (role == Role_pixmap
       && (!f->valid () || (!f->drawn () && !f->hasImage ())))
      {
      Desktopmodel *model = (Desktopmodel *)this;

      // don't add if already there (can happen with multiple redraws of an item)
      if (!model->_pending_scan_list.contains (index))
         {
         // restart the timer if not running
         if (_pending_scan_list.isEmpty ())
            _updateTimer->start (DELAY_TIME);
         model->_pending_scan_list << index;
         }
      }

   switch (role)
      {
      case Qt::DecorationRole :
         return QIcon (f->pixmap ());

      case Qt::DisplayRole :
      case Qt::EditRole :
         return f->basename ();

      case Role_position :
         return f->pos ();

      case Role_preview_maxsize :
         return previewSize (f);

      case Role_pixmap :
         if (waitingForImage (f))
            return waitingPixmap (previewSize (f));
         return f->pixmap ();

      case Role_pagenum :
         return f->pagenum ();

      case Role_pagename :
         return f->pageTitle (-1);

      case Role_pagecount :
         return f->knownPagecount ();

      case Role_title_maxsize :
         return f->titleMaxsize ();

      case Role_pagename_maxsize :
         return f->pagenameMaxsize ();

      // this is only a guess, since we don't know what font will be used
      case Role_maxsize :
         {
         QSize size;

         // use the maximum width
         // for height, use the pixmap preview plus 3 lines of text
         size = previewSize (f);
         size = size.expandedTo (f->titleMaxsize ());
         size = size.expandedTo (f->pagenameMaxsize ());
         size.setHeight (previewSize (f).height () + 3 * _fm->height ());
         return size;
         }

      // returns a string list of all the page names
      case Role_pagename_list :
         {
         QStringList name;
         int i;

         /* a stack not read yet has its pages' titles if the server
            listed them */
         int count = f->pagecount ();

         if (!count && f->titlesListed ())
            count = f->knownPagecount ();
         for (i = 0; i < count; i++)
            name << f->pageTitle (i);
         return name;
         }

      case Role_valid :
         return f->valid ();

      case Role_droptarget :
         return _drop_target && index == *_drop_target;

      case Role_message :
         if (f->err ())
            return QString(f->err ()->errstr);
         else
            {
            QString str;

            str = imageInfo (index, f->pagenum (), true);
/*
            util_bytes_to_user (numstr, f->size);
            str = QString ("%1 page%2, %3").arg (f->pagecount).arg (f->pagecount > 1 ? "s" : "").arg (numstr);
*/
            if (_subdirs)
               str += ", at " + stackLocation (f);
            return str;
            }

      case Role_pathname :
         return f->pathname ();

      case Role_filename :
         return f->filename ();

      case Role_author :
         return getAnnot (index, File::Annot_author);

      case Role_title :
         return getAnnot (index, File::Annot_title);

      case Role_keywords :
         return getAnnot (index, File::Annot_keywords);

      case Role_notes :
         return getAnnot (index, File::Annot_notes);

      case Role_ocr :
         return getAnnot (index, File::Annot_ocr);

      case Role_error :
         if (f->err ())
            return QString(f->err ()->errstr);
         break;

      case Role_size :
      case Role_modified :
         {
         /* a stack on a server has the size and time its listing gave;
            one here is looked at afresh, as it may have changed */
         Desk *desk = getDesk (parent (index));

         if (!desk || !desk->isRemote ())
            {
            QFileInfo fi (f->pathname ());

            f->setSize (fi.size ());
            f->setTime (fi.lastModified ());
            }
         if (role == Role_size)
            return f->size ();
         return f->time ();
         }
      }

   return QVariant();
   }


bool Desktopmodel::setData(const QModelIndex &index, const QVariant &value, int role)
   {
   bool changed = false;
   bool pagenum_change = false;

   if (!index.isValid() || !IS_FILE (index))
      return false;

   Q_ASSERT (IS_FILE (index));
   File *f = (File *)index.internalPointer ();

   switch (role)
      {
      case Qt::EditRole :
         renameStack (index, value.toString ());
         break;

      case Qt::DecorationRole :
      case Qt::DisplayRole :
      case Role_pixmap :
      case Role_pagecount :
         break;

      case Role_pagename :
         renamePage (index, value.toString ());
         break;

      case Role_preview_maxsize :
         /* the stand-in for an image still to come says nothing of its
            size, and a stack shown by its cover is the cover's size */
         if (!waitingForImage (f) && !coverShown (f))
            f->setPreviewMaxsize (value.toSize ());
         break;

      case Role_title_maxsize :
         f->setTitleMaxsize (value.toSize ());
         break;

      case Role_pagename_maxsize :
         f->setPagenameMaxsize (value.toSize ());
         break;

      case Role_position :
         f->setPos (value.toPoint ());
         changed = true;
         break;

      case Role_pagenum :
         {
         int newpage = value.toInt ();

         if (newpage < 0)
            newpage = 0;
         if (newpage >= f->knownPagecount ())
            newpage = f->knownPagecount () - 1;
         if (newpage != f->pagenum ())
            {
            f->setPagenum (newpage);
            changed = true;
            pagenum_change = true;
            }
         break;
         }
      }

   if (changed)
      {
      QString pagename;

      /* a remote stack's page that is not here is drawn from the
         server's thumbnail of it */
      if (!pagenum_change || !fetchRemoteThumbnail (f))
         updatePixmap (f);
      //FIXME: better to emit our own signal which tells Desktopdelegate to just update the pixmap
      _minor_change = true;
      _pagenum_change = pagenum_change;
      emit dataChanged (index, index);
      _pagenum_change = false;
      _minor_change = false;
      }
   return true;
   }


Qt::ItemFlags Desktopmodel::flags(const QModelIndex &index) const
   {
   if (index.isValid())
      return (Qt::ItemIsEnabled | Qt::ItemIsSelectable
         | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled | Qt::ItemIsEditable);

   return Qt::ItemIsDropEnabled;
   }


int Desktopmodel::rowCount(const QModelIndex &parent) const
   {
   int count;

   if (!parent.isValid())
      count = _desks.size ();
   else if (IS_DESK (parent))
      count = getDesk (parent)->rowCount (); //fileCount ();
   else
      count = 0;
//    qDebug () << "rowCount" << parent << count;
   return count;
   }


int Desktopmodel::columnCount(const QModelIndex &parent) const
   {
   if (IS_DESK (parent))
      return 1;
   return 0;
   }


Qt::DropActions Desktopmodel::supportedDropActions() const
   {
   return Qt::CopyAction | Qt::MoveAction;
   }


QModelIndex Desktopmodel::index (int row, int column, const QModelIndex &parent) const
   {
   QModelIndex ind;

//    debug () << "index row =" << row;
//    if (row == -1)
//       {
//       debug () << "bad row =" << row;
//       }
   if (parent == QModelIndex ())
      {
      if (column == 0 && row >= 0 && row < _desks.size ())
   //       printf ("%d, pixmap = %p\n", row, di->pixmap);
         ind = DESK_INDEX (row);
      }
   else if (IS_DESK (parent))
      {
      // the parent is a desk node
      Desk *desk = _desks [parent.internalId () - 10];

      if (column == 0 && row >= 0 && row < desk->fileCount ())
         ind = FILE_INDEX (row, desk->getFile (row));
      }
//    qDebug () << "index" << parent << "row" << row << "ind" << ind;
   return ind;
   }


QModelIndex Desktopmodel::index (const QString &fname, QModelIndex parent) const
   {
   if (parent == QModelIndex ())
      {
      for (int row = 0; row < _desks.size (); row++)
         {
         Desk *desk = _desks [row];

         if (desk->dir () == fname)
            return DESK_INDEX (row);
         }
      }
   else  // must be a desk
      {
      Desk *desk = getDesk (parent);
      int row;
      File *f = desk->findFile (fname, row);

      if (f)
         return FILE_INDEX (row, f);
      }
   return QModelIndex ();
   }


QModelIndex Desktopmodel::parent(const QModelIndex &item) const
   {
   if (IS_FILE (item))
      {
      // this is a file node, so the parent will be a desk
      File *file = (File *)item.internalPointer ();
      Desk *desk = file->desk ();
      int row = _desks.indexOf (desk);
      Q_ASSERT (row != -1);
//       qDebug () << "parent" << item;
      return DESK_INDEX (row);
      }

   // otherwise parent is the root index
   return QModelIndex ();
   }


File *Desktopmodel::fileForPath (const QString &pathname) const
   {
   QString path = QDir::cleanPath (pathname);
   QFileInfo fi (path);
   QString dir = fi.path () + "/", name = fi.fileName ();
   File *other = nullptr;

   for (Desk *desk : _desks)
      for (int i = 0; i < desk->fileCount (); i++)
         {
         File *f = desk->getFile (i);

         // this is asked often, so look at the name before the whole path
         if (!f || f->filename () != name
             || QDir::cleanPath (f->pathname ()) != path)
            continue;
         if (desk->dir () == dir)
            return f;
         other = f;
         }
   return other;
   }


bool Desktopmodel::removeDesk (const QString &pathname)
   {
   QModelIndex ind = index (pathname + "/", QModelIndex ());

   if (ind == QModelIndex ())
      {
      qDebug () << "Cannot find desk for" << pathname;
      return false;
      }

   // TODO: check that when re-adding it reuses the same Desk
   if (!IS_DESK (ind))
      {
      qDebug() << "Cannot removeDesk() on a non-Desk";
      return false;
      }

   Desk *desk = getDesk (ind);

   Q_ASSERT (desk);

   int item = ind.row ();

   beginRemoveRows (ind.parent (), ind.row (), ind.row ());
   _listing.remove (desk);
   delete desk;
   _desks.removeAt(item);
   endRemoveRows ();
   return true;
   }

void Desktopmodel::setModelConv (Desktopmodelconv *modelconv)
   {
   _modelconv = modelconv;
   }


QDebug Desktopmodel::debug (void) const
   {
   return qDebug () << "Desktopmodel";
   }


Desktopundostack *Desktopmodel::getUndoStack (void)
   {
   return _undo;
   }


File *Desktopmodel::getFile (const QModelIndex &index) const
   {
   _modelconv->assertIsSource (0, &index, 0);

   if (!index.isValid ())
      return NULL;
   if (!IS_FILE (index))
      {
      qDebug () << "bad getFile" << index << index.internalId ();
      }
   Q_ASSERT (IS_FILE (index));
   File *f = (File *)index.internalPointer ();
//    if (!f->max && di->valid)
//       qDebug () << "max is null, di->valid=" << di->valid;
//    Q_ASSERT (!di->valid || f->max);
   return f;
   }


Desk *Desktopmodel::getDesk (const QModelIndex &index) const
   {
   _modelconv->assertIsSource (0, &index, 0);

   if (!index.isValid ())
      return NULL;
   Q_ASSERT (IS_DESK (index));

//       debug () << "rowCount" << _items.size ();
   Desk *desk = _desks [index.internalId () - 10];
//    if (!f->max && di->valid)
//       qDebug () << "max is null, di->valid=" << di->valid;
//    Q_ASSERT (!di->valid || f->max);
   return desk;
   }


QString &Desktopmodel::deskRootDir (QModelIndex ind)
   {
   return _desks [ind.row ()]->rootDir ();
   }


pagepos_info Desktopmodel::getPosData (const QModelIndex &index) const
   {
   pagepos_info pos;

   pos.pos = QPoint (-1, -1);
   pos.pagenum = -1;
   if (index.isValid ())
      {
      File *f = getFile (index);

      pos.pos = f->pos ();
      pos.pagenum = f->pagenum ();
      pos.pagecount = f->pagecount ();
      pos.dir = f->pathname ().left (f->pathname ().lastIndexOf ('/') + 1);
      }
   return pos;
   }


#if 0// these functions not needed?
void Desktopmodel::savePersistentIndexes (void)
   {
   QModelIndexList list = persistentIndexList ();

   _persistent_filenames = listToFilenames (list);
   qDebug () << "savePersistentIndexes" << _persistent_filenames.size ();
   foreach (QString str, _persistent_filenames)
      qDebug () << "   " << str;
   }


void Desktopmodel::restorePersistentIndexes (void)
   {
   qDebug () << "restorePersistentIndexes" << _persistent_filenames.size ();
   foreach (QString str, _persistent_filenames)
      qDebug () << "   " << str;
   QModelIndexList list = listFromFilenames (_persistent_filenames);
   changePersistentIndexList (persistentIndexList (), list);
   }
#endif


QString Desktopmodel::deskToDirname (QModelIndex parent)
   {
   Desk *desk = getDesk (parent);

   return desk->dir ();
   }


QModelIndex Desktopmodel::deskFromDirname (const QString &dir)
   {
   /* a desk's directory ends with a slash, unless it has none, as with
      the results of a search; a caller's may not */
   bool bare = dir.isEmpty () || dir.endsWith ('/');

   return index (bare ? dir : dir + "/", QModelIndex ());
   }


QString Desktopmodel::activityRoot (const QString &dir)
   {
   QModelIndex parent = deskFromDirname (dir);
   Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;

   // a change can be made in a folder which has not been shown
   if (!desk && _dirmodel && !Dirmodel::isServerPath (dir))
      return _dirmodel->rootForPath (QDir::cleanPath (dir));
   if (!desk || desk->isRemote () || isRemoteDir (dir))
      return QString ();
   return desk->rootDir ();
   }


RemoteBackend *Desktopmodel::activityServer (const QString &dir,
                                             QString &root, QString &repo)
   {
   QModelIndex parent = deskFromDirname (dir);
   Desk *desk = parent.isValid () ? getDesk (parent) : nullptr;
   RemoteBackend *remote = desk
         ? dynamic_cast<RemoteBackend *> (desk->backend ()) : nullptr;

   if (remote)
      {
      root = desk->rootDir ();
      repo = desk->repoName ();
      }
   return remote;
   }


void Desktopmodel::recordActivity (Activity whole, QList<Activity> parts)
   {
   QString root = activityRoot (QFileInfo (whole.path).path ());

   if (root.isEmpty ())
      return;

   ActivityLog log (root);
   QDir top (root);

   whole.path = top.relativeFilePath (whole.path);
   if (!whole.from.isEmpty ())
      whole.from = top.relativeFilePath (whole.from);
   if (log.add (whole))
      return;
   for (Activity &part : parts)
      {
      part.path = top.relativeFilePath (part.path);
      if (!part.from.isEmpty ())
         part.from = top.relativeFilePath (part.from);
      part.who = whole.who;
      part.group = whole.id;
      if (log.add (part))
         break;
      }
   emit activityRecorded (root);
   }


QStringList Desktopmodel::listToFilenames (const QModelIndexList &list)
   {
   QModelIndex ind;
   QStringList slist;

   // add the filename for each index to the list
   foreach (ind, list)
      if (ind.isValid ())
         slist << getFile (ind)->filename ();
   return slist;
   }


QModelIndexList Desktopmodel::listFromFilenames (const QStringList &slist,
      QModelIndex parent)
   {
   QString fname;
   QModelIndex ind;
   QModelIndexList list;

   // work through each filename in turn
   foreach (fname, slist)
      {
      // search through all files looking for a match
      ind = index (fname, parent);

      // did the file disappear since we added it to the undo list?
      if (ind == QModelIndex ())
         printf ("Warning: filename '%s' is not present, but should be\n", qPrintable (fname));

      // add the model index (found or not) to the list
      list << ind;
      }
   return list;
   }


void Desktopmodel::sortForDelete (QModelIndexList &list)
   {
   if (list.size () < 2)
      return;

   // get a list of the rows
   QList<int> ilist;
   QModelIndex ind, parent = list [0].parent ();
   foreach (ind, list)
      ilist << ind.row ();

   // sort the list
   std::sort (ilist.begin (), ilist.end (), std::greater<int> ());

   // and create a sorted index list
   list.clear ();
   int i;
   foreach (i, ilist)
      {
      list << index (i, 0, parent);
      // printf ("   %d\n", i);
      }
   }


typedef struct sort_info
   {
   QModelIndex ind;
   QPoint pos;
   } sort_info;


bool Desktopmodel::positionBefore (const QPoint &a, const QPoint &b)
   {
   int diff;

   diff = b.y () - a.y ();
   if (diff > 80)
      return true;
   else if (diff < -80)
      return false;
   return a.x () < b.x ();
   }


static bool positionLessThan (const sort_info &s1, const sort_info &s2)
   {
   return Desktopmodel::positionBefore (s1.pos, s2.pos);
   }


void Desktopmodel::sortByPosition (QModelIndexList &list)
   {
   if (list.size () < 2)
      return;

   // get a list of the positions
   QList<sort_info> ilist;
   QModelIndex ind, parent = list [0].parent ();
   foreach (ind, list)
      {
      sort_info s;

      s.ind = ind;
      s.pos = getFile (ind)->pos ();
      ilist << s;
      }

   // sort the list
   std::stable_sort (ilist.begin (), ilist.end (), positionLessThan);

   // and create a sorted index list
   list.clear ();
   sort_info s;
   foreach (s, ilist)
      list << index (s.ind.row (), 0, parent);
   }


void Desktopmodel::buildItem (QModelIndex index)
   {
//    qDebug () << "buildItem" << index;
   File *f = getFile (index);

   // whether or not this works, it need not be asked for again
   f->setDrawn ();

   /* A remote stack that hasn't been fetched yet has nothing local to
      load.  Mark it valid so the pixmap-update queue doesn't retry it
      endlessly; its page count stays zero, which is how
      ensureContent() knows a download is still needed.  The
      server-rendered thumbnail stands in for the preview. */
   Desk *fdesk = f->desk ();
   if (fdesk && fdesk->isRemote () && !QFile::exists (f->pathname ()))
      {
      f->setValid (true);
      emit dataChanged (index, index);
      return;
      }

   // how long it takes to read, for IoStats
   QElapsedTimer timer;

   timer.start ();

   // if we can't load it, still mark it as valid otherwise we will keep loading it
   if (f->load ())
      f->setValid (true);

   // the stack may be shown by its cover
   checkCover (index, f, false);

   /* if we are asking for a page that has not been added yet, do nothing.
      This happens during scanning */
   if (f->pagenum () < f->pagecount ())
      updatePixmap (f);   // regenerate the pixmap
   IoStats::spent (f->pathname (), timer.elapsed ());

   /* tell the view that the data has changed. The view will request the
      new data. Note that if we don't have information about the item
      size or titlesize yet, this will be calculated by the view (actually
      delegate) and then stored back in the model */
   emit dataChanged (index, index);
   }


bool Desktopmodel::coverShown (File *f) const
   {
   return f->coverPage () >= 0 && !remoteForFile (f);
   }


QSize Desktopmodel::previewSize (File *f) const
   {
   return coverShown (f) ? f->coverSize () : f->previewMaxsize ();
   }


void Desktopmodel::checkCover (const QModelIndex &index, File *f, bool now)
   {
   // only a .max stack here can have a cover, for now
   if (f->type () != File::Type_max || remoteForFile (f))
      return;

   switch (f->coverState ())
      {
      case File::Cover_known :
         return;
      case File::Cover_noted :
         // nothing need be read if the stack is as it was when noted
         if (f->coverNoteCurrent ())
            {
            f->confirmCover ();
            return;
            }
         break;
      case File::Cover_unknown :
      case File::Cover_stale :
         break;
      }

   if (now || f->coverPage () >= 0)
      findCover (f);
   else if (!_pending_cover_list.contains (index))
      {
      _pending_cover_list << index;
      if (!_updateTimer->isActive ())
         _updateTimer->start (DELAY_TIME);
      }
   }


void Desktopmodel::findCover (File *f)
   {
   int pagenum = -1;
   QString text;
   QSize size;

   // a stack which cannot be read is taken as having none, for now
   err_info *err = f->findCover (pagenum, text);

   if (!err && pagenum >= 0)
      {
      Pagecover cover;
      QSize preview;
      int bpp;

      // the cover is shown at the scale of a preview, as the pages are
      Pagecover::parse (text, cover);
      err = f->getPreviewInfo (pagenum, preview, bpp);
      if (!err && !preview.isEmpty ())
         size = Imagetrim::areaToRect (preview, cover.box ()).size ();
      if (size.isEmpty ())
         pagenum = -1;
      }
   f->noteCover (err ? -1 : pagenum, text, size, !err);
   }


void Desktopmodel::laterCover (const QModelIndex &index)
   {
   File *f = getFile (index);

   // it may have been looked through since, or gone
   if (!f || f->coverState () == File::Cover_known)
      return;

   int before = f->coverPage ();

   checkCover (index, f, true);
   if (f->coverPage () == before && before < 0)
      return;
   if (f->pagenum () < f->pagecount ())
      updatePixmap (f);
   _minor_change = true;
   emit dataChanged (index, index);
   _minor_change = false;
   }


void Desktopmodel::updatePixmap (File *f)
   {
   f->pixmap (true);
   if (!coverShown (f) || !f->hasImage ())
      return;

   QPixmap pm = f->pixmap ();

   // the cover page shows just the cover
   if (f->pagenum () == f->coverPage ())
      {
      Pagecover cover;

      if (Pagecover::parse (f->coverText (), cover) && !cover.isWholePage ())
         pm = pm.copy (Imagetrim::areaToRect (pm.size (), cover.box ()));
      }

   // and every page fits in the cover's size, as the stack takes that size
   QSize bound = f->coverSize ();

   if (pm.width () > bound.width () || pm.height () > bound.height ())
      pm = pm.scaled (bound, Qt::KeepAspectRatio, Qt::SmoothTransformation);
   f->setThumbnail (pm);
   }


void Desktopmodel::aboutToQuit (void)
   {
   // we need to make sure that the maxdesk.ini file is saved
/*FIXME: port this
   if (_desk)
      {
      delete _desk;
      _desk = 0;
      }
*/
   }


QString Desktopmodel::getAnnot (QModelIndex ind, File::e_annot type) const
   {
   File *f = getFile (ind);
   QString text;

   text.clear ();

   /* a stack which has not been read yet, or has not come from its server,
      has nothing to read its annotations from. That is not a fault of the
      stack, so leave its error alone */
   if (!f->valid()
       || (!f->remoteChecked()
           && const_cast<Desktopmodel *>(this)->remoteForFile(f)))
      return text;
   if (f)
      f->setErr (f->getAnnot (type, text));
   return text;
   }


/*************************** scanning support functions *****************************/

err_info *Desktopmodel::beginScan (QModelIndex parent, const QString &stack_name)
   {
   Desk *desk;
   QModelIndexList list;
   int row;
   err_info *err = NULL;

   // work out which desk to scan into
   desk = getDesk (parent);
   if (!desk)
      err = err_make (ERRFN, ERR_do_not_have_a_valid_directory_to_scan_into);

   if (!err)
      // create the new stack
      err = desk->addPaperstack (stack_name, _scan_file, row);

   if (err)
   {
       // give up, and make a note to ignore future signals
       _scan_err = true;
       return err;
   }
   
   // stop this maxdesk from being disposed while we are scanning into it
   desk->setAllowDispose (false);

   /* a stack scanned into a folder on a server is made here and only
      uploaded once confirmed, so nothing should fetch it from the server
      meanwhile, which would close it under the scan */
   if (remoteForFile (_scan_file))
      _scan_file->setRemoteChecked (true);

   // add to the model
   newItem (row, parent, list);

   emit beginningScan (list [0]);

   /** set this last, since emitting beginningScan() may call checkScanStack()
       which will get confused if we have already switch to the new stack */
   _scan_desk = desk;
   _scan_parent = parent;
   _scan_err = false;
   return NULL;
   }


err_info *Desktopmodel::cancelScan (void)
   {
   if (_scan_err)
      return NULL;
   Q_ASSERT (_scan_desk && _scan_file);

   QModelIndex ind = index (_scan_file->filename (), _scan_parent);

   // emit a signal for the benefit of pagewidget - it will remove its pages
   emit endingScan (true);

   // allow the scanning maxdesk to be disposed (we have finished scanning into it)
   _scan_desk->setAllowDispose (true);

//   QModelIndex parent = _scan_parent;
   _scan_parent = QModelIndex ();
   _scan_desk = 0;
   _scan_file = 0;

   /* a cancelled scan into a remote desk was never uploaded, so
      remove only the cached copy and the row - the server has
      nothing to delete */
   if (ind.isValid () && getFile (ind) && remoteForFile (getFile (ind)))
      {
      err_info *e = getFile (ind)->remove ();

      removeRow (ind.row (), ind.parent ());
      return e;
      }

   // remove the stack in the maxdesk if it is there
   return opDeleteStack (ind);
   }


err_info *Desktopmodel::confirmScan (QString *fname, File **filep,
                                     OpDone uploaded)
   {
//    qDebug () << "Desktopmodel::confirmScan";
   Q_ASSERT (_scan_desk && _scan_file);

   // flush the item
   CALL (_scan_file->flush ());

   /* one to be kept as a PDF is turned into one once the user has done
      with it; a folder on a server keeps it as it is for now */
   if (ScanFormat::pdf () && _scan_file->type () == File::Type_max
       && !remoteForFile (_scan_file))
      _to_pdf << _scan_file->pathname ();

   /* a stack scanned into a remote desk exists only in the local
      cache so far; push the finished file to the server (which may
      rename it on a clash, updating the file object) */
   if (remoteForFile (_scan_file))
      uploadScanStack (_scan_file, [uploaded] (err_info *err) {
         if (uploaded)
            uploaded (err);
      });

   if (fname)
      *fname = _scan_file->filename ();
   if (filep)
      *filep = _scan_file;
   QModelIndex ind = index (_scan_file->filename (), _scan_parent);

// this comment might not be relevant since Desktopmodel was enhanced to have multiple maxdesks:
   /* at this point, although we have just flushed the item, it is possible
      that the model does not have a valid max pointer (getFile(ind)->max).
      This can happen when the user starts a scan, then clicks to another
      folder then clicks back. Since the scan has not been flushed to the
      filesystem yet, its stack might be blank and will have given an error
      when loaded.

      We are about to commit the scan, which will rely on the max pointer
      being correct. The fix for this is in scanCommitPages() where we
      re-read the stack */

   // emit a signal for the benefit of pagewidget
   // this may call scanCommitPages()
   emit endingScan (false);

   _scan_desk = 0;
   _scan_file = 0;

   if (ind != QModelIndex ())
      {
      //desk->rescanFile (getFile (ind));  // shouldn't need to do this now
      buildItem (ind);
      }
   return NULL;
   }


err_info *Desktopmodel::addPageToScan (const Filepage *mp, const QString &coverageStr)
   {
   if (_scan_err)
      return NULL;
   CALL (_scan_file->addPage (mp, false));
//    qDebug () << "Desktopmodel::addPageToScan, page count" << _scan_file->pagecount;
   emit newScannedPage (coverageStr, mp->markBlank (), mp->_rotate);
   return NULL;
   }


bool Desktopmodel::scanWaitsForPdf (const QModelIndex &ind) const
   {
   File *f = ind.isValid () ? getFile (ind) : nullptr;

   return f && _to_pdf.contains (f->pathname ());
   }


err_info *Desktopmodel::convertScan (const QModelIndex &ind,
                                     QModelIndex *newind)
   {
   if (newind)
      *newind = ind;
   if (!scanWaitsForPdf (ind))
      return NULL;

   File *max = getFile (ind);
   QString from = max->pathname ();
   QModelIndex parent = ind.parent ();
   Desk *desk = max->desk ();

   // whatever happens, it is not tried again
   _to_pdf.removeAll (from);

   /* the PDF has the stack's name, which the .max is about to give up,
      unless another stack has it */
   QString uniq = max->stackLeaf ();

   if (QFileInfo::exists (desk->dir () + uniq + ".pdf"))
      uniq = desk->findNextFilename (uniq, QString (), ".pdf");
   Operation op (tr ("Save the scan as a PDF"), max->pagecount (), 0);
   File *pdf = nullptr;

   CALL (max->load ());
   CALL (max->duplicateToDesk (desk, File::Type_pdf, uniq, 3, op, pdf));

   // the PDF goes where the scan is, in its place
   pdf->setPos (max->pos ());
   QList<File *> flist;

   flist << pdf;
   insertRows (flist, parent);

   QString to = pdf->pathname ();
   QString name = pdf->filename ();

   // anything waiting to be done to the stack carries on with the PDF
   emit stackMoved (from, to);

   QModelIndex old = ind;

   CALL (opDeleteStack (old));

   Activity act;

   act.action = Activity::A_rename;
   act.from = from;
   act.path = to;
   act.note = tr ("kept as a PDF");
   recordActivity (act);

   QModelIndex made = index (name, parent);

   if (newind)
      *newind = made;
   emit scanConverted (from, made);
   return NULL;
   }


err_info *Desktopmodel::convertScans (const QModelIndex &except)
   {
   File *keep = except.isValid () ? getFile (except) : nullptr;
   QString keep_path = keep ? keep->pathname () : QString ();
   err_info *first = nullptr;

   for (const QString &path : QStringList (_to_pdf))
      {
      if (path == keep_path)
         continue;

      QFileInfo fi (path);
      QModelIndex desk = index (fi.path () + "/", QModelIndex ());
      QModelIndex ind = desk.isValid () ? index (fi.fileName (), desk)
                                        : QModelIndex ();

      // a stack which has gone, such as when all its pages were blank
      if (!ind.isValid ())
         {
         _to_pdf.removeAll (path);
         continue;
         }

      err_info *err = convertScan (ind);

      if (err && !first)
         first = err;
      }
   return first;
   }


void Desktopmodel::pageStarting (Paperscan &scan, const PPage *page)
   {
   UNUSED (scan);
   UNUSED (page);
   pageStarting ();
   }


void Desktopmodel::pageStarting (void)
   {
   if (_scan_err)
      return;
//    qDebug () << "pageStarting" << scan.getPagenum (page);

   // no scaled image size registered as yet
   _need_scaled_image = false;
   _scaled_image_size = QSize ();
   _scaled_linenums.clear ();
   _scaled_factors.clear ();
   emit beginningPage ();
   }


void Desktopmodel::pageProgress (Paperscan &scan, const PPage *page)
   {
   QImage image;
   const char *data = 0;
   int scaled_linenum;
   int size = 0;
   QSize surface;
   bool ok;

   if (_scan_err)
      return;

   ok = scan.getData (page, data, size);
   if (ok && getNewScaledImage (scan, page, data, size, image, scaled_linenum,
                                surface))
      emit newScaledImage (image, scaled_linenum, page->pagenum (), surface);
   }


#if QT_VERSION >= 0x040400
#define USE_24BPP
#endif


bool Desktopmodel::getNewScaledImage (Paperscan &scan, const PPage *page,
      const char *data, int nbytes, QImage &image, int &scaled_linenum,
      QSize &surface)
   {
   int width, height;
   int depth, stride;

   if (_need_scaled_image && scan.getPageDetails (page, width, height, depth, stride)
       && stride && width > 0 && height > 0)
      {
      int linenum, lines;
      int pagenum = page->pagenum ();

      /* scale the page to fit the box, keeping its shape, and place
         each band with that same factor, so bands butt up against each
         other whatever shape the page is. The surface is the page's
         scaled shape, not the box */
      double scale = qMin ((double)_scaled_image_size.width () / width,
                           (double)_scaled_image_size.height () / height);

      surface = QSize (qMax (1, qRound (width * scale)),
                       qMax (1, qRound (height * scale)));

      /* progress is tracked per page, so front and back can advance
       * independently during a progressive duplex scan. Default 0 for a
       * page we haven't seen yet. When the back end learns the page's
       * true height part way through (fujitsu ald) the factor can change:
       * carry the progress over in the new scale, as the surface is */
      int prev_linenum = _scaled_linenums.value (pagenum, 0);
      double prev_scale = _scaled_factors.value (pagenum, scale);

      if (prev_scale != scale)
         prev_linenum = qRound (prev_linenum * scale / prev_scale);
      _scaled_factors.insert (pagenum, scale);

      // how many scan lines worth of data do we have?
      lines = nbytes / stride;

      // what scaled line number are we up to now?
      linenum = (int)(lines * scale);

      /** we must have at least 2 lines to work with to be sure of getting a
          single line result */
      if (linenum - prev_linenum < 2)
         return false;

      // start from the previous scaled line, to give us a a of margin
      // otherwise we might get gaps in the final image
      int scaled_from = prev_linenum;
      if (scaled_from > 0)
         scaled_from--;

      /* we now need to generate an image from scaled lines prev_linenum
         to linenum. First work out the input (unscaled) line numbers */
      int from_linenum = (int)(scaled_from / scale);
      int to_linenum = qMin (lines, (int)(linenum / scale));

      if (to_linenum <= from_linenum)
         return false;
//       qDebug () << "getNewScaledImage bytes " << nbytes << " lines from" << from_linenum << to_linenum;
      Filepage::getImageFromLines (data + stride * from_linenum, width,
         to_linenum - from_linenum, depth, stride, image);
      if (image.format () == QImage::Format_Indexed8)
#ifdef USE_24BPP
         image = image.convertToFormat (QImage::Format_RGB888);
#else
         image = image.convertToFormat (QImage::Format_RGB32);
#endif

      image = image.scaled (surface.width (), linenum - scaled_from);
      if (!image.height ())
         return false;
//       qDebug () << "desktopmodel image" << image.width () << image.height ()<< image.format ();
      scaled_linenum = scaled_from;
      _scaled_linenums.insert (pagenum, linenum);
      return true;
      }
   return false;
   }


void Desktopmodel::registerScaledImageSize (const QSize &size)
   {
   /* note that we need to generate scaled images (via emit newScaledImage()
      whenever we receive new data for this page */
   _need_scaled_image = true;
   if (_scaled_image_size != size)
      {
      // if the size has changed, start the image again
      _scaled_image_size = size;
      _scaled_linenums.clear ();
   _scaled_factors.clear ();
      }
   }


int Desktopmodel::getScanSize (void)
   {
   return _scan_file ? _scan_file->getSize () : 0;
   }


err_info *Desktopmodel::scanCommitPages (QModelIndex &ind, int del_count,
      QBitArray &pages, bool allow_undo)
   {
   err_info *err = NULL;

   if (_scan_err)
      return NULL;

   /* How many pages the stack has, which is not always how many rows
      the page view holds: a page which started but never finished, or
      one from a stack the view was left showing, is a row with no page
      behind it. Asking the stack means that a scan whose every page
      was blank takes the stack away with them, instead of trying to
      empty it page by page */
   File *file = getFile (ind);
   int count = file ? file->pagecount () : pages.size ();

    // do nothing - nothing to delete
   if (!del_count)
      ;

   // delete whole stack
   else if (del_count >= count)
      {
      /*if (use_desk)
         err = _scan_desk->remove (_scan_file);
      else*/ if (allow_undo)
         trashStack (ind);
      else
         err = opDeleteStack (ind);
      }

   // delete a selection of pages
   else
      {
      QByteArray ba;

      /*if (use_desk)
         err = _scan_desk->removePages (_scan_file, pages, ba, count);
      else*/ if (allow_undo)
         deletePages (ind, pages);
      else if (!file || !isRemoteDir (file->desk ()->dir ()))
         err = opDeletePages (ind, pages, ba, del_count);

      /* a stack on a server has its pages deleted there, after anything
         queued for it, such as its upload, without waiting */
      else
         {
         QString dir = file->desk ()->dir ();
         QString name = file->filename ();

         queueOp ([this, dir, name, pages] (OpDone done) {
            opDeletePages (stackFor (dir, name), pages,
                           std::make_shared<QByteArray> (),
                           std::make_shared<int> (0), done);
         }, [name] (err_info *e) {
            if (e)
               qWarning () << "Desktopmodel: cannot delete the blank pages of"
                           << name << ":" << e->errstr;
         }, true);
         }
      }
   return err;
   }


/***************************************************************************/

bool Desktopmodel::checkerr (err_info *err)
   {
   if (err)
      QMessageBox::warning (0, "Paperman", err->errstr);
   return err != NULL;
   }


#if 0 //p

void Desktopmodel::stackItem (Desktopitem *dest, Desktopitem *src)
   {
   file_info *fdest, *fsrc;

   fdest = (file_info *)dest->userData ();
   fsrc = (file_info *)src->userData ();

   if (dest != src && !checkerr (_desk->stackItem (fdest, fsrc)))
      {
      // delete the source page
      if (!checkerr (_desk->remove (fsrc)))
         delete src;
      buildItem (dest, fdest);
      }
   }

#endif


void Desktopmodel::newItem (int row, QModelIndex parent, QModelIndexList &list)
   {
   Desk *desk = getDesk (parent);
   QModelIndex ind = FILE_INDEX (row, desk->getFile (row));

   // qDebug () << "newItem index" << ind;
   insertRow (row, parent);
   buildItem (ind);
   list << ind;
//    printf ("   newItem row %d\n", row);
   }


bool Desktopmodel::removeRows (int row, int count, const QModelIndex &parent)
   {
   Desk *desk = getDesk (parent);

   beginRemoveRows (parent, row, row + count - 1);
   internalRemoveRows (row, count, parent);
   desk->updateRowCount ();
   endRemoveRows ();
   return true;
   }


void Desktopmodel::internalRemoveRows (int row, int count, const QModelIndex &parent)
   {
   /* this deletes the File objects, and the render thread may be in the
      middle of decoding a page from one of them: hold the lock it
      decodes under, so that it has finished before the file goes */
   QMutexLocker locker (&_imageMutex);

   forgetThumbnails (getDesk (parent), row, count);
   getDesk (parent)->removeRows (row, count);
   }


void Desktopmodel::forgetThumbnails (Desk *desk, int row, int count)
   {
   QSet<File *> gone;

   for (int i = row; i < row + count && i < desk->files ().size (); i++)
      gone << desk->files () [i];
   for (auto it = _pendingThumbnails.begin (); it != _pendingThumbnails.end ();)
      if (gone.contains (it.value ()))
         it = _pendingThumbnails.erase (it);
      else
         ++it;
   }


bool Desktopmodel::insertRow (int row, const QModelIndex &parent)
   {
   Desk *desk = getDesk (parent);

// //    printf ("Desktopmodel::neinsertRow\n");
   beginInsertRows (parent, row, row);
//    _items.insert (row, di);
   desk->updateRowCount ();
   endInsertRows ();
   return true;
   }


void Desktopmodel::insertRows (QList<File *> &flist, QModelIndex parent)
   {
   Desk *desk = getDesk (parent);
   File *fnew;

   if (!flist.size ())
      return;
   // now insert all the new file_info records into the model
   int row = desk->fileCount () - flist.size ();
   // qDebug () << "beginInsertRows" << row << desk->fileCount () - 1;
   beginInsertRows (parent, row, desk->fileCount () - 1);
   desk->updateRowCount ();
   endInsertRows ();

   /* building an item says that its row has changed, so wait until the
      rows are there: a proxy told of a change to a row it does not have
      yet can lose track of its rows */
   foreach (fnew, flist)
      {
      UNUSED (fnew);
      buildItem (index (row++, 0, parent));
      }
   }


void Desktopmodel::removeRows (QModelIndexList &list)
   {
   QModelIndex ind;

   // work through each stack in the list
   foreach (ind, list)
      removeRow (ind.row ());
   }


void Desktopmodel::resetAdded (void)
   {
   // no items have been added
   _about_to_add = false;
   }


void Desktopmodel::aboutToAdd (QModelIndex parent)
   {
   // we are about to add some items
   _about_to_add = true;
   _add_start = rowCount (parent);
   }


bool Desktopmodel::itemsAdded (QModelIndex parent, int &start, int &count)
   {
   if (_about_to_add)
      {
      _about_to_add = false;
      start = _add_start;
      count = rowCount (parent) - start;
      return count > 0;
      }
   return false;
   }


int Desktopmodel::listPagecount (const QModelIndexList &list)
   {
   QModelIndex ind;
   File *f;
   int count = 0;

   foreach (ind, list)
      {
      f = getFile (ind);
      if (f)
         count += f->pagecount ();
      }

   return count;
   }


#if 0
void Desktopmodel::duplicateTiff (Desktopitem *item)
   {
   if (!item)
      item = _contextItem;

   file_info *f = (file_info *)item->userData ();
   file_info *fnew;
   Operation op ("Convert to .tiff", f->pagecount, this);

   if (!checkerr (_desk->duplicateTiff (f, &fnew, op)))
      buildItem (0, fnew);
   }
#endif


bool Desktopmodel::checkScanStack (QModelIndexList &list, QModelIndex parent)
   {
   Desk *desk = getDesk (parent);

   if (!canTellApart (list))
      return false;

   /* if the proposed operation is happening on the same desk as we are 
      scanning to, stop it */
   if (_scan_desk == desk)
      {
      QMessageBox::warning (0, "Paperman", tr ("Sorry, you cannot do this while scanning"));
      return false;
      }
/*
   QModelIndex ind;
   if (_desk != _scan_desk)
      return true;
   foreach (ind, list)
      if (getFile (ind) == _scan_file)
         emit commitScanStack ();
*/
   emit commitScanStack ();
   return true;
   }


bool Desktopmodel::canTellApart (const QModelIndexList &list, bool say)
   {
   for (const QModelIndex &ind : list)
      {
      File *f = ind.isValid () ? getFile (ind) : nullptr;

      if (!f || !f->desk () || !f->desk ()->isShared (f))
         continue;

      /* this can be one of a run of changes, so finish that before telling
         the user, and tell them only once */
      if (say && !_said_shared)
         {
         QString name = f->filename ();

         _said_shared = true;
         QTimer::singleShot (0, this, [this, name] {
            QMessageBox::warning (0, "Paperman",
               tr ("More than one of the stacks found is called %1, so it "
                   "cannot be changed from here. Right-click it and choose "
                   "Locate folder, then change it there.").arg (name));
            _said_shared = false;
         });
         }
      return false;
      }
   return true;
   }


QString Desktopmodel::getPageName (const QModelIndex &ind, int pnum) const
   {
   File *f = getFile (ind);

   return f->pageTitle (pnum);
   }


#if 0

// void Desktopmodel::moveDir (QString &src, QString &dst)
// {
//    err_complain (_desk->moveDir (src, dst));
// }


Q3DragObject *Desktopmodel::dragObject()
{
    if ( !currentItem() )
        return 0;

    QPoint orig = viewportToContents( viewport()->mapFromGlobal( QCursor::pos() ) );
    DesktopitemDrag *drag = new DesktopitemDrag( viewport() );
//    drag->setPixmap( *currentItem()->pixmap(),
//                     QPoint( currentItem()->pixmapRect().width() / 2, currentItem()->pixmapRect().height() / 2 ) );
    for ( Desktopitem *item = (Desktopitem*)firstItem(); item;
          item = (Desktopitem*)item->nextItem() ) {
        if ( item->isSelected() ) {
            Q3IconDragItem id;
            char str [20];

            sprintf (str, "%p", item);
//            printf ("str=%s\n", str);
//            str.setNum ((int)item);

//    QByteArray ba( str.length() + 1 );
//    memcpy( ba.data(), str.latin1(), ba.size() );
    QByteArray ba( strlen (str) + 1 );
    memcpy( ba.data(), str, ba.size() );

            id.setData( ba );
            drag->append( id,
                          QRect( item->pixmapRect( false ).x() - orig.x(),
                                 item->pixmapRect( false ).y() - orig.y(),
                                 item->pixmapRect().width(), item->pixmapRect().height() ),
                          QRect( item->textRect( false ).x() - orig.x(),
                                 item->textRect( false ).y() - orig.y(),
                                 item->textRect().width(), item->textRect().height() ),
                          item );
        }
    }

    return drag;
}

#endif


void Desktopmodel::progress (const char *fmt, ...)
   {
   char str [256];
   va_list ptr;

   va_start (ptr, fmt);
   vsnprintf (str, sizeof (str), fmt, ptr);
   va_end (ptr);
   emit newContents (str);
   }


void Desktopmodel::nextUpdate (void)
   {
   if (_closing)
      return;
   if (_pending_scan_list.isEmpty () && !_pending_cover_list.isEmpty ())
      {
      // with every stack read, look for the covers put off
      QModelIndex ind = _pending_cover_list.takeFirst ();

      if (ind.isValid ())
         laterCover (ind);
      _updateTimer->start (DELAY_TIME);
      }
   else if (_pending_scan_list.isEmpty ())
      {
      // nothing to do, so finish
      _updateTimer->stop ();
      logFolderIo ();
      emit updateDone ();
      }
   else
      {
      // build this one
      QModelIndex ind = _pending_scan_list.takeFirst ();

      if (ind.isValid ())
         buildItem (ind);
      _updateTimer->start (DELAY_TIME);
      }
   }

void Desktopmodel::logFolderIo (void)
   {
   IoStats::Counts now = _ioFolder.counts ();

   /* the stacks are read as they are drawn, so this is called each time
      those to be read run out; say what the folder has cost so far, if
      anything has been read since it was last said */
   if (!IoStats::logging () || !_ioFolder.isActive ()
       || (now - _ioLogged).isEmpty ())
      return;
   _ioLogged = now;
   qInfo ().noquote () << "io:" << _ioFolder.report ();
   }


void Desktopmodel::stopUpdate (void)
   {
   // cancel an update
   _stopUpdate = true;
   }


QString &Desktopmodel::getDirPath (void)
   {
   return _dirPath;
   }


void Desktopmodel::resetDirPath (void)
   {
   _dirPath.clear ();
   }

void Desktopmodel::flushAllDesks (void)
   {
   foreach (Desk *desk, _desks)
      desk->flush ();
   }


void Desktopmodel::cloneModel (Desktopmodel *contents, QModelIndex parent)
{
   QModelIndex ind;

   UNUSED (parent);
   _cloned = true;
   beginInsertRows (ind, 0, contents->_desks.size () - 1);
   _desks = contents->_desks;
   endInsertRows ();
}

void Desktopmodel::refresh(QModelIndex ind)
{
   Q_ASSERT(ind.isValid());
   Desk *desk = getDesk(ind);

   /* a folder on a server is listed again without waiting, after any
      change still on its way there, so that the listing has it: a
      scanned stack is only here until it is uploaded */
   if (dynamic_cast<RemoteBackend *>(desk->backend())) {
      QString dir = desk->dir();

      queueOp([this, dir](OpDone done) {
         QString path = dir;
         QModelIndex ind = deskFromDirname(path);
         Desk *desk = ind.isValid() ? getDesk(ind) : nullptr;
         auto *remote = desk ? dynamic_cast<RemoteBackend *>(desk->backend())
                             : nullptr;

         if (remote)
            listRemoteDesk(desk, remote, nullptr, true, false);
         done(NULL);
      }, [](err_info *) {}, true);
      return;
   }

   beginResetModel();
   desk->refresh();
   endResetModel();

   // Insert the new items
   beginInsertRows(ind, 0, desk->fileCount() - 1);
   endInsertRows();
}

QModelIndex Desktopmodel::refresh(QString dirPath)
{
   dirPath += "/";
   QModelIndex ind = index(dirPath, QModelIndex ());

   refresh(ind);

   return ind;
}

QModelIndex Desktopmodel::showDir(QString dirPath, QString rootPath,
                                  Measure *meas, bool wait)
   {
   QModelIndex ind;

   // move into the new directory
   _dirPath = dirPath;
   _rootPath = rootPath;

   rootPath += "/";
   dirPath += "/";
   //qDebug () << "refresh" << dirPath;
   Desk *desk;

   flushAllDesks ();

   // measure what showing it reads and writes, from here
   _ioFolder.start ("folder " + _dirPath);
   _ioLogged = IoStats::Counts ();

   ind = index(dirPath, QModelIndex ());
   if (ind.isValid()) {
      desk = getDesk(ind);
      ind = index(dirPath, QModelIndex());
   } else {
      beginInsertRows (ind, _desks.size (), _desks.size ());
      desk = new Desk(dirPath, rootPath);
      _desks << desk;
      endInsertRows ();
      ind = index (_desks.size () - 1, 0, QModelIndex ());
   }

   desk->setDebugLevel (_debug_level);

   /* If the repository for this root path has a Backend (e.g. a
    * remote paperman-server), route the file listing through it
    * instead of the local filesystem.  The root path Dirmodel
    * registered as the Diritem identifier has no trailing slash;
    * trim ours before lookup. */
   QString repoName;
   if (_dirmodel) {
      QString rootKey = _rootPath;
      if (rootKey.endsWith('/'))
         rootKey.chop(1);
      if (Backend *be = _dirmodel->backendForRoot(rootKey)) {
         repoName = QFileInfo(rootKey).fileName();
         /* Remote backends produce synthetic paths the local file
          * loaders (Filemax, Filepdf, Filejpeg) can't open; tell
          * Desk so it falls back to Fileother + skips writing
          * .maxdesk.ini. */
         bool isRemote = dynamic_cast<RemoteBackend *>(be) != nullptr;
         desk->setBackend(be, repoName, isRemote);
      }
   }

   /* add files that are not in the maxdesk.ini file; a folder on a
      server is listed without waiting, its files appearing once they
      come, with thumbnails fetched from the server */
   if (auto *remote = dynamic_cast<RemoteBackend *>(desk->backend()))
      listRemoteDesk(desk, remote, meas, false, wait);
   else
      desk->addFiles(dirPath, meas);

   // no pending list at present
   _pending_scan_list.clear ();
   _pending_cover_list.clear ();

   return ind;
   }


QList<int> Desktopmodel::page_count_delays = {3000, 8000, 20000};

void Desktopmodel::askPageCountsLater(Desk *desk, RemoteBackend *remote,
                                      int attempt)
{
   if (attempt >= page_count_delays.size())
      return;

   QString dirPath = desk->dir();
   QPointer<RemoteBackend> server(remote);

   QTimer::singleShot(page_count_delays[attempt], this,
                      [this, desk, server, dirPath, attempt]() {
      // the desk may have gone meanwhile, or another taken its place
      if (_closing || !server || !_desks.contains(desk)
          || desk->dir() != dirPath)
         return;
      server->browseDirectory(desk->repoName(), desk->remoteRelDir(), this,
                              [this, desk, server, dirPath, attempt](
                                 const DirectoryListing &listing) {
         if (_closing || !server || !_desks.contains(desk)
             || desk->dir() != dirPath || !listing.ok)
            return;
         if (takePageCounts(desk, listing))
            askPageCountsLater(desk, server, attempt + 1);
      });
   });
}


int Desktopmodel::takePageCounts(Desk *desk, const DirectoryListing &listing)
{
   QModelIndex parent = index(_desks.indexOf(desk), 0, QModelIndex());
   int missing = 0;

   for (const DirectoryEntry &e : listing.entries) {
      int pos;
      File *f = e.isDir ? nullptr : desk->findFile(e.name, pos);

      if (!f || File::typeFromName(e.name) == File::Type_other)
         continue;
      if (!e.pages) {
         // not counted yet: but one which has been read needs no count
         if (!f->knownPagecount())
            missing++;
         continue;
      }
      if (f->knownPagecount())
         continue;      // it has one, from being read or listed
      f->setListedPagecount(e.pages);
      if (e.hasTitles)
         f->setListedTitles(e.titles);

      // the stack is drawn again, now with its page controls
      if (pos >= 0 && pos < desk->rowCount()) {
         _minor_change = true;
         buildItem(index(pos, 0, parent));
         _minor_change = false;
      }
   }
   return missing;
}


void Desktopmodel::listRemoteDesk(Desk *desk, RemoteBackend *remote,
                                  Measure *meas, bool replace, bool wait)
{
   struct Listing {
      DirectoryListing listing;
      bool listed = false;    // the listing has come
      bool deskFile = false;  // and the desk file
      bool filled = false;    // and the desk has been filled from them
      QEventLoop *loop = nullptr;
   };
   auto state = std::make_shared<Listing>();
   QString dirPath = desk->dir();
   QString rel = desk->remoteRelDir();

   auto fill = [this, state, desk, remote, dirPath, rel, meas, replace]() {
      if (!state->listed || !state->deskFile)
         return;
      state->filled = true;
      if (state->loop)
         state->loop->quit();

      /* the desk may have gone meanwhile, or another taken its place */
      int row = _desks.indexOf(desk);
      if (_closing || row == -1 || desk->dir() != dirPath)
         return;
      _listing.remove(desk);
      QModelIndex ind = index(row, 0, QModelIndex());
      if (!state->listing.ok) {
         qInfo() << "Desktopmodel: cannot list" << dirPath << ":"
                 << state->listing.error;
         if (!replace)
            emit deskListed(ind);
         return;
      }

      if (replace && desk->rowCount()) {
         beginRemoveRows(ind, 0, desk->rowCount() - 1);
         internalRemoveRows(0, desk->rowCount(), ind);
         desk->updateRowCount();
         endRemoveRows();
      }

      /* the files go on the end of the desk, and become rows only once
         the model has said so */
      int old = desk->rowCount();
      desk->addListing(state->listing, dirPath, meas);
      if (desk->fileCount() > old) {
         beginInsertRows(ind, old, desk->fileCount() - 1);
         desk->updateRowCount();
         endInsertRows();
      }

      /* any there already, such as a stack being scanned, have moved, and
         one named as a stack listed has a name of its own */
      if (old)
         emit dataChanged(index(0, 0, ind), index(old - 1, 0, ind),
                          {Role_position, Qt::DisplayRole});
      scheduleRemoteThumbnails(desk, remote, desk->repoName(), rel);

      /* the server leaves out the page counts it has yet to work out:
         ask for those again once it has had time to */
      for (const DirectoryEntry &e : state->listing.entries)
         if (!e.isDir && !e.pages
             && File::typeFromName(e.name) != File::Type_other) {
            askPageCountsLater(desk, remote, 0);
            break;
         }
      if (!replace)
         emit deskListed(ind);
   };

   if (!replace)
      _listing.insert(desk);

   remote->browseDirectory(desk->repoName(), rel, this,
                           [state, fill](const DirectoryListing &listing) {
      state->listing = listing;
      state->listed = true;
      fill();
   });

   /* a server which keeps the layout says where each stack is in the
      listing.  Otherwise a failure just means the server has no desk file
      yet (or is unreachable, in which case any cached copy is used) */
   if (remote->hasLayout()) {
      state->deskFile = true;
   } else {
      remote->ensureCachedFile(desk->repoName(), desk->remoteDeskPath(),
                               this, [state, fill](const QString &, bool) {
         state->deskFile = true;
         fill();
      });
   }

   if (wait && !state->filled) {
      QEventLoop loop;

      BlockWatch::note("list " + dirPath);
      state->loop = &loop;
      loop.exec();
      state->loop = nullptr;
   }
}


bool Desktopmodel::isListing(const QModelIndex &deskind) const
{
   return deskind.isValid() && _listing.contains(getDesk(deskind));
}


void Desktopmodel::scheduleRemoteThumbnails(Desk *desk,
                                            RemoteBackend *backend,
                                            const QString &repoName,
                                            const QString &dirInRepo,
                                            bool atPage)
{
   if (!backend)
      return;
   connectServerSignals(backend);

   /* follow other clients' changes to this repository */
   backend->subscribeEvents(repoName);

   UNUSED (dirInRepo);
   for (File *f : desk->files()) {
      /* a stack only here so far, such as one being scanned, is not on
         the server to ask, and has its own image. Look at the stack as
         well as the scan: the folder's listing can come in while a scan
         is starting or once it is over, with the stack still on its way
         up */
      if (f == _scan_file || f->localOnly())
         continue;

      // a search's desk holds stacks from many folders
      QString path = remoteStackPath(desk, f);
      /* "small" maps to ~150px on the server.  The local desktop
       * grid uses Filemax::getPreviewPixmap which returns the
       * embedded preview (~100-150px); 150 is close enough that
       * the remote view doesn't show enormous thumbnails relative
       * to the local one.  A future /preview endpoint that runs
       * File::getPreviewPixmap on the server side would match
       * exactly, but it needs QImage plumbing (the server uses
       * QCoreApplication, no QPixmap support) — deferred. */
      /* the page each is turned to, when it is known to have it */
      int pagenum = qMax(f->pagenum(), 0);
      int page = atPage || pagenum < f->listedPagecount() ? pagenum + 1 : 1;
      quint64 t = backend->fetchThumbnailAsync(repoName, path, page,
                                               /*size=*/"small",
                                               f->listedVersion());
      _pendingThumbnails.insert(t, f);
   }
}


void Desktopmodel::onRemoteLayoutEvent(const QString &repo,
                                       const QString &dir,
                                       const QHash<QString, QPoint> &stacks)
{
   if (_closing)
      return;
   RemoteBackend *remote = qobject_cast<RemoteBackend *>(sender());
   if (!remote)
      return;

   for (int row = 0; row < _desks.size(); row++) {
      Desk *desk = _desks[row];

      if (desk->backend() != remote || desk->repoName() != repo
          || remoteRelDir(desk, desk->dir()) != dir)
         continue;

      QModelIndex parent = index(row, 0, QModelIndex());

      for (auto it = stacks.cbegin(); it != stacks.cend(); ++it) {
         int pos;
         File *f = desk->findFile(it.key(), pos);

         desk->setServerPos(it.key(), it.value());
         if (!f || f->pos() == it.value())
            continue;
         f->setPos(it.value());

         QModelIndex ind = index(pos, 0, parent);
         if (ind.isValid())
            emit dataChanged(ind, ind, {Role_position});
      }
   }
}


void Desktopmodel::onRemoteStackEvent(const QString &repo,
                                      const QString &op,
                                      const QString &path,
                                      const QString &name)
{
   if (_closing)
      return;
   UNUSED (op);
   UNUSED (name);
   RemoteBackend *remote = qobject_cast<RemoteBackend *>(sender());
   if (!remote)
      return;

   /* whatever happened, the cached copy of the stack is suspect */
   remote->invalidateCachedFile(repo, path);

   /* refresh any shown desk for the affected directory so adds,
      removes and renames appear; content-only changes come back via
      the re-fetched thumbnails and revalidation on next open */
   refreshServerDesks(remote, repo, {path.section('/', 0, -2)});
}


void Desktopmodel::refreshServerDesks(RemoteBackend *remote,
                                      const QString &repo,
                                      const QStringList &folders)
{
   for (Desk *desk : _desks) {
      if (desk->backend() != remote || desk->repoName() != repo)
         continue;
      if (!folders.contains(remoteRelDir(desk, desk->dir())))
         continue;
      if (desk == _scan_desk)
         continue;         // never yank a desk we are scanning into

      QString dir = desk->dir();
      if (dir.endsWith('/'))
         dir.chop(1);
      refresh(dir);        // fetches the thumbnails once listed
   }
}


void Desktopmodel::onThumbnailReady(quint64 token,
                                    const QByteArray &jpegBytes)
{
   if (_closing)
      return;

   // a page's for a list of the stack's pages
   auto preview = _pendingPagePreviews.find(token);
   if (preview != _pendingPagePreviews.end()) {
      PendingPageImage pending = preview.value();
      QImage image;

      _pendingPagePreviews.erase(preview);
      if (!jpegBytes.isEmpty())
         image.loadFromData(jpegBytes);
      if (!pending.stack.isValid())
         return;
      if (pending.view)
         emit pageViewReady(QModelIndex(pending.stack), pending.pagenum,
                            image);
      else
         emit pagePreviewReady(QModelIndex(pending.stack), pending.pagenum,
                               image);
      return;
   }

   auto it = _pendingThumbnails.find(token);
   if (it == _pendingThumbnails.end())
      return;
   File *file = it.value();
   _pendingThumbnails.erase(it);

   if (jpegBytes.isEmpty())
      return;
   QImage img;
   if (!img.loadFromData(jpegBytes))
      return;
   file->setThumbnail(QPixmap::fromImage(img));

   QModelIndex idx = indexForFile(file);
   if (idx.isValid())
      emit dataChanged(idx, idx, {Qt::DecorationRole});
}


bool Desktopmodel::waitingForImage(File *file) const
{
   if (file->hasImage())
      return false;
   for (File *waiting : _pendingThumbnails)
      if (waiting == file)
         return true;
   return false;
}


QPixmap Desktopmodel::waitingPixmap(QSize size) const
{
   /* without a size from the layout, take a page of US letter as its
      preview holds it when scanned at 200dpi, as most are */
   if (size.width() <= 0 || size.height() <= 0)
      size = QSize(70, 91);
   if (_waiting.size() != size) {
      QPixmap pm(size);

      pm.fill(Qt::transparent);

      QPainter painter(&pm);

      /* faint lines in the colour of the text, which shows on a light
         theme or a dark one */
      QColor colour = utilStylePalette(QApplication::style())
                      .color(QPalette::WindowText);

      colour.setAlpha(80);
      painter.fillRect(pm.rect(), QBrush(colour, Qt::BDiagPattern));
      colour.setAlpha(160);
      painter.setPen(colour);
      painter.drawRect(pm.rect().adjusted(0, 0, -1, -1));
      painter.end();
      _waiting = pm;
   }
   return _waiting;
}


QModelIndex Desktopmodel::indexForFile(File *file) const
{
   for (int d = 0; d < _desks.size(); d++) {
      Desk *desk = _desks[d];
      const QList<File *> &files = desk->files();
      for (int r = 0; r < files.size(); r++) {
         if (files[r] == file) {
            QModelIndex deskInd = index(d, 0, QModelIndex());
            return index(r, 0, deskInd);
         }
      }
   }
   return QModelIndex();
}

QModelIndex Desktopmodel::finishFileSearch(QString dirPath, QString rootPath,
                                           const QStringList& matches,
                                           Measure *meas,
                                           const QHash<QString, int> &pages)
{
   Desk *desk;

   // move into the new directory
   _dirPath = dirPath;
   _rootPath = rootPath;

   rootPath += "/";
   dirPath += "/";

   flushAllDesks ();

   /*
    * We only have one desk for subdirectory searches and we reuse it
      each time
   */
   if (_subdirs_index.isValid()) {
      desk = getDesk(_subdirs_index);
      desk->setDebugLevel (_debug_level);

      // clear out the previous search, then add the new matches
      clearAll (_subdirs_index);
      desk->advance ();
      useRootBackend(desk);
      desk->addMatches(dirPath, matches, meas);

      /* the matches become rows only once the model has said so: a proxy
         told of more rows than it finds loses track of its rows */
      if (desk->fileCount ()) {
         beginInsertRows (_subdirs_index, 0, desk->fileCount () - 1);
         desk->updateRowCount ();
         endInsertRows ();
      }
   } else {
      /* populate the desk before inserting its row, so that the model
         (and any proxy on top of it) sees the files exactly once */
      desk = new Desk("" , rootPath, false);
      desk->setDebugLevel (_debug_level);
      desk->advance ();
      useRootBackend(desk);
      desk->addMatches(dirPath, matches, meas);
      desk->updateRowCount ();
      beginInsertRows (QModelIndex (), _desks.size (), _desks.size ());
      _desks << desk;
      endInsertRows ();
      _subdirs_index = index (_desks.size () - 1, 0, QModelIndex ());
   }
   _subdirs = true;

   /* a remote repository's stacks have their thumbnails from the server,
      of the page each is turned to.  Their pages are not known until they
      are fetched, so the model cannot turn them; set the page directly */
   if (auto *remote = dynamic_cast<RemoteBackend *>(desk->backend())) {
      for (File *f : desk->files()) {
         auto it = pages.constFind(remoteStackPath(desk, f));

         if (it != pages.constEnd())
            f->setPagenum(it.value());
      }
      scheduleRemoteThumbnails(desk, remote, desk->repoName(), QString(),
                               true);
   }

   // no pending list at present
   _pending_scan_list.clear ();
   _pending_cover_list.clear ();

   return _subdirs_index;
}


void Desktopmodel::useRootBackend(Desk *desk)
{
   /* the stacks of a remote repository come through its backend; the
      search's desk is used for any repository, and a local one's stacks
      are read from the disk, so clear it otherwise */
   RemoteBackend *remote = nullptr;
   QString rootKey = _rootPath;

   if (rootKey.endsWith('/'))
      rootKey.chop(1);
   if (_dirmodel)
      remote = dynamic_cast<RemoteBackend *>(
                  _dirmodel->backendForRoot(rootKey));
   desk->setBackend(remote, remote ? QFileInfo(rootKey).fileName()
                                   : QString(), remote != nullptr);
}

QModelIndex Desktopmodel::showFilesIn(const QString& inPath,
                                      const QString &rootPath, Measure *meas)
{
   QString dirPath = inPath + "/", root = rootPath + "/";
   Desk *desk;

   /* the stacks in it are found again by the name of the folder, to put
      them back, so use its real one */
   if (dirPath.startsWith("~/"))
      dirPath = QDir::homePath() + dirPath.mid(1);

   flushAllDesks ();

   QModelIndex ind = index(dirPath, QModelIndex ());
   if (ind.isValid()) {
      // files may have gone from it since it was last shown
      QStringList gone;

      for (File *f : getDesk(ind)->files())
         if (!QFile::exists(f->pathname()))
            gone << f->filename();
      if (!gone.isEmpty())
         removeFilesFromDesk(dirPath, gone);

      // we are re-using the same desk, so reset to show the new contents
      desk = getDesk(ind);
      desk->addFromDir(dirPath, meas);
      beginResetModel();
      endResetModel();
   } else {
      /* populate the desk before inserting its row, so that the model
         (and any proxy on top of it) sees the files exactly once */
      desk = new Desk(dirPath, rootPath);
      desk->addFromDir(dirPath, meas);
      beginInsertRows (QModelIndex (), _desks.size (), _desks.size ());
      _desks << desk;
      endInsertRows ();
      ind = index(_desks.size () - 1, 0, QModelIndex ());
   }
   _otherdir_index = ind;
   _subdirs = true;

   // no pending list at present
   _pending_scan_list.clear ();
   _pending_cover_list.clear ();

   return _otherdir_index;
}

void Desktopmodel::clearAll (QModelIndex &parent)
   {
   Desk *desk = getDesk (parent);

   beginRemoveRows (parent, 0, desk->fileCount () - 1);
      {
      /* as in internalRemoveRows(): this deletes the files, and the
         render thread may be decoding a page from one of them */
      QMutexLocker locker (&_imageMutex);

      forgetThumbnails (desk, 0, desk->fileCount ());
      desk->clear ();
      }
   desk->updateRowCount ();
   endRemoveRows ();
   }


void Desktopmodel::arrangeBy (int type, QModelIndexList &list, QModelIndex parent,
      QList<QPoint> &oldplist)
   {
   Desk *desk = getDesk (parent);
   QList<QPoint> newplist;
   QModelIndex ind;

   _modelconv->assertIsSource (0, 0, &list);

   // what is moved is checked below, so only see that there is no scan here
   QModelIndexList none;

   if (!checkScanStack (none, parent))
      return;

   // arrange the items
   desk->arrangeBy (type);

   // get a list of the new positions
   foreach (ind, list)
      newplist << getFile (ind)->pos ();

   // perform the move (support undo)
   move (list, parent, oldplist, newplist);
   }


#if 0 //p

err_info *Desktopmodel::operation (Desk::operation_t type, int ival)
   {
   file_info *f;
   Desktopitem *src, *next;
   err_info *err = NULL;

   for (src = (Desktopitem *)firstItem(); !err && src; src = next)
      {
      next = (Desktopitem *)src->nextItem();
      if (!src->isSelected ())
         continue;
      f = (file_info *)src->userData ();
      CALL (_desk->operation (f, -1, type, ival));
//      printf ("done operation\n");
      buildItem (src, f);
      }

   return NULL;
   }


bool Desktopmodel::userBusy (void)
   {
   return _userbusy;
   }

#endif //0


void Desktopmodel::resizeAll (QModelIndex parent)
   {
   for (int i = 0; i < rowCount (parent); i++)
      {
      QModelIndex ind = index (i, 0, parent);
      File *f = getFile (ind);

      f->setPreviewMaxsize (QSize ());
      f->setTitleMaxsize (QSize ());
      f->setPagenameMaxsize (QSize ());

      /* tell the view that the data has changed. The view will request the
         new data. Note that if we don't have information about the item
         size or titlesize yet, this will be calculated by the view (actually
         delegate) and then stored back in the model */
      emit dataChanged (ind, ind);
      }
   }


void Desktopmodel::setDropTarget (const QModelIndex &index)
   {
   _modelconv->assertIsSource (0, &index, 0);
   if (_drop_target)
      {
      QPersistentModelIndex *old = _drop_target;

      _drop_target = 0;
      _minor_change = true;
      emit dataChanged (*old, *old);
      _minor_change = false;
      delete _drop_target;
      }
   if (index != QModelIndex ())
      _drop_target = new QPersistentModelIndex (index);
   }


const QPersistentModelIndex *Desktopmodel::dropTarget (void)
   {
   return _drop_target;
   }


// void Desktopmodel::slotNewContextEvent (QModelIndex &index)
//    {
//    _context_index = index;
//    }


QStringList Desktopmodel::mimeTypes() const
   {
   QStringList types;
   types << "text/uri-list";
   types << "application/vnd.text.list";
   return types;
   }


QMimeData *Desktopmodel::mimeData (const QModelIndexList &list) const
   {
   QMimeData *mimeData = new QMimeData();
   QByteArray encodedData;

   _modelconv->assertIsSource (0, 0, &list);
   QDataStream stream(&encodedData, QIODevice::WriteOnly);

   foreach (QModelIndex ind, list) {
      if (ind.isValid()) {
            QString text = data(ind, Desktopmodel::Role_filename).toString();
            stream << text;
      }
   }

   mimeData->setData("application/vnd.text.list", encodedData);
   return mimeData;
   }



// err_info *Desktopmodel::getImage (const QModelIndex &ind, int pnum, bool do_scale,
//                QImage **imagep, QSize &Size, QSize &trueSize, int &bpp)
//    {
//    _modelconv->assertIsSource (0, &ind, 0);
//    File *f = getFile (ind);
//
//    return f->getImageQImage (pnum, do_scale, imagep, Size, trueSize, bpp);
//    }


err_info *Desktopmodel::getImage (const QModelIndex &ind, int pnum, bool do_scale,
               QImage &imagep, QSize &Size, QSize &trueSize, int &bpp, bool blank) const
   {
   QMutexLocker locker (&_imageMutex);
   _modelconv->assertIsSource (0, &ind, 0);
   File *f = getFile (ind);

   // a remote stack may not have been fetched yet, nor this page of it
   CALL (const_cast<Desktopmodel *> (this)->ensureContent (ind));
   CALL (const_cast<Desktopmodel *> (this)->ensurePage (ind, pnum));

   if (!f->valid())
      return err_make(ERRFN, ERR_file_not_loaded_yet1,
                      qPrintable(f->filename()));

   return f->getImage (pnum, do_scale, imagep, Size, trueSize, bpp, blank);
   }


int Desktopmodel::countPages (QModelIndexList &list, bool sepSheets)
   {
   QModelIndex ind;
   int count = 0;

   _modelconv->assertIsSource (0, 0, &list);
   foreach (ind, list)
      {
      File *f = getFile (ind);
      count += f->pagecount ();

      // add a blank page if this stack has an odd number of pages
      if (sepSheets & (f->pagecount () & 1))
         count++;
      }
   return count;
   }


QString Desktopmodel::imageInfo (const QModelIndex &ind, int pagenum, bool extra) const
   {
   _modelconv->assertIsSource (0, &ind, 0);
   QSize size, trueSize;
   int bpp, csize, num_bytes;
   File *f = getFile (ind);
   QDateTime dt;
   err_info *e;

   /* a remote stack chosen before its structure has come from the
      server has nothing yet to describe its pages */
   if (!f->remoteChecked () && remoteForFile (f))
      return extra ? f->filename () : QString ();

   e = f->getImageInfo (pagenum, size, trueSize, bpp, num_bytes, csize, dt);

   /* nor has a stack being scanned before its first page comes, which is
      no error; asking has read the stack, so its count of pages is right */
   if (e && !f->pagecount ())
      return extra ? f->filename () : QString ();
   if (e)
      return QString (tr ("Error: %1")).arg (e->errstr);

   char stacksize [30], pagesize [30];

   util_bytes_to_user (stacksize, num_bytes);
   util_bytes_to_user (pagesize, csize);

   QString datestr = dt.toString (tr ("ddd dd-MMM-yy hh:mm:ss"));

   QString str = QString (tr ("%1MP, %2x%3, %4 %5bpp, %6 of %7, %8"))
      .arg (size.width () * size.height () / 1000000.0, 0, 'f', 1)
      .arg (size.width ()).arg (size.height ())
      .arg (bpp == 1 ? tr ("Mono") : bpp == 8 ? tr ("Grey") : tr ("Colour"))
      .arg (bpp).arg (QString (pagesize).trimmed ()).arg (QString (stacksize).trimmed ())
      .arg (datestr);

   if (extra)
      str = QString ("%1, Page %2 of %3   ")
          .arg (f->filename ()).arg (pagenum + 1).arg (f->pagecount ()) + str;
   return str;
   }


int Desktopmodel::imageSize (const QModelIndex &ind) const
   {
   File *f = getFile (ind);

   return f->size ();
   }


QString Desktopmodel::imageTimestamp (const QModelIndex &ind, int pagenum)
   {
   _modelconv->assertIsSource (0, &ind, 0);
   QSize size, trueSize;
   int bpp, csize, num_bytes;
   File *f = getFile (ind);
   err_info *e;
   QDateTime dt;

   // likewise for a remote stack whose structure has not come yet
   if (!f->remoteChecked () && remoteForFile (f))
      return QString ();

   e = f->getImageInfo (pagenum, size, trueSize, bpp, num_bytes, csize, dt);
   if (e)
      return QString (tr ("Error: %1")).arg (e->errstr);
   return dt.toString ("ddd dd-MM-yy hh:mm:ss");
   }


err_info *Desktopmodel::getImagePreviewSizes (const QModelIndex &ind, int pagenum,
      QSize &preview_size, QSize &image_size) const
   {
   QMutexLocker locker (&_imageMutex);
   _modelconv->assertIsSource (0, &ind, 0);
   File *f = getFile (ind);
   QSize dsize;
   int bpp, csize, num_bytes;
   QDateTime dt;

   // a remote stack may not have been fetched yet
   CALL (const_cast<Desktopmodel *> (this)->ensureContent (ind));

   if (!f->valid())
      return err_make(ERRFN, ERR_file_not_loaded_yet1,
                      qPrintable(f->filename()));
   CALL (f->getPreviewInfo (pagenum, preview_size, bpp));
   return f->getImageInfo (pagenum, dsize, image_size, bpp, num_bytes, csize, dt);
   }


void Desktopmodel::getScaledImage (const QModelIndex &ind, int pagenum,
      QSize &size, QPixmap &pixmap, bool blank) const
   {
   auto *self = const_cast<Desktopmodel *> (this);

   /* a page of a remote stack which is not here, or whose stack's
      structure is not, is asked for rather than waited for: the view
      draws it again once it comes, through pageContentChanged() */
   if (!self->pageHere (ind, pagenum))
      {
      if (!self->requestContent (ind))
         self->requestPage (ind, pagenum);
      return;
      }

   QMutexLocker locker (&_imageMutex);
   QSize preview_size, image_size;
   err_info *err;

   // work out the preview and image sizes
   err = getImagePreviewSizes (ind, pagenum, preview_size, image_size);

   // if the preview is big enough, use it
   if (size.width () <= preview_size.width () + 20
      && size.height () <= preview_size.height () + 20)
      {
      QPixmap pm;

      // we will use the preview
      getImagePreview (ind, pagenum, pm, blank);

      // do we need to scale?
      if (pm.width () != size.width ()
         && pm.height () != size.height ())
         pixmap = QPixmap (pm.scaled (size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
      else
         pixmap = pm;
      }
   else
      {
      QImage image;
      QSize isize, tsize;
      int bpp;

      err = getImage (ind, pagenum, false, image, isize, tsize, bpp, blank);
      //qDebug () << "Desktopmodel::getScaledImage" << image.width () << image.height ()
      //        << image.bits () << image.size ();
      if (err)
         ;
      // do we need to scale?
      else
         {
         if (image.width () != size.width ()
            && image.height () != size.height ())
            image = util_smooth_scale_image (image, size);
         pixmap = QPixmap::fromImage (image);
         }
      }
   if (err)
      pixmap = _no_access;
   }


bool Desktopmodel::imageNeedsDecode (const QModelIndex &ind, int pagenum,
      const QSize &size) const
   {
   QMutexLocker locker (&_imageMutex);
   QSize preview_size, image_size;

   /* A stack still being fetched has nothing to measure, and asking
      would block in a nested event loop that cancels the very fetch we
      are waiting for.  requestContent() has already asked for it. */
   File *f = getFile (ind);
   if (f && !f->remoteChecked ()
       && const_cast<Desktopmodel *> (this)->remoteForFile (f))
      return false;

   if (getImagePreviewSizes (ind, pagenum, preview_size, image_size))
      return false;   // on error let the synchronous path deal with it
   return size.width () > preview_size.width () + 20
       || size.height () > preview_size.height () + 20;
   }


/* Start fetching a remote stack's bytes if they are not here yet.
   Runs on the GUI thread (so the network stack is only touched from the
   thread that owns it) and returns at once; when the bytes land,
   onCachedFileReady() parses them and rebuilds the item, which makes the
   view ask for the image again.  Returns true if a fetch is needed, so
   the caller knows the image is not available yet. */
Filemax *Desktopmodel::sparseFor (File *file, RemoteBackend *remote,
                                  Desk *desk)
   {
   if (!remote || !remote->hasPageRoutes ())
      return nullptr;
   Filemax *max = dynamic_cast<Filemax *> (file);
   if (!max)
      return nullptr;      // only a max stack comes a page at a time

   if (!max->isSparse ())
      {
      /* a stack checked already and not sparse is all here, such as one
         scanned here and not yet uploaded, so it stays whole */
      if (max->remoteChecked ())
         return nullptr;

      QString dir = remote->pageDirFor (desk->repoName (),
                                        remoteStackPath (desk, file));
      if (dir.isEmpty ())
         return nullptr;   // cache root unknown: fetch whole instead
      max->setPageDir (dir);
      }
   return max;
   }


void Desktopmodel::connectServerSignals (RemoteBackend *remote)
   {
   if (_connectedBackends.contains (remote))
      return;
   connect (remote, &RemoteBackend::thumbnailReady,
            this, &Desktopmodel::onThumbnailReady);

   /* queued so a change arriving inside a nested event loop (e.g.
      while a sync request waits) is handled on a clean turn */
   connect (remote, &RemoteBackend::stackEvent,
            this, &Desktopmodel::onRemoteStackEvent, Qt::QueuedConnection);
   connect (remote, &RemoteBackend::layoutChanged,
            this, &Desktopmodel::onRemoteLayoutEvent, Qt::QueuedConnection);
   connect (remote, &RemoteBackend::stackNoted, this,
            [this, remote] (const QString &repo, const QString &op,
                            const QString &path, const QString &name) {
      const QString top = remote->baseUrl ().toString () + "/" + repo + "/";

      if (_closing)
         return;
      if (op == "move")
         emit stackMoved (top + path, top + name);
      else if (op == "rename")
         emit stackMoved (top + path,
                          top + path.left (path.lastIndexOf ('/') + 1) + name);
      else
         emit stackChanged (top + path);
   }, Qt::QueuedConnection);
   _connectedBackends.insert (remote);
   }


void Desktopmodel::connectContentSignals (RemoteBackend *remote)
   {
   connectServerSignals (remote);
   if (!_contentBackends.contains (remote))
      {
      connect (remote, &RemoteBackend::cachedFileReady,
               this, &Desktopmodel::onCachedFileReady);
      connect (remote, &RemoteBackend::stackInfoReady,
               this, &Desktopmodel::onStackInfoReady);
      connect (remote, &RemoteBackend::pageReady,
               this, &Desktopmodel::onPageReady);
      _contentBackends.insert (remote);
      }
   }


bool Desktopmodel::requestContent (const QModelIndex &ind)
   {
   if (_closing)
      return false;
   File *f = getFile (ind);

   if (!f)
      return false;
   Desk *desk = f->desk ();
   RemoteBackend *remote = remoteForFile (f);
   if (!remote || f->remoteChecked ())
      return false;      // local, or already here

   /* one request per stack at a time */
   for (const QPersistentModelIndex &pending : _pendingContent)
      if (pending.isValid () && getFile (QModelIndex (pending)) == f)
         return true;

   connectContentSignals (remote);

   /* A server that serves pages gets asked only for the stack's
      structure here; the pages follow one at a time through
      requestPage() as the view shows them.  Otherwise the whole file
      has to come down. */
   quint64 token;
   if (sparseFor (f, remote, desk))
      token = remote->fetchStackInfoAsync (desk->repoName (),
                                           remoteStackPath (desk, f));
   else
      token = remote->ensureCachedFileAsync (desk->repoName (),
                                             remoteStackPath (desk, f));
   _pendingContent.insert (token, QPersistentModelIndex (ind));
   return true;
   }


bool Desktopmodel::requestPagePreview (const QModelIndex &ind, int pagenum,
                                       const QSize &size)
   {
   // the server makes thumbnails of three sizes
   int longest = qMax (size.width (), size.height ());
   QString name = longest <= 165 ? "small" : longest <= 330 ? "medium"
                                                            : "large";

   return requestPageImage (ind, pagenum, name, false);
   }


QSize Desktopmodel::pageTrueSize (const QModelIndex &ind, int pagenum)
   {
   File *f = getFile (ind);
   QSize size, trueSize;
   int bpp, bytes, compressed;
   QDateTime stamp;

   if (!f || (remoteForFile (f) && !f->remoteChecked ())
       || f->getImageInfo (pagenum, size, trueSize, bpp, bytes, compressed,
                           stamp))
      return QSize ();
   return trueSize;
   }


bool Desktopmodel::pageViewWorthwhile (const QModelIndex &ind, int pagenum,
                                       int pixels)
   {
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;
   QSize size, trueSize;
   int bpp, bytes, compressed;
   QDateTime stamp;

   if (!remote || !f->remoteChecked () || pageHere (ind, pagenum)
       || f->getImageInfo (pagenum, size, trueSize, bpp, bytes, compressed,
                           stamp))
      return false;

   int longest = qMax (trueSize.width (), trueSize.height ());
   int shortest = qMin (trueSize.width (), trueSize.height ());

   if (!longest || pixels * 5 / 4 >= longest)
      return false;   // nearly the page itself

   /* a JPEG of a scanned page takes about a quarter of a byte a pixel;
      ask for one when the page is at least twice as big as that */
   qint64 estimate = qint64 (pixels) * pixels * shortest / longest / 4;

   return compressed > 2 * estimate;
   }


bool Desktopmodel::requestPageView (const QModelIndex &ind, int pagenum,
                                    int pixels)
   {
   return requestPageImage (ind, pagenum, QString::number (pixels), true);
   }


bool Desktopmodel::requestPageImage (const QModelIndex &ind, int pagenum,
                                     const QString &size, bool view)
   {
   if (_closing)
      return false;
   File *f = getFile (ind);
   RemoteBackend *remote = f ? remoteForFile (f) : nullptr;

   if (!remote || !f->remoteChecked ())
      return false;

   for (const PendingPageImage &pending : _pendingPagePreviews)
      if (pending.pagenum == pagenum && pending.view == view
          && pending.stack.isValid ()
          && getFile (QModelIndex (pending.stack)) == f)
         return true;    // already on its way

   Desk *desk = f->desk ();

   connectServerSignals (remote);
   quint64 token = remote->fetchThumbnailAsync (desk->repoName (),
                                                remoteStackPath (desk, f),
                                                pagenum + 1, size,
                                                f->listedVersion ());
   PendingPageImage pending;

   pending.stack = QPersistentModelIndex (ind);
   pending.pagenum = pagenum;
   pending.view = view;
   _pendingPagePreviews.insert (token, pending);
   return true;
   }


bool Desktopmodel::requestPage (const QModelIndex &ind, int pagenum)
   {
   if (_closing)
      return false;
   File *f = getFile (ind);

   if (!f || !f->remoteChecked ())
      return false;      // structure not here yet: requestContent() first
   Desk *desk = f->desk ();
   RemoteBackend *remote = remoteForFile (f);
   Filemax *max = sparseFor (f, remote, desk);
   if (!max || max->hasPage (pagenum))
      return false;

   for (auto it = _pendingPages.cbegin (); it != _pendingPages.cend (); ++it)
      if (it.value ().second == pagenum && it.value ().first.isValid ()
          && getFile (QModelIndex (it.value ().first)) == f)
         return true;    // already on its way

   connectContentSignals (remote);
   quint64 token = remote->fetchPageAsync (desk->repoName (),
                                           remoteStackPath (desk, f),
                                           pagenum + 1);
   _pendingPages.insert (token, qMakePair (QPersistentModelIndex (ind),
                                           pagenum));
   return true;
   }


/* A stack's structure has arrived (or the fetch failed).  Read it and
   rebuild the item: the pages lay out from info.json alone, and each
   fetches when the view asks for it. */
void Desktopmodel::onStackInfoReady (quint64 token, const QString &pageDir)
   {
   if (_closing)
      return;
   auto it = _pendingContent.find (token);

   if (it == _pendingContent.end ())
      return;
   QPersistentModelIndex pind = it.value ();
   _pendingContent.erase (it);

   // whatever happens next, anything waiting for this looks again
   auto notify = qScopeGuard ([this] { emit contentFetched (); });

   if (!pind.isValid () || pageDir.isEmpty ())
      return;             // moved on, or failed: the placeholder stays
   QModelIndex ind (pind);
   File *f = getFile (ind);
   if (!f)
      return;

   // hold the lock while the stack is read, but not while it is shown
   QMutexLocker locker (&_imageMutex);

   if (f->reload ())
      return;
   f->setValid (true);
   locker.unlock ();
   f->setRemoteChecked (true);
   f->setListedPagecount (f->pagecount ());

   _minor_change = true;
   buildItem (ind);
   _minor_change = false;

   /* a page view showing the stack laid it out before it came, so have
      it laid out again, and its page shown */
   emit pageContentChanged (ind, -1);
   }


/* One page's file has arrived.  Tell the stack, then rebuild the item
   so the view asks for the page again and this time gets it. */
void Desktopmodel::onPageReady (quint64 token, const QString &pagePath)
   {
   if (_closing)
      return;
   auto it = _pendingPages.find (token);

   if (it == _pendingPages.end ())
      return;
   QPersistentModelIndex pind = it.value ().first;
   int pagenum = it.value ().second;
   _pendingPages.erase (it);

   // whatever happens next, anything waiting for this looks again
   auto notify = qScopeGuard ([this] { emit contentFetched (); });

   if (!pind.isValid () || pagePath.isEmpty ())
      return;
   QModelIndex ind (pind);
   Filemax *max = dynamic_cast<Filemax *> (getFile (ind));
   if (!max)
      return;

   // likewise, while the stack is told of the page
   QMutexLocker locker (&_imageMutex);

   max->pageArrived (pagenum);
   locker.unlock ();
   _minor_change = true;
   buildItem (ind);
   _minor_change = false;

   /* a page view showing this stack stopped updating the page while it
      was on its way, so tell it to draw the page now */
   emit pageContentChanged (ind, pagenum);
   }


/* A stack's bytes have arrived (or the fetch failed).  Parse them and
   rebuild the item so the view renders the real pages in place of the
   placeholder. */
void Desktopmodel::onCachedFileReady (quint64 token, const QString &cachePath,
                                      bool refreshed)
   {
   if (_closing)
      return;
   auto it = _pendingContent.find (token);

   if (it == _pendingContent.end ())
      return;
   QPersistentModelIndex pind = it.value ();
   _pendingContent.erase (it);

   // whatever happens next, anything waiting for this looks again
   auto notify = qScopeGuard ([this] { emit contentFetched (); });

   if (!pind.isValid ())
      return;             // the view moved on
   QModelIndex ind (pind);
   File *f = getFile (ind);
   if (!f)
      return;

   if (cachePath.isEmpty ())
      return;             // fetch failed; the placeholder stays

   if (refreshed || !f->pagecount ())
      {
      QMutexLocker locker (&_imageMutex);

      if (f->reload ())
         return;
      f->setValid (true);
      }
   f->setRemoteChecked (true);

   _minor_change = true;
   buildItem (ind);
   _minor_change = false;

   // as in onStackInfoReady()
   emit pageContentChanged (ind, -1);
   }


err_info *Desktopmodel::getScaledImageData (const QModelIndex &ind, int pagenum,
      const QSize &size, bool blank, QImage &image) const
   {
   QMutexLocker locker (&_imageMutex);
   QSize isize, tsize;
   int bpp;

   /* the render thread may hold a model index that has gone stale, so
      check it maps to a file rather than asserting deep in getImage */
   if (!ind.isValid () || !IS_FILE (ind))
      return err_make (ERRFN, ERR_file_not_loaded_yet1, "stale index");

   /* This runs on the render thread, which must not touch the network:
      QNetworkAccessManager belongs to the GUI thread that created it.
      A stack whose bytes have not arrived yet simply has no image to
      give, so say so and leave the placeholder in place; requestContent
      () has asked for the fetch and the page is rendered again when it
      lands. */
   File *f = getFile (ind);
   if (f && remoteForFile (f))
      {
      if (!f->remoteChecked ())
         return err_make (ERRFN, ERR_file_not_loaded_yet1,
                          qPrintable (f->filename ()));

      /* likewise a page of a stack held a page at a time: getImage()
         would fetch it, which this thread must not do */
      Filemax *max = dynamic_cast<Filemax *> (f);
      if (max && max->isSparse () && !max->hasPage (pagenum))
         return err_make (ERRFN, ERR_file_not_loaded_yet1,
                          qPrintable (Filemax::pageFileName (pagenum)));
      }

   CALL (getImage (ind, pagenum, false, image, isize, tsize, bpp, blank));
   if (image.width () != size.width () && image.height () != size.height ())
      image = util_smooth_scale_image (image, size);
   return NULL;
   }


err_info *Desktopmodel::getImagePreview (const QModelIndex &ind, int pagenum,
         QPixmap &pixmap, bool blank) const
   {
   QMutexLocker locker (&_imageMutex);
   File *f = getFile (ind);
   err_info *err;

   // a remote stack may not have been fetched yet, nor this page of it
   if (pagenum == -1)
      pagenum = f->pagenum ();
   err = const_cast<Desktopmodel *> (this)->ensureContent (ind);
   if (!err)
      err = const_cast<Desktopmodel *> (this)->ensurePage (ind, pagenum);

   if (!err)
      err = f->getPreviewPixmap (pagenum, pixmap, blank);
   if (err)
      pixmap = err->errnum == ERR_cannot_open_file1 ? _no_access : _unknown;
   return err;
   }


err_info *Desktopmodel::getPageText (const QModelIndex &ind, int pagenum, QString &str)
   {
   File *f = getFile (ind);
   err_info *err;

   // a remote stack may not have been fetched yet, nor this page of it
   CALL (ensureContent (ind));
   CALL (ensurePage (ind, pagenum));

   if (!f->valid())
      return err_make(ERRFN, ERR_file_not_loaded_yet1,
                      qPrintable(f->filename()));
   err = f->getPageText (pagenum, str);
   if (err)
      str = err->errstr;
   return err;
   }


#if 0
void Desktopmodel::updatePixmap (ditem_info &di, QString &pagename)
   {
   QPixmap *pixmap;
   err_info *err;
   int bpp;

   if (di.pixmap && di.pixmap != no_access && di.pixmap != unknown)
      {
      delete di.pixmap;
      di.pixmap = 0;
      }
   err = _desk->getPreviewPixmap (di.file, di.file->pagenum, pagename, &pixmap, bpp);
   QPixmap *pm = err == 0 ? pixmap : err->errnum == ERR_cannot_open_file1 ? no_access : unknown;
   di.pixmap = pm;
   }
#endif


void Desktopmodel::addFilesToDesk (QString dir, QStringList &fnamelist)
   {
   QModelIndex parent = folderDesk (dir);

   // qDebug () << "addFilesToDesk" << dir << parent;

   // if we haven't got a desk for this, don't worry
   if (!parent.isValid ())
      return;

   // add the files
   Desk *desk = getDesk (parent);
   RemoteBackend *remote = dynamic_cast<RemoteBackend *> (desk->backend ());

   QList <File *> flist;

   // qDebug () << "   - adding to desk" << desk->dir ();
   desk->advance ();
   foreach (QString fname, fnamelist)
      {
      /* a folder on a server may have been listed since the stack got
         there, and then has it already */
      int pos;

      if (desk->findFile (fname, pos))
         continue;

      File *fnew = desk->createFile (desk->dir (), fname);

      // a JPEG stack's other pages are files of their own
      fnew->gatherPages ();
      desk->newFile (fnew);
      flist << fnew;
      }
   if (flist.isEmpty ())
      return;
   insertRows (flist, parent);

   // a stack on a server has its picture from there
   if (remote)
      for (File *f : flist)
         refreshRemoteThumbnail (desk, remote, f);
   }


QModelIndex Desktopmodel::folderDesk (const QString &dir)
   {
   /* with no folder, which is how some callers say the trash, the results
      of the last search would be taken for it */
   return dir.isEmpty () ? QModelIndex () : deskFromDirname (dir);
   }


void Desktopmodel::releaseFilesInDesk (QString dir, QStringList &fnamelist)
   {
   QModelIndex parent = folderDesk (dir);

   if (!parent.isValid ())
      return;

   QModelIndexList list = listFromFilenames (fnamelist, parent);
   foreach (QModelIndex ind, list)
      if (ind.isValid ())
         getFile (ind)->release ();
   }


void Desktopmodel::removeFilesFromDesk (QString dir, QStringList &fnamelist)
   {
   QModelIndex parent = folderDesk (dir);

   // if we haven't got a desk for this, don't worry
   if (!parent.isValid ())
      return;

   QModelIndexList del_list = listFromFilenames (fnamelist, parent);
   sortForDelete (del_list);
   foreach (QModelIndex ind, del_list)
      {
      Q_ASSERT (ind.isValid ());
      removeRows (ind.row (), 1, parent);
//       delete desk->takeAt (ind.row ());
      }
   }


Desktopproxy::Desktopproxy (QObject *object)
      : QSortFilterProxyModel (object)
   {
   _subset = false;
   setFilterCaseSensitivity (Qt::CaseInsensitive);
   }


Desktopproxy::~Desktopproxy ()
   {
   }


bool Desktopproxy::filterAcceptsRow (int source_row, const QModelIndex& source_parent) const
   {
   if (!source_parent.isValid ())   // root node doesn't filter
      return true;
   if (_subset)
   {
      // use our own subsetting
      return _rows [source_row];
   }
   return QSortFilterProxyModel::filterAcceptsRow (source_row, source_parent);
   }


void Desktopproxy::setRows (int parent_row, int child_count, QList<int> &rows)
   {
   _subset = true;
   _parent_row = parent_row;
   _rows.fill (false, child_count);

   // make a list of rows to include
   foreach (int row, rows)
      _rows [row] = true;
   }


Desktopmodelconv::Desktopmodelconv (Desktopmodel *source, Desktopproxy *proxy, bool canConvert)
   {
   _source = source;
   _proxy = proxy;
   _can_convert = canConvert;
   }


Desktopmodelconv::Desktopmodelconv (Desktopmodel *source, bool canConvert)
   {
   _source = source;
   _proxy = (Desktopproxy *)source;
   _can_convert = canConvert;
   }


Desktopmodelconv::~Desktopmodelconv ()
   {
   }


void Desktopmodelconv::debugList (QString name, QModelIndexList &list)
   {
   QModelIndex ind;

   qDebug () << name;
   foreach (ind, list)
      qDebug () << "   row" << ind.row () << ":" << ind.internalPointer ();
   }


Desktopmodel *Desktopmodelconv::getDesktopmodel (const QAbstractItemModel *model)
   {
   Q_ASSERT (model == _source || model == _proxy);
   Q_ASSERT (_can_convert || model == _source);
   return _source;
   }

#define HAVE_PROXY ((QAbstractItemModel *)_proxy != (QAbstractItemModel *)_source)

void Desktopmodelconv::listToSource (const QAbstractItemModel *model, QModelIndexList &list)
   {
   Q_ASSERT (model == _source || model == _proxy);
   Q_ASSERT (_can_convert || model == _source);
//    debugList ("listToSource in", list);
   if (model == _proxy && HAVE_PROXY)
      {
      QModelIndexList old = list;
      QModelIndex ind;

      list.clear ();
      foreach (ind, old)
         list << _proxy->mapToSource (ind);
      }
//    debugList ("listToSource out", list);
   }


void Desktopmodelconv::indexToSource (const QAbstractItemModel *model, QModelIndex &index)
   {
   Q_ASSERT (!model || model == _source || model == _proxy);
   Q_ASSERT (_can_convert || model == _source);
   if (model == _proxy && HAVE_PROXY)
      index = _proxy->mapToSource (index);
   }


void Desktopmodelconv::listToProxy (const QAbstractItemModel *model, QModelIndexList &list)
   {
   Q_ASSERT (_can_convert || model == _source);
   Q_ASSERT (model == _source || model == _proxy);
//    debugList ("listToProxy in", list);
   if (model == _source && HAVE_PROXY)
      {
      QModelIndexList old = list;
      QModelIndex ind;

      list.clear ();
      foreach (ind, old)
         list << _proxy->mapFromSource (ind);
      }
//    debugList ("listToProxy out", list);
   }


void Desktopmodelconv::indexToProxy (const QAbstractItemModel *model, QModelIndex &index)
   {
   Q_ASSERT (!model || model == _source || model == _proxy);
   Q_ASSERT (_can_convert || HAVE_PROXY);
   if (model == _source && HAVE_PROXY)
      index = _proxy->mapFromSource (index);
   }


void Desktopmodelconv::assertIsSource (const QAbstractItemModel *model,
      const QModelIndex *index, const QModelIndexList *list)
   {
   Q_UNUSED(list);
   Q_ASSERT (!model || model == _source);
   Q_ASSERT (!index || !index->isValid () || index->model () == _source);
#ifndef QT_NO_DEBUG
   if (list)
      {
      QModelIndex ind;

      foreach (ind, *list)
         Q_ASSERT (!ind.isValid () || ind.model () == _source);
      }
#endif
   }
