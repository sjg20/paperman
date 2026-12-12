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
   File:       pageview.h
   Started:    5/6/09

   This file implements the view for pages within a stack. It supports
   viewing multiple pages and allows reordering and other functions.

   The model is in pagemodel.
*/

#include <QListView>
#include <QTimer>

class Pageview : public QListView
   {
   Q_OBJECT

public:
   Pageview (QWidget *parent = 0);
   ~Pageview ();

   /** handle a wheel event in the viewer. We use this to zoom in and out

      \param e    wheel event */
   void wheelEvent (QWheelEvent *e) override;

   /** set the nominal scale factor for the view

      \param scale_down    new scale factor (1/n) */
   void setScale (int scale_down);

   /** select a page and scroll to it

      \param ind     index of page to select / scroll to */
   void selectPage (QModelIndex ind);

   /** sets whether dragging of items is allowed, or just selection

      \param allow      allow dragging of items to change order */
   void allowMove (bool allow);

   //! true if pages can be moved, by dragging them or with the keys
   bool moveAllowed (void) const { return _moveAllowed; }

   /** gets the options used in a view */
   const QStyleOptionViewItem getViewOptions (void) {
#if QT_VERSION >= 0x060000
      QStyleOptionViewItem opt;
      initViewItemOption(&opt);
      return opt;
#else
      return viewOptions();
#endif
   }

   /** scroll down to the maximum amount

      \param ifAtEnd    if true, then this function will do nothing if the
                        viewer is marked as having been moved away from the
                        end by the user */
   void scrollToEnd (bool ifAtEnd = false);

   /** scroll so a particular row is shown at the bottom of the view,
       used to follow a scan by its completed pages

      \param row        the row to bring into view
      \param ifAtEnd    if true, do nothing when the user has scrolled
                        away from the end */
   void scrollToRow (int row, bool ifAtEnd = false);

   /** Follow the end of the view as rows are added and the layout
       changes, as when a scan is being shown. The user scrolling away
       from the end suspends it until they scroll back to the end */
   void setFollowEnd (bool follow)
      { _follow = follow; _autoscroll = true; }
   bool followingEnd (void) const { return _follow && _autoscroll; }

public slots:
   void slotPagePartChanged (const QModelIndex &index, const QImage &image, int scaled_linenum);

   /** where pages dropped at @p pos go: the row of the page they go
       before, or the number of rows to go after the last */
   int dropRow (const QPoint &pos) const;

   /** the marker showing where pages dropped at @p pos go: a line across
       the gap between two pages, or at the end of the pages */
   QLine dropLine (const QPoint &pos) const;

   /** the image shown while dragging pages: a small copy of one page, with
       how many there are when there are several

      \param index  the page to show
      \param count  how many pages are being dragged
      \returns the image */
   QPixmap dragPixmap (const QModelIndex &index, int count) const;

protected:
   void scrollContentsBy (int dx, int dy) override;

   /** Ctrl with an arrow key moves the selected pages one place earlier
       or later, as dragging them does (see pagesMoved()) */
   void keyPressEvent (QKeyEvent *event) override;

   /* a drag which starts on a page's image moves pages; one which starts
      anywhere else, such as its caption, sweeps out a selection */
   void mousePressEvent (QMouseEvent *event) override;

   /* pages dragged within the view are moved, which the view leaves to
      whoever follows pagesMoved(), rather than moving them itself. Stacks
      dragged from the stack view, and files from another program, are
      taken too: see stacksDropped() and filesDropped() */
   void dragEnterEvent (QDragEnterEvent *event) override;
   void dragMoveEvent (QDragMoveEvent *event) override;
   void dropEvent (QDropEvent *event) override;

   /* the view would drag an image of all the pages selected, laid out as
      they are, which can fill the screen */
   void startDrag (Qt::DropActions supportedActions) override;

   void dragLeaveEvent (QDragLeaveEvent *event) override;

   //! draws the pages, then the marker of where a drop goes
   void paintEvent (QPaintEvent *event) override;

   //! update the view size based on the items within it
   void updateGeometries (void) override;

protected slots:
   void currentChanged (const QModelIndex &index,
                        const QModelIndex &previous) override;

signals:
   void signalNewScale (int new_scale);

   void showInfo (const QModelIndex &index);

   /** stacks have been dragged from the stack view and dropped among the
       pages, to become pages here

      \param names  the filename of each stack
      \param dest   the row of the page they go before, or the number of
                    rows to go last */
   void stacksDropped (const QStringList &names, int dest);

   /** files have been dragged from another program and dropped among the
       pages, to become pages here

      \param paths  the path of each file, each of a type which can be a
                    stack
      \param dest   the row of the page they go before, or the number of
                    rows to go last */
   void filesDropped (const QStringList &paths, int dest);

   /** the user has moved some pages, by dragging them or with the keys

      \param rows  the rows of the pages moved, in order
      \param dest  the row of the page they go before, as the rows are
                   before the move, or the number of rows to go last */
   void pagesMoved (const QList<int> &rows, int dest);

public:
   void setModel (QAbstractItemModel *model) override;

private slots:
   /** re-lay-out after page pixmaps load, so cells fit their pages */
   void slotRelayout ();

   /** the user has moved the scrollbar (by any means): decide whether to
       keep following the end of the view */
   void slotUserScrolled ();

   /** the scrollable range has changed (rows added, cells re-measured,
       view resized): if following the end, stay there */
   void slotRangeChanged (int min, int max);

private:
   /** check a drag for what it holds which can become pages here

      \param event   the drag
      \param stacks  if not NULL, returns the filenames of the stacks held,
                     when it is from the stack view
      \param files   if not NULL, returns the paths of the files held which
                     can be stacks, when it is from another program
      \returns true if it holds either, and pages can be moved now */
   bool droppedFromOutside (const QDropEvent *event,
                            QStringList *stacks = nullptr,
                            QStringList *files = nullptr) const;

   QTimer _relayoutTimer;  //!< coalesces re-layouts after pixmap updates
   int _scale_down;     //!< scale factor to use (1/n)
   bool _follow;        //!< true to follow the end of the view (a scan is shown)
   bool _moveAllowed = false;  //!< see moveAllowed()
   QLine _dropLine;     //!< the marker of where a drop goes, if any

   //! true if the pages are in a single column, as in a narrow list
   bool pagesInColumn (void) const;

   //! show the marker at @p line, or take it away if that is null
   void setDropLine (const QLine &line);
   bool _autoscroll;    //!< true if the user has not scrolled away from the end
   bool _ignore_scroll; //!< true to ignore any scrolls (they are machine-generated)
   };

