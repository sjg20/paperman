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

#ifndef VIEWERPAGES_H
#define VIEWERPAGES_H

#include <QAbstractScrollArea>
#include <QPoint>
#include <QVector>

class Viewerdoc;

/** The pages of a file, one under another, to scroll through.

    The pages are shown to fit the width of the window, to fit a whole page
    in it, or at a size chosen, and may be turned. The places where text
    was found are marked */
class Viewerpages : public QAbstractScrollArea
   {
   Q_OBJECT

public:
   //! how the size of the pages is chosen
   enum e_fit
      {
      Fit_none,     //!< as chosen with setZoom()
      Fit_width,    //!< the widest page fills the width
      Fit_page,     //!< a whole page fits in the window
      };

   explicit Viewerpages (Viewerdoc *doc, QWidget *parent = nullptr);

   //! show the file which has been opened, from its first page
   void reset ();

   //! the page in the middle of the window, from 0
   int currentPage () const { return _current; }

   //! scroll to the top of a page
   void goToPage (int page);

   //! the size the pages are shown at: 1 is their real size
   double zoom () const;

   //! show the pages at a size, keeping the middle of the window where it is
   void setZoom (double zoom);

   //! show the pages larger, or smaller, by a step
   void zoomIn ();
   void zoomOut ();

   //! how the size of the pages is chosen
   e_fit fit () const { return _fit; }
   void setFit (e_fit fit);

   //! how far the pages are turned clockwise, in quarter turns, 0 to 3
   int rotation () const { return _rotation; }

   //! turn the pages clockwise by some quarter turns, or back if negative
   void rotate (int quarters);

   /** mark one of the places where text was found as the one being looked
       at, and scroll to it

      \param index  which, in Viewerdoc::hits(); -1 for none */
   void setCurrentHit (int index);

   //! the place being looked at, or -1
   int currentHit () const { return _current_hit; }

   //! where a page is, in the whole column of pages
   QRect pageRect (int page) const;

   //! where a place on a page is in the window, from a box on the page as
   //! fractions of its width and height
   QRect boxInView (int page, const QRectF &box) const;

   //! the pages which can be seen, from the first
   QList<int> visiblePages () const;

   //! the sizes which zoomIn() and zoomOut() step through
   static const QVector<double> &zoomSteps ();

signals:
   //! the page in the middle of the window has changed
   void currentPageChanged (int page);

   //! the size the pages are shown at has changed
   void zoomChanged ();

protected:
   void paintEvent (QPaintEvent *event) override;
   void resizeEvent (QResizeEvent *event) override;
   void scrollContentsBy (int dx, int dy) override;
   void keyPressEvent (QKeyEvent *event) override;
   void wheelEvent (QWheelEvent *event) override;
   void mousePressEvent (QMouseEvent *event) override;
   void mouseMoveEvent (QMouseEvent *event) override;
   void mouseReleaseEvent (QMouseEvent *event) override;

private slots:
   void pageRendered (int page, int kind);

private:
   //! pixels for each point of a page, at the zoom shown
   double scale () const { return _scale; }

   //! the scale which fits the pages to the window, for a fit
   double fitScale (e_fit fit) const;

   //! the size of a page as shown, turned, in points
   QSizeF turnedSize (int page) const;

   //! place the pages at the scale shown
   void layoutPages ();

   //! set the scale, keeping a point in the window over the same place
   void setScale (double scale, const QPoint &anchor);

   //! work out which page is current, and say if it has changed
   void updateCurrent ();

   //! where the window is over the column of pages
   QPoint offset () const;

   Viewerdoc *_doc;
   e_fit _fit = Fit_width;
   double _scale = 1;
   int _rotation = 0;
   QVector<QRect> _rects;      //!< where each page is in the column
   QSize _size;                //!< the size of the whole column
   int _current = -1;
   int _current_hit = -1;
   bool _going = false;        //!< scrolling to a page chosen
   bool _dragging = false;
   QPoint _drag_from;
   };

#endif
