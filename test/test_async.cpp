/*
License: GPL-2
*/

#include <algorithm>
#include <QClipboard>
#include <QInputDialog>
#include <QMessageBox>
#include <QMimeData>
#include <QTemporaryDir>
#include <QPushButton>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTableView>
#include <QtConcurrent>
#include <QtTest/QtTest>

#include "backgroundwork.h"
#include "test.h"

#include "../backendstats.h"
#include "../blockwatch.h"
#include "../desk.h"
#include "../askpane.h"
#include "../assistant.h"
#include "../desktopmodel.h"
#include "../desktopundo.h"
#include "../desktopview.h"
#include "../desktopwidget.h"
#include "../dirmodel.h"
#include "../dirview.h"
#include "../file.h"
#include "../filemax.h"
#include "../folderlist.h"
#include "../foldersel.h"
#include "../mainwidget.h"
#include "../mainwindow.h"
#include "../ocrpage.h"
#include "../pagemodel.h"
#include "../pageview.h"
#include "../pagewidget.h"
#include "../remotebackend.h"
#include "../utils.h"

#include "remoteharness.h"
#include "test_async.h"

/* Each reply is held back this long, so that waiting for one is plain */
static const int kDelayMs = 500;

// the port the server listens on, behind the proxy
static const quint16 kPort = 9877;

/* Check that the stretch of test watched by @check waited for nothing.
   @why says what still waits, when it is expected to, and what it
   waited for is logged so the work left is plain */
#define CHECK_ASYNC(check, why) \
   do { \
      if (why) \
         { \
         if (!check.ok ()) \
            qInfo () << "still" << check.report (); \
         QEXPECT_FAIL ("", why, Continue); \
         } \
      QVERIFY2 (check.ok (), qPrintable (check.report ())); \
   } while (0)


TestAsync::TestAsync (QString name) : Suite (name)
   {
   }


TestAsync::~TestAsync () = default;


void TestAsync::initTestCase ()
   {
   // keep the page cache and server state out of the user's own
   QStandardPaths::setTestModeEnabled (true);
   }


void TestAsync::cleanupTestCase ()
   {
   QStandardPaths::setTestModeEnabled (false);
   }


