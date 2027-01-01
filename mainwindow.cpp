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

#include <stdio.h>
#include <stdlib.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/val.h>
#include <emscripten/em_js.h>
#endif

#include <QtGui>
#include <QActionGroup>
#include <QDir>
#include <QCloseEvent>
#include <QDockWidget>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <qvariant.h>

#include "utils.h"


/****************************************************************************
** ui.h extension file, included from the uic-generated form implementation.
**
** If you want to add, delete, or rename functions or slots, use
** Qt Designer to update this file, preserving your code.
**
** You should not define a constructor or destructor in this file.
** Instead, write your code in functions called init() and destroy().
** These will automatically be called by the form's constructor and
** destructor.
*****************************************************************************/

#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QProgressBar>

#include "qstatusbar.h"
#include "qstring.h"

#include "activitydialog.h"
#include "remotebackend.h"
#include "backgrounddialog.h"
#include "blockwatch.h"
#include "camera.h"
#include "clientconf.h"
#include "config.h"

#include "ui_about.h"
#include "desktopmodel.h"
#include "desktopundo.h"
#include "desktopwidget.h"
#include "help.h"
#include "maildialog.h"
#include "dirmodel.h"
#include "mainwidget.h"

#include <QShortcut>
#include <QTimer>
#include "mainwindow.h"
#include "ocrreader.h"
#include "pagewidget.h"
#include "qscanner.h"
#include "crashdialog.h"
#include "askpane.h"
#include "assistant.h"
#include "updatecheck.h"
#include "utils.h"
#include "xmlconfig.h"


/*
 *  Constructs a Mainwindow as a child of 'parent', with the
 *  name 'name' and widget flags set to 'f'.
 *
 */
Mainwindow::Mainwindow(QWidget* parent, const char* name, Qt::WindowFlags fl)
    : QMainWindow(parent, fl)
{
   setObjectName(name);
   _progress = 0;
   _operations = 0;
   _label = 0;
   setupUi(this);

#ifdef Q_OS_WASM
   // a browser has no folders of its own to keep papers in
   actionAddRepository->setVisible (false);

   // nor can it run the assistant's command
   actionAsk->setVisible (false);

   // nor wait for the user to come back from signing in to Google
   actionGmail->setVisible (false);
#endif
   utilSetIcons(this);

   scanPanelShown(false);
   init();
   _welcome_shown = false;
   _desktop = _main->getDesktop ();
   _main->setMainwindow(this);
   QSettings qs;

   utilInit(qs.value("files/group").toString());

   /* On a first run there is no size saved, and the one in the form,
      874 x 821, suits no screen: on a large one it leaves most of it
      empty and on a small one it goes behind the task bar. Take most of
      the screen instead, leaving a margin so that the window still looks
      like one */
   if (!restoreGeometry(qs.value("mainwindow/geometry").toByteArray()))
      {
      QRect avail = screen()->availableGeometry();

      resize(avail.size() * 4 / 5);
      move(avail.center() - rect().center());
      }
   makeAskDock();
   restoreState(qs.value("mainwindow/state").toByteArray());
   updateAsk();
   connect(_ask_dock, &QDockWidget::visibilityChanged, this,
           [this](bool shown) {
      /* the window has not been laid out again yet, so the desktop still
         has the widths from before */
      if (!shown)
         keepStackWidth(_desktop->sizes());
   });

   // the pane follows the folder shown from one repository to another
   connect(_desktop, SIGNAL(updateDone()), this, SLOT(updateAsk()));
   bool dir_filter = qs.value("mainwindow/dir_filter").toBool();
   actionDirFilter->setChecked(dir_filter);
   _desktop->setDirFilter(dir_filter);

   // the stacks are shown one way or the other
   QActionGroup *views = new QActionGroup(this);

   views->addAction(actionAsIcons);
   views->addAction(actionAsDetails);
   if (_desktop->showingDetails())
      actionAsDetails->setChecked(true);
   else
      actionAsIcons->setChecked(true);

   /* to stop the status bar rising all the time, set its maximum size,
      leaving room for a line of text in the font in use */
   QSize size = QSize (5000, qMax (20, statusBar ()->fontMetrics ().height ()
                                       + 8));
   statusBar ()->setMaximumSize (size);

   /* how much text is still to be read in the background, when any is;
      pressing it shows the stacks waiting, where reading can be stopped */
   _reading = new QPushButton (this);
   _reading->setObjectName ("readingStatus");
   _reading->setFlat (true);
   _reading->setFocusPolicy (Qt::NoFocus);
   _reading->setToolTip (tr ("Paperman reads the text of scanned pages in "
      "the background, so that they can be found by what they say. Press "
      "to see what is waiting, or to pause or stop it"));
   _reading->hide ();
   statusBar ()->addPermanentWidget (_reading);
   connect (_reading, &QPushButton::clicked, actionBackground,
            &QAction::trigger);
   connect (_main->ocrReader (), &OcrReader::progress, this,
            &Mainwindow::readingChanged);

   // the connection to a server, if any, is shown on the right
   statusBar ()->addPermanentWidget (_desktop->netStatus ());
   connect (_main->getDesktop (), SIGNAL (updateDone ()),
         this, SLOT (welcome ()));
   connect (_main->getDesktop (), SIGNAL (undoChanged ()),
         this, SLOT (undoChanged ()));
   undoChanged ();

   Operation::setReceiver(this);

   addAction(actionPscan);
   addAction(actionScango);
   addAction(actionCamera);
   updateCameraAction();

   /* with PAPERMAN_SNAP=<dir>, save what is on screen once a second (or
      every PAPERMAN_SNAP_MS milliseconds), to see what the display
      actually showed when, against a log */
   _snapTimer = 0;
   _snapCount = 0;
   _snapDir = QString::fromLocal8Bit(qgetenv("PAPERMAN_SNAP"));
   if (!_snapDir.isEmpty() && QDir().mkpath(_snapDir)) {
      /* --clean-snaps: start with an empty directory, so the files are
         only this run's. Only our own files are touched */
      if (!qgetenv("PAPERMAN_SNAP_CLEAN").isEmpty()) {
         QDir dir(_snapDir);
         foreach (const QString &old,
                  dir.entryList(QStringList() << "snap-*.jpg", QDir::Files))
            dir.remove(old);
      }
      _snapTimer = new QTimer(this);
      connect(_snapTimer, SIGNAL(timeout()), this, SLOT(snapWindow()));
      _snapClock.start();
      int interval = qgetenv("PAPERMAN_SNAP_MS").toInt();
      _snapTimer->start(interval > 0 ? interval : 1000);
   }
}


