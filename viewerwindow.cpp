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

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "config.h"
#include "help.h"
#include "svgicon.h"
#include "viewerdoc.h"
#include "viewerpages.h"
#include "viewerwindow.h"

// the width of the pages in the list down the side
static const int thumb_width = 120;

// how long to wait after typing before looking for the text, in ms
static const int find_delay = 350;

// the sizes offered in the zoom box, after the two fits
static const int zoom_offers [] = {50, 75, 100, 125, 150, 200, 300, 400};

enum
   {
   ZOOM_fit_width,
   ZOOM_fit_page,
   ZOOM_first_size,
   };


Viewerwindow::Viewerwindow (QWidget *parent)
      : QMainWindow (parent)
   {
   setAttribute (Qt::WA_DeleteOnClose);
   setAcceptDrops (true);
   setWindowIcon (QIcon (":/images/images/paperman.png"));

   _doc = new Viewerdoc (this);
   _pages = new Viewerpages (_doc, this);

   _thumbs = new QListWidget (this);
   _thumbs->setObjectName ("thumbs");
   _thumbs->setViewMode (QListView::IconMode);
   _thumbs->setFlow (QListView::TopToBottom);
   _thumbs->setWrapping (false);
   _thumbs->setMovement (QListView::Static);
   _thumbs->setResizeMode (QListView::Adjust);
   _thumbs->setIconSize (QSize (thumb_width, thumb_width * 3 / 2));
   _thumbs->setSpacing (6);
   _thumbs->setSelectionMode (QAbstractItemView::SingleSelection);
   _thumbs->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
   _thumbs->setMinimumWidth (thumb_width + 40);
   _thumbs->setFrameShape (QFrame::NoFrame);

   _message = new QLabel (this);
   _message->setAlignment (Qt::AlignCenter);
   _message->setWordWrap (true);
   _message->setMargin (24);

   _stack = new QStackedWidget (this);
   _stack->addWidget (_message);
   _stack->addWidget (_pages);

   _split = new QSplitter (this);
   _split->addWidget (_thumbs);
   _split->addWidget (_stack);
   _split->setStretchFactor (1, 1);
   _split->setCollapsible (1, false);
   _split->setSizes ({thumb_width + 48, 10000});

   QWidget *centre = new QWidget (this);
   QVBoxLayout *layout = new QVBoxLayout (centre);

   layout->setContentsMargins (0, 0, 0, 0);
   layout->setSpacing (0);
   layout->addWidget (setupFindBar ());
   layout->addWidget (_split, 1);
   setCentralWidget (centre);

   setupActions ();
   setupToolbar ();

   connect (_pages, &Viewerpages::currentPageChanged, this,
            &Viewerwindow::pageChanged);
   connect (_pages, &Viewerpages::zoomChanged, this,
            &Viewerwindow::showZoom);
   connect (_thumbs, &QListWidget::itemSelectionChanged, this,
            &Viewerwindow::thumbChosen);
   connect (_thumbs->verticalScrollBar (), &QScrollBar::valueChanged, this,
            &Viewerwindow::thumbsScrolled);
   connect (_doc, &Viewerdoc::rendered, this, &Viewerwindow::thumbRendered);
   connect (_doc, &Viewerdoc::found, this, &Viewerwindow::findFound);
   connect (_doc, &Viewerdoc::findDone, this, &Viewerwindow::findFound);

   QSettings settings;

   resize (900, 1000);
   restoreGeometry (settings.value ("viewer/geometry").toByteArray ());
   _split->restoreState (settings.value ("viewer/split").toByteArray ());
   _thumbs->setVisible (settings.value ("viewer/sidebar", true).toBool ());
   _act_sidebar->setChecked (_thumbs->isVisible ());

   setOpen (false);
   showMessage (tr ("Open a stack, a PDF or an image to see its pages, or "
                    "drop one here"));
   updateTitle ();
   }


Viewerwindow::~Viewerwindow ()
   {
   }


/* every key a standard action has on this system */
static QList<QKeySequence> keys (QKeySequence::StandardKey key)
   {
   return QKeySequence::keyBindings (key);
   }


