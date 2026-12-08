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

#include <cmath>

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileOpenEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPrinter>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "../filemax.h"
#include "../ocrpage.h"
#include "../viewerdoc.h"
#include "../viewerpages.h"
#include "../viewerwindow.h"
#include "test_viewer.h"

// how long to wait for the worker, in ms
static const int wait_ms = 10000;


/* true if two boxes are the same, near enough */
static bool near (const QRectF &a, const QRectF &b)
{
   const double slack = 1e-6;

   return std::abs (a.x () - b.x ()) < slack
      && std::abs (a.y () - b.y ()) < slack
      && std::abs (a.width () - b.width ()) < slack
      && std::abs (a.height () - b.height ()) < slack;
}


/* draw a page and wait for it */
static QImage drawn (Viewerdoc &doc, int page, int width,
                     Viewerdoc::e_kind kind = Viewerdoc::Kind_page)
{
   doc.request (page, width, kind);
   for (int i = 0; i < wait_ms / 10; i++)
      {
      QImage image = doc.image (page, kind);

      if (!image.isNull ())
         return image;
      QTest::qWait (10);
      }
   return QImage ();
}


/* look for text and wait until every page has been looked at */
static bool findAll (Viewerdoc &doc, const QString &text)
{
   QSignalSpy done (&doc, &Viewerdoc::findDone);

   doc.find (text);
   return done.wait (wait_ms);
}


void TestViewer::testMatch()
{
   QList<Viewerword> words = {
      {"The", QRectF (0, 0, .1, .1), 0},
      {"quick", QRectF (.1, 0, .1, .1), 0},
      {"brown", QRectF (.2, 0, .1, .1), 0},
      {"fox", QRectF (0, .2, .1, .1), 1},
      {"the", QRectF (.1, .2, .1, .1), 1},
   };
   QList<QList<QRectF>> got;

   // each place, whatever the case
   got = Viewerdoc::match (words, "THE");
   QCOMPARE (got.size (), 2);
   QCOMPARE (got [0].size (), 1);
   QVERIFY (near (got [0][0], QRectF (0, 0, .1, .1)));
   QVERIFY (near (got [1][0], QRectF (.1, .2, .1, .1)));

   // two words on a line make one box
   got = Viewerdoc::match (words, "quick brown");
   QCOMPARE (got.size (), 1);
   QCOMPARE (got [0].size (), 1);
   QVERIFY (near (got [0][0], QRectF (.1, 0, .2, .1)));

   // a line break is a space, and each line has its own box
   got = Viewerdoc::match (words, "brown  fox");
   QCOMPARE (got.size (), 1);
   QCOMPARE (got [0].size (), 2);
   QVERIFY (near (got [0][0], QRectF (.2, 0, .1, .1)));
   QVERIFY (near (got [0][1], QRectF (0, .2, .1, .1)));

   // part of a word, and parts of two
   QCOMPARE (Viewerdoc::match (words, "row").size (), 1);
   got = Viewerdoc::match (words, "ick bro");
   QCOMPARE (got.size (), 1);
   QVERIFY (near (got [0][0], QRectF (.1, 0, .2, .1)));

   // nothing, and nothing to look for
   QVERIFY (Viewerdoc::match (words, "cat").isEmpty ());
   QVERIFY (Viewerdoc::match (words, "  ").isEmpty ());

   // words without places are found, with nowhere to mark
   QList<Viewerword> bare = {{"plain", QRectF (), 0}, {"text", QRectF (), 0}};

   got = Viewerdoc::match (bare, "plain text");
   QCOMPARE (got.size (), 1);
   QVERIFY (got [0].isEmpty ());
}


