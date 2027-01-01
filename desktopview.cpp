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



#include <QApplication>
#include <QDebug>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QItemSelectionModel>
#include <QScrollBar>
#include <QUrl>

#include <algorithm>

#include "desktopdelegate.h"
#include "desktopmodel.h"
#include "desktopview.h"
#include "mainwidget.h"
#include "maxview.h"
#include "utils.h"

Desktopview::Desktopview (QWidget *parent)
      : QListView (parent)
   {
//    printf ("Desktopview = %p\n", this);
   _auto_scrolling = false;
   _timer_id = -1;
   _position_items = true;
   setViewMode (IconMode);
//    setViewMode (ListMode);
   setSelectionMode (ExtendedSelection);
   setDropIndicatorShown (false);
   setSelectionRectVisible (true);
   setHorizontalScrollMode (QAbstractItemView::ScrollPerPixel);
   setVerticalScrollMode (QAbstractItemView::ScrollPerPixel);

   setEditTriggers (QAbstractItemView::EditKeyPressed);

   // we will do our own auto-scroll as QT's is too slow
   setAutoScroll (false);
//    setUniformItemSizes (false);
//    connect (this, SIGNAL (pressed (const QModelIndex &)),
//       this, SLOT (slotPressed (const QModelIndex &)));

   _context_index = QModelIndex ();

   connect (this, SIGNAL (indexesMoved (const QModelIndexList &)),
      this, SLOT (slotIndexesMoved (const QModelIndexList &)));
   setStyleSheet ("QListView { background : palette(mid); }");
   QStyleOptionViewItem viewOpt;
#if QT_VERSION >= 0x060000
   initViewItemOption(&viewOpt);
#else
   viewOpt = viewOptions();
#endif
   QFont font = viewOpt.font;
   font.bold();
   _measure = new Measure(QApplication::style(), font);
   }


Desktopview::~Desktopview ()
   {
   delete _measure;
   }

Measure *Desktopview::getMeasure()
{
   return _measure;
}

void Desktopview::setFreeForm (void)
   {
   _position_items = false;
   }


void Desktopview::setModelConv (Desktopmodelconv *modelconv)
   {
   _modelconv = modelconv;
   }


QModelIndex Desktopview::rootIndexSource (void)
   {
   QModelIndex ind = rootIndex ();

   _modelconv->indexToSource (ind.model (), ind);
   return ind;
   }


QModelIndex Desktopview::previewTarget () const
   {
   QModelIndex current = currentIndex ();
   QItemSelectionModel *sel = selectionModel ();

   if (!sel || !sel->hasSelection ())
      return current;
   if (current.isValid () && sel->isSelected (current))
      return current;

   /* the focus is on a stack which is not selected: with one stack
      selected that is the one to show, and with several the preview
      stays as it is */
   const QModelIndexList list = sel->selectedIndexes ();

   return list.size () == 1 ? list [0] : QModelIndex ();
   }


void Desktopview::preview (const QModelIndex &index)
   {
   QString str = index.model ()->data (index, Desktopmodel::Role_message).toString ();

   _previewed = index;
   emit newContents (str);
   emit itemPreview (index, 0, false);
   }


void Desktopview::currentChanged (const QModelIndex &index, const QModelIndex &previous)
   {
   // the stack which the selection changing has just shown, if any
   QModelIndex just_shown = _shown_by_selection;

   _shown_by_selection = QModelIndex ();

   // the focus mark moves, so both stacks are drawn again
   if (index.isValid ())
      update (index);
   if (previous.isValid ())
      update (previous);
   if (index == QModelIndex ())
      {
      emit pageLost (); // no longer displaying a page
      return;
      }

   /* a press may be the start of a drag into the pages of the stack
      now shown, so that stack stays shown until the button comes up. The
      press moves the focus before it selects anything, so what to show
      is worked out then */
   if (_pressing)
      {
      QString str = index.model ()->data (index, Desktopmodel::Role_message).toString ();

      emit newContents (str);
      _heldPreview = true;
      return;
      }

   /* the focus can move without the selection, which is what Ctrl with an
      arrow key does: the preview then stays with what is selected. An
      arrow key alone selects the stack first, which shows it already */
   if (previewTarget () == index && index != just_shown)
      preview (index);
   }


void Desktopview::showHeldPreview (void)
   {
   if (!_heldPreview)
      return;
   _heldPreview = false;

   // as when the stack to show changes at any other time
   QModelIndex target = previewTarget ();

   if (target.isValid ())
      preview (target);
   }


void Desktopview::cancelHeldPreview (void)
   {
   _heldPreview = false;
   }

void Desktopview::setRootIndex (const QModelIndex &index)
   {
   if (index != rootIndex () && selectionModel ())
      selectionModel ()->clear ();
   QListView::setRootIndex (index);
   emit rootChanged ();
   }


