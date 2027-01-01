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
//

#include <stdio.h>

#include <QAction>
#include <QDebug>
#include <QImage>
#include <QPointer>
#include <QVBoxLayout>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGraphicsItem>
#include <QMenu>
#include <QMessageBox>
#include <QPaintEvent>
#include <QShortcut>
#include <QRegion>
#include <QLabel>
#include <QHBoxLayout>
#include <QFrame>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTimer>
#include <QtConcurrent>

#include "qlabel.h"
#include "qlayout.h"
#include "qpainter.h"
#include "qpixmap.h"
#include "qwidget.h"

#include "err.h"
#include "desktopmodel.h"
#include "desktopundo.h"
#include "mainwidget.h"
#include "desk.h"
#include "file.h"
#include "mainwidget.h"
#include "maxview.h"
#include "ocr.h"
#include "pagecover.h"
#include "pagedelegate.h"
#include "pagemodel.h"
#include "pagetools.h"
#include "pageview.h"
#include "imagetrim.h"
#include "pagewidget.h"
#include "utils.h"
#include "ocrpage.h"
#include "ui_ocrbar.h"
#include "docfacts.h"
#include "ui_pageattr.h"

#include "xmlconfig.h"


/** we use pixmaps to speed up redraw, but don't use one if the size in any dimension is
   greater than this */

#define MAX_PIXMAP_SIZE 2000

/** this is the distance we scroll in response to the mouse wheel */
#define WHEEL_SCROLL_Y  50
#define CROP_GRAB       6     //!< pixels from an edge which still pick it up
#define CROP_MIN        16    //!< smallest area to mark, in pixels

static const QRectF whole_page (0, 0, 1, 1);  //!< as a part of the page

/** scale step (up and down) */
#define SCALE_FACTOR 1.125


Pagewidget::Pagewidget (Desktopmodelconv *modelconv, QString base, QWidget *parent)
      : QWidget (parent)
   {
   QSettings qs;

   _smoothing = false;
   _scale = qs.value (base + "preview_scale", 0.25).toDouble ();
//    _view = 0;
   _area = 0;
   _delayed_update = false;
   _subsys = SUBSYS_pixmap;
   _settings_base = base;
   _mode = Mode_none;
   _split_pending = false;
   _modelconv = modelconv;
   _scanning = false;
   _model = 0;
   _committing = false;
   _rotate = 0;

//    checkSubsystem (xmlConfig->intValue("DISPLAY_SUBSYSTEM"));
   _tools = new Pagetools (this);
   /* don't let the toolbar's many buttons set a minimum width for the
      page pane, as the desktop's toolbar does not: with the larger
      buttons of macOS they came to over half the window on a first run,
      squeezing the stacks, which are what the window is for, into a
      strip. The toolbar just clips if space is really short */
   _tools->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Fixed);
   _delayed_update = false;
   connect (_tools->zoomFit, SIGNAL (clicked ()), this, SLOT (slotZoomFit ()));
   connect (_tools->zoomOrig, SIGNAL (clicked ()), this, SLOT (slotZoomOrig ()));
   connect (_tools->zoomIn, SIGNAL (clicked ()), this, SLOT (slotZoomIn ()));
   connect (_tools->zoomOut, SIGNAL (clicked ()), this, SLOT (slotZoomOut ()));
   connect (_tools->zoomLevel, SIGNAL (returnPressed ()), this, SLOT (slotZoom ()));
   connect (_tools->zoomOut, SIGNAL (clicked ()), this, SLOT (slotZoomOut ()));

   connect (_tools->selectMode, SIGNAL (toggled (bool)), this, SLOT (slotChangeMode (bool)));
   connect (_tools->moveMode, SIGNAL (toggled (bool)), this, SLOT (slotChangeMode (bool)));
   connect (_tools->scanMode, SIGNAL (toggled (bool)), this, SLOT (slotChangeMode (bool)));
   connect (_tools->infoMode, SIGNAL (toggled (bool)), this, SLOT (slotChangeMode (bool)));

   connect (_tools->save, SIGNAL (clicked ()), this, SLOT (slotSave ()));
   connect (_tools->revert, SIGNAL (clicked ()), this, SLOT (slotRevert ()));

   connect (_tools->rleft, SIGNAL (clicked ()), this, SLOT (slotRotateLeft ()));
   connect (_tools->rright, SIGNAL (clicked ()), this, SLOT (slotRotateRight ()));
   connect (_tools->hflip, SIGNAL (clicked ()), this, SLOT (slotFlipHorizontal ()));
   connect (_tools->vflip, SIGNAL (clicked ()), this, SLOT (slotFlipVertical ()));
   connect (_tools->crop, SIGNAL (toggled (bool)), this, SLOT (slotCropTool (bool)));

   _modified = false;

   _pageview = new Pageview (this);

   _pagemodel = new Pagemodel (this);
   _pageview->setModel (_pagemodel);
   _pagedelegate = new Pagedelegate (this);
   _pageview->setItemDelegate (_pagedelegate);

//    QVBoxLayout *layout = new QVBoxLayout (this);
   _stack = new QStackedWidget (this);
//    layout->addWidget (_stack);

   _textframe = new QFrame (this);
   _pageattr = new Ui_Pageattr ();
   _pageattr->setupUi (_textframe);
   _pageattr->errorMsg->setVisible (false);
   connect (_pageattr->author, SIGNAL (textEdited (const QString&)),
      this, SLOT (slotAnnotChanged ()));
   connect (_pageattr->title, SIGNAL (textEdited (const QString&)),
      this, SLOT (slotAnnotChanged ()));
   connect (_pageattr->keywords, SIGNAL (textEdited (const QString&)),
      this, SLOT (slotAnnotChanged ()));
   connect (_pageattr->notes, SIGNAL (textChanged ()),
      this, SLOT (slotAnnotChanged ()));

   // a change to a fact about the document needs saving too
   for (QLineEdit *fact : _pageattr->factsBox->findChildren<QLineEdit *> ())
      connect (fact, &QLineEdit::textEdited, this, [this] {
         _facts_edited = true;
         slotAnnotChanged ();
      });

   QVBoxLayout *layout = new QVBoxLayout (this);
   _splitter = new QSplitter (this);
   _splitter->setObjectName ("pages");   // the list of pages and preview
   layout->addWidget (_tools);
   createCropBar ();
   layout->addWidget (_crop_bar);
   layout->addWidget (_stack, 1);
   setLayout (layout);

   _ocr_split = new QSplitter (Qt::Vertical, this);

   _area = new MyScrollArea (this);
   _ocr_bar = new Ui_Ocrbar ();
   QWidget *_ocr_area = new QWidget (this);

   _ocr_edit = new QTextEdit (_ocr_area);
   QFrame *_ocrbar_frame = new QFrame (_ocr_area);
   _ocr_bar->setupUi (_ocrbar_frame);

   connect (_ocr_bar->ocr, SIGNAL (clicked ()), this, SLOT (ocrPage ()));
   connect (_ocr_bar->flipView, SIGNAL (clicked ()),
      this, SLOT (ocrFlipView ()));
   connect (_ocr_bar->clear, SIGNAL (clicked ()), this, SLOT (ocrClear ()));
   connect (_ocr_bar->copy, SIGNAL (clicked ()), this, SLOT (ocrCopy ()));

   connect (_ocr_edit, SIGNAL (textChanged ()),
      this, SLOT (slotAnnotChanged ()));

   QVBoxLayout *lay2 = new QVBoxLayout (_ocr_area);  //w  (was (this)
   //QLayout *lay2 = this->layout ();
   lay2->addWidget (_ocrbar_frame);
   lay2->addWidget (_ocr_edit);
   _ocr_area->setLayout (lay2);

   _splitter->addWidget (_pageview);
   _splitter->addWidget (_ocr_split);
   _splitter->setStretchFactor (0, 1);
   _splitter->setStretchFactor (1, 4);
   _splitter->setStretchFactor (2, 2);

   _ocr_split->addWidget (_area);
   _ocr_split->addWidget (_ocr_area);
   _ocr_split->setStretchFactor (0, 2);
   _ocr_split->setStretchFactor (0, 1);

   _stack->addWidget (_splitter);
   _stack->addWidget (_textframe);

   connect (_pagedelegate, SIGNAL (itemClicked (const QModelIndex &, int)),
         this, SLOT (slotItemClicked (const QModelIndex &, int)));

   connect (_area, SIGNAL (signalNewScale(double, bool)), this, SLOT (slotNewScale (double, bool)));
   connect (_area, SIGNAL (signalPainting()), this, SLOT(slotDelayedUpdate()));


   connect (_pageview, SIGNAL (signalNewScale (int)), this, SLOT (slotNewScale (int)));
//    connect (_pageview, SIGNAL (clicked (const QModelIndex &)),
//       this, SLOT (slotPreviewPage (const QModelIndex &)));
   connect (_pageview, SIGNAL (showInfo (const QModelIndex &)),
      this, SLOT (slotShowInfo (const QModelIndex &)));
   connect (_pageview, &Pageview::pagesMoved, this,
            &Pagewidget::slotPagesMoved);
   connect (_pageview, &Pageview::stacksDropped, this,
            &Pagewidget::slotStacksDropped);
   connect (_pageview, &Pageview::filesDropped, this,
            &Pagewidget::slotFilesDropped);

   // the page list's menu, for the page clicked
   _clear_cover = new QAction (tr ("Clear cover"), this);
   _clear_cover->setObjectName ("clearCover");
   connect (_clear_cover, &QAction::triggered, this,
            &Pagewidget::slotClearCover);
   _uncrop = new QAction (tr ("Uncrop page"), this);
   _uncrop->setObjectName ("uncropPage");
   connect (_uncrop, &QAction::triggered, this, &Pagewidget::slotUncropPage);
   _pageview->setContextMenuPolicy (Qt::CustomContextMenu);
   connect (_pageview, &QWidget::customContextMenuRequested, this,
            &Pagewidget::slotPageMenu);

   connect (_pagemodel, SIGNAL (pagePartChanged (const QModelIndex &, const QImage &, int)),
      _pageview, SLOT (slotPagePartChanged (const QModelIndex &, const QImage &, int)));

   _timer = new QTimer ();
   _timer->setSingleShot (true);
   connect (_timer, SIGNAL(timeout()), this, SLOT(updateWindow()));

   _returnToDesktop = new QAction ("Return to desktop", this);
   _returnToDesktop->setShortcut (tr ("Escape"));
   addAction (_returnToDesktop);
   updatePagetools ();
   }