void TestViewer::testOpenMax()
{
   QString path = testSrc + "/testfile.max";
   Filemax max (testSrc + "/", "testfile.max", nullptr);
   Viewerdoc doc;
   QString error;

   QVERIFY (!max.load ());
   QVERIFY2 (doc.open (path, error), qPrintable (error));
   QVERIFY (doc.isOpen ());
   QCOMPARE (doc.path (), path);
   QCOMPARE (doc.pageCount (), max.pagecount ());
   for (int page = 0; page < doc.pageCount (); page++)
      QVERIFY (doc.pageSize (page).width () > 0
               && doc.pageSize (page).height () > 0);

   QImage image = drawn (doc, 0, 300);
   QCOMPARE (image.width (), 300);

   QImage thumb = drawn (doc, 1, 80, Viewerdoc::Kind_thumb);
   QCOMPARE (thumb.width (), 80);

   // the size kept is the one asked for, which is not asked for twice
   QSignalSpy rendered (&doc, &Viewerdoc::rendered);
   doc.request (0, 300, Viewerdoc::Kind_page);
   QTest::qWait (50);
   QCOMPARE (rendered.count (), 0);

   QVERIFY (!doc.properties ().isEmpty ());
   doc.close ();
   QVERIFY (!doc.isOpen ());
   QCOMPARE (doc.pageCount (), 0);
}


void TestViewer::testOpenPdf()
{
   Viewerdoc doc;
   QString error;

   QVERIFY2 (doc.open (testSrc + "/testpdf.pdf", error), qPrintable (error));
   QCOMPARE (doc.pageCount (), 5);
   QCOMPARE (doc.pageSize (0), QSizeF (612, 792));

   // drawn at the size wanted, not scaled from a fixed one
   QImage image = drawn (doc, 2, 400);
   QVERIFY (std::abs (image.width () - 400) <= 1);
   QVERIFY (std::abs (image.height () - 400 * 792 / 612) <= 2);

   QVERIFY (findAll (doc, "found"));
   const QList<Viewerhit> &hits = doc.hits ();

   QVERIFY (hits.size () > 5);
   QCOMPARE (hits.first ().page, 0);
   QCOMPARE (hits.last ().page, 4);
   for (int i = 1; i < hits.size (); i++)
      QVERIFY (hits [i - 1].page <= hits [i].page);
   for (const Viewerhit &hit : hits)
      {
      QVERIFY (!hit.boxes.isEmpty ());
      for (const QRectF &box : hit.boxes)
         QVERIFY (QRectF (0, 0, 1, 1).contains (box));
      }

   doc.clearFind ();
   QVERIFY (doc.hits ().isEmpty ());
   QVERIFY (doc.findText ().isEmpty ());
}


void TestViewer::testOpenImage()
{
   Viewerdoc doc;
   QString error;

   QVERIFY2 (doc.open (testSrc + "/colour_plasma.jpg", error),
             qPrintable (error));
   QCOMPARE (doc.pageCount (), 1);
   QVERIFY (!doc.pageSize (0).isEmpty ());
   QCOMPARE (drawn (doc, 0, 100).width (), 100);

   // there is no text to find
   QSignalSpy done (&doc, &Viewerdoc::findDone);
   doc.find ("anything");
   QVERIFY (done.wait (wait_ms));
   QCOMPARE (done.first ().first ().toInt (), 0);
}


void TestViewer::testOpenBad()
{
   QTemporaryDir tmp;
   Viewerdoc doc;
   QString error;

   QVERIFY (!doc.open (tmp.path () + "/missing.max", error));
   QVERIFY (!error.isEmpty ());
   QVERIFY (!doc.isOpen ());

   QString notes = tmp.path () + "/notes.txt";
   QFile file (notes);
   QVERIFY (file.open (QIODevice::WriteOnly));
   file.write ("not pages\n");
   file.close ();

   error.clear ();
   QVERIFY (!doc.open (notes, error));
   QVERIFY (!error.isEmpty ());
   QVERIFY (!Viewerdoc::canView (notes));
   QVERIFY (Viewerdoc::canView ("a.max"));
   QVERIFY (Viewerdoc::canView ("b.PDF"));
   QVERIFY (Viewerdoc::canView ("c.jpg"));

   // a file which says it is a stack but is not
   QString fake = tmp.path () + "/fake.max";
   QVERIFY (QFile::copy (notes, fake));
   QVERIFY (!doc.open (fake, error));
   QVERIFY (!doc.isOpen ());
}