void Mainwindow::snapWindow()
{
   if (!isVisible())
      return;

   /* grab the screen's pixels rather than render the widgets, so the
      snapshot shows what the user sees even when the display has not
      caught up with the widgets' state */
   QScreen *scr = screen();
   if (!scr)
      return;
   QPixmap pm = scr->grabWindow(winId());
   if (pm.isNull())
      return;
   /* name by elapsed milliseconds, so frames line up with a timestamped
      log at better than a second */
   QString name = QString("%1/snap-%2-%3ms.jpg").arg(_snapDir)
      .arg(++_snapCount, 4, 10, QChar('0'))
      .arg(_snapClock.elapsed(), 6, 10, QChar('0'));
   pm.save(name, "jpg", 85);
}


/*
 *  Destroys the object and frees any allocated resources
 */
Mainwindow::~Mainwindow()
{
   /* an answer on its way uses the desktop, so see that none is left by
      the time that goes */
   delete _ask_dock;

   /* The page view decodes thumbnails on a background thread, reading
      from the desktop model through a bare pointer. Qt destroys child
      widgets in its own order, so that model can go while the thread is
      still in a decode, which crashes. This destructor body runs before
      any of the children, so it is the one place the thread can be
      stopped while everything it touches is still there */
   if (_main && _main->getPage ())
      _main->getPage ()->stopRendering ();

   /* an operation which outlives the window would report to a window
      that is no longer there */
   Operation::setReceiver (0);
    // no need to delete child widgets, Qt does it all for us
}

void Mainwindow::startup(const QStringList& dirs, const QString& serverUrl)
{
   Desktopwidget *desktop;

   // get the desktop (this has the directory tree and page splitter view)
   desktop = _main->getDesktop ();

   QList<err_info> err_list;

   err_list = desktop->addRepositories(dirs);

   show ();
   QModelIndex ind = QModelIndex();
   desktop->selectDir (ind);

   // attach servers, which come as they answer
   connectServers (serverUrl);

   if (err_list.size ())
      {
      QString msg;

      msg = tr("%n error(s) on startup", "", err_list.size ());
      msg.append (":\n");
      foreach (const err_info &err, err_list)
         msg.append (QString ("%1\n").arg (err.errstr));
      QMessageBox::warning (0, "Paperman", msg);
      }
}


void Mainwindow::connectServers(const QString &serverArg)
{
   /* The server named on the command line, if any, may be a name from
      client.conf or a host to look for a server on, so --server works
      the same way as it does for paperman-client.  Work out which first,
      so that it is not attached twice if client.conf lists it too. */
   _hasServers = !serverArg.isEmpty() || !ClientConfig::load().isEmpty();
   if (!serverArg.isEmpty()) {
      ClientConfig::resolve(serverArg, this, [this, serverArg](
                               const QUrl &url, const QString &error) {
         if (url.isEmpty()) {
            reportServerError(serverArg, error);
            connectConfigured(QUrl());
            return;
         }
         _main->getDesktop()->addRemoteServer(url, [this, serverArg](
                                                 const QString &err) {
            if (err.isEmpty())
               serverAttached();
            else
               reportServerError(serverArg, err);
         });
         connectConfigured(url);
      });
   } else {
      connectConfigured(QUrl());
   }
}


void Mainwindow::serverAttached()
{
   Desktopwidget *desktop = _main->getDesktop();

   /* the window opened with no folder to show if a server was all it
      had */
   if (desktop->getSelectedPath().isEmpty())
      desktop->selectDir(QModelIndex());
}


void Mainwindow::reportServerError(const QString &server,
                                   const QString &error)
{
   QMessageBox::warning(this, "Paperman",
      QString("Failed to connect to %1: %2").arg(server, error));
}