Pagewidget::~Pagewidget ()
   {
   delete _pageattr;
   delete _ocr_bar;
   delete _timer;
//    checkSubsystem (-1);
//   delete _page;
   }


void Pagewidget::init (void)
   {
   int mode = QSettings ().value (_settings_base + "mode", Mode_select).toInt ();

   // settings from elsewhere may say anything
   if (mode < Mode_select || mode >= Mode_none)
      mode = Mode_select;
   setMode ((e_mode)mode);
   modeToTool ((e_mode)mode)->setChecked (true);
   }


void Pagewidget::closing (void)
   {
   /* the tool chosen, which is the one to go back to if a scan has switched
      to the scan tool for now */
   if (_prescan_mode != Mode_none)
      QSettings ().setValue (_settings_base + "mode", _prescan_mode);
   setMode (Mode_none);
//    if (_mode == Mode_none)
//       return;
   }


void Pagewidget::updatePagetools (void)
   {
   bool have_page = _index != QModelIndex ();

   _tools->save->setEnabled (_modified);
   _tools->revert->setEnabled (_modified);

   _tools->zoomFit->setEnabled (have_page);
   _tools->zoomOrig->setEnabled (have_page);
   _tools->zoomIn->setEnabled (have_page);
   _tools->zoomOut->setEnabled (have_page);
   _tools->zoomLevel->setEnabled (have_page);
   _tools->zoomOut->setEnabled (have_page);

   _tools->crop->setEnabled (have_page && !_scanning);

//    _tools->rLeft->setEnabled (false);
//    _tools->rRight->setEnabled (false);
//    _tools->hFlip->setEnabled (false);
//    _tools->vFlip->setEnabled (false);

   _pageattr->author->setEnabled (have_page);
   _pageattr->title->setEnabled (have_page);
   _pageattr->keywords->setEnabled (have_page);
   _pageattr->notes->setEnabled (have_page);
   _pageattr->factsBox->setEnabled (have_page && _keeps_facts);
   _pageattr->factsNote->setVisible (have_page && !_keeps_facts);
   if (!have_page)
      {
      showFacts (Docfacts ());
      _pageattr->title->clear ();
      _pageattr->author->clear ();
      _pageattr->keywords->clear ();
      _pageattr->notes->blockSignals (true);// because clearing a QTextEdit emits a signal
      _ocr_edit->blockSignals (true);
      _pageattr->notes->clear ();
      _ocr_edit->clear ();
      _pageattr->notes->blockSignals (false);
      _ocr_edit->blockSignals (false);
      }
   }


void Pagewidget::setMode (e_mode mode)
   {
   if (mode == _mode)
      return;

   // save old mode window settings
//    closing ();
   if (_mode != Mode_none)
      {
      QList<int> size;

      QString str = QString ("%1mode%2/").arg (_settings_base).arg (_mode);
      size = _splitter->sizes ();  // must use temporary var for reference
      setSettingsSizes (QString ("%1pagewidget/").arg (str), size);

      size = _ocr_split->sizes ();  // must use temporary var for reference
      setSettingsSizes (QString ("%1pagewidget/ocr/").arg (str), size);

      QSettings qs;
      qs.setValue (str + "preview_scale", _scale);
      qs.setValue (str + "pages_scale", _scale_down);
      qs.setValue (str + "ocr_horiz", _ocr_split->orientation () == Qt::Horizontal);
      }

   _tools->crop->setChecked (false);
   emit modeChanging (mode, _mode);

   qCDebug (logView).noquote () << QString ("view: page view now %1 (was %2)")
      .arg (modeStr (mode)).arg (modeStr (_mode));
   _mode = mode;
   _prescan_mode = mode;
   if (_mode != Mode_none)
      {
      // pages can be dragged into a new order, but not while scanning
      _pageview->allowMove (mode == Mode_select || mode == Mode_move);
      _pagedelegate->setDisplayOptions (mode == Mode_scan
            ? Pagedelegate::Display_coverage : Pagedelegate::Display_none);
      _stack->setCurrentWidget (mode == Mode_info ? _textframe : _splitter);

      QSettings qs;

      QString str = QString ("%1mode%2/").arg (_settings_base).arg (_mode);
      QList<int> size;
      if (getSettingsSizes (QString ("%1pagewidget/").arg (str), size))
         _splitter->setSizes (size);
      else
         defaultSplit (_mode);

      _ocr_split->setOrientation (qs.value (str + "ocr_horiz").toBool ()
         ? Qt::Horizontal : Qt::Vertical);
      if (getSettingsSizes (QString ("%1pagewidget/ocr/").arg (str), size))
         _ocr_split->setSizes (size);

      // set the preview window scale
      double dscale = qs.value (str + "preview_scale", 0.25).toDouble ();

      dscale = qMax (dscale, 0.01);
      dscale = qMin (dscale, 64.0);

      slotNewScale (dscale, false);

      // set the pages window scale
      /* on a first run, show the pages larger where they are the
         point: moving them about, and more so watching them scanned */
      int scale = qs.value (str + "pages_scale", _mode == Mode_scan ? 7
                            : _mode == Mode_move ? 22 : 24).toInt ();
      scale = qMax (scale, 1);
      scale = qMin (scale, 224);

      slotNewScale (scale);
      }
   }


void Pagewidget::defaultSplit (e_mode mode)
   {
   /* the list's share of the width: selecting, a column of pages beside
      a large preview; moving pages about, a grid of them beside a smaller
      one; scanning, only the list, which is what is watched */
   int list = mode == Mode_scan ? 100 : mode == Mode_move ? 60 : 19;
   int w = _splitter->width ();

   _split_pending = false;
   if (list == 100)
      _splitter->setSizes ({1, 0});
   else if (w > 0)
      _splitter->setSizes ({w * list / 100, w * (100 - list) / 100});
   else
      _split_pending = true;
   }


void Pagewidget::resizeEvent (QResizeEvent *event)
   {
   QWidget::resizeEvent (event);
   if (_split_pending && _splitter->width () > 0)
      defaultSplit (_mode);
   }


Pagewidget::e_mode Pagewidget::toolToMode (QObject *tb)
   {
   if (tb == _tools->selectMode)
      return Mode_select;
   else if (tb == _tools->moveMode)
      return Mode_move;
   else if (tb == _tools->scanMode)
      return Mode_scan;
   else if (tb == _tools->infoMode)
      return Mode_info;
   return Mode_select;
   }


QToolButton * Pagewidget::modeToTool (e_mode mode)
   {
   switch (mode)
      {
      case Mode_info : return _tools->infoMode;
      case Mode_move : return _tools->moveMode;
      case Mode_scan : return _tools->scanMode;
      case Mode_select :
      default :
         return _tools->selectMode;
      }
   }


void Pagewidget::slotChangeMode (bool selected)
   {
   e_mode mode = toolToMode (sender());

   if (selected)
      setMode (mode);
   }


#if 0
void Pagewidget::checkSubsystem (int new_subsys)
   {
   if (new_subsys == _subsys)
      return;

   switch (_subsys)
      {
      case SUBSYS_pixmap : // pixmap
         delete _area;
         break;

      case SUBSYS_gview : // QGraphicsScene
         delete _view;
         delete _scene;
         break;
      }

   _subsys = new_subsys;
   switch (_subsys)
      {
      case SUBSYS_pixmap : // pixmap
         {
         _area = new MyScrollArea (this);
         QVBoxLayout *layout = new QVBoxLayout ();
         _tools = new Pagetools (this);
         _tools->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Fixed);
         layout->addWidget (_tools);
         layout->addWidget (_area);
         setLayout (layout);
         _delayed_update = false;
         connect (_area, SIGNAL (signalNewScale(double, bool)), this, SLOT (slotNewScale(double, bool)));
         connect (_area, SIGNAL (signalPainting()), this, SLOT(slotDelayedUpdate()));

         connect (_tools->zoomFit, SIGNAL (clicked ()), this, SLOT (slotZoomFit ()));
         connect (_tools->zoomOrig, SIGNAL (clicked ()), this, SLOT (slotZoomOrig ()));
         connect (_tools->zoomIn, SIGNAL (clicked ()), this, SLOT (slotZoomIn ()));
         connect (_tools->zoomOut, SIGNAL (clicked ()), this, SLOT (slotZoomOut ()));
         connect (_tools->zoomLevel, SIGNAL (returnPressed ()), this, SLOT (slotZoom ()));
         break;
         }

      case SUBSYS_gview : // QGraphicsScene
         _view = new QGraphicsView (this);
         _scene = new QGraphicsScene ();
         _pitem = _scene->addPixmap (_pixmap);
         _view->setScene(_scene);
         _view->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
         _view->show ();
         break;
      }
   }
#endif


void Pagewidget::setSmoothing (bool smooth)
   {
   _smoothing = smooth;
   }


void Pagewidget::slotDelayedUpdate (void)
   {
   if (_delayed_update)
      {
//       printf ("handle delayed\n");
      updateViewport (_delayed_update_scale, _delayed_force_smooth);
      }
   }


void Pagewidget::clearViewport (void)
   {
   _drawn++;      // no smooth page coming is wanted now
   _too_big = false;
   _pixmap = QPixmap ();
   _image = QImage ();
   _imageScale = 1.0;
   _area->setPixmapImage (_pixmap, _image, _too_big, 0);
//    _area->setScale (_scale);
   _area->viewport ()->update ();
   }