void Viewerwindow::setupActions ()
   {
   auto make = [this] (const QString &text, const QString &icon,
                       const QList<QKeySequence> &keys, bool need_file) {
      QAction *act = new QAction (text, this);

      if (!icon.isEmpty ())
         act->setIcon (utilIcon (icon));
      act->setShortcuts (keys);
      addAction (act);
      if (need_file)
         _need_file << act;
      return act;
      };

   _act_open = make (tr ("&Open..."), "open", keys (QKeySequence::Open),
                     false);
   connect (_act_open, &QAction::triggered, this, &Viewerwindow::chooseFile);

   _act_print = make (tr ("&Print..."), "print", keys (QKeySequence::Print),
                      true);
   connect (_act_print, &QAction::triggered, this, &Viewerwindow::print);

   _act_pdf = make (tr ("&Save as PDF..."), "document-save",
                    {QKeySequence::Save, QKeySequence::SaveAs}, true);
   connect (_act_pdf, &QAction::triggered, this, &Viewerwindow::saveAsPdf);

   _act_props = make (tr ("P&roperties"), "info",
                      {QKeySequence (Qt::ALT | Qt::Key_Return)}, true);
   connect (_act_props, &QAction::triggered, this,
            &Viewerwindow::showProperties);

   _act_guide = make (tr ("&User guide"), QString (),
                      keys (QKeySequence::HelpContents), false);
   _act_guide->setObjectName ("guide");
   connect (_act_guide, &QAction::triggered, this,
            [] { Help::show (Help::Viewer); });

   _act_find = make (tr ("&Find..."), "search", keys (QKeySequence::Find),
                     true);
   connect (_act_find, &QAction::triggered, this, &Viewerwindow::showFind);

   QAction *next = make (tr ("Find &next"), QString (),
                         keys (QKeySequence::FindNext), true);
   connect (next, &QAction::triggered, this, &Viewerwindow::findNext);
   QAction *prev = make (tr ("Find &previous"), QString (),
                         keys (QKeySequence::FindPrevious), true);
   connect (prev, &QAction::triggered, this, &Viewerwindow::findPrevious);

   _act_zoom_in = make (tr ("Zoom &in"), "zoom-in",
                        {QKeySequence::ZoomIn,
                         QKeySequence (Qt::CTRL | Qt::Key_Equal)}, true);
   connect (_act_zoom_in, &QAction::triggered, _pages, &Viewerpages::zoomIn);

   _act_zoom_out = make (tr ("Zoom &out"), "zoom-out",
                         keys (QKeySequence::ZoomOut), true);
   connect (_act_zoom_out, &QAction::triggered, _pages,
            &Viewerpages::zoomOut);

   _act_actual = make (tr ("&Actual size"), "zoom-original",
                       {QKeySequence (Qt::CTRL | Qt::Key_0)}, true);
   connect (_act_actual, &QAction::triggered, this, [this] () {
      _pages->setZoom (1);
      });

   _act_fit_width = make (tr ("Fit &width"), QString (),
                          {QKeySequence (Qt::Key_W)}, true);
   connect (_act_fit_width, &QAction::triggered, this, [this] () {
      _pages->setFit (Viewerpages::Fit_width);
      });

   _act_fit_page = make (tr ("Fit &page"), "zoom-best-fit",
                         {QKeySequence (Qt::Key_F)}, true);
   connect (_act_fit_page, &QAction::triggered, this, [this] () {
      _pages->setFit (Viewerpages::Fit_page);
      });

   _act_rot_left = make (tr ("Turn &left"), "rleft",
                         {QKeySequence (Qt::CTRL | Qt::Key_Left)}, true);
   connect (_act_rot_left, &QAction::triggered, this, [this] () {
      _pages->rotate (-1);
      });

   _act_rot_right = make (tr ("Turn &right"), "rright",
                          {QKeySequence (Qt::CTRL | Qt::Key_Right)}, true);
   connect (_act_rot_right, &QAction::triggered, this, [this] () {
      _pages->rotate (1);
      });

   _act_sidebar = make (tr ("Show the &pages down the side"), "sidebar",
                        {QKeySequence (Qt::Key_F9)}, false);
   _act_sidebar->setCheckable (true);
   connect (_act_sidebar, &QAction::toggled, this, [this] (bool on) {
      _thumbs->setVisible (on);
      if (on)
         thumbsScrolled ();
      });

   _act_full = make (tr ("&Full screen"), QString (),
                     {QKeySequence::FullScreen,
                      QKeySequence (Qt::Key_F11)}, false);
   connect (_act_full, &QAction::triggered, this,
            &Viewerwindow::toggleFullScreen);

   QAction *close = make (tr ("&Close"), QString (),
                          keys (QKeySequence::Close), false);
   connect (close, &QAction::triggered, this, &QWidget::close);

   QAction *quit = make (tr ("&Quit"), QString (),
                         keys (QKeySequence::Quit), false);
   connect (quit, &QAction::triggered, qApp,
            &QApplication::closeAllWindows);
   }


