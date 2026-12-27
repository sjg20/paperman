#include "test_ocrsearch.h"

#include <memory>
#include <chrono>
#include <thread>

#include <QtTest/QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>

#include "err.h"
#include "searchindex.h"
#include "ocr.h"
#include "ocrtess.h"
#include "ocrpage.h"
#include "ocrreader.h"
#include "reporeader.h"
#include "repoindex.h"
#include "filemax.h"
#include "op.h"
#include <QBitArray>
#include <QScopeGuard>
#include <QSettings>
#include <QMutex>
#include <QSemaphore>
#include <QThread>
#include <QSignalSpy>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>

void TestOcrSearch::testOcrIndexing()
{
   // Create a temporary directory for the test
   QTemporaryDir tempDir;
   QVERIFY(tempDir.isValid());

   QString dirPath = tempDir.path() + "/";

   // Initialize search index
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   QVERIFY2(!err, err ? err->errstr : "");
   QVERIFY(searchIndex.isOpen());

   // Add some test OCR text
   QString testText = "Hello World Test Document";
   QString filename = "test-ocr.max";

   err = searchIndex.addPage(dirPath + filename, filename, 0, testText);
   QVERIFY2(!err, err ? err->errstr : "");

   // Verify the index file was created
   QString indexPath = dirPath + ".paperindex";
   QVERIFY(QFile::exists(indexPath));

   qDebug() << "Index file created:" << indexPath;
}

void TestOcrSearch::testOcrSearch()
{
   // Create a temporary directory for the test
   QTemporaryDir tempDir;
   QVERIFY(tempDir.isValid());

   QString dirPath = tempDir.path() + "/";

   // Initialize search index
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   QVERIFY2(!err, err ? err->errstr : "");

   // Add test OCR text with searchable content
   QString testText = "Testing Search Feature Find This Text";
   QString filename = "search-test.max";

   err = searchIndex.addPage(dirPath + filename, filename, 0, testText);
   QVERIFY2(!err, err ? err->errstr : "");

   // Search for text
   QList<SearchResult> results;
   err = searchIndex.search("Search", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");

   // Verify we got results
   QVERIFY(results.size() > 0);
   QCOMPARE(results[0].filename, filename);
   QCOMPARE(results[0].pagenum, 0);
   QVERIFY(results[0].snippet.contains("Search") || results[0].snippet.contains("search"));

   qDebug() << "Search found:" << results.size() << "results";
   qDebug() << "Snippet:" << results[0].snippet;
}

void TestOcrSearch::testReindexing()
{
   // Create a temporary directory for the test
   QTemporaryDir tempDir;
   QVERIFY(tempDir.isValid());

   QString dirPath = tempDir.path() + "/";

   QString filename = "reindex-test.max";
   QString testText = "Reindex Test Document";

   // Index the text initially
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   QVERIFY2(!err, err ? err->errstr : "");

   err = searchIndex.addPage(dirPath + filename, filename, 0, testText);
   QVERIFY2(!err, err ? err->errstr : "");

   // Re-index the same file (simulating re-indexing existing OCR)
   err = searchIndex.addPage(dirPath + filename, filename, 0, testText);
   QVERIFY2(!err, err ? err->errstr : "");

   // Verify we can search the re-indexed text
   QList<SearchResult> results;
   err = searchIndex.search("Reindex", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QVERIFY(results.size() > 0);

   qDebug() << "Re-indexing test passed";
}

void TestOcrSearch::testSearchNoResults()
{
   // Create a temporary directory for the test
   QTemporaryDir tempDir;
   QVERIFY(tempDir.isValid());

   QString dirPath = tempDir.path() + "/";

   // Create and index a file
   QString filename = "noresults-test.max";
   QString testText = "Sample Document Text";

   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   QVERIFY2(!err, err ? err->errstr : "");

   err = searchIndex.addPage(dirPath + filename, filename, 0, testText);
   QVERIFY2(!err, err ? err->errstr : "");

   // Search for text that doesn't exist
   QList<SearchResult> results;
   err = searchIndex.search("NonexistentWord12345", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");

   // Verify no results
   QCOMPARE(results.size(), 0);

   qDebug() << "No results test passed";
}

void TestOcrSearch::testRealDocument()
{
   // Create a temporary directory for the test
   QTemporaryDir tempDir;
   QVERIFY(tempDir.isValid());

   QString dirPath = tempDir.path() + "/";

   // Initialize search index
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   QVERIFY2(!err, err ? err->errstr : "");

   // Simulate realistic document text (based on actual sample.max content)
   // Page 1
   QString page1Text =
      "Sample PDF\n"
      "\n"
      "Created for testing PDF Object\n"
      "\n"
      "This PDF is three pages long. Three long pages. Or three short pages,\n"
      "if you prefer. Anyway, it has three pages.";

   // Page 2
   QString page2Text =
      "This is the second page. Not much to see here. Just text and more text.\n"
      "The quick brown fox jumps over the lazy dog. Pack my box with five dozen\n"
      "liquor jugs. How vexingly quick daft zebras jump!";

   // Page 3
   QString page3Text =
      "This is the third and final page. We've made it to the end!\n"
      "Page three of three. That's all, folks.";

   QString filename = "sample.max";

   // Add all three pages to the index
   err = searchIndex.addPage(dirPath + filename, filename, 0, page1Text);
   QVERIFY2(!err, err ? err->errstr : "");

   err = searchIndex.addPage(dirPath + filename, filename, 1, page2Text);
   QVERIFY2(!err, err ? err->errstr : "");

   err = searchIndex.addPage(dirPath + filename, filename, 2, page3Text);
   QVERIFY2(!err, err ? err->errstr : "");

   // Test searching for "PDF" - should find it exactly once on page 1
   QList<SearchResult> results;
   err = searchIndex.search("PDF", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 1);  // Should find exactly 1 result
   QCOMPARE(results[0].filename, filename);
   QCOMPARE(results[0].pagenum, 0);  // Page 1 (0-indexed)
   QVERIFY(results[0].snippet.contains("PDF") || results[0].snippet.contains("pdf"));

   // Test searching for "three" - should find it on page 1 and page 3
   results.clear();
   err = searchIndex.search("three", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 2);  // Should find exactly 2 results (page 1 and page 3)
   QCOMPARE(results[0].pagenum, 0);  // Page 1 (should be first due to more occurrences)

   // Test searching for "second" - should find it exactly once on page 2
   results.clear();
   err = searchIndex.search("second", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 1);  // Should find exactly 1 result
   QCOMPARE(results[0].pagenum, 1);  // Page 2 (0-indexed)

   // Test searching for "final" - should find it exactly once on page 3
   results.clear();
   err = searchIndex.search("final", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 1);  // Should find exactly 1 result
   QCOMPARE(results[0].pagenum, 2);  // Page 3 (0-indexed)

   // Test searching for "quick" - should find it twice on page 2
   results.clear();
   err = searchIndex.search("quick", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 1);  // Should find 1 result (same page, indexed once)
   QCOMPARE(results[0].pagenum, 1);  // Page 2
   QVERIFY(results[0].snippet.contains("quick"));

   // Test multi-word phrase search
   results.clear();
   err = searchIndex.search("testing PDF Object", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 1);  // Should find exactly 1 result

   // Test searching for word that doesn't appear anywhere
   results.clear();
   err = searchIndex.search("xylophone", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 0);  // Should find no results

   // Test searching for another non-existent word
   results.clear();
   err = searchIndex.search("dinosaur", results, 100);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(results.size(), 0);  // Should find no results

   qDebug() << "Real document test passed - tested multi-page indexing and searching";
}


void TestOcrSearch::testOcrPageFromTsv()
{
   /* two paragraphs, the first of two lines, the second in another
      block; an empty word and the rows above word level are left out */
   QByteArray tsv =
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "1\t1\t0\t0\t0\t0\t0\t0\t1000\t800\t-1\t\n"
      "2\t1\t1\t0\t0\t0\t10\t10\t500\t100\t-1\t\n"
      "5\t1\t1\t1\t1\t1\t10\t10\t80\t20\t96.5\tInvoice\n"
      "5\t1\t1\t1\t1\t2\t100\t10\t60\t20\t91\t12345\n"
      "5\t1\t1\t1\t2\t1\t10\t40\t70\t20\t88\tDue\n"
      "5\t1\t1\t1\t2\t2\t90\t40\t30\t20\t12\t \n"
      "5\t1\t2\t1\t1\t1\t10\t200\t90\t20\t95\tThanks\n";
   OcrPage page;

   QVERIFY (OcrPage::fromTsv (tsv, QSize (1000, 800), page));
   QCOMPARE (page.size, QSize (1000, 800));
   QCOMPARE (page.words.size (), 4);
   QCOMPARE (page.words[0].box, QRect (10, 10, 80, 20));
   QCOMPARE (page.words[0].conf, 97);
   QCOMPARE (page.text (), QString ("Invoice 12345\nDue\n\nThanks"));
   QCOMPARE (page.words[2].line, 1);
   QCOMPARE (page.words[3].para, 1);

   QVERIFY (!OcrPage::fromTsv ("not tesseract", QSize (), page));
}

void TestOcrSearch::testOcrPageBytes()
{
   OcrPage page, back;

   page.size = QSize (2480, 3508);
   page.words.append ({QRect (100, 200, 300, 40), "Grüße", 93, 0, 0});
   page.words.append ({QRect (420, 200, 180, 40), "東京", 81, 0, 0});
   page.words.append ({QRect (100, 260, 260, 40), "Łódź", 77, 1, 0});

   QByteArray data = page.toBytes ();
   QVERIFY (!data.isEmpty ());
   QVERIFY (OcrPage::fromBytes (data, back));
   QCOMPARE (back, page);
   QCOMPARE (back.text (), QString ("Grüße 東京\nŁódź"));

   // nothing is kept for a page with no words
   QVERIFY (OcrPage ().toBytes ().isEmpty ());
   QVERIFY (!OcrPage::fromBytes ("{not json", back));
   QVERIFY (back.isEmpty ());
}

void TestOcrSearch::testOcrPageTesseract()
{
   if (QStandardPaths::findExecutable ("tesseract").isEmpty ())
      QSKIP ("tesseract is not installed");

   // a page at 300dpi with two lines of large, clear type
   QImage image (1240, 700, QImage::Format_RGB32);
   image.fill (Qt::white);
   QPainter painter (&image);
   QFont font ("DejaVu Sans");
   font.setPixelSize (60);
   painter.setFont (font);
   painter.setPen (Qt::black);
   painter.drawText (100, 200, "Invoice number 4821");
   painter.drawText (100, 400, "Payment due Friday");
   painter.end ();

   err_info *err = nullptr;
   Ocr *ocr = Ocr::getOcr (err);
   QVERIFY (ocr && !err);

   OcrPage page;
   QVERIFY (!ocr->imageToPage (image, page));
   QCOMPARE (page.size, image.size ());
   QString text = page.text ();
   QVERIFY2 (text.contains ("Invoice") && text.contains ("4821")
             && text.contains ("Friday"), qPrintable (text));
   QVERIFY2 (text.contains ('\n'), qPrintable (text));

   // each word is where it was drawn: the first line near y 150-200
   for (const OcrWord &word : page.words)
      if (word.text == "Invoice")
         {
         QVERIFY2 (word.box.top () > 120 && word.box.bottom () < 220,
                   qPrintable (QString ("box %1,%2 %3x%4")
                               .arg (word.box.x ()).arg (word.box.y ())
                               .arg (word.box.width ())
                               .arg (word.box.height ())));
         QVERIFY (word.box.left () >= 90 && word.box.left () < 130);
         }

   // imageToText() gives the same text
   QString plain;
   QVERIFY (!ocr->imageToText (image, plain));
   QCOMPARE (plain, text);

   // and so does reading in the background, at low priority on one thread
   Ocrtess background;
   background.setBackground (true);
   OcrPage again;
   QVERIFY (!background.imageToPage (image, again));
   QCOMPARE (again.text (), text);
}


/* Copy the test stack into a directory and open it */
static Filemax *openStack(const QString &src, QTemporaryDir &tmp)
{
   if (!QFile::copy(src + "/testfile.max", tmp.path() + "/testfile.max"))
      return nullptr;

   Filemax *max = new Filemax(tmp.path() + "/", "testfile.max", nullptr);

   if (max->load()) {
      delete max;
      return nullptr;
   }
   return max;
}


// a word naming an image by its pixels
static QString imageName(const QImage &image)
{
   return QString("p%1").arg(qHashBits(image.constBits(),
                                       image.sizeInBytes()));
}


/* An engine which names each page by its pixels, so that what is stored
   can be matched to the page it came from */
static QString fakeRead(QImage &image, OcrPage &page)
{
   page = OcrPage();
   page.size = image.size();
   page.words << OcrWord{QRect(1, 2, 3, 4), imageName(image), 90, 0, 0};
   return QString();
}


static QString pageWord(File *f, int pagenum)
{
   OcrPage ocr;

   if (f->getPageOcr(pagenum, ocr) || ocr.isEmpty())
      return QString();
   return ocr.words[0].text;
}


static QString pixelsWord(File *f, int pagenum)
{
   QImage image;
   QSize size, trueSize;
   int bpp;

   if (f->getImage(pagenum, false, image, size, trueSize, bpp, false))
      return QString();
   return imageName(image);
}


void TestOcrSearch::testReaderReadsPages()
{
   QTemporaryDir tmp;
   QScopedPointer<Filemax> max(openStack(testSrc, tmp));
   QVERIFY(max);
   int count = max->pagecount();

   // one page has been read already, and is left alone
   OcrPage done;
   done.size = QSize(10, 10);
   done.words << OcrWord{QRect(), "already", 100, 0, 0};
   QVERIFY(!max->putPageOcr(1, done));

   OcrReader reader;
   QAtomicInt calls = 0;
   reader.setEngine([&calls](QImage &image, OcrPage &page) {
      calls++;
      return fakeRead(image, page);
   });
   QSignalSpy read(&reader, &OcrReader::pageRead);
   QSignalSpy idle(&reader, &OcrReader::idle);

   reader.addFile(max.data());
   QVERIFY(reader.isBusy());
   QVERIFY(idle.wait(10000));
   QVERIFY(!reader.isBusy());
   QCOMPARE(int(calls), count - 1);
   QCOMPARE(read.count(), count - 1);

   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(max.data(), i),
               i == 1 ? QString("already") : pixelsWord(max.data(), i));

   // queueing it again reads nothing more
   reader.addFile(max.data());
   QVERIFY(idle.count() == 2 || idle.wait(10000));
   QCOMPARE(int(calls), count - 1);
}


/* A PDF which Paperman made, such as a scan kept as one, has its pages read
   and keeps what is read with them; one from elsewhere is left alone */
void TestOcrSearch::testReaderPdf()
{
   QTemporaryDir tmp;
   QScopedPointer<Filemax> max(openStack(testSrc, tmp));
   QVERIFY(max);

   const QString path = tmp.path() + "/made.pdf";
   File *made = File::createFile(tmp.path() + "/", "made.pdf", nullptr,
                                 File::Type_pdf);
   QVERIFY(!made->create());
   Operation op("Convert", 0, 0);
   QVERIFY(!max->copyTo(made, 3, op, false));
   delete made;

   const QString other = tmp.path() + "/other.pdf";
   QVERIFY(QFile::copy(testSrc + "/testpdf.pdf", other));
   QFile::setPermissions(other, QFile::ReadOwner | QFile::WriteOwner);
   const QByteArray before = [&] {
      QFile f(other);
      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
   }();

   OcrReader reader;
   QAtomicInt calls = 0;

   // a word across the top of the page, wide enough to stay whole
   reader.setEngine([&calls](QImage &image, OcrPage &page) {
      calls++;
      page = OcrPage();
      page.size = image.size();
      page.words << OcrWord{QRect(0, 0, image.width(), image.height() / 10),
                            imageName(image), 90, 0, 0};
      return QString();
   });
   QSignalSpy idle(&reader, &OcrReader::idle);

   reader.addPath(path);
   QVERIFY(idle.wait(10000));

   // the words are in the file, read afresh, as words and as its text
   File *pdf = File::createFile(tmp.path() + "/", "made.pdf", nullptr,
                                File::Type_pdf);
   auto drop = qScopeGuard([pdf] { delete pdf; });
   QVERIFY(!pdf->load());
   int count = pdf->pagecount();
   QVERIFY(count >= 2);
   QCOMPARE(int(calls), count);

   // each page has a word of its own, which is in its text
   QSet<QString> words;

   for (int i = 0; i < count; i++) {
      QString word = pageWord(pdf, i), text;

      QVERIFY2(!word.isEmpty(), qPrintable(QString::number(i)));
      words << word;
      QVERIFY(!pdf->getPageText(i, text));
      QVERIFY2(text.contains(word), qPrintable(text + " / " + word));
   }
   QCOMPARE(int(words.size()), count);

   // so reading it again reads nothing
   reader.addPath(path);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(calls), count);

   // and another program's PDF is not touched
   reader.addPath(other);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(calls), count);

   QFile f(other);
   QVERIFY(f.open(QIODevice::ReadOnly));
   QVERIFY(f.readAll() == before);
}