void TestAsync::init ()
   {
   /* other suites leave users for the server in the test-mode settings,
      and then the desktop would stop to ask for a login */
   QFile::remove (QStandardPaths::writableLocation (
                     QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

   _config.reset (new QTemporaryDir);
   QVERIFY (_config->isValid ());
   qputenv ("PAPERMAN_CONFIG", (_config->path () + "/client.conf").toLocal8Bit ());

   _repo.reset (new QTemporaryDir);
   QVERIFY (_repo->isValid ());
   QVERIFY (QDir (_repo->path ()).mkdir ("papers"));
   QVERIFY (QFile::copy (testSrc + "/testfile.max",
                         serverPath ("testfile.max")));

   _server.reset (new ServerThread (_repo->path (), kPort));
   QVERIFY (_server->begin ());

   /* a page cache left by an earlier run would let the desktop show the
      stack without asking the server */
   RemoteBackend probe (_server->url ());
   QVERIFY (!probe.serverId ().isEmpty ());
   QString repo = QFileInfo (_repo->path ()).fileName ();
   probe.invalidatePageDir (repo, "papers/testfile.max");
   probe.invalidateCachedFile (repo, "papers/testfile.max");
   _server->setDelay (kDelayMs);

   // from here on the main thread must not wait for the server
   _waitsAllowed = false;
   BlockWatch::watch (true);
   _mark = BlockWatch::mark ();

   _me.reset (new Mainwindow);
   _desktop = _me->getDesktop ();
   _me->resize (1600, 1000);
   _me->show ();
   QVERIFY (QTest::qWaitForWindowExposed (_me.get ()));
   }


void TestAsync::cleanup ()
   {
   QStringList waits = BlockWatch::since (_mark);

   // closing the window saves the folder's layout, which waits
   BlockWatch::watch (false);
   _me.reset ();
   _desktop = nullptr;
   _server.reset ();
   _repo.reset ();
   qunsetenv ("PAPERMAN_CONFIG");
   _config.reset ();

   if (!_waitsAllowed)
      QVERIFY2 (waits.isEmpty (),
                qPrintable ("the main thread waited for: "
                            + waits.join (", ")));
   }


QString TestAsync::repoPath () const
   {
   return _server->url ().toString () + "/"
          + QFileInfo (_repo->path ()).fileName ();
   }


int TestAsync::serverPages (const QString &fname) const
   {
   File *f = File::createFile (_repo->path () + "/papers/", fname, nullptr,
                               File::typeFromName (fname));
   int count = -1;

   if (f && !f->load ())
      count = f->pagecount ();
   delete f;
   return count;
   }


QStringList TestAsync::serverStacks () const
   {
   QStringList names = QDir (_repo->path () + "/papers")
                          .entryList (QDir::Files, QDir::Name);

   /* leave out the server's own files, such as the folder's layout, and
      the temporary file it writes that through, which can be there for
      a moment: on Windows a name starting with a dot is not hidden, so
      the listing has them */
   names.erase (std::remove_if (names.begin (), names.end (),
                                [] (const QString &name)
                                   { return name.startsWith ('.'); }),
                names.end ());
   return names;
   }


void TestAsync::doAndUndo (std::function<void ()> op)
   {
   Desktopmodel *model = _desktop->getModel ();

   op ();
   model->getUndoStack ()->undo ();
   QVERIFY (model->opsPending ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   }


QString TestAsync::serverPath (const QString &fname) const
   {
   return _repo->path () + "/papers/" + fname;
   }


void TestAsync::indexServer ()
   {
   _server.reset (new ServerThread (_repo->path (), kPort));
   _server->setTextIndex (true);
   _server->setReadPages (true);
   QVERIFY (_server->begin ());
   _server->setDelay (kDelayMs);
   }


void TestAsync::closeWindow (bool destroy)
   {
   QStringList waits = BlockWatch::since (_mark);

   QVERIFY2 (waits.isEmpty (), qPrintable ("the main thread waited for: "
                                           + waits.join (", ")));
   _waitsAllowed = true;
   if (destroy)
      _me.reset ();
   else
      _me->close ();
   }


void TestAsync::connectServer ()
   {
   bool attached = false;
   QString err;

   _desktop->addRemoteServer (_server->url (), [&] (const QString &error) {
      err = error;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (err, QString ());
   }


void TestAsync::makeFolder (const QString &path)
   {
   auto *remote = dynamic_cast<RemoteBackend *> (
                     _desktop->_model->backendForRoot (repoPath ()));
   QVERIFY (remote);

   QString error = "none yet";

   remote->makeFolder (QFileInfo (_repo->path ()).fileName (), path, this,
                       [&error] (const QString &err) {
      error = err;
   });
   QTRY_VERIFY (error != "none yet");
   QCOMPARE (error, QString ());
   }


void TestAsync::openFolder ()
   {
   QString path = repoPath () + "/papers";

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTRY_VERIFY (stackIndex ().isValid ());
   }


QModelIndex TestAsync::stackIndex ()
   {
   Desktopview *view = _desktop->getView ();
   QModelIndex ind = view->model ()->index (0, 0, view->rootIndex ());

   if (ind.isValid ())
      _desktop->getModelconv ()->indexToSource (view->model (), ind);
   return ind;
   }


void TestAsync::testHarness ()
   {
   // this waits on purpose, to show that the checks see it
   _waitsAllowed = true;

   // a request the main thread waits for is caught, by its path
      {
      AsyncCheck check;
      RemoteBackend client (_server->url ());

      QVERIFY (!client.serverId ().isEmpty ());
      QVERIFY (!check.ok ());
      QVERIFY2 (check.report ().contains ("GET /v1/status"),
                qPrintable (check.report ()));
      }

   // so is the main thread going without handling events, given a limit
      {
      AsyncCheck check;

      check.setMaxStall (300);
      QThread::msleep (400);
      QVERIFY (!check.ok ());
      QVERIFY2 (check.report ().contains ("stalled"),
                qPrintable (check.report ()));
      }

   // the proxy holds each reply back by the delay set
   RemoteBackend client (_server->url ());
   QElapsedTimer timer;

   timer.start ();
   QVERIFY (!client.serverId ().isEmpty ());
   QVERIFY (timer.elapsed () >= kDelayMs);

   // and a quiet stretch passes
   AsyncCheck check;

   QTest::qWait (50);
   QVERIFY2 (check.ok (), qPrintable (check.report ()));

   /* the watch over the whole test saw both waits, inside the checks
      and out, so cleanup() fails a test which waits anywhere */
   QCOMPARE (BlockWatch::since (_mark).filter ("GET /v1/status").size (), 2);
   }


void TestAsync::testConnect ()
   {
   AsyncCheck check;

   connectServer ();
   QVERIFY (_desktop->getDirIndex (repoPath ()).isValid ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testConnectHung ()
   {
   AsyncCheck check;
   bool attached = false;

   _server->setDelay (-1);
   _desktop->addRemoteServer (_server->url (), [&] (const QString &) {
      attached = true;
   });

   // the window carries on while the server says nothing
   QTest::qWait (kDelayMs * 2);
   QVERIFY (!attached);
   QVERIFY (!_desktop->getDirIndex (repoPath ()).isValid ());
   CHECK_ASYNC (check, nullptr);

   // and closing it with the request still out is safe
   closeWindow (true);
   QTest::qWait (100);
   }


void TestAsync::testConnectAtStartup ()
   {
   /* a local repository too, so that the window shows that rather than
      opening the server's folder, which is not checked here */
   QTemporaryDir local;
   QVERIFY (local.isValid ());

   AsyncCheck check;
   QString host = QString ("127.0.0.1:%1").arg (_server->url ().port ());

   _me->startup (QStringList () << local.path (), host);
   QTRY_VERIFY (_desktop->getDirIndex (repoPath ()).isValid ());
   QVERIFY (!_desktop->getSelectedPath ().startsWith (repoPath ()));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testOpenFolder ()
   {
   connectServer ();

   AsyncCheck check;

   openFolder ();
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testOpenFolderHung ()
   {
   connectServer ();
   _server->setDelay (-1);

   AsyncCheck check;
   QString path = repoPath () + "/papers";

   _desktop->selectDir (_desktop->getDirIndex (path));

   // the window carries on, with the folder empty for now
   QTest::qWait (kDelayMs * 2);
   QVERIFY (!stackIndex ().isValid ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testLeaveFolder ()
   {
   connectServer ();
   openFolder ();

   // move the stack, so that the folder's layout has changed
   QVERIFY (_desktop->getModel ()->setData (stackIndex (), QPoint (432, 210),
                                            Desktopmodel::Role_position));

   AsyncCheck check;

   // leave the folder, which saves the layout on the server
   _desktop->selectDir (_desktop->getDirIndex (repoPath ()));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (serverPath (".paperdesk")),
                             kDelayMs * 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testOtherClient ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;

   /* another client renames the stack, from a thread of its own so that
      its waiting is not counted against the desktop's */
   QUrl url = _server->url ();
   QString repo = QFileInfo (_repo->path ()).fileName ();
   QFuture<bool> renamed = QtConcurrent::run ([url, repo] () {
      RemoteBackend other (url);
      QString name = "other.max";

      return other.renameStack (repo, "papers/testfile.max", name);
   });

   // the desktop follows, listing the folder again
   QTRY_VERIFY_WITH_TIMEOUT (renamed.isFinished (), kDelayMs * 10);
   QVERIFY (renamed.result ());
   Desktopmodel *model = _desktop->getModel ();
   QTRY_VERIFY_WITH_TIMEOUT (stackIndex ().isValid ()
                             && model->data (stackIndex (),
                                             Desktopmodel::Role_filename)
                                   .toString () == "other.max",
                             kDelayMs * 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testStaleThumbnail ()
   {
   connectServer ();

   QString path = repoPath () + "/papers";

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());

   /* the listing comes after the usual delay, and the thumbnail asked
      for once it has come is held back for longer */
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTest::qWait (kDelayMs / 5);
   _server->setDelay (kDelayMs * 4);
   QTRY_VERIFY (stackIndex ().isValid ());

   // the stack goes before its thumbnail comes, which must not reach it
   QModelIndex stack = stackIndex ();

   QAbstractItemModel *model = _desktop->getModel ();

   QVERIFY (model->removeRows (stack.row (), 1, stack.parent ()));
   QTest::qWait (kDelayMs * 5);
   }


void TestAsync::testWaitingThumbnail ()
   {
   connectServer ();

   QString path = repoPath () + "/papers";

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());

   // the thumbnail asked for once the listing has come is held back
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTest::qWait (kDelayMs / 5);
   _server->setDelay (kDelayMs * 4);
   QTRY_VERIFY (stackIndex ().isValid ());

   /* meanwhile the stack shows a hatched page in its place, rather than
      the icon of a stack whose image cannot be had */
   QModelIndex stack = stackIndex ();
   QAbstractItemModel *model = _desktop->getModel ();
   QPixmap waiting = model->data (stack, Desktopmodel::Role_pixmap)
                     .value<QPixmap> ();
   QImage unknown = utilIconPixmap ("unknown", 64).toImage ();

   // the size of a page of US letter's preview, scanned at 200dpi
   QCOMPARE (waiting.size (), QSize (70, 91));
   QVERIFY (waiting.toImage () != unknown);

   // the view draws it, but its size is not the stack's to keep
   _desktop->getView ()->viewport ()->repaint ();
   QVERIFY (!model->data (stack, Desktopmodel::Role_preview_maxsize)
            .toSize ().isValid ());

   // then the thumbnail comes, and the view takes its size
   QTRY_VERIFY_WITH_TIMEOUT (model->data (stack, Desktopmodel::Role_pixmap)
                             .value<QPixmap> ().toImage ()
                             != waiting.toImage (), kDelayMs * 10);
   QPixmap thumbnail = model->data (stack, Desktopmodel::Role_pixmap)
                       .value<QPixmap> ();

   QVERIFY (thumbnail.toImage () != unknown);
   _desktop->getView ()->viewport ()->repaint ();
   QTRY_COMPARE (model->data (stack, Desktopmodel::Role_preview_maxsize)
                 .toSize (), thumbnail.size ());
   }


void TestAsync::testConnectionState ()
   {
   connectServer ();

   BackendStats *stats = _desktop->_model->stats ();
   QString path = repoPath () + "/papers";

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());
   stats->reset ();

   // while the folder's listing is held back, it is seen to wait
   _server->setDelay (kDelayMs * 2);
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTRY_VERIFY (stats->activeRequests (BackendStats::Listing) > 0);
   QTRY_VERIFY (stats->longestWaitMs () >= kDelayMs);

   /* once it comes, the server is seen to take about as long as it was
      held to answer, and the folder's event stream is connected */
   QTRY_VERIFY (stackIndex ().isValid ());
   QTRY_COMPARE (stats->eventStreams (), 1);
   QVERIFY (stats->responseMs () >= kDelayMs * 2);
   QTRY_COMPARE_WITH_TIMEOUT (stats->activeRequests (), 0, kDelayMs * 10);
   QCOMPARE (stats->failures (), 0);

   /* with the server gone, the stream is lost, and a request fails for
      want of an answer */
   QModelIndex top = _desktop->getDirIndex (repoPath ());

   _server.reset ();
   QTRY_COMPARE (stats->eventStreamsDown (), 1);
   _desktop->selectDir (top);
   QTRY_VERIFY (stats->failures () > 0);
   QVERIFY (!stats->lastError ().isEmpty ());
   }


void TestAsync::testConnectionIndicator ()
   {
   connectServer ();

   QLabel *label = _desktop->netStatus ();
   QString path = repoPath () + "/papers";
   const QString waiting = QString::fromUtf8 ("⇅");

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());

   // with nothing under way, the dot is green and nothing waits
   QTRY_VERIFY (label->text ().contains ("#0aaa3a"));
   QVERIFY (!label->text ().contains (waiting));
   QVERIFY (label->toolTip ().contains ("Nothing waiting"));

   /* a listing which does not come shows as waiting, and once it has
      waited a while, for how long */
   _server->setDelay (-1);
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTRY_VERIFY (label->text ().contains (waiting));
   QVERIFY (label->text ().contains ("#cc8800"));
   QVERIFY (label->toolTip ().contains ("listing"));
   QTRY_VERIFY_WITH_TIMEOUT (label->text ().contains ("waiting"), 8000);

   // with the server gone, the dot is red, and the tip says why
   _server.reset ();
   QTRY_VERIFY (label->text ().contains ("#d03030"));
   QVERIFY (label->toolTip ().contains ("not answering"));
   }


void TestAsync::testConnectionDetails ()
   {
   connectServer ();

   QLabel *label = _desktop->netStatus ();
   QString path = repoPath () + "/papers";

   QTRY_VERIFY (_desktop->getDirIndex (path).isValid ());
   QTRY_VERIFY (label->isVisible ());

   // a click on the indicator shows the details
   QTest::mouseClick (label, Qt::LeftButton);

   QFrame *popup = _desktop->findChild<QFrame *> ("netDetails");

   QVERIFY (popup);
   QTRY_VERIFY (popup->isVisible ());

   QLabel *text = popup->findChild<QLabel *> ();

   QVERIFY (text->text ().contains ("Connected to"));
   QTRY_VERIFY (text->text ().contains ("Nothing waiting"));

   // they are kept up to date while it is open
   _server->setDelay (-1);
   _desktop->selectDir (_desktop->getDirIndex (path));
   QTRY_VERIFY (text->text ().contains ("Waiting for")
                && text->text ().contains ("listing"));

   // the counts can be started again
   BackendStats *stats = _desktop->_model->stats ();

   QVERIFY (stats->bytesSent () > 0);
   QTest::mouseClick (popup->findChild<QPushButton *> ("reset"),
                      Qt::LeftButton);
   QCOMPARE (stats->bytesSent (), qint64 (0));
   QTRY_VERIFY (text->text ().contains ("Sent 0 B"));
   popup->hide ();
   }


void TestAsync::testSlowFolders ()
   {
   // folders a few deep, as a year's bills are
   QStringList years = {"2021", "2022", "2023", "2024", "2025"};

   for (const QString &year : years)
      QVERIFY (QDir (_repo->path ()).mkpath ("bills/" + year + "/gas"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
   // nothing reads a reply which has gone
   QTest::failOnWarning (QRegularExpression ("device not open"));
#endif
   connectServer ();

   /* a server which has not listed these folders before can take a few
      seconds over each, and answers one request at a time, so a listing
      may well come after more than the usual few seconds */
   _server->setDelay (6000);

   // each year's folder is listed, and shows its own
   for (const QString &year : years)
      QTRY_VERIFY_WITH_TIMEOUT (_desktop->getDirIndex (
         repoPath () + "/bills/" + year + "/gas").isValid (), 40000);
   }


void TestAsync::testLocate ()
   {
   connectServer ();

   AsyncCheck check;

   // as locateFolder() does, from a search's results
   _desktop->_scroll_to = "testfile.max";
   QTRY_VERIFY (_desktop->getDirIndex (repoPath () + "/papers").isValid ());
   _desktop->selectDir (_desktop->getDirIndex (repoPath () + "/papers"), true);

   Desktopview *view = _desktop->getView ();
   QTRY_COMPARE (view->getSelectedItem ().data (Desktopmodel::Role_filename)
                    .toString (), QString ("testfile.max"));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testDirIndexLater ()
   {
   QVERIFY (QDir (_repo->path ()).mkpath ("archive/2026"));
   connectServer ();

   QString path = repoPath () + "/archive/2026";

   QTRY_VERIFY (_desktop->getDirIndex (repoPath ()).isValid ());

   /* a folder on the server two levels down, neither yet listed, is found
      as each level comes, as the scan dialog needs when one is typed */
   AsyncCheck check;
   QModelIndex found;
   bool done = false;

   _desktop->dirIndexLater (path, _desktop, [&] (const QModelIndex &ind) {
      found = ind;
      done = true;
   });
   QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 10);
   QVERIFY (found.isValid ());
   QCOMPARE (found.data (Dirmodel::FilePathRole).toString (), path);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testChooseFolderPath ()
   {
   /* last year's, as this year's is then suggested, which is not to be
      taken for the one which was typed */
   QString year = QString::number (QDate::currentDate ().year () - 1);

   connectServer ();
   makeFolder ("archive/" + year);
   QTRY_VERIFY (_desktop->getDirIndex (repoPath ()).isValid ());
   _desktop->selectDir (_desktop->getDirIndex (repoPath ()));

   /* a folder on the server chosen by its name, as in the scan dialog,
      has no index yet, since the folders above it are not listed: the
      chooser gives its path instead */
   QWidget parent;
   Foldersel *name = new Foldersel (&parent);
   Folderlist *list = new Folderlist (name, &parent);

   list->setMainwidget (Mainwidget::singleton ());
   name->setText (year);

   QModelIndex ind;
   QString path;

   QTRY_VERIFY (list->getSelected (ind, true, &path) && !path.isEmpty ());
   QCOMPARE (path, repoPath () + "/archive/" + year);
   QVERIFY (!ind.isValid ());
   }


void TestAsync::testPreviewStack ()
   {
   connectServer ();
   openFolder ();
   QTRY_VERIFY (!_desktop->getModel ()->data (stackIndex (),
                                             Desktopmodel::Role_pixmap)
                .value<QPixmap> ().isNull ());

   AsyncCheck check;

   clickStack ();

   // the stack's pages are listed, and the first is shown
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   QTRY_VERIFY2 (model->data (stack, Desktopmodel::Role_message).toString ()
                 .contains ("Page 1 of 5"),
                 qPrintable (model->data (stack, Desktopmodel::Role_message)
                             .toString ()));
   QTRY_COMPARE (_desktop->_page->_pagemodel->rowCount (QModelIndex ()), 5);
   QTRY_VERIFY (!_desktop->_page->_image.isNull ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::clickStack ()
   {
   // wait for the stack to settle in place, with its thumbnail
   Desktopmodel *model = _desktop->getModel ();
   QTRY_VERIFY (!model->data (stackIndex (), Desktopmodel::Role_pixmap)
                .value<QPixmap> ().isNull ());
   QTest::qWait (kDelayMs);

   Desktopview *view = _desktop->getView ();
   QModelIndex ind = view->model ()->index (0, 0, view->rootIndex ());
   QRect rect = view->visualRect (ind);

   QVERIFY (rect.isValid ());
   QTest::mouseClick (view->viewport (), Qt::LeftButton, Qt::NoModifier,
                      rect.center ());
   }


void TestAsync::scanStack ()
   {
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex parent = stackIndex ().parent ();
   Filemaxpage page;
   QByteArray data (64 * 48, '\x80');
   QString title = "page 1";

   page.addData (64, 48, 8, 64, title, false, false, 1, data, data.size ());
   QVERIFY (!page.compress ());
   QVERIFY (!model->beginScan (parent, "scanned"));

   // as pageStarting() does, so that the page view has a place for it
   emit model->beginningPage ();
   QVERIFY (!model->addPageToScan (&page, ""));
   }


void TestAsync::dropConvert ()
   {
   auto *remote = dynamic_cast<RemoteBackend *> (
                     _desktop->_model->backendForRoot (repoPath ()));
   QVERIFY (remote && remote->hasConvert ());

   QStringList features = remote->features ();

   features.removeAll ("convert");
   remote->setFeatures (features);
   }


void TestAsync::testPreviewPage ()
   {
   connectServer ();
   openFolder ();
   clickStack ();
   Pagewidget *page = _desktop->_page;
   QTRY_VERIFY (!page->_image.isNull ());
   QImage first = page->_image;

   AsyncCheck check;

   // show the third page, which has not come yet
   page->slotPreviewPage (page->_pagemodel->index (2, 0, QModelIndex ()));
   QTRY_VERIFY (page->_pagenum == 2 && page->_image != first);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testPreviewHung ()
   {
   connectServer ();
   openFolder ();
   QTRY_VERIFY (!_desktop->getModel ()->data (stackIndex (),
                                             Desktopmodel::Role_pixmap)
                .value<QPixmap> ().isNull ());
   _server->setDelay (-1);

   AsyncCheck check;

   clickStack ();

   // the window carries on while the server says nothing
   QTest::qWait (kDelayMs * 2);
   QVERIFY (_desktop->_page->_image.isNull ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testPreviewWhole ()
   {
   // a PDF is fetched whole, and stored in the cache as such
   QVERIFY (QFile::copy (testSrc + "/testpdf.pdf", serverPath ("testpdf.pdf")));
   connectServer ();
   openFolder ();

   Desktopmodel *model = _desktop->getModel ();
   QModelIndex pdf = model->index ("testpdf.pdf", stackIndex ().parent ());
   QVERIFY (pdf.isValid ());

   /* wait for the stacks' own images: the stand-in shown until one
      comes is smaller than a PDF's, so the stacks grow when the images
      arrive and the one beside them moves, and a click at where it was
      can miss it */
   QTRY_VERIFY (model->getFile (pdf)->hasImage ());
   QTRY_VERIFY (model->getFile (stackIndex ())->hasImage ());

   Desktopview *view = _desktop->getView ();
   QModelIndex ind = pdf;

   _desktop->getModelconv ()->indexToProxy (model, ind);
   QRect rect = view->visualRect (ind);
   QVERIFY (rect.isValid ());

   /* drawing the PDF's page is the desktop's own work, so only a wait
      for the server fails this */
   AsyncCheck check;

   check.allowStall ();
   QTest::mouseClick (view->viewport (), Qt::LeftButton, Qt::NoModifier,
                      rect.center ());
   QCOMPARE (view->currentIndex (), ind);
   /* the page is drawn at full size, which takes a slow runner several
      seconds on top of fetching the PDF */
   QTRY_VERIFY_WITH_TIMEOUT (!_desktop->_page->_image.isNull (),
                             kDelayMs * 40);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testTurnStackPage ()
   {
   connectServer ();
   openFolder ();

   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   QTRY_VERIFY (!model->data (stack, Desktopmodel::Role_pixmap)
                .value<QPixmap> ().isNull ());
   QImage before = model->data (stack, Desktopmodel::Role_pixmap)
                      .value<QPixmap> ().toImage ();

   AsyncCheck check;

   QVERIFY (model->setData (stack, 2, Desktopmodel::Role_pagenum));
   QTRY_VERIFY (model->data (stack, Desktopmodel::Role_pixmap)
                .value<QPixmap> ().toImage () != before);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testRepaintChanged ()
   {
   connectServer ();
   openFolder ();
   clickStack ();
   Pagewidget *page = _desktop->_page;
   QTRY_VERIFY (!page->_image.isNull ());

   // the server rotates a page, so the stack's structure is fetched again
   Desktopmodel *model = _desktop->getModel ();

   model->transformPage (stackIndex (), 0, File::Transform_rotate90);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);

   // its first page is drawn afresh meanwhile, without waiting for it
   AsyncCheck check;

   page->_pagemodel->updatePage (0);
   page->_pageview->viewport ()->repaint ();
   CHECK_ASYNC (check, nullptr);

   /* and the page is asked for, so it comes, or for a colour page an
      image of it made for display */
   QTRY_VERIFY_WITH_TIMEOUT (model->pageHere (stackIndex (), 0)
                             || page->_imageScale > 1.0, kDelayMs * 10);
   }


void TestAsync::testUncropRemote ()
   {
   connectServer ();
   openFolder ();
   clickStack ();

   Desktopmodel *model = _desktop->getModel ();
   QString dir = QFileInfo (serverPath ("testfile.max")).path () + "/";

   // the part of the server's page shown, read from its file
   auto crop = [dir] {
      Filemax max (dir, "testfile.max", nullptr);
      QRect rect (-1, -1, 1, 1);

      if (!max.load ())
         max.getPageCrop (0, rect);
      return rect;
   };

   model->cropPage (stackIndex (), 0, QRectF (0.25, 0.25, 0.5, 0.5));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QRect cropped = crop ();
   QVERIFY (cropped.isValid ());

   // once fetched, the page here has the crop, on all of the server's page
   QRect here;
   QImage image, orig;
   QSize size, whole, true_size;
   int bpp;
   Filemax server (dir, "testfile.max", nullptr);

   QVERIFY (!server.load ());
   QVERIFY (!server.getWholeImage (0, orig, whole, true_size, bpp));
   model->requestContent (stackIndex ());
   QTRY_VERIFY_WITH_TIMEOUT (model->requestPage (stackIndex (), 0)
                             || model->pageHere (stackIndex (), 0),
                             kDelayMs * 10);
   QTRY_VERIFY_WITH_TIMEOUT (model->pageHere (stackIndex (), 0),
                             kDelayMs * 10);
   QVERIFY (!model->getPageCrop (stackIndex (), 0, here));
   QCOMPARE (here, cropped);
   QVERIFY (!model->getWholeImage (stackIndex (), 0, image, size));
   QCOMPARE (size, whole);
   QCOMPARE (image, orig);

   model->cropPage (stackIndex (), 0, QRectF (), true);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QVERIFY (crop ().isNull ());
   QCOMPARE (model->getUndoStack ()->undoText (), QString ("Uncrop page"));

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (crop (), cropped);
   }


void TestAsync::testRename ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;

   _desktop->getModel ()->renameStack (stackIndex (), "renamed");
   QTRY_VERIFY (QFile::exists (serverPath ("renamed.max")));
   CHECK_ASYNC (check, nullptr);
   }


/* A name with dots in it is kept whole on a server too, and the stack
   can be renamed again from there */
void TestAsync::testRenameWithDots ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();

   model->renameStack (stackIndex (), "4.4BSD manual");
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (serverPath ("4.4BSD manual.max")),
                             kDelayMs * 10);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);

   QModelIndex ind = stackIndex ();
   File *f = model->getFile (ind);

   QVERIFY (f);
   QCOMPARE (f->stackLeaf (), QString ("4.4BSD manual"));
   QCOMPARE (f->ext (), QString (".max"));
   model->renameStack (ind, "v1.2 notes");
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (serverPath ("v1.2 notes.max")),
                             kDelayMs * 10);
   QVERIFY (!QFile::exists (serverPath ("4.4BSD manual.max")));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testRotate ()
   {
   connectServer ();
   openFolder ();

   auto pageSize = [this] () {
      File *f = File::createFile (_repo->path () + "/papers/",
                                  "testfile.max", nullptr, File::Type_max);
      QSize size, trueSize;
      int bpp, bytes, compressed;
      QDateTime stamp;

      if (!f || f->load () || f->getImageInfo (0, size, trueSize, bpp, bytes,
                                               compressed, stamp))
         size = QSize ();
      delete f;
      return size;
   };
   QSize before = pageSize ();
   QVERIFY (before.isValid ());

   AsyncCheck check;

   _desktop->getModel ()->transformPage (stackIndex (), 0,
                                         File::Transform_rotate90);
   QTRY_COMPARE (pageSize (), before.transposed ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testTrash ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   QModelIndex stack = stackIndex ();

   _desktop->getModel ()->trashStack (stack);
   QTRY_VERIFY (!QFile::exists (serverPath ("testfile.max")));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testUndoRename ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();

   /* undo before the server has answered the rename: the undo waits its
      turn, so it renames back what the rename made */
   model->renameStack (stackIndex (), "renamed");
   model->getUndoStack ()->undo ();
   QVERIFY (model->opsPending ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QVERIFY (QFile::exists (serverPath ("testfile.max")));
   QVERIFY (!QFile::exists (serverPath ("renamed.max")));
   QCOMPARE (model->data (stackIndex (), Desktopmodel::Role_filename)
                .toString (), QString ("testfile.max"));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testUndoTrash ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();

   /* the undo needs the name the stack got in the trash, which only the
      server's answer gives */
   model->trashStack (stack);
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QVERIFY (QFile::exists (serverPath ("testfile.max")));
   QVERIFY (!QFile::exists (_repo->path () + "/.maxview-trash/testfile.max"));
   QVERIFY (stackIndex ().isValid ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testListedTitle ()
   {
   File *f = File::createFile (_repo->path () + "/papers/", "testfile.max",
                               nullptr, File::Type_max);
   QString title = "minutes";

   QVERIFY (f && !f->load ());
   QVERIFY (!f->renamePage (0, title));
   QVERIFY (!f->flush ());
   delete f;

   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   File *shown = model->getFile (stack);

   /* the server lists the title once it has counted the pages, which the
      desktop asks for again until it has them */
   QTRY_COMPARE_WITH_TIMEOUT (model->data (stack, Desktopmodel::Role_pagename)
                              .toString (), title, kDelayMs * 30);
   QVERIFY (shown->titlesListed ());
   QCOMPARE (shown->pagecount (), 0);   // not read, so not fetched

   // the other pages have no title, so are named as usual
   QStringList names = model->data (stack, Desktopmodel::Role_pagename_list)
                          .toStringList ();

   QCOMPARE (names.size (), shown->knownPagecount ());
   QCOMPARE (names.value (0), title);
   QCOMPARE (names.value (1), QString ("Page 2"));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testRenamePage ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   QModelIndex stack = stackIndex ();

   _desktop->getModel ()->renamePage (stack, "remote page");
   QTRY_VERIFY_WITH_TIMEOUT (!_desktop->getModel ()->opsPending (),
                             kDelayMs * 10);
   File *f = File::createFile (_repo->path () + "/papers/", "testfile.max",
                               nullptr, File::Type_max);
   QVERIFY (f && !f->load ());
   QCOMPARE (f->pageTitle (0), QString ("remote page"));
   delete f;
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testAnnotations ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   QModelIndex stack = stackIndex ();
   QHash<int, QString> updates;

   updates [File::Annot_author] = "A. Writer";
   _desktop->getModel ()->updateAnnot (stack, updates);
   QTRY_VERIFY_WITH_TIMEOUT (!_desktop->getModel ()->opsPending (),
                             kDelayMs * 10);
   File *f = File::createFile (_repo->path () + "/papers/", "testfile.max",
                               nullptr, File::Type_max);
   QString author;
   QVERIFY (f && !f->load () && !f->getAnnot (File::Annot_author, author));
   QCOMPARE (author, QString ("A. Writer"));
   delete f;
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testRenameHung ()
   {
   connectServer ();
   openFolder ();
   _server->setDelay (-1);

   AsyncCheck check;

   // the window carries on while the server says nothing
   _desktop->getModel ()->renameStack (stackIndex (), "renamed");
   QTest::qWait (kDelayMs * 2);
   QVERIFY (_desktop->getModel ()->opsPending ());
   CHECK_ASYNC (check, nullptr);

   // and closing it with the rename still out is safe
   closeWindow (true);
   QTest::qWait (100);
   }


void TestAsync::testDeletePages ()
   {
   connectServer ();
   openFolder ();
   QCOMPARE (serverPages ("testfile.max"), 5);

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   QBitArray pages (5);

   pages.setBit (1);
   model->deletePages (stack, pages);
   QVERIFY (model->opsPending ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverPages ("testfile.max"), 4);

   /* the undo needs the server's token for the deleted page, so it waits
      for the delete even when pressed before the server has answered */
   model->deletePages (stack, pages);
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverPages ("testfile.max"), 4);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testUnstackPage ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();

   model->unstackPage (stack, 0, true);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverPages ("testfile.max"), 4);
   QCOMPARE (serverStacks ().size (), 2);

   // the undo needs the name the server gave the new stack
   doAndUndo ([&] () { model->unstackPage (stack, 0, true); });
   QCOMPARE (serverPages ("testfile.max"), 4);
   QCOMPARE (serverStacks ().size (), 2);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testSplitStack ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   QModelIndex parent = stack.parent ();
   int pages = serverPages ("testfile.max");

   QVERIFY (pages >= 4);

   /* a stack not read yet has no page count to check the pages against,
      so it is brought here first, as the desktop does before asking */
   bool here = false;

   QVERIFY (!model->splitStack (stack, {1, 3}, {"Second", ""}, "First"));
   model->fetchStacksLater (QModelIndexList () << stack,
                            [&] (err_info *err) { here = !err; });
   QTRY_VERIFY_WITH_TIMEOUT (here, kDelayMs * 30);
   stack = stackIndex ();

   /* the first page stays, with a new name; the next two are one stack,
      with the name given, and the rest another, named by the server */
   QVERIFY (model->splitStack (stack, {1, 3}, {"Second", ""}, "First"));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);

   QStringList stacks = serverStacks ();

   QCOMPARE (stacks.size (), 3);
   QVERIFY (stacks.contains ("First.max"));
   QVERIFY (stacks.contains ("Second.max"));
   QVERIFY (!stacks.contains ("testfile.max"));
   stacks.removeAll ("First.max");
   stacks.removeAll ("Second.max");
   QCOMPARE (serverPages ("First.max"), 1);
   QCOMPARE (serverPages ("Second.max"), 2);
   QCOMPARE (serverPages (stacks [0]), pages - 3);
   QTRY_COMPARE (model->rowCount (parent), 3);

   // one undo puts it back together, with its name
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages);
   QTRY_COMPARE (model->rowCount (parent), 1);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testUnstackStacks ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndexList list;

   list << stackIndex ();
   model->unstackStacks (list, stackIndex ().parent ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverPages ("testfile.max"), 1);
   QCOMPARE (serverStacks ().size (), 5);
   QTRY_COMPARE (model->rowCount (stackIndex ().parent ()), 5);

   // the undo stacks back what the server made, by the names it gave
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverPages ("testfile.max"), 5);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));

   // and pressed before the server has answered, waits for it
   list.clear ();
   list << stackIndex ();
   doAndUndo ([&] () {
      model->unstackStacks (list, stackIndex ().parent ());
   });
   QCOMPARE (serverPages ("testfile.max"), 5);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testDuplicate ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndexList list;

   list << stackIndex ();
   model->duplicate (list, stackIndex ().parent ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks ().size (), 2);
   QTRY_COMPARE (model->rowCount (stackIndex ().parent ()), 2);

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));

   doAndUndo ([&] () { model->duplicate (list, stackIndex ().parent ()); });
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testAddFiles ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex parent = stackIndex ().parent ();
   QTemporaryDir other;
   QString picture = other.path () + "/picture.jpg";

   QVERIFY (QFile::copy (testSrc + "/colour_plasma.jpg", picture));

   // the picture goes up to the server and is shown where it was put
   model->addFiles (QStringList (picture), parent, QPoint (300, 200));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks ().size (), 2);
   QVERIFY (QFile::exists (serverPath ("picture.jpg")));
   QTRY_COMPARE (model->rowCount (parent), 2);

   QModelIndex ind = model->index ("picture.jpg", parent);

   QVERIFY (ind.isValid ());
   QCOMPARE (model->getFile (ind)->pos (), QPoint (300, 200));

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QVERIFY (QFile::exists (picture));

   doAndUndo ([&] () {
      model->addFiles (QStringList (picture), parent, QPoint (300, 200));
   });
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));

   // put onto the stack, it becomes a page of it, and undo takes it out
   int pages = serverPages ("testfile.max");

   model->addFiles (QStringList (picture), parent, QPoint (300, 200),
                    stackIndex ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages + 1);
   QTRY_COMPARE (model->rowCount (parent), 1);

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages);
   QVERIFY (QFile::exists (picture));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testAddPapers ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QTemporaryDir other;
   QStringList files;
   int count = -1;
   QString error;
   auto add = [&] (const QString &folder) {
      count = -1;
      _desktop->addPapers (files, {"one", "two"}, folder, this,
                           [&] (int num, const QString &why) {
         count = num;
         error = why;
      });
   };

   for (const char *name : {"1", "2"})
      {
      QVERIFY (QDir (other.path ()).mkdir (name));
      files << other.path () + "/" + name + "/bill.jpg";
      QVERIFY (QFile::copy (testSrc + "/colour_plasma.jpg", files.last ()));
      }

   // the folder is made on the server and shown, with both in it
   add ("inbox");
   QTRY_COMPARE_WITH_TIMEOUT (count, 2, kDelayMs * 40);
   QCOMPARE (error, QString ());

   QDir inbox (_repo->path () + "/inbox");

   QCOMPARE (inbox.entryList ({"*.jpg"}, QDir::Files).size (), 2);
   QCOMPARE (model->getDirPath (), repoPath () + "/inbox");
   QTRY_COMPARE (model->rowCount (_desktop->getView ()->rootIndexSource ()),
                 2);

   // the next go in the same one, which is there now
   add ("inbox");
   QTRY_COMPARE_WITH_TIMEOUT (count, 2, kDelayMs * 40);
   QCOMPARE (error, QString ());
   QCOMPARE (inbox.entryList ({"*.jpg"}, QDir::Files).size (), 4);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QTRY_COMPARE (model->rowCount (_desktop->getView ()->rootIndexSource ()),
                 4);

   // and can be taken out again
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (inbox.entryList ({"*.jpg"}, QDir::Files).size (), 2);

   // one which cannot be read is told of, with those before it added
   QVERIFY (QFile::remove (files [1]));
   add (QString ());
   QTRY_COMPARE_WITH_TIMEOUT (count, 1, kDelayMs * 40);
   QVERIFY (error.contains ("cannot read"));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testStackConverts ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex parent = stackIndex ().parent ();
   QTemporaryDir other;
   QString picture = other.path () + "/picture.jpg";

   // a picture beside the stack
   QVERIFY (QFile::copy (testSrc + "/colour_plasma.jpg", picture));
   model->addFiles (QStringList (picture), parent, QPoint (300, 200));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks ().size (), 2);

   // stacked onto it, the picture is converted and becomes a page of it
   int pages = serverPages ("testfile.max");
   QModelIndex dest = model->index ("testfile.max", parent);
   QModelIndexList list;

   list << model->index ("picture.jpg", parent);
   QVERIFY (dest.isValid () && list [0].isValid ());
   QVERIFY (!model->stackItems (dest, list, nullptr));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages + 1);
   QTRY_COMPARE (model->rowCount (parent), 1);

   // undo takes the page out again and brings the picture back
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QStringList stacks = serverStacks ();

   stacks.sort ();
   QCOMPARE (stacks, QStringList ({"picture.jpg", "testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages);
   QTRY_COMPARE (model->rowCount (parent), 2);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testStackUndo ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex parent = stackIndex ().parent ();

   // a page taken out makes a second stack, which is put somewhere
   QModelIndex stack = stackIndex ();

   model->unstackPage (stack, 0, true);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QStringList stacks = serverStacks ();

   QCOMPARE (stacks.size (), 2);
   stacks.removeAll ("testfile.max");
   QString other = stacks [0];
   int pages = serverPages ("testfile.max");
   QTRY_COMPARE (model->rowCount (parent), 2);

   QModelIndex dest = model->index ("testfile.max", parent);
   QModelIndexList list;
   QList<QPoint> pos;

   list << model->index (other, parent);
   pos << QPoint (420, 310);
   QVERIFY (dest.isValid () && list [0].isValid ());

   // stacked back on, it is a page again
   QVERIFY (!model->stackItems (dest, list, &pos));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages + 1);
   QTRY_COMPARE (model->rowCount (parent), 1);

   // undo takes it out, as a stack with the name and place it had
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   stacks = serverStacks ();
   stacks.sort ();
   QStringList expect ({other, "testfile.max"});

   expect.sort ();
   QCOMPARE (stacks, expect);
   QCOMPARE (serverPages ("testfile.max"), pages);
   QCOMPARE (serverPages (other), 1);
   QTRY_COMPARE (model->rowCount (parent), 2);

   QModelIndex back = model->index (other, parent);

   QVERIFY (back.isValid ());
   QCOMPARE (model->getFile (back)->pos (), QPoint (420, 310));

   // and redo puts it back in
   model->getUndoStack ()->redo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   QCOMPARE (serverPages ("testfile.max"), pages + 1);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testConvert ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndexList list;

   list << stackIndex ();
   model->duplicatePdf (list, stackIndex ().parent ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QStringList stacks = serverStacks ();
   QCOMPARE (stacks.size (), 2);
   QVERIFY2 (stacks.filter (".pdf").size () == 1, qPrintable (stacks.join (",")));

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testUnfold ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndexList list;

   list << stackIndex ();
   model->unfoldBooklet (list, stackIndex ().parent ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks ().size (), 2);

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testOcr ()
   {
   // the server reads the page with its own engine
   if (QStandardPaths::findExecutable ("tesseract").isEmpty ())
      QSKIP ("tesseract is not installed");
   connectServer ();
   openFolder ();
   clickStack ();
   Pagewidget *page = _desktop->_page;
   QTRY_VERIFY (!page->_image.isNull ());

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   bool done = false;
   err_info *err = nullptr;

   model->ocrPageLater (stackIndex (), 0, [&] (err_info *e, const QString &) {
      err = e;
      done = true;
   });
   QVERIFY (!done);
   QTRY_VERIFY_WITH_TIMEOUT (done, 90000);   // reading a page is slow
   QVERIFY2 (!err, err ? err->errstr : "");
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testReadStack ()
   {
   indexServer ();
   connectServer ();
   openFolder ();

   AsyncCheck check;
   bool done = false;
   err_info *err = nullptr;

   _desktop->getModel ()->askServerToReadLater (stackIndex (),
                                                [&] (err_info *e) {
      err = e;
      done = true;
   });
   QVERIFY (!done);
   QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 10);
   QVERIFY2 (!err, err ? err->errstr : "");
   CHECK_ASYNC (check, nullptr);
   }


/* Press Ctrl-M in @me and fill in the dialog: the folder @folder, once the
   server has said which folders it has, and whether to @copy rather than
   move. Return true if the dialog was accepted */
static bool moveByKey (QWidget *me, const QString &folder, bool copy)
   {
   bool accepted = false;
   QTimer filler;

   QObject::connect (&filler, &QTimer::timeout, me,
                     [&accepted, &filler, folder, copy] () {
      QDialog *diag = nullptr;

      for (QWidget *w : QApplication::topLevelWidgets ())
         if (w->isVisible () && w->objectName () == "Move")
            diag = qobject_cast<QDialog *> (w);
      if (!diag)
         return;

      QLineEdit *name = diag->findChild<QLineEdit *> ("folderName");

      if (name->text () != folder)
         {
         diag->findChild<QCheckBox *> ("copy")->setChecked (copy);
         name->setText (folder);
         return;
         }

      /* a folder is chosen, rather than a note that they are on their way.
         It may come after an offer to make this year's */
      QTableView *list = diag->findChild<QTableView *> ();
      QString chosen = list ? list->currentIndex ().data ().toString ()
                            : QString ();

      if (chosen.isEmpty () || chosen.startsWith ('<'))
         return;
      filler.stop ();
      QMetaObject::invokeMethod (diag, "accept");
      accepted = !diag->isVisible ();
   });
   filler.start (50);
   QTest::keyClick (me, Qt::Key_M, Qt::ControlModifier);
   return QTest::qWaitFor ([&accepted] { return accepted; }, 10000);
   }


void TestAsync::testMoveKey ()
   {
   connectServer ();
   makeFolder ("archive/2026");
   openFolder ();

   // a stack on the server goes to a folder there found by its name
   _desktop->getView ()->setSelectionRange (0, 1);
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());

   AsyncCheck check;

   QVERIFY (moveByKey (_me.get (), "2026", false));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (_repo->path ()
                             + "/archive/2026/testfile.max"), kDelayMs * 10);
   QVERIFY (!QFile::exists (serverPath ("testfile.max")));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testCopyKey ()
   {
   connectServer ();
   makeFolder ("archive/2026");
   openFolder ();

   // a copy goes there, and the stack stays
   _desktop->getView ()->setSelectionRange (0, 1);
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());
   QVERIFY (moveByKey (_me.get (), "2026", true));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (_repo->path ()
                             + "/archive/2026/testfile.max"), kDelayMs * 10);
   QVERIFY (QFile::exists (serverPath ("testfile.max")));
   }


/* Show a folder on this machine holding a stack, receipt.max, with the
   folder tree on the server's repository, which the folders offered for a
   move are taken from. Return the stack's path */
QString TestAsync::showLocalStack (QTemporaryDir &local)
   {
   QString here = local.path () + "/receipt.max";

   connectServer ();
   makeFolder ("archive/2026");
   if (!QFile::copy (testSrc + "/testfile.max", here)
       || _desktop->addDir (local.path ()))
      return QString ();
   if (!QTest::qWaitFor ([&] {
         return _desktop->getDirIndex (local.path ()).isValid (); }))
      return QString ();
   _desktop->selectDir (_desktop->getDirIndex (local.path ()));
   if (!QTest::qWaitFor ([this] { return stackIndex ().isValid (); }))
      return QString ();

   // choose the server in the tree, without opening it
   QModelIndex papers;

   if (!QTest::qWaitFor ([&] {
         papers = _desktop->getDirIndex (repoPath () + "/papers");
         return papers.isValid (); }))
      return QString ();
   _desktop->_dir->selectionModel ()->select (papers,
         QItemSelectionModel::ClearAndSelect);
   if (_desktop->getRootDirectory () != repoPath ())
      return QString ();

   _desktop->getView ()->setSelectionRange (0, 1);
   return here;
   }


void TestAsync::testMoveKeyToServer ()
   {
   QTemporaryDir local;

   QVERIFY (local.isValid ());

   QString here = showLocalStack (local);
   QString there = _repo->path () + "/archive/2026/receipt.max";

   QVERIFY (!here.isEmpty ());
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());

   // it goes up to a folder on the server, found by its name
   AsyncCheck check;

   QVERIFY (moveByKey (_me.get (), "2026", false));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (there), kDelayMs * 10);
   QTRY_VERIFY (!QFile::exists (here));
   QCOMPARE (QFileInfo (there).size (),
             QFileInfo (testSrc + "/testfile.max").size ());
   CHECK_ASYNC (check, nullptr);

   // taking it back deletes it there and brings it back here
   Desktopmodel *model = _desktop->getModel ();

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (here), kDelayMs * 10);
   QTRY_VERIFY_WITH_TIMEOUT (!QFile::exists (there), kDelayMs * 10);
   QTRY_VERIFY (!model->opsPending ());
   }


void TestAsync::testCopyKeyToServer ()
   {
   QTemporaryDir local;

   QVERIFY (local.isValid ());

   QString here = showLocalStack (local);
   QString there = _repo->path () + "/archive/2026/receipt.max";

   QVERIFY (!here.isEmpty ());
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());

   // a copy goes up, and the stack stays
   QVERIFY (moveByKey (_me.get (), "2026", true));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (there), kDelayMs * 10);
   QTRY_VERIFY (!_desktop->getModel ()->opsPending ());
   QVERIFY (QFile::exists (here));
   }