void Viewerwindow::setupToolbar ()
   {
   QToolBar *bar = addToolBar (tr ("Tools"));

   bar->setObjectName ("tools");
   bar->setMovable (false);
   bar->setFloatable (false);
   bar->setIconSize (QSize (20, 20));
   bar->toggleViewAction ()->setVisible (false);

   bar->addAction (_act_sidebar);
   _sidebar_btn = qobject_cast<QToolButton *> (
      bar->widgetForAction (_act_sidebar));
   bar->addAction (_act_open);
   bar->addSeparator ();

   _page_edit = new QLineEdit (this);
   _page_edit->setObjectName ("page");
   _page_edit->setAlignment (Qt::AlignRight);
   _page_edit->setValidator (new QIntValidator (1, 999999, _page_edit));
   _page_edit->setMaximumWidth (fontMetrics ().horizontalAdvance ("00000")
                                + 16);
   _page_edit->setToolTip (tr ("The page shown: type a page to go to it"));
   connect (_page_edit, &QLineEdit::returnPressed, this,
            &Viewerwindow::pageEntered);
   bar->addWidget (_page_edit);

   _page_count = new QLabel (this);
   _page_count->setObjectName ("count");
   _page_count->setContentsMargins (6, 0, 6, 0);
   bar->addWidget (_page_count);

   QWidget *space = new QWidget (this);

   space->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Preferred);
   bar->addWidget (space);

   bar->addAction (_act_zoom_out);
   _zoom = new QComboBox (this);
   _zoom->setObjectName ("zoom");
   _zoom->setEditable (true);
   _zoom->setInsertPolicy (QComboBox::NoInsert);
   _zoom->addItem (tr ("Fit width"));
   _zoom->addItem (tr ("Fit page"));
   for (int size : zoom_offers)
      _zoom->addItem (QString ("%1%").arg (size), size);
   _zoom->setMinimumContentsLength (8);
   _zoom->setToolTip (tr ("How large the pages are shown"));
   connect (_zoom, QOverload<int>::of (&QComboBox::activated), this,
            &Viewerwindow::zoomChosen);
   connect (_zoom->lineEdit (), &QLineEdit::returnPressed, this,
            &Viewerwindow::zoomTyped);
   bar->addWidget (_zoom);
   bar->addAction (_act_zoom_in);
   bar->addSeparator ();
   bar->addAction (_act_rot_left);
   bar->addAction (_act_rot_right);
   bar->addSeparator ();
   bar->addAction (_act_find);

   QMenu *menu = new QMenu (this);

   menu->addAction (_act_open);
   menu->addAction (_act_print);
   menu->addAction (_act_pdf);
   menu->addSeparator ();
   menu->addAction (_act_fit_width);
   menu->addAction (_act_fit_page);
   menu->addAction (_act_actual);
   menu->addAction (_act_full);
   menu->addSeparator ();
   menu->addAction (_act_props);
   menu->addSeparator ();
   menu->addAction (_act_guide);
   menu->addAction (tr ("A&bout Paperman Viewer"), this,
                    &Viewerwindow::showAbout);

   QToolButton *more = new QToolButton (this);

   more->setObjectName ("menu");
   more->setIcon (utilIcon ("menu"));
   more->setToolTip (tr ("More"));
   more->setMenu (menu);
   more->setPopupMode (QToolButton::InstantPopup);
   bar->addWidget (more);
   }