static void adjustMatrix (QPainter &p, QSize size, int rotate)
{
   if (rotate)
      {
      QPoint tp;

      // rotate and translate back to the origin
      p.rotate (rotate);
      if (rotate == 270)
         tp = QPoint (-size.width (), 0);
      else if (rotate == 90)
         tp = QPoint (0, -size.height ());
      else // 180
         tp = QPoint (-size.width (), -size.height ());
      p.translate (tp);
      }
}


void Pagewidget::updateViewport (bool updateScale, bool force_smooth, bool delay_smoothing)
   {
   QSize widgetSize;

//    qDebug () << "updateViewport" << updateScale << force_smooth << delay_smoothing;

   // the image is empty at the beginning; it may be smaller than the page
   widgetSize = _image.size () * _imageScale;
   if (!widgetSize.width ())
      return;

   widgetSize *= _scale;
   QSize finalSize = widgetSize;

   if (_rotate % 180 == 90)
      finalSize = QSize (widgetSize.height (), widgetSize.width ());

   switch (_subsys)
      {
      case SUBSYS_pixmap :
         _area->setSize (finalSize);
         break;
      }

   _tools->zoomLevel->setText (QString ("%1%").arg ((int)(_scale * 100)));

   if (!isVisible ())
      {
      _delayed_update = true;
      _delayed_update_scale = updateScale;
      _delayed_force_smooth = force_smooth;
      return;
      }
   _delayed_update = false;

   switch (_subsys)
      {
      case SUBSYS_pixmap :
         {
//         printf ("image size %d, %d\n", _image.width (), _image.height ());

//         printf ("updateScale = %d\n", updateScale);
         if (updateScale)
            {
            _too_big = widgetSize.width () > MAX_PIXMAP_SIZE || widgetSize.height () > MAX_PIXMAP_SIZE;
            //_too_big = true;

            if (!_too_big && _pixmap.size () != finalSize)
               {
//               printf ("pixmap resize %d, %d\n", pixmap_size.width (), pixmap_size.height ());
               _pixmap = QPixmap(finalSize);
               _pixmap.fill ();
               }

            if (!_too_big && !_image.isNull ())
               {
               /* scaling the image as it is shows the page at once; a
                  smooth scaling takes a while for a large page, so it is
                  made in the background and drawn once it is ready */
               drawScaled (_image.scaledToWidth (widgetSize.width ()));
               if (_smoothing || force_smooth)
                  smoothLater (widgetSize);
               }
            }

         _area->setPixmapImage (_pixmap, _image, _too_big, _rotate);
         _area->setScale (_scale * _imageScale);
         _area->viewport ()->update ();

         // if not smoothed, remember to do this later
         if (!_smoothing && !force_smooth && !_too_big)
            _timer->start (delay_smoothing ? 200 : 0);
         break;
         }
#if 0
      case SUBSYS_gview :
         _scene->setSceneRect (QRectF (0, 0, _image.width (), _image.height ()));
//      resizeContents (scaledSize.width (), scaledSize.height ());
//      updateContents ();
      //   setCacheMode(QGraphicsView::CacheBackground);
      //   setBackgroundBrush (*_pixmap);

         _pitem->setPixmap (_pixmap);
         _view->resetMatrix ();
         _view->scale (_scale, _scale);
         _scene->invalidate ();
         break;
#endif
      }
   }


void Pagewidget::drawScaled (const QImage &small)
   {
   QPainter p (&_pixmap);

   _drawn++;
   adjustMatrix (p, small.size (), _rotate);
   p.drawImage (0, 0, small);
   }


void Pagewidget::smoothLater (QSize size)
   {
   auto *watcher = new QFutureWatcher<QImage> (this);
   QImage image = _image;
   int drawn = _drawn;

   connect (watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, drawn] () {
      QImage small = watcher->result ();

      watcher->deleteLater ();
      if (drawn != _drawn || _too_big || small.isNull ())
         return;     // the page has changed meanwhile
      drawScaled (small);
      _area->setPixmapImage (_pixmap, _image, _too_big, _rotate);
      _area->viewport ()->update ();
   });
   watcher->setFuture (QtConcurrent::run ([image, size] () {
      // convert 1bpp to greyscale so smooth scaling can interpolate
      QImage src = image.depth () == 1
         ? image.convertToFormat (QImage::Format_Grayscale8) : image;

      return src.scaled (size, Qt::IgnoreAspectRatio,
                         Qt::SmoothTransformation);
   }));
   }


void Pagewidget::updateWindow (void)
   {
//printf ("update\n");
   updateViewport (true, true);
//    updateViewport (true, false);
   }


void Pagewidget::slotNewScale (double scale, bool delay_smoothing)
   {
   _scale = scale;
   updateViewport (true, false, delay_smoothing);

   /* an image of the page made for a smaller size than it is now shown
      at gives way to a bigger one, or to the page itself */
   if (_imageScale > 1.0 && _index.isValid ())
      {
      int shown = qMax (_image.width (), _image.height ());
      int pixels = viewPixels (_image.size () * _imageScale);

      if (!pixels || pixels > shown)
         {
         Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
         QModelIndex sindex = _index;

         _modelconv->indexToSource (_model, sindex);
         if (!askForView (contents, sindex))
            contents->requestPage (sindex, _pagenum);
         }
      }
   }


void Pagewidget::showPages (const QAbstractItemModel *model, const QModelIndex &index,
         int start, int count, int curpage, bool reset)
   {
//    qDebug () << "showPages" << model << index;
   _start = start;
   _count = count;

   /* a remote stack may not have been fetched yet: ask for it, and show
      it again once it comes (see Desktopmodel::onStackInfoReady()).  The
      server's listing gave its page count, unless the server is old */
   if (index.isValid ())
      {
      Desktopmodel *contents = _modelconv->getDesktopmodel (model);
      QModelIndex sindex = index;

      _modelconv->indexToSource (model, sindex);
      if (contents && sindex.isValid ())
         contents->requestContent (sindex);
      }

   int pagecount = model->data (index, Desktopmodel::Role_pagecount).toInt ();
   if (_count == -1)
      _count = pagecount;
   if (curpage == -1)
      curpage = model->data (index, Desktopmodel::Role_pagenum).toInt ();

   // if we have changed model or stack, we need a reset
   if (model != _model || index != _index)
      {
      _model = model;
      _index = index;

      // what is marked belongs to the stack being left, so is not shown
      _crop_whole = QRect ();
      _tools->crop->setChecked (false);

      // measure what showing it reads and writes, from here
      _ioShow.start ("stack " + model->data (index).toString ());
      _ioShowLogged = false;

      /* save the current page if there are any changes
         this may cause the current stack to be changed. For example removing
         blank pages will call slotStackChanged() and thus showPages()
         recursively! So we change the model above to avoid coming in here again
         (this will make slotStackChanged() ignore the change since is is not
         the current stack that is being changed but the old one). So just call
         commit() directly here to avoid the tests at the start of slotSave() */
      if (_modified && !_scanning)
//          slotSave ();
         {
         _committing = true;
         commit ();
         _committing = false;
         }

      reset = true;
      _pageview->setFollowEnd (false);

      /* if we were scanning into a stack, but have selected a different
         stack, disown the scanning stack */
      if (_scanning)
         {
         revertMode ();
         _pagemodel->disownScanning ();
         _scanning = false;
         }
      }
   if (reset)
      {
      // update the page view
      Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
      QModelIndex sindex = _index;
      _modelconv->indexToSource (model, sindex);
      if (!sindex.isValid ())
         return;
      _pagemodel->reset (contents, sindex, _start, _count);

      // update the textframe
      updateAttr ();

      // unfortunately setting notes emits a signel which makes is think it has changed
//       _modified = false;
      }

   if ((reset || curpage != _pagenum) && curpage < _count)
      {
      QModelIndex ind = _pagemodel->index (curpage, 0, QModelIndex ());
      _pageview->selectPage (ind);
      slotPreviewPage (ind);
      }
   updatePagetools ();
//    qDebug () << "showPages done";
   }


int Pagewidget::viewPixels (const QSize &trueSize) const
   {
   static const int buckets[] = {1000, 1600, 2400};
   int needed = qRound (qMax (trueSize.width (), trueSize.height ()) * _scale
                        * devicePixelRatioF ());

   /* a few sizes only, so that one image does for zooming a little and
      the server and the cache keep few of each page */
   for (int pixels : buckets)
      if (needed <= pixels)
         return pixels;
   return 0;
   }


bool Pagewidget::askForView (Desktopmodel *contents, const QModelIndex &sindex)
   {
   QSize trueSize = contents->pageTrueSize (sindex, _pagenum);
   int pixels = trueSize.isValid () ? viewPixels (trueSize) : 0;

   if (!pixels || !contents->pageViewWorthwhile (sindex, _pagenum, pixels))
      return false;
   connect (contents, &Desktopmodel::pageViewReady, this,
            &Pagewidget::slotPageView, Qt::UniqueConnection);
   return contents->requestPageView (sindex, _pagenum, pixels);
   }


void Pagewidget::slotPageView (const QModelIndex &stack, int pagenum,
                               const QImage &image)
   {
   if (!_index.isValid () || pagenum != _pagenum)
      return;

   Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
   QModelIndex sindex = _index;

   _modelconv->indexToSource (_model, sindex);
   if (stack != sindex || contents->pageHere (sindex, pagenum))
      return;      // moved on, or the page itself is here

   // without an image the page itself has to come
   if (image.isNull ())
      {
      contents->requestPage (sindex, pagenum);
      return;
      }

   QSize trueSize = contents->pageTrueSize (sindex, pagenum);

   _image = image;
   _page_size = image.size ();
   _imageScale = trueSize.isValid ()
         ? double (qMax (trueSize.width (), trueSize.height ()))
           / qMax (image.width (), image.height ()) : 1.0;
   updateViewport (true, false, false);
   }


