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

#include <algorithm>
#include <cmath>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QWheelEvent>

#include "viewerdoc.h"
#include "viewerpages.h"

// space around the column of pages, and between pages, in pixels
static const int margin = 12;
static const int gap = 12;

// how far an image may be from the width wanted before a new one is drawn
static const double redraw_slack = 0.08;


Viewerpages::Viewerpages (Viewerdoc *doc, QWidget *parent)
      : QAbstractScrollArea (parent), _doc (doc)
   {
   setObjectName ("pages");
   setFrameShape (QFrame::NoFrame);
   setFocusPolicy (Qt::StrongFocus);
   viewport ()->setCursor (Qt::OpenHandCursor);
   connect (doc, &Viewerdoc::rendered, this, &Viewerpages::pageRendered);
   connect (doc, &Viewerdoc::found, viewport (),
            QOverload<>::of (&QWidget::update));
   }


const QVector<double> &Viewerpages::zoomSteps ()
   {
   static const QVector<double> steps = {
      0.1, 0.25, 0.33, 0.5, 0.67, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2,
      2.5, 3, 4, 6, 8,
      };

   return steps;
   }


void Viewerpages::reset ()
   {
   _rotation = 0;
   _current = -1;
   _current_hit = -1;
   if (_fit == Fit_none)
      _fit = Fit_width;
   layoutPages ();
   verticalScrollBar ()->setValue (0);
   horizontalScrollBar ()->setValue (0);
   updateCurrent ();
   viewport ()->update ();
   }


QSizeF Viewerpages::turnedSize (int page) const
   {
   QSizeF size = _doc->pageSize (page);

   return _rotation & 1 ? size.transposed () : size;
   }


double Viewerpages::fitScale (e_fit fit) const
   {
   double widest = 0;
   int count = _doc->pageCount ();

   for (int page = 0; page < count; page++)
      widest = std::max (widest, turnedSize (page).width ());
   if (widest <= 0)
      return 1;

   double scale = (viewport ()->width () - 2 * margin) / widest;

   if (fit == Fit_page)
      {
      int page = std::max (_current, 0);
      double high = turnedSize (page).height ();

      if (high > 0)
         scale = std::min (scale,
                           (viewport ()->height () - 2 * margin) / high);
      }
   return std::max (scale, 0.01);
   }


void Viewerpages::layoutPages ()
   {
   int count = _doc->pageCount ();
   int widest = 0;
   int y = margin;

   if (_fit != Fit_none)
      _scale = fitScale (_fit);
   _rects.resize (count);
   for (int page = 0; page < count; page++)
      {
      QSizeF pts = turnedSize (page);
      QSize size (std::max (1, (int) std::lround (pts.width () * _scale)),
                  std::max (1, (int) std::lround (pts.height () * _scale)));

      _rects [page] = QRect (QPoint (0, y), size);
      widest = std::max (widest, size.width ());
      y += size.height () + gap;
      }

   int width = std::max (viewport ()->width (), widest + 2 * margin);

   // each page in the middle
   for (QRect &rect : _rects)
      rect.moveLeft ((width - rect.width ()) / 2);
   _size = QSize (width, count ? y - gap + margin : 0);

   QScrollBar *hbar = horizontalScrollBar ();
   QScrollBar *vbar = verticalScrollBar ();

   hbar->setRange (0, std::max (0, _size.width () - viewport ()->width ()));
   hbar->setPageStep (viewport ()->width ());
   hbar->setSingleStep (20);
   vbar->setRange (0, std::max (0, _size.height () - viewport ()->height ()));
   vbar->setPageStep (viewport ()->height ());
   vbar->setSingleStep (20);
   }


QPoint Viewerpages::offset () const
   {
   return QPoint (horizontalScrollBar ()->value (),
                  verticalScrollBar ()->value ());
   }


QRect Viewerpages::pageRect (int page) const
   {
   return page >= 0 && page < _rects.size () ? _rects [page] : QRect ();
   }