QWidget *Viewerwindow::setupFindBar ()
   {
   _find_bar = new QWidget (this);
   _find_bar->setObjectName ("findbar");
   _find_bar->setAutoFillBackground (true);

   QHBoxLayout *layout = new QHBoxLayout (_find_bar);

   layout->setContentsMargins (8, 4, 8, 4);

   _find_edit = new QLineEdit (_find_bar);
   _find_edit->setObjectName ("find");
   _find_edit->setPlaceholderText (tr ("Find in the pages"));
   _find_edit->setClearButtonEnabled (true);
   layout->addWidget (_find_edit, 1);

   _find_status = new QLabel (_find_bar);
   _find_status->setObjectName ("findstatus");
   layout->addWidget (_find_status);

   auto button = [this, layout] (const QString &icon, const QString &tip) {
      QToolButton *btn = new QToolButton (_find_bar);

      btn->setIcon (utilIcon (icon));
      btn->setToolTip (tip);
      btn->setAutoRaise (true);
      layout->addWidget (btn);
      return btn;
      };

   connect (button ("up", tr ("The place before (Shift+Enter)")),
            &QToolButton::clicked, this, &Viewerwindow::findPrevious);
   connect (button ("down", tr ("The next place (Enter)")),
            &QToolButton::clicked, this, &Viewerwindow::findNext);
   connect (button ("cancel", tr ("Stop finding (Esc)")),
            &QToolButton::clicked, this, &Viewerwindow::hideFind);

   _find_timer = new QTimer (this);
   _find_timer->setSingleShot (true);
   _find_timer->setInterval (find_delay);
   connect (_find_timer, &QTimer::timeout, this, [this] () {
      find (_find_edit->text ());
      });
   connect (_find_edit, &QLineEdit::textEdited, this,
            &Viewerwindow::findTyped);
   connect (_find_edit, &QLineEdit::returnPressed, this, [this] () {
      // a search not yet started is started, rather than moved through
      if (_find_timer->isActive ()
          || _doc->findText () != _find_edit->text ().simplified ())
         {
         _find_timer->stop ();
         find (_find_edit->text ());
         return;
         }
      if (QApplication::keyboardModifiers () & Qt::ShiftModifier)
         findPrevious ();
      else
         findNext ();
      });

   _find_bar->hide ();
   return _find_bar;
   }


void Viewerwindow::setOpen (bool open)
   {
   for (QAction *act : _need_file)
      act->setEnabled (open);
   _page_edit->setEnabled (open);
   _zoom->setEnabled (open);
   _stack->setCurrentWidget (open ? (QWidget *) _pages : _message);
   if (!open)
      {
      _page_edit->clear ();
      _page_count->clear ();
      _thumbs->clear ();
      hideFind ();
      }
   }


void Viewerwindow::showMessage (const QString &text)
   {
   _message->setText (text);
   _stack->setCurrentWidget (_message);
   }


void Viewerwindow::updateTitle ()
   {
   QString name = QFileInfo (_doc->path ()).fileName ();

   setWindowFilePath (_doc->path ());
   setWindowTitle (name.isEmpty () ? tr ("Paperman Viewer")
                   : tr ("%1 - Paperman Viewer").arg (name));
   }


bool Viewerwindow::openFile (const QString &path)
   {
   QString error;
   bool ok;

   _asked = true;
   hideFind ();
   QApplication::setOverrideCursor (Qt::WaitCursor);
   ok = _doc->open (path, error);
   QApplication::restoreOverrideCursor ();
   updateTitle ();
   if (!ok)
      {
      setOpen (false);
      showMessage (tr ("%1 cannot be shown.\n\n%2")
                   .arg (QFileInfo (path).fileName (), error));
      return false;
      }

   QSettings ().setValue ("viewer/folder", QFileInfo (path).absolutePath ());
   setOpen (true);
   _page_count->setText (tr ("of %1").arg (_doc->pageCount ()));
   _page_edit->setValidator (new QIntValidator (1, _doc->pageCount (),
                                                _page_edit));
   fillThumbs ();
   _pages->reset ();
   pageChanged (_pages->currentPage ());
   showZoom ();
   _pages->setFocus ();
   return true;
   }