void TestAsync::testMoveImportsToServer ()
   {
   QTemporaryDir local, data;

   QVERIFY (local.isValid () && data.isValid ());
   Desk::setOwnTrash (data.path () + "/trash");
   auto usual = qScopeGuard ([] { Desk::setOwnTrash (QString ()); });

   const QString here = local.path () + "/";
   const QString there = _repo->path () + "/archive/2026/";
   Desktopmodel *model = _desktop->getModel ();
   Desktopview *view = _desktop->getView ();
   auto rows = [view] {
      return view->model ()->rowCount (view->rootIndex ());
   };

   for (const char *name : {"receipt.pdf", "second.pdf", "third.pdf"})
      QVERIFY (QFile::copy (testSrc + "/testpdf.pdf", here + name));
   connectServer ();
   makeFolder ("archive/2026");
   openFolder ();
   _desktop->showImports (local.path ());
   QCOMPARE (rows (), 3);
   view->setSelectionRange (0, 1);
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());

   // it goes up to the server, and into the trash here, with no complaint
   QVERIFY (moveByKey (_me.get (), "2026", false));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (there + "receipt.pdf"),
                             kDelayMs * 10);
   QTRY_VERIFY (!model->opsPending ());
   QVERIFY (!QFile::exists (here + "receipt.pdf"));
   QVERIFY (QFile::exists (data.path () + "/trash/receipt.pdf"));
   QCOMPARE (rows (), 2);

   // taking it back brings it here again
   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (here + "receipt.pdf"),
                             kDelayMs * 10);
   QTRY_VERIFY_WITH_TIMEOUT (!QFile::exists (there + "receipt.pdf"),
                             kDelayMs * 10);
   QTRY_VERIFY (!model->opsPending ());
   QCOMPARE (rows (), 3);

   // files which come and go are followed when the folder is shown again
   QVERIFY (QFile::remove (here + "second.pdf"));
   QVERIFY (QFile::copy (testSrc + "/testpdf.pdf", here + "fourth.pdf"));
   _desktop->showImports (local.path ());

   QStringList shown;

   for (int row = 0; row < rows (); row++)
      shown << view->model ()->index (row, 0, view->rootIndex ())
                  .data (Desktopmodel::Role_filename).toString ();
   shown.sort ();
   QCOMPARE (shown, QStringList ({"fourth.pdf", "receipt.pdf",
                                  "third.pdf"}));
   }