void Mainwindow::connectConfigured(const QUrl &except)
{
   /* Attach everything listed in client.conf but @except.  These are
      best effort: a server that is down must not stop the GUI from
      starting, so their failures are collected and reported together,
      once each has answered or failed, rather than being treated like
      the command-line one. */
   QStringList badLines;
   const QList<ServerEntry> configured = ClientConfig::load(&badLines);
   auto errors = std::make_shared<QStringList>();
   auto pending = std::make_shared<int>(1);

   for (const QString &line : badLines)
      *errors << QString("cannot parse \"%1\" in %2")
                    .arg(line, ClientConfig::configPath());

   auto finished = [this, errors, pending]() {
      if (--*pending || errors->isEmpty())
         return;
      QMessageBox::warning(this, "Paperman",
         QString("Some configured servers are unavailable:\n%1")
             .arg(errors->join("\n")));
   };

   for (const ServerEntry &entry : configured) {
      if (!except.isEmpty() && ClientConfig::sameServer(entry.url, except))
         continue;      // already attached

      ++*pending;
      _main->getDesktop()->addRemoteServer(entry.url, [this, entry, errors,
                                                       finished](
                                              const QString &err) {
         if (err.isEmpty())
            serverAttached();
         else
            *errors << QString("%1 (%2): %3")
                          .arg(entry.name, entry.url.toString(), err);
         finished();
      });
   }
   finished();
}

void Mainwindow::shutdown()
{
   // write back any configuration changes (scanner type, etc.)
   if (xmlConfig)
      xmlConfig->writeConfigFile ();
   _main->saveSettings ();
   if (xmlConfig)
      delete xmlConfig;
}

int Mainwindow::runScan(const QString& repo, const QString& subdir,
                        const QString& device, int pages,
                        const QStringList& settings, bool autoColour,
                        int sideways, int blank)
{
   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop();
   Mainwidget *main = me._main;
   Dirmodel *dirs = desktop->getDirmodel();

   utilSetHeadless(true);
   main->setConsole(true);

   QMap<QString, QString> options;
   foreach (const QString &setting, settings) {
      int eq = setting.indexOf('=');
      if (eq <= 0) {
         fprintf(stderr, "Expected NAME=VALUE for --set, not '%s'\n",
                 qPrintable(setting));
         return 1;
      }
      options[setting.left(eq)] = setting.mid(eq + 1);
   }
   main->setScanOptions(options);

   // the configured repositories, then the one asked for if it is new
   QList<err_info> err_list = desktop->addRepositories(QStringList());
   foreach (const err_info &err, err_list)
      fprintf(stderr, "Warning: %s\n", err.errstr);

   QString repoPath;
   if (!repo.isEmpty()) {
      repoPath = QDir(repo).canonicalPath();
      if (repoPath.isEmpty()) {
         fprintf(stderr, "Repository '%s' not found\n", qPrintable(repo));
         return 1;
      }
      if (!dirs->index(repoPath + "/", 0).isValid()) {
         err_info *err = desktop->addDir(repoPath);
         if (err) {
            fprintf(stderr, "Cannot use repository '%s': %s\n",
                    qPrintable(repo), err->errstr);
            return 1;
         }
      }
   } else {
      if (!dirs->rowCount(QModelIndex())) {
         fprintf(stderr, "No repository is configured: use --repo\n");
         return 1;
      }
      repoPath = dirs->data(dirs->index(0, 0, QModelIndex()),
                            Dirmodel::FilePathRole).toString();
      if (repoPath.endsWith("/"))
         repoPath.chop(1);
   }

   QString path = repoPath;
   if (!subdir.isEmpty())
      path += "/" + subdir;
   if (!QDir(path).exists()) {
      fprintf(stderr, "Directory '%s' does not exist\n", qPrintable(path));
      return 1;
   }
   QModelIndex target = desktop->getDirIndex(path + "/");
   if (!target.isValid()) {
      fprintf(stderr, "Directory '%s' is not within a repository\n",
              qPrintable(path));
      return 1;
   }

   /* the scanner and page limit are taken from the saved scanner
      settings; override them for this run only */
   if (!xmlConfig)
      new XmlConfig ();
   QString old_device = xmlConfig->stringValue("LAST_DEVICE", QString());
   int old_single = xmlConfig->intValue("SCAN_SINGLE");
   bool old_auto_colour = xmlConfig->boolValue("SCAN_AUTO_COLOUR");
   int old_sideways = xmlConfig->intValue("SCAN_SIDEWAYS");
   int old_blank = xmlConfig->intValue("SCAN_BLANK");
   if (!device.isEmpty())
      xmlConfig->setStringValue("LAST_DEVICE", device);
   if (pages)
      xmlConfig->setIntValue("SCAN_SINGLE", pages);
   if (autoColour)
      xmlConfig->setBoolValue("SCAN_AUTO_COLOUR", true);
   if (sideways)
      xmlConfig->setIntValue("SCAN_SIDEWAYS", sideways);
   if (blank != -1)
      xmlConfig->setIntValue("SCAN_BLANK", blank);

   printf("Scanning into %s\n", qPrintable(path));
   main->scanInto(target);

   /* the window leaves blank pages showing, marked for removal, until
      the stack is left, so that they can be kept; nobody is looking
      here, so leave them out now */
   desktop->getPagewidget()->slotCommitScanStack();

   // and make the PDFs now, rather than once the event loop runs
   desktop->convertScans();

   xmlConfig->setStringValue("LAST_DEVICE", old_device);
   xmlConfig->setIntValue("SCAN_SINGLE", old_single);
   xmlConfig->setBoolValue("SCAN_AUTO_COLOUR", old_auto_colour);
   xmlConfig->setIntValue("SCAN_SIDEWAYS", old_sideways);
   xmlConfig->setIntValue("SCAN_BLANK", old_blank);

   if (!main->scanOk() || !main->scanPages()) {
      fprintf(stderr, "Scan failed: %s\n", qPrintable(main->scanSummary()));
      return 1;
   }
   return 0;
}


