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


#include <stdarg.h>
#include <stdlib.h>
#include <limits.h>

#include <memory>

#include "config.h"

#include <QSettings>
#include <QTimer>
#include <QDebug>
#include <time.h>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QtGlobal>
#include <QShortcut>
#if QT_VERSION >= 0x050000
#include <QtPrintSupport/QPrintDialog>
#include <QtPrintSupport/QPrinter>
#else
#include <QPrintDialog>
#include <QPrinter>
#endif

#include "qapplication.h"
#include "qdatetime.h"
#include "devicesettings.h"
#include "qdir.h"
#include "qmessagebox.h"
#include "qpainter.h"
#include "scanneroptions.h"
#include "papersizes.h"
#include "qscanner.h"
#include "scannerchooser.h"
#include "scanstatus.h"
#include "qtimer.h"
#include "xmlconfig.h"

#include "desktopmodel.h"
#include "desktopview.h"
#include "desktopwidget.h"

#include "err.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "desk.h"
#include "maxview.h"
#include "op.h"
#include "options.h"
#include "paperstack.h"
#include "pagewidget.h"
#include "printopt.h"
#include "pscan.h"
#include "camerapanel.h"
#include "camerapages.h"
#include "camerascan.h"
#include "ocrreader.h"
#include "utils.h"
#include "ui_printopt.h"

Mainwidget *Mainwidget::_singleton = nullptr;


/* The settings kept in the config file which are not there yet, as when
   the program is first run, and for those it did not know when it last
   wrote the file */
static void setConfigDefaults (void)
   {
   xmlConfig->setStringValue ("LAST_DEVICE", "");
   xmlConfig->setStringValue ("LAST_DEVICE_VENDOR", "");
   xmlConfig->setStringValue ("LAST_DEVICE_MODEL", "");
   xmlConfig->setStringValue ("LAST_DEVICE_TYPE", "");
   xmlConfig->setIntValue ("DEVICE_QUERY", 0);
   xmlConfig->setBoolValue ("SCAN_USE_JPEG", true);
   xmlConfig->setIntValue ("SCAN_SINGLE", 0);
   xmlConfig->setIntValue ("SCAN_BLANK", 0);
   xmlConfig->setIntValue ("SCAN_BLANK_THRESHOLD", 500);
   xmlConfig->setIntValue ("SCAN_STACK_COUNT", 0);
   }

/* the version of the format of the file of scan settings, which is written
   into it; it has not changed since the file was first kept */
static const char *const config_version = "0.3";


Mainwidget::Mainwidget (QWidget *parent, const char *name)
      : QStackedWidget (parent)
   {
   setObjectName(name);
   if (!xmlConfig)
      new XmlConfig ();
   xmlConfig->setVersion(config_version);
   xmlConfig->setFilePath(QDir::homePath()+
                      "/.maxview/maxview_config.xml");

   QDir dir;

   qRegisterMetaType<SANE_Status>("SANE_Status");
   qRegisterMetaType<const Filepage *>("const Filepage*");

   QString dirname = QDir::homePath()+ "/.maxview";
   dir.mkdir(dirname);
   utilSetDirGroup(dirname);

   xmlConfig->setCreator("MaxView");

   setConfigDefaults ();

   xmlConfig->readConfigFile();
   _smooth = xmlConfig->boolValue ("DISPLAY_SMOOTH");

   setMinimumSize (200, 200);
   _desktop = new Desktopwidget (this);
   _page = new Pagewidget (_desktop->getModelconv (), "mainwidget/", this);
   _page->init ();
//    _page->setSmoothing (_smooth);
   _page->setSmoothing (false);
   _scanner = 0;
   _scanDialog = 0;
   _sizes = nullptr;
   _pscan = 0;
   _options = 0;
   _ocr_reader = new OcrReader (this);
   _scanning = false;
   _scan_waiting = false;
   _scan_ok = false;
   _scan_pages = 0;
   _scan_first_page = -1;
   _scan_rate_timer = new QTimer (this);
   _scan_rate_timer->setInterval (1000);
   connect (_scan_rate_timer, &QTimer::timeout, this,
            [this] () { updateScanRate (); checkScanStall (); });
   _console = false;
//    _stack = 0;

   addWidget (_desktop);
   addWidget (_page);

   // show a page's text once it has been read
   connect (_ocr_reader, &OcrReader::pageRead, _page, &Pagewidget::slotPageRead);
   connect (_ocr_reader, &OcrReader::pageRead, _desktop->getPagewidget (),
            &Pagewidget::slotPageRead);
   _contents = _desktop->getModel ();
   _view = _desktop->getView ();

   /* A stack waiting to be read outlasts the File which the desktop has
      for it, so the reader asks for that File by the stack's path, is told
      when a stack moves, and carries on after a restart with what was
      left. Start-up is left to finish first */
   _ocr_reader->setFinder ([this] (const QString &pathname) {
      return _contents->fileForPath (pathname);
   });
   /* a page which is turned or cropped loses its words, as they are no
      longer where they were: read it again, where pages are read at all */
   connect (_contents, &Desktopmodel::pageContentChanged, _ocr_reader,
            [this] (const QModelIndex &index, int pagenum) {
      File *file = index.isValid () ? _contents->getFile (index) : nullptr;

      if (!file || !OcrReader::enabled () || !OcrReader::rereadingAllowed ()
          || !_contents->keepsOcr (file))
         return;
      if (pagenum < 0)
         _ocr_reader->addFile (file);
      else
         _ocr_reader->addPage (file, pagenum);
   });

   // what the reader reads goes in the record of activity, a stack at a time
   connect (_ocr_reader, &OcrReader::stackRead, this,
            [this] (const QString &pathname, int pages) {
      Activity act;

      act.action = Activity::A_read;
      act.who = Activity::W_reader;
      act.path = pathname;
      act.count = pages;
      _contents->recordActivity (act);
   });
   connect (_contents, &Desktopmodel::stackMoved, _ocr_reader,
            &OcrReader::stackMoved);
   _ocr_reader->setRemembered (true);
   QTimer::singleShot (kRestoreDelayMs, _ocr_reader, [this] () {
      if (OcrReader::enabled ())
         _ocr_reader->restore ();
   });

   connect (_desktop, SIGNAL (showPage (const QModelIndex &)),
      this, SLOT (showPage (const QModelIndex &)));
   connect (_desktop->getModel (),
      SIGNAL (pageContentChanged (const QModelIndex &, int)),
      this, SLOT (slotPageContentChanged (const QModelIndex &, int)));
   connect (_desktop->getModel (), &Desktopmodel::pagePropsChanged, _page,
            &Pagewidget::slotPagePropsChanged);

   connect (_page->_returnToDesktop, SIGNAL (triggered()), this, SLOT (showDesktop ()));

   _watchButtons = false;
   _buttonFails = 0;
   _buttonTimer = new QTimer (this);
   connect (_buttonTimer, SIGNAL(timeout()), this, SLOT (checkButtons()));
   _buttonTimer->start (500); // check buttons twice each second

   _singleton = this;
   }

Mainwidget *Mainwidget::singleton()
{
   return _singleton;
}

/* Leave a scan whose thread is still in the back end, with the scanner it
   is using, to be tidied once the thread comes back. If Paperman has gone
   by then, the process is not running the event loop and nothing is
   tidied, which does not matter: see Mainwindow::runGui() */
static void orphanScan (Paperscan *scan, QScanner *scanner)
   {
   auto once = std::make_shared<QAtomicInt> (0);
   auto tidy = [scan, scanner, once] () {
      if (!once->testAndSetOrdered (0, 1))
         return;
      scan->wait ();
      delete scan;
      if (scanner)
         {
         scanner->exitWithin (Mainwidget::kQuitWaitMs);
         delete scanner;
         }
      QScanner::noteCallsLeft (-1);
   };

   QObject::connect (scan, &QThread::finished, qApp, tidy);

   // it may have finished before it could say so to anyone
   if (!scan->isRunning ())
      tidy ();
   }


Mainwidget::~Mainwidget ()
   {
   delete _desktop;
   if (_stuck_scan)
      {
      disconnect (_stuck_scan, nullptr, this, nullptr);
      orphanScan (_stuck_scan, _scanner);
      _stuck_scan = nullptr;
      _scanner = nullptr;
      }

   /* A scanner which has stopped answering holds sane_close() up for as
      long as its timeout, since closing sends it a command. Give up on
      it after a while rather than leave the window gone and Paperman
      still there */
   else if (_scanner)
      {
      _scanner->exitWithin (kQuitWaitMs);
      delete _scanner;
      }
   if (_scanDialog)
      delete _scanDialog;
   }