QString Viewerwindow::path () const
   {
   return _doc->path ();
   }


Viewerwindow *Viewerwindow::showFile (const QString &path)
   {
   Viewerwindow *win = nullptr;

   for (QWidget *widget : QApplication::topLevelWidgets ())
      {
      Viewerwindow *each = qobject_cast<Viewerwindow *> (widget);

      // one which has shown nothing, not even why a file cannot be
      if (each && each->isVisible () && !each->_asked)
         {
         win = each;
         break;
         }
      }
   if (!win)
      {
      win = new Viewerwindow;
      win->show ();
      }
   win->openFile (path);
   win->raise ();
   win->activateWindow ();
   return win;
   }


bool Viewerfileopen::eventFilter (QObject *watched, QEvent *event)
   {
   if (event->type () == QEvent::FileOpen)
      {
      QString path = static_cast<QFileOpenEvent *> (event)->file ();

      if (!path.isEmpty ())
         {
         Viewerwindow::showFile (path);
         return true;
         }
      }
   return QObject::eventFilter (watched, event);
   }


void Viewerwindow::fillThumbs ()
   {
   int count = _doc->pageCount ();
   double widest = 0;

   _thumbs->clear ();
   for (int page = 0; page < count; page++)
      widest = std::max (widest, _doc->pageSize (page).width ());

   for (int page = 0; page < count; page++)
      {
      QSizeF pts = _doc->pageSize (page);
      int width = widest > 0 ? qRound (thumb_width * pts.width () / widest)
                             : thumb_width;
      int height = pts.width () > 0
         ? qRound (width * pts.height () / pts.width ()) : width;
      QPixmap blank (std::max (width, 8), std::max (height, 8));
      QString name = _doc->pageName (page);
      QListWidgetItem *item = new QListWidgetItem (_thumbs);

      blank.fill (Qt::white);
      item->setIcon (QIcon (blank));
      item->setText (name.isEmpty () ? QString::number (page + 1)
                     : QString ("%1  %2").arg (page + 1).arg (name));
      item->setData (Qt::UserRole, QSize (width, height));
      item->setTextAlignment (Qt::AlignHCenter);
      }
   QTimer::singleShot (0, this, &Viewerwindow::thumbsScrolled);
   }


void Viewerwindow::thumbsScrolled ()
   {
   if (!_thumbs->isVisible () || !_doc->isOpen ())
      return;

   QRect seen = _thumbs->viewport ()->rect ();
   double dpr = devicePixelRatioF ();

   // from the bottom up, since the newest request is drawn first
   _doc->dropRequests (Viewerdoc::Kind_thumb);
   for (int row = _thumbs->count () - 1; row >= 0; row--)
      {
      QListWidgetItem *item = _thumbs->item (row);

      if (!_thumbs->visualItemRect (item).intersects (seen))
         continue;
      if (!_doc->image (row, Viewerdoc::Kind_thumb).isNull ())
         continue;
      QSize size = item->data (Qt::UserRole).toSize ();

      _doc->request (row, qRound (size.width () * dpr),
                     Viewerdoc::Kind_thumb);
      }
   }


void Viewerwindow::thumbRendered (int page, int kind)
   {
   if (kind != Viewerdoc::Kind_thumb || page >= _thumbs->count ())
      return;

   QListWidgetItem *item = _thumbs->item (page);
   QSize size = item->data (Qt::UserRole).toSize ();
   QImage image = _doc->image (page, Viewerdoc::Kind_thumb);
   double dpr = devicePixelRatioF ();
   QPixmap pixmap (size * dpr);

   pixmap.setDevicePixelRatio (dpr);
   pixmap.fill (Qt::white);

   QPainter painter (&pixmap);

   painter.setRenderHint (QPainter::SmoothPixmapTransform);
   painter.drawImage (QRect (QPoint (0, 0), size), image);
   painter.setPen (QColor (0, 0, 0, 60));
   painter.drawRect (QRect (QPoint (0, 0), size - QSize (1, 1)));
   painter.end ();
   item->setIcon (QIcon (pixmap));
   }