void Desktopview::focusInEvent (QFocusEvent *event)
   {
   if (currentIndex ().isValid ())
      {
      QListView::focusInEvent (event);
      return;
      }

   // Qt picks no item when the mouse brings focus, so say that it did
   QFocusEvent mouse (event->type (), Qt::MouseFocusReason);

   QListView::focusInEvent (&mouse);
   }

void Desktopview::selectionChanged(const QItemSelection &sel,
                                   const QItemSelection &desel)
{
   QListView::selectionChanged(sel, desel);
   emit newSelection();

   // whether the focus is marked depends on how many are selected
   if (currentIndex ().isValid ())
      update (currentIndex ());

   /* selecting the stack which has the focus, with Space, changes what
      is selected without moving the focus: show it, as a click would.
      While the button is down the preview is held, as for the focus */
   QModelIndex target = previewTarget ();

   if (!target.isValid () || target == _previewed)
      return;
   if (_pressing)
      {
      _heldPreview = true;
      return;
      }
   preview (target);

   /* an arrow key selects a stack and then moves the focus to it, which
      would show it again */
   _shown_by_selection = target;
}

void Desktopview::slotIndexesMoved (const QModelIndexList &indexes)
   {
//    printf ("slotIndexesMoved %d\n", indexes.size ());

   // here we update the position of the items
//   QModelIndex parent = indexes [0].parent ();
   QAbstractItemModel *model = (QAbstractItemModel *)indexes [0].model ();

   // we should iterate and set the posiion of each item
   for (int i = 0; i < indexes.size (); i++)
      {
      QModelIndex index = indexes [i];

//       printf ("   - item %d\n", i);
      QRect rect = rectForIndex (index);
      QPoint p = rect.topLeft ();
      model->setData (index, p, Desktopmodel::Role_position);
      }
//    setPositions ();
   }


QSize Desktopview::setPositions ()
   {
   QModelIndex ind, parent;
   QSize maxsize;

//    reset ();
   parent = rootIndex ();
   if (_position_items && model () && parent != QModelIndex ())
      {
//       printf ("rows %d\n", model ()->rowCount (parent));
      for (int i = 0; i < model ()->rowCount (parent); i++)
         {
         ind = model ()->index (i, 0, parent);
         QPoint p = model ()->data (ind, Desktopmodel::Role_position).toPoint ();
         QSize size = model ()->data (ind, Desktopmodel::Role_maxsize).toSize ();
         setPositionForIndex (p, ind);
         size += QSize (p.x (), p.y ());
         maxsize = maxsize.expandedTo (size);
//          qDebug () << "   pos" << p << "size" << size << "maxsize" << maxsize;
         }
//    updateGeometries ();
      }
   return maxsize;
   }


void Desktopview::dataChanged (const QModelIndex &topLeft, const QModelIndex &bottomRight,
                               const QVector<int> &roles)
   {
   /* Note: this must match the base-class signature exactly (with the
      roles argument) or it never gets called, and item positions go
      stale when the model changes them, e.g. on undoing a move */

   // here we update the position of the item
   QModelIndex parent = topLeft.parent ();

   if (_position_items) for (int row = topLeft.row (); row <= bottomRight.row (); row++)
      {
      QModelIndex index = model ()->index (row, 0, parent);
      QPoint p = model ()->data (index, Desktopmodel::Role_position).toPoint ();
//       printf ("   - row %d\n", row);
      setPositionForIndex (p, index);
      }

   // this is needed for stackItems()
   QListView::dataChanged (topLeft, bottomRight, roles);
   }


void Desktopview::slotModelChanged ()
   {
//    printf ("slotModelChanged\n");
   setPositions ();
   }


void Desktopview::rowsInserted (const QModelIndex & parent, int start, int end)
   {
//    printf ("rowInserted\n");
   QListView::rowsInserted (parent, start, end);
   }


QModelIndex Desktopview::indexAt (const QPoint &in_point) const
   {
   QModelIndex ind;
   QModelIndex parent = rootIndex ();;
   QStyleOptionViewItem opt;
#if QT_VERSION >= 0x060000
   initViewItemOption(&opt);
#else
   opt = viewOptions();
#endif
   Desktopdelegate *del = (Desktopdelegate *)itemDelegate ();
   QPoint point = in_point;

   if (!model () || !_position_items)
      return QModelIndex ();
   int count = model ()->rowCount (parent);
   // convert point to contents coordinates
   point += QPoint (horizontalScrollBar ()->value (), verticalScrollBar ()->value ());

   if (count > 0)
      {
      for (int i = count - 1; i >= 0; i--)
         {
         ind = model ()->index (i, 0, parent);
//          QRect rect = rectForIndex (ind);
//          if (rect.contains (point))
            {
            QPoint p = model ()->data (ind, Desktopmodel::Role_position).toPoint ();
            opt.rect = QRect (p.x (), p.y (), 1, 1); //QRect (rect.x (), rect.y ());
            // check we really are inside the item - the delegate knows
            if (del->containsPoint (opt, ind, point))
               {
               //static int upto = 0;

//                qDebug () << upto++ << "row" << ind.row ();
               return ind;
               }
            }
         }
      return QModelIndex ();
      }
   return QListView::indexAt (point);
   }