void TestOcrSearch::testReaderPageMoves()
{
   QTemporaryDir tmp;
   QScopedPointer<Filemax> max(openStack(testSrc, tmp));
   QVERIFY(max);
   int count = max->pagecount();
   QVERIFY(count >= 2);

   /* delete the first page while it is being read, so that the page now
      first is not the one which was read */
   OcrReader reader;
   QSemaphore started, go;
   reader.setEngine([&](QImage &image, OcrPage &page) {
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy idle(&reader, &OcrReader::idle);

   reader.addFile(max.data());
   QVERIFY(started.tryAcquire(1, 10000));

   QBitArray pages(count);
   pages.setBit(0);
   QByteArray del_info;
   int del_count = 1;
   QVERIFY(!max->removePages(pages, del_info, del_count));
   /* each page being read then finds that it has moved and sends the
      stack round again, so more are read than there are pages */
   go.release(1000);

   QVERIFY(idle.wait(10000));
   QCOMPARE(max->pagecount(), count - 1);
   for (int i = 0; i < count - 1; i++)
      QCOMPARE(pageWord(max.data(), i), pixelsWord(max.data(), i));
}


/* Wait for a page to reach the engine, letting the reader's events run
   meanwhile: it starts each page when the one before is done */
static bool waitFor(QSemaphore &sem, int msecs = 10000)
{
   QElapsedTimer timer;

   timer.start();
   while (!sem.tryAcquire()) {
      if (timer.elapsed() > msecs)
         return false;
      QTest::qWait(5);
   }
   return true;
}


void TestOcrSearch::testReaderFileGone()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   int count = max->pagecount();
   const QString path = max->pathname();

   /* the desktop lets go of the stack while its first page is being read,
      as when its folder is refreshed: the stack is read all the same */
   OcrReader reader;
   QSemaphore started, go;
   reader.setEngine([&](QImage &image, OcrPage &page) {
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy read(&reader, &OcrReader::pageRead);
   QSignalSpy idle(&reader, &OcrReader::idle);

   reader.addFile(max);
   QCOMPARE(reader.pending(), QStringList(path));
   QVERIFY(started.tryAcquire(1, 10000));
   delete max;
   go.release(100);

   QVERIFY(idle.wait(10000));
   QVERIFY(!reader.isBusy());
   QVERIFY(reader.pending().isEmpty());

   // nothing was showing the pages, so nothing is told about them
   QCOMPARE(read.count(), 0);

   // and the reader lets go of the stack when it has finished
   QVERIFY(!reader._own);

   Filemax again(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(&again, i), pixelsWord(&again, i));
}


/* Once a stack has been read as far as it will be, the reader says so,
   with how many of its pages it read, so that there is one thing to
   record for a stack and not one for each page */
void TestOcrSearch::testReaderSaysStackRead()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   int count = max->pagecount();
   QVERIFY(count >= 3);
   const QString path = max->pathname();

   // one page has its words already, so is not read
   OcrPage have;
   QImage image(10, 10, QImage::Format_Grayscale8);
   fakeRead(image, have);
   QVERIFY(!max->putPageOcr(1, have));
   delete max;

   OcrReader reader;
   reader.setEngine(fakeRead);
   QSignalSpy idle(&reader, &OcrReader::idle);
   QList<QPair<QString, int>> said;
   connect(&reader, &OcrReader::stackRead, &reader,
           [&said](const QString &pathname, int pages) {
      said << qMakePair(pathname, pages);
   });

   // it is said once, when the last page is done, before the reader rests
   reader.addPath(path);
   QVERIFY(idle.wait(10000));
   QCOMPARE(int(said.size()), 1);
   QCOMPARE(said[0].first, path);
   QCOMPARE(said[0].second, count - 1);

   // a stack with nothing left to read says nothing
   reader.addPath(path);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(said.size()), 1);

   // nor does one whose pages have no words to keep
   const QString blank = tmp.path() + "/blank.max";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", blank));
   reader.setEngine([](QImage &, OcrPage &) { return QString(); });
   reader.addPath(blank);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(said.size()), 1);
}