void TestAsync::testDragToServer ()
   {
   QTemporaryDir local;

   QVERIFY (local.isValid ());

   QString here = showLocalStack (local);
   QString there = _repo->path () + "/archive/2026/receipt.max";

   QVERIFY (!here.isEmpty ());

   // pick up the stack as the view does, and drop it on the server's folder
   Desktopview *view = _desktop->getView ();
   std::unique_ptr<QMimeData> mime (view->model ()->mimeData (
         view->selectionModel ()->selectedIndexes ()));
   QModelIndex folder;

   QVERIFY (mime);
   QTRY_VERIFY ((folder = _desktop->getDirIndex (repoPath ()
                                                 + "/archive/2026")).isValid ());

   AsyncCheck check;

   QVERIFY (_desktop->_dir_proxy->dropMimeData (mime.get (), Qt::MoveAction,
                                                -1, -1, folder));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (there), kDelayMs * 10);
   QTRY_VERIFY (!QFile::exists (here));
   QTRY_VERIFY (!_desktop->getModel ()->opsPending ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testMoveToShownFolder_data ()
   {
   QTest::addColumn<bool> ("before");

   QTest::newRow ("loaded before") << true;
   QTest::newRow ("shown meanwhile") << false;
   }


void TestAsync::testMoveToShownFolder ()
   {
   QFETCH (bool, before);
   Desktopmodel *model = _desktop->getModel ();
   QString dest = _repo->path () + "/archive/2026/";
   QString there = repoPath () + "/archive/2026";

   QVERIFY (QFile::copy (testSrc + "/testfile.max", serverPath ("second.max")));
   connectServer ();
   makeFolder ("archive/2026");

   // the folder they go to may be shown first, so that it is loaded
   if (before)
      {
      QTRY_VERIFY (_desktop->getDirIndex (there).isValid ());
      _desktop->selectDir (_desktop->getDirIndex (there));
      QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
      }
   openFolder ();
   QTRY_COMPARE (_desktop->getView ()->model ()->rowCount (
                    _desktop->getView ()->rootIndex ()), 2);

   _desktop->getView ()->selectAll ();
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());
   QVERIFY (moveByKey (_me.get (), "2026", false));

   // the folder is shown once the first has gone, while the other goes
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (dest + "testfile.max")
                             || QFile::exists (dest + "second.max"),
                             kDelayMs * 10);
   QTRY_VERIFY (_desktop->getDirIndex (there).isValid ());
   _desktop->selectDir (_desktop->getDirIndex (there));
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (dest + "testfile.max")
                             && QFile::exists (dest + "second.max"),
                             kDelayMs * 10);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);

   // each is there once, and has its picture from the server
   Desktopview *view = _desktop->getView ();
   QStringList names;

   QTRY_VERIFY_WITH_TIMEOUT ([&] {
      names.clear ();
      for (int i = 0; i < view->model ()->rowCount (view->rootIndex ()); i++)
         names << view->model ()->index (i, 0, view->rootIndex ()).data ()
                     .toString ();
      names.sort ();
      return names.size () >= 2;
      } (), kDelayMs * 10);
   QCOMPARE (names, QStringList ({"second", "testfile"}));

   QModelIndex parent = model->deskFromDirname (there);

   QVERIFY (parent.isValid ());
   for (int i = 0; i < model->rowCount (parent); i++)
      {
      File *f = model->getFile (model->index (i, 0, parent));

      QVERIFY (f);
      QTRY_VERIFY2_WITH_TIMEOUT (f->hasImage (), qPrintable (f->filename ()),
                                 kDelayMs * 10);
      }
   }