QStringList Desktopview::filesToAdd (const QDropEvent *event)
   {
   QStringList files;

   // a drag within this program moves stacks, and is not for here
   if (event->source () || !event->mimeData ()->hasUrls ())
      return files;

   // the results of a search, say, are not a folder to add to
   QModelIndex root = rootIndexSource ();
   Desktopmodel *dmodel = _modelconv->getDesktopmodel (model ());

   if (!root.isValid () || dmodel->deskToDirname (root).isEmpty ())
      return files;

   for (const QUrl &url : event->mimeData ()->urls ())
      {
      QString path = url.toLocalFile ();

      if (url.isLocalFile () && Desktopmodel::canAddFile (path))
         files << path;
      }
   return files;
   }


void Desktopview::dragEnterEvent (QDragEnterEvent *event)
   {
   if (!filesToAdd (event).isEmpty ())
      {
      // the files stay where they are; the folder gets copies
      event->setDropAction (Qt::CopyAction);
      event->accept ();
      return;
      }
   QListView::dragEnterEvent (event);
   }


void Desktopview::dragLeaveEvent (QDragLeaveEvent *event)
   {
   // no stack is to take what was being dragged
   _modelconv->getDesktopmodel (model ())->setDropTarget (QModelIndex ());
   QListView::dragLeaveEvent (event);
   }


void Desktopview::dropEvent (QDropEvent* event)
   {
   // files from another program are added where they are dropped
   if (!event->source ())
      {
      QStringList files = filesToAdd (event);

      if (files.isEmpty ())
         {
         event->ignore ();
         return;
         }
#if QT_VERSION >= 0x060000
      QPoint pos = event->position ().toPoint ();
#else
      QPoint pos = event->pos ();
#endif
      Desktopmodel *dmodel = _modelconv->getDesktopmodel (model ());

      // on a stack which can take them, they become pages of it
      QModelIndex dest = indexAt (pos);

      _modelconv->indexToSource (model (), dest);
      dmodel->setDropTarget (QModelIndex ());
      pos += QPoint (horizontalOffset (), verticalOffset ());
      dmodel->addFiles (files, rootIndexSource (), pos, dest);
      event->setDropAction (Qt::CopyAction);
      event->accept ();
      return;
      }

   qDebug() << "dropEvent" << event << event->possibleActions();

   if (!utilDropSupported(event,
         QStringList({"application/vnd.text.list", "text/uri-list"})))
      return;

   QAbstractItemModel *model = this->model ();

   setCursor(Qt::ArrowCursor);
#if QT_VERSION >= 0x060000
   QModelIndex ind, dest = indexAt (event->position().toPoint());
#else
   QModelIndex ind, dest = indexAt (event->pos());
#endif
   QModelIndexList list = getSelectedList (true);
   Desktopmodel *dmodel = _modelconv->getDesktopmodel (model);

   // drag has finished, so there is no drop target now
   dmodel->setDropTarget (QModelIndex ());

   /* a drag within the folder which does not end on another stack moves
      the stacks dragged on the desk */
   if (event->source () == this)
      {
#if QT_VERSION >= 0x060000
      Qt::DropAction action = dropOnDesk (event->position ().toPoint ());
#else
      Qt::DropAction action = dropOnDesk (event->pos ());
#endif
      if (action != Qt::IgnoreAction)
         {
         event->setDropAction (action);
         event->accept ();
         return;
         }
      }

   // record the old and new positions in case we need them
   QList<QPoint> oldlist, plist;
   foreach (ind, list)
      oldlist << model->data (ind, Desktopmodel::Role_position).toPoint ();

   QListView::dropEvent (event);    // this will move the positions

   foreach (ind, list)
      plist << rectForIndex (ind).topLeft ();

   // if no drop target, this is a move, so update the model with the new positions
   _modelconv->listToSource (model, list);
   _modelconv->indexToSource (model, dest);
   if (dest == QModelIndex ())
      dmodel->move (list, rootIndexSource (), oldlist, plist);
   else
      // we need to stack the selected stacks on top of the destination one
      Mainwidget::singleton()->complain(dmodel->stackItems(dest, list,
                                                           &oldlist));
//       setPositions ();
   }


/** arrange items by given type (t_arrangeBy...) */

