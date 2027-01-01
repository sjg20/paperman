#include <QCheckBox>
#include <QRadioButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtTest/QtTest>

#include "../config.h"

#ifndef Q_OS_WIN
#include <cerrno>
#include <pwd.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "../filemax.h"
#include "../imageadjust.h"
#include "../utils.h"

extern "C" {
   #define HAVE_STDINT_H 1
   #include "../md5.h"
   };

#include <QBuffer>
#include <QPainter>
#include "test.h"

#include "test_utils.h"
#include "../mainwindow.h"
#include "../appearance.h"
#include "../desktopview.h"
#include "../desktopwidget.h"
#include "../iostats.h"
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QDirIterator>
#include <QLineEdit>
#include <QTextEdit>

void TestUtils::testBrokenPipe()
{
#ifndef Q_OS_WIN
   int fds[2];

   QVERIFY(!pipe(fds));
   ::close(fds[0]);

   const auto done = ::write(fds[1], "a", 1);
   const int err = errno;

   ::close(fds[1]);
   QCOMPARE(int(done), -1);
   QCOMPARE(err, EPIPE);
#else
   QSKIP("There is no SIGPIPE here");
#endif
}

/* the time a scan took, as the end-of-scan message shows it */

void TestUtils::testTimeStr()
{
   QCOMPARE (utilTimeStr (0), QString ("0s"));
   QCOMPARE (utilTimeStr (400), QString ("0s"));
   QCOMPARE (utilTimeStr (600), QString ("1s"));
   QCOMPARE (utilTimeStr (45000), QString ("45s"));
   QCOMPARE (utilTimeStr (59500), QString ("1m0s"));
   QCOMPARE (utilTimeStr (64000), QString ("1m4s"));
   QCOMPARE (utilTimeStr (3600000), QString ("1h0m0s"));
   QCOMPARE (utilTimeStr (3723000), QString ("1h2m3s"));
}


void TestUtils::testDetectYear()
{
   int pos;

   QCOMPARE(utilDetectYear("bills/2024/03mar/fred.max", pos), 2024);
   QCOMPARE(pos, 6);
   QCOMPARE(utilDetectYear("bills/tax/2023/fred.max", pos), 2023);
   QCOMPARE(pos, 10);
   QCOMPARE(utilDetectYear("bills/tax/1899/fred.max", pos), 0);
   QCOMPARE(utilDetectYear("bills/tax/20201/fred.max", pos), 0);
   QCOMPARE(utilDetectYear("bills/tax/12020/fred.max", pos), 0);
   QCOMPARE(utilDetectYear("bills/tax/a2020/fred.max", pos), 2020);
   QCOMPARE(pos, 11);
   QCOMPARE(utilDetectYear("bills/tax/12020b/fred.max", pos), 0);
   QCOMPARE(utilDetectYear("bills/tax/a2020b/fred.max", pos), 2020);
   QCOMPARE(pos, 11);
   QCOMPARE(utilDetectYear("2024/fred.max", pos), 2024);
   QCOMPARE(pos, 0);
   QCOMPARE(utilDetectYear("2023", pos), 2023);
   QCOMPARE(pos, 0);
   QCOMPARE(utilDetectYear("01jan", pos), 0);
}

void TestUtils::testDetectMonth()
{
   int pos;

   QCOMPARE(utilDetectMonth("bills/2024/03mar/fred.max", pos), 3);
   QCOMPARE(pos, 11);
   QCOMPARE(utilDetectMonth("bills/2024/04-mar/fred.max", pos), 0);
   QCOMPARE(utilDetectMonth("bills/2024/07mar/fred.max", pos), 0);
   QCOMPARE(utilDetectMonth("bills/2024/07-marc/fred.max", pos), 0);
   QCOMPARE(utilDetectMonth("bills/2024/07-mmar/fred.max", pos), 0);
   QCOMPARE(utilDetectMonth("03mar/fred.max", pos), 3);
   QCOMPARE(pos, 0);
   QCOMPARE(utilDetectMonth("08aug", pos), 8);
   QCOMPARE(pos, 0);
}

void TestUtils::testDetectMatches()
{
   QStringList matches, final, missing;
   QDate date = QDate(2024, 9, 1);

   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 0);

   // Should ignore a month if it isn't preceeded by a year
   matches << "bills/03mar";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 0);

   matches << "bills/2024/03mar";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 0);

   // Check it can detect a month
   matches << "bills/2024/09sep";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 1);
   QCOMPARE(final[0], "bills/2024/09sep");
   QCOMPARE(missing.size(), 0);

   // Check it can detect a year
   matches << "bills/2024";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 2);
   QCOMPARE(final[0], "bills/2024/09sep");
   QCOMPARE(final[1], "bills/2024");
   QCOMPARE(missing.size(), 0);

   // Advance to Oct 2024; check it can suggest adding a month
   date = QDate(2024, 10, 1);
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 1);
   QCOMPARE(final[0], "bills/2024");
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2024/10oct");

   // Make sure it only suggests this if the year is right
   date = QDate(2023, 10, 1);
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);

   // Advance to Jan 2025; check it doesn't suggest adding January, since Dec
   // isn't there. But it should suggest adding 2025
   date = QDate(2025, 1, 1);
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2025");

   // Advance to Feb 2025; check that it suggests adding 2025
   date = QDate(2025, 2, 1);
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2025");

   // Make to Jan 2025; now add Dec24 and check that it suggests adding Jan25
   date = QDate(2025, 1, 15);
   matches << "bills/2024/12dec";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2025/01jan");

   // ...but not if Jan25 already exists
   matches << "bills/2025/01jan";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 1);
   QCOMPARE(final[0], "bills/2025/01jan");
   QCOMPARE(missing.size(), 0);
if (0) {
   // See that it suggests Dec24 as well
   date = QDate(2025, 1, 15);
   matches << "bills/2024/12dec";
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2025/01jan");
}
   // Now move to 2026 and make sure it suggests to add that
   matches << "bills/2025";
   date = QDate(2026, 1, 1);
   final = utilDetectMatches(date, matches, missing);
   QCOMPARE(final.size(), 0);
   QCOMPARE(missing.size(), 1);
   QCOMPARE(missing[0], "bills/2026");
}