/* A stack which is asked for again while its pages are being read is not
   read twice over: a page with a read under way is left to it */
void TestOcrSearch::testReaderNoDoubleRead()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   std::unique_ptr<Filemax> owner(max);
   int count = max->pagecount();
   QVERIFY(count >= 3);

   // enough workers for every page at once, and some to spare
   OcrReader reader;
   QSemaphore started, go;
   QAtomicInt calls;
   reader.setWorkers(count + 3);
   reader.setEngine([&](QImage &image, OcrPage &page) {
      calls++;
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy idle(&reader, &OcrReader::idle);

   // every page is being read, and none has its words yet
   reader.addFile(max);
   for (int i = 0; i < count; i++)
      QVERIFY(waitFor(started));
   QCOMPARE(int(calls), count);
   QCOMPARE(reader.pagesLeft(), count);

   /* asked for again, with workers free, no page is started a second
      time, and the count of what is left does not grow */
   reader.addFile(max);
   reader.addFile(max);
   QTest::qWait(100);
   QCOMPARE(int(calls), count);
   QCOMPARE(reader.pagesLeft(), count);

   // each page is read once, and has its words
   go.release(count);
   QVERIFY(idle.wait(10000));
   QCOMPARE(int(calls), count);
   for (int i = 0; i < count; i++)
      QVERIFY2(!pageWord(max, i).isEmpty(), qPrintable(QString::number(i)));
}

/* One page of a stack can be given to the reader, as when it has been
   turned: only that page is read, and the others are not looked at */
void TestOcrSearch::testReaderOnePage()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   std::unique_ptr<Filemax> owner(max);
   int count = max->pagecount();
   QVERIFY(count >= 4);

   OcrReader reader;
   QList<int> sizes;
   QAtomicInt calls;
   reader.setWorkers(1);
   reader.setEngine([&calls](QImage &image, OcrPage &page) {
      calls++;
      return fakeRead(image, page);
   });
   QSignalSpy idle(&reader, &OcrReader::idle);
   QList<int> read;
   connect(&reader, &OcrReader::pageRead, &reader, [&read](File *, int page) {
      read << page;
   });

   // just the page asked for is read, though none of the others has words
   reader.addPage(max, 2);
   QVERIFY(reader.isBusy());
   QCOMPARE(reader.pagesLeft(), 1);
   QVERIFY(idle.wait(10000));
   QCOMPARE(int(calls), 1);
   QCOMPARE(read, QList<int>({2}));
   QVERIFY(!pageWord(max, 2).isEmpty());
   QVERIFY(pageWord(max, 1).isEmpty());

   // a page which has its words is left alone, as is one which is not there
   reader.addPage(max, 2);
   reader.addPage(max, count + 3);
   reader.addPage(max, -1);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(calls), 1);

   // two pages asked for one after the other are both read
   reader.addPage(max, 0);
   reader.addPage(max, 3);
   reader.addPage(max, 3);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(calls), 3);
   QCOMPARE(read, QList<int>({2, 0, 3}));

   /* its words dropped, the page is read again; and a stack then asked
      for as a whole is read as a whole */
   QVERIFY(!max->putPageOcr(3, OcrPage()));
   reader.addPage(max, 3);
   reader.addFile(max);
   QTRY_VERIFY(!reader.isBusy());
   QCOMPARE(int(calls), 3 + 1 + (count - 3));
   for (int i = 0; i < count; i++)
      QVERIFY2(!pageWord(max, i).isEmpty(), qPrintable(QString::number(i)));
}