void Mainwidget::closing (void)
   {
   /* End a scan before Paperman goes, keeping the pages it has. Waiting
      for it to finish the batch could take minutes, so cut short what
      the scanner is doing, as far as the back end allows, and give up
      on it altogether if it has not ended in a while: the window is
      closing inside the loop scanInto() runs, which goes on until then */
   if (_scanning && !_quitting)
      {
      _scan->endScan ();
      _scanner->interrupt ();
      giveUpAfter (kQuitWaitMs);
      }
   _quitting = true;

   // keep what the camera has taken, and let go of the camera
   if (_camera_panel)
      _camera_panel->closing ();
   cameraDone ();

   _desktop->closing ();
   _page->closing ();
   if (_pscan)
      _pscan->closing ();

   /* so that it opens again next time, where it was.  Only the first
      time: quitting has Qt close each window, the dialogue perhaps before
      the main window, which saves its settings again as it closes */
   if (!_pscanNoted)
      QSettings ().setValue ("pscan/open", _pscan && _pscan->isVisible ());
   _pscanNoted = true;
   }


void Mainwidget::reopenPscan (int tries)
   {
   if (utilHeadless () || !QSettings ().value ("pscan/open").toBool ()
       || (_pscan && _pscan->isVisible ()))
      return;

   // only with the scanner used last, which may not be there now
   if (!_scanner)
      {
      ScannerChooser chooser;

      if (!chooser.openLast ())
         {
         if (tries > 1)
            QTimer::singleShot (kReopenRetryMs, this, [this, tries] () {
               reopenPscan (tries - 1);
            });
         else
            qInfo () << "Mainwidget: not opening the scan dialogue, as the"
                     << "scanner"
                     << (xmlConfig ? xmlConfig->stringValue ("LAST_DEVICE")
                                   : QString ())
                     << "cannot be opened";
         return;
         }
      _scanner = chooser.takeScanner ();
      connectScanner ();
      }
   pscan ();
   }


void Mainwidget::checkButtons (void)
   {
   int buttons;

   if (!_watchButtons || !_scanner)
      {
      _buttonFails = 0;
      return;
      }
   buttons = _scanner->checkButtons ();
   if (buttons == INT_MIN && _scanner->isOpen ())
      {
      /* This runs on the GUI thread. A scanner which is not answering
         holds it up for a USB timeout each time, so leave the buttons
         alone until the next scan once it has missed a few in a row */
      if (++_buttonFails >= QScanner::kButtonFailLimit)
         {
         _watchButtons = false;
         _buttonFails = 0;
         }
      return;
      }
   _buttonFails = 0;
   if (buttons > 0 && (buttons & 1)) // scan
      scan ();
   }


void Mainwidget::saveSettings (void)
   {
   if (_scanner)
      DeviceSettings::save (_scanner, DeviceSettings::last);
   }

bool Mainwidget::complain(err_info *err)
{
   /* the user asked for it to stop, so need not be told that it did by
      a window which has to be dismissed */
   if (err && err->errnum == ERR_operation_cancelled1)
      emit newContents (tr ("Stopped"));
   else if (err)
      warn ("Paperman", err->errstr);

   return err != nullptr;
}


void Mainwidget::warn (const QString &title, const QString &msg)
{
   if (utilHeadless ())
      qWarning () << qPrintable (title) << ":" << qPrintable (msg);
   else
      QMessageBox::warning (0, title, msg);
}


void Mainwidget::inform (const QString &title, const QString &msg)
{
   if (utilHeadless ())
      qInfo () << qPrintable (title) << ":" << qPrintable (msg);
   else
      QMessageBox::information (this, title, msg);
}

void Mainwidget::showPage (const QModelIndex &index, bool delay_smoothing)
   {
   // TODO: Work out whether delay_smoothing is needed
   //delay_smoothing = delay_smoothing;
   UNUSED(delay_smoothing);
#if 0
   if (!f->max)
      {
      err_info *err;

      err = maxdesk->ensureMax (f);
      if (err)
         QMessageBox::warning (0, "File Unreadable",
               err->errstr);
      }
   else
   switch (max_get_type (f->max))
      {
      case FILET_max :
         raiseWidget (1);
         _page->showPage (maxdesk, f, delay_smoothing);
         break;

      case FILET_pdf :
      default :
         maxdesk->viewFile (f);
         break;
      }
#endif
   if (!currentIndex ())
      qCDebug (logView).noquote () << "view: showing the pages of a stack";
   setCurrentIndex(1);
//    _page->showPage (index.model (), index, delay_smoothing);
   _page->showPages (index.model (), index, 0, -1, -1);
   }


void Mainwidget::showDesktop ()
   {
   if (currentIndex())
      {
      qCDebug (logView).noquote () << "view: back to the desktop";
      setCurrentIndex(0);
      }
   }


void Mainwidget::pageLeft (void)
   {
   if (currentWidget() == _desktop)
      _desktop->pageLeft ();
   else
      _page->pageLeft ();
   }


void Mainwidget::pageRight (void)
   {
   if (currentWidget () == _desktop)
      _desktop->pageRight ();
   else
      _page->pageRight ();
   }


void Mainwidget::stackLeft (void)
   {
   QModelIndex index;

   _desktop->stackLeft ();
   if (currentWidget () == _page && _desktop->getCurrentFile (index))
      showPage (index, true);
   }


void Mainwidget::stackRight (void)
   {
   QModelIndex index;

   _desktop->stackRight ();
   if (currentWidget () == _page && _desktop->getCurrentFile (index))
      showPage (index, true);
   }


bool Mainwidget::ensureScanner (void)
   {
   if (!_scanner)
      {
      ScannerChooser chooser;
      bool open = chooser.openLast ();
      QString last = chooser.lastScanner ();

      /* the scanner used last may just be turned off, which is more
         likely than that another is wanted */
      while (!open && !last.isEmpty () && !utilHeadless ())
         {
         ScanStatus::Answer answer = ScanStatus::askScannerOn (this, last,
                                                               true);

         if (answer == ScanStatus::Cancel)
            return false;
         if (answer == ScanStatus::Choose)
            break;
         open = chooser.openLast ();
         }
      if (open)
         _scanner = chooser.takeScanner ();
      else if (utilHeadless ())
         {
         // there is no one to choose from a dialog
         warn ("Scanner Problem", "No scanner selected: use --device");
         return false;
         }
      else if (chooser.exec () == QDialog::Accepted)
         _scanner = chooser.takeScanner ();
      if (_pscan)
         _pscan->scannerChanged (_scanner);
      if (_scanner)
         {
         connectScanner ();
         }
      else
         {
         warn ("Scanner Problem", "Scanner not selected");
         return false;
         }
      }
   _watchButtons = true;
   return true;
   }


static QString getDefaultStackName (void)
   {
   return QString ("");
   }


/* the resolution to record for a camera's pages: a camera has none,
   since that depends on how far it is from the page, so one is assumed */
static int cameraDpi (void)
   {
   return qBound (25, QSettings ().value ("camera/dpi", 300).toInt (), 4800);
   }


static QString getDefaultPageName (void)
   {
   return QDate::currentDate ().toString ("d_MMMM_yyyy_");
   }


void Mainwidget::updatePscan ()
   {
   if (_pscan)
      _pscan->checkEnabled (_scanning, _scan_waiting,
                            _stuck_scan != nullptr);
   }


void Mainwidget::scanIntoPath(const QString &path)
{
   _desktop->dirIndexLater(path, this, [this, path](const QModelIndex &ind) {
      if (ind.isValid())
         scanInto(ind);
      else
         QMessageBox::warning(this, "Paperman",
                              tr("Cannot find the folder %1").arg(path));
   });
}

QModelIndex Mainwidget::getDirIndex(const QString& dir_path)
{
   return _desktop->getDirIndex(dir_path);
}

bool Mainwidget::newDir(const QString& dir_path, QModelIndex& ind)
{
   return _desktop->newDir(dir_path, ind);
}

void Mainwidget::selectDir(const QString& dir_path)
{
   QModelIndex ind = _desktop->findDir(dir_path);
   _desktop->selectDir(ind);
}

/* A scanner which is turned off and on again, or unplugged and plugged
   in again, needs opening afresh, which is tried without asking. If it
   cannot be found, the person is asked whether it is on, and can try
   again. One which is found, yet still cannot be reached, is there but
   not answering, as a misfeed can leave it: that is for the person to
   put right at the scanner, so it is not asked about */
void Mainwidget::scanInto (QModelIndex target)
   {
   bool found = false;

   while (scanOnce (target))
      {
      if (found)
         {
         if (utilHeadless ())
            warn ("Scanner Problem", stuckText ());
         else
            slotScanProblem (stuckText ());
         break;
         }
      if (!findScanner ())
         break;
      found = true;
      }
   }


QString Mainwidget::stuckText (void)
   {
   return tr ("The scanner is not answering: check for a misfeed, clear "
              "the paper path and start the scan again");
   }


bool Mainwidget::findScanner (void)
   {
   if (reopenScanner ())
      return true;
   for (;;)
      {
      if (utilHeadless ())
         {
         warn ("Scanner Problem",
               "Cannot reach the scanner: is it turned on and connected?");
         return false;
         }
      progress (tr ("Cannot reach the scanner"));
      QString name = QString ("%1 %2").arg (_scanner->vendor (),
                                            _scanner->model ()).simplified ();

      if (ScanStatus::askScannerOn (this, name, false) != ScanStatus::Retry)
         return false;
      if (reopenScanner ())
         return true;
      }
   }