void Desktopview::arrangeBy (int type)
   {
   QModelIndex parent = rootIndex ();
   QAbstractItemModel *mod = model ();
   int count = mod->rowCount (parent);
   QModelIndexList list;
   QModelIndex ind;
   QList<QPoint> plist;

   // make a list of all items
   for (int i = 0; i < count; i++)
      {
      ind = mod->index (i, 0, parent);
      list << ind;
      plist << rectForIndex (ind).topLeft ();
      }
   Desktopmodel *dmodel = _modelconv->getDesktopmodel (mod);
   _modelconv->listToSource (mod, list);
   dmodel->arrangeBy (type, list, rootIndexSource (), plist);
   }


/** recalculate the sizes of all the items in this directory */

void Desktopview::resizeAll ()
   {
   Desktopmodel *dmodel = _modelconv->getDesktopmodel (model ());

   dmodel->resizeAll (rootIndexSource ());
   }


void Desktopview::resizeEvent (QResizeEvent *event)
   {
//    printf ("Desktopview::resizeEvent\n");
   QListView::resizeEvent (event);
//    QScrollBar *vert = verticalScrollBar ();
//    vert->setSingleStep (30);
   }

void Desktopview::keyReleaseEvent(QKeyEvent *event)
{
   QListView::keyReleaseEvent(event);

   if (event->key() == Qt::Key_Escape)
      emit escapePressed();
}

#define AUTOSCROLL_PERIOD 100

void Desktopview::checkAutoscroll (QPoint pos)
   {
   // enable autoscroll
   if (!_auto_scrolling)
      {
      _timer_id = startTimer (AUTOSCROLL_PERIOD);
      _auto_scrolling = true;
//       printf ("** created timer %d\n", _timer_id);
      }
   _mouse_pos = pos;
   }


void Desktopview::mouseMoveEvent (QMouseEvent *event)
   {
#if QT_VERSION >= 0x060000
   checkAutoscroll (event->position().toPoint());
#else
   checkAutoscroll (event->pos());
#endif
   QListView::mouseMoveEvent (event);
   }


void Desktopview::timerEvent (QTimerEvent *event)
   {
   if (event->timerId () != _timer_id)
      {
      QListView::timerEvent (event);
      return;
      }

//    printf ("timer event %d\n", event->timerId ());

   // if no buttons down, then we have finished
   if (!_auto_scrolling || !qApp->mouseButtons ())
      {
      _auto_scrolling = false;
      killTimer (_timer_id);
      _timer_id = -1;
      }

   QPoint pos = _mouse_pos; //event->pos ();

//    printf ("rect: %d, %d - %d, %d: pos %d, %d\n", r.left (), r.top (),
//       r.width (), r.height (), pos.x (), pos.y ());
#define AUTOSCROLL_MARGIN 64

   QRect normal = rect ().adjusted (AUTOSCROLL_MARGIN, AUTOSCROLL_MARGIN,
         -AUTOSCROLL_MARGIN, -AUTOSCROLL_MARGIN);

//    printf ("   - normal: %d, %d - %d, %d: pos %d, %d\n", normal.left (), normal.top (),
//       normal.width (), normal.height (), pos.x (), pos.y ());

   QPoint scroll;

   // if we are outside the 'normal' region, we are autoscrolling
   if (!normal.contains (pos))
      {
      // work out how much we are out by
      if (pos.x () > normal.right ())
         scroll.setX (pos.x () - normal.right ());
      if (pos.y () > normal.bottom ())
         scroll.setY (pos.y () - normal.bottom ());
      if (pos.x () < normal.left ())
         scroll.setX (pos.x () - normal.left ());
      if (pos.y () < normal.top ())
         scroll.setY (pos.y () - normal.top ());
//       printf ("autoscroll %d, %d\n", scroll.x (), scroll.y ());

      QScrollBar *hs = horizontalScrollBar ();
      QScrollBar *vs = verticalScrollBar ();
      if (scroll.x ())
         hs->setValue (hs->value () + scroll.x ());
      if (scroll.y ())
         vs->setValue (vs->value () + scroll.y ());
      }
   }