void TestOcrSearch::testReaderByPath()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   int count = max->pagecount();
   QVERIFY(count >= 3);
   const QString path = max->pathname();
   delete max;

   OcrReader reader;
   QSemaphore started, go;
   reader.setWorkers(1);
   reader.setEngine([&](QImage &image, OcrPage &page) {
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy idle(&reader, &OcrReader::idle);

   // which File each page read was said to be in
   QList<QPair<File *, int>> read;
   connect(&reader, &OcrReader::pageRead, &reader, [&read](File *f, int page) {
      read << qMakePair(f, page);
   });

   // the desktop has no File for the stack at first, then gets one
   File *desktop = nullptr;
   int asked = 0;
   reader.setFinder([&](const QString &pathname) -> File * {
      asked++;
      return pathname == path ? desktop : nullptr;
   });

   // a stack which is not there is dropped, and the next one read
   reader.addPath(tmp.path() + "/missing.max");
   reader.addPath(path);
   QVERIFY(started.tryAcquire(1, 10000));
   QCOMPARE(reader.pending(), QStringList(path));
   QVERIFY(asked > 0);
   QVERIFY(reader._own);

   // the first page is read through the reader's own File
   go.release();
   QVERIFY(waitFor(started));
   QCOMPARE(int(read.size()), 0);

   /* the folder is opened, so the desktop has a File: the reader lets go
      of its own before anything more is written, and says what it reads */
   Filemax *shown = new Filemax(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(!shown->load());
   QCOMPARE(pageWord(shown, 0), pixelsWord(shown, 0));
   desktop = shown;
   go.release();
   QVERIFY(waitFor(started));
   QVERIFY(!reader._own);
   QCOMPARE(int(read.size()), 1);
   QCOMPARE(read[0].first, static_cast<File *>(shown));
   QCOMPARE(read[0].second, 1);
   QCOMPARE(pageWord(shown, 1), pixelsWord(shown, 1));

   /* the folder is refreshed, which gives the stack another File, not
      opened yet; that one is found by the stack's path */
   Filemax *fresh = new Filemax(tmp.path() + "/", "testfile.max", nullptr);
   delete shown;
   QVERIFY(!fresh->valid());
   desktop = fresh;
   go.release(100);
   QVERIFY(idle.wait(10000));
   QVERIFY(!reader._own);
   QCOMPARE(int(read.size()), count - 1);
   QCOMPARE(read.last().first, static_cast<File *>(fresh));
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(fresh, i), pixelsWord(fresh, i));
   delete fresh;
}


void TestOcrSearch::testReaderStackMoves()
{
   QTemporaryDir tmp;
   Filemax *max = openStack(testSrc, tmp);
   QVERIFY(max);
   int count = max->pagecount();
   const QString dir = tmp.path() + "/";
   const QString path = max->pathname();

   OcrReader reader;
   QSemaphore started, go;
   reader.setWorkers(1);
   reader.setEngine([&](QImage &image, OcrPage &page) {
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy idle(&reader, &OcrReader::idle);

   // a stack renamed through its File is followed
   reader.addFile(max);
   QVERIFY(started.tryAcquire(1, 10000));
   QString name = "renamed.max";
   QVERIFY(!max->rename(name, false));
   const QString renamed = max->pathname();
   QVERIFY(renamed != path);
   go.release();
   QVERIFY(waitFor(started));
   QCOMPARE(reader.pending(), QStringList(renamed));

   /* and one moved to another folder, where it has another File or none,
      is read where it has gone */
   delete max;
   QVERIFY(QDir(dir).mkdir("sub"));
   const QString moved = dir + "sub/moved.max";
   QVERIFY(QFile::rename(renamed, moved));
   reader.stackMoved(renamed, moved);
   QCOMPARE(reader.pending(), QStringList(moved));
   go.release(100);
   QVERIFY(idle.wait(10000));

   Filemax again(dir + "sub/", "moved.max", nullptr);
   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(&again, i), pixelsWord(&again, i));

   // one which goes altogether is dropped
   QVERIFY(QFile::remove(moved));
   reader.addPath(moved);
   QVERIFY(idle.count() == 2 || idle.wait(10000));
   QVERIFY(!reader.isBusy());
}


void TestOcrSearch::testReaderWorkers()
{
   QTemporaryDir tmp;
   QScopedPointer<Filemax> max(openStack(testSrc, tmp));
   QVERIFY(max);
   int count = max->pagecount();
   QVERIFY(count >= 4);

   // it reads a few pages at once unless told otherwise
   OcrReader reader;
   QCOMPARE(reader._workers, OcrReader::workers());

   QSemaphore started, go;
   QAtomicInt busy, most;
   reader.setWorkers(3);
   reader.setEngine([&](QImage &image, OcrPage &page) {
      int now = ++busy;
      int seen = most;

      while (now > seen && !most.testAndSetOrdered(seen, now))
         seen = most;
      started.release();
      go.acquire();
      busy--;
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy read(&reader, &OcrReader::pageRead);
   QSignalSpy idle(&reader, &OcrReader::idle);

   // three pages reach the engine and the fourth waits its turn
   reader.addFile(max.data());
   for (int i = 0; i < 3; i++)
      QVERIFY(waitFor(started));
   QTest::qWait(100);
   QCOMPARE(started.available(), 0);
   QCOMPARE(int(busy), 3);

   // as each is done another starts
   go.release();
   QVERIFY(waitFor(started));
   QTest::qWait(50);
   QCOMPARE(started.available(), 0);

   go.release(1000);
   QVERIFY(idle.wait(10000));
   QCOMPARE(int(most), 3);
   QCOMPARE(read.count(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(max.data(), i), pixelsWord(max.data(), i));

   // asking for none still reads a page at a time
   reader.setWorkers(0);
   QCOMPARE(reader._workers, 1);
}


void TestOcrSearch::testReaderRemembers()
{
   QTemporaryDir tmp;
   const QString dir = tmp.path() + "/";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "b.max"));
   const QStringList both({dir + "a.max", dir + "b.max"});
   const char *key = "ocr/pending";
   int count;

   // tests do not let a reader keep a note, so this one must ask
   QSettings().remove(key);
   OcrReader::allowRemembering(true);
   auto forbid = qScopeGuard([] { OcrReader::allowRemembering(false); });

   {
      Filemax a(dir, "a.max", nullptr), b(dir, "b.max", nullptr);
      QVERIFY(!a.load());
      QVERIFY(!b.load());
      count = a.pagecount();
      QVERIFY(count >= 3);

      // a reader which is not asked to keeps no note
      {
         OcrReader plain;
         QSemaphore go;
         plain.setEngine([&](QImage &image, OcrPage &page) {
            go.acquire();
            return fakeRead(image, page);
         });
         auto letGo = qScopeGuard([&go] { go.release(1000); });
         plain.addFile(&a);
         QVERIFY(plain.isBusy());
         QVERIFY(!QSettings().contains(key));
      }

      OcrReader reader;
      QSemaphore started, go;
      reader.setWorkers(1);
      reader.setRemembered(true);
      reader.setEngine([&](QImage &image, OcrPage &page) {
         started.release();
         go.acquire();
         return fakeRead(image, page);
      });
      auto letGo = qScopeGuard([&go] { go.release(1000); });
      QSignalSpy progress(&reader, &OcrReader::progress);

      reader.addFile(&a);
      reader.addFile(&b);
      QVERIFY(waitFor(started));
      QCOMPARE(QSettings().value(key).toStringList(), both);
      QVERIFY(progress.count() > 0);
      QCOMPARE(reader.stacksLeft(), 2);
      QCOMPARE(reader.pagesLeft(), count * 2);

      // the first page is read, and Paperman closes during the second
      go.release();
      QVERIFY(waitFor(started));
      QCOMPARE(reader.pagesLeft(), count * 2 - 1);
      QCOMPARE(QSettings().value(key).toStringList(), both);
   }
   QCOMPARE(QSettings().value(key).toStringList(), both);

   // the next time, the stacks are read from where they got to
   OcrReader reader;
   QAtomicInt calls;
   reader.setRemembered(true);
   reader.setEngine([&calls](QImage &image, OcrPage &page) {
      calls++;
      return fakeRead(image, page);
   });
   QSignalSpy idle(&reader, &OcrReader::idle);

   QVERIFY(!reader.isBusy());
   reader.restore();
   QVERIFY(reader.isBusy());
   QCOMPARE(reader.stacksLeft(), 2);
   QVERIFY(idle.wait(10000));
   QCOMPARE(int(calls), count * 2 - 1);
   QCOMPARE(reader.stacksLeft(), 0);
   QCOMPARE(reader.pagesLeft(), 0);

   Filemax a(dir, "a.max", nullptr), b(dir, "b.max", nullptr);
   QVERIFY(!a.load());
   QVERIFY(!b.load());
   for (int i = 0; i < count; i++) {
      QCOMPARE(pageWord(&a, i), pixelsWord(&a, i));
      QCOMPARE(pageWord(&b, i), pixelsWord(&b, i));
   }

   // nothing is left to carry on with
   QVERIFY(QSettings().value(key).toStringList().isEmpty());
   OcrReader after;
   after.setRemembered(true);
   after.restore();
   QVERIFY(!after.isBusy());

   // and a reader which may not keep a note carries on with nothing
   QSettings().setValue(key, both);
   OcrReader::allowRemembering(false);
   OcrReader barred;
   barred.setRemembered(true);
   barred.restore();
   QVERIFY(!barred.isBusy());
   QSettings().remove(key);
}


void TestOcrSearch::testReaderPauseStop()
{
   QTemporaryDir tmp;
   const QString dir = tmp.path() + "/";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "b.max"));
   Filemax a(dir, "a.max", nullptr), b(dir, "b.max", nullptr);
   QVERIFY(!a.load());
   QVERIFY(!b.load());
   int count = a.pagecount();
   QVERIFY(count >= 3);

   OcrReader reader;
   QSemaphore started, go;
   reader.setWorkers(1);
   reader.setEngine([&](QImage &image, OcrPage &page) {
      started.release();
      go.acquire();
      return fakeRead(image, page);
   });
   auto letGo = qScopeGuard([&go] { go.release(1000); });
   QSignalSpy idle(&reader, &OcrReader::idle);
   QSignalSpy progress(&reader, &OcrReader::progress);

   // what is waiting can be shown, with the stack being read first
   reader.addFile(&a);
   reader.addFile(&b);
   QVERIFY(waitFor(started));
   QList<OcrReader::Waiting> waiting = reader.waiting();
   QCOMPARE(int(waiting.size()), 2);
   QCOMPARE(waiting[0].path, a.pathname());
   QCOMPARE(waiting[0].pages, count);
   QCOMPARE(waiting[0].left, count);
   QCOMPARE(waiting[0].reading, 1);
   QCOMPARE(waiting[1].path, b.pathname());
   QCOMPARE(waiting[1].pages, count);
   QCOMPARE(waiting[1].left, count);
   QCOMPARE(waiting[1].reading, 0);

   // paused, the page being read is finished and kept, and no more start
   int before = progress.count();
   QVERIFY(!reader.isPaused());
   reader.setPaused(true);
   QVERIFY(reader.isPaused());
   QVERIFY(progress.count() > before);
   go.release();
   QTRY_COMPARE(pageWord(&a, 0), pixelsWord(&a, 0));
   QTest::qWait(100);
   QCOMPARE(started.available(), 0);
   QVERIFY(reader.isBusy());
   QCOMPARE(reader.stacksLeft(), 2);
   QCOMPARE(reader.pagesLeft(), count * 2 - 1);
   QCOMPARE(idle.count(), 0);

   // and it carries on when told to
   reader.setPaused(false);
   QVERIFY(waitFor(started));

   /* a stack can be dropped: the page of it being read is thrown away,
      and the next stack is started */
   reader.remove(a.pathname());
   QCOMPARE(reader.pending(), QStringList(b.pathname()));
   go.release();
   QVERIFY(waitFor(started));
   QCOMPARE(pageWord(&a, 1), QString());
   QCOMPARE(reader.waiting()[0].reading, 1);

   // stopping drops everything
   reader.stop();
   QVERIFY(reader.pending().isEmpty());
   QCOMPARE(reader.stacksLeft(), 0);
   QCOMPARE(reader.pagesLeft(), 0);
   QVERIFY(reader.waiting().isEmpty());
   go.release();
   QVERIFY(idle.wait(10000));
   QVERIFY(!reader.isBusy());
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(&b, i), QString());

   // after which a stack can be read as before
   reader.addFile(&a);
   go.release(1000);
   QVERIFY(idle.wait(10000));
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(&a, i), pixelsWord(&a, i));

   // stopping with nothing going on does nothing
   reader.stop();
   reader.remove(a.pathname());
   QVERIFY(!reader.isBusy());
}


/* A max file which notes the thread each page's picture is got on, and
   can hold a thread inside it. What it notes is kept outside it, since a
   thread may still be in getImage() while the file is being destroyed */
class WatchedMax : public Filemax
{
public:
   struct Seen
   {
      QMutex mutex;
      QList<QThread *> threads;     //!< the thread of each call
      QSemaphore entered;           //!< a call has begun
      QSemaphore go;                //!< let a held call carry on
      QAtomicInt hold;              //!< hold each call until 'go'
      QAtomicInt inside;            //!< how many calls are in progress
   };

   WatchedMax(const QString &dir, const QString &fname, Seen *seen)
      : Filemax(dir, fname, nullptr), _seen(seen)
   {
   }

   err_info *getImage(int pagenum, bool do_scale, QImage &image, QSize &size,
                      QSize &trueSize, int &bpp, bool blank) override
   {
      Seen *seen = _seen;

      {
         QMutexLocker locker(&seen->mutex);
         seen->threads << QThread::currentThread();
      }
      seen->inside++;
      seen->entered.release();
      if (seen->hold)
         seen->go.acquire();

      err_info *err = Filemax::getImage(pagenum, do_scale, image, size,
                                        trueSize, bpp, blank);

      seen->inside--;
      return err;
   }

private:
   Seen *_seen;
};