void TestUtils::compare_trees(TreeItem *node1, TreeItem *node2)
{
   if (!node1 || !node2) {
      QCOMPARE(node1, node2);
      return;
   }
   QCOMPARE(node1->dirName(), node2->dirName());
   QCOMPARE(node1->childCount(), node2->childCount());
   for (int i = 0; i < node1->childCount(); i++)
      compare_trees(node1->child(i), node2->child(i));
}

void TestUtils::touch(const QString& dirpath, QString fname)
{
   QFile file(dirpath + "/" + fname);
   QVERIFY(file.open(QIODevice::WriteOnly));
}

void TestUtils::createDirStructure(QTemporaryDir& tmp)
{
   QVERIFY(tmp.isValid());

   QString root = tmp.path();
   QDir dir(root);
   dir.mkpath(root + "/dir2");
   dir.mkpath(root + "/somedir/more-subdir");
   touch(root, "1");
   touch(root, "2");
   touch(root, "3");
   touch(root, "asc2");
   touch(root + "/somedir", "somefile");
   touch(root + "/somedir/more-subdir", "another-file");
   touch(root + "/dir2", "4");
}

void TestUtils::testScanDir()
{
   QTemporaryDir tmp;
   TreeItem *root, *chk;

   createDirStructure(tmp);
   root = utilScanDir(tmp.path(), nullptr);
   QString fname = cacheFile(tmp.path());
   utilWriteTree(fname, root);
   chk = utilReadTree(fname, tmp.path());
   compare_trees(root, chk);
   TreeItem::freeTree(chk);
   QCOMPARE(root->dirName(), tmp.path());
   QCOMPARE(root->childCount(), 6);
   TreeItem *child = root->child("2");
   QCOMPARE(child->dirName(), "2");

   QByteArray ba;
   QTextStream stream(&ba);
   root->write(stream, 0);
   stream.flush();
   stream.seek(0);
   QCOMPARE(stream.readLine(), " - 1");
   QCOMPARE(stream.readLine(), " - 2");
   QCOMPARE(stream.readLine(), " - 3");
   QCOMPARE(stream.readLine(), " - asc2");
   QCOMPARE(stream.readLine(), " + dir2");
   QCOMPARE(stream.readLine(), "  - 4");
   QCOMPARE(stream.readLine(), " + somedir");
   QCOMPARE(stream.readLine(), "  + more-subdir");
   QCOMPARE(stream.readLine(), "   - another-file");
   QCOMPARE(stream.readLine(), "  - somefile");
   QVERIFY(stream.atEnd());

   TreeItem::freeTree(root);
}

void TestUtils::testSyncTree()
{
   QTemporaryDir tmp;

   createDirStructure(tmp);

   const QString path = tmp.path();
   TreeItem *root = utilScanDir(path, nullptr);
   auto tree = [&]() {
      QString str;
      QTextStream stream(&str);

      root->write(stream, 0);
      stream.flush();

      return str;
   };
   const QString before = tree();

   // with nothing changed the tree stays as it is
   QVERIFY(!utilSyncTree(path, root));
   QCOMPARE(tree(), before);

   // something added, something removed and a file which is now a directory
   touch(path + "/somedir/more-subdir", "late-file");
   QVERIFY(QFile::remove(path + "/1"));
   QVERIFY(QFile::remove(path + "/2"));
   QVERIFY(QDir(path).mkpath("2/deep"));
   touch(path + "/2/deep", "five");
   QVERIFY(utilSyncTree(path, root));

   TreeItem *fresh = utilScanDir(path, nullptr);

   compare_trees(root, fresh);
   compare_trees(fresh, root);
   TreeItem::freeTree(fresh);
   QVERIFY(!utilSyncTree(path, root));

#ifndef Q_OS_WIN
   auto setTime = [&](const QString &dir, time_t secs) {
      struct timeval times[2] = {{secs, 0}, {secs, 0}};

      return !utimes(qPrintable(path + "/" + dir), times);
   };
   const time_t when = 1700000000;
   const QString later = "dir2/later";

   // the time of a directory is kept once it is not recent
   QVERIFY(!root->findItem("dir2")->mtime());
   QVERIFY(setTime("dir2", when));
   QVERIFY(utilSyncTree(path, root));
   QCOMPARE(root->findItem("dir2")->mtime(), qint64(when) * 1000);

   // it is still there after writing the tree and reading it back
   const QString fname = cacheFile(path);

   QVERIFY(utilWriteTree(fname, root));
   TreeItem::freeTree(root);
   root = utilReadTree(fname, path);
   QVERIFY(root);
   QCOMPARE(root->findItem("dir2")->mtime(), qint64(when) * 1000);

   // a directory is listed again only if its time is not the same
   touch(path + "/dir2", "later");
   QVERIFY(setTime("dir2", when));
   utilSyncTree(path, root);
   QVERIFY(!root->findItem(later));
   QVERIFY(setTime("dir2", when + 1));
   QVERIFY(utilSyncTree(path, root));
   QVERIFY(root->findItem(later));
#endif
   TreeItem::freeTree(root);

   // a tree written before the times were kept is not used
   QFile old(cacheFile(path));

   QVERIFY(old.open(QIODevice::WriteOnly));
   old.write(" + dir2\n  - 4\n");
   old.close();
   QVERIFY(!utilReadTree(cacheFile(path), path));
}

void TestUtils::testAdopt()
{
    QTemporaryDir tmp;
    TreeItem *root, *chk;

    createDirStructure(tmp);
    root = utilScanDir(tmp.path(), nullptr);

    QCOMPARE(root->childCount(), 6);

    chk = new TreeItem({"wibble"});
    chk->adopt(root);

    QCOMPARE(root->childCount(), 0);
    delete root;

    QCOMPARE(chk->childCount(), 6);
    QCOMPARE(chk->child(0)->data(0).toString(), "1");
    QCOMPARE(chk->child(1)->data(0).toString(), "2");
    QCOMPARE(chk->child(2)->data(0).toString(), "3");
    QCOMPARE(chk->child(3)->data(0).toString(), "asc2");
    QCOMPARE(chk->child(4)->data(0).toString(), "dir2");
    QCOMPARE(chk->child(5)->data(0).toString(), "somedir");

    QCOMPARE(chk->child(0)->childCount(), 0);
    QCOMPARE(chk->child(1)->childCount(), 0);
    QCOMPARE(chk->child(2)->childCount(), 0);
    QCOMPARE(chk->child(3)->childCount(), 0);
    QCOMPARE(chk->child(4)->childCount(), 1);
    QCOMPARE(chk->child(5)->childCount(), 2);
}