bool Mainwidget::reopenScanner (void)
   {
   progress (tr ("Looking for the scanner..."));
   QApplication::setOverrideCursor (Qt::WaitCursor);
   bool ok = _scanner->reconnect ();
   QApplication::restoreOverrideCursor ();

   progress (QString ());
   if (ok)
      scannerReopened ();
   return ok;
   }


void Mainwidget::scannerReopened (void)
   {
   /* the option window is built from the old SANE handle's options:
      tear it down and rebuild against the new handle, then push the
      active preset so the scanner does not revert to defaults */
   if (_scanDialog)
      {
      dropScanDialog ();
      setupScanDialog ();
      }
   if (_pscan)
      _pscan->reapplyCurrentPreset ();
   }


bool Mainwidget::scanOnce (QModelIndex target)
   {
   SANE_Status status;
   SANE_Parameters parameters;
   QString stack_name = getDefaultStackName ();
   QString page_name = getDefaultPageName ();

   // cannot support more than one scan job at a time (yet)
   if (_scanning)
      return false;

   // nor one while the camera has a stack open
   if (_camera_scan)
      {
      progress (tr ("The camera has a stack open: press Done or Cancel "
                    "in the camera panel first"));
      return false;
      }

   /* a scan left in the back end has the scanner until it comes back,
      and the back end takes one call at a time */
   if (_stuck_scan)
      {
      progress (tr ("The scanner has not answered since the last scan: "
                    "wait for it, or turn it off and on again"));
      return false;
      }

   if (!ensureScanner ())
      return false;
   _scan_lost = false;
   /* the mode must be set first, since JPEG is only offered in colour;
      anything --set names is left as set */
   applyScanOptions ();
   applySidewaysPageSize ();
   _scanner->useFastTransfer (_scan_options.keys ());

   // check resolution, etc.
   status = _scanner->getParameters(&parameters);
   if (status != SANE_STATUS_GOOD)
      {
      // Scanner handle may be stale (e.g. after a previous failed
      // reconnect). Try one reconnect before giving up.
      if (_scanner->reconnect ())
         {
         scannerReopened ();
         status = _scanner->getParameters(&parameters);
         }
      if (status != SANE_STATUS_GOOD)
         {
         warn ("Scanner Problem",
               "Could not get parameters - is the scanner connected?");
         restorePageSize ();
         return false;
         }
      }
   _watchButtons = false;

//    progress ("Starting...");
//    progressSize (0);
//    info ("");

   // get stack/page names from _pscan if available
   if (_pscan)
      {
      QString str;

      _pscan->scanStarting();
      str = _pscan->getStackName ();
      if (!str.isEmpty ())
         stack_name = str;
      str = _pscan->getPageName ();
      if (!str.isEmpty ())
         page_name = str;
      }

   if (target != QModelIndex())
        _desktop->selectDir(target);
   _scan_path = _desktop->getSelectedPath();

   /* on the heap, since a scan which the scanner stops answering may be
      left to finish on its own: see leaveScan() */
   Paperscan *scan = new Paperscan;

   connect (scan, SIGNAL (stackNew (const QString &)), this, SLOT (slotStackNew (const QString &)));
   connect (scan, SIGNAL (stackNewPage (const Filepage *, const QString &, const QString &)),
         this, SLOT (slotStackNewPage (const Filepage *, const QString &, const QString &)));
   connect (scan, SIGNAL (stackConfirm (void)), this, SLOT (slotStackConfirm (void)));
   connect (scan, SIGNAL (stackCancel (void)), this, SLOT (slotStackCancel (void)));
   connect (scan, SIGNAL (scanComplete (SANE_Status, const QString &, const err_info *)),
         this, SLOT (slotScanComplete (SANE_Status, const QString &, const err_info *)));
   connect (scan, SIGNAL (progress (const QString &)), this, SLOT (progress (const QString &)));
   connect (scan, SIGNAL (stackPageStarting (int, const PPage *)),
      this, SLOT (slotStackPageStarting (int, const PPage *)));
   connect (scan, SIGNAL (stackPageProgress (const PPage *)),
      this, SLOT (slotStackPageProgress (const PPage *)));
   connect (scan, SIGNAL (doubleFeedDetected (void)),
      this, SLOT (slotDoubleFeedDetected (void)));
   connect (scan, SIGNAL (scanProblem (const QString &)),
      this, SLOT (slotScanProblem (const QString &)));
   connect (scan, SIGNAL (scanWaiting (bool)),
      this, SLOT (slotScanWaiting (bool)));

   scan->setup (_scanner, stack_name, page_name);
   scan->start ();
   _scan = scan;
   _scanning = true;
   _scan_left = false;
   _scan_stalled = false;
   _scan_give_up_ms = -1;
   _scan_stack_open = false;
   _scan_stack_pages = 0;
   _scan_waiting = false;
   _scan_cancelling = false;
   _scan_ok = false;
   _scan_pages = 0;
   _scan_summary.clear ();
   _scan_stats.wall.start ();
   _scan_stats.gui_cpu = threadCpuSeconds ();
   _scan_stats.progress = 0;
   _scan_stats.max_behind = 0;
   _scan_page_times.clear ();
   _scan_first_page = -1;
   updateScanRate ();
   _scan_rate_timer->start ();
   updatePscan ();

   /* Wait for the scan to finish, processing events as they arrive. Block
      in WaitForMoreEvents rather than spinning on a bare processEvents(),
      which returns at once when the queue is empty and so pegs a whole CPU
      core for the entire scan. _buttonTimer wakes us at least twice a
      second, so _scanning is re-checked promptly even if a wake-up is
      missed. The scanning thread has no event loop of its own, so nothing
      needs delivering to it. */
   while (_scanning)
      {
      qApp->processEvents (QEventLoop::WaitForMoreEvents);
      if (_scanning && _scan_give_up_ms >= 0
          && _scan_give_up.hasExpired (_scan_give_up_ms))
         leaveScan ();
      }
   if (_scan_left)
      {
      // the thread still has the scanner, so leave it be
      _scan = 0;
      _scan_rate_timer->stop ();
      updatePscan ();
      return false;
      }

   /* scanComplete() is emitted from the thread just before it finishes,
      so it may still be running: destroying it now would abort */
   scan->wait ();
   if (getenv ("PAPERMAN_SCAN_STATS"))
      {
      double wall = _scan_stats.wall.elapsed () / 1000.0;
      double gui = threadCpuSeconds () - _scan_stats.gui_cpu;

      qint64 t_start, t_read, t_data, t_confirm;

      scan->phases (t_start, t_read, t_data, t_confirm);
      qWarning ("scan stats: %d sides in %.1fs (%.0f ms/side); display "
                "thread CPU %.2fs (%.0f%%), scanning thread CPU %.2fs "
                "(%.0f%%); display was behind the scanner by up to %d "
                "sides; scanner had up to %d images waiting; %d progress "
                "messages",
                _scan_pages, wall, _scan_pages ? wall * 1000 / _scan_pages : 0,
                gui, wall ? gui * 100 / wall : 0, scan->cpuSeconds (),
                wall ? scan->cpuSeconds () * 100 / wall : 0,
                _scan_stats.max_behind, scan->maxWaiting (),
                _scan_stats.progress);
      int n = _scan_pages ? _scan_pages : 1;
      qWarning ("scan phases per side: start (fetch and decode) %lld ms, "
                "read %lld ms, coverage %lld ms, confirm (turn and store) "
                "%lld ms",
                (long long) (t_start / n), (long long) (t_read / n),
                (long long) (t_data / n), (long long) (t_confirm / n));
      }
   _scan = 0;
   delete scan;
   restorePageSize ();
   /* leave the last rate showing, as a record of the scan */
   _scan_rate_timer->stop ();
//    qDebug () << "scan complete";
   _watchButtons = true;
   updatePscan ();
   return _scan_lost;
   }


void Mainwidget::scan(void)
{
   scanInto(QModelIndex());
}


/* Sheets fed sideways go through the scanner with the page's height
   across it, so the window has to be the paper size the other way
   round. The scan dialog turns the size round as it is chosen, but a
   scan uses whatever the scanner already holds, which comes from the
   settings saved with the device: choosing the size once is not enough,
   and every page comes out with its foot cut off. Turn the window round
   here instead, where every scan goes past. Nothing to do if it is that
   way round already, so this can run before each scan.

   What is changed is noted so that restorePageSize() can put it back
   when the scan is over. Otherwise the turned-round window is what gets
   saved with the device, and since a scanner too narrow to take the
   page lengthways caps the width, the page's length is capped with it:
   turning the window back would no longer give the page it came from,
   and the next upright page is cut short */