void Pagewidget::slotPreviewPage (const QModelIndex &ind)
   {
   QSize scaledSize, size;
   int bpp;
   err_info *err = 0;

   Q_ASSERT (_index.isValid ());

   // what was marked was marked on the page which is going away
   _crop_whole = QRect ();
   _tools->crop->setChecked (false);
   Desktopmodel *contents;
   QModelIndex sindex = _index;

   _pagenum = _start + ind.row ();
   contents = _modelconv->getDesktopmodel (_model);
   _modelconv->indexToSource (_model, sindex);

   /* a page of a remote stack which is not here yet is asked for, and
      shown once it comes, through Desktopmodel::pageContentChanged().  A
      page which is big for what it shows, as a colour page is, comes as
      an image of the size it is shown at instead, through
      pageViewReady(), and the page itself only once it is needed */
   if (!contents->pageHere (sindex, _pagenum))
      {
      if (contents->requestContent (sindex))
         ;
      else if (!askForView (contents, sindex))
         contents->requestPage (sindex, _pagenum);
      updateOcrText ();
      return;
      }
   err = contents->getImage (sindex, _pagenum, false,
                  _image, size, scaledSize, bpp);
   _imageScale = 1.0;
   _page_size = size;

   // say what the stack has cost to show, once its page is drawn
   if (IoStats::logging () && _ioShow.isActive () && !_ioShowLogged)
      {
      _ioShowLogged = true;
      qInfo ().noquote () << "io:" << _ioShow.report ();
      }
   if (!err)
      updateViewport (true, false, false);
   else
      emit newContents (err->errstr);

   updateOcrText ();
   }


void Pagewidget::setPagesize (QSize size)
   {
   _pagemodel->setPagesize (size);
   _pagedelegate->setPagesize (size);

   /* clear the grid so each row takes the height of its own page rather
      than the full portrait box; the delegate's size hint drives layout */
   _pageview->setGridSize (QSize ());
   }


void Pagewidget::slotNewScale (int new_scale)
   {
//    qDebug () << "scale" << new_scale;
   _scale_down = new_scale;
   _pageview->setScale (new_scale);
   _pagemodel->setScale (new_scale);
   setPagesize (QSize (2400, 3400) / new_scale);
   }


void Pagewidget::redisplay (void)
   {
//    showPage (0, _index);
   }


void Pagewidget::pageLeft (void)
   {
   if (_index.isValid () && _pagenum > 0)
      {
      _pagenum--;
//       showPage (0, _index, true);
      }
   }


void Pagewidget::pageRight (void)
   {
   if (!_index.isValid ())
      return;

   int pagecount = _model->data (_index, Desktopmodel::Role_pagecount).toInt ();
   if (_pagenum < pagecount - 1)
      {
      _pagenum++;
//       showPage (0, _index, true);
      }
   }


//void Pagewidget::drawContents (QPainter * p, int clipx, int clipy, int clipw, int cliph )
//   {
//   if (_pixmap)
//      p->drawPixmap (0, 0, *_pixmap);
//   }


err_info *Pagewidget::operation (Desk::operation_t type, int ival)
   {
    UNUSED(type);
    UNUSED(ival);
#if 0 //p
   if (_file && _desk)
      {
      CALL (_desk->operation (_file, _pagenum, type, ival));
      // should hold the new image in a buffer and not update until user exits page
      }
#endif
   return NULL;
   }


bool Pagewidget::isVisible (void)
   {
   switch (_subsys)
      {
      case SUBSYS_pixmap : // pixmap
         QSize r = _area->viewport ()->geometry ().size ();

         return r.width () > 0 && r.height () > 0;
         break;
      }
   return true;
   }


void Pagewidget::slotZoomFit (void)
   {
   switch (_subsys)
      {
      case SUBSYS_pixmap :
         QSize areaSize = _area->viewport ()->size ();
         QSize imageSize = _image.size () * _imageScale;

         if (imageSize.width () > 0)
            {
            double xscale = (double)areaSize.width () / imageSize.width ();
            double yscale = (double)areaSize.height () / imageSize.height ();

            double scale = qMin (xscale, yscale);

//            printf ("new scale = %1.3lf\n", scale);
            slotNewScale (scale, false);
            }
         break;
      }
   }


void Pagewidget::slotZoomOrig (void)
   {
   slotNewScale (0.25, false);
   }


void Pagewidget::slotZoomIn (void)
   {
   slotNewScale (_scale * SCALE_FACTOR, true);
   }


void Pagewidget::slotZoomOut (void)
   {
   slotNewScale (_scale / SCALE_FACTOR, true);
   }


void Pagewidget::slotZoom (void)
   {
   bool ok;

   double scale = _tools->zoomLevel->text ().toInt (&ok);
   if (ok)
      {
      slotNewScale (((double)scale + .05) / 100, false);
      slotNewScale (((double)scale + .05) / 100, false);
      }
   }


/********************************** scanning ********************************/

void Pagewidget::beginningScan (const QModelIndex &ind)
   {
   e_mode mode = _mode;

   _tools->scanMode->setChecked (true);
   _prescan_mode = mode;
   showPages (ind.model (), ind, 0, -1, -1);
   _scanning = true;
   _pageview->setFollowEnd (true);   // follow the pages as they arrive
   _pagemodel->beginningScan ();
   }


void Pagewidget::endingScan (bool cancel)
   {
   // are we still previewing this scan?
   if (_scanning)
      {
      // if we cancelled, clear the model
      if (cancel)
         _pagemodel->clear ();

      // otherwise let the user see the blank pages and decide what to do
      }

   // if not, confirm the page changes (remove blank pages)
   else
      commit ();
//       slotSave ();
   }


/* the name of a mode, for the log */

const char *Pagewidget::modeStr (e_mode mode)
   {
   switch (mode)
      {
      case Mode_select: return "select";
      case Mode_move: return "page sort";
      case Mode_scan: return "scanning";
      case Mode_info: return "stack info";
      case Mode_none: return "none";
      }
   return "?";
   }


void Pagewidget::revertMode (void)
   {
   if (_prescan_mode != Mode_scan && _prescan_mode != _mode)
      {
      qCDebug (logView).noquote ()
         << QString ("view: back to %1 after scanning")
            .arg (modeStr (_prescan_mode));
      QToolButton *tb = modeToTool (_prescan_mode);

      tb->setChecked (true);
      _prescan_mode = _mode;
      }
   }


void Pagewidget::stopRendering (void)
   {
   if (_pagemodel)
      _pagemodel->stopRendering ();
   }


void Pagewidget::scanComplete (void)
   {
   _scanning = false;
   /* keep following the end: the thumbnails are still being regenerated,
      which can re-measure the cells and move it. Showing another stack,
      or the user scrolling away, ends it */
   _pagemodel->endingScan ();
   revertMode ();
   }


void Pagewidget::slotNewScannedPage (const QString &coverageStr, bool blank,
                                     int rotate)
   {
   if (_scanning)
      {
      // if it is marked as blank, then we mark it as modified, so the user can revert it
      if (blank && !_modified)
         {
         _modified = true;
         updatePagetools ();
         }
      }

   int pagenum = _pagemodel->slotNewScannedPage (coverageStr, blank, rotate);

   /* Follow the scan by the pages that actually have data: scroll to
      the page that just finished.  This keeps the most recently
      scanned pages on screen, rather than jumping to the next page the
      moment it starts (slotBeginningPage) and showing a blank.  It
      matters now that scanners deliver a whole page in one burst, so
      the old progressive fill is never seen. */
   if (_scanning)
      _pageview->scrollToRow (pagenum, true);
   }


void Pagewidget::slotBeginningPage (void)
   {
   if (_scanning)
      // add the new (blank) page to the model, but don't scroll to it;
      // the view follows the scan by completed pages, in
      // slotNewScannedPage(), so it keeps showing pages that have data
      _pagemodel->beginningPage ();
   }


void Pagewidget::slotNewScaledImage (const QImage &image, int scaled_linenum,
                                     int pagenum, const QSize &surface)
   {
   // tell the model that we have a new image
   if (_scanning)
      _pagemodel->newScaledImage (image, scaled_linenum, pagenum, surface);
   }


/************************** end of scanning *****************************/

void Pagewidget::toggleRemove (const QModelIndex &index)
   {
   QAbstractItemModel *model = (QAbstractItemModel *)index.model ();
   bool remove = model->data (index, Pagemodel::Role_remove).toBool ();
   QVariant v = !remove;

   model->setData (index, v, Pagemodel::Role_remove);
   }


void Pagewidget::slotPagesMoved (const QList<int> &rows, int dest)
   {
   Desktopmodel *contents = _model ? _modelconv->getDesktopmodel (_model)
                                   : nullptr;
   QModelIndex sindex = _index;

   if (!contents || _scanning || rows.isEmpty ())
      return;
   _modelconv->indexToSource (_model, sindex);
   if (!sindex.isValid ())
      return;
   if (!contents->canReorderPages (sindex))
      {
      emit newContents (tr ("The pages of this stack cannot be moved"));
      return;
      }

   /* the strip may show only some of the stack's pages, from _start: the
      pages moved go before the page at dest, among those which stay */
   int pagecount = contents->data (sindex, Desktopmodel::Role_pagecount)
                      .toInt ();
   QVector<int> moving, staying;

   for (int row : rows)
      moving << _start + row;
   for (int pagenum = 0; pagenum < pagecount; pagenum++)
      if (!moving.contains (pagenum))
         staying << pagenum;

   int at = 0;

   while (at < staying.size () && staying [at] < _start + dest)
      at++;

   QVector<int> order = staying.mid (0, at) + moving + staying.mid (at);
   bool same = true;

   for (int i = 0; i < order.size () && same; i++)
      same = order [i] == i;
   if (same)
      return;

   /* the model commits any scan first, and is told not to reset this view
      for it, which would save the pages marked to be removed, removing
      them */
   _committing = true;
   contents->reorderPages (sindex, order);
   _committing = false;
   }