void Mainwindow::runGui(QApplication& app, QStringList args,
                        const QString& serverUrl)
    {
    Mainwindow *me;

    app.setWindowIcon(QIcon(":/images/images/paperman.png"));

    /* report each time the window waits for a server, to find those
       which are left */
    if (!qEnvironmentVariableIsEmpty("PAPERMAN_BLOCKWATCH"))
        BlockWatch::watch(true, true);

    me = new Mainwindow();

    me->startup(args, serverUrl);
    me->offerRepository();

    // see whether there is a newer version, once a day
    UpdateCheck *check = new UpdateCheck(me);

    connect(check, &UpdateCheck::newer, me, &Mainwindow::newerVersion);
    check->start();

    // offer to send the reports of any crashes since the user was asked
    QTimer::singleShot(0, me, [me]() { CrashDialog::offer(me); });

    // once the window is up, as opening the scanner takes a while
    QTimer::singleShot(0, me, [me]() { me->_main->reopenPscan(); });
    app.exec();

    me->shutdown();
    delete me;

    /* A scanner which has stopped answering can leave calls into SANE
       going on in a thread of their own, see QScanner::callsLeft().
       Destroying the application, running the static destructors and
       unloading the libraries would pull everything from under them,
       which can crash or hang as Paperman goes, or wait for the scanner
       after all. Everything Paperman keeps has been written by now, so
       go at once, once what is waiting to be said has been */
    if (QScanner::callsLeft()) {
        qWarning() << "Paperman: not waiting for the scanner, which is"
                   << "not answering";
        utilReportFlush();
        fflush(stdout);
        fflush(stderr);
        _Exit(0);
    }
    }

void Mainwindow::undoChanged ()
   {
   Desktopundostack *undo = _main->getDesktop ()->getModel ()->getUndoStack ();

   delete actionUndo;
   delete actionRedo;
   actionUndo = undo->createUndoAction (menuEdit);
   actionRedo = undo->createRedoAction (menuEdit);
   actionUndo->setShortcut (tr ("Ctrl+Z"));
   actionRedo->setShortcut (tr ("Ctrl+Shift+Z"));
   menuEdit->insertAction(actionSearch, actionUndo);
   menuEdit->insertAction(actionSearch, actionRedo);
   }


void Mainwindow::welcome ()
   {
   if (!_welcome_shown)
      {
      statusBar()->showMessage (tr ("Welcome to Paperman, a scanning and filing application to help you manage your paper mountain"), 5000);
      _welcome_shown = true;
      }
   }

void Mainwindow::newerVersion (const QString &version, const QUrl &url)
   {
   if (!_newer)
      {
      _newer = new QLabel (this);
      _newer->setOpenExternalLinks (true);
      _newer->setTextFormat (Qt::RichText);
      // on the left of the connection to a server, if any
      statusBar ()->insertPermanentWidget (0, _newer);
      }
   _newer->setText (QString ("<a href=\"%1\">%2</a>")
                    .arg (url.toString ().toHtmlEscaped (),
                          tr ("Paperman %1 is available").arg (version)
                          .toHtmlEscaped ()));
   _newer->setToolTip (tr ("Open the page to download it from"));
   }

/*
 *  Sets the strings of the subwidgets using the current
 *  language.
 */
void Mainwindow::languageChange()
{
    retranslateUi(this);
}


void Mainwindow::saveSettings ()
   {
   QSettings settings;

   settings.setValue("mainwindow/geometry", saveGeometry());
   settings.setValue("mainwindow/state", saveState());
   settings.setValue("mainwindow/dir_filter", actionDirFilter->isChecked());

   _main->closing ();
   }


void Mainwindow::readingChanged ()
   {
   OcrReader *reader = _main->ocrReader ();
   bool any = reader->stacksLeft () > 0;

   if (any)
      _reading->setText ((reader->isPaused () ? tr ("Reading text paused: %1")
                                              : tr ("Reading text: %1"))
                            .arg (Backgrounddialog::leftText (reader)));
   _reading->setVisible (any);
   }


void Mainwindow::on_actionBackground_triggered (bool)
   {
   if (!_background)
      _background = new Backgrounddialog (_main->ocrReader (), this);
   _background->show ();
   _background->raise ();
   _background->activateWindow ();
   }


void Mainwindow::on_actionActivity_triggered (bool)
   {
   Desktopwidget *desktop = _main->getDesktop ();
   Desktopmodel *model = desktop->getModel ();

   if (!_activity)
      {
      _activity = new Activitydialog (this);
      connect (_activity, &Activitydialog::stackChosen, desktop,
               [desktop] (const QString &pathname, int page) {
         desktop->showStack (pathname, page);
      });

      connect (_activity, &Activitydialog::putBackWanted, desktop,
               [this, desktop] (const QList<Activitydialog::Move> &moves) {
         QString error = desktop->putBack (moves);

         if (!error.isEmpty ())
            QMessageBox::warning (_activity, tr ("Paperman"), error);
      });
      connect (_activity, &Activitydialog::folderChosen, desktop,
               [desktop] (const QString &pathname) {
         QModelIndex ind = desktop->findDir (pathname);

         if (ind.isValid ())
            desktop->selectDir (ind);
      });

      /* it follows the record as it grows, with what is done to stacks
         and to folders, and the repository shown */
      auto grown = [this] (const QString &root) {
         if (QDir (root) == QDir (_activity->root ()))
            _activity->refresh ();
      };

      connect (model, &Desktopmodel::activityRecorded, _activity, grown);
      connect (desktop->getDirmodel (), &Dirmodel::activityRecorded,
               _activity, grown);
      connect (model, &Desktopmodel::dirChanged, _activity,
               [this] (QString &dirPath, QModelIndex &) {
         showActivityFor (dirPath);
      });
      }
   showActivityFor (model->getDirPath ());
   _activity->show ();
   _activity->raise ();
   _activity->activateWindow ();
   }