void TestOcrSearch::testReaderOffThread()
{
   QTemporaryDir tmp;
   const QString dir = tmp.path() + "/";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "testfile.max"));

   WatchedMax::Seen seen;
   WatchedMax *max = new WatchedMax(dir, "testfile.max", &seen);
   QVERIFY(!max->load());
   int count = max->pagecount();
   QVERIFY(count >= 3);

   /* each page's picture is got on the thread which reads the page, not
      on this one, which draws the display */
   {
      OcrReader reader;
      QList<QThread *> engines;
      QMutex mutex;

      reader.setWorkers(2);
      reader.setEngine([&](QImage &image, OcrPage &page) {
         QMutexLocker locker(&mutex);

         engines << QThread::currentThread();
         return fakeRead(image, page);
      });
      QSignalSpy idle(&reader, &OcrReader::idle);

      reader.addFile(max);
      QVERIFY(idle.wait(10000));
      QCOMPARE(int(seen.threads.size()), count);
      for (QThread *thread : seen.threads)
         QVERIFY(thread != QThread::currentThread());
      QCOMPARE(int(engines.size()), count);
      for (int i = 0; i < count; i++)
         QCOMPARE(pageWord(max, i), pixelsWord(max, i));
   }

   /* The File can go while a thread is in it, as when its folder is
      refreshed: destroying it waits for that thread, and the stack is
      read all the same, from the file itself */
   for (int i = 0; i < count; i++)
      QVERIFY(!max->putPageOcr(i, OcrPage()));
   {
      QMutexLocker locker(&seen.mutex);
      seen.threads.clear();
   }
   while (seen.entered.tryAcquire())
      ;

   OcrReader reader;
   reader.setWorkers(1);
   reader.setEngine(fakeRead);
   QSignalSpy idle(&reader, &OcrReader::idle);

   seen.hold = 1;
   reader.addFile(max);
   QVERIFY(seen.entered.tryAcquire(1, 10000));
   QCOMPARE(int(seen.inside), 1);

   // something else lets the thread carry on, a little later
   QElapsedTimer timer;
   std::thread release([&seen] {
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      seen.hold = 0;
      seen.go.release(100);
   });

   timer.start();
   delete max;
   QVERIFY2(timer.elapsed() >= 250,
            qPrintable(QString("destroyed after %1ms").arg(timer.elapsed())));
   QCOMPARE(int(seen.inside), 0);
   release.join();

   QVERIFY(idle.wait(10000));
   QVERIFY(!reader.isBusy());

   Filemax again(dir, "testfile.max", nullptr);
   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(pageWord(&again, i), pixelsWord(&again, i));
}


void TestOcrSearch::testMatchQuery()
{
   QCOMPARE(SearchIndex::matchQuery(""), QString());
   QCOMPARE(SearchIndex::matchQuery("  "), QString());
   QCOMPARE(SearchIndex::matchQuery("tax"), QString("\"tax\"*"));
   QCOMPARE(SearchIndex::matchQuery(" rates  notice "),
            QString("\"rates\" \"notice\"*"));
   QCOMPARE(SearchIndex::matchQuery("say \"hi\""),
            QString("\"say\" \"\"\"hi\"\"\"*"));

   // text which is query syntax is searched for, not obeyed
   QTemporaryDir tmp;
   SearchIndex index;
   QVERIFY(!index.init(tmp.path()));
   QVERIFY(!index.addPage(tmp.path() + "/a.max", "a.max", 0,
                          "it can't be a-b OR NEAR(x)"));
   for (const char *text : {"can't", "a-b", "OR", "NEAR(x)", "\"", "*", "^"}) {
      QList<SearchResult> results;
      err_info *err = index.search(SearchIndex::matchQuery(text), results);
      QVERIFY2(!err, err ? err->errstr : text);
   }
   QList<SearchResult> results;
   QVERIFY(!index.search(SearchIndex::matchQuery("can"), results));
   QCOMPARE(results.size(), 1);
}


// what OCR read from a page, as a line of text
static OcrPage pageSaying(const QString &text)
{
   OcrPage ocr;
   int i = 0;

   ocr.size = QSize(100, 100);
   for (const QString &word : text.split(' '))
      ocr.words << OcrWord{QRect(i * 10, 0, 8, 8), word, 90, 0, 0}, i++;
   return ocr;
}


static QStringList found(SearchIndex &index, const QString &text,
                         const QString &under = QString())
{
   QList<SearchResult> results;
   QStringList out;

   if (index.search(SearchIndex::matchQuery(text), results, 100, under))
      return QStringList("error");
   for (const SearchResult &res : results)
      out << QString("%1:%2").arg(res.filename).arg(res.pagenum);
   out.sort();
   return out;
}


void TestOcrSearch::testIndexSync()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   QVERIFY(QDir(dir).mkdir("sub"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "sub/b.max"));

   // the trash is left out, on any system
   QVERIFY(QDir(dir).mkdir(".maxview-trash"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max",
                       dir + ".maxview-trash/c.max"));
   {
      Filemax a(dir, "a.max", nullptr);
      QVERIFY(!a.load());
      QVERIFY(!a.putPageOcr(0, pageSaying("invoice for apples")));
      Filemax b(dir + "sub/", "b.max", nullptr);
      QVERIFY(!b.load());
      QVERIFY(!b.putPageOcr(2, pageSaying("banana invoice")));
      Filemax c(dir + ".maxview-trash/", "c.max", nullptr);
      QVERIFY(!c.load());
      QVERIFY(!c.putPageOcr(0, pageSaying("invoice in the trash")));
   }

   SearchIndex index;
   QVERIFY(!index.init(dir));
   int calls = 0;
   QVERIFY(!index.sync(dir, [&calls](int done, int total) {
      calls++;
      return done <= total;
   }));
   QCOMPARE(calls, 2);
   QCOMPARE(found(index, "invoice"), QStringList({"a.max:0", "b.max:2"}));
   QCOMPARE(found(index, "invoice", dir + "sub"), QStringList({"b.max:2"}));
   QCOMPARE(found(index, "appl"), QStringList({"a.max:0"}));

   // a stack whose text changes is indexed again
   {
      Filemax a(dir, "a.max", nullptr);
      QVERIFY(!a.load());
      QVERIFY(!a.putPageOcr(0, pageSaying("pears")));
   }
   QFile file(dir + "a.max");
   QVERIFY(file.open(QIODevice::ReadWrite));
   QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(10),
                            QFileDevice::FileModificationTime));
   file.close();
   QVERIFY(!index.sync(dir));
   QCOMPARE(found(index, "apples"), QStringList());
   QCOMPARE(found(index, "pears"), QStringList({"a.max:0"}));

   // one which goes is dropped, and the index survives being reopened
   QVERIFY(QFile::remove(dir + "sub/b.max"));
   index.close();
   SearchIndex again;
   QVERIFY(!again.init(dir));
   QVERIFY(!again.sync(dir));
   QCOMPARE(found(again, "invoice"), QStringList());
   QCOMPARE(found(again, "pears"), QStringList({"a.max:0"}));
}


//! the names of the stacks found by their facts, in the order found
static QStringList foundFacts(SearchIndex &index, const FactsQuery &query,
                              int max = 100)
{
   QList<FactsResult> results;
   QStringList out;

   if (index.findFacts(query, results, max))
      return QStringList("error");
   for (const FactsResult &res : results)
      out << QFileInfo(res.filepath).fileName();
   return out;
}

/* Keep facts in a stack, as a change made since it was indexed */
static void keepFacts(const QString &dir, const QString &fname,
                      const Docfacts &facts, int ageSecs = 0)
{
   {
      std::unique_ptr<File> f(File::createFile(dir, fname, nullptr,
                                               File::typeFromName(fname)));
      QVERIFY(!f->load());
      QVERIFY(!Docfacts::write(f.get(), facts));
   }
   QFile file(dir + fname);
   QVERIFY(file.open(QIODevice::ReadWrite));
   QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(ageSecs),
                            QFileDevice::FileModificationTime));
}

void TestOcrSearch::testIndexFacts()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   QVERIFY(QDir(dir).mkdir("sub"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "bill.max"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "sub/bank.max"));
   QVERIFY(QFile::copy(testSrc + "/testpdf.pdf", dir + "roof.pdf"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "plain.max"));

   Docfacts bill, bank, roof, letter;

   bill.type = "bill";
   bill.from = "Northern Power";
   bill.date = "2026-03-03";
   bill.period = "Feb 2026";
   bill.amount = "184.20";
   bill.currency = "NZD";
   bill.summary = "Electricity bill for February 2026";
   keepFacts(dir, "bill.max", bill);

   bank.type = "bank statement";
   bank.from = "Kiwi Bank";
   bank.date = "2025-07";
   bank.period = "2025-26";
   keepFacts(dir + "sub/", "bank.max", bank);

   // a PDF's are found too, and nothing typed is taken as a pattern
   roof.type = "invoice";
   roof.from = "Roof_Fix 100% Ltd";
   roof.date = "2025";
   roof.amount = "2300.00";
   roof.currency = "NZD";
   roof.summary = "Roof repairs";
   keepFacts(dir, "roof.pdf", roof);

   SearchIndex index;
   QVERIFY(!index.init(dir));
   QVERIFY(!index.sync(dir));

   // each stack's are a copy of those in its file
   Docfacts facts;
   QVERIFY(!index.getFacts(dir + "bill.max", facts));
   QCOMPARE(facts, bill);
   QVERIFY(!index.getFacts(dir + "roof.pdf", facts));
   QCOMPARE(facts, roof);
   QVERIFY(!index.getFacts(dir + "plain.max", facts));
   QVERIFY(facts.isEmpty());
   QVERIFY(!index.getFacts(dir + "missing.max", facts));
   QVERIFY(facts.isEmpty());

   // with nothing asked for, every stack which has facts, the latest first
   FactsQuery all;
   QCOMPARE(foundFacts(index, all),
            QStringList({"bill.max", "bank.max", "roof.pdf"}));
   QCOMPARE(foundFacts(index, all, 1), QStringList({"bill.max"}));

   QList<FactsResult> results;
   QVERIFY(!index.findFacts(all, results));
   QCOMPARE(int(results.size()), 3);
   QCOMPARE(results[0].filepath, dir + "bill.max");
   QCOMPARE(results[0].facts, bill);
   QCOMPARE(results[1].facts, bank);

   FactsQuery q;
   q.type = "BILL";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q.type = "statement";    // the whole type, not part of it
   QCOMPARE(foundFacts(index, q), QStringList());

   q = FactsQuery();
   q.from = "power";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q.from = "100%";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));
   q.from = "roof_fix";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));
   q.from = "r_of";
   QCOMPARE(foundFacts(index, q), QStringList());
   q.from = "%";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));

   // a year takes in every date within it
   q = FactsQuery();
   q.dateFrom = "2025";
   q.dateTo = "2025";
   QCOMPARE(foundFacts(index, q), QStringList({"bank.max", "roof.pdf"}));
   q.dateFrom = "2025-07";
   q.dateTo = "2026-03-02";
   QCOMPARE(foundFacts(index, q), QStringList({"bank.max"}));
   q = FactsQuery();
   q.dateFrom = "2026-03-03";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q = FactsQuery();
   q.dateTo = "2025-06";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));

   // amounts are numbers, and a stack with none is left out
   q = FactsQuery();
   q.minAmount = "200";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));
   q = FactsQuery();
   q.maxAmount = "200";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q.minAmount = "184.2";
   q.currency = "nzd";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q.currency = "AUD";
   QCOMPARE(foundFacts(index, q), QStringList());

   // words can be in any of the facts which say what the document is
   q = FactsQuery();
   q.text = "repairs roof";
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));
   q.text = "feb power";
   QCOMPARE(foundFacts(index, q), QStringList({"bill.max"}));
   q.text = "feb roof";
   QCOMPARE(foundFacts(index, q), QStringList());

   q = FactsQuery();
   q.underDir = dir + "sub";
   QCOMPARE(foundFacts(index, q), QStringList({"bank.max"}));

   // everything asked for must match
   q = FactsQuery();
   q.type = "invoice";
   q.from = "roof";
   q.dateFrom = "2025";
   q.dateTo = "2025";
   q.minAmount = "1000";
   q.underDir = dir;
   QCOMPARE(foundFacts(index, q), QStringList({"roof.pdf"}));
   q.dateFrom = "2026";
   q.dateTo = "2026";
   QCOMPARE(foundFacts(index, q), QStringList());

   // a stack which gets facts is found, after those which have a date
   letter.type = "letter";
   keepFacts(dir, "plain.max", letter, 10);
   QVERIFY(!index.sync(dir));
   QCOMPARE(foundFacts(index, all),
            QStringList({"bill.max", "bank.max", "roof.pdf", "plain.max"}));

   // facts which change are copied again, and those removed are dropped
   bill.amount = "190.00";
   keepFacts(dir, "bill.max", bill, 20);
   keepFacts(dir, "roof.pdf", Docfacts(), 20);
   QVERIFY(!index.syncStack(dir + "bill.max"));
   QVERIFY(!index.syncStack(dir + "roof.pdf"));
   QVERIFY(!index.getFacts(dir + "bill.max", facts));
   QCOMPARE(facts.amount, QString("190.00"));
   QCOMPARE(foundFacts(index, all),
            QStringList({"bill.max", "bank.max", "plain.max"}));

   // a stack which goes takes its facts, and the index can be reopened
   QVERIFY(QFile::remove(dir + "sub/bank.max"));
   index.close();
   SearchIndex again;
   QVERIFY(!again.init(dir));
   QVERIFY(!again.sync(dir));
   QCOMPARE(foundFacts(again, all), QStringList({"bill.max", "plain.max"}));

   // nothing is found in an index which is not open
   again.close();
   QVERIFY(again.findFacts(all, results));
   QVERIFY(again.getFacts(dir + "bill.max", facts));
}