void Desktopview::dragMoveEvent (QDragMoveEvent *event)
   {
   // files from another program can go anywhere in the folder
   if (!event->source ())
      {
      if (filesToAdd (event).isEmpty ())
         {
         event->ignore ();
         return;
         }

      // show which stack would take them as pages, if one would
#if QT_VERSION >= 0x060000
      QModelIndex over = indexAt (event->position ().toPoint ());
#else
      QModelIndex over = indexAt (event->pos ());
#endif
      Desktopmodel *dmodel = _modelconv->getDesktopmodel (model ());
      QModelIndex dest = over;

      _modelconv->indexToSource (model (), dest);
      if (!dmodel->canStackOnto (dest))
         dest = QModelIndex ();
      dmodel->setDropTarget (dest);
      if (dest.isValid ())
         update (over);
      event->setDropAction (Qt::CopyAction);
      event->accept ();
      return;
      }

   QListView::dragMoveEvent (event);
   QAbstractItemModel *model = this->model ();

#if QT_VERSION >= 0x060000
   QPoint pos = event->position().toPoint();
#else
   QPoint pos = event->pos();
#endif
   QModelIndex dest = indexAt (pos);
   QModelIndexList list = selectedIndexes ();

   // drop target cannot be a source item
   if (list.contains (dest))
//    for (int i = 0; i < list.size (); i++)
//       if (dest == list [i])
      dest = QModelIndex ();

//    QWidget *vp = viewport ();

   /* tell the model that this is the destination item - the model
      will draw this item differently to indicate this */
   Desktopmodel *dmodel = _modelconv->getDesktopmodel (model);
   QModelIndex sdest = dest;
   _modelconv->indexToSource (model, sdest);
   dmodel->setDropTarget (sdest);
   if (dest != QModelIndex ())
      {
//       QCursor cursor (Qt::UpArrowCursor);

//      qApp->setOverrideCursor (cursor);
//       setDragCursor ();
      // update the view to show the destination item highlighted
      update (dest);
      }

#if QT_VERSION >= 0x060000
   checkAutoscroll (event->position().toPoint());
#else
   checkAutoscroll (event->pos());
#endif
   }


void Desktopview::contextMenuEvent (QContextMenuEvent *e)
   {
   QPoint pos = QPoint (e->x (), e->y ());

   QModelIndex index = indexAt (pos);
   emit popupMenu (index);
   }


void Desktopview::updateGeometries (void)
   {
   static int level = 0;
   QSize size;

   // should allow a margin here after the last item in the view
//    printf ("enter Desktopview::updateGeometries %d\n", level);

   // this call caused recursion back to here when we stack 4 items onto one
//    if (!level)
//       {
//       level++;
//       }
//    else
//       level++;
   if (level)
      return;
   level++;

   if (_position_items)
      {
      size = setPositions ();
   //    qDebug () << "total size" << size;
   
      QScrollBar *vs = verticalScrollBar ();
      QScrollBar *hs = horizontalScrollBar ();
   
      int value = vs->value ();
   
      vs->setSingleStep (30);
      hs->setSingleStep (30);
   
      vs->setMaximum (size.height ());
      vs->setMinimum (0);
      vs->setPageStep (viewport()->height ());
      vs->setValue (value);
   
      int width = viewport()->width ();
   //    qDebug () << "horiz: width" << width << "size" << size;
      hs->setMaximum (size.width () + 100 /*margin*/ - width);
      hs->setMinimum (0);
      hs->setPageStep (width);
   //    printf ("size %d, %d, vp %d, %d: %d\n", size.width (), size.height (),
   //          r.right (), r.bottom () + vs->value (), r.height ());
      }
   else
      // let the base class do it
      QListView::updateGeometries ();

   level--;
//    printf ("exit Desktopview::updateGeometries %d\n", level);
   }


void Desktopview::slotScrollTo (const QModelIndex &index)
   {
   scrollTo (index);
   }


void Desktopview::scrollToLast (void)
   {
   int bottomy = 0;
   QModelIndex bottom, parent;

   parent = rootIndex ();

   /* find the position of the bottom of the bottom-most item */
//    printf ("rows %d\n", model ()->rowCount ());
   for (int i = 0; i < model ()->rowCount (parent); i++)
      {
      // get index
      QModelIndex ind = model ()->index (i, 0, parent);

      // find out delegate and ask its size
      QStyleOptionViewItem opt;
#if QT_VERSION >= 0x060000
      QAbstractItemDelegate *del = itemDelegateForIndex(ind);
#else
      QAbstractItemDelegate *del = itemDelegate(ind);
#endif
      QSize size = del->sizeHint (opt, ind);

      // finally get the item's position
      QPoint p = model ()->data (ind, Desktopmodel::Role_position).toPoint ();
      //qDebug () << "scrollToLast" << p.y () << size.height () << "cf" << all.bottom ();

      // if the bottom of this item is below our current max, update it
      if (p.y () + size.height () > bottomy)
         {
         bottomy = p.y () + size.height ();
         bottom = ind;
         }
      }

   /* scroll so that the bottom of the last item is 200 pixels above the
      bottom of the window */
   QScrollBar *vs = verticalScrollBar ();
   QRect r = rect ();
   int value = bottomy - r.height () + 200;
   //qDebug () << "scrollToLast" << "bottom" << bottomy
   //      << "height" << r.height ()
   //      << "result" << value;

   /* the scroll bar maximum may not have been set yet, so manually fix it here */
   if (value > vs->maximum ())
      vs->setMaximum (value);
   //if (value >= 0)
   vs->setValue (value > 0 ? value : 0);

   // qDebug () << "scroll bars" << horizontalScrollBar ()->value () << verticalScrollBar ()->value ();
//   scrollTo (bottom);
   }


