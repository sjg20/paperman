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
*/

#include <QContextMenuEvent>
#include <QDrag>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLocale>
#include <QMimeData>
#include <QPixmap>
#include <QSettings>
#include <QSortFilterProxyModel>

#include "desktopdetails.h"
#include "desktopmodel.h"
#include "desktopview.h"

static const char *const header_key = "desktop/details_header";

Desktopcolumns::Desktopcolumns (QObject *parent)
      : QAbstractProxyModel (parent)
   {
   }


void Desktopcolumns::setSourceModel (QAbstractItemModel *model)
   {
   beginResetModel ();
   if (sourceModel ())
      disconnect (sourceModel (), nullptr, this, nullptr);
   QAbstractProxyModel::setSourceModel (model);
   _root = QPersistentModelIndex ();
   _facts.clear ();
   if (model)
      {
      connect (model, &QAbstractItemModel::dataChanged, this,
               &Desktopcolumns::sourceDataChanged);
      connect (model, &QAbstractItemModel::rowsAboutToBeInserted, this,
               &Desktopcolumns::sourceRowsAboutToBeInserted);
      connect (model, &QAbstractItemModel::rowsInserted, this,
               &Desktopcolumns::sourceRowsInserted);
      connect (model, &QAbstractItemModel::rowsAboutToBeRemoved, this,
               &Desktopcolumns::sourceRowsAboutToBeRemoved);
      connect (model, &QAbstractItemModel::rowsRemoved, this,
               &Desktopcolumns::sourceRowsRemoved);

      // anything else which moves the rows about starts afresh
      connect (model, &QAbstractItemModel::rowsAboutToBeMoved, this,
               &Desktopcolumns::sourceAboutToChange);
      connect (model, &QAbstractItemModel::rowsMoved, this,
               &Desktopcolumns::sourceChanged);
      connect (model, &QAbstractItemModel::layoutAboutToBeChanged, this,
               &Desktopcolumns::sourceAboutToChange);
      connect (model, &QAbstractItemModel::layoutChanged, this,
               &Desktopcolumns::sourceChanged);
      connect (model, &QAbstractItemModel::modelAboutToBeReset, this,
               &Desktopcolumns::sourceAboutToChange);
      connect (model, &QAbstractItemModel::modelReset, this,
               &Desktopcolumns::sourceChanged);
      }
   endResetModel ();
   }


void Desktopcolumns::setRoot (const QModelIndex &root)
   {
   if (root == _root)
      return;
   beginResetModel ();
   _root = root;
   _facts.clear ();
   endResetModel ();
   }


QModelIndex Desktopcolumns::index (int row, int column,
                                   const QModelIndex &parent) const
   {
   if (parent.isValid () || row < 0 || row >= rowCount ()
       || column < 0 || column >= Col_count)
      return QModelIndex ();
   return createIndex (row, column);
   }


QModelIndex Desktopcolumns::parent (const QModelIndex &) const
   {
   return QModelIndex ();
   }


int Desktopcolumns::rowCount (const QModelIndex &parent) const
   {
   if (parent.isValid () || !sourceModel () || !_root.isValid ())
      return 0;
   return sourceModel ()->rowCount (_root);
   }


int Desktopcolumns::columnCount (const QModelIndex &parent) const
   {
   return parent.isValid () ? 0 : Col_count;
   }


bool Desktopcolumns::hasChildren (const QModelIndex &parent) const
   {
   return !parent.isValid () && rowCount () > 0;
   }


QModelIndex Desktopcolumns::mapToSource (const QModelIndex &proxy) const
   {
   if (!proxy.isValid () || !sourceModel () || !_root.isValid ())
      return QModelIndex ();
   return sourceModel ()->index (proxy.row (), 0, _root);
   }


QModelIndex Desktopcolumns::mapFromSource (const QModelIndex &source) const
   {
   if (!source.isValid () || !_root.isValid () || source.parent () != _root)
      return QModelIndex ();
   return index (source.row (), Col_name);
   }