bool Pagewidget::stackForDrop (int dest, Desktopmodel *&contents,
                               QModelIndex &sindex, int &pagenum)
   {
   contents = _model ? _modelconv->getDesktopmodel (_model) : nullptr;
   sindex = _index;
   if (!contents || _scanning)
      return false;
   _modelconv->indexToSource (_model, sindex);
   if (!sindex.isValid ())
      return false;

   // the strip may show only some of the stack's pages, from _start
   int pagecount = contents->data (sindex, Desktopmodel::Role_pagecount)
                      .toInt ();

   pagenum = qBound (0, _start + dest, pagecount);
   return true;
   }


void Pagewidget::slotStacksDropped (const QStringList &names, int dest)
   {
   Desktopmodel *contents;
   QModelIndex sindex;
   int pagenum;

   if (!stackForDrop (dest, contents, sindex, pagenum))
      return;

   // a stack does not go into itself, and stacks elsewhere are not found
   QString shown = contents->data (sindex, Desktopmodel::Role_filename)
                      .toString ();
   QModelIndexList list;

   for (const QString &name : names)
      {
      QModelIndex ind = contents->index (name, sindex.parent ());

      if (name == shown || !ind.isValid ())
         {
         emit newContents (name == shown
            ? tr ("A stack cannot go into its own pages")
            : tr ("That stack is not in this folder"));
         return;
         }
      list << ind;
      }
   if (list.isEmpty ())
      return;

   /* the stack view shows the stack shown here once the drag is over,
      in place of the one dragged */
   emit droppedIntoStack ();

   // as with pagesMoved(), a scan is committed without resetting this view
   contents->sortByPosition (list);
   _committing = true;
   err_info *err = contents->stackItems (sindex, list, nullptr, pagenum);
   _committing = false;
   if (err)
      emit newContents (err->errstr);
   }


void Pagewidget::slotFilesDropped (const QStringList &paths, int dest)
   {
   Desktopmodel *contents;
   QModelIndex sindex;
   int pagenum;

   if (!stackForDrop (dest, contents, sindex, pagenum))
      return;
   if (!contents->canStackOnto (sindex))
      {
      emit newContents (tr ("Files cannot be added to this type of stack"));
      return;
      }
   File *f = contents->getFile (sindex);

   _committing = true;
   contents->addFiles (paths, sindex.parent (), f ? f->pos () : QPoint (),
                       sindex, pagenum);
   _committing = false;
   }


void Pagewidget::slotPagesReordered (const QModelIndex &stack,
                                     const QVector<int> &order)
   {
   QModelIndex sindex = _index;

   if (!_model || !_index.isValid ())
      return;
   _modelconv->indexToSource (_model, sindex);
   if (sindex != stack)
      return;

   // the pages keep their images and marks, and the page shown stays shown
   _pagemodel->movePages (order);
   int now = order.indexOf (_pagenum);

   if (now >= 0)
      _pagenum = now;
   }


void Pagewidget::slotShowInfo (const QModelIndex &index)
   {
   Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
   QModelIndex sindex = _index;
   _modelconv->indexToSource (_model, sindex);

//       QString str = contents->data (_index, Desktopmodel::Role_message).toString ();
   QString str = contents->imageInfo (sindex, index.row (), true);
   emit newContents (str);
   slotPreviewPage (index);
   }


void Pagewidget::slotItemClicked (const QModelIndex &index, int which)
   {
//    QAbstractItemModel *model = (QAbstractItemModel *)index.model ();

   if (index != QModelIndex ())
      {
      switch (which)
         {
         case Pagedelegate::Point_remove : // remove
            toggleRemove (index);
            _modified = true;
            updatePagetools ();
            break;
         }

      // not needed as the selection will change anyway
//       slotShowInfo (index);
      }
   }


void Pagewidget::commit (void)
   {
   _modified = false;
   _pagemodel->updateAnnot (File::Annot_author, _pageattr->author->text ());
   _pagemodel->updateAnnot (File::Annot_title, _pageattr->title->text ());
   _pagemodel->updateAnnot (File::Annot_keywords, _pageattr->keywords->text ());
   _pagemodel->updateAnnot (File::Annot_notes, _pageattr->notes->toPlainText());
   if (!_ocr_page)
      _pagemodel->updateAnnot (File::Annot_ocr, _ocr_edit->toPlainText());

   /* facts which have changed go with the rest as one step, so that one
      undo takes back all that this saves */
   Desktopmodel *contents = _model ? _modelconv->getDesktopmodel (_model)
                                   : nullptr;
   bool with_facts = contents && _facts_edited && _keeps_facts;

   if (with_facts)
      contents->getUndoStack ()->beginMacro (tr ("Save stack details"));
   Mainwidget::singleton()->complain(_pagemodel->commit());
   saveFacts ();
   if (with_facts)
      contents->getUndoStack ()->endMacro ();
   updatePagetools ();
   emit stackCommitted ();
   }


void Pagewidget::slotSave (void)
   {
   /* in order to save, we must have a valid model and current stack, plus we
      can't save in the middle of a scan */
   if (_model && _index != QModelIndex () && !_scanning && _modified)
      commit ();
   }


void Pagewidget::slotRevert (void)
   {
   // mark all as kept
   _pagemodel->keepAllPages ();

   // get the original text back
   updateAttr ();
   updateOcrText ();

   // indicate that no changes have been made
   _modified = false;
   updatePagetools ();
   }


void Pagewidget::updateAttr (void)
   {
   _pageattr->author->setText (_model->data (_index, Desktopmodel::Role_author).toString ());
   _pageattr->filename->setText (_model->data (_index, Desktopmodel::Role_filename).toString ());
   _pageattr->title->setText (_model->data (_index, Desktopmodel::Role_title).toString ());
   _pageattr->keywords->setText (_model->data (_index, Desktopmodel::Role_keywords).toString ());
   _pageattr->notes->blockSignals (true);// because setting a QTextEdit emits a signal
   _pageattr->notes->setText (_model->data (_index, Desktopmodel::Role_notes).toString ());
   _pageattr->notes->blockSignals (false);

   // Update error
   QString err = _model->data (_index, Desktopmodel::Role_error).toString ();

   _pageattr->errorMsg->setVisible (!err.isEmpty ());
   _pageattr->errorMsg->setText (err);

   loadFacts ();
   }


void Pagewidget::loadFacts ()
   {
   Desktopmodel *contents = _model ? _modelconv->getDesktopmodel (_model)
                                   : nullptr;
   QModelIndex sindex = _index;

   if (contents)
      _modelconv->indexToSource (_model, sindex);

   /* the facts can change behind the form, by an undo or by the
      assistant: show them as they then are, unless they are being
      changed here */
   if (contents != _facts_model)
      {
      disconnect (_facts_conn);
      _facts_model = contents;
      if (contents)
         _facts_conn = connect (contents, &QAbstractItemModel::dataChanged,
                                this,
                  [this] (const QModelIndex &from, const QModelIndex &to) {
            QModelIndex shown = _index;

            if (_facts_edited || !_model || !shown.isValid ())
               return;
            _modelconv->indexToSource (_model, shown);
            if (shown.parent () == from.parent () && shown.row () >= from.row ()
                && shown.row () <= to.row ())
               loadFacts ();
         });
      }
   _keeps_facts = contents && sindex.isValid ()
      && contents->keepsFacts (contents->getFile (sindex));
   showFacts (_keeps_facts ? contents->facts (sindex) : Docfacts ());
   _pageattr->factsBox->setEnabled (_keeps_facts);
   _pageattr->factsNote->setVisible (!_keeps_facts);
   }


Docfacts Pagewidget::factsShown () const
   {
   Docfacts facts;

   facts.type = _pageattr->factType->text ();
   facts.from = _pageattr->factFrom->text ();
   facts.date = _pageattr->factDate->text ();
   facts.period = _pageattr->factPeriod->text ();
   facts.amount = _pageattr->factAmount->text ();
   facts.currency = _pageattr->factCurrency->text ().toUpper ();
   facts.summary = _pageattr->factSummary->text ();
   return facts;
   }


void Pagewidget::showFacts (const Docfacts &facts)
   {
   _pageattr->factType->setText (facts.type);
   _pageattr->factFrom->setText (facts.from);
   _pageattr->factDate->setText (facts.date);
   _pageattr->factPeriod->setText (facts.period);
   _pageattr->factAmount->setText (facts.amount);
   _pageattr->factCurrency->setText (facts.currency);
   _pageattr->factSummary->setText (facts.summary);
   _facts_edited = false;
   }


void Pagewidget::saveFacts ()
   {
   if (!_facts_edited || !_keeps_facts || !_model || !_index.isValid ())
      return;

   Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
   QModelIndex sindex = _index;

   _modelconv->indexToSource (_model, sindex);
   if (!contents || !sindex.isValid ())
      return;
   contents->setFacts (sindex, factsShown ());
   showFacts (contents->facts (sindex));
   }


void Pagewidget::updateOcrText (void)
   {
   OcrPage page;

   /* show the words read from the page where it has them; otherwise the
      stack's OCR annotation, which can be edited */
   if (_index.isValid () && _pagenum >= 0)
      {
      Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
      QModelIndex sindex = _index;

      _modelconv->indexToSource (_model, sindex);
      if (contents && sindex.isValid ())
         contents->getPageOcr (sindex, _pagenum, page);
      }

   _ocr_page = !page.isEmpty ();
   _ocr_edit->blockSignals (true);
   if (_ocr_page)
      _ocr_edit->setPlainText (page.text ());
   else if (_index.isValid ())
      _ocr_edit->setText (_model->data (_index, Desktopmodel::Role_ocr).toString ());
   else
      _ocr_edit->clear ();
   _ocr_edit->setReadOnly (_ocr_page);
   _ocr_bar->clear->setEnabled (!_ocr_page);
   _ocr_edit->blockSignals (false);
   }