void TestUtils::testImageDepth()
{
   // Pure black image should be detected as 1bpp
   QImage black(10, 10, QImage::Format_ARGB32);
   black.fill(QColor(0, 0, 0));
   QCOMPARE(utilImageDepth(black), 1);

   // Mid-grey image should be detected as 8bpp
   QImage grey(10, 10, QImage::Format_ARGB32);
   grey.fill(QColor(128, 128, 128));
   QCOMPARE(utilImageDepth(grey), 8);

   // Colour image should be detected as 24bpp
   QImage colour(10, 10, QImage::Format_ARGB32);
   colour.fill(QColor(255, 0, 0));
   QCOMPARE(utilImageDepth(colour), 24);

   // Mostly black with one grey pixel should be 8bpp
   QImage mixGrey(10, 10, QImage::Format_ARGB32);
   mixGrey.fill(QColor(0, 0, 0));
   mixGrey.setPixelColor(5, 5, QColor(128, 128, 128));
   QCOMPARE(utilImageDepth(mixGrey), 8);

   // Mostly grey with one colour pixel should be 24bpp
   QImage mixColour(10, 10, QImage::Format_ARGB32);
   mixColour.fill(QColor(128, 128, 128));
   mixColour.setPixelColor(5, 5, QColor(255, 0, 0));
   QCOMPARE(utilImageDepth(mixColour), 24);

   // Colour noise within tolerance (channel diff <= 30) is greyscale
   QImage noise(10, 10, QImage::Format_ARGB32);
   noise.fill(QColor(128, 128, 128));
   noise.setPixelColor(3, 3, QColor(130, 125, 135));  // diff = 10
   QCOMPARE(utilImageDepth(noise), 8);

   // Small number of colour pixels below 0.5% threshold is greyscale
   QImage noisy(10, 10, QImage::Format_ARGB32);
   noisy.fill(QColor(128, 128, 128));
   noisy.setPixelColor(3, 3, QColor(200, 100, 135));  // diff > 30
   QCOMPARE(utilImageDepth(noisy), 24);

   // 8-bit indexed greyscale image returns 8 directly
   QImage indexed(10, 10, QImage::Format_Indexed8);
   QVector<QRgb> table;
   for (int i = 0; i < 256; i++)
      table << qRgb(i, i, i);
   indexed.setColorTable(table);
   indexed.fill(128);
   QCOMPARE(utilImageDepth(indexed), 8);
}

void TestUtils::testYearFolders()
{
   QStringList matches = {"bills", "bills/2026", "bills/us/2025",
                          "bills/2024", "bills/2026/10oct", "bills/2026/misc",
                          "bills/2026 taxes"};

   QCOMPARE(utilYearFolders(QDate(2026, 11, 8), matches),
            QStringList({"bills/2026", "bills/us/2025"}));
   QCOMPARE(utilYearFolders(QDate(2026, 11, 8), QStringList()), QStringList());

   // the year before matters in January, for its December
   QCOMPARE(utilYearFolders(QDate(2025, 1, 2), matches),
            QStringList({"bills/us/2025", "bills/2024"}));
}

void TestUtils::testSameDirs()
{
   TreeItem root({"root"});
   TreeItem *dir = new TreeItem({"09sep"}, &root);
   TreeItem *file = new TreeItem({"10oct"}, &root);

   dir->setDir(true);
   root.appendChild(dir);
   root.appendChild(file);

   QVERIFY(root.sameDirs({"09sep"}));

   // a folder has appeared, even with the name of a file; and one has gone
   QVERIFY(!root.sameDirs({"09sep", "10oct"}));
   QVERIFY(!root.sameDirs({}));
   QVERIFY(!root.sameDirs({"10oct"}));
}

void TestUtils::testListDirs()
{
   QTemporaryDir tmp;

   QVERIFY(tmp.isValid());
   QDir dir(tmp.path());

   QVERIFY(dir.mkdir("09sep"));
   QVERIFY(dir.mkdir("10oct"));
   QVERIFY(dir.mkdir(".trash"));
   QVERIFY(dir.mkdir(" spaced"));
   QFile file(tmp.path() + "/a file");
   QVERIFY(file.open(QIODevice::WriteOnly));
   file.close();

   QStringList names = utilListDirs(tmp.path());

   names.sort();
   QCOMPARE(names, QStringList({"09sep", "10oct"}));
   QCOMPARE(utilListDirs(tmp.path() + "/missing"), QStringList());
}

void TestUtils::testFindItem()
{
    const TreeItem *chk;
    QTemporaryDir tmp;
    TreeItem *root, *chkw;

    createDirStructure(tmp);
    root = utilScanDir(tmp.path(), nullptr);

    chk = root->findItem("");
    Q_ASSERT(chk != nullptr);
    QCOMPARE(chk, root);

    chk = root->findItem("3");
    Q_ASSERT(chk != nullptr);
    Q_ASSERT(chk != root);
    QCOMPARE(chk->data(0).toString(), "3");
    chkw = root->findItemW("3");
    QCOMPARE(chk, chkw);

    chk = root->findItem("dir2/4");
    Q_ASSERT(chk != nullptr);
    Q_ASSERT(chk != root);
    QCOMPARE(chk->data(0).toString(), "4");
    chkw = root->findItemW("dir2/4");
    QCOMPARE(chk, chkw);

    chk = root->findItem("somedir/more-subdir/another-file");
    Q_ASSERT(chk != nullptr);
    Q_ASSERT(chk != root);
    QCOMPARE(chk->data(0).toString(), "another-file");
    chkw = root->findItemW("somedir/more-subdir/another-file");
    QCOMPARE(chk, chkw);
}