void Desktopview::setContextIndex (QModelIndex index)
   {
   _context_index = index;
   }


void Desktopview::setSelectionRange (int row, int count)
   {
   QItemSelectionModel *sel = selectionModel ();
   QAbstractItemModel *mod = model ();

   sel->select (QItemSelection (mod->index (row, 0, rootIndex ()),
      mod->index (row + count - 1, 0, rootIndex ())),
      QItemSelectionModel::Clear | QItemSelectionModel::Select);

   /* the arrow keys move from the current item, which would otherwise
      stay where it was, away from what is now selected */
   sel->setCurrentIndex (mod->index (row, 0, rootIndex ()),
                         QItemSelectionModel::NoUpdate);
   }


void Desktopview::addSelectionRange (int row, int count)
   {
   QItemSelectionModel *sel = selectionModel ();
   QAbstractItemModel *mod = model ();

   sel->select (QItemSelection (mod->index (row, 0, rootIndex ()),
      mod->index (row + count - 1, 0, rootIndex ())),
      QItemSelectionModel::Select);
   }


QModelIndex Desktopview::getSelectedItem (bool sourceModel)
   {
   QModelIndexList list = getSelectedList (false, sourceModel);

   return list.size () ? list [0] : QModelIndex ();
   }


QModelIndexList Desktopview::getSelectedList (bool multiple, bool sourceModel)
   {
   QModelIndexList list;

   /* if this is a single-item operation, and we have a context item,
      return just that item */
   if (!multiple && _context_index != QModelIndex ())
      {
      list << _context_index;
      if (sourceModel)
         _modelconv->listToSource (model (), list);
      return list;
      }

   /* otherwise return all the selected items, sorted by row. We must sort
      by row so that functions which use this list to delete can work
      their way backwards through the list and avoid having the row numbers
      change under their feet. Note if !multiple then we return only the
      first */
   else
      {
      list = selectedIndexes ();
      if (!list.size ())
         return list;

      // if only a single item is required, return it
      if (!multiple)
         {
         QModelIndex index = list [0];

         if (sourceModel)
            _modelconv->indexToSource (model (), index);
         list.clear ();
         list << index;
         return list;
         }
//      QModelIndex parent = list [0].parent ();

//       static_cast<Desktopmodel *> (model ())->sortByPosition (list);
      Desktopmodel *dmodel = _modelconv->getDesktopmodel (model ());
      _modelconv->listToSource (model (), list);
      dmodel->sortByPosition (list);
      if (!sourceModel)
         _modelconv->listToProxy (dmodel, list);
      return list;
      }
   }


int Desktopview::getSelectionSummary (void)
   {
   QModelIndexList list = getSelectedList ();
   QModelIndex ind = getSelectedItem ();

   _sel_summary = SEL_none;
   if (list.size () > 1)
      _sel_summary |= SEL_more_than_one;

   if (list.size () > 0)
      _sel_summary |= SEL_at_least_one;

   if (ind.isValid ())
      {
      int pagecount = ind.model ()->data (ind, Desktopmodel::Role_pagecount).toInt ();

      if (pagecount > 1)
         _sel_summary |= SEL_one_multipage;
      }

   foreach (ind, list)
      {
      int pagecount = ind.model ()->data (ind, Desktopmodel::Role_pagecount).toInt ();

      if (pagecount > 1)
         {
         _sel_summary |= SEL_at_least_one_multipage;
         break;
         }
      }

   return _sel_summary;
   }


bool Desktopview::isSelection (enum e_sel sel)
   {
   return _sel_summary & sel ? true : false;
   }


void Desktopview::renameStack (const QModelIndex &index,
                               const QString &suggestion)
   {
   Desktopdelegate *del = (Desktopdelegate *)itemDelegate ();

   setCurrentIndex (index);
   del->setEditPageHint (false);
   del->setEditSuggestion (suggestion);
   edit (index);
   }


void Desktopview::renamePage (const QModelIndex &index)
   {
   Desktopdelegate *del = (Desktopdelegate *)itemDelegate ();

   setCurrentIndex (index);
   del->setEditPageHint (true);
   edit (index);
   }


void Desktopview::mousePressEvent (QMouseEvent *event)
   {
   QModelIndex index = indexAt (event->pos ());

   // if the user clicks in space, deselect everything
   if (!index.isValid () && !event->modifiers ())
      selectionModel ()->clear ();
   _pressing = event->button () == Qt::LeftButton;
   _heldPreview = false;
   _press_pos = event->pos () + QPoint (horizontalOffset (), verticalOffset ());
   QListView::mousePressEvent (event);
   }