/* Give a stack's first page some words, as a change made since it was
   indexed */
static void say(const QString &dir, const QString &fname, const QString &text,
                int ageSecs = 0)
{
   {
      Filemax max(dir, fname, nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.putPageOcr(0, pageSaying(text)));
   }
   QFile file(dir + fname);
   QVERIFY(file.open(QIODevice::ReadWrite));
   QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(ageSecs),
                            QFileDevice::FileModificationTime));
}


void TestOcrSearch::testIndexElsewhere()
{
   QTemporaryDir tmp, local;
   QString dir = tmp.path() + "/";
   QString indexPath = local.path() + "/index.db";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "b.max"));
   say(dir, "a.max", "invoice for apples");

   // the index is kept where asked, not with the stacks
   SearchIndex writer;
   QVERIFY(!writer.init(dir, indexPath));
   QVERIFY(!writer.sync(dir));
   QVERIFY(QFile::exists(indexPath));
   QVERIFY(!QFile::exists(dir + ".paperindex"));

   // another connection searches it, which with a write-ahead log need
   // not wait for the first to finish writing
   SearchIndex reader;
   QVERIFY(!reader.init(dir, indexPath));
   QCOMPARE(found(reader, "invoice"), QStringList({"a.max:0"}));
   {
      QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "rawindex");
      db.setDatabaseName(indexPath);
      QVERIFY(db.open());
      QSqlQuery query(db);
      QVERIFY(query.exec("PRAGMA journal_mode") && query.next());
      QCOMPARE(query.value(0).toString(), QString("wal"));
   }
   QSqlDatabase::removeDatabase("rawindex");

   // one stack is brought up to date, leaving the rest as they are
   say(dir, "a.max", "pears", 10);
   say(dir, "b.max", "banana", 10);
   QVERIFY(!writer.syncStack(dir + "a.max"));
   QCOMPARE(found(reader, "pears"), QStringList({"a.max:0"}));
   QCOMPARE(found(reader, "invoice"), QStringList());
   QCOMPARE(found(reader, "banana"), QStringList());

   // one which is unchanged is not read again; one which goes is dropped
   QVERIFY(!writer.syncStack(dir + "a.max"));
   QVERIFY(QFile::remove(dir + "a.max"));
   QVERIFY(!writer.syncStack(dir + "a.max"));
   QCOMPARE(found(reader, "pears"), QStringList());
   QVERIFY(!writer.syncStack(dir + "b.max"));
   QCOMPARE(found(reader, "banana"), QStringList({"b.max:0"}));
}


/* the stacks a RepoIndex finds, as path:page, in order of path */
static QStringList hitsOf(RepoIndex &index, const QString &text,
                          const QString &underDir = QString())
{
   QList<RepoIndex::Hit> hits;
   QString error;
   QStringList out;

   if (!index.search(text, underDir, 100, hits, &error))
      return {"error: " + error};
   for (const RepoIndex::Hit &hit : hits)
      out << QString("%1:%2").arg(hit.path).arg(hit.page);
   out.sort();
   return out;
}


void TestOcrSearch::testSearchPages()
{
   QTemporaryDir tmp, local;
   QString repo = tmp.path() + "/";
   QStringList names {"old.max", "new.max", "other.max"};

   for (const QString &name : names)
      QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + name));
   say(repo, "old.max", "invoice for apples");
   say(repo, "new.max", "invoice for galvanised buckets");
   say(repo, "other.max", "apples and pears");
   {
      QFile old(repo + "old.max");

      QVERIFY(old.open(QIODevice::ReadWrite));
      QVERIFY(old.setFileTime(QDateTime(QDate(2009, 5, 17), QTime(23, 30)),
                              QFileDevice::FileModificationTime));
   }

   RepoIndex index(tmp.path(), local.path() + "/index.db");
   QSignalSpy synced(&index, &RepoIndex::synced);
   index.setRescanInterval(0);
   QVERIFY(index.start());
   QVERIFY(synced.wait(10000));

   RepoIndex::Query query;
   RepoIndex::Found found;
   auto look = [&](const QStringList &words) {
      QStringList stacks;

      query.words = words;
      found = index.searchPages(query);
      for (const RepoIndex::Found::Stack &stack : found.stacks)
         stacks << stack.path;
      stacks.sort();
      return stacks;
   };

   // every word on a page
   QCOMPARE(look({"invoice", "apples"}), QStringList("old.max"));
   QVERIFY(!found.some && !found.more && found.error.isEmpty());
   QCOMPARE(look({"invoice"}), QStringList({"new.max", "old.max"}));

   // the last day counts in full
   query.to = QDate(2009, 5, 17);
   QCOMPARE(look({"invoice"}), QStringList("old.max"));
   query.from = QDate(2009, 5, 18);
   query.to = QDate();
   QCOMPARE(look({"invoice"}), QStringList("new.max"));
   query.from = QDate();

   // or some of them, if no page has them all
   QCOMPARE(look({"pears", "buckets"}), QStringList({"new.max", "other.max"}));
   QVERIFY(found.some);

   // a long word can be two letters out, and a short one only one
   QCOMPARE(look({"ga1vamzcd"}), QStringList());
   QCOMPARE(look({"galvamsed"}), QStringList("new.max"));
   QCOMPARE(found.likes.size(), 1);
   QVERIFY(!found.some);
   QCOMPARE(look({"appies"}), QStringList({"old.max", "other.max"}));
   QCOMPARE(look({"pearz"}), QStringList("other.max"));

   // nothing typed is taken for the index's own way of asking
   QCOMPARE(look({"\"", "OR", "NOT*"}), QStringList());
   QVERIFY2(found.error.isEmpty(), qPrintable(found.error));
   QCOMPARE(look({"", " "}), QStringList());

   // only so many are given, and it says that there are more
   query.maxHits = 1;
   QCOMPARE(look({"invoice"}).size(), 1);
   QVERIFY(found.more);
}


