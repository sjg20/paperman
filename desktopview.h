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


#ifndef __desktopview
#define __desktopview


#include <QListView>
// #include <QTreeView>
#include "measure.h"

class Desktopmodelconv;
class Measure;

/**
 * @brief Provide a view of paper stacks
 *
 * This shows paper stacks in a scrolling view where each stack has its own
 * position. It uses Desktopmodel to provide the underlying model.
 *
 * The stacks normally come from a single directory, but when doing
 * a global locate they can be from multiple directories. See
 * Desktopwidget::matchUpdate for that.
 *
 * The user can move things around, combine and split stacks, etc.
 */
class Desktopview : public QListView
   {
   Q_OBJECT

public:
   Desktopview (QWidget *parent = 0);
   ~Desktopview ();

   // a set of flags to describe what is currently selected
   enum e_sel
      {
      SEL_none          = 0,
      SEL_more_than_one = 1,  // more than one stack
      SEL_at_least_one  = 2,  // one or more stacks
      SEL_one_multipage = 4,  // a single stack with >1 pages
      SEL_at_least_one_multipage = 8   // at least one stack with >1 pages
      };

   //! indcate that we don't want to actively set the position of each item
   void setFreeForm (void);

   /** returns a list of the selected items in the view. The list is
       in order of index row

      \param multiple   if true, then just returns the current selection
                        if false, returns the context item, or (if there
                        is none) the first item from the selection

      \param sourceModel  true to return indexes from the source model
                          rather than the proxy */
   QModelIndexList getSelectedList (bool multiple = true, bool sourceModel = false);

   /** convenience function */
   QModelIndexList getSelectedListSource (bool multiple = true)
      { return getSelectedList (multiple, true); }

   /** set the text which stacks are being found by. The stacks whose
       names have it in, whatever its case, are picked out where they are,
       and the rest are drawn faintly; none is hidden

      \param text  the text, or empty to find nothing and draw all as usual */
   void setFind (const QString &text);

   //! the text which stacks are being found by, empty if none
   QString find () const { return _find; }

   //! true if a stack's name has the text being found in it
   bool isFound (const QModelIndex &index) const;

   //! every stack shown, in the order they are read: across the desk,
   //! then down
   QModelIndexList inOrder () const;

   //! the stacks found, in that order; none when nothing is being found
   QModelIndexList found () const;

   //! true while a name is being typed in for a stack or a page
   bool editing () const { return state () == EditingState; }

   /** move the stacks selected across the desk, as one step which can be
       undone. No stack is moved off the top or the left of the desk

      \param delta  how far to move each, in pixels
      \param nudge  true for a small move with the keys: a run of these is
                    undone together
      \returns true if any stack moved */
   bool moveSelectedBy (const QPoint &delta, bool nudge = false);

   //! how far Alt with an arrow key moves the stacks selected, in pixels
   static constexpr int nudge_step = 10;

   /** finish a drag of the stacks selected which ends at a point on the
       desk: they move by as far as the pointer has come since the button
       went down

      \param pos  where the drag ends, in the view
      \returns true if any stack moved */
   bool moveDraggedTo (const QPoint &pos);

   /** finish a drag of stacks within the folder which ends on the desk,
       or over one of the stacks dragged: move them, and say how the drag
       is to end

      \param pos  where the drag ends, in the view
      \returns the action to end the drag with, or Qt::IgnoreAction if the
               drag ends on another stack, which takes the ones dragged.
               It is never a move, since the list view removes from the
               folder what a drag moved */
   Qt::DropAction dropOnDesk (const QPoint &pos);

   /** returns the currently selected item, or the first selected if there
       is more than one */
   QModelIndex getSelectedItem (bool sourceModel = false);

   /** \returns summary information about the current selection (enum e_sel) */
   int getSelectionSummary (void);

   /** \returns true if the given attribute is set in the selection summary */
   bool isSelection (enum e_sel sel);

   /** record the index on which the context menu was opened */
   void setContextIndex (QModelIndex index);

   /** clears the current selection and selects the given range, the
       first of which becomes the current item, from which the keys move

      \param row     first row to select
      \param count   number of rows to select */
   void setSelectionRange (int row, int count);

   /** forget the stack pressed, which was to be shown once its drag was
       over: it has gone into the stack shown, which stays shown */
   void cancelHeldPreview (void);

   /** adds the given range to the current selection

      \param row     first row to select
      \param count   number of rows to select */
   void addSelectionRange (int row, int count);

   /** returns the viewer root index translated to the source model */
   QModelIndex rootIndexSource (void);

   /** allow the user to edit a stack name

      \param index       the stack
      \param suggestion  name to start the edit with, or empty for the
                         name the stack has */
   void renameStack (const QModelIndex &index,
                     const QString &suggestion = QString ());

   /** allow the user to edit the name of the current page of the current stack */
   void renamePage (const QModelIndex &index);

   /** returns the index at the given position */
   QModelIndex indexAt (const QPoint &point) const override;

   /** arrange all items in the directory by the given sort order */
   void arrangeBy (int type);

   /** resize all items in the directory by scanning their required true size */
   void resizeAll (void);

   /** sets the model converter to use when needed for accessing the
       source model (as opposed to any proxy which might be in the way

      \param modelconv  new model converter to use */
   void setModelConv (Desktopmodelconv *modelconv);

   // Get the current measurer
   Measure *getMeasure();

signals:
   void pressed (QModelIndex &);

   /** register the current index for a context menu (0 for none) */
   void popupMenu (QModelIndex &index);

   void newContents (QString str);

   /** emitted when there are no pages selected */
   void pageLost (void);

   /** indicate that an item should be previewed

      \param index      item clicked
      \param which      which part of it was clicked
      \param now        true to preview now (else waits for user to finish clicking) */
   void itemPreview (const QModelIndex &index, int which, bool now);

   //! Indicates that the Escape key was pressed
   void escapePressed();

   //! Indicates that a new selection has been made
   void newSelection();

   //! Indicates that another folder is shown, by setRootIndex()
   void rootChanged();

public slots:
   /** Show another folder, leaving nothing selected or current. Otherwise
       the stack picked in the last folder stays selected though it is no
       longer shown, and actions on the selection would reach it */
   void setRootIndex (const QModelIndex &index) override;

   /** set up the position of each item

      \returns the maximum extent of the item positions (i.e. max x and max y) */
   QSize setPositions (void);

   //! ensure that the last item is visible
   void scrollToLast (void);

   void dataChanged (const QModelIndex & topLeft, const QModelIndex & bottomRight,
                     const QVector<int> &roles = QVector<int> ()) override;

   void rowsInserted (const QModelIndex & parent, int start, int end) override;

   void slotIndexesMoved (const QModelIndexList & indexes);

   /** the model has been changed in some way - we reposition items */
   void slotModelChanged ();

   /** scroll to the given index */
   void slotScrollTo (const QModelIndex &index);

protected:
   /** Move left or right to the stack beside this one on the desk, rather
       than to the one before or after it in the model, which QListView
       does, though the two need not be in that order */
   QModelIndex moveCursor (CursorAction action,
                           Qt::KeyboardModifiers modifiers) override;

   /** Take focus without making a stack current. QAbstractItemView makes
       the first item current on its first focus, unless that comes from
       the mouse, and a current stack is shown as if it were clicked, so
       focus coming back from another window would pick one */
   void focusInEvent (QFocusEvent *event) override;

   /** handle a drop event - this saves the new position of items into
       the model, or adds files dropped from another program */
   void dropEvent (QDropEvent* event) override;

   //! accept files dragged in from another program, if any can be added
   void dragEnterEvent (QDragEnterEvent *event) override;

   //! stop showing a stack as the one a drag would go into
   void dragLeaveEvent (QDragLeaveEvent *event) override;

   /** find the files which a drag from another program would add

      \param event   the drag or drop
      \returns the files of it which can be added to the folder shown as
               stacks; none if the drag is from within this program, or
               the view is not showing a folder */
   QStringList filesToAdd (const QDropEvent *event);

//    void wheelEvent (QWheelEvent *e);

   //! handle resizing the view (we adjust the scroll steps)
   void resizeEvent (QResizeEvent *event) override;

   /** handle moving the mouse when dragging (we change the cursor
       and autoscroll) */
   void dragMoveEvent (QDragMoveEvent *event) override;

   //! handle moving the mount when tracking (we autoscroll)
   void mouseMoveEvent (QMouseEvent *event) override;

   //! handle a mouse press event
   void mousePressEvent (QMouseEvent * event) override;

   /* A shift-click picks the stack picked before, the stack clicked and
      all those between them in the order of the desk, read like a page.
      QListView has the same idea but goes by the edges of the stacks'
      cells: stacks sit anywhere, and a long name makes a stack wider
      than the gap to the next, so that picks a neighbour on the wrong
      side */
   void setSelection (const QRect &rect,
                      QItemSelectionModel::SelectionFlags command) override;

   //! open a context menu
   void contextMenuEvent (QContextMenuEvent *e) override;

   //! update the view size based on the items within it
   void updateGeometries (void) override;

   //! handle a timer event (used for autoscrolling)
   void timerEvent (QTimerEvent *event) override;

   //! handle a keypress event
   void keyReleaseEvent(QKeyEvent *event) override;

   /* a stack pressed is shown when the button comes up, or when a drag
      of it ends, so that it can be dragged into the pages of the stack
      shown until then */
   void mouseReleaseEvent (QMouseEvent *event) override;

   //! Alt with an arrow key nudges the stacks selected across the desk
   void keyPressEvent (QKeyEvent *event) override;
   void startDrag (Qt::DropActions supportedActions) override;

protected slots:
   void currentChanged (const QModelIndex &current,
                        const QModelIndex &previous) override;

   void selectionChanged(const QItemSelection &sel,
                         const QItemSelection &desel) override;

private:
   void checkAutoscroll (QPoint pos);

   //! show the stack whose preview was held back while it was pressed
   void showHeldPreview (void);

private:
   /** the stack which the preview should show: the one with the keyboard
       focus if it is selected, or else the only one selected. Moving the
       focus alone, with Ctrl and an arrow key, leaves the preview with
       what is selected, since that is what anything done next works on

      \returns the stack, or an invalid index to leave the preview as it is */
   QModelIndex previewTarget () const;

   //! show a stack in the preview, and say so in the status bar
   void preview (const QModelIndex &index);

   //! the stack last shown in the preview by preview()
   QPersistentModelIndex _previewed;

   //! the stack which a change of selection has just shown, until the
   //! focus next moves
   QPersistentModelIndex _shown_by_selection;

   QString _find;               //!< the text stacks are being found by

   bool _pressing = false;      //!< true while the left button is down

   //! where on the desk the button last went down, which a drag starts from
   QPoint _press_pos;
   //! true if the current stack changed while pressed and is yet to be shown
   bool _heldPreview = false;
   QPersistentModelIndex _context_index;    //!< item that context menu was opened on
   int _timer_id;          //!< event timer
   bool _auto_scrolling;   //!< true if currently autoscrolling
   QPoint _mouse_pos;      //!< last mouse position
   Desktopmodelconv *_modelconv; //!< model conversion class
   int _sel_summary;   //!< last caculated selection summary
   bool _position_items;   //!< true to position items where we want them
   Measure *_measure;
   };


#endif

