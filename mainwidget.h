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
#ifndef __mainwidget_h
#define __mainwidget_h

class QTimer;
class QPrinter;
class QPrintDialog;
class ScannerOptions;
class QScanner;

class Desktopmodel;
class Desktopview;
class Desktopwidget;
class Desk;
class Filepage;
class Mainwindow;
class OcrReader;
class Options;
class PPage;
class Pagewidget;
class Paperscan;
class Paperstack;
class PaperSizes;
class Printopt;
class Pscan;
class Camerapanel;
class CameraKeep;
class CameraPages;
class CameraScan;

typedef struct file_info file_info;
struct err_info;
struct print_info;

#include <QByteArrayList>
#include <QElapsedTimer>
#include <QList>
#include <QModelIndex>
#include <QStackedWidget>

#include "desk.h"
#include "file.h"
#include "qwidget.h"
#include "options.h"


extern "C"
{
#include <sane/sane.h>
}

/**
 * @brief Main widget
 * This can display either:
 *    - the desktop view _desktop, with folders, stacks and preview, or
 *    - the page view _page, with just a single stack
 *
 * The swapDesktop() method switches between the two, trigger by Mainwindow,
 * the parent widget, which has an actionSwap icon
 */
class Mainwidget : public QStackedWidget
   {
   Q_OBJECT
   friend class TestOps;
   friend class TestQscanner;
   friend class TestFakescan;
public:
   Mainwidget (QWidget *parent, const char *name = 0);
   ~Mainwidget();
   Desktopwidget *getDesktop (void) { return _desktop; }

   /** report scan progress and results on stdout, for the command line */
   void setConsole (bool console) { _console = console; }

   /** scanner options to apply before each scan, by SANE option name:
       fixed-point values are given in their units (mm, dpi) */
   void setScanOptions (const QMap<QString, QString> &options)
      { _scan_options = options; }

   /** \returns true if the last scan completed without error */
   bool scanOk (void) { return _scan_ok; }

   /** \returns the number of pages received in the last scan */
   int scanPages (void) { return _scan_pages; }

   /** \returns the result message from the last scan */
   QString scanSummary (void) { return _scan_summary; }

   /** \returns the directory the last scan went into */
   QString scanPath (void) { return _scan_path; }

   /** report a problem: a warning dialog, or a console message when
       running headless */
   void warn (const QString &title, const QString &msg);

   /** apply the options from setScanOptions() to the open scanner */
   void applyScanOptions (void);

   /** turn the scan window round when the sheets are fed sideways */
   void applySidewaysPageSize (void);

   /** put back what applySidewaysPageSize() turned round */
   void restorePageSize (void);

   /** as for warn(), but for information */
   void inform (const QString &title, const QString &msg);
   Pagewidget *getPage (void) { return _page; }

   //! the reader which reads the text of stacks' pages in the background
   OcrReader *ocrReader (void) { return _ocr_reader; }
   Mainwindow *getMainwindow() { return _mainwindow; }

//p    Desktopviewer *getViewer (void) { return _viewer; }

   /** set the current operation name */
//    void progress (const char *fmt, ...);

   /** sets the displayed size of the scanned file so far */
   void progressSize (int size);

   /** show the rate the scanner is delivering pages at: those finished in
       the last ten seconds, or since the scan started if that is sooner,
       so the figure settles quickly and follows a stall within seconds */
   void updateScanRate (void);

   /** set the current information text */
   void info (const QString &str);

   enum t_arrangeBy
      {
	byPosition, byName, byDate, bySize
      };

//    bool selectedFile (Desk * &maxdesk, file_info * &file);

   struct err_info *operation (Desk::operation_t type, int ival);

   /** called when the main window is closing, to save window settings.
       A scan going on is ended, keeping the pages it has, and given up
       on if it does not end within kQuitWaitMs */
   void closing (void);

   /** How long quitting waits for the scanner, first for a scan to end
       and then for the scanner to close. A scanner which has stopped
       answering takes as long as its timeout over each call, which is
       half a minute for some, so the wait is given up after this */
   static constexpr int kQuitWaitMs = 2000;

   //! how long Cancel waits for the scanner before giving up on the scan
   static constexpr int kCancelWaitMs = 2000;

   /** Open the pscan dialogue again if it was open when Paperman last
       closed, with the scanner used then, if that is there: no scanner is
       asked for as the window opens.  A scanner which is not ready, as
       one just let go by the Paperman before, is tried again a few times

       \param tries   how many more times to try the scanner */
   void reopenPscan (int tries = kReopenTries);

   //! how many times, and how often, a scanner not ready is tried
   static constexpr int kReopenTries = 5;
   static constexpr int kReopenRetryMs = 2000;

   /** how long after starting to carry on reading the text of the stacks
       left unread last time, so that start-up is not held up by it */
   static constexpr int kRestoreDelayMs = 5000;

   /**
    * @brief  Find folders in the current repo which match a text string
    * @param  text    Text to match
    * @param  dirPath Returns the path to the root directory
    * @param  missing Suggestions for directories to create
    * @return list of matching paths
    *
    * This looks for 4-digit years and 3-character months to try to guess
    * which folders to put at the top of the list
    */
   QStringList findFolders(const QString &text, QString& dirPath,
                           QStringList& missing);

   /**
    * @brief Fetch the folders of the current repository, when it is on a
    * server, so that findFolders() can find them
    * @param  context What the reply is tied to
    * @param  done    Called with an empty string, or why it failed
    * @return false if the repository is not on a server, so its folders
    *         are found without fetching
    */
   bool fetchFolders(QObject *context,
                     std::function<void(const QString &error)> done);

   /**
    * @brief Make a folder in a repository on a server, without waiting
    * @param  path    Full path of the folder
    * @param  context What the reply is tied to
    * @param  done    Called with an empty string, or why it failed
    * @return false if the folder is not on a server, so is to be made
    *         with newDir()
    */
   bool makeFolderLater(const QString &path, QObject *context,
                        std::function<void(const QString &error)> done);

   /* Start a new scan using dir_ind as the destination dir in Dirmodel */
   void scanInto(QModelIndex dir_ind);

   /* Start a new scan into the folder at @path, once it is found in the
      Dirmodel: one on a server may need its place in the folder tree
      listed first, which is done without waiting */
   void scanIntoPath(const QString &path);

   //! Convert a directory path to a _model index
   QModelIndex getDirIndex(const QString& dir_path);

   /**
    * @brief Create a new diorectory
    * @param dir_path   Full path of the directory to select
    * @param ind        Returns Dirmodel index of the created directory
    * @return true if done, else false
    */
   bool newDir(const QString& dir_path, QModelIndex& ind);

   /**
    * @brief Select a directory as the current one
    * @param dir_path   Full path of the directory to select
    *
    * The directory is selected and shown in the Dirview
    */
   void selectDir(const QString& dir_path);

   // Returns true if currently scanning
   bool isScanning();

   //! CPU time used so far by the calling thread, in seconds
   static double threadCpuSeconds (void);

   void setMainwindow(Mainwindow *mainwindow);

   // Report an error to the user
   bool complain(err_info *err);

   static Mainwidget *singleton();

signals:
   void newContents (QString);

   /** the pages of a picture given to cameraAddPicture() have been
       filed, or could not be
      \param problem   what went wrong, empty if nothing did */
   void cameraFiled (const QString &problem);

   //* new configuration (may affect UI settings)
   void newConfig ();

public slots:
   /** bring up a print dialogue and allow the user to print stacks / pages */
   void print (void);

   /** options have changed (e.g. some have gone) so reload them */
   void slotReloadOptions(void);

   /** option value has changed */
   void slotSetOption(int num);

   void showPage (const QModelIndex &index, bool delay_smoothing = true);

   /** move left a page in the current stack */
   void pageLeft (void);

   /** move right a page in the current stack */
   void pageRight (void);

   /** move left a stack in the current stack */
   void stackLeft (void);

   /** move right a stack in the current stack */
   void stackRight (void);

   /** switch between desktop and page view */
   void showDesktop ();

   /** swap between desktop and page view */
   void swapDesktop ();

   /** scan a page or group of pages into the current directory */
   void scan (void);

   /** stop the scan in progress

      \param cancel  true to cancel the scan now (else just stops
                     after current page). The scan is given up on if
                     the scanner has not let it stop within
                     kCancelWaitMs */
   void stopScan (bool cancel);

   /** is the scan waiting for the user to clear the scanner? */
   bool scanWaiting (void) const { return _scan_waiting; }

   /** tell a waiting scan that the scanner is clear, as pressing the
       scanner's own Scan button does */
   void resumeScan (void);

   /** scan a page or group of pages under control of the pscan dialogue */
   void pscan (void);

   /** show the camera panel, to photograph pages into a stack */
   void camera (void);

   /** file a picture from a camera as the next page of the camera's
       stack. The first one starts the stack, in the folder which is
       shown, named as the scan panel has it, as a scan would be

      \param jpeg   the picture, a whole JPEG file
      \returns an empty string if OK, else what went wrong */
   QString cameraAddPage (const QByteArray &jpeg);

   /** take a picture from a camera and file the page, or pages, in it

       The pages are found, cut out and made upright in the background
       and filed in the camera's stack once that is done, in the order
       the pictures were given: cameraFiled() says when. With mode
       Pagefind::Mode_whole the picture is the page, and if nothing is
       waiting it is filed before this returns.

       The picture itself can be kept too, in a second stack beside the
       first, named after it with '_camera' added. That is not done for
       a folder on a server.

      \param jpeg   the picture, a whole JPEG file
      \param mode   how many pages to look for, a Pagefind::Mode
      \param keep   true to keep the picture as well as its pages
      \returns an empty string if OK, else what went wrong */
   QString cameraAddPicture (const QByteArray &jpeg, int mode, bool keep);

   /** \returns the number of pictures given to cameraAddPicture() whose
                pages are still to be filed */
   int cameraPending (void) const;

   /** keep the camera's stack, as the end of a scan does: its text is
       read if that is turned on and, in a folder on a server, it is
       uploaded. Any problem is reported. This waits for the pages of
       any pictures still to be filed */
   void cameraDone (void);

   /** throw the camera's stack away, along with the pictures kept and
       any still waiting to be made pages of */
   void cameraCancel (void);

   /** \returns the number of pages in the camera's stack, 0 if there
                is none */
   int cameraPages (void) const;

   /** update buttons on the pscan dialogue */
   void updatePscan (void);

   /** open the options dialogue */
   /** show the options

      \param assistant  start at the tab about the assistant */
   void options (bool assistant = false);

   /** allow the user to select a scanner to use */
   void selectScanner (void);

   /** allow the user to change the scanner settings */
   void scannerSettings (void);

   /** close and reopen the scanner connection, then reapply the current
       preset. Use after the scanner has slept and woken up. */
   void reconnectScanner (void);

   /** ensures there is a current scanner - returns false on failure, true if ok */
   bool ensureScanner (void);

   /** select all items in current directory */
   void selectAll (void);

   /** arrange items by given type (t_arrangeBy...) */
   void arrangeBy (t_arrangeBy type);

   /** resize all the items in this directory */
   void resizeAll ();

   void rotate (int degrees);

   /** transform the current page of the selection (or the page being
       shown in the page view) */
   void transformPages (File::e_transform op);

   void flip (bool horiz);

   /** set whether a smooth (but slow) scaling algorithm is used */
   void setSmoothing (bool smooth);

   /** returns true if smoothing should be used */
   bool isSmoothing (void);

   /** save scanner device settings */
   void saveSettings (void);

   /** check the buttons on the scanner */
   void checkButtons (void);

private slots:
   /** redisplay a page if its image has changed and it is shown */
   void slotPageContentChanged (const QModelIndex &index, int pagenum);

   //! called when pending changes to the ScanDialog are complete (these happen while scanning)
   void slotPendingDone (void);

   void savePrintSettings (void);

   void openPrintopt (void);

   /** handle a new stack being started. We add it to the model with the
       given name (or a default one if this is blank. From now on we expect
       to get pages until the stack is complete.

      \param stackName  suggested stack name*/
   void slotStackNew (const QString &stack_name);

   /** handle the completion of scanning

      \param status  Sane status - will be reported if there is an error
      \param msg     a final message to display
      \param err     an error to display (normally NULL) */

   void slotScanComplete (SANE_Status status, const QString &msg, const err_info *err);

   /** handle a new page signal. We add the page to maxdesk and update the
       display with the information given.

      \param mp      the new page in compressed form ready for maxdesk
      \param coverageStr the page coverage
      \param infoStr information about the page for the user (e.g. coverage) */
   void slotStackNewPage (const Filepage *mp, const QString &coverageStr,
      const QString &infoStr);

   /** handle a signal that the stack is now confirmed. We tell the model
       to confirm the stack */
   void slotStackConfirm (void);

   /** handle a signal that the stack is cancelled and should be deleted. We
       pass this message on to the model */
   void slotStackCancel (void);

   void progress (const QString &str);

   /** set the target total for the progress bar

      \param total   total number of bytes expected from scan
      \param page    the page being started */
   void slotStackPageStarting (int total, const PPage *page);

   /** set the current progress value
      \param page    the page in progress */
   void slotStackPageProgress (const PPage *page);

   /** handle double-feed detection from scanner */
   void slotDoubleFeedDetected (void);

   /** report something the user has to put right at the scanner

      \param msg   what happened, or empty once it is over */
   void slotScanProblem (const QString &msg);

   /** note whether the scan is waiting for the user to clear the
       scanner, so that Scan can be offered as a way of saying it is

      \param waiting   true while the scan is waiting */
   void slotScanWaiting (bool waiting);

   void slotWarning (const QString &str);

private:
   /** put a stack which has just been scanned, or photographed, in the
       record of activity, with each of its pages under it */
   void recordScan (File *file);

   /** print a page if it is in range

      \param seq     The page number of this page within the whole print job
                     (0 = first)
      \param ind     Model index of stack to print from
      \param pnum    Page within stack (0 = first)
      \param numpages Number of pages in stack */
   err_info *printPage (int seq, QModelIndex &ind, int pnum, int numpages);

   /** print all pages of the given stacks to _printer using the options
       in _opt. This is the part of print() which runs after the user
       accepts the print dialogue */
   void printPages (QModelIndexList &list);

   //! set up the scan dialog and the paper sizes
   void setupScanDialog (void);

   /** scan once into a folder, as scanInto() does

      \returns true if the scanner could not be reached, so nothing was
               scanned */
   bool scanOnce (QModelIndex dir_ind);

   /** find the scanner again, once it cannot be reached: try reopening
       it, then ask whether it is on and connected for as long as the
       person says to try again

      \returns true if it is open again */
   bool findScanner (void);

   //! what to say about a scanner which is there but not answering
   static QString stuckText (void);

   //! reopen the scanner, returning true if it opens
   bool reopenScanner (void);

   //! bring what depends on the scanner's handle up to date with a new one
   void scannerReopened (void);

   //! drop the scan dialog and the paper sizes, if there are any
   void dropScanDialog (void);

   /** ask the scanner for JPEG pages, or not, as the options now say */
   void updateCompression (void);

   /** add a new image to the current stack */
   void newImage (char *buf, int size);

   /** draw some text with a background

       The text is drawn either on the left, right or centre of the very
       bottom of the printable area. This position is the first line,
       where linenum = 0. The second line of text (linenum=1) is immediately
       above this line.

       The background and text colours are set by _opt->fillColour and
       _opt->textColour

       This function supports printing the text in two parts, with the first
       being in shown in bold font.

      \param flags   alignment flags: Qt::AlignLeft, Qt::AlignRight, Qt::AlignHCenter
      \param text    text to draw
      \param linenum line number to put text on (normally 0 for the first line)
      \param do_bold text consists of two lines separated by \n. The first should be drawn
                     in bold followed by ": ", then the second immediately after it on the
                     same line */
   void drawTextOnWhite (int flags, QString text, int linenun = 0, bool do_bold = false);

   /** ensure that we have a current stack, creating a new one if necessary

      \param stack_name    name of stack to create
      \param page_name     name of page to create
      \param parameters    current sane parameters */
   err_info *ensureStack (QString &stack_name, QString &page_name,
         SANE_Parameters &parameters);

   /** connect up the scanner signals */
   void connectScanner (void);

   /** Give up on the scan in progress if it has not ended after a while

      \param ms   how long to wait from now */
   void giveUpAfter (int ms);

   /** Say in the panel if the scan has been waiting for the scanner far
       longer than it should, and that Cancel stops it */
   void checkScanStall (void);

   /** Stop waiting for a scan which the scanner is not answering. What
       the scanning thread has sent so far is taken in, and the stack
       being scanned into is settled: kept if Paperman is quitting and it
       has pages, else thrown away as a cancelled scan's is. The thread
       is left to finish once the back end returns, keeping the scanner
       until then, and is tidied by stuckScanDone() */
   void leaveScan (void);

   /** Tidy up a scan left by leaveScan(), once its thread has finished,
       and make the scanner ready for the next */
   void stuckScanDone (void);

   /**
    * @brief Search for directories matching a string
    * @param matches    List of matches to update
    * @param baseLen    Number of characters to omit at the start of each match
    * @param dirPath    Directory to scan
    * @param match      String to match
    * @param op         Operation, to show progress
    *
    * Adds dirPath if it matches the match string, then scans directories within
    * dirPath recursively.
    */
   void addMatches(QStringList& matches, uint baseLen, const QString &dirPath,
                   const QString &match, Operation *op);

   // Holds the Mainwidget
   static Mainwidget *_singleton;

private:
   Desktopwidget *_desktop;
   Pagewidget *_page;
   Desktopmodel *_contents;   //!< the model for the desktop items
   Desktopview *_view;

   /** the current scanner being used, 0 if none */
   QScanner *_scanner;

   /** the current scan dialogue */
   ScannerOptions *_scanDialog;

   /** the current pscan dialogue */
   Pscan *_pscan;

   /** the camera panel, once it has been shown */
   Camerapanel *_camera_panel = nullptr;

   /** the stack the camera's pages are going into, if there is one */
   CameraScan *_camera_scan = nullptr;

   /** the directory that stack is in */
   QString _camera_path;

   /** the name its pages are filed under, to begin with */
   QString _camera_page_name;

   /** the stack the camera's own pictures are kept in, if they are */
   CameraKeep *_camera_keep = nullptr;

   /** makes pages of the camera's pictures, once it has been needed */
   CameraPages *_camera_pages = nullptr;

   /** start the camera's stack, if it has none
      \returns an empty string if OK, else why not */
   QString cameraStart (void);

private slots:
   //! file the pages of a picture, which CameraPages has made
   void cameraProcessed (const QByteArrayList &pages, bool found);

private:

   //! whether the pscan dialogue was open is noted, as Paperman closes
   bool _pscanNoted = false;

   /** the current options dialogue */
   Options *_options;

   //! reads the text of stacks' pages in the background
   OcrReader *_ocr_reader;

   PaperSizes *_sizes;     //!< the paper sizes of the scanner, if open

   /** number of bytes we expect to receive for the page being scanned */
   int _progressTotal;

   bool _smooth;            //!< sets whether smooth scaling is used or not
   QTimer *_buttonTimer;    //!< timer to control checking scanner buttons
   bool _watchButtons;      //!< true to watch buttons
   int _buttonFails;        //!< checks of the buttons failed in a row

   //! information about a print job in progress
   Printopt *_opt;         //!< our print options dialogue
   QModelIndexList *_list; //!< list of stacks to print
   QPrinter *_printer;     //!< our printer
   QPrintDialog *_dialog;  //!< the printer dialog (to which we add Printopt)
   bool _saved;            //!< true if settings were saved
   bool _printing = false; //!< fetching stacks from a server to print
   int _from_page;         //!< from page to print
   int _to_page;           //!< to page to print
   bool _new_page;         //!< true if we need to call newPage() before starting
   QRect _body;            //!< bounding rectangle for images
   QRect _printable;       //!< printable area of the page
   QPainter *_painter;     //!< our painter
   int _pagecount;         //!< total number of pages being printed
   bool _reverse;          //!< printing pages in reverse order

   //! information about a scanning job in progress
   bool _scanning;         //!< true if scanning
   bool _scan_waiting;     //!< scan is waiting for the scanner to be cleared
   bool _scan_cancelling;  //!< true if cancelling the scan
   bool _scan_ok;          //!< true if the last scan completed without error
   bool _scan_lost = false;   //!< the scanner could not be reached at all
   int _scan_pages;        //!< pages received in the current scan
   QList<qint64> _scan_page_times;  //!< when recent pages arrived, ms into the scan
   qint64 _scan_first_page;  //!< when the first page arrived, ms into the scan, or -1
   QTimer *_scan_rate_timer;  //!< refreshes the page rate while scanning
   struct {
      QElapsedTimer wall;  //!< since the scan started
      double gui_cpu;      //!< GUI-thread CPU seconds when the scan started
      int progress;        //!< progress messages received
      int max_behind;      //!< most sides the display was behind the scan
      } _scan_stats;       //!< for PAPERMAN_SCAN_STATS
   QString _scan_summary;  //!< result message from the last scan
   bool _console;          //!< report scan progress on stdout
   QMap<QString, QString> _scan_options;  //!< options to apply before scanning
   struct pageturn {
      int num;         //!< scanner option which was turned round
      SANE_Word was;   //!< what it held before
      };
   QList<pageturn> _page_turned;  //!< what applySidewaysPageSize() changed
//   Paperstack *_stack;     //!< paper stack to scan into
   Paperscan *_scan;       //!< the current scan in progress
   Paperscan *_stuck_scan = nullptr;  //!< a scan left in the back end
   bool _scan_left = false;   //!< the scan in progress has been left
   int _scan_give_up_ms = -1; //!< when to give up on it, or -1 never
   QElapsedTimer _scan_give_up;   //!< since giveUpAfter() was asked
   bool _quitting = false;    //!< Paperman is closing
   bool _scan_stalled = false;    //!< said the scanner is not answering
   bool _scan_stack_open = false; //!< a stack is being scanned into
   int _scan_stack_pages = 0; //!< and the pages it has so far

   Mainwindow *_mainwindow = nullptr;
   QString _scan_path;     //!< directory path we are scanning into
   };


#endif