void Pagewidget::slotPageRead (File *file, int pagenum)
   {
   if (pagenum != _pagenum || !_index.isValid ())
      return;

   Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
   QModelIndex sindex = _index;

   _modelconv->indexToSource (_model, sindex);
   if (contents && sindex.isValid () && contents->getFile (sindex) == file)
      updateOcrText ();
   }


void Pagewidget::slotStackChanged (const QModelIndex &from, const QModelIndex &to)
   {
   if (!_scanning && _model && _index.row () >= from.row () && _index.row () <= to.row ())
      {
      Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
      bool minor = contents->isMinorChange ();

      /* For a content change such as a rotation, keep showing the page
         we are on rather than jumping to the stack's current page (-1
         resolves to that), which may have been moved by an edit in
         another view.  Only follow the current page when it changed
         deliberately, i.e. page navigation. */
      int curpage = !minor ? 0
            : contents->isPagenumChange () ? -1 : _pagenum;
      showPages (_model, _index, 0, -1, curpage, !minor);
      }
   }


void Pagewidget::slotCommitScanStack (void)
   {
   // if it is not us doing the committing, comit, by reseting the view
   if (!_committing)
      slotReset ();
   }


void Pagewidget::slotReset (void)
   {
//    qDebug () << "slotReset, model=0";
   _crop_whole = QRect ();
   _tools->crop->setChecked (false);
   slotSave ();
   _index = QModelIndex ();
   _model = 0;
   _pagemodel->clear ();
   clearViewport ();
   if (_scanning)
      {
      revertMode ();
      _scanning = false;
      }
   updatePagetools (); // for the benefit of _pageattr
   }


bool Pagewidget::getCurrentIndex (QModelIndex &index, bool source)
   {
   index = _index;
   if (source)
      _modelconv->indexToSource (_model, index);
   return index.isValid ();
   };


void Pagewidget::slotAnnotChanged (void)
   {
   if (!_modified)
      {
      _modified = true;
      updatePagetools ();
      }
   }


void Pagewidget::ocrPage (void)
   {
   QString str;

   if (_image.isNull ())
//    if (!_model || !_index.isValid ()
      {
      QMessageBox::warning (0, "Paperman",
         tr ("Please select a page to OCR"));
      return;
      }

   /* if the page belongs to a stack in the model, go through it: a
      remote stack is OCRed by the server, which also has the engine
      installed centrally */
   if (_model && _index.isValid ())
      {
      Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
      QModelIndex sindex = _index;

      _modelconv->indexToSource (_model, sindex);
      if (contents && sindex.isValid ())
         {
         /* show what was read once it has been, if the page is still the
            one shown: a remote stack is read without waiting */
         QPointer<Pagewidget> self (this);
         QPersistentModelIndex stack (_index);
         int pagenum = _pagenum;

         contents->ocrPageLater (sindex, _pagenum, [self, stack, pagenum] (
                                    err_info *err, const QString &text) {
            if (!self || Mainwidget::singleton ()->complain (err))
               return;

            // a local stack keeps the page's words, so show them
            if (self->_index == stack && self->_pagenum == pagenum)
               {
               self->updateOcrText ();
               if (!self->_ocr_page)
                  self->_ocr_edit->setText (text);
               }
         });
         return;
         }
      }

   // no stack (e.g. mid-scan): pass the page to our OCR engine
   err_info *err;
   Ocr *ocr = Ocr::getOcr (err);

   if (ocr)
      err = ocr->imageToText (_image, str);
   if (!Mainwidget::singleton()->complain(err))
      _ocr_edit->setText (str);
   }


void Pagewidget::ocrFlipView (void)
   {
   _ocr_split->setOrientation (_ocr_split->orientation () == Qt::Vertical
      ? Qt::Horizontal : Qt::Vertical);
   }


void Pagewidget::ocrClear (void)
   {
   _ocr_edit->clear ();
   }


void Pagewidget::ocrCopy (void)
   {
   QTextCursor curs = _ocr_edit->textCursor ();

   // if no text selected, select all text
   if (!curs.hasSelection ())
      _ocr_edit->selectAll ();
   _ocr_edit->copy ();

/*   curs.clearSelection ();
   _ocr_edit->setTextCursor (curs);*/
   }


/* transform the page being shown, with undo. The display refreshes
   through the model's pageContentChanged() signal */
void Pagewidget::transformPage (File::e_transform op)
{
   QModelIndex ind;

   if (!getCurrentIndex (ind, true))
      return;

   Desktopmodel *model = _modelconv->getDesktopmodel (_model);
   model->transformPage (ind, _pagenum, op);
}


HintLabel::HintLabel (const QString &text, QWidget *parent)
      : QLabel (text, parent)
   {
   setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
   }


QSize HintLabel::minimumSizeHint () const
   {
   return QSize (0, QLabel::minimumSizeHint ().height ());
   }


bool HintLabel::fits () const
   {
   return width () >= sizeHint ().width ();
   }


void HintLabel::paintEvent (QPaintEvent *event)
   {
   if (fits ())
      QLabel::paintEvent (event);
   }


//! what Set cover does, for its tooltip
static QString set_cover_tip (void)
   {
   return Pagewidget::tr ("Make the part marked the stack's front cover, "
                          "or the whole page if all of it is marked");
   }


void Pagewidget::createCropBar (void)
   {
   _crop_bar = new QFrame (this);
   _crop_bar->setObjectName ("cropBar");

   QHBoxLayout *lay = new QHBoxLayout (_crop_bar);

   lay->setContentsMargins (4, 2, 4, 2);

   auto add = [this, lay] (const char *name, const char *icon,
                           const QString &text, const QString &tip) {
      QToolButton *button = new QToolButton (_crop_bar);

      button->setObjectName (name);
      button->setProperty ("paperIcon", icon);
      button->setAccessibleName (text);
      button->setToolTip (tip);
      button->setIconSize (QSize (24, 24));
      lay->addWidget (button);
      return button;
   };

   connect (add ("cropFit", "crop-content", tr ("Mark what is printed"),
                 tr ("Mark only what is printed on this page")),
            SIGNAL (clicked ()), this, SLOT (slotCropFit ()));
   connect (add ("cropFull", "crop-full", tr ("Mark the whole page"),
                 tr ("Mark the whole page")),
            SIGNAL (clicked ()), this, SLOT (slotCropFull ()));
   HintLabel *hint = new HintLabel (tr ("Drag a box around the part to keep, "
                                        "or press Escape to cancel"),
                                    _crop_bar);

   hint->setObjectName ("cropHint");
   lay->addWidget (hint, 1);
   connect (add ("cropPage", "crop-page", tr ("Crop page"),
                 tr ("Crop this page to the part marked (Enter)")),
            SIGNAL (clicked ()), this, SLOT (slotCropPage ()));
   connect (add ("cropAll", "crop-stack", tr ("Crop stack"),
                 tr ("Crop every page in the stack to the same part as is "
                     "marked (Shift+Enter)")),
            SIGNAL (clicked ()), this, SLOT (slotCropAll ()));
   connect (add ("cropEach", "crop-trim", tr ("Trim stack to content"),
                 tr ("Crop every page in the stack to what is printed on it, "
                     "however little that is")),
            SIGNAL (clicked ()), this, SLOT (slotCropEach ()));
   _set_cover = add ("setCover", "cover", tr ("Set cover"),
                     set_cover_tip ());
   connect (_set_cover, SIGNAL (clicked ()), this, SLOT (slotSetCover ()));
   connect (add ("cropCancel", "cancel", tr ("Cancel"),
                 tr ("Leave the page as it is (Escape)")),
            SIGNAL (clicked ()), this, SLOT (slotCropCancel ()));
   utilSetIcons (_crop_bar);
   _crop_bar->hide ();

   auto key = [this] (const QKeySequence &seq, const char *slot) {
      QShortcut *shortcut = new QShortcut (seq, this, slot, nullptr,
                                           Qt::WidgetWithChildrenShortcut);

      shortcut->setEnabled (false);
      _crop_keys << shortcut;
   };

   // Return is on the main keyboard and Enter on the keypad
   key (QKeySequence (Qt::Key_Return), SLOT (slotCropPage ()));
   key (QKeySequence (Qt::Key_Enter), SLOT (slotCropPage ()));
   key (QKeySequence (Qt::SHIFT | Qt::Key_Return), SLOT (slotCropAll ()));
   key (QKeySequence (Qt::SHIFT | Qt::Key_Enter), SLOT (slotCropAll ()));
   key (QKeySequence (Qt::Key_Escape), SLOT (slotCropCancel ()));
   }


QRectF Pagewidget::contentArea (void) const
   {
   if (_image.isNull ())
      return whole_page;

   // a mono page is decoded wider than it is: see Filemax::transformPage()
   QRect page (QPoint (0, 0), _page_size.boundedTo (_image.size ()));
   QImage image = page.size () == _image.size () ? _image : _image.copy (page);
   QRect rect = Imagetrim::contentBounds (image);

   return rect.isNull () ? whole_page : Imagetrim::rectToArea (_image.size (), rect);
   }


QRectF Pagewidget::markedArea (void) const
   {
   QRectF area = _area->cropArea ();

   if (_image.isNull () || _page_size.isEmpty ()
       || _page_size == _image.size ())
      return area;

   // proportions of the decoded image, so of more than the page
   double xs = double (_image.width ()) / _page_size.width ();
   double ys = double (_image.height ()) / _page_size.height ();

   return QRectF (area.x () * xs, area.y () * ys, area.width () * xs,
                  area.height () * ys) & QRectF (0, 0, 1, 1);
   }


QRectF Pagewidget::shownArea (const QRectF &area) const
   {
   if (_image.isNull () || _page_size.isEmpty ()
       || _page_size == _image.size ())
      return area;

   // see markedArea()
   double xs = double (_page_size.width ()) / _image.width ();
   double ys = double (_page_size.height ()) / _image.height ();

   return QRectF (area.x () * xs, area.y () * ys, area.width () * xs,
                  area.height () * ys);
   }