void TestOcrSearch::testRepoIndex()
{
   QTemporaryDir tmp, local;
   QString repo = tmp.path() + "/";
   QVERIFY(QDir(repo).mkpath("sub"));
   QVERIFY(QDir(repo).mkpath(".maxview-trash"));
   for (const char *name : {"a.max", "sub/b.max", ".maxview-trash/c.max"})
      QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + name));
   say(repo, "a.max", "invoice for apples");
   say(repo + "sub/", "b.max", "banana invoice");
   say(repo + ".maxview-trash/", "c.max", "invoice in the trash");

   RepoIndex index(tmp.path(), local.path() + "/index.db");
   QSignalSpy synced(&index, &RepoIndex::synced);
   index.setRescanInterval(0);
   QString error;
   QVERIFY2(index.start(&error), qPrintable(error));
   QVERIFY(synced.wait(10000));

   RepoIndex::Status st = index.status();
   QVERIFY(st.ready);
   QVERIFY(!st.syncing);
   QCOMPARE(st.total, 2);

   // the trash is left out, and a search can be limited to a folder
   QCOMPARE(hitsOf(index, "invoice"), QStringList({"a.max:0", "sub/b.max:0"}));
   QCOMPARE(hitsOf(index, "invoice", "sub"), QStringList({"sub/b.max:0"}));
   QCOMPARE(hitsOf(index, "appl"), QStringList({"a.max:0"}));
   QCOMPARE(hitsOf(index, "  "), QStringList());

   QList<RepoIndex::Hit> hits;
   QVERIFY(index.search("apples", QString(), 10, hits));
   QCOMPARE(hits.size(), 1);
   QVERIFY(hits[0].snippet.contains("<b>apples</b>"));

   // a stack which changes is indexed again without waiting for a look
   // through the whole repository, and one which goes is dropped
   say(repo, "a.max", "pears", 10);
   index.stackChanged("a.max");
   QTRY_COMPARE(hitsOf(index, "pears"), QStringList({"a.max:0"}));
   QCOMPARE(hitsOf(index, "apples"), QStringList());
   QVERIFY(QFile::remove(repo + "sub/b.max"));
   index.stackChanged("sub/b.max");
   QTRY_COMPARE(hitsOf(index, "banana"), QStringList());
   QCOMPARE(synced.size(), 1);

   // what is indexed is kept
   index.stop();
   RepoIndex again(tmp.path(), local.path() + "/index.db");
   QVERIFY(again.start());
   QCOMPARE(hitsOf(again, "pears"), QStringList({"a.max:0"}));
}


void TestOcrSearch::testRepoIndexShared()
{
   QTemporaryDir tmp, local;
   QString repo = tmp.path() + "/", path = local.path() + "/index.db";

   QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + "a.max"));
   say(repo, "a.max", "apples");
   {
      SearchIndex empty;
      QVERIFY(!empty.init(tmp.path(), path));
      QVERIFY(!empty.isComplete());

      RepoIndex index(tmp.path(), path);
      QSignalSpy synced(&index, &RepoIndex::synced);

      QVERIFY(index.start());
      QVERIFY(synced.wait(10000));
      QVERIFY(index.isComplete());
   }
   QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + "b.max"));
   say(repo, "b.max", "bananas");

   RepoIndex first(tmp.path(), path), second(tmp.path(), path);
   QSignalSpy first_synced(&first, &RepoIndex::synced);
   QSignalSpy second_synced(&second, &RepoIndex::synced);

   first.setRescanInterval(0);
   second.setRescanInterval(0);
   {
      // hold up the first, by being in the middle of writing to the index
      QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "hold");
      db.setDatabaseName(path);
      QVERIFY(db.open());
      QSqlQuery hold(db);
      QVERIFY(hold.exec("BEGIN IMMEDIATE"));

      // it has the lock once it has looked at the first stack
      QVERIFY(first.start());
      QTRY_VERIFY(first.status().total);

      /* the second can start all the same, but leaves the work to the
         first. It can search what is there */
      QVERIFY(second.start());
      QTRY_VERIFY(!second.status().syncing);
      QVERIFY(second.status().elsewhere);
      QVERIFY(!second.status().ready);
      QVERIFY(second.isComplete());
      QVERIFY(first.status().syncing);
      QCOMPARE(hitsOf(second, "apples"), QStringList({"a.max:0"}));
      QVERIFY(hold.exec("COMMIT"));
   }
   QSqlDatabase::removeDatabase("hold");

   // it finds what the first puts there too
   QVERIFY(first_synced.wait(20000));
   QCOMPARE(hitsOf(second, "bananas"), QStringList({"b.max:0"}));
   QCOMPARE(second_synced.size(), 0);

   // and then it can look through them for itself
   second.refresh(60000);
   QVERIFY(second_synced.wait(20000));
   QVERIFY(!second.status().elsewhere);
   QVERIFY(second.status().ready);

   // though not again so soon, unless that is asked for
   second.refresh(60000);
   QVERIFY(!second.status().syncing);
   second.refresh(0);
   QVERIFY(second_synced.wait(20000));
}


/* Give a stack an annotation: by default the OCR one, as the OCR button
   did before pages kept their own words */
static void annotate(const QString &dir, const QString &fname,
                     const QString &text,
                     File::e_annot type = File::Annot_ocr)
{
   Filemax max(dir, fname, nullptr);
   QHash<int, QString> updates;

   QVERIFY(!max.load());
   updates[type] = text;
   QVERIFY(!max.putAnnot(updates));
   QVERIFY(!max.flush());
}


void TestOcrSearch::testIndexOcrAnnotation()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   for (const char *name : {"a.max", "b.max", "c.max"})
      QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + name));

   // only an annotation: found on the first page
   annotate(dir, "a.max", "quarterly water bill");

   // an annotation and a page with its own words: each found where it is
   annotate(dir, "b.max", "receipt");
   {
      Filemax b(dir, "b.max", nullptr);
      QVERIFY(!b.load());
      QVERIFY(!b.putPageOcr(2, pageSaying("banana")));
   }

   // the annotation says what the first page says: found once
   annotate(dir, "c.max", "apple pie");
   {
      Filemax c(dir, "c.max", nullptr);
      QVERIFY(!c.load());
      QVERIFY(!c.putPageOcr(0, pageSaying("apple pie")));
   }

   SearchIndex index;
   QVERIFY(!index.init(dir));
   QVERIFY(!index.sync(dir));
   QCOMPARE(found(index, "water"), QStringList({"a.max:0"}));
   QCOMPARE(found(index, "receipt"), QStringList({"b.max:0"}));
   QCOMPARE(found(index, "banana"), QStringList({"b.max:2"}));
   QCOMPARE(found(index, "apple"), QStringList({"c.max:0"}));
}


void TestOcrSearch::testIndexDetails()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   for (const char *name : {"a.max", "b.max"})
      QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + name));

   // each of the details is found, on the first page
   annotate(dir, "a.max", "Council rates", File::Annot_title);
   annotate(dir, "a.max", "Waimakariri", File::Annot_author);
   annotate(dir, "a.max", "property", File::Annot_keywords);
   annotate(dir, "a.max", "paid by direct debit", File::Annot_notes);

   // notes which say what the page says are found once
   annotate(dir, "b.max", "plum jam", File::Annot_notes);
   {
      Filemax b(dir, "b.max", nullptr);
      QVERIFY(!b.load());
      QVERIFY(!b.putPageOcr(0, pageSaying("plum jam")));
   }

   SearchIndex index;
   QVERIFY(!index.init(dir));
   QVERIFY(!index.sync(dir));
   QCOMPARE(found(index, "council"), QStringList({"a.max:0"}));
   QCOMPARE(found(index, "waimakariri"), QStringList({"a.max:0"}));
   QCOMPARE(found(index, "property"), QStringList({"a.max:0"}));
   QCOMPARE(found(index, "direct debit"), QStringList({"a.max:0"}));
   QCOMPARE(found(index, "plum"), QStringList({"b.max:0"}));

   // a change to the notes is found once the stack is synced again
   annotate(dir, "b.max", "apricot", File::Annot_notes);
   QVERIFY(!index.syncStack(dir + "b.max"));
   QCOMPARE(found(index, "apricot"), QStringList({"b.max:0"}));
}


/* Run SQL on an index directly, as another program might */
static void execIndex(const QString &dir, const QStringList &sqls)
{
   {
      QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "rawindex");
      db.setDatabaseName(dir + ".paperindex");
      QVERIFY(db.open());
      QSqlQuery query(db);
      for (const QString &sql : sqls)
         QVERIFY2(query.exec(sql), qPrintable(sql));
   }
   QSqlDatabase::removeDatabase("rawindex");
}


void TestOcrSearch::testIndexVersion()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
   annotate(dir, "a.max", "quarterly water bill");

   {
      SearchIndex index;
      QVERIFY(!index.init(dir));
      QVERIFY(!index.sync(dir));
      QCOMPARE(found(index, "water"), QStringList({"a.max:0"}));
   }

   // an index of this version is not built again: what it lacks stays
   // lacking until the stack changes
   execIndex(dir, {"DELETE FROM ocr_index"});
   {
      SearchIndex index;
      QVERIFY(!index.init(dir));
      QVERIFY(!index.sync(dir));
      QCOMPARE(found(index, "water"), QStringList());
   }

   // but one built by an older version, without the annotation, is built
   // again, though the stack has not changed
   execIndex(dir, {"PRAGMA user_version = 0"});
   {
      SearchIndex index;
      QVERIFY(!index.init(dir));
      QVERIFY(!index.sync(dir));
      QCOMPARE(found(index, "water"), QStringList({"a.max:0"}));
   }
}


/* A repository to read: two stacks, one in a folder, and two which are
   not to be read, one in the trash and one hidden */
static QString makeRepo(QTemporaryDir &tmp)
{
   QString repo = tmp.path() + "/repo";

   for (const char *dir : {"sub", ".maxview-trash"})
      if (!QDir().mkpath(repo + "/" + dir))
         return QString();
   for (const char *name : {"a.max", "sub/b.max", ".maxview-trash/c.max",
                            "sub/.hidden.max"})
      if (!QFile::copy(Test::testSrc + "/testfile.max",
                       repo + "/" + name))
         return QString();
   return repo;
}


/* The words on each page of a stack, or "-" for a page with none */
static QStringList wordsOf(const QString &path)
{
   QFileInfo fi(path);
   Filemax max(fi.absolutePath() + "/", fi.fileName(), nullptr);
   QStringList out;

   if (max.load())
      return QStringList("error");
   for (int i = 0; i < max.pagecount(); i++)
      {
      OcrPage page;

      max.getPageOcr(i, page);
      out << (page.isEmpty() ? QString("-") : page.text());
      }
   return out;
}


/* An engine which says which call it is, without tesseract */
struct CountingEngine
   {
   std::shared_ptr<std::atomic<int>> calls
         = std::make_shared<std::atomic<int>>(0);
   bool blank = false;

   RepoReader::Engine engine() const
      {
      auto c = calls;
      bool b = blank;

      return [c, b](QImage &, OcrPage &page)
         {
         int n = ++*c;

         if (!b)
            page = pageSaying(QString("read%1").arg(n));
         return QString();
         };
      }
   };