void Mainwindow::showActivityFor (const QString &dir)
   {
   Desktopmodel *model = _main->getDesktop ()->getModel ();
   QString root, repo;
   RemoteBackend *remote = model->activityServer (dir, root, repo);

   if (!_activity)
      return;
   if (!remote)
      {
      _activity->setRoot (model->activityRoot (dir));
      return;
      }

   /* a folder on a server: the server keeps the record, if it is new
      enough to, and says when a stack changes, by whoever's doing */
   QPointer<RemoteBackend> server (remote);
   std::function<void (Activitydialog::Fetched)> fetch;

   if (remote->hasActivity ())
      fetch = [this, server, repo] (Activitydialog::Fetched done) {
         if (!server)
            {
            done (QList<Activity> (), tr ("the server has gone"));
            return;
            }
         server->fetchActivity (repo, Activitydialog::max_entries, _activity,
                                [done] (const QString &error,
                                        const QList<Activity> &acts) {
            done (acts, error);
         });
      };
   _activity->setServer (root, fetch);

   // made once for each server, however often its folders are shown
   connect (remote, &RemoteBackend::recordGrown, _activity,
            &Activitydialog::serverGrown, Qt::UniqueConnection);
   }


//! whether to ask before quitting; see allowQuitQuestion()
static bool quit_question_allowed = true;

void Mainwindow::allowQuitQuestion (bool allow)
   {
   quit_question_allowed = allow;
   }


bool Mainwindow::okToQuit ()
   {
   OcrReader *reader = _main->ocrReader ();

   if (_quit_agreed || !quit_question_allowed || !reader->stacksLeft ())
      return true;

   QMessageBox box (QMessageBox::Question, tr ("Quit Paperman"),
      (reader->isPaused ()
          ? tr ("Paperman has not finished reading the text of scanned "
                "pages: %1.")
          : tr ("Paperman is still reading the text of scanned pages: %1."))
         .arg (Backgrounddialog::leftText (reader)), QMessageBox::NoButton,
      this);

   box.setObjectName ("quitReading");
   box.setInformativeText (tr ("It carries on from where it stopped the "
      "next time Paperman starts."));

   QPushButton *quit = box.addButton (tr ("Quit"), QMessageBox::AcceptRole);

   box.addButton (tr ("Keep reading"), QMessageBox::RejectRole);
   box.setDefaultButton (quit);
   box.exec ();

   // quitting closes the window, which must not ask again
   _quit_agreed = box.clickedButton () == quit;
   return _quit_agreed;
   }


void Mainwindow::closeEvent(QCloseEvent *event)
   {
   if (!okToQuit ())
      {
      event->ignore ();
      return;
      }
   saveSettings ();
   QMainWindow::closeEvent(event);
   }


void Mainwindow::init ()
{
   connect (_main->getPage (), SIGNAL (newContents (QString)),
            this, SLOT (statusUpdate (QString)));
   connect (_main, SIGNAL (newContents (QString)),
            this, SLOT (statusUpdate (QString)));
   connect (_main->getDesktop (), SIGNAL (newContents (QString)),
            this, SLOT (statusUpdate (QString)));
}

void Mainwindow::setSearchEnabled(bool enable)
{
   actionSearch->setEnabled(enable);
}

void Mainwindow::on_actionPrint_triggered(bool)
{
   _main->print ();
}


void Mainwindow::on_actionExit_triggered(bool)
{
   if (!okToQuit ())
      return;
   saveSettings ();
   qApp->quit ();
}


void Mainwindow::on_actionAbout_triggered(bool)
{
   Ui::About about;
   QDialog *widget = new QDialog;

   about.setupUi(widget);
   about.version->setText (QString ("Version %1: %2, %3").arg (CONFIG_version_str)
      .arg (__DATE__).arg (__TIME__));
   widget->show ();
   widget->exec ();
}

void Mainwindow::on_actionGuide_triggered(bool)
{
   Help::show (Help::Guide);
}

void Mainwindow::on_actionKeys_triggered(bool)
{
   Help::show (Help::Keys);
}

void Mainwindow::on_actionTroubleshooting_triggered(bool)
{
   Help::show (Help::Troubleshooting);
}

void Mainwindow::on_actionGotoFolder_triggered(bool)
{
   _main->getDesktop()->goToFolder();
}


void Mainwindow::scanPanelShown(bool shown)
{
   /* Ctrl-F always, and F4 as well unless the scan panel is open, as it
      uses that for its own folder box */
   if (shown)
      actionGotoFolder->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_F)});
   else
      actionGotoFolder->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_F),
                                      QKeySequence(Qt::Key_F4)});
}