void Mainwidget::applySidewaysPageSize (void)
   {
   if (!xmlConfig || !xmlConfig->intValue ("SCAN_SIDEWAYS") || !_scanner)
      return;

   static const char *pair [][2] =
      {
         { "page-width", "page-height" },
         { "br-x", "br-y" },
      };
   const unsigned count = sizeof (pair) / sizeof (pair [0]);

   /* A window as wide as the scanner takes, such as Full size or Long,
      is the scanner's own reach rather than a page on its side. Turned
      round, its length would go across, where the scanner caps it at
      that width, leaving a square window which a longer sheet runs past
      and the scanner calls a jam. The paper size decides, where there
      is one, since the window lies within it. A size set as a share of
      the range can come back a little short of the range's end, so
      allow for that */
   for (unsigned i = 0; i < count; i++)
      {
      int wnum = _scanner->findOption (pair [i][0]);

      if (wnum < 0 || _scanner->findOption (pair [i][1]) < 0)
         continue;
      SANE_Word max = _scanner->getRangeMax (wnum);

      if (_scanner->saneWordValue (wnum) >= max - max / 200)
         return;
      break;
      }

   for (unsigned i = 0; i < count; i++)
      {
      int wnum = _scanner->findOption (pair [i][0]);
      int hnum = _scanner->findOption (pair [i][1]);

      if (wnum < 0 || hnum < 0)
         continue;

      SANE_Word w = _scanner->saneWordValue (wnum);
      SANE_Word h = _scanner->saneWordValue (hnum);

      // already lying down: leave it be
      if (w >= h)
         continue;
      _page_turned.append ({ wnum, w });
      _page_turned.append ({ hnum, h });
      _scanner->setOption (wnum, &h);
      _scanner->setOption (hnum, &w);
      }
   }


/* Put the scan window back the way the user set it up, so that what is
   saved with the device describes the page rather than the way the
   sheets happened to be fed for one scan.

   In the order they were turned, which is the order they have to go
   back in: the paper size holds the window inside it, so a window put
   back before the paper it sits on is trimmed to the paper it had */
void Mainwidget::restorePageSize (void)
   {
   if (_scanner)
      for (int i = 0; i < _page_turned.size (); i++)
         {
         SANE_Word was = _page_turned [i].was;

         _scanner->setOption (_page_turned [i].num, &was);
         }
   _page_turned.clear ();
   }


void Mainwidget::applyScanOptions (void)
   {
   QMap<QString, QString> rest;

   for (auto it = _scan_options.constBegin (); it != _scan_options.constEnd ();
        ++it)
      {
      int num = _scanner->findOption (qPrintable (it.key ()));

      if (num < 0)
         {
         warn ("Scanner", QString ("No option '%1'").arg (it.key ()));
         continue;
         }
      /* QScanner sets fixed-point options from their raw value, so
         convert from the user's units here */
      if (_scanner->getOptionType (num) == SANE_TYPE_FIXED)
         {
         SANE_Word word = SANE_FIX (it.value ().toDouble ());
         _scanner->setOption (num, &word);
         }
      else
         rest [it.key ()] = it.value ();
      }
   _scanner->setOptionsByName (rest, true);   // --set may set anything
   }

void Mainwidget::slotStackNew (const QString &stack_name)
   {
   err_info *err;

//    qDebug () << "slotStackNew" << stack_name;
   if (!_scan_cancelling)
      {
      err = _contents->beginScan (_view->rootIndexSource (), stack_name);
      if (err)
         _scan->cancelScan (err);
      _scan_stack_open = !err;
      _scan_stack_pages = 0;
      }
   }


/* CPU time used so far by the calling thread, in seconds */
double Mainwidget::threadCpuSeconds (void)
   {
   struct timespec ts;

   if (clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts))
      return 0;
   return ts.tv_sec + ts.tv_nsec / 1e9;
   }


void Mainwidget::giveUpAfter (int ms)
   {
   // the first time asked stands, so that asking again does not put it off
   if (_scan_give_up_ms < 0)
      {
      _scan_give_up.start ();
      _scan_give_up_ms = ms;
      }
   }


void Mainwidget::checkScanStall (void)
   {
   if (!_scanning || !_scanner)
      return;

   QString call;
   qint64 ms = _scanner->callTime (&call);

   if (ms >= Paperscan::stallMs ())
      {
      int secs = (int)(ms / 1000);

      _scan_stalled = true;
      if (_scan_cancelling)
         slotScanProblem (tr ("Stopping the scan: %1() is still waiting "
                              "for the scanner (%2s)").arg (call)
                          .arg (secs));
      else
         slotScanProblem (tr ("The scanner is not responding: %1() has "
                              "been waiting for it for %2s. Press Cancel "
                              "to stop the scan").arg (call).arg (secs));
      }
   else if (_scan_stalled)
      {
      // it answered in the end
      _scan_stalled = false;
      slotScanProblem (QString ());
      }
   }


void Mainwidget::leaveScan (void)
   {
   Paperscan *scan = _scan;

   /* Hear nothing more from it, but take in what it has said already. A
      queued call still waiting to be delivered would otherwise arrive
      once it is no longer the scan in progress */
   disconnect (scan, nullptr, this, nullptr);
   QCoreApplication::sendPostedEvents (this, QEvent::MetaCall);

   /* once the back end returns, the thread is to do as little as it
      can, since nothing is listening */
   scan->cancelScan (err_make (ERRFN, ERR_scan_cancelled));

   // it may have ended after all
   if (!_scanning)
      return;

   if (_scan_stack_open)
      {
      if (_quitting && _scan_stack_pages && !_scan_cancelling)
         slotStackConfirm ();
      else
         slotStackCancel ();
      }
   _desktop->scanComplete ();

   QString msg = tr ("The scanner is not answering, so the scan was "
                     "stopped without it. Scan is ready again once it "
                     "answers, or is turned off and on");

   progress (msg);
   _scan_ok = false;
   _scan_summary = msg;
   _scanning = false;
   _scan_waiting = false;
   _scan_left = true;

   _stuck_scan = scan;
   QScanner::noteCallsLeft (1);
   connect (scan, &QThread::finished, this, &Mainwidget::stuckScanDone);

   // it may have finished before it could say so
   if (!scan->isRunning ())
      QTimer::singleShot (0, this, &Mainwidget::stuckScanDone);
   }


void Mainwidget::stuckScanDone (void)
   {
   Paperscan *scan = _stuck_scan;

   if (!scan)
      return;
   _stuck_scan = nullptr;

   // it has said it is finishing, so this does not wait long
   scan->wait ();
   delete scan;
   QScanner::noteCallsLeft (-1);
   restorePageSize ();
   if (!_quitting)
      {
      progress (tr ("The scanner has answered: ready to scan"));
      _watchButtons = true;
      }
   updatePscan ();
   }


void Mainwidget::stopScan (bool cancel)
   {
   if (_scanning)
      {
      if (cancel)
         {
         _scan_cancelling = true;
         _scan->cancelScan (err_make (ERRFN, ERR_scan_cancelled));

         /* cut short a call the scanner is not answering, if the back end
            allows it, and if the scan still has not stopped after a while
            stop waiting for it, so that a scanner which is not answering
            does not keep the scan going for as long as its timeout */
         _scanner->interrupt ();
         giveUpAfter (kCancelWaitMs);
         checkScanStall ();
         }
      else
         _scan->endScan ();
      }
   }


void Mainwidget::slotScanComplete (SANE_Status status, const QString &msg, const err_info *err)
   {
   _desktop->scanComplete ();

//    qDebug () << "slotScanComplete" << status << msg << err;

   /* A scan that ends in an I/O error leaves the SANE handle in a broken
      state, and reconnecting recovers it. Do not do that here: this runs
      on the GUI thread, inside the event loop scanInto() is spinning, and
      a reconnect closes and reopens the device. When the scanner is not
      answering, as a misfeed can leave it, every one of those calls waits
      out the USB timeout of 30 seconds, and the interface is frozen for
      the whole minute or more. That is exactly when the user is pressing
      Stop, so Stop appears to do nothing.

      Leave the handle alone and report what happened. A scanner which
      could not be reached at all is looked for once the scan is over, by
      scanInto(), and otherwise the next scan finds the stale handle when
      it asks for the scan parameters and reconnects there, which is where
      a wait belongs: the user has just asked for something and expects
      it to take a moment. */

   /* A scanner which could not be reached before any page may have been
      turned off or unplugged, perhaps only for a moment: USB fails at
      once when the device has gone, and scanInto() looks for it again.
      But a call which waited out a USB timeout reached a scanner which
      is there and not answering, as a misfeed leaves it, and looking for
      that would only wait out more timeouts */
   bool unreached = status == SANE_STATUS_IO_ERROR && !_scan_pages && !err
                    && !_scan_cancelling && !_quitting;
   bool slow = _scan_stats.wall.elapsed () >= Paperscan::stallMs ();

   _scan_lost = unreached && !slow;

   // don't report end of documents if we have managed to scan some
   if (status && !_scan_lost)
      {
      if (utilHeadless () || _quitting)
         qWarning () << "Scan status:" << sane_strstatus (status) << msg;

      /* the scanner stopping part way through a batch is the user's to
         put right, at the scanner, and a dialog saying the device had
         an I/O error tells them nothing about that: say what to do
         where they are looking, and leave the pages they did get */
      else if (Paperscan::stoppedMidBatch (status, _scan_pages))
         slotScanProblem (tr ("The scanner stopped after %n page(s): check "
                              "for a misfeed, clear the paper path and "
                              "start the scan again", "", _scan_pages));
      else if (unreached)
         slotScanProblem (stuckText ());
      else
         ScanStatus::show (this, status, msg);
      }

   progress (msg);

   if (err && err->errnum != ERR_scan_cancelled && !_quitting)
      warn ("Error", err->errstr);
   _scan_ok = status == SANE_STATUS_GOOD && !err;
   _scan_summary = msg;
   _scanning = false;
   _scan_waiting = false;
   }