bool Pagewidget::showWhole (const QModelIndex &ind)
   {
   Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
   QRect crop;
   QImage image;
   QSize size;

   if (contents->getPageCrop (ind, _pagenum, crop) || crop.isNull ()
       || contents->getWholeImage (ind, _pagenum, image, size))
      return false;
   _crop_whole = crop;
   _image = image;
   _page_size = size;
   _imageScale = 1.0;
   updateViewport (true, false, false);
   return true;
   }


QRectF Pagewidget::wholeCrop (void) const
   {
   return Imagetrim::rectToArea (_page_size, _crop_whole);
   }


void Pagewidget::cropTo (int pagenum, const QRectF &area)
   {
   QModelIndex ind;

   /* a page shown whole is cropped afresh, so the part marked is of the
      whole page, and marking all of it shows all of it */
   bool whole = !_crop_whole.isNull () && !area.isNull ();
   bool same = whole && pagenum != -1
      && Imagetrim::areaToRect (_page_size, area) == _crop_whole;

   _tools->crop->setChecked (false);

   // an empty area is the one which is worked out for each page
   if (same || (!whole && !area.isNull () && area.contains (whole_page)))
      return;
   if (!getCurrentIndex (ind, true))
      return;

   // the display refreshes through the model's pageContentChanged() signal
   _modelconv->getDesktopmodel (_model)->cropPage (ind, pagenum,
         whole && area.contains (whole_page) ? QRectF () : area, whole);
   }


void Pagewidget::slotCropTool (bool on)
   {
   _crop_bar->setVisible (on);
   for (QShortcut *shortcut : _crop_keys)
      shortcut->setEnabled (on);

   // two shortcuts on one key cancel out, leaving Escape doing nothing
   _returnToDesktop->setEnabled (!on);
   if (on)
      {
      Desktopmodel *contents = _modelconv->getDesktopmodel (_model);
      QModelIndex ind;
      QString why;
      bool here = getCurrentIndex (ind, true);
      bool can = here && contents->canKeepPageProps (ind, &why);
      Pagecover cover;
      QRectF start = whole_page;

      _set_cover->setEnabled (can);
      _set_cover->setToolTip (can ? set_cover_tip () : why);

      // a cropped page starts with its crop, on all of the page
      _crop_whole = QRect ();
      if (here && showWhole (ind))
         start = shownArea (wholeCrop ());

      // on the cover, start with its box, so that it can be adjusted
      if (can && !contents->getPageCover (ind, _pagenum, cover)
          && cover.isBox ())
         {
         if (!_crop_whole.isNull ())
            cover = cover.uncropped (wholeCrop ());
         start = shownArea (cover.box ());
         }
      _area->startCrop (start);
      _area->setFocus ();
      }
   else
      {
      _area->endCrop ();

      /* show the page as it is cropped again; what ends cropping by
         showing another page or stack clears _crop_whole first */
      if (!_crop_whole.isNull ())
         {
         _crop_whole = QRect ();
         if (_index.isValid ())
            refreshPage (_pagenum);
         }
      }
   }


void Pagewidget::slotCropFit (void)
   {
   _area->setCropArea (contentArea ());
   }


void Pagewidget::slotCropFull (void)
   {
   _area->setCropArea (whole_page);
   }


void Pagewidget::slotCropPage (void)
   {
   cropTo (_pagenum, markedArea ());
   }


void Pagewidget::slotCropAll (void)
   {
   cropTo (-1, markedArea ());
   }


void Pagewidget::slotCropEach (void)
   {
   cropTo (-1, QRectF ());
   }


void Pagewidget::slotCropCancel (void)
   {
   _tools->crop->setChecked (false);
   }


void Pagewidget::slotSetCover (void)
   {
   QModelIndex ind;

   if (!_set_cover->isEnabled ())
      return;

   /* the whole page marked, or too little to keep, is the whole page; on
      a page shown whole, the cover is on the part it shows when cropped */
   Pagecover cover = Pagecover::fromBox (markedArea ());

   if (!_crop_whole.isNull ())
      cover = cover.cropped (wholeCrop ());
   if (cover.isNull ())
      cover = Pagecover::wholePage ();
   _tools->crop->setChecked (false);
   if (!getCurrentIndex (ind, true))
      return;

   // the page list shows the badge through pagePropsChanged()
   _modelconv->getDesktopmodel (_model)->setCover (ind, _pagenum, cover);
   }


QMenu *Pagewidget::pageMenu (const QModelIndex &index)
   {
   if (!index.isValid ())
      return nullptr;

   int pagenum = _pagemodel->data (index, Pagemodel::Role_pagenum).toInt ()
                 - 1;
   bool cover = _pagemodel->data (index, Pagemodel::Role_cover).toBool ();

   // a page kept whole and cropped can be shown all again
   QModelIndex stack;
   QRect crop;
   bool cropped = getCurrentIndex (stack, true)
      && !_modelconv->getDesktopmodel (_model)->getPageCrop (stack, pagenum,
                                                             crop)
      && !crop.isNull ();

   if (!cover && !cropped)
      return nullptr;

   QMenu *menu = new QMenu (this);

   if (cropped)
      {
      _uncrop->setData (pagenum);
      menu->addAction (_uncrop);
      }
   if (cover)
      {
      _clear_cover->setData (pagenum);
      menu->addAction (_clear_cover);
      }
   return menu;
   }


void Pagewidget::slotPageMenu (const QPoint &pos)
   {
   QMenu *menu = pageMenu (_pageview->indexAt (pos));

   if (menu)
      {
      menu->exec (_pageview->viewport ()->mapToGlobal (pos));
      delete menu;
      }
   }


void Pagewidget::slotClearCover (void)
   {
   QModelIndex ind;

   if (getCurrentIndex (ind, true))
      _modelconv->getDesktopmodel (_model)->setCover (ind,
            _clear_cover->data ().toInt (), Pagecover ());
   }


void Pagewidget::slotUncropPage (void)
   {
   QModelIndex ind;

   // the crop bar works on what is shown, which is about to change
   _tools->crop->setChecked (false);
   if (getCurrentIndex (ind, true))
      _modelconv->getDesktopmodel (_model)->cropPage (ind,
            _uncrop->data ().toInt (), QRectF (), true);
   }


void Pagewidget::slotPagePropsChanged (const QModelIndex &stack, int pagenum)
   {
   QModelIndex sindex = _index;

   if (!_model || !_index.isValid ())
      return;
   _modelconv->indexToSource (_model, sindex);
   if (sindex == stack)
      _pagemodel->updateCover (pagenum);
   }


void Pagewidget::refreshPage (int pagenum)
   {
   _pagemodel->updatePage (pagenum);

   // if this is the page being shown, redisplay it
   if (pagenum == _pagenum)
      {
      QModelIndex ind = _pagemodel->index (pagenum - _start, 0,
                                           QModelIndex ());
      if (ind.isValid ())
         slotPreviewPage (ind);
      }
   }


void Pagewidget::slotRotateRight (void)
{
   transformPage (File::Transform_rotate90);
}


void Pagewidget::slotRotateLeft (void)
{
   transformPage (File::Transform_rotate270);
}


void Pagewidget::slotFlipHorizontal (void)
{
   transformPage (File::Transform_hflip);
}


void Pagewidget::slotFlipVertical (void)
{
   transformPage (File::Transform_vflip);
}



/**************************** MyScrollArea ********************************/

MyScrollArea::MyScrollArea (QWidget *parent)
      : QAbstractScrollArea (parent)
   {
   setHorizontalScrollBarPolicy (Qt::ScrollBarAsNeeded);
   setVerticalScrollBarPolicy (Qt::ScrollBarAsNeeded);
   _size = QSize (-1, -1);
   _scale = 1.0;
   _too_big = false;
   _rotate = 0;
   _cropping = false;
   _crop_drag = 0;
   }


MyScrollArea::~MyScrollArea ()
   {
   }


void MyScrollArea::setScale (double scale)
   {
   _scale = scale;
   }


void MyScrollArea::setSize (const QSize &size)
   {
   _size = size;
   updateRange ();
   }


void MyScrollArea::updateRange (void)
   {
   QSize area = viewport ()->size ();

   verticalScrollBar ()->setPageStep (area.height ());
   horizontalScrollBar ()->setPageStep (area.width ());
   verticalScrollBar ()->setRange (0, qMax (0, _size.height () - area.height ()));
   horizontalScrollBar ()->setRange (0, qMax (0, _size.width () - area.width ()));
   }


void MyScrollArea::resizeEvent (QResizeEvent *event)
   {
   QAbstractScrollArea::resizeEvent (event);
   updateRange ();
   }


void MyScrollArea::setPixmapImage (QPixmap &pixmap, QImage &image, bool too_big, int rotate)
   {
   _pixmap = pixmap;
   _image = image;
   _too_big = too_big;
   _rotate = rotate;
   }