void Mainwindow::on_actionSearch_triggered(bool)
{
   getDesktop()->activateSearch();
}

void Mainwindow::makeAskDock()
{
   _ask_dock = new QDockWidget(this);
   _ask_dock->setObjectName("askDock");
   _ask_dock->setAllowedAreas(Qt::LeftDockWidgetArea
                              | Qt::RightDockWidgetArea);
   _ask_panes = new QStackedWidget(_ask_dock);
   _ask_none = new QLabel(_ask_panes);
   _ask_none->setObjectName("askNone");
   _ask_none->setWordWrap(true);
   _ask_none->setAlignment(Qt::AlignTop | Qt::AlignLeft);
   _ask_none->setMargin(8);
   _ask_panes->addWidget(_ask_none);
   _ask_dock->setWidget(_ask_panes);
   _ask_dock->setWindowTitle(tr("Ask about papers"));
   addDockWidget(Qt::RightDockWidgetArea, _ask_dock);
   _ask_dock->hide();
}


void Mainwindow::keepStackWidth(const QList<int> &before)
{
   QTimer::singleShot(0, _desktop, [this, before] {
      if (!_ask_dock->isFloating())
         _desktop->keepStackWidth(before);
   });
}


void Mainwindow::updateAsk()
{
   if (_ask_dock->isHidden())
      return;
   if (Assistant::enabled())
      fillAsk();
   else
      _ask_dock->hide();
}


void Mainwindow::fillAsk()
{
   QString why;
   AskPane *pane = _desktop->askPane(why);

   _ask_none->setText(why);
   if (pane && _ask_panes->indexOf(pane) < 0)
      _ask_panes->addWidget(pane);
   _ask_panes->setCurrentWidget(pane ? static_cast<QWidget *>(pane)
                                     : _ask_none);
   _ask_dock->setWindowTitle(pane ? pane->windowTitle()
                                  : tr("Ask about papers"));
}


AskPane *Mainwindow::showAsk()
{
   if (!Assistant::enabled())
      return nullptr;
   fillAsk();
   if (_ask_dock->isHidden()) {
      const QList<int> before = _desktop->sizes();

      _ask_dock->show();
      keepStackWidth(before);
   }
   _ask_dock->raise();

   AskPane *pane = qobject_cast<AskPane *>(_ask_panes->currentWidget());

   if (pane) {
      // it may be in a window of its own
      pane->window()->activateWindow();
      pane->present();
   }
   return pane;
}


void Mainwindow::on_actionAsk_triggered(bool)
{
   if (Assistant::enabled()) {
      showAsk();
      return;
   }

   // it is off at first, so say so rather than have no sign of it
   QMessageBox box(QMessageBox::Information, tr("Paperman"),
                   tr("Asking about your papers uses an AI model, which is "
                      "off. It can be turned on in the options, under "
                      "Assistant, which say what is sent."),
                   QMessageBox::Cancel, this);
   QPushButton *open = box.addButton(tr("Options..."),
                                     QMessageBox::AcceptRole);

   box.setObjectName("askOff");
   box.exec();
   if (box.clickedButton() == open)
      _main->options(true);
}

QString Mainwindow::defaultRepository (void)
   {
   return QStandardPaths::writableLocation (QStandardPaths::DocumentsLocation)
          + "/Paperman";
   }

bool Mainwindow::needsRepository (void)
   {
   return !_hasServers && !_desktop->getDirmodel ()->rowCount (QModelIndex ());
   }

QStringList Mainwindow::browserKeys (const QList<QKeySequence> &seqs)
   {
   QStringList out;

   for (const QKeySequence &seq : seqs)
      {
      if (seq.count () != 1)
         continue;   // a chord of keys, which a page cannot catch

#if QT_VERSION >= 0x060000
      QKeyCombination comb = seq [0];
      Qt::KeyboardModifiers mods = comb.keyboardModifiers ();
      int key = comb.key ();
#else
      int whole = seq [0];
      Qt::KeyboardModifiers mods (whole & Qt::KeyboardModifierMask);
      int key = whole & ~Qt::KeyboardModifierMask;
#endif
      QString code;

      if (key >= Qt::Key_A && key <= Qt::Key_Z)
         code = QString ("Key%1").arg (QChar ('A' + key - Qt::Key_A));
      else if (key >= Qt::Key_0 && key <= Qt::Key_9)
         code = QString ("Digit%1").arg (key - Qt::Key_0);
      else if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
         code = QString ("F%1").arg (key - Qt::Key_F1 + 1);
      else if (key == Qt::Key_Left)
         code = "ArrowLeft";     // Alt+Left goes back a page, say
      else if (key == Qt::Key_Right)
         code = "ArrowRight";
      else if (key == Qt::Key_Up)
         code = "ArrowUp";
      else if (key == Qt::Key_Down)
         code = "ArrowDown";
      else if (key == Qt::Key_Home)
         code = "Home";
      else if (key == Qt::Key_End)
         code = "End";
      else
         continue;

      bool fkey = code.startsWith ('F') && code.size () <= 3;

      if (!fkey && !(mods & (Qt::ControlModifier | Qt::AltModifier
                             | Qt::MetaModifier)))
         continue;

      QString held;

      if (mods & (Qt::ControlModifier | Qt::MetaModifier))
         held += 'C';
      if (mods & Qt::AltModifier)
         held += 'A';
      if (mods & Qt::ShiftModifier)
         held += 'S';

      QString name = held + "-" + code;

      if (!out.contains (name))
         out << name;
      }
   return out;
   }