void TestUtils::testPreview8bppRoundtrip()
{
   // Create a test pattern with varying grey levels (image convention:
   // 0=black, 255=white)
   const int width = 100;
   const int height = 50;
   const int size = width * height;
   byte raw[size];

   for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++)
         raw[y * width + x] = (x * 255) / (width - 1);

   // Encode
   byte encoded[size];
   int enc_len = encode_8bpp_preview(raw, size, encoded);

   QVERIFY(enc_len > 0);
   QVERIFY(enc_len <= size);

   // Decode: the decoder inverts the polarity (image 0=black becomes
   // preview 255=black) so the expected value is 255 - raw
   byte decoded[size];

   memset(decoded, 0, size);
   int dec_len = decode_8bpp_preview(encoded, encoded + enc_len,
                                     decoded, decoded + size);
   QCOMPARE(dec_len, size);

   // Check each pixel against the expected inverted value, within
   // quantisation tolerance (nibble reduces 256 levels to 16)
   int max_err = 0;

   for (int i = 0; i < size; i++) {
      int expected = 255 - raw[i];
      int diff = abs(expected - (int)decoded[i]);

      if (diff > max_err)
         max_err = diff;
   }

   // Nibble quantisation can produce up to ~17 error per pixel
   QVERIFY2(max_err <= 17,
            qPrintable(QString("max pixel error %1 exceeds tolerance 17")
                       .arg(max_err)));

   // Verify the decoded data is not all one value
   int sum = 0;

   for (int i = 0; i < size; i++)
      sum += decoded[i];
   QVERIFY2(sum > 0, "decoded preview is all-zero");
   QVERIFY2(sum < size * 255, "decoded preview is all-255");
}

void TestUtils::testPreviewFromJpeg()
{
   // Load the deterministic greyscale test image
   QImage img(testSrc + "/greyscale_gradient.jpg");

   QVERIFY2(!img.isNull(), "failed to load greyscale_gradient.jpg");

   // Convert to 8bpp greyscale if needed
   if (img.format() != QImage::Format_Indexed8)
      img = img.convertToFormat(QImage::Format_Indexed8);

   int pw = img.width() / 24;
   int ph = img.height() / 24;
   int pwidth = (pw + 3) & ~3;  // word-aligned
   int psize = pwidth * ph;

   // Scale down to preview size (matching scale_8bpp logic)
   QByteArray preview(psize, 0);

   for (int y = 0; y < ph; y++) {
      for (int x = 0; x < pw; x++) {
         int sum = 0;
         int count = 0;

         for (int sy = 0; sy < 24 && y * 24 + sy < img.height(); sy++) {
            const uchar *line = img.scanLine(y * 24 + sy);

            for (int sx = 0; sx < 24; sx++)
               sum += line[x * 24 + sx];
            count += 24;
         }
         preview[y * pwidth + x] = sum / count;
      }
   }

   // Encode
   QByteArray encoded(psize, 0);
   int enc_len = encode_8bpp_preview((byte *)preview.data(), psize,
                                     (byte *)encoded.data());
   QVERIFY(enc_len > 0);

   // Decode
   byte *enc = (byte *)encoded.data();
   QByteArray decoded(psize, 0);

   decode_8bpp_preview(enc, enc + enc_len,
                       (byte *)decoded.data(),
                       (byte *)decoded.data() + psize);

   // Compress and check deterministic size
   QByteArray compressed = qCompress(decoded);
   int csize = compressed.size();

   QVERIFY2(csize > 50, qPrintable(
      QString("compressed preview too small: %1").arg(csize)));
   QCOMPARE(csize, 1412);
}

void TestUtils::testRemoveExtension()
{
   QString ext;

   // the extension is what follows the last dot, with the dot
   QCOMPARE(removeExtension("power bill.max", ext), QString("power bill"));
   QCOMPARE(ext, QString(".max"));
   QCOMPARE(removeExtension("4.4BSD manual.max", ext),
            QString("4.4BSD manual"));
   QCOMPARE(ext, QString(".max"));
   QCOMPARE(removeExtension("Invoice 12.03.2026.pdf", ext),
            QString("Invoice 12.03.2026"));
   QCOMPARE(ext, QString(".pdf"));
   QCOMPARE(removeExtension("scan 1.5_p3.jpg", ext), QString("scan 1.5_p3"));
   QCOMPARE(ext, QString(".jpg"));

   // with no dot there is none
   QCOMPARE(removeExtension("notes", ext), QString("notes"));
   QCOMPARE(ext, QString());

   // a name which is only an extension, or ends in a dot
   QCOMPARE(removeExtension(".paperdesk", ext), QString());
   QCOMPARE(ext, QString(".paperdesk"));
   QCOMPARE(removeExtension("draft.", ext), QString("draft"));
   QCOMPARE(ext, QString("."));
}

void TestUtils::testUserName()
{
   /* the user name must be found even with no controlling terminal
      (tests, cron, IDE launches). If it silently comes back empty the
      per-user .papertree cache filename loses its suffix and a stale,
      shared cache file is read instead */
#ifdef Q_OS_WIN
   QCOMPARE(utilUserName(), QString::fromLocal8Bit(qgetenv("USERNAME")));
#else
   struct passwd *pw = getpwuid(getuid());
   QVERIFY(pw != nullptr);
   QCOMPARE(utilUserName(), QString(pw->pw_name));
#endif
}


/* a colour JPEG with enough rows that /24 previews are a few pixels */
static QByteArray makeTestJpeg(int width, int height, bool grey)
{
   QImage img(width, height,
              grey ? QImage::Format_Grayscale8 : QImage::Format_RGB32);
   img.fill(Qt::white);
   QPainter paint(&img);
   paint.fillRect(0, 0, width / 2, height, Qt::black);
   paint.end();

   QByteArray jpeg;
   QBuffer buf(&jpeg);
   buf.open(QIODevice::WriteOnly);
   img.save(&buf, "JPG");
   return jpeg;
}