void TestAsync::testMoveToNewFolder ()
   {
   // last year's folder has the chooser suggest one for this year
   int year = QDate::currentDate ().year ();
   QString lastYear = QString ("bills/%1").arg (year - 1);
   QString thisYear = QString ("bills/%1").arg (year);

   connectServer ();
   makeFolder (lastYear);
   openFolder ();
   _desktop->getView ()->setSelectionRange (0, 1);
   QTRY_VERIFY (_desktop->_act_move->isEnabled ());

   /* choose the folder suggested, and say yes to making it: the dialog
      is accepted once the server has made it */
   QTimer filler;
   bool chose = false, confirmed = false;

   connect (&filler, &QTimer::timeout, _me.get (),
            [&chose, &confirmed, thisYear] () {
      for (QWidget *w : QApplication::topLevelWidgets ())
         {
         if (!w->isVisible ())
            continue;
         if (QMessageBox *box = qobject_cast<QMessageBox *> (w))
            {
            box->button (QMessageBox::Ok)->click ();
            confirmed = true;
            return;
            }
         if (w->objectName () != "Move" || chose)
            continue;

         QLineEdit *name = w->findChild<QLineEdit *> ("folderName");
         QTableView *list = w->findChild<QTableView *> ();

         if (name->text () != "bills")
            {
            name->setText ("bills");
            return;
            }
         if (list->model ()->index (0, 0).data ().toString ()
             != "<Add: " + thisYear + ">")
            return;
         list->selectRow (0);
         chose = true;

         /* later, since accepting asks whether to make the folder, in a
            box this timer must be free to answer */
         QMetaObject::invokeMethod (w, "accept", Qt::QueuedConnection);
         }
   });
   filler.start (50);

   AsyncCheck check;

   check.allowStall ();
   QTest::keyClick (_me.get (), Qt::Key_M, Qt::ControlModifier);
   QTRY_VERIFY_WITH_TIMEOUT (QFile::exists (_repo->path () + "/" + thisYear
                                            + "/testfile.max"),
                             kDelayMs * 20);
   QVERIFY (confirmed);
   QVERIFY (!QFile::exists (serverPath ("testfile.max")));
   filler.stop ();
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testNewSubdirectory ()
   {
   connectServer ();
   openFolder ();

   // name the new folder in the dialog the action shows
   QTimer filler;

   connect (&filler, &QTimer::timeout, _me.get (), [&filler] () {
      for (QWidget *w : QApplication::topLevelWidgets ())
         if (QInputDialog *diag = qobject_cast<QInputDialog *> (w))
            if (diag->isVisible ())
               {
               filler.stop ();
               diag->setTextValue ("receipts");
               diag->accept ();
               }
   });
   filler.start (50);

   AsyncCheck check;

   check.allowStall ();
   _desktop->_dir->_new->trigger ();
   QTRY_VERIFY_WITH_TIMEOUT (QFileInfo (serverPath ("receipts")).isDir (),
                             kDelayMs * 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testAsk ()
   {
   // a stack in a folder which the tree has not come to yet
   const QString deep = "letters/2026/march/school.max";
   const QString first = "papers/testfile.max";
   const QString repo = QFileInfo (_repo->path ()).fileName ();

   QVERIFY (QDir (_repo->path ()).mkpath ("letters/2026/march"));
   QVERIFY (QFile::copy (testSrc + "/testfile.max",
                         _repo->path () + "/" + deep));
   indexServer ();
   connectServer ();
   openFolder ();
   QSettings ().remove ("assistant");
   Assistant::setEnabled (true);

   auto off = qScopeGuard ([] { Assistant::setEnabled (false); });
   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QString why;
   AskPane *pane = _desktop->askPane (why);

   QVERIFY2 (pane, qPrintable (why));

   AskSource *source = pane->asker ()->source ();

   QTRY_COMPARE (source->stacks (), QStringList ({deep, first}));
   QVERIFY (source->folders ().contains ("letters/2026/march"));

   // the user is looking at a folder there, with a stack selected
   _desktop->getView ()->selectAll ();

   Asker::View view = _desktop->lookingAt (repoPath ());

   QCOMPARE (view.folder, QString ("papers"));
   QCOMPARE (view.selected, QStringList (first));

   // a link goes to a stack, though its folder has to be listed first
   emit pane->openPage (deep, 2);
   QTRY_COMPARE_WITH_TIMEOUT (_desktop->getView ()->currentIndex ()
                                 .data (Desktopmodel::Role_filename)
                                 .toString (), QString ("school.max"),
                              kDelayMs * 30);
   QCOMPARE (model->fullPath (stackIndex ()), repoPath () + "/" + deep);

   // the stacks found are shown together, from whichever folders
   emit pane->showStacks ({first, deep}, "which", true);

   Desktopview *stacks = _desktop->getView ();

   QTRY_COMPARE (stacks->model ()->rowCount (stacks->rootIndex ()), 2);
   stacks->selectAll ();
   view = _desktop->lookingAt (repoPath ());
   view.selected.sort ();
   QVERIFY (view.results);
   QCOMPARE (view.selected, QStringList ({deep, first}));

   CHECK_ASYNC (check, nullptr);

   /* it follows a stack which is moved by someone else, and one which is
      renamed here */
   RemoteBackend other (_server->url ());

   _waitsAllowed = true;
   QVERIFY (other.moveStack (repo, deep, "papers", false, nullptr));
   QTRY_COMPARE (source->realStack ("papers/school.max"),
                 QString ("papers/school.max"));
   QVERIFY (source->realStack (deep).isEmpty ());
   openFolder ();

   QModelIndex parent = stackIndex ().parent ();
   QModelIndex ind = model->index ("testfile.max", parent);

   QVERIFY (ind.isValid ());
   model->renameStack (ind, "power bill");
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QTRY_COMPARE (source->realStack ("papers/power bill.max"),
                 QString ("papers/power bill.max"));
   QVERIFY (source->realStack (first).isEmpty ());
   }


void TestAsync::testAskChanges ()
   {
   for (const char *name : {"scan1.max", "scan2.max"})
      QVERIFY (QFile::copy (testSrc + "/testfile.max", serverPath (name)));

   // the server looks for its stacks when it starts, so start it again
   _server.reset (new ServerThread (_repo->path (), kPort));
   QVERIFY (_server->begin ());
   _server->setDelay (kDelayMs);
   connectServer ();
   openFolder ();
   QSettings ().remove ("assistant");
   Assistant::setEnabled (true);

   auto off = qScopeGuard ([] { Assistant::setEnabled (false); });
   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   Desktopview *view = _desktop->getView ();
   QString why;
   AskPane *pane = _desktop->askPane (why);

   QVERIFY2 (pane, qPrintable (why));
   QTRY_COMPARE (pane->asker ()->source ()->stacks ().size (), 3);

   auto names = [&] {
      QStringList list;
      const QModelIndex parent = view->rootIndexSource ();

      for (int row = 0; row < model->rowCount (parent); row++)
         list << model->fullPath (model->index (row, 0, parent))
                    .mid (repoPath ().size () + 1);
      list.sort ();
      return list;
   };
   const QStringList before {"papers/scan1.max", "papers/scan2.max",
                             "papers/testfile.max"};

   QTRY_COMPARE (names (), before);

   // a new folder, a stack to go there with another name, and one to trash
   Asker::Change folder, move, trash;

   folder.kind = Asker::C_folder;
   folder.to = "bills/2026";
   move.stack = "papers/scan1.max";
   move.to = "bills/2026/power bill.max";
   trash.kind = Asker::C_trash;
   trash.stack = "papers/scan2.max";

   QList<Asker::Change> done;
   QString error = "none";
   Desktopundostack *undo = model->getUndoStack ();
   const int steps = undo->index ();
   auto change = [&] (const QList<Asker::Change> &changes) {
      error = "none";
      _desktop->makeServerChanges (repoPath (), changes,
            [&] (const QList<Asker::Change> &got, const QString &what) {
         done = got;
         error = what;
      });
   };

   change ({folder, move, trash});
   QCOMPARE (error, QString ("none"));    // it does not wait
   QTRY_COMPARE_WITH_TIMEOUT (error, QString (), kDelayMs * 30);
   QCOMPARE (done.size (), 3);
   QCOMPARE (undo->index (), steps + 1);

   // the folder shown has just what is left, and the tree has the new one
   QTRY_COMPARE_WITH_TIMEOUT (names (), QStringList ("papers/testfile.max"),
                              kDelayMs * 20);
   QTRY_VERIFY_WITH_TIMEOUT (_desktop->getDirIndex (repoPath ()
                                + "/bills/2026").isValid (), kDelayMs * 20);
   QVERIFY (QFile::exists (_repo->path () + "/" + move.to));

   // the pane has heard where they went
   QTRY_COMPARE (pane->asker ()->source ()->realStack (move.to), move.to);
   QTRY_VERIFY (pane->asker ()->source ()->realStack (trash.stack)
                    .isEmpty ());

   // undo puts it all back, as one step, and redo does it again
   undo->undo ();
   QVERIFY (model->opsPending ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QTRY_COMPARE_WITH_TIMEOUT (names (), before, kDelayMs * 20);
   undo->redo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QTRY_COMPARE_WITH_TIMEOUT (names (), QStringList ("papers/testfile.max"),
                              kDelayMs * 20);
   undo->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QTRY_COMPARE_WITH_TIMEOUT (names (), before, kDelayMs * 20);

   // stacks which were found stay on the screen when they are moved
   QCOMPARE (_desktop->showStacks (repoPath (),
                                   {before [0], before [1]}, "scans"), 2);
   QTRY_COMPARE (names (), before.mid (0, 2));
   move.stack = before [0];
   move.to = "bills/2026/water bill.max";
   change ({move});
   QTRY_COMPARE_WITH_TIMEOUT (error, QString (), kDelayMs * 30);
   QTRY_COMPARE (names (), QStringList ({move.to, before [1]}));
   undo->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 30);
   QTRY_COMPARE (names (), before.mid (0, 2));

   // if nothing can be done, there is nothing to undo
   const int index = undo->index ();

   move.stack = "papers/gone.max";
   change ({move});
   QTRY_VERIFY_WITH_TIMEOUT (error != "none", kDelayMs * 30);
   QVERIFY (error.contains ("gone.max"));
   QVERIFY (done.isEmpty ());
   QCOMPARE (undo->index (), index);
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testSearchName ()
   {
   connectServer ();
   openFolder ();

   /* Ctrl-S searches the folder chosen for a stack's name: fill in the
      dialog once it is up */
   bool shown = false;
   QTimer filler;

   connect (&filler, &QTimer::timeout, _me.get (), [&shown, &filler] () {
      for (QWidget *w : QApplication::topLevelWidgets ())
         if (w->isVisible () && w->objectName () == "Search")
            {
            QDialog *diag = qobject_cast<QDialog *> (w);

            filler.stop ();
            shown = true;
            diag->findChild<QLineEdit *> ("stackName")->setText ("testfile");
            diag->accept ();
            }
   });
   filler.start (50);

   AsyncCheck check;

   QTest::keyClick (_me.get (), Qt::Key_S, Qt::ControlModifier);
   QTRY_VERIFY (shown);

   // the stack found is shown, and the window was not held up for it
   Desktopview *view = _desktop->getView ();

   QTRY_COMPARE (view->model ()->rowCount (view->rootIndex ()), 1);
   QCOMPARE (view->model ()->data (view->model ()->index (0, 0,
                                   view->rootIndex ()), Qt::DisplayRole)
             .toString (), QString ("testfile"));
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testSearch ()
   {
   // give the stack some words for the server's index to find
   {
      Filemax max (_repo->path () + "/papers/", "testfile.max", nullptr);
      OcrPage page;

      page.size = QSize (100, 100);
      page.words << OcrWord {QRect (0, 0, 10, 10), "invoice", 90, 0, 0};
      QVERIFY (!max.load () && !max.putPageOcr (2, page));
   }
   indexServer ();
   connectServer ();
   openFolder ();

   AsyncCheck check;
   int count = -2;
   bool complete = false;

   // the server reads its stacks first, so ask until it has
   QElapsedTimer timer;

   timer.start ();
   do
      {
      bool done = false;

      _desktop->textSearchLater (repoPath (), "invoice",
                                 [&] (int num, bool all) {
         count = num;
         complete = all;
         done = true;
      });
      QVERIFY (!done);
      QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 10);
      if (!complete)
         QTest::qWait (200);
      } while (!complete && timer.elapsed () < 15000);
   QVERIFY (complete);
   QCOMPARE (count, 1);

   Desktopmodel *model = _desktop->getModel ();
   QModelIndex found = stackIndex ();
   QVERIFY (found.isValid ());
   QCOMPARE (model->data (found, Desktopmodel::Role_pagenum).toInt (), 2);
   CHECK_ASYNC (check, nullptr);

   // it says where it is on the server, not where its copy is kept
   QString where = model->data (found, Desktopmodel::Role_message)
                   .toString ();
   QString expect = QFileInfo (_repo->path ()).fileName ()
                    + "/papers/testfile.max on " + _server->url ().authority ();

   QVERIFY2 (where.endsWith (", at " + expect), qPrintable (where));
   }


void TestAsync::testScan ()
   {
   connectServer ();
   openFolder ();
   scanStack ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   bool uploaded = false;
   err_info *err = nullptr;
   QString fname;

   QVERIFY (!model->confirmScan (&fname, nullptr, [&] (err_info *e) {
      err = e;
      uploaded = true;
   }));
   QVERIFY (!uploaded);
   QCOMPARE (fname, QString ("scanned.max"));

   // the stack is in the folder meanwhile, and stays when it is listed
   QModelIndex parent = stackIndex ().parent ();
   QVERIFY (model->index (fname, parent).isValid ());
   model->refresh (parent);
   QTRY_VERIFY_WITH_TIMEOUT (uploaded, kDelayMs * 10);
   QVERIFY2 (!err, err ? err->errstr : "");
   QVERIFY (QFile::exists (serverPath (fname)));
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QVERIFY (model->index (fname, parent).isValid ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testScanSlowServer ()
   {
   connectServer ();
   openFolder ();
   scanStack ();

   /* a server busy with other requests, as when it lists large folders
      after starting, answers late: the stack still goes up */
   _server->setDelay (6000);

   Desktopmodel *model = _desktop->getModel ();
   bool uploaded = false;
   err_info *err = nullptr;
   QString fname;

   QVERIFY (!model->confirmScan (&fname, nullptr, [&] (err_info *e) {
      err = e;
      uploaded = true;
   }));
   QTRY_VERIFY_WITH_TIMEOUT (uploaded, 20000);
   QVERIFY2 (!err, err ? err->errstr : "");
   QVERIFY (QFile::exists (serverPath (fname)));
   }


void TestAsync::testScanClose ()
   {
   connectServer ();
   openFolder ();
   scanStack ();

   // closing the window waits for the stack to reach the server
   QVERIFY (!_desktop->getModel ()->confirmScan ());
   closeWindow (false);
   QVERIFY (QFile::exists (serverPath ("scanned.max")));
   }


void TestAsync::testFetchStacks ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   QModelIndex stack = stackIndex ();
   bool done = false;
   err_info *err = nullptr;

   QVERIFY (!model->pageHere (stack, 4));
   model->fetchStacksLater (QModelIndexList () << stack, [&] (err_info *e) {
      err = e;
      done = true;
   });
   QVERIFY (!done);
   QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 20);
   QVERIFY2 (!err, err ? err->errstr : "");
   for (int pagenum = 0; pagenum < 5; pagenum++)
      QVERIFY (model->pageHere (stack, pagenum));
   CHECK_ASYNC (check, nullptr);
   }


/* A fetch from a server is listed with the work going on, and can be
   given up there: whatever wanted the stacks is told it was stopped */
void TestAsync::testFetchStopped ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   Backgroundwork *work = Backgroundwork::instance ();
   QModelIndex stack = stackIndex ();
   bool done = false;
   int errnum = 0;

   auto fetching = [work] () -> Backgroundjob * {
      for (Backgroundjob *job : work->jobs ())
         if (job->title () == "Fetching from the server")
            return job;
      return nullptr;
   };

   QVERIFY (!fetching ());
   QVERIFY (!model->pageHere (stack, 4));
   model->fetchStacksLater (QModelIndexList () << stack, [&] (err_info *e) {
      errnum = e ? e->errnum : 0;
      done = true;
   });
   QVERIFY (!done);

   Backgroundjob *job = fetching ();

   QVERIFY (job);
   QVERIFY (job->stoppable ());
   QVERIFY (!job->detail ().isEmpty ());
   job->requestStop ();
   QVERIFY (done);
   QCOMPARE (errnum, int (ERR_operation_cancelled1));
   QTRY_VERIFY (!fetching ());

   // what had been asked for still comes, and is not reported again
   done = false;
   QTest::qWait (kDelayMs * 3);
   QVERIFY (!done);

   // a fetch left alone finishes, and goes from the list
   model->fetchStacksLater (QModelIndexList () << stack, [&] (err_info *e) {
      errnum = e ? e->errnum : 0;
      done = true;
   });
   QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 20);
   QCOMPARE (errnum, 0);
   QTRY_VERIFY (!fetching ());
   CHECK_ASYNC (check, nullptr);
   }


/* Changes on their way to a server are listed while they are, to watch:
   each is something the user did, so they cannot be dropped */
void TestAsync::testChangesListed ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   Desktopmodel *model = _desktop->getModel ();
   Backgroundwork *work = Backgroundwork::instance ();

   auto sending = [work] () -> Backgroundjob * {
      for (Backgroundjob *job : work->jobs ())
         if (job->title () == "Sending changes to the server")
            return job;
      return nullptr;
   };

   QVERIFY (!sending ());
   QVERIFY (!model->opsPending ());

   int reported = 0;

   for (int i = 0; i < 3; i++)
      model->queueOp ([] (Desktopmodel::OpDone done) {
         QTimer::singleShot (kDelayMs / 5, [done] () { done (NULL); });
      }, [&reported] (err_info *) { reported++; }, true);
   QVERIFY (model->opsPending ());

   Backgroundjob *job = sending ();

   QVERIFY (job);
   QVERIFY (!job->stoppable ());
   QCOMPARE (job->detail (), QString ("2 more waiting"));
   QTRY_COMPARE (reported, 2);
   QVERIFY (sending ());
   QCOMPARE (sending ()->detail (), QString ());
   QTRY_COMPARE (reported, 3);
   QTRY_VERIFY (!model->opsPending ());
   QVERIFY (!sending ());
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testConvertHere ()
   {
   connectServer ();
   openFolder ();
   dropConvert ();

   /* the copy is converted here on the main thread, as a local stack is,
      which can hold it for a while; only the server must not */
   AsyncCheck check;

   check.allowStall ();
   Desktopmodel *model = _desktop->getModel ();
   QModelIndexList list;

   list << stackIndex ();
   model->duplicatePdf (list, stackIndex ().parent ());
   QVERIFY (model->opsPending ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (),
             QStringList ({"testfile.max", "testfile_copy.pdf"}));

   model->getUndoStack ()->undo ();
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 10);
   QCOMPARE (serverStacks (), QStringList ({"testfile.max"}));

   list.clear ();
   list << stackIndex ();
   model->unfoldBooklet (list, stackIndex ().parent ());
   QTRY_VERIFY_WITH_TIMEOUT (!model->opsPending (), kDelayMs * 20);
   QCOMPARE (serverStacks (),
             QStringList ({"testfile.max", "testfile_unfold.max"}));
   QCOMPARE (serverPages ("testfile_unfold.max"), 10);
   CHECK_ASYNC (check, nullptr);
   }


void TestAsync::testCopyFiles ()
   {
   connectServer ();
   openFolder ();

   AsyncCheck check;
   bool done = false;
   err_info *err = nullptr;

   QApplication::clipboard ()->clear ();
   _desktop->getModel ()->sendFilesLater (QModelIndexList () << stackIndex (),
                                          File::Type_other, true,
                                          [&] (err_info *e) {
      err = e;
      done = true;
   });
   QVERIFY (!done);
   QTRY_VERIFY_WITH_TIMEOUT (done, kDelayMs * 10);
   QVERIFY2 (!err, err ? err->errstr : "");

   // the clipboard has a copy of the whole stack
   const QMimeData *mime = QApplication::clipboard ()->mimeData ();
   QVERIFY (mime && mime->urls ().size () == 1);
   QFileInfo fi (mime->urls () [0].toLocalFile ());
   File *f = File::createFile (fi.absolutePath () + "/", fi.fileName (),
                               nullptr, File::Type_max);

   QVERIFY (f && !f->load ());
   QCOMPARE (f->pagecount (), 5);
   delete f;
   QFile::remove (fi.filePath ());
   CHECK_ASYNC (check, nullptr);
   }