void Mainwidget::slotStackNewPage (const Filepage *mp, const QString &coverageStr,
      const QString &infostr)
   {
   err_info *err;

   if (!_scan_cancelling)
      {
   //    qDebug () << "slotStackNewPage";
      if (!infostr.isEmpty ())
         info (infostr);
      _scan_pages++;
      qint64 t = _scan_stats.wall.elapsed ();
      if (_scan_page_times.isEmpty () && _scan_first_page < 0)
         _scan_first_page = t;
      _scan_page_times.append (t);
      updateScanRate ();
      _scan_stats.max_behind = qMax (_scan_stats.max_behind,
                                     _scan->sidesDone () - _scan_pages);
      if (_console)
         printf ("Page %d: %s\n", _scan_pages, qPrintable (coverageStr));
      err = _contents->addPageToScan (mp, coverageStr);
      _scan_stack_pages++;
      _scan->pageAdded (mp);
      progressSize (_contents->getScanSize ());
      if (err)
         _scan->cancelScan (err);
      }
   }


void Mainwidget::slotStackConfirm (void)
   {
//    qDebug () << "slotStackConfirm";
   if (!_scan_cancelling)
      {
      QString fname;
      File *file = nullptr;
      err_info *err = _contents->confirmScan (&fname, &file,
                                              [] (err_info *e) {
         Mainwidget::singleton ()->complain (e);
      });

      if (!err)
         recordScan (file);

      // read the text of the new pages, once the scan is out of the way
      if (!err && OcrReader::enabled () && _contents->keepsOcr (file))
         _ocr_reader->addFile (file);

      //FIXME: should we cancel in this case?
      if (err)
         _scan->cancelScan (err);

      _desktop->addFileToDirmodelCache(_scan_path, fname);
      }
   _scan_stack_open = false;
   }


void Mainwidget::slotStackCancel (void)
   {
   /* the scan system has requested that we cancel the scan - this might be
      in response to our request */
//    qDebug () << "slotStackCancel";
   err_info *err = _contents->cancelScan ();
   if (err)
      _scan->cancelScan (err);
   _scan_stack_open = false;
   }



void Mainwidget::progress (const QString &str)
   {
//    qDebug () << "progress" << str;
   if (_console && !str.isEmpty ())
      printf ("%s\n", qPrintable (str));
   if (_pscan)
      _pscan->progress (str.toLatin1 ().constData());
   else
      emit newContents (str);
   }


void Mainwidget::slotStackPageStarting (int total, const PPage *page)
   {
   if (!_scan_cancelling)
      {
      _contents->pageStarting (*_scan, page);
      _progressTotal = total;
      }
   }


void Mainwidget::info (const QString &str)
   {
   if (_pscan)
      _pscan->info (str.toLatin1 ().constData());
   }


void Mainwidget::slotStackPageProgress (const PPage *page)
   {
   /* let the scanning thread send another message for this page: any data
      arriving from here on is not covered by this one */
   _scan->progressHandled (page);
   _scan_stats.progress++;
   if (!_scan_cancelling)
      {
      const char *data;
      int size;

      _contents->pageProgress (*_scan, page);
      if (_pscan && _scan->getData (page, data, size))
         _pscan->progress (size * 100 / _progressTotal);
      }
   }


/* A misfeed is put right at the scanner, so say what has happened where
   the user is looking, in the scan window and the status bar, and leave
   the scan alone: the scanning thread waits for the paper path to be
   cleared and carries on. An empty message says the trouble is over */

void Mainwidget::slotScanProblem (const QString &msg)
   {
   QString str = msg;

   if (_pscan)
      _pscan->warning (str);
   if (_console && !msg.isEmpty ())
      printf ("%s\n", qPrintable (msg));
   emit newContents (msg);
   }


/* The scanner's own Scan button says 'I have cleared it, carry on',
   but it is not always within reach and a back end which cannot report
   its buttons leaves nothing to press. Offer the same thing in the
   scan window: while the scan waits, Scan means carry on rather than
   start again */

void Mainwidget::slotScanWaiting (bool waiting)
   {
   _scan_waiting = waiting;
   updatePscan ();
   }


void Mainwidget::resumeScan (void)
   {
   if (_scan)
      _scan->resumeScan ();
   }


void Mainwidget::slotDoubleFeedDetected (void)
   {
   // Show a message to the user that double-feed was detected
   // This is emitted from the scanning thread, so use queued connection behavior
   info (tr("Double feed detected - please clear the scanner"));
   }


void Mainwidget::updateScanRate (void)
   {
   const qint64 WINDOW_MS = 10000;
   qint64 now = _scan_stats.wall.isValid () ? _scan_stats.wall.elapsed () : 0;

   /* the window runs back ten seconds, or to the first page while the
      scan is younger than that: counting from the start of the scan would
      spread the pages over the scanner's warm-up as well and read low for
      the first ten seconds. The page at the very start of a short window
      is the window's origin, not part of the count */
   qint64 window = qMin (now - _scan_first_page, WINDOW_MS);
   int count = 0;
   foreach (qint64 t, _scan_page_times)
      if (t > now - window)
         count++;
   while (!_scan_page_times.isEmpty ()
          && now - _scan_page_times.first () > WINDOW_MS)
      _scan_page_times.removeFirst ();

   /* below a second the figure would just be noise */
   double rate = window >= 1000 ? count * 1000.0 / window : 0;
   if (_pscan)
      _pscan->progressRate (tr ("%1 pages/s").arg (rate, 0, 'f', 1));
   }


void Mainwidget::progressSize (int size)
   {
   if (_pscan)
      {
      char str [30];

      util_bytes_to_user (str, size);
      _pscan->progressSize (str);
      }
   }


void Mainwidget::updateCompression (void)
   {
   _scanner->setFormat (_scanner->format (),
                        xmlConfig->boolValue ("SCAN_USE_JPEG"));
   }


void Mainwidget::pscan (void)
   {
   if (!_pscan)
      {
      _pscan = new Pscan (this, "pscan", false, Qt::WindowStaysOnTopHint);
      _pscan->setMainwidget (this);
      if (_mainwindow)
         connect (_pscan, &Pscan::shown, _mainwindow,
                  &Mainwindow::scanPanelShown);
      updatePscan ();
      }
   if (!ensureScanner ())
      return;
   _pscan->scannerChanged (_scanner);
   setupScanDialog ();
   _pscan->show ();
   }


void Mainwidget::camera (void)
   {
   if (!_camera_panel)
      _camera_panel = new Camerapanel (this, this);
   _camera_panel->start ();
   _camera_panel->show ();
   _camera_panel->raise ();
   _camera_panel->activateWindow ();
   }


QString Mainwidget::cameraStart (void)
   {
   // a scan and the camera cannot both be making a stack
   if (_scanning || _stuck_scan)
      return tr ("A scan is going on: the page was not kept");
   if (_camera_scan)
      return QString ();

   QString stack_name = getDefaultStackName ();
   QString page_name = getDefaultPageName ();

   // the names are those a scan would use
   if (_pscan)
      {
      QString str = _pscan->getStackName ();

      if (!str.isEmpty ())
         stack_name = str;
      str = _pscan->getPageName ();
      if (!str.isEmpty ())
         page_name = str;
      }

   _camera_path = _desktop->getSelectedPath ();
   _camera_scan = new CameraScan (_contents, _view->rootIndexSource (),
                                  stack_name, page_name, cameraDpi ());
   _camera_page_name = page_name;
   return QString ();
   }


QString Mainwidget::cameraAddPage (const QByteArray &jpeg)
   {
   QString problem = cameraStart ();

   if (!problem.isEmpty ())
      return problem;

   err_info *err = _camera_scan->addPage (jpeg);

   return err ? QString (err->errstr) : QString ();
   }