void TestUtils::testJpegThumbnailCorrupt()
{
   /* A scanner can deliver short or misframed JPEG data (e.g. when the
      scan window does not match the paper); the thumbnailer must cope
      rather than writing through an unallocated buffer. */
   QByteArray good = makeTestJpeg(480, 720, false);
   byte *dest;
   int destSize;
   cpoint size;

   // sanity: the intact picture thumbnails fine
   dest = nullptr;
   destSize = 0;
   QVERIFY(jpeg_thumbnail((byte *)good.data(), good.size(), &dest,
                          &destSize, &size) != 0);
   QVERIFY(dest != nullptr);
   free(dest);

   /* truncated mid-stream: decode stops early and the preview shrinks,
      but whatever comes back must be consistent */
   QByteArray cut = good.left(good.size() / 2);
   dest = nullptr;
   destSize = 0;
   jpeg_thumbnail((byte *)cut.data(), cut.size(), &dest, &destSize, &size);
   if (dest)
      free(dest);

   /* A stray start-of-image marker in the stream: libjpeg warns while
      the header is still being parsed, which used to divide by zero in
      the warning handler (the decode scale is not set up yet).  The
      decode either fails cleanly with no output buffer, or recovers
      and produces a thumbnail; either way it must not crash. */
   QByteArray twoSoi = good;
   int insert = twoSoi.indexOf((char)0xda);   // just before scan data
   if (insert < 0)
      insert = twoSoi.size() / 4;
   twoSoi.insert(insert + 100, "\xff\xd8", 2);
   dest = nullptr;
   destSize = 0;
   int rc = jpeg_thumbnail((byte *)twoSoi.data(), twoSoi.size(), &dest,
                           &destSize, &size);
   if (rc == 0)
      QVERIFY(dest == nullptr);
   if (dest)
      free(dest);

   /* the same again for a greyscale picture, whose copy-out path pads
      each row and must not read past the decoded data */
   QByteArray greyCut = makeTestJpeg(444, 720, true);
   greyCut.truncate(greyCut.size() / 2);
   dest = nullptr;
   destSize = 0;
   jpeg_thumbnail((byte *)greyCut.data(), greyCut.size(), &dest,
                  &destSize, &size);
   if (dest)
      free(dest);
}


void TestUtils::testMd5()
{
   unsigned char digest[16];

   // RFC 1321 appendix test vectors
   md5_buffer("", 0, digest);
   QCOMPARE(QByteArray((const char *)digest, 16).toHex(),
            QByteArray("d41d8cd98f00b204e9800998ecf8427e"));

   md5_buffer("abc", 3, digest);
   QCOMPARE(QByteArray((const char *)digest, 16).toHex(),
            QByteArray("900150983cd24fb0d6963f7d28e17f72"));

   // long enough to exercise the block loop (> 64 bytes)
   QByteArray many(1000, 'a');
   md5_buffer(many.constData(), many.size(), digest);
   QCOMPARE(QByteArray((const char *)digest, 16).toHex(),
            QByteArray("cabe45dcc9ae5b66ba86600cca6b8ba8"));
}


void TestUtils::testJpegThumbnail()
{
   /* a picture large enough that /CONFIG_preview_scale is still a
      few pixels across */
   QImage img(480, 240, QImage::Format_RGB32);
   img.fill(Qt::white);
   QPainter paint(&img);
   paint.fillRect(0, 0, 240, 240, Qt::black);
   paint.end();

   QByteArray jpeg;
   QBuffer buf(&jpeg);
   QVERIFY(buf.open(QIODevice::WriteOnly));
   QVERIFY(img.save(&buf, "JPG"));

   byte *dest = nullptr;
   int destSize = 0;
   cpoint size;
   int valid = jpeg_thumbnail((byte *)jpeg.data(), jpeg.size(), &dest,
                              &destSize, &size);
   QVERIFY(valid != 0);
   QVERIFY(dest != nullptr);
   QCOMPARE(size.x, 480 / CONFIG_preview_scale);
   QCOMPARE(size.y, 240 / CONFIG_preview_scale);
   QVERIFY(destSize > 0);
   free(dest);

   // garbage input is rejected rather than crashing
   QByteArray junk(200, 'x');
   dest = nullptr;
   QCOMPARE(jpeg_thumbnail((byte *)junk.data(), junk.size(), &dest,
                           &destSize, &size), 0);
}


void TestUtils::testImageAdjustWhiten()
{
   /* a "scan" with a dingy grey background and dark text strokes */
   QImage img(200, 100, QImage::Format_RGB32);
   img.fill(QColor(200, 198, 190));
   QPainter paint(&img);
   paint.setPen(QPen(QColor(25, 25, 25), 2));
   for (int i = 0; i < 8; i++)
      paint.drawLine(10, 12 + i * 10, 190, 12 + i * 10);
   paint.end();

   ImageAdjust::apply(img, ImageAdjust::Adjust_whiten);

   // the background is stretched to (near) white...
   QVERIFY(qGray(img.pixel(5, 5)) > 240);
   QVERIFY(qGray(img.pixel(195, 95)) > 240);
   // ...while the text stays dark
   QVERIFY(qGray(img.pixel(100, 12)) < 100);

   QCOMPARE(ImageAdjust::name(ImageAdjust::Adjust_whiten),
            QString("Whiten background"));
   QCOMPARE(ImageAdjust::suffix(ImageAdjust::Adjust_whiten),
            QString("_white"));

   // formats with nothing to do are left alone
   QImage mono(50, 50, QImage::Format_Mono);
   mono.fill(1);
   QImage before = mono;
   ImageAdjust::apply(mono, ImageAdjust::Adjust_whiten);
   QCOMPARE(mono, before);
}


/* A scanner which ends a page early leaves a JPEG whose header promises
   more lines than the data holds, as does a file still being written.
   The decoder used to go round its loop for ever on one of those, since
   a line which cannot be decoded leaves the scanline count where it was,
   writing a line further past the end of the image each time until it
   ran off the end of memory */
void TestUtils::testJpegDecodeShort()
{
   const int w = 64, h = 400;
   QImage im (w, h, QImage::Format_RGB888);

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb ((x * 37) & 0xff, (y * 53) & 0xff,
                                  ((x + y) * 17) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 90));
   buf.close ();

   // cut the data off part way through the image
   QVERIFY (data.size () > 200);
   data.truncate (data.size () / 4);

   /* room for the image and no more, with a mark after it which the
      decode must leave alone */
   const int line_bytes = w * 4, guard = 4096;
   QByteArray dest (line_bytes * h + guard, '\xa5');

   jpeg_decode ((byte *)data.data (), data.size (),
                (byte *)dest.data (), line_bytes, 32, w, h);

   for (int i = line_bytes * h; i < dest.size (); i++)
      QVERIFY2 ((unsigned char)dest [i] == 0xa5,
                qPrintable (QString ("wrote %1 bytes past the image")
                            .arg (i - line_bytes * h + 1)));

   /* and the data really did stop short, or the test proves nothing:
      count the lines which were written */
   int written = 0;

   for (int y = 0; y < h; y++)
      {
      const unsigned char *line =
         (const unsigned char *)dest.constData () + y * line_bytes;
      bool touched = false;

      for (int i = 0; i < line_bytes && !touched; i++)
         touched = line [i] != 0xa5;
      if (touched)
         written = y + 1;
      }
   QVERIFY2 (written > 0 && written < h,
             qPrintable (QString ("%1 of %2 lines decoded: the data did "
                                  "not stop short").arg (written).arg (h)));
}