QStringList Mainwindow::keysToKeep ()
   {
   QList<QKeySequence> seqs;

   for (QAction *act : findChildren<QAction *> ())
      seqs << act->shortcuts ();
   for (QShortcut *sc : findChildren<QShortcut *> ())
      seqs << sc->key ();

   // the desk nudges stacks with Alt and the arrows, which are no action
   for (int key : {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down})
      seqs << QKeySequence (Qt::ALT | key);
   return browserKeys (seqs);
   }


#ifdef Q_OS_WASM
/* Keep the keys named from the browser: it sees each key before the page
   does, and does what it does with it as well, such as opening its own
   Find bar for Ctrl+F. Telling it the key is dealt with stops that, and
   the page still gets the key. A few, such as Ctrl+W and Ctrl+T, the
   browser does not give up */
EM_JS (void, keep_keys_from_browser, (const char *names), {
   const keep = new Set (UTF8ToString (names).split (" "));

   window.addEventListener ("keydown", (ev) => {
      let held = "";

      if (ev.ctrlKey || ev.metaKey)
         held += "C";
      if (ev.altKey)
         held += "A";
      if (ev.shiftKey)
         held += "S";
      if (keep.has (held + "-" + ev.code))
         ev.preventDefault ();
   }, true);
});
#endif


void Mainwindow::offerRepository (const QString &dir)
   {
#ifdef Q_OS_WASM
   // the shortcuts are in place by now: keep their keys from the browser
   keep_keys_from_browser (keysToKeep ().join (' ').toUtf8 ().constData ());

   /* In a browser there are no folders to keep papers in: they are on
      the server which the page came from, so show that server's papers.
      It is remembered, like any other, and is there the next time */
   Q_UNUSED (dir);
   if (needsRepository ())
      {
      QString origin = QString::fromStdString (
         emscripten::val::global ("location") ["origin"].as<std::string> ());

      addServer (origin, [this, origin] (const QString &error) {
         if (!error.isEmpty ())
            QMessageBox::warning (this, "Paperman",
               tr ("Cannot show the papers on %1: %2").arg (origin, error));
      });
      }
   return;
#endif
   QSettings qs;

   if (!needsRepository () || qs.value ("offeredRepository").toBool ())
      return;

   QMessageBox box (QMessageBox::Question, "Paperman",
                    tr ("Paperman keeps papers in folders called "
                        "repositories, and has none yet.\n\n"
                        "Keep them in %1?")
                       .arg (QDir::toNativeSeparators (dir)),
                    QMessageBox::NoButton, this);
   box.setInformativeText (tr ("Another can be added at any time with "
                               "File > Add repository."));
   QPushButton *use = box.addButton (tr ("Use this folder"),
                                     QMessageBox::AcceptRole);
   QPushButton *other = box.addButton (tr ("Choose another..."),
                                       QMessageBox::ActionRole);
   box.addButton (tr ("Not now"), QMessageBox::RejectRole);
   box.setDefaultButton (use);
   box.exec ();

   /* only once answered, so that a first run which ends with the question
      still up, killed or crashed, asks again */
   qs.setValue ("offeredRepository", true);

   if (box.clickedButton () == use)
      {
      if (!QDir ().mkpath (dir))
         {
         QMessageBox::warning (this, "Paperman",
                               tr ("Cannot make the folder %1")
                                  .arg (QDir::toNativeSeparators (dir)));
         return;
         }
      _desktop->getModel ()->addRepository (dir);
      }
   else if (box.clickedButton () == other)
      _desktop->slotAddRepository ();
   }

void Mainwindow::on_actionAddRepository_triggered(bool)
{
   _desktop->slotAddRepository();
}

void Mainwindow::on_actionAddServer_triggered(bool)
{
   bool ok;
   QString arg = QInputDialog::getText(this, tr("Add server"),
      tr("Name or address of the machine which runs the server:"),
      QLineEdit::Normal, QString(), &ok).trimmed();

   if (!ok || arg.isEmpty())
      return;

   statusBar()->showMessage(tr("Looking for a server at %1").arg(arg));
   addServer(arg, [this, arg](const QString &error) {
      statusBar()->clearMessage();
      if (!error.isEmpty())
         QMessageBox::warning(this, "Paperman",
                              tr("Server %1: %2").arg(arg, error));
   });
}


void Mainwindow::addServer(const QString &arg, ServerAdded done)
{
   /* Take what the command line's --server does: the name of a server
      already listed, an address, or a machine to look for a server on */
   ClientConfig::resolve(arg, this, [this, done](const QUrl &url,
                                                 const QString &error) {
      if (url.isEmpty()) {
         done(error);
         return;
      }

      // attaching it again would show each of its repositories twice
      if (_desktop->getDirmodel()->hasServer(url)) {
         done(tr("its papers are already shown"));
         return;
      }

      _desktop->addRemoteServer(url, [this, url, done](const QString &err) {
         if (!err.isEmpty()) {
            done(err);
            return;
         }
         serverAttached();

         /* Remember it only now that it works, so that a mistyped
            address does not bring a complaint at every start */
         QString saveError;

         if (!ClientConfig::add(url, QString(), &saveError))
            done(tr("it will not be remembered: %1").arg(saveError));
         else
            done(QString());
      });
   });
}