QString Mainwidget::cameraAddPicture (const QByteArray &jpeg, int mode,
                                      bool keep)
   {
   QString problem = cameraStart ();
   err_info *err;

   if (!problem.isEmpty ())
      return problem;

   // with nothing to do to it and nothing ahead of it, file it now
   if (mode == Pagefind::Mode_whole && !cameraPending ())
      return cameraAddPage (jpeg);

   if (mode != Pagefind::Mode_whole && keep)
      {
      /* The pictures are kept beside the stack, under its name, so the
         stack is made now to find out what that is. A stack in a folder
         on a server is in a cache until it is uploaded, which is no
         place to keep another */
      err = _camera_scan->begin ();
      if (err)
         return QString (err->errstr);

      File *file = _camera_scan->file ();

      if (!_camera_keep && file && file->desk ()
          && !_contents->isRemoteDir (file->desk ()->dir ()))
         {
         QFileInfo info (file->pathname ());

         _camera_keep = new CameraKeep (info.path (),
               info.completeBaseName () + "_camera", _camera_page_name,
               cameraDpi ());
         }

      // carry on without, if it cannot be kept, but say so
      if (_camera_keep)
         {
         err = _camera_keep->add (jpeg);
         if (err)
            problem = QString (err->errstr);
         }
      }

   if (!_camera_pages)
      {
      _camera_pages = new CameraPages (this);
      connect (_camera_pages, &CameraPages::processed, this,
               &Mainwidget::cameraProcessed);
      }
   QSettings qs;

   _camera_pages->add (jpeg, (Pagefind::Mode)mode,
         qBound (10, qs.value ("camera/quality", 90).toInt (), 100),
         qBound (0.1, qs.value ("camera/focal",
                                Pagefind::DefaultFocal).toDouble (), 10.0));
   return problem;
   }


void Mainwidget::cameraProcessed (const QByteArrayList &pages, bool found)
   {
   QString problem;

   Q_UNUSED (found);
   for (const QByteArray &page : pages)
      {
      QString bad = cameraAddPage (page);

      if (!bad.isEmpty ())
         problem = bad;
      }
   emit cameraFiled (problem);
   }


int Mainwidget::cameraPending (void) const
   {
   return _camera_pages ? _camera_pages->pending () : 0;
   }


void Mainwidget::cameraDone (void)
   {
   if (!_camera_scan)
      return;

   /* file the pages of the pictures still being worked on, each of
      which takes a second or so. The camera panel waits for them itself
      before it gets here, with the user able to see why, so this is for
      when Paperman is closing */
   while (cameraPending ())
      qApp->processEvents (QEventLoop::WaitForMoreEvents);
   if (!_camera_scan)
      return;

   QString fname;
   File *file = nullptr;
   bool open = _camera_scan->isOpen ();
   err_info *err = _camera_scan->finish (&fname, &file, [] (err_info *e) {
      Mainwidget::singleton ()->complain (e);
   });

   if (!err)
      recordScan (file);

   // read the text of the new pages, as for a scan
   if (!err && file && OcrReader::enabled () && _contents->keepsOcr (file))
      _ocr_reader->addFile (file);
   if (!fname.isEmpty ())
      _desktop->addFileToDirmodelCache (_camera_path, fname);
   if (open)
      _desktop->scanComplete ();
   delete _camera_scan;
   _camera_scan = nullptr;

   // the camera's own pictures go on the desk beside their pages
   if (_camera_keep)
      {
      QStringList kept (_camera_keep->filename ());
      QString dir = _camera_keep->dir ();

      _camera_keep->finish ();
      if (_camera_keep->count ())
         {
         _contents->addFilesToDesk (dir, kept);
         _desktop->addFileToDirmodelCache (_camera_path, kept [0]);
         }
      delete _camera_keep;
      _camera_keep = nullptr;
      }
   if (err && !_quitting)
      warn ("Error", err->errstr);
   }


void Mainwidget::cameraCancel (void)
   {
   if (_camera_pages)
      _camera_pages->abandon ();
   if (!_camera_scan)
      return;

   bool open = _camera_scan->isOpen ();
   err_info *err = _camera_scan->cancel ();

   if (open)
      _desktop->scanComplete ();
   delete _camera_scan;
   _camera_scan = nullptr;
   if (_camera_keep)
      {
      err_info *keep_err = _camera_keep->cancel ();

      if (!err)
         err = keep_err;
      delete _camera_keep;
      _camera_keep = nullptr;
      }
   if (err && !_quitting)
      warn ("Error", err->errstr);
   }


int Mainwidget::cameraPages (void) const
   {
   return _camera_scan ? _camera_scan->pageCount () : 0;
   }


void Mainwidget::options (bool assistant)
   {
   if (!_options)
      {
      _options = new Options (0, 0);
      _options->setMainwidget (this);
      }
   if (assistant)
      _options->showAssistant ();
   _options->exec ();

   // the pane which answers questions goes if the assistant is turned off
   if (_mainwindow)
      _mainwindow->updateAsk ();

   // the scan panel shows the type of file new scans are kept as
   if (_pscan)
      _pscan->showFileType ();

   // tell the scanner about it, if open
   if (_scanner)
      updateCompression ();
   }


/* The dialog and the sizes belong to the scanner as it was opened, so
   they go when it is closed or reopened. The panel keeps its list of
   sizes until it is given new ones */
void Mainwidget::dropScanDialog (void)
   {
   delete _scanDialog;
   _scanDialog = 0;
   delete _sizes;
   _sizes = nullptr;
   if (_pscan)
      _pscan->setScanDialog (nullptr);
   }


void Mainwidget::setupScanDialog (void)
   {
   _scanDialog = new ScannerOptions (_scanner);
   _sizes = new PaperSizes (_scanner, this);
   /* there is no scan window without a GUI, as in --scan mode */
   if (_pscan)
      {
      _pscan->setSizes (_sizes);
      _pscan->setScanDialog (_scanDialog);

      /* the panel shows a paper size from the moment it is built, and
         the scanner is holding whatever was saved with it, which may
         be from another session or another scanner. Say it once, here,
         where the two first come together: saying it again before each
         scan would undo a size set by hand in the options dialog */
      _pscan->applyPageSize ();
      }
   updateCompression ();
   }

void Mainwidget::setMainwindow(Mainwindow *mainwindow)
{
   _mainwindow = mainwindow;
}

void Mainwidget::slotWarning (const QString &str)
   {
   if (_pscan)
       _pscan->warning (str);
   }


void Mainwidget::slotPendingDone(void)
   {
   if (_pscan)
      _pscan->pendingDone ();
   }


void Mainwidget::slotReloadOptions(void)
   {
//   printf ("reload\n");
   if (_pscan)
      _pscan->scannerChanged (_scanner);
   }


void Mainwidget::slotSetOption (int)
   {
//   printf ("change %d\n", num);
   if (_pscan)
      _pscan->scannerChanged (_scanner);
   }


void Mainwidget::connectScanner (void)
   {
   connect (_scanner, SIGNAL (signalReloadOptions()),
            this, SLOT (slotReloadOptions()));
   connect (_scanner, SIGNAL (signalSetOption(int)),
            this, SLOT (slotSetOption(int)));
   connect (_scanner, SIGNAL (signalWarning(QString)),
            this, SLOT (slotWarning(QString)));
   connect (_scanner, SIGNAL (signalPendingDone()),
            this, SLOT (slotPendingDone()));
   }


void Mainwidget::selectScanner (void)
   {
   bool ok;

   _watchButtons = false;
   dropScanDialog ();
/*
   if (_pscan)
      {
      delete _pscan;
      _pscan = 0;
      }
*/
   /* SANE is started afresh to look for scanners, so the one in use goes
      first. TODO: keep it if the choice is cancelled */
   if (_scanner)
      {
      _scanner->close ();
      _scanner->exitScanner ();
      delete _scanner;
      _scanner = nullptr;
      }

   ScannerChooser chooser;

   ok = chooser.exec () == QDialog::Accepted;
   if (ok)
      _scanner = chooser.takeScanner ();
   if (_scanner && _scanner->isOpen ())
      {
      connectScanner ();
      if (_pscan)
         _pscan->scannerChanged (_scanner);
      setupScanDialog ();
      _watchButtons = true;
      }
   else
      {
      if (_pscan)
         delete _pscan;
      _pscan = 0;
      }
   }


void Mainwidget::scannerSettings (void)
   {
   if (!ensureScanner ())
      return;

   if (_scanDialog)
      _scanDialog->show ();
//   sd.exec ();
   }


void Mainwidget::reconnectScanner (void)
   {
   if (!_scanner)
      {
      QMessageBox::information (this, "Scanner",
         "No scanner is open yet. Use Scanner Settings first.");
      return;
      }

   if (_scanner->reconnect ())
      {
      // the option window is built from the old SANE handle's options;
      // tear it down and rebuild against the new handle, then push the
      // active preset so the scanner does not revert to defaults.
      dropScanDialog ();
      setupScanDialog ();
      if (_pscan)
         _pscan->reapplyCurrentPreset ();
      QMessageBox::information (this, "Scanner",
         "Scanner reconnected.");
      }
   else
      {
      QMessageBox::warning (this, "Scanner",
         "Could not reconnect to the scanner. Check that it is on and reachable.");
      }
   }