/* A colour page is decoded into an RGB32 image, whose top byte must be
   0xff. A clear one is taken as transparent wherever the image is drawn
   onto something which has alpha, such as a window under Wayland, so the
   page cannot be seen there */
void TestUtils::testJpegDecodeOpaque()
{
   const int w = 48, h = 32;
   const QRgb colour = qRgb (200, 60, 30);
   QImage im (w, h, QImage::Format_RGB888);

   im.fill (colour);

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 90));
   buf.close ();

   QImage out (w, h, QImage::Format_RGB32);

   out.fill (0);
   jpeg_decode ((byte *)data.data (), data.size (), out.bits (),
                out.bytesPerLine (), 32, w, h);

   // pixel() cannot tell, since it takes an RGB32 pixel as opaque
   for (int y = 0; y < h; y++)
      {
      const QRgb *line = (const QRgb *)out.constScanLine (y);

      for (int x = 0; x < w; x++)
         QVERIFY2 (qAlpha (line [x]) == 0xff,
                   qPrintable (QString ("pixel %1,%2 has alpha %3")
                               .arg (x).arg (y).arg (qAlpha (line [x]))));
      }

   // and the colour is still there, with red and blue the right way round
   QRgb got = out.pixel (w / 2, h / 2);

   QVERIFY (std::abs (qRed (got) - qRed (colour)) < 8);
   QVERIFY (std::abs (qGreen (got) - qGreen (colour)) < 8);
   QVERIFY (std::abs (qBlue (got) - qBlue (colour)) < 8);
}


/* Cutting the sides off a JPEG must leave the pixels it keeps exactly as
   they were, since the point of it is to store what the scanner sent
   rather than a second-hand copy of it */
void TestUtils::testJpegCrop()
{
   const int w = 320, h = 64;
   QImage im (w, h, QImage::Format_RGB888);

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb ((x * 7) & 0xff, (y * 11) & 0xff,
                                  ((x ^ y) * 3) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 90));
   buf.close ();

   const int lo = 100, hi = 219;
   QByteArray out;
   int at = jpegCrop ((const byte *)data.constData (), data.size (),
                      lo, hi, out);

   /* the cut falls on a block boundary at or before the column asked
      for, so a little more of the page is kept and never less */
   QVERIFY2 (at >= 0, "the JPEG could not be cropped");
   QVERIFY (at <= lo && lo - at < 16);
   QVERIFY (out.size () > 0 && out.size () < data.size ());

   QImage was, now;

   QVERIFY (was.loadFromData (data, "JPEG"));
   QVERIFY (now.loadFromData (out, "JPEG"));
   QCOMPARE (now.height (), was.height ());
   QCOMPARE (now.width (), hi + 1 - at);

   /* every pixel is the one the scanner sent, bar the column at each
      edge: colour is stored for every second pixel and spread back over
      its neighbours as the page is decoded, and the outermost column of
      a page has no neighbour beyond it to be spread from */
   was = was.convertToFormat (QImage::Format_RGB888);
   now = now.convertToFormat (QImage::Format_RGB888);
   for (int y = 0; y < now.height (); y++)
      for (int x = 1; x < now.width () - 1; x++)
         QVERIFY2 (now.pixel (x, y) == was.pixel (x + at, y),
                   qPrintable (QString ("pixel %1,%2 changed").arg (x)
                               .arg (y)));
}


void TestUtils::testWindowFollowsPalette ()
{
   QPalette was = QApplication::palette ();
   auto restore = qScopeGuard ([&] { QApplication::setPalette (was); });
   QPalette dark = was;

   dark.setColor (QPalette::Window, QColor ("#323232"));
   dark.setColor (QPalette::Base, QColor ("#242424"));
   dark.setColor (QPalette::Text, QColor ("#f0f0f0"));
   QApplication::setPalette (dark);

   /* A colour fixed in a form passes down to everything inside that
      widget, as the main widget's white did to the OCR box, the page
      preview and the zoom box, whatever the theme */
   Mainwindow me;
   int checked = 0;

   for (QWidget *w : me.findChildren<QWidget *> ())
      {
      if (!qobject_cast<QTextEdit *> (w) && !qobject_cast<QLineEdit *> (w))
         continue;
      checked++;
      QVERIFY2 (w->palette ().color (QPalette::Base) == QColor ("#242424"),
                qPrintable (QString ("%1 %2 has base %3")
                            .arg (w->metaObject ()->className ())
                            .arg (w->objectName ())
                            .arg (w->palette ().color (QPalette::Base)
                                  .name ())));
      }
   QVERIFY (checked > 0);
}


//! the colour of the icon's strongest pixel, which is its lines' colour
static QColor iconColour (const QImage &image)
{
   QColor best;

   for (int y = 0; y < image.height (); y++)
      for (int x = 0; x < image.width (); x++)
         {
         QColor c = image.pixelColor (x, y);

         if (!best.isValid () || c.alpha () > best.alpha ())
            best = c;
         }
   return best;
}