void Viewerwindow::thumbChosen ()
   {
   QList<QListWidgetItem *> items = _thumbs->selectedItems ();

   if (items.isEmpty ())
      return;

   int page = _thumbs->row (items.first ());

   if (page != _pages->currentPage ())
      _pages->goToPage (page);
   }


void Viewerwindow::pageChanged (int page)
   {
   if (page < 0)
      return;
   _page_edit->setText (QString::number (page + 1));
   if (page < _thumbs->count ())
      {
      QListWidgetItem *item = _thumbs->item (page);
      bool block = _thumbs->blockSignals (true);

      _thumbs->setCurrentItem (item);
      _thumbs->scrollToItem (item);
      _thumbs->blockSignals (block);
      }
   }


void Viewerwindow::pageEntered ()
   {
   int page = _page_edit->text ().toInt () - 1;

   if (page >= 0 && page < _doc->pageCount ())
      _pages->goToPage (page);
   else
      pageChanged (_pages->currentPage ());
   _pages->setFocus ();
   }


void Viewerwindow::zoomChosen (int index)
   {
   if (index == ZOOM_fit_width)
      _pages->setFit (Viewerpages::Fit_width);
   else if (index == ZOOM_fit_page)
      _pages->setFit (Viewerpages::Fit_page);
   else if (index >= ZOOM_first_size)
      _pages->setZoom (_zoom->itemData (index).toInt () / 100.0);
   _pages->setFocus ();
   }


void Viewerwindow::zoomTyped ()
   {
   QString text = _zoom->lineEdit ()->text ();
   bool ok;
   double percent = text.remove ('%').trimmed ().toDouble (&ok);

   if (ok && percent >= 5 && percent <= 3200)
      _pages->setZoom (percent / 100);
   showZoom ();
   _pages->setFocus ();
   }


void Viewerwindow::showZoom ()
   {
   switch (_pages->fit ())
      {
      case Viewerpages::Fit_width :
         _zoom->setCurrentIndex (ZOOM_fit_width);
         break;
      case Viewerpages::Fit_page :
         _zoom->setCurrentIndex (ZOOM_fit_page);
         break;
      case Viewerpages::Fit_none :
         _zoom->setCurrentIndex (-1);
         _zoom->setEditText (QString ("%1%")
                             .arg (qRound (_pages->zoom () * 100)));
         break;
      }

   const QVector<double> &steps = Viewerpages::zoomSteps ();

   _act_zoom_in->setEnabled (_doc->isOpen ()
                             && _pages->zoom () < steps.last () * 0.99);
   _act_zoom_out->setEnabled (_doc->isOpen ()
                              && _pages->zoom () > steps.first () * 1.01);
   }


void Viewerwindow::chooseFile ()
   {
   QString dir = _doc->isOpen () ? QFileInfo (_doc->path ()).absolutePath ()
      : QSettings ().value ("viewer/folder").toString ();
   QString path = QFileDialog::getOpenFileName (this, tr ("Open"), dir,
                                                Viewerdoc::fileFilter ());

   if (!path.isEmpty ())
      openFile (path);
   }


bool Viewerwindow::printTo (QPrinter *printer, int from, int to)
   {
   QPainter painter;

   if (!painter.begin (printer))
      return false;
   for (int page = from; page <= to; page++)
      {
      QRect area = painter.viewport ();
      QSizeF pts = _doc->pageSize (page);
      bool wide = pts.width () > pts.height ();
      bool turn = wide != (area.width () > area.height ());
      QSizeF shown = turn ? pts.transposed () : pts;
      QSize fit = shown.scaled (area.size (), Qt::KeepAspectRatio).toSize ();

      // no more pixels than the printer can put on the paper
      int width = std::min (turn ? fit.height () : fit.width (), 4000);
      QImage image = _doc->renderNow (page, width);

      if (page != from)
         printer->newPage ();
      if (image.isNull ())
         continue;
      painter.save ();
      painter.translate (area.center ());
      if (turn)
         painter.rotate (90);
      QSize upright = turn ? fit.transposed () : fit;

      painter.drawImage (QRect (-upright.width () / 2, -upright.height () / 2,
                                upright.width (), upright.height ()),
                         image);
      painter.restore ();
      }
   return painter.end ();
   }