void TestViewer::testFindMax()
{
   QTemporaryDir tmp;
   QString path = tmp.path () + "/testfile.max";

   QVERIFY (QFile::copy (testSrc + "/testfile.max", path));
      {
      Filemax max (tmp.path () + "/", "testfile.max", nullptr);
      OcrPage ocr;

      QVERIFY (!max.load ());
      ocr.size = QSize (1000, 2000);
      ocr.words << OcrWord {QRect (100, 200, 300, 50), "Hello", 90, 0, 0};
      ocr.words << OcrWord {QRect (400, 200, 200, 50), "world", 90, 0, 0};
      ocr.words << OcrWord {QRect (100, 300, 200, 50), "again", 90, 1, 0};
      QVERIFY (!max.putPageOcr (1, ocr));
      QVERIFY (!max.flush ());
      }

   Viewerdoc doc;
   QString error;

   QVERIFY2 (doc.open (path, error), qPrintable (error));
   QVERIFY (findAll (doc, "WORLD again"));
   QCOMPARE (doc.hits ().size (), 1);

   const Viewerhit &hit = doc.hits ().first ();
   QCOMPARE (hit.page, 1);
   QCOMPARE (hit.boxes.size (), 2);
   QVERIFY (near (hit.boxes [0], QRectF (.4, .1, .2, .025)));
   QVERIFY (near (hit.boxes [1], QRectF (.1, .15, .2, .025)));

   // a new search forgets the last
   QVERIFY (findAll (doc, "hello"));
   QCOMPARE (doc.hits ().size (), 1);
   QCOMPARE (doc.findText (), QString ("hello"));

   // the words go with the pages into a PDF, and are found there too
   QString dest = tmp.path () + "/saved.pdf";
   Viewerdoc saved;

   QVERIFY2 (doc.savePdf (dest, error), qPrintable (error));
   QVERIFY2 (saved.open (dest, error), qPrintable (error));
   QVERIFY (findAll (saved, "world again"));
   QCOMPARE (saved.hits ().size (), 1);
   QCOMPARE (saved.hits ().first ().page, 1);
}


void TestViewer::testSavePdf()
{
   QTemporaryDir tmp;
   QString error;

   for (const QString &name : {QString ("testfile.max"),
                               QString ("colour_plasma.jpg")})
      {
      Viewerdoc doc, saved;
      QString dest = tmp.path () + "/" + name + ".pdf";

      QVERIFY2 (doc.open (testSrc + "/" + name, error), qPrintable (error));
      QVERIFY2 (doc.savePdf (dest, error), qPrintable (error));
      QVERIFY2 (saved.open (dest, error), qPrintable (error));
      QCOMPARE (saved.pageCount (), doc.pageCount ());
      }
}


void TestViewer::testWindow()
{
   Viewerwindow win;

   win.resize (800, 900);
   win.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&win));
   QVERIFY (win.openFile (testSrc + "/testpdf.pdf"));
   QVERIFY (win.windowTitle ().contains ("testpdf.pdf"));

   QLineEdit *page = win.findChild<QLineEdit *> ("page");
   QLabel *count = win.findChild<QLabel *> ("count");
   QComboBox *zoom = win.findChild<QComboBox *> ("zoom");

   QVERIFY (page && count && zoom);
   QCOMPARE (win.thumbs ()->count (), 5);
   QCOMPARE (page->text (), QString ("1"));
   QCOMPARE (count->text (), QString ("of 5"));
   QCOMPARE (zoom->currentText (), QString ("Fit width"));

   // the page shown is drawn, and so are the pages in the list
   QTRY_VERIFY_WITH_TIMEOUT (!win.doc ()->image (0, Viewerdoc::Kind_page)
                             .isNull (), wait_ms);
   QTRY_VERIFY_WITH_TIMEOUT (!win.doc ()->image (0, Viewerdoc::Kind_thumb)
                             .isNull (), wait_ms);

   // fitting the width leaves a margin either side
   Viewerpages *pages = win.pages ();
   QCOMPARE (pages->pageRect (0).width (),
             pages->viewport ()->width () - 24);

   pages->goToPage (3);
   QCOMPARE (pages->currentPage (), 3);
   QCOMPARE (page->text (), QString ("4"));
   QCOMPARE (win.thumbs ()->currentRow (), 3);

   // typing a page goes to it
   page->setText ("2");
   QTest::keyClick (page, Qt::Key_Return);
   QCOMPARE (pages->currentPage (), 1);

   // choosing a page in the list goes to it
   win.thumbs ()->setCurrentRow (4);
   QCOMPARE (pages->currentPage (), 4);

   pages->setZoom (1);
   QCOMPARE (pages->fit (), Viewerpages::Fit_none);
   QCOMPARE (zoom->currentText (), QString ("100%"));
   QCOMPARE (pages->pageRect (0).width (),
             qRound (612 * pages->logicalDpiX () / 72.0));
   pages->zoomIn ();
   QCOMPARE (zoom->currentText (), QString ("110%"));
   pages->zoomOut ();
   pages->zoomOut ();
   QCOMPARE (zoom->currentText (), QString ("90%"));

   // a whole page fits
   pages->setFit (Viewerpages::Fit_page);
   QCOMPARE (zoom->currentText (), QString ("Fit page"));
   QVERIFY (pages->pageRect (0).height ()
            <= pages->viewport ()->height () - 24);
}