void TestUtils::testIcons ()
{
   QPalette was = QApplication::palette ();
   auto restore = qScopeGuard ([&] { QApplication::setPalette (was); });
   QPalette light = was, dark = was;

   light.setColor (QPalette::WindowText, QColor ("#202020"));
   dark.setColor (QPalette::WindowText, QColor ("#e0e0e0"));

   // every icon in the resources draws, in the text colour of the palette
   QStringList names;
   QDirIterator it (":/images/images/icons", {"*.svg"});

   while (it.hasNext ())
      names << QFileInfo (it.next ()).baseName ();
   QVERIFY (names.size () >= 32);
   for (const QString &name : names)
      {
      bool status = name == "pagekeep" || name == "pageremove"
                    || name == "pageblank" || name == "pagecover";

      QApplication::setPalette (light);
      QImage l = utilIcon (name).pixmap (24, 24).toImage ();
      QApplication::setPalette (dark);
      QImage d = utilIcon (name).pixmap (24, 24).toImage ();

      QVERIFY2 (!l.isNull () && iconColour (l).alpha () == 255,
                qPrintable (name + " draws nothing"));
      if (status)
         {
         // these keep their own colour, whatever the theme
         QCOMPARE (iconColour (l).name (), iconColour (d).name ());
         }
      else
         {
         QCOMPARE (iconColour (l).name (), QString ("#202020"));
         QCOMPARE (iconColour (d).name (), QString ("#e0e0e0"));
         }
      }

   /* one icon changes with the palette as it is shown, as when the
      theme changes while Paperman runs */
   QIcon print = utilIcon ("print");

   QApplication::setPalette (light);
   QCOMPARE (iconColour (print.pixmap (24, 24).toImage ()).name (),
             QString ("#202020"));
   QApplication::setPalette (dark);
   QCOMPARE (iconColour (print.pixmap (24, 24).toImage ()).name (),
             QString ("#e0e0e0"));

   // disabled, it takes the palette's disabled text colour
   dark.setColor (QPalette::Disabled, QPalette::WindowText, QColor ("#707070"));
   QApplication::setPalette (dark);
   QCOMPARE (iconColour (print.pixmap (QSize (24, 24), QIcon::Disabled)
                         .toImage ()).name (), QString ("#707070"));

   // the actions get the icons which the .ui files name
   Mainwindow me;
   int named = 0;

   for (QAction *act : me.findChildren<QAction *> ())
      {
      QString name = act->property ("paperIcon").toString ();

      if (name.isEmpty ())
         continue;
      named++;
      QVERIFY2 (names.contains (name), qPrintable ("no icon " + name));
      QVERIFY2 (!act->icon ().isNull (), qPrintable (name + " not set"));
      }
   QVERIFY (named >= 13);
}


//! the average lightness of a widget as it is drawn, 0 to 255
static int drawnLightness (QWidget *widget)
{
   QImage image = widget->grab ().toImage ();
   qint64 total = 0;
   int count = 0;

   for (int y = 0; y < image.height (); y += 4)
      for (int x = 0; x < image.width (); x += 4, count++)
         total += image.pixelColor (x, y).lightness ();
   return count ? total / count : -1;
}

void TestUtils::testAppearance ()
{
   QCOMPARE (Appearance::modeFromName ("dark"), Appearance::Mode_dark);
   QCOMPARE (Appearance::modeFromName ("light"), Appearance::Mode_light);
   QCOMPARE (Appearance::modeFromName ("nonsense"), Appearance::Mode_system);
   for (int i = 0; i < Appearance::Mode_count; i++)
      QCOMPARE (Appearance::modeFromName (Appearance::modeName (
                   (Appearance::e_mode)i)), (Appearance::e_mode)i);

   // the test's desktop is light, and says nothing of what it wants
   auto restore = qScopeGuard ([] {
      Appearance::setMode (Appearance::Mode_system); });
   Appearance::setMode (Appearance::Mode_system);
   QVERIFY (!utilIsDarkMode ());
   QString style = Appearance::styleName ();
   QColor window = QApplication::palette ().color (QPalette::Window);

   Mainwindow me;
   me.resize (800, 600);
   me.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&me));
   QWidget *view = me.getDesktop ()->getView ();
   int light = drawnLightness (view);

   // dark, at once, with the views and icons following
   Appearance::setMode (Appearance::Mode_dark);
   QCOMPARE (Appearance::mode (), Appearance::Mode_dark);
   QVERIFY (utilIsDarkMode ());
   QVERIFY (Appearance::instance ()->overriding ());
   QCOMPARE (Appearance::styleName (), QString ("fusion"));
   QTest::qWait (20);
   int dark = drawnLightness (view);
   QVERIFY2 (dark < light - 40, qPrintable (QString ("%1 then %2")
                                            .arg (light).arg (dark)));
   QVERIFY (iconColour (utilIcon ("print").pixmap (24, 24).toImage ())
               .lightness () > 160);
   QVERIFY (utilStylePalette (QApplication::style ()).color (
               QPalette::WindowText).lightness () > 160);

   /* light is how the desktop is already, so it goes back to the
      desktop's own style and colours */
   Appearance::setMode (Appearance::Mode_light);
   QVERIFY (!utilIsDarkMode ());
   QVERIFY (!Appearance::instance ()->overriding ());
   QCOMPARE (Appearance::styleName (), style);
   QCOMPARE (QApplication::palette ().color (QPalette::Window), window);
   QTest::qWait (20);
   QVERIFY (qAbs (drawnLightness (view) - light) < 10);

   // as the desktop is
   Appearance::setMode (Appearance::Mode_dark);
   Appearance::setMode (Appearance::Mode_system);
   QVERIFY (!utilIsDarkMode ());
   QCOMPARE (QApplication::palette ().color (QPalette::Window), window);

   // the colours for each are the right way round, and legible
   for (bool want_dark : {false, true}) {
      QPalette pal = Appearance::palette (want_dark);
      int bg = pal.color (QPalette::Window).lightness ();
      int fg = pal.color (QPalette::WindowText).lightness ();
      QCOMPARE (fg > bg, want_dark);
      QVERIFY (qAbs (fg - bg) > 150);
      QVERIFY (qAbs (pal.color (QPalette::Text).lightness ()
                     - pal.color (QPalette::Base).lightness ()) > 150);
   }
}

//! how much the lightest part of a picture stands out from its corner
static int standsOut (const QImage &image)
{
   int most = 0;

   for (int y = 0; y < image.height (); y++)
      for (int x = 0; x < image.width (); x++)
         most = qMax (most, image.pixelColor (x, y).lightness ());
   return most - image.pixelColor (0, 0).lightness ();
}