void Viewerwindow::print ()
   {
   QPrinter printer (QPrinter::HighResolution);
   int count = _doc->pageCount ();

   printer.setDocName (QFileInfo (_doc->path ()).completeBaseName ());
   printer.setFromTo (1, count);

   QPrintDialog dialog (&printer, this);

   dialog.setMinMax (1, count);
   dialog.setOption (QAbstractPrintDialog::PrintCurrentPage);
   if (dialog.exec () != QDialog::Accepted)
      return;

   int from = 0, to = count - 1;

   switch (printer.printRange ())
      {
      case QPrinter::PageRange :
         from = std::max (printer.fromPage (), 1) - 1;
         to = std::min (printer.toPage (), count) - 1;
         break;
      case QPrinter::CurrentPage :
         from = to = std::max (_pages->currentPage (), 0);
         break;
      default :
         break;
      }

   QApplication::setOverrideCursor (Qt::WaitCursor);
   bool ok = printTo (&printer, from, to);
   QApplication::restoreOverrideCursor ();
   if (!ok)
      QMessageBox::warning (this, tr ("Print"),
                            tr ("The pages could not be printed"));
   }


void Viewerwindow::saveAsPdf ()
   {
   QFileInfo fi (_doc->path ());
   QString dest = QFileDialog::getSaveFileName (this, tr ("Save as PDF"),
      fi.absolutePath () + "/" + fi.completeBaseName () + ".pdf",
      tr ("PDFs (*.pdf)"));
   QString error;
   bool ok;

   if (dest.isEmpty ())
      return;
   if (QFileInfo (dest).suffix ().isEmpty ())
      dest += ".pdf";
   QApplication::setOverrideCursor (Qt::WaitCursor);
   ok = _doc->savePdf (dest, error);
   QApplication::restoreOverrideCursor ();
   if (!ok)
      QMessageBox::warning (this, tr ("Save as PDF"),
                            tr ("%1 could not be saved.\n\n%2")
                            .arg (QFileInfo (dest).fileName (), error));
   }


void Viewerwindow::showProperties ()
   {
   QDialog dialog (this);
   QVBoxLayout *layout = new QVBoxLayout (&dialog);
   QFormLayout *form = new QFormLayout;
   QDialogButtonBox *buttons = new QDialogButtonBox (QDialogButtonBox::Close,
                                                     &dialog);

   dialog.setWindowTitle (tr ("Properties"));
   form->setFieldGrowthPolicy (QFormLayout::AllNonFixedFieldsGrow);
   for (const auto &prop : _doc->properties ())
      {
      QLabel *value = new QLabel (prop.second, &dialog);

      value->setTextInteractionFlags (Qt::TextSelectableByMouse);
      value->setWordWrap (true);
      form->addRow (prop.first + ":", value);
      }
   layout->addLayout (form);
   layout->addWidget (buttons);
   connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
   dialog.resize (480, dialog.sizeHint ().height ());
   dialog.exec ();
   }


void Viewerwindow::showAbout ()
   {
   QMessageBox::about (this, tr ("About Paperman Viewer"),
      tr ("<h3>Paperman Viewer %1</h3>"
          "<p>Shows the pages of Paperman stacks, PDFs and images.</p>"
          "<p>Paperman Viewer is part of Paperman, an electronic filing "
          "cabinet: <a href=\"https://getpaperman.com\">getpaperman.com</a>"
          "</p>").arg (CONFIG_version_str));
   }


void Viewerwindow::toggleFullScreen ()
   {
   setWindowState (windowState () ^ Qt::WindowFullScreen);
   }


void Viewerwindow::showFind ()
   {
   if (!_doc->isOpen ())
      return;
   _find_bar->show ();
   _find_edit->setFocus ();
   _find_edit->selectAll ();
   }