void TestViewer::testWindowFind()
{
   Viewerwindow win;

   win.resize (800, 900);
   win.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&win));
   QVERIFY (win.openFile (testSrc + "/testpdf.pdf"));

   Viewerdoc *doc = win.doc ();
   Viewerpages *pages = win.pages ();

   win.showFind ();
   win.find ("found");
   QTRY_VERIFY_WITH_TIMEOUT (!doc->finding (), wait_ms);

   int count = doc->hits ().size ();

   QVERIFY (count > 2);
   QCOMPARE (pages->currentHit (), 0);
   QCOMPARE (win.findStatus (), QString ("1 of %1").arg (count));

   win.findNext ();
   QCOMPARE (pages->currentHit (), 1);
   QCOMPARE (win.findStatus (), QString ("2 of %1").arg (count));
   QCOMPARE (pages->currentPage (), doc->hits () [1].page);

   // back past the first is the last
   win.findPrevious ();
   win.findPrevious ();
   QCOMPARE (pages->currentHit (), count - 1);
   QCOMPARE (pages->currentPage (), doc->hits ().last ().page);

   // the place being looked at can be seen
   QRect box = pages->boxInView (doc->hits ().last ().page,
                                 doc->hits ().last ().boxes.first ());
   QVERIFY (pages->viewport ()->rect ().intersects (box));

   // from a later page, the first place after it is shown first
   pages->goToPage (3);
   win.find ("found");
   QTRY_VERIFY_WITH_TIMEOUT (!doc->finding (), wait_ms);
   QVERIFY (doc->hits () [pages->currentHit ()].page >= 3);

   win.find ("zzqqxx");
   QTRY_VERIFY_WITH_TIMEOUT (!doc->finding (), wait_ms);
   QCOMPARE (win.findStatus (), QString ("Not found"));
   QCOMPARE (pages->currentHit (), -1);
}


void TestViewer::testWindowFindOrder()
{
   Viewerwindow win;

   win.resize (800, 900);
   win.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&win));
   QVERIFY (win.openFile (testSrc + "/testpdf.pdf"));

   Viewerdoc *doc = win.doc ();
   Viewerpages *pages = win.pages ();

   // where the text is, page by page
   win.showFind ();
   win.find ("found");
   QTRY_VERIFY_WITH_TIMEOUT (!doc->finding (), wait_ms);

   QList<Viewerhit> all = doc->hits ();
   int count = doc->pageCount ();

   QVERIFY (all.size () > 2);
   QVERIFY (all.last ().page > all.first ().page);
   pages->goToPage (0);

   /* look again, then take over from the worker, so that the pages
      come in from the last to the first */
   win.find ("found");
   doc->_worker->drop ("f:");
   int generation = ++doc->_find_generation;

   for (int page = count - 1; page >= 0; page--)
      {
      QList<Viewerhit> hits;

      for (const Viewerhit &hit : all)
         if (hit.page == page)
            hits << hit;
      doc->pageSearched (page, hits, generation);

      // nothing is chosen, nor the view moved, until the first page
      if (page)
         {
         QCOMPARE (pages->currentHit (), -1);
         QCOMPARE (pages->currentPage (), 0);
         }
      }
   QVERIFY (!doc->finding ());
   QCOMPARE (doc->hits ().size (), all.size ());
   QCOMPARE (pages->currentHit (), 0);
   QCOMPARE (pages->currentPage (), all.first ().page);
   QCOMPARE (win.findStatus (), QString ("1 of %1").arg (all.size ()));
}