#if 0
bool Mainwidget::selectedFile (Desk *&maxdesk, file_info *&file)
   {
   return visibleWidget () == _desktop
      ? _desktop->getCurrentFile (maxdesk, file)
      : _page->getCurrentFile (maxdesk, file);
   }
#endif



void Mainwidget::drawTextOnWhite (int flags, QString text, int linenum, bool do_bold)
   {
   QString part1, part2;

   QFont font = _painter->font ();
   QFont bfont = font;
   bfont.setBold (!font.bold ());
   QFontMetrics fm (font);
   QFontMetrics fmb (bfont);

   part2 = text;
   if (do_bold)
      {
      QStringList list = text.split ('\n');
      if (list.size () > 1)
         {
         part1 = list [0] + ": ";
         part2 = list [1];
         }
      }

//    QFontMetrics fmb = _painter->fontMetrics ();
   int ypos = _printable.bottom() - (linenum + 1) * fm.height(); //_painter->fontMetrics().descent() - 1;

   QRect rect = QRect (_printable.left (), ypos,
         _printable.width (), fm.height());

#if QT_VERSION >= 0x050b00
   int width1 = fmb.horizontalAdvance (part1);
   int width = width1 + fm.horizontalAdvance (part2);
#else
   int width1 = fmb.width (part1);
   int width = width1 + fm.width (part2);
#endif
   int xpos = rect.left ();
   if (flags == Qt::AlignHCenter)
      xpos = (rect.right () - width) / 2;
   else if (flags == Qt::AlignRight)
      xpos = rect.right () - width;
   QRect bound = QRect (xpos, rect.top (), width, rect.height ());
   bound.adjust (-fm.averageCharWidth (), 0, fm.averageCharWidth (), 0);
   _painter->fillRect (bound, _opt->_fillColour);
   _painter->setPen (QColor (_opt->_textColour));
   _painter->setFont (font);
   if (!part1.isEmpty ())
      {
      _painter->setFont (bfont);
      _painter->drawText (xpos, _printable.bottom() - fm.descent() - 1 - linenum * fmb.height (), part1);
      _painter->setFont (font);
      xpos += width1;
      }
   _painter->drawText (xpos, _printable.bottom() - fm.descent() - 1 - linenum * fm.height (), part2);
   }


err_info *Mainwidget::printPage (int seq, QModelIndex &ind,
         int pnum, int numpages)
   {
   err_info *e = 0;
   QImage image;
   bool print;
   QSize size, trueSize;
   int bpp;
   bool is_blank = pnum == numpages;

   print = seq >= _from_page;
   if (_to_page != -1 && seq > _to_page)
      print = false;

   // check printing of odd/even pages
   if (!_opt->_printOdd && (seq & 1))
      print = false;
   if (!_opt->_printEven && !(seq & 1))
      print = false;

   if (!print)
      return NULL;   // skip this page
//            sprintf (msg, "Printing page %d of %d", page, file->pagecount);
//            emit newContents (msg);

   if (_new_page)
      {
      _printer->newPage();
      _new_page = false;
      }
   if (!is_blank)
      e = _contents->getImage (ind, pnum, false,
                        image, size, trueSize, bpp);
//    _painter->fillRect (_printable, QBrush (Qt::blue)); for debug
   if (!e)
      {
      _painter->save ();
      double xscale = (double)_body.width () / size.width ();
      double yscale = (double)_body.height () / size.height ();
      double scale = qMin (xscale, yscale);

      scale = qMin (scale, _opt->_expandFit ? 8 : 1.0);

      _painter->scale (scale, scale);
      //               printf ("scale %d x %d: %1.2lf,%1.2lf: %1.2lf\n", size.x (), size.y (),
      //                    xscale, yscale, scale);
      if (!image.isNull ())
         _painter->drawImage (0, 0, image);
      _painter->restore ();
      }


   // print page numbers
//    ypos -= bottom;

   // draw a white background for the text
//   QRect textrect = QRect (_printable.left(),
//         _printable.bottom() - _painter->fontMetrics().height() - 1,
//         _printable.width (), _painter->fontMetrics().height() + 1);
//    QRect newrect = textrect;
//    newrect.translate (0, -100);

// we could fill the whole line, but now we just fill behind each item of text
//    if (!is_blank
//       && (_opt->printNumbers || _opt->printNames || _opt->printSeq || e))
//       _painter->fillRect (textrect, QBrush (QColor (240, 240, 240)));
//    painter->fillRect (newrect, QBrush (Qt::green));

   QString info = _contents->imageInfo (ind, pnum, false);
   QString timestamp = _contents->imageTimestamp (ind, pnum);

   QString left, mid, right;

   if (!is_blank && _opt->_printNumbers)
      right = QString ("Page %1 of %2").arg (pnum + 1).arg (numpages);
   if (!is_blank && _opt->_printNames)
      {
      QString title = ind.model ()->data (ind, Qt::DisplayRole).toString ();
      QString page = ind.model ()->data (ind, Desktopmodel::Role_pagename).toString ();

      mid = QString ("%1\n%2").arg (title).arg (page);
      }

   if (is_blank || _opt->_printSeq || e)
      {
      if (_opt->_printSeq)
         left = QString ("Seq %1 of %2").arg (seq + 1).arg (_pagecount);
      if (is_blank)
         left = " (this page intentionally blank)";
      if (e)
         left += QString (", ERROR: %1").arg (e->errstr);
      e = NULL;
      }

   // if we have info, try to fit it somewhere
   if (!is_blank && _opt->_printImageInfo)
      {
      bool clear = true;

      if (left.isEmpty ())
         left = info;
      else if (mid.isEmpty ())
         mid = info;
      else if (right.isEmpty ())
         right = info;

      // no luck, will have to place it elsewhere
      else
         clear = false;
      if (clear)
         info = "";
      }

   // same with timestamp
   if (!is_blank && _opt->_printTimestamp)
      {
      bool clear = true;

      if (left.isEmpty ())
         left = timestamp;
      else if (mid.isEmpty ())
         mid = timestamp;
      else if (right.isEmpty ())
         right = timestamp;

      // no luck, will have to place it elsewhere
      else
         clear = false;
      if (clear)
         timestamp = "";
      }

   if (!right.isEmpty ())
      drawTextOnWhite (Qt::AlignRight, right);
   if (!mid.isEmpty ())
      drawTextOnWhite (Qt::AlignHCenter, mid, 0, true);
   if (!left.isEmpty ())
      drawTextOnWhite (Qt::AlignLeft, left);

   if (!is_blank && !info.isEmpty ())
      drawTextOnWhite (Qt::AlignLeft, info, 1);
   if (!is_blank && !timestamp.isEmpty ())
      drawTextOnWhite (Qt::AlignHCenter, timestamp, 1);

   _new_page = true;
   return NULL;
   }


void Mainwidget::savePrintSettings (void)
   {
   _saved = true;
   _dialog->accept ();
   }


void Mainwidget::openPrintopt (void)
   {
   QDialog diag;
      
//    _opt->reparent (&diag);
   QVBoxLayout *vbox = new QVBoxLayout (&diag);
   QDialogButtonBox *buttons = new QDialogButtonBox (QDialogButtonBox::Ok | 
      QDialogButtonBox::Cancel);

   connect(buttons, SIGNAL(accepted()), &diag, SLOT(accept()));
   connect(buttons, SIGNAL(rejected()), &diag, SLOT(reject()));
   vbox->addWidget (_opt);
   vbox->addWidget (buttons);
   diag.setLayout (vbox);
   diag.resize (vbox->minimumSize ());
   if (!diag.exec ())
      _opt->reset ();  // load options again if user cancels

   // set the parent back, otherwise diag will destroy _opt when it is deleted
   _opt->setParent (this);
   }