void Mainwindow::on_actionDownloads_triggered(bool)
{
   qDebug() << "downloads";
   _desktop->showImports("~/Downloads");
}

void Mainwindow::on_actionDocuments_triggered(bool)
{
   qDebug() << "documents";
   _desktop->showImports("~/Documents");
}

void Mainwindow::on_actionDirectory_triggered(bool)
{
   qDebug() << "directory";
   QString dirName;
   dirName = QFileDialog::getExistingDirectory(this,
                                               "Select directory to import",
                                               dirName,
                                               QFileDialog::ShowDirsOnly);
   if (!dirName.isEmpty())
      _desktop->showImports(dirName);

}

void Mainwindow::on_actionGmail_triggered(bool)
{
   // it is kept, as what it fetched may be needed to do an undo again
   if (!_mail)
      _mail = new Maildialog([this](const QStringList &paths,
                                    const QStringList &from,
                                    const QString &folder,
                                    Maildialog::Added done) {
         _desktop->addPapers(paths, from, folder, _mail, done);
      }, this);
   _mail->show();
   _mail->raise();
   _mail->activateWindow();
}

void Mainwindow::on_actionFullScreen_triggered(bool)
{
   setWindowState(windowState() ^ Qt::WindowFullScreen);
}

Desktopwidget * Mainwindow::getDesktop()
{
   return _main->getDesktop ();
}


void Mainwindow::on_actionSwap_triggered(bool)
{
   _main->swapDesktop ();
}


void Mainwindow::statusUpdate (QString str)
{
    statusBar()->showMessage (str);
}


void Mainwindow::updateProgress(enum Operation::state_t state, int percent,
                                QString name)
   {
   switch (state) {
   case Operation::init: {
      /* an operation started while another is still running shares the
         bar which is already there: what it says is the name of the
         newest, which is the one making the progress */
      if (_operations++ && _label) {
         _label->setText (name);
         break;
      }
      statusBar()->clearMessage ();
      _label = new QLabel (name);
      _progress = new QProgressBar ();
      _progress->setRange (0, 100);
      _progress->setTextVisible (false);
      statusBar()->addWidget (_label, false);
      statusBar()->addWidget (_progress, true);
      QSize size = _progress->sizeHint ();
      size = QSize (5000, 20);
      _progress->setMaximumSize (size);
      size = _progress->sizeHint ();
      _progress->show ();
      _label->show ();
      break;
   }
   case Operation::uninit:
      /* the bar stays until the last operation using it has finished */
      if (_operations > 0 && --_operations)
         break;
      delete _progress;
      delete _label;
      _progress = 0;
      _label = 0;
      break;
   default:
      /* there may be no bar: an operation can be made before this
         window is told to listen, and then it reports progress which
         nothing has been set up for */
      if (_progress)
         _progress->setValue (percent);
   }
}


void Mainwindow::on_actionScango_triggered(bool)
{
   _main->scan ();
}


void Mainwindow::on_actionPscan_triggered(bool)
{
   _main->pscan ();
}


bool Mainwindow::event(QEvent *event)
{
   if (event->type() == QEvent::WindowActivate)
      updateCameraAction();
   return QMainWindow::event(event);
}


void Mainwindow::on_actionCamera_triggered(bool)
{
   _main->camera ();
}


void Mainwindow::updateCameraAction()
{
   bool have = Camera::present();

   actionCamera->setEnabled(have);
   actionCamera->setToolTip(have
      ? tr("Photograph pages with a camera (F7)")
      : tr("No camera found: plug one in to photograph pages"));
}


void Mainwindow::on_actionReconnectScanner_triggered(bool)
{
   _main->reconnectScanner ();
}



void Mainwindow::on_actionSelectall_triggered(bool)
{
   _main->selectAll ();
}


void Mainwindow::on_actionByPosition_triggered(bool)
{
    _main->arrangeBy (Mainwidget::byPosition);
}


void Mainwindow::on_actionByDate_triggered(bool)
{
    _main->arrangeBy (Mainwidget::byDate);
}


void Mainwindow::on_actionByName_triggered(bool)
{
    _main->arrangeBy (Mainwidget::byName);
}


void Mainwindow::on_actionBySize_triggered(bool)
{
    _main->arrangeBy (Mainwidget::bySize);
}


void Mainwindow::on_actionResize_all_triggered(bool)
{
    _main->resizeAll ();
}


void Mainwindow::on_actionRleft_triggered(bool)
{
   _main->rotate (-90);
}


void Mainwindow::on_actionRright_triggered(bool)
{
   _main->rotate (90);
}


void Mainwindow::on_actionHflip_triggered(bool)
{
   _main->flip (1);
}


void Mainwindow::on_actionVflip_triggered(bool)
{
   _main->flip (0);
}



void Mainwindow::on_actionOptions_triggered(bool)
{
   _main->options ();
}

void Mainwindow::on_actionOptionsm_triggered(bool)
{
   _main->options ();
}

void Mainwindow::on_actionDirFilter_triggered(bool state)
{
   _desktop->setDirFilter(state);
}

void Mainwindow::on_actionAsIcons_triggered(bool)
{
   _desktop->showDetails(false);
}

void Mainwindow::on_actionAsDetails_triggered(bool)
{
   _desktop->showDetails(true);
}