const Desktopcolumns::Facts &Desktopcolumns::facts (
      const QModelIndex &source) const
   {
   QString name = source.data (Desktopmodel::Role_filename).toString ();
   auto it = _facts.find (name);

   if (it == _facts.end ())
      {
      Facts facts;

      facts.size = source.data (Desktopmodel::Role_size).toLongLong ();
      facts.modified = source.data (Desktopmodel::Role_modified)
                          .toDateTime ();
      it = _facts.insert (name, facts);
      }
   return *it;
   }


QVariant Desktopcolumns::data (const QModelIndex &index, int role) const
   {
   QModelIndex src = mapToSource (index);
   const int right = Qt::AlignRight | Qt::AlignVCenter;

   if (!src.isValid ())
      return QVariant ();

   switch (index.column ())
      {
      case Col_name :
         if (role == Qt::DecorationRole)
            {
            /* asking for the stack's image has it read, when shown, as
               the desktop does; its page count is known after that */
            QPixmap pixmap = src.data (Desktopmodel::Role_pixmap)
                                .value<QPixmap> ();

            if (pixmap.isNull ())
               return QVariant ();
            return QIcon (pixmap);
            }
         if (role == Role_sort)
            return src.data (Qt::DisplayRole);
         return src.data (role);

      case Col_pages :
         {
         int count = src.data (Desktopmodel::Role_pagecount).toInt ();

         if (role == Role_sort)
            return count;
         if (role == Qt::DisplayRole && count > 0)
            return count;
         if (role == Qt::TextAlignmentRole)
            return right;
         break;
         }

      case Col_size :
         if (role == Qt::TextAlignmentRole)
            return right;
         if (role == Role_sort)
            return facts (src).size;
         if (role == Qt::DisplayRole)
            return QLocale ().formattedDataSize (facts (src).size);
         break;

      case Col_modified :
         if (role == Role_sort)
            return facts (src).modified;
         if (role == Qt::DisplayRole)
            {
            const QDateTime &when = facts (src).modified;

            if (when.isValid ())
               return QLocale ().toString (when.toLocalTime (),
                                           QLocale::ShortFormat);
            }
         break;
      }

   return QVariant ();
   }


bool Desktopcolumns::setData (const QModelIndex &index,
                              const QVariant &value, int role)
   {
   // only the name can be changed, which renames the stack
   if (index.column () != Col_name || role != Qt::EditRole)
      return false;
   return sourceModel ()->setData (mapToSource (index), value, role);
   }


QVariant Desktopcolumns::headerData (int section,
                                     Qt::Orientation orientation,
                                     int role) const
   {
   if (orientation != Qt::Horizontal)
      return QVariant ();
   if (role == Qt::TextAlignmentRole && section != Col_name
       && section != Col_modified)
      return int (Qt::AlignRight | Qt::AlignVCenter);
   if (role != Qt::DisplayRole)
      return QVariant ();
   switch (section)
      {
      case Col_name :
         return tr ("Name");
      case Col_pages :
         return tr ("Pages");
      case Col_size :
         return tr ("Size");
      case Col_modified :
         return tr ("Modified");
      }
   return QVariant ();
   }


Qt::ItemFlags Desktopcolumns::flags (const QModelIndex &index) const
   {
   Qt::ItemFlags flags = QAbstractProxyModel::flags (index);

   flags &= ~Qt::ItemIsDropEnabled;
   if (index.column () != Col_name)
      flags &= ~Qt::ItemIsEditable;
   return flags;
   }


void Desktopcolumns::sourceDataChanged (const QModelIndex &top_left,
                                        const QModelIndex &bottom_right)
   {
   if (!_root.isValid () || top_left.parent () != _root)
      return;

   // a stack which has changed may have a new size and time
   for (int row = top_left.row (); row <= bottom_right.row (); row++)
      _facts.remove (sourceModel ()->index (row, 0, _root)
                        .data (Desktopmodel::Role_filename).toString ());
   emit dataChanged (index (top_left.row (), 0),
                     index (bottom_right.row (), Col_count - 1));
   }