void Viewerwindow::hideFind ()
   {
   _find_timer->stop ();
   _find_bar->hide ();
   _doc->clearFind ();
   _pages->setCurrentHit (-1);
   _find_status->clear ();
   _pages->setFocus ();
   }


void Viewerwindow::findTyped ()
   {
   _find_timer->start ();
   }


void Viewerwindow::find (const QString &text)
   {
   _find_moved = false;
   _pages->setCurrentHit (-1);
   _doc->find (text);
   findFound ();
   }


void Viewerwindow::findFound ()
   {
   const QList<Viewerhit> &hits = _doc->hits ();

   // the first place from the page being looked at, until one is chosen
   if (!_find_moved && !hits.isEmpty ())
      {
      int page = std::max (_pages->currentPage (), 0);
      int pick = 0;

      while (pick < hits.size () && hits [pick].page < page)
         pick++;

      /* the pages are not looked at in order, so a place is the first
         only once every page from here up to it has been looked at */
      int upto = pick < hits.size () ? hits [pick].page : _doc->pageCount ();

      for (int pg = page; pick != -1 && pg < upto; pg++)
         if (!_doc->searched (pg))
            pick = -1;

      // only once every page before the end is looked at is it the first
      if (pick == hits.size ())
         pick = _doc->finding () ? -1 : 0;
      if (pick != -1 && pick != _pages->currentHit ())
         _pages->setCurrentHit (pick);
      }
   _find_status->setText (findStatus ());
   }


QString Viewerwindow::findStatus () const
   {
   int count = _doc->hits ().size ();
   int at = _pages->currentHit ();

   if (_doc->findText ().isEmpty ())
      return QString ();
   if (!count)
      return _doc->finding () ? tr ("Looking...") : tr ("Not found");
   if (at == -1)
      return tr ("%n found", "", count);
   return _doc->finding () ? tr ("%1 of %2 so far").arg (at + 1).arg (count)
                           : tr ("%1 of %2").arg (at + 1).arg (count);
   }


void Viewerwindow::findNext ()
   {
   int count = _doc->hits ().size ();

   if (!count)
      return;
   _find_moved = true;
   _pages->setCurrentHit ((_pages->currentHit () + 1) % count);
   _find_status->setText (findStatus ());
   }


void Viewerwindow::findPrevious ()
   {
   int count = _doc->hits ().size ();

   if (!count)
      return;
   _find_moved = true;
   _pages->setCurrentHit ((_pages->currentHit () - 1 + count) % count);
   _find_status->setText (findStatus ());
   }


void Viewerwindow::keyPressEvent (QKeyEvent *event)
   {
   if (event->key () == Qt::Key_Escape)
      {
      if (_find_bar->isVisible ())
         {
         hideFind ();
         return;
         }
      if (windowState () & Qt::WindowFullScreen)
         {
         toggleFullScreen ();
         return;
         }
      }
   QMainWindow::keyPressEvent (event);
   }


void Viewerwindow::closeEvent (QCloseEvent *event)
   {
   QSettings settings;

   settings.setValue ("viewer/geometry", saveGeometry ());
   settings.setValue ("viewer/sidebar", _act_sidebar->isChecked ());
   settings.setValue ("viewer/split", _split->saveState ());
   QMainWindow::closeEvent (event);
   }


/* the first local file which can be shown, from what is dragged */
static QString droppedFile (const QMimeData *mime)
   {
   if (!mime->hasUrls ())
      return QString ();
   for (const QUrl &url : mime->urls ())
      if (url.isLocalFile () && Viewerdoc::canView (url.toLocalFile ()))
         return url.toLocalFile ();
   return QString ();
   }


void Viewerwindow::dragEnterEvent (QDragEnterEvent *event)
   {
   if (!droppedFile (event->mimeData ()).isEmpty ())
      event->acceptProposedAction ();
   }


void Viewerwindow::dropEvent (QDropEvent *event)
   {
   QString path = droppedFile (event->mimeData ());

   if (path.isEmpty ())
      return;
   event->acceptProposedAction ();
   openFile (path);
   }