QRect Viewerpages::boxInView (int page, const QRectF &box) const
   {
   QRect rect = pageRect (page).translated (-offset ());
   QRectF b = box;

   // the box is on the page as it is in the file
   switch (_rotation)
      {
      case 1 :
         b = QRectF (1 - box.bottom (), box.x (), box.height (),
                     box.width ());
         break;
      case 2 :
         b = QRectF (1 - box.right (), 1 - box.bottom (), box.width (),
                     box.height ());
         break;
      case 3 :
         b = QRectF (box.y (), 1 - box.right (), box.height (),
                     box.width ());
         break;
      }
   return QRectF (rect.x () + b.x () * rect.width (),
                  rect.y () + b.y () * rect.height (),
                  b.width () * rect.width (),
                  b.height () * rect.height ()).toAlignedRect ();
   }


QList<int> Viewerpages::visiblePages () const
   {
   QList<int> pages;
   QRect seen (offset (), viewport ()->size ());

   for (int page = 0; page < _rects.size (); page++)
      if (_rects [page].intersects (seen))
         pages << page;
   return pages;
   }


double Viewerpages::zoom () const
   {
   return _scale * 72.0 / logicalDpiX ();
   }


void Viewerpages::setScale (double scale, const QPoint &anchor)
   {
   QPoint at = anchor + offset ();
   int page = -1;
   QPointF rel;

   // which page the anchor is over, and where on it
   for (int i = 0; i < _rects.size (); i++)
      if (at.y () < _rects [i].bottom () + gap || i == _rects.size () - 1)
         {
         page = i;
         break;
         }
   if (page != -1)
      {
      const QRect &rect = _rects [page];

      rel = QPointF ((at.x () - rect.x ()) / (double) rect.width (),
                     (at.y () - rect.y ()) / (double) rect.height ());
      }

   _scale = std::min (std::max (scale, 0.01), 50.0);
   layoutPages ();
   if (page != -1)
      {
      const QRect &rect = _rects [page];
      QPoint now (rect.x () + qRound (rel.x () * rect.width ()),
                  rect.y () + qRound (rel.y () * rect.height ()));

      horizontalScrollBar ()->setValue (now.x () - anchor.x ());
      verticalScrollBar ()->setValue (now.y () - anchor.y ());
      }
   viewport ()->update ();
   emit zoomChanged ();
   }


void Viewerpages::setZoom (double zoom)
   {
   _fit = Fit_none;
   setScale (zoom * logicalDpiX () / 72.0, viewport ()->rect ().center ());
   }


void Viewerpages::zoomIn ()
   {
   double now = zoom ();

   for (double step : zoomSteps ())
      if (step > now * 1.01)
         {
         setZoom (step);
         return;
         }
   }


void Viewerpages::zoomOut ()
   {
   double now = zoom ();
   const QVector<double> &steps = zoomSteps ();

   for (int i = steps.size () - 1; i >= 0; i--)
      if (steps [i] < now * 0.99)
         {
         setZoom (steps [i]);
         return;
         }
   }


void Viewerpages::setFit (e_fit fit)
   {
   _fit = fit;
   if (fit == Fit_none)
      {
      emit zoomChanged ();
      return;
      }

   int page = std::max (_current, 0);

   setScale (fitScale (fit), viewport ()->rect ().center ());
   if (fit == Fit_page)
      goToPage (page);
   }


void Viewerpages::rotate (int quarters)
   {
   int page = std::max (_current, 0);

   _rotation = ((_rotation + quarters) % 4 + 4) % 4;
   layoutPages ();
   goToPage (page);
   viewport ()->update ();
   emit zoomChanged ();
   }


void Viewerpages::goToPage (int page)
   {
   if (page < 0 || page >= _rects.size ())
      return;
   _going = true;
   verticalScrollBar ()->setValue (_rects [page].top () - margin);
   _going = false;
   if (page != _current)
      {
      _current = page;
      emit currentPageChanged (page);
      }
   viewport ()->update ();
   }