void TestViewer::testRotate()
{
   Viewerwindow win;

   win.resize (800, 900);
   win.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&win));
   QVERIFY (win.openFile (testSrc + "/testpdf.pdf"));

   Viewerpages *pages = win.pages ();

   pages->setZoom (0.5);
   QSize upright = pages->pageRect (0).size ();

   pages->rotate (1);
   QCOMPARE (pages->rotation (), 1);
   QCOMPARE (pages->pageRect (0).size (), upright.transposed ());

   // a box at the top left of the page is now at its top right
   QRect page = pages->pageRect (0).translated (
      -pages->horizontalScrollBar ()->value (),
      -pages->verticalScrollBar ()->value ());
   QRect box = pages->boxInView (0, QRectF (0, 0, .5, .25));

   QVERIFY (std::abs (box.left () - (page.left () + page.width () * 3 / 4))
            <= 1);
   QVERIFY (std::abs (box.top () - page.top ()) <= 1);
   QVERIFY (std::abs (box.width () - page.width () / 4) <= 1);
   QVERIFY (std::abs (box.height () - page.height () / 2) <= 1);

   pages->rotate (-2);
   QCOMPARE (pages->rotation (), 3);
   pages->rotate (1);
   QCOMPARE (pages->rotation (), 0);
   QCOMPARE (pages->pageRect (0).size (), upright);
}


void TestViewer::testPrint()
{
   QTemporaryDir tmp;
   Viewerwindow win;
   QString error;

   QVERIFY (win.openFile (testSrc + "/testpdf.pdf"));

   QPrinter printer (QPrinter::HighResolution);
   QString dest = tmp.path () + "/print.pdf";

   printer.setOutputFormat (QPrinter::PdfFormat);
   printer.setOutputFileName (dest);
   QVERIFY (win.printTo (&printer, 1, 3));

   Viewerdoc printed;

   QVERIFY2 (printed.open (dest, error), qPrintable (error));
   QCOMPARE (printed.pageCount (), 3);
}


void TestViewer::testShowFile()
{
   QString max = testSrc + "/testfile.max";
   QString pdf = testSrc + "/testpdf.pdf";
   QList<QPointer<Viewerwindow>> made;
   auto windows = [] () {
      int count = 0;

      for (QWidget *widget : QApplication::topLevelWidgets ())
         count += qobject_cast<Viewerwindow *> (widget) != nullptr;
      return count;
   };
   int before = windows ();

   // the empty window is used
   Viewerwindow *empty = new Viewerwindow;

   made << empty;
   empty->show ();
   QCOMPARE (Viewerwindow::showFile (max), empty);
   QCOMPARE (empty->path (), max);

   // then another is made, since this one has a file
   Viewerwindow *second = Viewerwindow::showFile (pdf);

   made << second;
   QVERIFY (second != empty);
   QCOMPARE (second->path (), pdf);
   QCOMPARE (empty->path (), max);

   // a window which says why a file cannot be shown keeps saying so
   Viewerwindow *bad = Viewerwindow::showFile (testSrc + "/nosuch.max");

   made << bad;
   QVERIFY (bad->path ().isEmpty ());
   Viewerwindow *third = Viewerwindow::showFile (max);

   made << third;
   QVERIFY (third != bad);

   // a file macOS asks to open is shown, in a window of its own
   Viewerfileopen opener;
   QFileOpenEvent event (pdf);

   qApp->installEventFilter (&opener);
   QVERIFY (QCoreApplication::sendEvent (qApp, &event));
   qApp->removeEventFilter (&opener);
   QCOMPARE (windows (), before + 5);

   bool shown = false;

   for (QWidget *widget : QApplication::topLevelWidgets ())
      {
      Viewerwindow *win = qobject_cast<Viewerwindow *> (widget);

      if (win && !made.contains (win))
         {
         made << win;
         shown = win->path () == pdf;
         }
      }
   QVERIFY (shown);

   for (QPointer<Viewerwindow> &win : made)
      delete win.data ();
   QCOMPARE (windows (), before);
}