void Mainwidget::print (void)
   {
   Desktopview *view = _desktop->getView ();

   if (_printing)
      {
      emit newContents ("Still fetching the pages to print");
      return;
      }

   // get source model indexes, which is what we need
   QModelIndexList list = view->getSelectedList (true, true);
//    Desk *maxdesk;
//    file_info *file = 0;
   int pagenum = -1;
   QModelIndex ind;

   // if we're on page view, just print the current page of the current stack
   if (currentWidget () != _desktop)
      {
      if (_page->getCurrentIndex (ind, true))
         {
         pagenum = _page->getCurrentPage ();
         list.clear ();

         list << ind;
         }
      else
         {
         emit newContents ("Please select a page to print");
         return;
         }
      }

   // otherwise print all the selected stacks

   // work out what to print - if nothing just quit
   if (!list.size ())
      return;

   // create the QPrinter object
   _printer = new QPrinter ();

   // set up the print options
   _opt = new Printopt (_printer, list);
   _pagecount = _opt->countPages ();

   _printer->setResolution (300);
   _printer->setFullPage (_opt->_shrinkFit);
   if (pagenum == -1)
      {
      _printer->setPrintRange (QPrinter::AllPages);
      _printer->setFromTo (1, _pagecount);
      }
   else
      {
      _printer->setPrintRange (QPrinter::PageRange);
      _printer->setFromTo (pagenum + 1, pagenum + 1);
      }
// void QAbstractPrintDialog::setOptionTabs ( const QList<QWidget *> & tabs )
   QPrintDialog dialog (_printer, this);

   _list = &list;
   _dialog = &dialog;

   QPushButton *save = new QPushButton ("Save");
   dialog.layout()->addWidget(save);
   connect (save, SIGNAL (clicked ()), this, SLOT (savePrintSettings ()));

   QList<QWidget*> tabs;

   tabs << _opt;
   dialog.setOptionTabs (tabs);
   _saved = false;

   int result = dialog.exec ();
   if (result)
      {
      _opt->save ();
      _opt->putxml ();
      }
   if (!result || _saved)
      {
      if (!result)
         emit newContents ("Printing aborted");
      _watchButtons = true;
      delete _opt;
      return;
      }

   /* a stack on a server may not all be here, so bring it here first,
      without waiting; a local one is printed at once */
   QList<QPersistentModelIndex> stacks;

   for (const QModelIndex &ind : list)
      stacks << QPersistentModelIndex (ind);
   _printing = true;
   emit newContents ("Fetching the pages to print");
   _contents->fetchStacksLater (list, [this, stacks] (err_info *err) {
      QModelIndexList here;

      for (const QPersistentModelIndex &ind : stacks)
         if (ind.isValid ())
            here << ind;
      if (!complain (err) && !here.isEmpty ())
         printPages (here);
      _printing = false;
      _watchButtons = true;
      delete _opt;
      _opt = nullptr;
   });
   }


void Mainwidget::printPages (QModelIndexList &list)
   {
   QModelIndex ind;

   _pagecount = _opt->countPages ();
   _new_page = false;
   Operation op ("Printing", _pagecount, this);

   // it stops between pages, when asked to
   op.setCancellable (true);
   QPainter painter;
   if (!painter.begin (_printer))                // paint on printer
      {
      emit newContents ("Printing aborted");
      return;
      }

   _watchButtons = false;
   qApp->processEvents ();

   QPaintDevice *device = painter.device();
//    int dpiy = metrics.logicalDpiY();
   int margin = 0;  //(int) ( (0/2.54)*dpiy ); // 2 cm margins
//    QRect view( body );
   char msg [300];
   err_info *e = NULL;

/*   bool sepSheet;
   bool shrinkFit;*/

   _from_page = _printer->fromPage () - 1;
   _to_page = _printer->toPage () - 1;
   _body = QRect ( margin, margin, device->width() - 2*margin,
                   device->height() - 2*margin );
   _painter = &painter;

   if (_opt->_shrinkFit)
      _printable = _body;
   else
      {
#if QT_VERSION >= 0x040400
      QMarginsF margins = _printer->pageLayout().margins();
      qreal left = margins.left(), top = margins.top();
      qreal right = margins.right(), bottom = margins.bottom();

      _printable = QRect (left, top, _body.width () - left - right, _body.height () - top - bottom);
#else
      _printable = _printer->pageRect ();
#endif
      }

   // set up the font
   _painter->setFont (_opt->_font);

   _reverse = _printer->pageOrder () == QPrinter::LastPageFirst;

   // iterate through all stacks and pages
   int seq = _reverse ? _pagecount - 1 : 0;      // page sequence number

   for (int i = _reverse ? list.size () - 1 : 0; _reverse ? i >= 0 : i < list.size ();
       _reverse ? i-- : i++)
//    foreach (ind, list)
      {
      ind = list [i];
      int numpages = _contents->data (ind, Desktopmodel::Role_pagecount).toInt ();
      int blank = _opt->_sepSheet /*&& _printer->doubleSidedPrinting ()*/ && (numpages & 1)
         ? 1 : 0;    // add a blank page?

      for (int pnum = _reverse ? numpages + blank - 1 : 0;
          _reverse ? pnum >= 0 : pnum < numpages + blank; _reverse ? pnum-- : pnum++)
//       for (int pnum = 0; pnum < numpages + blank; pnum++)
         {
         if (op.setProgress (seq))
            CALLB (err_make (ERRFN, ERR_operation_cancelled1, "print"));
//          printf ("seq %d: row %d, %d of %d\n", seq, ind.row (), pnum, numpages);
         CALLB (printPage (_reverse ? seq-- : seq++, ind, pnum, numpages));
         }
      if (e)
         break;
      }

   painter.end ();

//printf ("w,h = %d, %d\n", body.width (), body.height ());

   if (e)
      {
      snprintf (msg, sizeof(msg), "Print error: %s", e->errstr);
      emit newContents (msg);
      }
   else
      emit newContents ("Printing completed");
   }


void Mainwidget::selectAll (void)
   {
    _view->selectAll ();
   }


/** arrange items by given type (t_arrangeBy...) */

void Mainwidget::arrangeBy (t_arrangeBy type)
   {
   _view->arrangeBy (type);
   }


/** recalculate the sizes of all the items in this directory */

void Mainwidget::resizeAll ()
   {
   _view->resizeAll ();
   }


err_info *Mainwidget::operation (Desk::operation_t type, int ival)
   {
   UNUSED(type);
   UNUSED(ival);
/*p   if (visibleWidget () == _desktop)
      return _viewer->operation (type, ival);
   else
      return _page->operation (type, ival);*/
   return 0;
   }


/* redisplay a page if its image has changed (e.g. rotated, including
   by undo and redo) and it is currently being shown */
void Mainwidget::slotPageContentChanged (const QModelIndex &index,
      int pagenum)
   {
   QModelIndex ind;

   if (currentWidget () != _page || !_page->getCurrentIndex (ind, true)
       || ind != index)
      return;

   if (pagenum == -1)   // every page changed, so rebuild the whole view
      _page->showPages (_desktop->getModel (), index, 0, -1, -1, true);
   else
      _page->refreshPage (pagenum);
   }


/* transform the target pages: in the page view this is the page being
   shown; on the desktop it is the current page of each selected stack */
void Mainwidget::transformPages (File::e_transform op)
   {
   Desktopmodel *model = _desktop->getModel ();

   if (currentWidget () == _page)
      {
      QModelIndex ind;

      if (!_page->getCurrentIndex (ind, true))
         return;

      // slotPageContentChanged() redisplays the page
      model->transformPage (ind, _page->getCurrentPage (), op);
      }
   else
      {
      QModelIndexList list = _view->getSelectedListSource ();

      /* transform every page of each selected stack. The previews and
         the desktop's preview pane refresh through buildItem() and the
         model's pageContentChanged() signal */
      foreach (QModelIndex ind, list)
         model->transformPage (ind, -1, op);
      }
   }


void Mainwidget::rotate (int degrees)
{
   transformPages (degrees == 90 ? File::Transform_rotate90
         : degrees == 180 || degrees == -180 ? File::Transform_rotate180
         : File::Transform_rotate270);
}


void Mainwidget::flip (bool horiz)
{
   transformPages (horiz ? File::Transform_hflip : File::Transform_vflip);
}


bool Mainwidget::isSmoothing (void)
   {
   return _smooth;
   }


void Mainwidget::setSmoothing (bool smooth)
   {
   _smooth = smooth;
   xmlConfig->setBoolValue ("DISPLAY_SMOOTH", smooth);
   if (currentWidget() == _page)
      {
      _page->setSmoothing (_smooth);
      return _page->redisplay ();
      }
   }

void Mainwidget::swapDesktop ()
   {
   if (currentWidget () == _desktop)
      {
      QModelIndex index;

      if (_desktop->getCurrentFile (index))
         showPage (index, false);
      }
   else
      showDesktop ();
   }

QStringList Mainwidget::findFolders(const QString& text, QString& dirPath,
                                    QStringList& missing)
{
   showDesktop();

   return _desktop->findFolders(text, dirPath, missing);
}

bool Mainwidget::fetchFolders(QObject *context,
                              std::function<void(const QString &error)> done)
{
   return _desktop->fetchFolders(context, done);
}

bool Mainwidget::makeFolderLater(const QString &path, QObject *context,
                                 std::function<void(const QString &)> done)
{
   return _desktop->makeFolderLater(path, context, done);
}

bool Mainwidget::isScanning()
{
   return _scanning;
}


void Mainwidget::recordScan (File *file)
   {
   if (!file)
      return;

   Activity scan;
   QList<Activity> pages;

   // the stack, and under it each of its pages by name
   scan.action = Activity::A_scan;
   scan.path = file->pathname ();
   scan.count = file->pagecount ();
   for (int i = 0; i < file->pagecount (); i++)
      {
      Activity page;

      page.action = Activity::A_scan_page;
      page.path = scan.path;
      page.page = i;
      file->getPageTitle (i, page.note);
      pages << page;
      }
   _contents->recordActivity (scan, pages);
   }