void Viewerpages::setCurrentHit (int index)
   {
   const QList<Viewerhit> &hits = _doc->hits ();

   _current_hit = index >= 0 && index < hits.size () ? index : -1;
   if (_current_hit != -1)
      {
      const Viewerhit &hit = hits [_current_hit];
      QRect page = pageRect (hit.page);
      QRect want = hit.boxes.isEmpty ()
         ? QRect (page.topLeft (), QSize (page.width (), 1))
         : boxInView (hit.page, hit.boxes.first ()).translated (offset ());
      QRect seen (offset (), viewport ()->size ());

      // scroll only if it cannot be seen, and then put it a third down
      if (!seen.contains (want))
         {
         _going = true;
         verticalScrollBar ()->setValue (want.top ()
                                         - viewport ()->height () / 3);
         if (want.left () < seen.left () || want.right () > seen.right ())
            horizontalScrollBar ()->setValue (want.center ().x ()
                                              - viewport ()->width () / 2);
         _going = false;
         }
      if (hit.page != _current)
         {
         _current = hit.page;
         emit currentPageChanged (_current);
         }
      }
   viewport ()->update ();
   }


void Viewerpages::updateCurrent ()
   {
   if (_rects.isEmpty ())
      return;

   QScrollBar *vbar = verticalScrollBar ();
   int page;

   // at the end, the last page, which may never reach the middle
   if (vbar->value () >= vbar->maximum () && vbar->maximum () > 0)
      page = _rects.size () - 1;
   else
      {
      int at = offset ().y () + viewport ()->height () / 3;

      page = 0;
      while (page < _rects.size () - 1 && _rects [page].bottom () + gap < at)
         page++;
      }
   if (page != _current)
      {
      _current = page;
      emit currentPageChanged (page);
      }
   }


void Viewerpages::pageRendered (int page, int kind)
   {
   if (kind != Viewerdoc::Kind_page)
      return;

   QRect rect = pageRect (page).translated (-offset ());

   if (rect.intersects (viewport ()->rect ()))
      viewport ()->update (rect);
   }


void Viewerpages::paintEvent (QPaintEvent *event)
   {
   QPainter painter (viewport ());
   QPoint off = offset ();
   QList<int> seen;
   double dpr = devicePixelRatioF ();
   const QList<Viewerhit> &hits = _doc->hits ();

   painter.fillRect (event->rect (), palette ().color (QPalette::Window)
                                     .darker (115));
   painter.setRenderHint (QPainter::SmoothPixmapTransform);

   for (int page = 0; page < _rects.size (); page++)
      {
      QRect rect = _rects [page].translated (-off);

      if (rect.bottom () + margin < 0)
         continue;
      if (rect.top () - margin > viewport ()->height ())
         break;
      seen << page;
      if (!rect.intersects (event->rect ().adjusted (-4, -4, 4, 4)))
         continue;

      // a soft edge under the page, then the paper
      painter.fillRect (rect.adjusted (1, 2, 2, 3), QColor (0, 0, 0, 40));
      painter.fillRect (rect, Qt::white);

      // the image as it is in the file, before it is turned
      QSize upright = _rotation & 1 ? rect.size ().transposed ()
                                    : rect.size ();
      QImage image = _doc->image (page, Viewerdoc::Kind_page);

      if (!image.isNull ())
         {
         painter.save ();
         painter.translate (rect.center () + QPointF (0.5, 0.5));
         painter.rotate (90 * _rotation);
         painter.drawImage (QRectF (-upright.width () / 2.0,
                                    -upright.height () / 2.0,
                                    upright.width (), upright.height ()),
                            image);
         painter.restore ();
         }

      for (int i = 0; i < hits.size (); i++)
         {
         if (hits [i].page != page)
            continue;
         bool current = i == _current_hit;

         for (const QRectF &box : hits [i].boxes)
            {
            QRect r = boxInView (page, box).adjusted (-2, -1, 2, 1);

            painter.fillRect (r, current ? QColor (255, 140, 0, 130)
                                         : QColor (255, 220, 0, 100));
            if (current)
               {
               painter.setPen (QPen (QColor (230, 100, 0), 1));
               painter.drawRect (r);
               }
            }
         }
      }

   if (seen.isEmpty ())
      return;

   /* the newest request is drawn first: so the pages either side, to have
      them ready, then those seen, from the last up to the first */
   QList<int> want = {seen.last () + 1, seen.first () - 1};

   for (int i = seen.size () - 1; i >= 0; i--)
      want << seen [i];
   for (int page : want)
      if (page >= 0 && page < _rects.size ())
         {
         QSize upright = _rotation & 1 ? _rects [page].size ().transposed ()
                                       : _rects [page].size ();
         int width = std::lround (upright.width () * dpr);
         QImage image = _doc->image (page, Viewerdoc::Kind_page);

         if (image.isNull ()
             || std::abs (image.width () - width) > width * redraw_slack)
            _doc->request (page, width, Viewerdoc::Kind_page);
         }

   // forget those far away
   _doc->forgetImagesExcept (want);
   }