void Desktopcolumns::sourceRowsAboutToBeInserted (const QModelIndex &parent,
                                                  int first, int last)
   {
   if (_root.isValid () && parent == _root)
      {
      beginInsertRows (QModelIndex (), first, last);
      _inserting = true;
      }
   }


void Desktopcolumns::sourceRowsInserted (const QModelIndex &)
   {
   if (_inserting)
      {
      _inserting = false;
      endInsertRows ();
      }
   }


void Desktopcolumns::sourceRowsAboutToBeRemoved (const QModelIndex &parent,
                                                 int first, int last)
   {
   if (!_root.isValid ())
      return;
   if (parent == _root)
      {
      beginRemoveRows (QModelIndex (), first, last);
      _removing = true;
      }
   else if (parent == _root.parent () && _root.row () >= first
            && _root.row () <= last)
      {
      // the folder shown is going
      beginResetModel ();
      _resetting = true;
      }
   }


void Desktopcolumns::sourceRowsRemoved (const QModelIndex &)
   {
   if (_removing)
      {
      _removing = false;
      endRemoveRows ();
      }
   if (_resetting)
      {
      _resetting = false;
      _root = QPersistentModelIndex ();
      _facts.clear ();
      endResetModel ();
      }
   }


void Desktopcolumns::sourceAboutToChange ()
   {
   if (_resetting)
      return;
   beginResetModel ();
   _resetting = true;
   }


void Desktopcolumns::sourceChanged ()
   {
   if (!_resetting)
      return;
   _resetting = false;
   _facts.clear ();
   endResetModel ();
   }


Desktopdetails::Desktopdetails (QWidget *parent)
      : QTreeView (parent)
   {
   _columns = new Desktopcolumns (this);
   _sorted = new QSortFilterProxyModel (this);
   _sorted->setSourceModel (_columns);
   _sorted->setSortRole (Desktopcolumns::Role_sort);
   _sorted->setSortCaseSensitivity (Qt::CaseInsensitive);
   _sorted->setSortLocaleAware (true);
   setModel (_sorted);

   setRootIsDecorated (false);
   setItemsExpandable (false);
   setUniformRowHeights (true);
   setAllColumnsShowFocus (true);
   setAlternatingRowColors (true);
   setSelectionMode (ExtendedSelection);
   setSelectionBehavior (SelectRows);

   /* a stack is renamed from the menu or with F2 (Return on macOS), as
      on the desktop, but not with a click */
   setEditTriggers (EditKeyPressed);
   setDragEnabled (true);
   setDragDropMode (DragOnly);
   setIconSize (QSize (32, 32));

   QHeaderView *head = header ();

   head->setStretchLastSection (false);
   head->setSectionResizeMode (Desktopcolumns::Col_name,
                               QHeaderView::Stretch);
   head->setSortIndicator (Desktopcolumns::Col_name, Qt::AscendingOrder);
   head->restoreState (QSettings ().value (header_key).toByteArray ());
   setSortingEnabled (true);
   connect (head, &QHeaderView::sortIndicatorChanged, this,
            &Desktopdetails::saveHeader);
   connect (head, &QHeaderView::sectionResized, this,
            &Desktopdetails::saveHeader);

   connect (this, &QAbstractItemView::activated, this,
            [this] (const QModelIndex &index)
      {
      emit stackOpened (toView (index));
      });
   connect (selectionModel (), &QItemSelectionModel::selectionChanged, this,
            &Desktopdetails::toViewSelection);
   connect (selectionModel (), &QItemSelectionModel::currentChanged, this,
            &Desktopdetails::toViewSelection);
   }


void Desktopdetails::follow (Desktopview *view)
   {
   _view = view;
   _columns->setSourceModel (view->model ());
   connect (view, &Desktopview::rootChanged, this,
            &Desktopdetails::followRoot);
   connect (view->selectionModel (), &QItemSelectionModel::selectionChanged,
            this, &Desktopdetails::fromViewSelection);
   connect (view->selectionModel (), &QItemSelectionModel::currentChanged,
            this, &Desktopdetails::fromViewSelection);
   followRoot ();
   }