void TestUtils::testDarkTicks ()
{
   auto restore = qScopeGuard ([] {
      Appearance::setMode (Appearance::Mode_system); });

   Appearance::setMode (Appearance::Mode_dark);

   QWidget window;
   QVBoxLayout layout (&window);
   QCheckBox box;
   QRadioButton button;
   QTableWidget table (1, 1);
   QTableWidgetItem *item = new QTableWidgetItem;

   item->setFlags (Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
   item->setCheckState (Qt::Unchecked);
   table.setItem (0, 0, item);
   table.setShowGrid (false);
   layout.addWidget (&box);
   layout.addWidget (&button);
   layout.addWidget (&table);
   window.resize (300, 300);
   window.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&window));

   // nothing is ticked, nor has any text, so only the edge can be seen
   auto check = [] (QWidget *widget) {
      return standsOut (widget->grab ().toImage ());
   };

   QVERIFY2 (check (&box) > 60, qPrintable (QString::number (check (&box))));
   QVERIFY2 (check (&button) > 60,
             qPrintable (QString::number (check (&button))));

   int out = standsOut (table.viewport ()->grab (table.visualItemRect (item))
                           .toImage ());

   QVERIFY2 (out > 60, qPrintable (QString::number (out)));
}


static QByteArray contents(const QString &path)
{
   QFile f(path);

   return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}


static void writeFile(const QString &path, const QByteArray &data)
{
   QFile f(path);

   QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
   f.write(data);
}


void TestUtils::testReplaceFile()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString to = tmp.path() + "/stack.max";
   const QString from = tmp.path() + "/.stack.max.new";
   QString error;

   // in place of an existing file
   writeFile(to, "old");
   writeFile(from, "new");
   QVERIFY(utilReplaceFile(from, to, &error));
   QCOMPARE(contents(to), QByteArray("new"));
   QVERIFY(!QFile::exists(from));

   // where there is no file yet
   QVERIFY(QFile::remove(to));
   writeFile(from, "first");
   QVERIFY(utilReplaceFile(from, to, &error));
   QCOMPARE(contents(to), QByteArray("first"));

   // nothing to put in place: the file is left as it is
   QVERIFY(!utilReplaceFile(tmp.path() + "/nosuch", to, &error));
   QVERIFY(!error.isEmpty());
   QCOMPARE(contents(to), QByteArray("first"));

#ifndef Q_OS_WIN
   /* the file is replaced, not removed and then renamed: something
      which had the old one open still reads the old one */
   writeFile(from, "second");
   QFile held(to);
   QVERIFY(held.open(QIODevice::ReadOnly));
   QVERIFY(utilReplaceFile(from, to, &error));
   QCOMPARE(held.readAll(), QByteArray("first"));
   QCOMPARE(contents(to), QByteArray("second"));
#endif
}


void TestUtils::testIoStats()
{
   IoStats::reset();

   // something read before the action starts is not part of it
   IoStats::read("/papers/one.max", 4096);

   IoMeasure measure;
   QVERIFY(!measure.isActive());
   measure.start("opening");
   QVERIFY(measure.isActive());
   QCOMPARE(measure.what(), QString("opening"));

   IoStats::opened("/papers/one.max");
   IoStats::read("/papers/one.max", 1000);
   IoStats::read("/papers/one.max", 500);
   IoStats::spent("/papers/one.max", 25);
   IoStats::opened("/papers/two.pdf");
   IoStats::read("/papers/two.pdf", 3000);
   IoStats::wrote("/papers/.paperdesk", 120);

   // each file has what was counted for it, and the totals have it all
   IoStats::Counts one = IoStats::forPath("/papers/one.max");
   QCOMPARE(one.readBytes, qint64(5596));
   QCOMPARE(one.reads, qint64(3));
   QCOMPARE(one.opens, qint64(1));
   QCOMPARE(one.ms, qint64(25));
   QCOMPARE(IoStats::total().readBytes, qint64(8596));
   QCOMPARE(IoStats::total().writeBytes, qint64(120));

   // the action has what was counted since it started
   IoStats::Counts got = measure.counts();
   QCOMPARE(got.readBytes, qint64(4500));
   QCOMPARE(got.reads, qint64(3));
   QCOMPARE(got.writeBytes, qint64(120));
   QCOMPARE(got.writes, qint64(1));
   QCOMPARE(got.opens, qint64(2));
   QHash<QString, IoStats::Counts> files = measure.byPath();
   QCOMPARE(files.size(), 3);
   QCOMPARE(files["/papers/one.max"].readBytes, qint64(1500));
   QCOMPARE(files["/papers/one.max"].reads, qint64(2));

   QCOMPARE(IoStats::describe(files["/papers/one.max"]),
            QString("read 1.5 KB in 2 reads, 1 opens, 25 ms"));
   QCOMPARE(IoStats::describe(files["/papers/.paperdesk"]),
            QString("read 0 B in 0 reads, wrote 120 B in 1 writes, "
                    "0 opens"));

   // the files which cost most, by what was read and by time taken
   QStringList lines = measure.report().split('\n');
   QVERIFY2(lines.value(0).startsWith("opening: 3 files in "),
            qPrintable(lines.value(0)));
   QVERIFY(lines.value(0).endsWith(" ms: read 4.5 KB in 3 reads, "
                                   "wrote 120 B in 1 writes, 2 opens, "
                                   "25 ms"));
   QCOMPARE(lines.mid(1), QStringList({
      "  most read:",
      "    two.pdf: read 3.0 KB in 1 reads, 1 opens",
      "    one.max: read 1.5 KB in 2 reads, 1 opens, 25 ms",
      "  slowest:",
      "    one.max: read 1.5 KB in 2 reads, 1 opens, 25 ms"}));

   // and a later action starts from nothing
   IoMeasure later;
   later.start("later");
   QVERIFY(later.counts().isEmpty());
   QVERIFY(later.byPath().isEmpty());

   QCOMPARE(IoStats::size(812), QString("812 B"));
   QCOMPARE(IoStats::size(3200), QString("3.2 KB"));
   QCOMPARE(IoStats::size(1400000), QString("1.4 MB"));
   QCOMPARE(IoStats::size(2500000000LL), QString("2.50 GB"));

   IoStats::reset();
   QVERIFY(IoStats::total().isEmpty());
   QVERIFY(IoStats::byPath().isEmpty());
}