void Viewerpages::resizeEvent (QResizeEvent *event)
   {
   QAbstractScrollArea::resizeEvent (event);
   if (_fit != Fit_none)
      {
      int page = std::max (_current, 0);
      QRect rect = pageRect (page);
      double rel = rect.height ()
         ? (offset ().y () - rect.top ()) / (double) rect.height () : 0;

      // keep the same part of the page at the top
      layoutPages ();
      rect = pageRect (page);
      _going = true;
      verticalScrollBar ()->setValue (rect.top ()
                                      + qRound (rel * rect.height ()));
      _going = false;
      emit zoomChanged ();
      }
   else
      layoutPages ();
   }


void Viewerpages::scrollContentsBy (int, int)
   {
   _doc->dropRequests (Viewerdoc::Kind_page);
   viewport ()->update ();
   if (!_going)
      updateCurrent ();
   }


void Viewerpages::keyPressEvent (QKeyEvent *event)
   {
   QScrollBar *vbar = verticalScrollBar ();
   bool wide = horizontalScrollBar ()->maximum () > 0;
   int step = viewport ()->height () - 2 * margin;

   switch (event->key ())
      {
      case Qt::Key_Home :
         goToPage (0);
         return;
      case Qt::Key_End :
         goToPage (_rects.size () - 1);
         vbar->setValue (vbar->maximum ());
         return;
      case Qt::Key_Space :
         vbar->setValue (vbar->value ()
                         + (event->modifiers () & Qt::ShiftModifier
                            ? -step : step));
         return;
      case Qt::Key_PageDown :
         vbar->setValue (vbar->value () + step);
         return;
      case Qt::Key_PageUp :
         vbar->setValue (vbar->value () - step);
         return;
      case Qt::Key_Left :
         if (!wide)
            {
            goToPage (_current - 1);
            return;
            }
         break;
      case Qt::Key_Right :
         if (!wide)
            {
            goToPage (_current + 1);
            return;
            }
         break;
      }
   QAbstractScrollArea::keyPressEvent (event);
   }


void Viewerpages::wheelEvent (QWheelEvent *event)
   {
   if (event->modifiers () & Qt::ControlModifier)
      {
      int delta = event->angleDelta ().y ();

      if (delta)
         {
         // zoom about the pointer, by a little for each notch
         double factor = std::pow (1.1, delta / 120.0);

         _fit = Fit_none;
#if QT_VERSION >= 0x050f00
         QPoint at = event->position ().toPoint ();
#else
         QPoint at = event->pos ();
#endif
         setScale (_scale * factor, at);
         }
      event->accept ();
      return;
      }
   QAbstractScrollArea::wheelEvent (event);
   }


void Viewerpages::mousePressEvent (QMouseEvent *event)
   {
   if (event->button () == Qt::LeftButton)
      {
      _dragging = true;
      _drag_from = event->pos ();
      viewport ()->setCursor (Qt::ClosedHandCursor);
      event->accept ();
      return;
      }
   QAbstractScrollArea::mousePressEvent (event);
   }


void Viewerpages::mouseMoveEvent (QMouseEvent *event)
   {
   if (_dragging)
      {
      QPoint delta = event->pos () - _drag_from;

      _drag_from = event->pos ();
      horizontalScrollBar ()->setValue (horizontalScrollBar ()->value ()
                                        - delta.x ());
      verticalScrollBar ()->setValue (verticalScrollBar ()->value ()
                                      - delta.y ());
      event->accept ();
      return;
      }
   QAbstractScrollArea::mouseMoveEvent (event);
   }


void Viewerpages::mouseReleaseEvent (QMouseEvent *event)
   {
   if (_dragging && event->button () == Qt::LeftButton)
      {
      _dragging = false;
      viewport ()->setCursor (Qt::OpenHandCursor);
      event->accept ();
      return;
      }
   QAbstractScrollArea::mouseReleaseEvent (event);
   }