void Desktopview::keyPressEvent (QKeyEvent *event)
   {
   /* the arrow keys count as keypad keys on some systems, which says
      nothing about what else is held */
   Qt::KeyboardModifiers held = event->modifiers () & ~Qt::KeypadModifier;
   QModelIndex was = currentIndex ();
   bool moves = false;
   QPoint step;

   switch (event->key ())
      {
      case Qt::Key_Left :  step = QPoint (-nudge_step, 0); break;
      case Qt::Key_Right : step = QPoint (nudge_step, 0); break;
      case Qt::Key_Up :    step = QPoint (0, -nudge_step); break;
      case Qt::Key_Down :  step = QPoint (0, nudge_step); break;
      case Qt::Key_Home :
      case Qt::Key_End :
      case Qt::Key_PageUp :
      case Qt::Key_PageDown : moves = true; break;
      default : break;
      }
   if (held == Qt::AltModifier && !step.isNull ())
      {
      // a stack moved by a little, which is hard to do with the mouse
      if (moveSelectedBy (step, true))
         {
         QModelIndexList list = selectedIndexes ();

         if (list.contains (was))
            scrollTo (was);
         else if (!list.isEmpty ())
            scrollTo (list.first ());
         }
      event->accept ();
      return;
      }
   QListView::keyPressEvent (event);

   /* the list view does not follow the current stack, since its own
      scrolling is turned off. Bring the stack into view even when it is
      the last one that way, as it may have been scrolled out of sight */
   if (moves || !step.isNull () || currentIndex () != was)
      scrollTo (currentIndex ());
   }


bool Desktopview::moveSelectedBy (const QPoint &delta, bool nudge)
   {
   QAbstractItemModel *model = this->model ();
   QModelIndexList list = getSelectedList (true);
   QList<QPoint> oldlist, plist;
   bool moved = false;

   if (!model || list.isEmpty () || delta.isNull ())
      return false;
   for (const QModelIndex &ind : list)
      {
      QPoint old = model->data (ind, Desktopmodel::Role_position).toPoint ();
      QPoint pos = rectForIndex (ind).topLeft () + delta;

      // a stack off the top or the left of the desk cannot be reached
      pos = QPoint (qMax (0, pos.x ()), qMax (0, pos.y ()));
      oldlist << old;
      plist << pos;
      moved |= pos != old;
      }
   if (!moved)
      return false;

   Desktopmodel *dmodel = _modelconv->getDesktopmodel (model);

   _modelconv->listToSource (model, list);
   dmodel->move (list, rootIndexSource (), oldlist, plist, nudge);
   return true;
   }


Qt::DropAction Desktopview::dropOnDesk (const QPoint &pos)
   {
   QModelIndex dest = indexAt (pos);

   /* A drag which ends on the desk, or over one of the stacks dragged
      (a short move), moves the stacks dragged. The list view moves nothing
      if the pointer is anywhere in a stack's area, even in the empty space
      beside its thumbnail, or over a stack being dragged, since it takes
      that stack for the one dropped on. So move the stacks here, by as far
      as the pointer has come */
   if (dest.isValid () && !getSelectedList (true).contains (dest))
      return Qt::IgnoreAction;

   moveDraggedTo (pos);
   stopAutoScroll ();
   setState (NoState);
   viewport ()->update ();

   /* the stacks have been moved here. Had the drag ended as a move, the
      list view would take them to have gone somewhere else and remove
      them from the folder shown, although they are still in it. So it
      ends as a copy, as it does when the list view moves them itself */
   return Qt::CopyAction;
   }


bool Desktopview::moveDraggedTo (const QPoint &pos)
   {
   QPoint end = pos + QPoint (horizontalOffset (), verticalOffset ());

   return moveSelectedBy (end - _press_pos);
   }


void Desktopview::setSelection (const QRect &rect,
      QItemSelectionModel::SelectionFlags command)
   {
   // a single click, and dragging out a box, work as they are
   if (!model () || state () == DragSelectingState
       || (rect.width () == 1 && rect.height () == 1))
      {
      QListView::setSelection (rect, command);
      return;
      }

   /* the box runs from the middle of the stack picked before to the
      click, or to the middle of another stack when a key moves there */
   int count = model ()->rowCount (rootIndex ());
   QModelIndex from, to = indexAt (rect.bottomRight ());
   QList<QPair<QPoint, QModelIndex>> items;

   for (int i = 0; i < count; i++)
      {
      QModelIndex ind = model ()->index (i, 0, rootIndex ());
      QPoint middle = visualRect (ind).center ();

      if (middle == rect.topLeft ())
         from = ind;
      if (!to.isValid () && middle == rect.bottomRight ())
         to = ind;
      items << qMakePair (ind.data (Desktopmodel::Role_position).toPoint (),
                          ind);
      }
   if (!from.isValid () || !to.isValid ())
      {
      QListView::setSelection (rect, command);
      return;
      }

   // take the two stacks and all those between them, in the desk's order
   std::stable_sort (items.begin (), items.end (),
              [] (const QPair<QPoint, QModelIndex> &a,
                  const QPair<QPoint, QModelIndex> &b) {
      return Desktopmodel::positionBefore (a.first, b.first);
   });

   QItemSelection selection;
   bool inside = false;

   for (const auto &item : items)
      {
      bool end = item.second == from || item.second == to;

      if (inside || end)
         selection.select (item.second, item.second);
      if (end && from != to)
         inside = !inside;
      }
   selectionModel ()->select (selection, command);
   }