/* Stand in for tesseract with a script which goes on for ever on any page
   unless it is told to read it as one block, and perhaps even then */
void TestOcrSearch::testTesseractStuck()
{
#ifdef Q_OS_WIN
   QSKIP("needs a shell script");
#endif
   QCOMPARE(Ocrtess::resolutionFor(QSize(2550, 3300)), 300);
   QCOMPARE(Ocrtess::resolutionFor(QSize(3300, 2550)), 300);
   QCOMPARE(Ocrtess::resolutionFor(QSize(100, 200)), 70);
   QCOMPARE(Ocrtess::resolutionFor(QSize(20000, 100)), 600);

   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QFile script(tmp.path() + "/tesseract");
   QVERIFY(script.open(QIODevice::WriteOnly));
   script.write("#!/bin/sh\n"
                "dir=$(dirname \"$0\")\n"
                "echo \"$@\" >>\"$dir/log\"\n"
                "case \"$*\" in\n"
                "*psm*) [ -f \"$dir/worse\" ] && exec sleep 60\n"
                "  printf 'level\\tpage_num\\tblock_num\\tpar_num\\t"
                "line_num\\tword_num\\tleft\\ttop\\twidth\\theight\\t"
                "conf\\ttext\\n5\\t1\\t1\\t1\\t1\\t1\\t10\\t20\\t"
                "30\\t40\\t95\\tsimple\\n' >\"$2.tsv\";;\n"
                "*) exec sleep 60;;\n"
                "esac\n");
   script.close();
   QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner
                                 | QFile::ExeOwner));

   const QByteArray path = qgetenv("PATH");
   auto restore = qScopeGuard([path] { qputenv("PATH", path); });
   qputenv("PATH", QFile::encodeName(tmp.path()) + ":" + path);

   QImage image(1700, 2200, QImage::Format_Grayscale8);
   image.fill(Qt::white);

   Ocrtess tesseract;
   OcrPage page;
   QElapsedTimer timer;

   tesseract.setBackground(true);
   tesseract.setLimit(300);
   timer.start();
   err_info *err = tesseract.imageToPage(image, page);
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(page.text(), QString("simple"));

   // it was told the resolution both times
   QFile log(tmp.path() + "/log");
   QVERIFY(log.open(QIODevice::ReadOnly));
   QStringList lines = QString::fromUtf8(log.readAll())
                          .split('\n', Qt::SkipEmptyParts);
   QCOMPARE(lines.size(), 2);
   for (const QString &line : lines)
      QVERIFY2(line.contains("--dpi 200"), qPrintable(line));

   // one which cannot be read at all is taken as blank, without an error
   QFile worse(tmp.path() + "/worse");
   QVERIFY(worse.open(QIODevice::WriteOnly));
   worse.close();
   err = tesseract.imageToPage(image, page);
   QVERIFY2(!err, err ? err->errstr : "");
   QVERIFY(page.isEmpty());
   QVERIFY(timer.elapsed() < 30000);
}


static bool runReader(RepoReader &reader)
{
   QSignalSpy idle(&reader, &RepoReader::idle);
   QString error;

   if (!reader.start(&error))
      {
      qWarning() << error;
      return false;
      }
   for (int i = 0; i < 200 && !(idle.count() && reader.isIdle()); i++)
      idle.wait(50);
   return reader.isIdle();
}


void TestOcrSearch::testRepoReaderReads()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString repo = makeRepo(tmp);
   QVERIFY(!repo.isEmpty());
   const int pages = wordsOf(repo + "/a.max").size();
   QVERIFY(pages > 1);

#ifndef Q_OS_WIN
   QVERIFY(QFile::setPermissions(repo + "/a.max", QFile::ReadOwner
                                 | QFile::WriteOwner | QFile::ReadGroup));
#endif
   QFile::Permissions perms = QFile::permissions(repo + "/a.max");

   // one which was scanned long ago
   const QDateTime scanned(QDate(2009, 5, 17), QTime(10, 20, 30));
   {
      QFile file(repo + "/a.max");

      QVERIFY(file.open(QIODevice::ReadWrite));
      QVERIFY(file.setFileTime(scanned, QFileDevice::FileModificationTime));
   }

   CountingEngine counting;
   RepoReader reader(repo, tmp.path() + "/read.db", 2);
   reader.setEngine(counting.engine());
   reader.setRescanInterval(0);
   QSignalSpy read(&reader, &RepoReader::stackRead);
   QVERIFY(runReader(reader));

   // every page of the two stacks in the repository is read
   QCOMPARE(*counting.calls, 2 * pages);
   QCOMPARE(read.count(), 2);
   for (const char *name : {"a.max", "sub/b.max"})
      {
      QStringList words = wordsOf(repo + "/" + name);

      QCOMPARE(words.size(), pages);
      QVERIFY2(!words.contains("-"), qPrintable(words.join(", ")));
      QVERIFY(words.first().startsWith("read"));
      }

   // the trash and hidden stacks are left alone
   QVERIFY(!wordsOf(repo + "/.maxview-trash/c.max").contains("read1"));
   QCOMPARE(wordsOf(repo + "/.maxview-trash/c.max"),
            QStringList(QVector<QString>(pages, "-").toList()));
   QCOMPARE(wordsOf(repo + "/sub/.hidden.max"),
            QStringList(QVector<QString>(pages, "-").toList()));

   // nothing is left behind, and the stack keeps its permissions and date
   QDirIterator it(repo, QStringList() << "*.reading",
                   QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
   QVERIFY2(!it.hasNext(), qPrintable(it.hasNext() ? it.next() : ""));
   QCOMPARE(QFile::permissions(repo + "/a.max"), perms);
   QCOMPARE(QFileInfo(repo + "/a.max").lastModified(), scanned);

   RepoReader::Status status = reader.status();
   QCOMPARE(status.stacks, 2);
   QCOMPARE(status.written, 2);
   QCOMPARE(status.pages, 2 * pages);
   QCOMPARE(status.pending, 0);
}


void TestOcrSearch::testRepoReaderResumes()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString repo = makeRepo(tmp);
   QVERIFY(!repo.isEmpty());
   QString db = tmp.path() + "/read.db";

   // stacks with nothing on them to read
   CountingEngine blank;
   blank.blank = true;
   {
      RepoReader reader(repo, db, 2);
      reader.setEngine(blank.engine());
      reader.setRescanInterval(0);
      QVERIFY(runReader(reader));
   }
   int first = *blank.calls;
   QVERIFY(first > 0);
   QVERIFY(wordsOf(repo + "/a.max").contains("-"));

   // a restart reads nothing again, though nothing was found
   {
      RepoReader reader(repo, db, 2);
      reader.setEngine(blank.engine());
      reader.setRescanInterval(0);
      QVERIFY(runReader(reader));
      QCOMPARE(reader.status().stacks, 0);
   }
   QCOMPARE(*blank.calls, first);

   // until a stack changes: then that one is read
   {
      Filemax max(repo + "/", "a.max", nullptr);
      QHash<int, QString> updates;

      QVERIFY(!max.load());
      updates[File::Annot_author] = "someone";
      QVERIFY(!max.putAnnot(updates));
      QVERIFY(!max.flush());
   }
   CountingEngine counting;
   {
      RepoReader reader(repo, db, 2);
      reader.setEngine(counting.engine());
      reader.setRescanInterval(0);
      QVERIFY(runReader(reader));
      QCOMPARE(reader.status().stacks, 1);
   }
   QCOMPARE(*counting.calls, wordsOf(repo + "/a.max").size());
   QVERIFY(!wordsOf(repo + "/a.max").contains("-"));
   QVERIFY(wordsOf(repo + "/sub/b.max").contains("-"));
}


void TestOcrSearch::testRepoReaderChanges()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString repo = tmp.path() + "/repo";
   QVERIFY(QDir().mkpath(repo));
   QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + "/a.max"));
   const int pages = wordsOf(repo + "/a.max").size();

   /* the stack changes while its first page is being read, as when
      someone edits it meanwhile: what was read is not written over the
      change, and the stack is read again */
   auto calls = std::make_shared<std::atomic<int>>(0);
   QString path = repo + "/a.max";
   RepoReader::Engine touching = [calls, path](QImage &, OcrPage &page) {
      if (++*calls == 1)
         {
         QFile f(path);
         if (f.open(QIODevice::ReadWrite))
            f.setFileTime(QDateTime::currentDateTime().addSecs(-3600),
                          QFileDevice::FileModificationTime);
         }
      page = pageSaying(QString("read%1").arg(int(*calls)));
      return QString();
   };

   RepoReader reader(repo, tmp.path() + "/read.db", 1);
   reader.setEngine(touching);
   reader.setRescanInterval(0);
   QSignalSpy read(&reader, &RepoReader::stackRead);
   QVERIFY(runReader(reader));
   QCOMPARE(int(*calls), 2 * pages);
   QCOMPARE(read.count(), 1);
   QCOMPARE(reader.status().written, 1);
   QStringList words = wordsOf(path);
   QVERIFY2(!words.contains("-"), qPrintable(words.join(", ")));
   QCOMPARE(words.first(), QString("read%1").arg(pages + 1));

   // a stack which arrives is read without waiting for another pass
   QVERIFY(QFile::copy(testSrc + "/testfile.max", repo + "/new.max"));
   QSignalSpy idle(&reader, &RepoReader::idle);
   reader.stackChanged("new.max");
   QTRY_VERIFY_WITH_TIMEOUT(reader.isIdle() && read.count() == 2, 10000);
   QVERIFY(!wordsOf(repo + "/new.max").contains("-"));

   // a hidden or vanished stack, or not a stack, is ignored
   reader.stackChanged(".maxview-trash/x.max");
   reader.stackChanged("gone.max");
   reader.stackChanged("notes.txt");
   QVERIFY(reader.isIdle());
}