QModelIndex Desktopdetails::toView (const QModelIndex &index) const
   {
   if (!index.isValid ())
      return QModelIndex ();
   return _columns->mapToSource (_sorted->mapToSource (index));
   }


QModelIndex Desktopdetails::fromView (const QModelIndex &index, int col) const
   {
   QModelIndex ind = _columns->mapFromSource (index);

   if (!ind.isValid ())
      return QModelIndex ();
   return _sorted->mapFromSource (_columns->index (ind.row (), col));
   }


void Desktopdetails::renameStack (const QModelIndex &index)
   {
   QModelIndex ind = fromView (index);

   if (!ind.isValid ())
      return;
   scrollTo (ind);
   edit (ind);
   }


void Desktopdetails::followRoot ()
   {
   /* hidden, it shows nothing, so that a folder's stacks are not looked at,
      to be sorted, for a list no one sees */
   if (!_view || !isVisible ())
      {
      _columns->setRoot (QModelIndex ());
      return;
      }
   _columns->setRoot (_view->rootIndex ());
   fromViewSelection ();
   }


void Desktopdetails::fromViewSelection ()
   {
   if (_syncing || !_view || !_columns->root ().isValid ())
      return;

   QItemSelectionModel *from = _view->selectionModel ();
   QItemSelection sel;

   _syncing = true;
   for (const QModelIndex &ind : from->selectedIndexes ())
      {
      QModelIndex ours = fromView (ind);

      if (ours.isValid ())
         sel.select (ours, ours);
      }
   selectionModel ()->select (sel, QItemSelectionModel::ClearAndSelect
                                   | QItemSelectionModel::Rows);

   QModelIndex current = fromView (from->currentIndex ());

   selectionModel ()->setCurrentIndex (current,
                                       QItemSelectionModel::NoUpdate);
   if (current.isValid ())
      scrollTo (current);
   _syncing = false;
   }


void Desktopdetails::toViewSelection ()
   {
   if (_syncing || !_view)
      return;

   QItemSelectionModel *to = _view->selectionModel ();
   QItemSelection sel;

   _syncing = true;
   for (const QModelIndex &ind : selectionModel ()->selectedRows ())
      {
      QModelIndex theirs = toView (ind);

      if (theirs.isValid ())
         sel.select (theirs, theirs);
      }
   to->select (sel, QItemSelectionModel::ClearAndSelect);
   to->setCurrentIndex (toView (currentIndex ()),
                        QItemSelectionModel::NoUpdate);
   _syncing = false;
   }


void Desktopdetails::saveHeader ()
   {
   QSettings ().setValue (header_key, header ()->saveState ());
   }


void Desktopdetails::contextMenuEvent (QContextMenuEvent *event)
   {
   QModelIndex index = toView (indexAt (event->pos ()));

   emit popupMenu (index);
   }


void Desktopdetails::keyReleaseEvent (QKeyEvent *event)
   {
   QTreeView::keyReleaseEvent (event);
   if (event->key () == Qt::Key_Escape)
      emit escapePressed ();
   }


void Desktopdetails::startDrag (Qt::DropActions supported)
   {
   /* the stacks go wherever they are dropped, which sees to them. Unlike
      the tree's own drag, this does not then take them out of the model
      if the drop was a move */
   QModelIndexList list = selectionModel ()->selectedRows ();

   if (list.isEmpty ())
      return;

   QMimeData *data = model ()->mimeData (list);

   if (!data)
      return;

   QDrag *drag = new QDrag (this);

   drag->setMimeData (data);
   drag->exec (supported, Qt::MoveAction);
   }


void Desktopdetails::showEvent (QShowEvent *event)
   {
   QTreeView::showEvent (event);
   followRoot ();
   }


void Desktopdetails::hideEvent (QHideEvent *event)
   {
   QTreeView::hideEvent (event);
   followRoot ();
   }