void MyScrollArea::paintEvent (QPaintEvent *event)
   {
   emit signalPainting ();

   QPainter painter (viewport ());
   QPoint tp;

   if (_too_big)
      {
      if (_rotate == 90)
         {
         tp = QPoint (0, -_image.height ());
         }

      //adjustMatrix (painter, _image.size (), _rotate);
      painter.scale(_scale, _scale);
      }

   /* the scroll position is in the viewport's pixels, so it moves the
      exposed area before any scale is undone: a page drawn from its image
      at a scale is otherwise moved by the scroll in the image's pixels,
      so the view falls behind the scrollbars and never reaches the far
      edge of the page */
   QPoint scroll (horizontalScrollBar ()->value (),
                  verticalScrollBar ()->value ());
   QTransform toPage = painter.transform ().inverted ();
   QRect exposedRect = toPage.mapRect (event->rect ().translated (scroll))
                     .adjusted (-1, -1, 1, 1);

   if (_rotate % 180 == 90)
      exposedRect = QRect (exposedRect.y (), exposedRect.x (), exposedRect.height (), exposedRect.width ());

   // the adjust is to account for half pixels along edges
   //qDebug () << "exposed" << exposedRect << "image" << _image.size () << "scale" << _scale << "tp" << tp;
   // where the exposed area goes, which is where it is on the page less the scroll
   QPointF target = QPointF (exposedRect.topLeft ()) - toPage.map (QPointF (scroll));

   // set up the blanking rectangles so that the page is clearly visible

   // right rect draws to the right of the image, extending to the bottom of the viewer
   QRect rrect = exposedRect;
//    rrect.translate (-horizontalScrollBar()->value (), -verticalScrollBar()->value ());

   // bottom rect draws under the image, extending only to the right side of the image
   QRect brect = rrect;

   painter.rotate (_rotate);
   painter.translate (tp);
   if (_too_big && !_image.isNull ())
      {
      painter.setRenderHint (QPainter::SmoothPixmapTransform, true);
      // 1bpp images need conversion for smooth scaling to work
      if (_image.depth () == 1)
         {
         QImage grey = _image.convertToFormat (QImage::Format_Grayscale8);
         painter.drawImage (target, grey, exposedRect);
         }
      else
         painter.drawImage (target, _image, exposedRect);
//       rrect.setLeft (_image->width ());
//       brect.setTop (_image->height ());
//       brect.setRight (_image->width ());
      }
   else if (!_pixmap.isNull ())
      {
      painter.drawPixmap(target, _pixmap, exposedRect);
      rrect.setLeft (_pixmap.width () -horizontalScrollBar()->value ());
      rrect.setTop (-verticalScrollBar()->value ());
      brect.setTop (_pixmap.height ());
      brect.setRight (_pixmap.width ());

      // light grey would glare among panes which are dark
      QColor around = utilIsDarkMode () ? Qt::black : Qt::lightGray;

      painter.fillRect (rrect, around);
      painter.fillRect (brect, around);
      }
   if (_cropping)
      paintCrop (painter);
   }


QSize MyScrollArea::sizeHint () const
   {
//   printf ("sizeHint %d, %d\n", _size.width (), _size.height ());
   return _size;
   }


void MyScrollArea::wheelEvent (QWheelEvent *e)
   {
   double newScale = _scale;
   int delta = e->angleDelta().y();

   if (e->modifiers () & Qt::ControlModifier)
      {
//printf ("delta %d\n", e->delta ());
      if (delta > 0)
         newScale = _scale * SCALE_FACTOR;
      else if (delta < 0)
         newScale = _scale / SCALE_FACTOR;
      else
         e->ignore ();

      if (newScale != _scale)
         emit signalNewScale (newScale, true);
      }
   else if (e->modifiers () & Qt::ShiftModifier) // holding shifts scrolls left/right
      {
      int value = horizontalScrollBar()->value ();

      if (delta > 0)
         value -= WHEEL_SCROLL_Y;
      else if (delta < 0)
         value += WHEEL_SCROLL_Y;
      else
         e->ignore ();
      horizontalScrollBar()->setValue (value);
      }
   else
      {
      int value = verticalScrollBar()->value ();

      if (delta > 0)
         value -= WHEEL_SCROLL_Y;
      else if (delta < 0)
         value += WHEEL_SCROLL_Y;
      else
         e->ignore ();
      verticalScrollBar()->setValue (value);
      }
   }


QRectF MyScrollArea::cropOnScreen (void) const
   {
   return QRectF (_crop.x () * _size.width ()
                     - horizontalScrollBar ()->value (),
                  _crop.y () * _size.height ()
                     - verticalScrollBar ()->value (),
                  _crop.width () * _size.width (),
                  _crop.height () * _size.height ());
   }


int MyScrollArea::cropHit (const QPoint &pos) const
   {
   QRectF rect = cropOnScreen ();
   bool across = pos.x () >= rect.left () - CROP_GRAB
              && pos.x () <= rect.right () + CROP_GRAB;
   bool down = pos.y () >= rect.top () - CROP_GRAB
            && pos.y () <= rect.bottom () + CROP_GRAB;
   int hit = 0;

   if (down && qAbs (pos.x () - rect.left ()) <= CROP_GRAB)
      hit |= Crop_left;
   else if (down && qAbs (pos.x () - rect.right ()) <= CROP_GRAB)
      hit |= Crop_right;
   if (across && qAbs (pos.y () - rect.top ()) <= CROP_GRAB)
      hit |= Crop_top;
   else if (across && qAbs (pos.y () - rect.bottom ()) <= CROP_GRAB)
      hit |= Crop_bottom;
   return hit;
   }


QPointF MyScrollArea::pageFraction (const QPoint &pos) const
   {
   double x = double (pos.x () + horizontalScrollBar ()->value ())
         / qMax (_size.width (), 1);
   double y = double (pos.y () + verticalScrollBar ()->value ())
         / qMax (_size.height (), 1);

   return QPointF (qBound (0.0, x, 1.0), qBound (0.0, y, 1.0));
   }


void MyScrollArea::dragCrop (const QPoint &pos)
   {
   QPointF at = pageFraction (pos);
   QPointF from = pageFraction (_mouse_origin);
   double min_w = double (CROP_MIN) / qMax (_size.width (), 1);
   double min_h = double (CROP_MIN) / qMax (_size.height (), 1);

   if (_crop_drag == Crop_new)
      _crop = QRectF (from, at).normalized ();
   else
      {
      QRectF rect = _crop_start;

      if (_crop_drag & Crop_left)
         rect.setLeft (qMin (at.x (), rect.right () - min_w));
      else if (_crop_drag & Crop_right)
         rect.setRight (qMax (at.x (), rect.left () + min_w));
      if (_crop_drag & Crop_top)
         rect.setTop (qMin (at.y (), rect.bottom () - min_h));
      else if (_crop_drag & Crop_bottom)
         rect.setBottom (qMax (at.y (), rect.top () + min_h));
      _crop = rect;
      }
   viewport ()->update ();
   }


void MyScrollArea::updateCropCursor (const QPoint &pos)
   {
   int hit = cropHit (pos);
   Qt::CursorShape shape = Qt::CrossCursor;

   if (hit == (Crop_left | Crop_top) || hit == (Crop_right | Crop_bottom))
      shape = Qt::SizeFDiagCursor;
   else if (hit == (Crop_right | Crop_top) || hit == (Crop_left | Crop_bottom))
      shape = Qt::SizeBDiagCursor;
   else if (hit & (Crop_left | Crop_right))
      shape = Qt::SizeHorCursor;
   else if (hit & (Crop_top | Crop_bottom))
      shape = Qt::SizeVerCursor;
   viewport ()->setCursor (shape);
   }


void MyScrollArea::paintCrop (QPainter &painter)
   {
   QRectF rect = cropOnScreen ();
   QRectF page (-horizontalScrollBar ()->value (),
                -verticalScrollBar ()->value (), _size.width (),
                _size.height ());
   QColor shade (0, 0, 0, 120);

   // what is drawn above may be scaled and turned; this is in the viewport
   painter.resetTransform ();
   painter.setRenderHint (QPainter::Antialiasing, false);

   QRegion outside = QRegion (page.toAlignedRect ())
         - QRegion (rect.toAlignedRect ());

   for (const QRect &part : outside)
      painter.fillRect (part, shade);

   painter.setBrush (Qt::NoBrush);
   painter.setPen (QPen (Qt::white, 1));
   painter.drawRect (rect);
   painter.setPen (QPen (Qt::black, 1, Qt::DashLine));
   painter.drawRect (rect);

   // a handle at each corner and half way along each side
   painter.setPen (QPen (Qt::black, 1));
   painter.setBrush (Qt::white);
   for (int x = 0; x < 3; x++)
      for (int y = 0; y < 3; y++)
         {
         if (x == 1 && y == 1)
            continue;
         QPointF centre (rect.left () + rect.width () * x / 2,
                         rect.top () + rect.height () * y / 2);

         painter.drawRect (QRectF (centre - QPointF (3, 3), QSizeF (6, 6)));
         }
   }


void MyScrollArea::startCrop (const QRectF &area)
   {
   _cropping = true;
   _crop = area;
   _crop_drag = 0;
   viewport ()->setMouseTracking (true);
   viewport ()->setCursor (Qt::CrossCursor);
   viewport ()->update ();
   }


void MyScrollArea::endCrop (void)
   {
   _cropping = false;
   _crop_drag = 0;
   viewport ()->setMouseTracking (false);
   viewport ()->unsetCursor ();
   viewport ()->update ();
   }


void MyScrollArea::setCropArea (const QRectF &area)
   {
   _crop = area;
   viewport ()->update ();
   }


void MyScrollArea::mouseReleaseEvent ( QMouseEvent * e )
   {
   if (!_cropping)
      return;

   // a click, or a tiny drag, is not a new area
   if (_crop_drag == Crop_new
       && (_crop.width () * _size.width () < CROP_MIN
           || _crop.height () * _size.height () < CROP_MIN))
      _crop = _crop_start;
   _crop_drag = 0;
   updateCropCursor (e->pos ());
   viewport ()->update ();
   }


void MyScrollArea::mousePressEvent ( QMouseEvent * e )
   {
   if (_cropping)
      {
      if (e->button () != Qt::LeftButton)
         return;
      _mouse_origin = e->pos ();
      _crop_start = _crop;
      _crop_drag = cropHit (e->pos ());
      if (!_crop_drag)
         _crop_drag = Crop_new;
      return;
      }
   _mouse_origin = e->pos ();
   _scroll_origin.setX (horizontalScrollBar()->value ());
   _scroll_origin.setY (verticalScrollBar()->value ());
   }


void MyScrollArea::mouseMoveEvent ( QMouseEvent * e )
   {
   if (_cropping)
      {
      if (_crop_drag)
         dragCrop (e->pos ());
      else
         updateCropCursor (e->pos ());
      return;
      }

   QPoint pos;

   pos = e->pos () - _mouse_origin;
   pos = _scroll_origin - pos;
   horizontalScrollBar()->setValue (pos.x ());
   verticalScrollBar()->setValue (pos.y ());
   }