void Desktopview::mouseReleaseEvent (QMouseEvent *event)
   {
   QListView::mouseReleaseEvent (event);
   _pressing = false;
   showHeldPreview ();
   }


void Desktopview::startDrag (Qt::DropActions supportedActions)
   {
   // the button's release goes to the drag, so the press is over
   _pressing = false;
   QListView::startDrag (supportedActions);

   // dropped anywhere but among the pages shown, the stack is shown now
   showHeldPreview ();
   }



void Desktopview::setFind (const QString &text)
   {
   if (text == _find)
      return;
   _find = text;
   viewport ()->update ();
   }


bool Desktopview::isFound (const QModelIndex &index) const
   {
   return !_find.isEmpty () && index.isValid ()
      && index.data (Qt::DisplayRole).toString ().contains (_find,
                                                    Qt::CaseInsensitive);
   }


QModelIndexList Desktopview::inOrder () const
   {
   QModelIndexList list;

   if (!model ())
      return list;

   QModelIndex root = rootIndex ();
   QList<QPair<QRect, QModelIndex>> items;

   for (int row = 0; row < model ()->rowCount (root); row++)
      {
      QModelIndex ind = model ()->index (row, 0, root);

      if (!isIndexHidden (ind))
         items << qMakePair (rectForIndex (ind), ind);
      }

   /* stacks are put where the user likes, so a row is those whose tops are
      within half a stack's height of each other */
   std::sort (items.begin (), items.end (),
              [] (const QPair<QRect, QModelIndex> &a,
                  const QPair<QRect, QModelIndex> &b) {
      int slack = qMin (a.first.height (), b.first.height ()) / 2;

      if (qAbs (a.first.top () - b.first.top ()) > slack)
         return a.first.top () < b.first.top ();
      if (a.first.left () != b.first.left ())
         return a.first.left () < b.first.left ();
      return a.second.row () < b.second.row ();
   });
   for (const auto &item : items)
      list << item.second;
   return list;
   }


QModelIndexList Desktopview::found () const
   {
   QModelIndexList list;

   if (_find.isEmpty ())
      return list;
   for (const QModelIndex &ind : inOrder ())
      if (isFound (ind))
         list << ind;
   return list;
   }


QModelIndex Desktopview::moveCursor (CursorAction action,
                                     Qt::KeyboardModifiers modifiers)
   {
   QModelIndex current = currentIndex ();

   if ((action != MoveLeft && action != MoveRight) || !model ()
       || !current.isValid ())
      return QListView::moveCursor (action, modifiers);

   // the stacks shown, by rows down the desk and then across
   QModelIndex root = rootIndex ();
   QList<QPair<QRect, QModelIndex>> items;

   for (int row = 0; row < model ()->rowCount (root); row++)
      {
      QModelIndex ind = model ()->index (row, 0, root);

      if (!isIndexHidden (ind))
         items << qMakePair (rectForIndex (ind), ind);
      }
   std::sort (items.begin (), items.end (),
              [] (const QPair<QRect, QModelIndex> &a,
                  const QPair<QRect, QModelIndex> &b) {
      return a.first.top () != b.first.top () ? a.first.top () < b.first.top ()
                                              : a.first.left () < b.first.left ();
   });

   int at = -1;

   for (int i = 0; i < items.size (); i++)
      if (items [i].second == current)
         at = i;
   if (at == -1)
      return QListView::moveCursor (action, modifiers);

   // the nearest which is beside it, on the same row
   QRect from = items [at].first;
   int best = -1;
   int bestDist = 0;

   for (int i = 0; i < items.size (); i++)
      {
      QRect r = items [i].first;
      int dist = r.center ().x () - from.center ().x ();

      if (action == MoveLeft)
         dist = -dist;
      if (i == at || dist <= 0 || r.bottom () < from.top ()
          || r.top () > from.bottom ())
         continue;
      if (best == -1 || dist < bestDist)
         {
         best = i;
         bestDist = dist;
         }
      }
   if (best != -1)
      return items [best].second;

   // at the end of a row, on to the next, or back to the one before
   int next = action == MoveRight ? at + 1 : at - 1;

   return next >= 0 && next < items.size () ? items [next].second : current;
   }
