#include <QBuffer>
#include <QElapsedTimer>
#include <QPainter>
#include <QtConcurrent>
#include <QSet>
#include <QTextStream>
#include <QThread>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest/QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <cstring>
#include <utility>

#include "backend.h"
#include "desk.h"
#include "err.h"
#include "file.h"
#include "filejpeg.h"
#include "filemax.h"
#include "fileother.h"
#include "filepdf.h"
#include "imageadjust.h"
#include "iostats.h"
#include "mainwidget.h"
#include "ocrpage.h"
#include "pagecover.h"

#include "pdfio.h"   // for Poppler, for Qt 5 or 6

#include "op.h"
#include "paperstack.h"

#include <memory>

#include "../imagetrim.h"
#include "test_file.h"

QString TestFile::copyFixture(const QString &name, const QString &destDir)
{
   const QString src = testSrc + "/" + name;
   const QString dst = destDir + "/" + name;
   if (!QFile::copy(src, dst))
      return QString();
   return dst;
}

void TestFile::testAccentedNames()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());

   /* a system can have a code page which lacks some characters, and poppler
      goes by that, so the PDF has only an accent */
   const QString accent = QString::fromUtf8("Caf\xc3\xa9");
   const QString other = QString::fromUtf8("\xce\xa9 \xe6\x97\xa5\xe6\x9c\xac");

   if (QFile::decodeName(QFile::encodeName(accent)) != accent)
      QSKIP("this system cannot name a file with an accent");

   const QString dir = tmp.path() + "/" + accent + "/";
   QVERIFY(QDir().mkpath(dir));

   bool wide = true;
#ifndef Q_OS_WIN
   wide = QFile::decodeName(QFile::encodeName(other)) == other;
#endif
   const QString max_name = (wide ? other : accent) + ".max";
   const QString pdf_name = accent + ".pdf";

   QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + max_name));
   QVERIFY(QFile::copy(testSrc + "/testpdf.pdf", dir + pdf_name));

   Filemax plain(testSrc + "/", "testfile.max", nullptr);
   Filemax max(dir, max_name, nullptr);

   QVERIFY(!plain.load());
   err_info *err = max.load();
   QVERIFY2(!err, err ? err->errstr : "");
   QCOMPARE(max.pagecount(), plain.pagecount());

   // one can be made there too, and is where it says
   Filemax made(dir, accent + " new.max", nullptr);

   QVERIFY(!made.create());
   QVERIFY(!made.stackItem(&max));
   QVERIFY(QFile::exists(dir + accent + " new.max"));

   Filemax again(dir, accent + " new.max", nullptr);

   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), plain.pagecount());

   // a PDF is read by one library, and changed by another
   Filepdf pdf(dir, pdf_name, nullptr);

   err = pdf.load();
   QVERIFY2(!err, err ? err->errstr : "");

   const int pages = pdf.pagecount();

   QVERIFY(pages > 1);

   QBitArray gone(pages);
   QByteArray info;
   int count;

   gone.setBit(0);
   err = pdf.removePages(gone, info, count);
   QVERIFY2(!err, err ? err->errstr : "");

   Filepdf less(dir, pdf_name, nullptr);

   QVERIFY(!less.load());
   QCOMPARE(less.pagecount(), pages - 1);

   // a message gives the name as it is
   Filemax lost(dir, "none.max", nullptr);

   err = lost.load();
   QVERIFY(err);
   QVERIFY2(QString::fromLocal8Bit(err->errstr).contains(accent),
            err->errstr);
}

void TestFile::testTypeFromName()
{
   QCOMPARE(File::typeFromName("scan.max"), File::Type_max);
   QCOMPARE(File::typeFromName("scan.MAX"), File::Type_max);
   QCOMPARE(File::typeFromName("scan.pdf"), File::Type_pdf);
   QCOMPARE(File::typeFromName("scan.PDF"), File::Type_pdf);
   QCOMPARE(File::typeFromName("photo.jpg"), File::Type_jpeg);
   QCOMPARE(File::typeFromName("photo.JPEG"), File::Type_jpeg);
   QCOMPARE(File::typeFromName("scan.tiff"), File::Type_other);
   QCOMPARE(File::typeFromName("noext"), File::Type_other);
   QCOMPARE(File::typeFromName("/path/with/dots.in.dir/scan.pdf"),
            File::Type_pdf);
}

void TestFile::testTypeNameAndExt()
{
   // Names returned for the display layer
   QCOMPARE(File::typeName(File::Type_other), QStringLiteral("Other"));
   QCOMPARE(File::typeName(File::Type_max), QStringLiteral("Max"));
   QCOMPARE(File::typeName(File::Type_pdf), QStringLiteral("PDF"));
   QCOMPARE(File::typeName(File::Type_jpeg), QStringLiteral("JPEG"));

   // Type_other has no extension; the other three round-trip through
   // typeFromName
   QCOMPARE(File::typeExt(File::Type_other), QString());
   QCOMPARE(File::typeExt(File::Type_max), QStringLiteral(".max"));
   QCOMPARE(File::typeExt(File::Type_pdf), QStringLiteral(".pdf"));
   QCOMPARE(File::typeExt(File::Type_jpeg), QStringLiteral(".jpg"));

   for (int t = File::Type_max; t < File::Type_count; t++) {
      File::e_type type = static_cast<File::e_type>(t);
      QString name = "x" + File::typeExt(type);
      QCOMPARE(File::typeFromName(name), type);
   }
}

void TestFile::testEnvNames()
{
   for (int i = 0; i < File::Env_count; i++) {
      File::e_env env = static_cast<File::e_env>(i);
      QString name = File::envToName(env);
      QVERIFY(!name.isEmpty());
      QCOMPARE(File::envFromName(name), env);
   }
   QCOMPARE(File::envFromName("not-a-real-env"), File::Env_count);
}

void TestFile::testPageNumberCodec()
{
   QString base, ext;
   int page = -1;

   // _p1 maps to page 0 (codec is 1-based on disk, 0-based in memory)
   QVERIFY(File::decodePageNumber("scan_p1.max", base, page, ext));
   QCOMPARE(base, QStringLiteral("scan"));
   QCOMPARE(page, 0);
   QCOMPARE(ext, QStringLiteral("max"));

   QVERIFY(File::decodePageNumber("scan_p42.pdf", base, page, ext));
   QCOMPARE(base, QStringLiteral("scan"));
   QCOMPARE(page, 41);
   QCOMPARE(ext, QStringLiteral("pdf"));

   // No _pN marker
   QVERIFY(!File::decodePageNumber("scan.max", base, page, ext));

   // Out-of-range page numbers are rejected
   QVERIFY(!File::decodePageNumber("scan_p0.max", base, page, ext));
   QVERIFY(!File::decodePageNumber("scan_p99999.max", base, page, ext));

   // Round-trip via a File object (encode needs a type and base)
   File *f = File::createFile("/tmp", "round_p1.pdf", nullptr, File::Type_pdf);
   QVERIFY(f);
   QCOMPARE(f->encodePageNumber("round", 0), QStringLiteral("round_p1.pdf"));
   QCOMPARE(f->encodePageNumber("round", 41), QStringLiteral("round_p42.pdf"));
   delete f;
}

void TestFile::testExtMatchesType()
{
   File *pdf = File::createFile("/tmp", "x.pdf", nullptr, File::Type_pdf);
   QVERIFY(pdf);
   QVERIFY(pdf->extMatchesType("pdf"));
   QVERIFY(pdf->extMatchesType("PDF"));
   QVERIFY(!pdf->extMatchesType("max"));
   delete pdf;

   File *jpg = File::createFile("/tmp", "x.jpg", nullptr, File::Type_jpeg);
   QVERIFY(jpg);
   QVERIFY(jpg->extMatchesType("jpg"));
   QVERIFY(jpg->extMatchesType("jpeg"));
   QVERIFY(!jpg->extMatchesType("pdf"));
   delete jpg;
}

void TestFile::testNotImpl()
{
   err_info *err = File::not_impl();
   QVERIFY(err);
   QCOMPARE(err->errnum, ERR_no_available_for_this_file_type);
}

void TestFile::testCreateFileDispatch()
{
   const QString dir = QStringLiteral("/tmp/");

   struct Case {
      const char *fname;
      File::e_type type;
      const char *cls;
   } cases[] = {
      { "x.max",   File::Type_max,   "Filemax"   },
      { "x.pdf",   File::Type_pdf,   "Filepdf"   },
      { "x.jpg",   File::Type_jpeg,  "Filejpeg"  },
      { "x.bin",   File::Type_other, "Fileother" },
   };

   for (const Case &c : cases) {
      File *f = File::createFile(dir, c.fname, nullptr, c.type);
      QVERIFY2(f, c.fname);
      QCOMPARE(f->type(), c.type);
      QCOMPARE(QString(f->metaObject()->className()), QString(c.cls));

      QCOMPARE(f->filename(), QString(c.fname));
      QCOMPARE(f->pathname(), dir + c.fname);
      QCOMPARE(f->ext(), QString(".") + QFileInfo(c.fname).suffix());

      // .max strips its extension to form the basename; the others keep it
      QString expectBase = (c.type == File::Type_max)
         ? QFileInfo(c.fname).completeBaseName()
         : QString(c.fname);
      QCOMPARE(f->basename(), expectBase);

      delete f;
   }
}

void TestFile::testFixtureMetadata()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // --- testfile.max ---
   {
      QString path = copyFixture("testfile.max", tmp.path());
      QVERIFY(!path.isEmpty());

      Filemax *f = new Filemax(dir, "testfile.max", nullptr);
      QVERIFY(f->load() == nullptr);
      QVERIFY(f->pagecount() > 0);
      // load() stat()s the file into the inherited _size; the chunk-based
      // getSize() is only meaningful after the file's internal structures
      // have been walked, so don't pin it here.
      QCOMPARE(f->size(), int(QFileInfo(path).size()));

      QString title;
      QVERIFY(f->getPageTitle(0, title) == nullptr);
      // Title is allowed to be empty, but the call must not error.

      QString annot;
      QVERIFY(f->getAnnot(File::Annot_author, annot) == nullptr);

      delete f;
   }

   // --- testpdf.pdf ---
   {
      QString path = copyFixture("testpdf.pdf", tmp.path());
      QVERIFY(!path.isEmpty());

      Filepdf *f = new Filepdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(f->load() == nullptr);
      QVERIFY(f->pagecount() >= 1);

      QString annot;
      QVERIFY(f->getAnnot(File::Annot_author, annot) == nullptr);

      delete f;
   }

   // --- colour_plasma.jpg ---
   {
      QString path = copyFixture("colour_plasma.jpg", tmp.path());
      QVERIFY(!path.isEmpty());

      Filejpeg *f = new Filejpeg(dir, "colour_plasma.jpg", nullptr);
      QVERIFY(f->load() == nullptr);
      QCOMPARE(f->pagecount(), 1);
      QVERIFY(f->getSize() > 0);

      delete f;
   }

   // --- Fileother: any file we don't natively understand ---
   {
      QString path = dir + "stub.bin";
      QFile fp(path);
      QVERIFY(fp.open(QIODevice::WriteOnly));
      fp.write("not really a real file");
      fp.close();

      Fileother *f = new Fileother(dir, "stub.bin", nullptr);
      // Fileother::load returns not_impl unless _valid is already set,
      // and exposes a fixed pagecount/size of 0 — pin both.
      QCOMPARE(f->pagecount(), 1);
      QCOMPARE(f->getSize(), 0);

      QString annot;
      QVERIFY(f->getAnnot(File::Annot_author, annot) == nullptr);
      QVERIFY(annot.isEmpty());

      delete f;
   }
}

void TestFile::testEncodeDecode()
{
   File *f = File::createFile("/tmp/", "round.pdf", nullptr, File::Type_pdf);
   QVERIFY(f);

   f->setPos(QPoint(123, 456));
   f->setPagenum(2);
   f->setPreviewMaxsize(QSize(80, 100));
   f->setTitleMaxsize(QSize(40, 12));
   f->setPagenameMaxsize(QSize(50, 14));

   QString encoded;
   {
      QTextStream out(&encoded);
      f->encodeFile(out);
   }
   QVERIFY(encoded.contains("round.pdf="));

   // Decode the comma-separated payload (everything after the '=')
   int eq = encoded.indexOf('=');
   QVERIFY(eq > 0);
   QString line = encoded.mid(eq + 1).trimmed();

   File *g = File::createFile("/tmp/", "round.pdf", nullptr, File::Type_pdf);
   QVERIFY(g);
   g->decodeFile(line, true);

   QCOMPARE(g->pos(), QPoint(123, 456));
   QCOMPARE(g->pagenum(), 2);
   QCOMPARE(g->previewMaxsize(), QSize(80, 100));
   QCOMPARE(g->titleMaxsize(), QSize(40, 12));
   QCOMPARE(g->pagenameMaxsize(), QSize(50, 14));

   delete f;
   delete g;
}

void TestFile::testGetImage()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // --- Filemax ---
   {
      QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
      Filemax *f = new Filemax(dir, "testfile.max", nullptr);
      QVERIFY(f->load() == nullptr);

      QImage img;
      QSize size, trueSize;
      int bpp = 0;
      QVERIFY(f->getImage(0, false, img, size, trueSize, bpp, false) == nullptr);
      QVERIFY(!img.isNull());
      QVERIFY(size.width() > 0 && size.height() > 0);
      QCOMPARE(img.size(), trueSize);
      QVERIFY(bpp == 1 || bpp == 8 || bpp == 24);
      delete f;
   }

   // --- Filepdf ---
   {
      QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());
      Filepdf *f = new Filepdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(f->load() == nullptr);

      QImage img;
      QSize size, trueSize;
      int bpp = 0;
      QVERIFY(f->getImage(0, false, img, size, trueSize, bpp, false) == nullptr);
      QVERIFY(!img.isNull());
      QVERIFY(size.width() > 0 && size.height() > 0);
      QCOMPARE(img.size(), size);
      QCOMPARE(size, trueSize);
      delete f;
   }

   // --- Filejpeg colour ---
   {
      QVERIFY(!copyFixture("colour_plasma.jpg", tmp.path()).isEmpty());
      Filejpeg *f = new Filejpeg(dir, "colour_plasma.jpg", nullptr);
      QVERIFY(f->load() == nullptr);

      QImage img;
      QSize size, trueSize;
      int bpp = 0;
      QVERIFY(f->getImage(0, false, img, size, trueSize, bpp, false) == nullptr);
      QCOMPARE(img.size(), QSize(2400, 3300));
      QCOMPARE(size, QSize(2400, 3300));
      QCOMPARE(trueSize, size);
      // Loaded as a colour image — Qt may pick 24 or 32 bpp
      QVERIFY(bpp == 24 || bpp == 32);
      delete f;
   }

   // --- Filejpeg greyscale ---
   {
      QVERIFY(!copyFixture("greyscale_gradient.jpg", tmp.path()).isEmpty());
      Filejpeg *f = new Filejpeg(dir, "greyscale_gradient.jpg", nullptr);
      QVERIFY(f->load() == nullptr);

      QImage img;
      QSize size, trueSize;
      int bpp = 0;
      QVERIFY(f->getImage(0, false, img, size, trueSize, bpp, false) == nullptr);
      QCOMPARE(img.size(), QSize(2400, 3300));
      QVERIFY(bpp == 8 || bpp == 24 || bpp == 32);
      delete f;
   }

   // --- Fileother: getImage is not implemented ---
   {
      QFile fp(dir + "stub.bin");
      QVERIFY(fp.open(QIODevice::WriteOnly));
      fp.write("hi");
      fp.close();

      Fileother *f = new Fileother(dir, "stub.bin", nullptr);
      QImage img;
      QSize size, trueSize;
      int bpp = 0;
      err_info *err = f->getImage(0, false, img, size, trueSize, bpp, false);
      QVERIFY(err);
      QCOMPARE(err->errnum, ERR_no_available_for_this_file_type);
      delete f;
   }
}

void TestFile::testGetPreviewPixmap()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // Filejpeg downscales by /24
   {
      QVERIFY(!copyFixture("colour_plasma.jpg", tmp.path()).isEmpty());
      Filejpeg *f = new Filejpeg(dir, "colour_plasma.jpg", nullptr);
      QVERIFY(f->load() == nullptr);

      QPixmap pix;
      QVERIFY(f->getPreviewPixmap(0, pix, false) == nullptr);
      QVERIFY(!pix.isNull());
      // /24 on the 2400x3300 fixture (height rounds up under KeepAspectRatio)
      QCOMPARE(pix.size(), QSize(100, 138));
      delete f;
   }

   // Filepdf renders at DPI/24 so the preview is much smaller than the full
   // page; pin only that it's non-null and notably smaller than the full image
   {
      QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());
      Filepdf *f = new Filepdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(f->load() == nullptr);

      QImage full;
      QSize fullSize, fullTrue;
      int bpp = 0;
      QVERIFY(f->getImage(0, false, full, fullSize, fullTrue, bpp, false)
              == nullptr);

      QPixmap pix;
      QVERIFY(f->getPreviewPixmap(0, pix, false) == nullptr);
      QVERIFY(!pix.isNull());
      QVERIFY(pix.width() < fullSize.width());
      QVERIFY(pix.height() < fullSize.height());
      delete f;
   }
}

void TestFile::testFileotherSetThumbnail()
{
   Fileother *f = new Fileother("/tmp/", "stub.bin", nullptr);

   // No thumbnail yet → generic placeholder is returned, but the call must
   // succeed.
   QPixmap placeholder = f->pixmap(false);
   QVERIFY(!placeholder.isNull());

   // Inject a recognisable pixmap and verify pixmap() returns it verbatim.
   QPixmap inject(32, 16);
   inject.fill(Qt::red);
   f->setThumbnail(inject);

   QPixmap got = f->pixmap(false);
   QCOMPARE(got.size(), QSize(32, 16));
   QCOMPARE(got.toImage(), inject.toImage());

   delete f;
}

void TestFile::testFileotherMutationsNotImpl()
{
   Fileother *f = new Fileother("/tmp/", "stub.bin", nullptr);

   QBitArray bits(1);
   QByteArray del;
   int count = 0;

   // addPage, removePages, restorePages, unstackPages, stackStack all return
   // not_impl with the canonical errnum
   err_info *err = f->addPage(nullptr, false);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   err = f->removePages(bits, del, count);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   err = f->restorePages(bits, del, count);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   err = f->unstackPages(0, 1, false, nullptr);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   err = f->stackStack(nullptr);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   // duplicate signals 'not supported' rather than erroring — pin both.
   // Operation has a static receiver that earlier suites (Dirview) may have
   // pointed at a now-destroyed widget; clear it so emit-on-construct does
   // not crash here.
   Operation::setReceiver(nullptr);
   File *fnew = nullptr;
   bool supported = true;
   Operation op("duptest", 1, nullptr);
   QString uniq = "x";
   err = f->duplicate(fnew, File::Type_other, uniq, 0, op, supported);
   QVERIFY(err == nullptr);
   QVERIFY(!supported);

   delete f;
}

void TestFile::testSupportsJpeg()
{
   File *pdf = File::createFile("/tmp/", "x.pdf", nullptr, File::Type_pdf);
   File *max = File::createFile("/tmp/", "x.max", nullptr, File::Type_max);
   File *jpg = File::createFile("/tmp/", "x.jpg", nullptr, File::Type_jpeg);
   File *oth = File::createFile("/tmp/", "x.bin", nullptr, File::Type_other);

   QVERIFY(pdf->supportsJpeg());
   QVERIFY(!max->supportsJpeg());
   QVERIFY(!jpg->supportsJpeg());
   QVERIFY(!oth->supportsJpeg());

   // a .max keeps a page given as a JPEG, though it makes no others so
   QVERIFY(pdf->keepsJpeg());
   QVERIFY(max->keepsJpeg());
   QVERIFY(!jpg->keepsJpeg());
   QVERIFY(!oth->keepsJpeg());

   // The base addPageJpeg returns not_impl; subclasses that don't override
   // inherit that.  Use Filejpeg to prove the fallback path is wired up.
   err_info *err = jpg->addPageJpeg(QByteArray(), 1, 1, false);
   QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);

   // and a .max turns away a JPEG with nothing in it
   err = max->addPageJpeg(QByteArray(), 1, 1, false);
   QVERIFY(err);

   delete pdf;
   delete max;
   delete jpg;
   delete oth;
}

void TestFile::testStackItemTypeMismatch()
{
   // stackItem is the public funnel for stacking: it must reject mixed
   // types before calling into the subclass stackStack (which would not
   // know how to consume foreign Filepages).  All the desk-level stack
   // operations go through this check.
   File *pdf = File::createFile("/tmp/", "x.pdf", nullptr, File::Type_pdf);
   File *jpg = File::createFile("/tmp/", "x.jpg", nullptr, File::Type_jpeg);

   err_info *err = pdf->stackItem(jpg);
   QVERIFY(err);
   QCOMPARE(err->errnum, ERR_cannot_stack_type_onto_type2);

   delete pdf;
   delete jpg;
}

void TestFile::testCacheBoundaryReads()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QString path = copyFixture("testfile.max", tmp.path());
   QVERIFY(!path.isEmpty());

   QFile raw(path);
   QVERIFY(raw.open(QIODevice::ReadOnly));
   QByteArray bytes = raw.readAll();
   QVERIFY(bytes.size() > 3 * 4096 + 4200);

   Filemax f(dir, "testfile.max", nullptr);
   QVERIFY(f.load() == nullptr);
   QVERIFY(f.ensure_open() == nullptr);

   auto hw_at = [&bytes](int pos) {
      return int(quint8(bytes[pos]) | quint8(bytes[pos + 1]) << 8);
   };
   auto word_at = [&bytes](int pos) {
      return int(quint32(quint8(bytes[pos]))
                 | quint32(quint8(bytes[pos + 1])) << 8
                 | quint32(quint8(bytes[pos + 2])) << 16
                 | quint32(quint8(bytes[pos + 3])) << 24);
   };

   /* getword() and gethw() read through a 4KB cache window which has a
      few bytes of padding on the end. A read which straddles the end
      of the window's valid data must reload the cache rather than
      returning padding bytes, which are not file data. Seed the window
      at a known start, then read across its boundary, checking every
      value against the raw file bytes */
   for (int window = 0; window <= 2 * 4096; window += 4096)
      for (int off = 4090; off <= 4096; off++) {
         int pos = window + off;

         f.gethw(window);   // make the cache window start at 'window'
         QCOMPARE(f.getword(pos), word_at(pos));

         f.gethw(window);
         QCOMPARE(f.gethw(pos), hw_at(pos));
      }

   // a halfword at the very end of the file can still be read
   QCOMPARE(f.gethw(bytes.size() - 2), hw_at(bytes.size() - 2));
}

//! Check two images are the same size and nearly identical in content,
//! allowing for JPEG recompression loss
static bool nearlySame(const QImage &a, const QImage &b)
{
   if (a.size() != b.size())
      return false;

   QImage ga = a.convertToFormat(QImage::Format_Grayscale8);
   QImage gb = b.convertToFormat(QImage::Format_Grayscale8);
   qint64 total = 0;
   int count = 0;

   for (int y = 0; y < ga.height(); y += 13) {
      const uchar *pa = ga.constScanLine(y);
      const uchar *pb = gb.constScanLine(y);
      for (int x = 0; x < ga.width(); x += 13, count++)
         total += qAbs(int(pa[x]) - int(pb[x]));
   }
   return count && total / count < 8;
}

void TestFile::testTransformKeepsDpi()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   // record a resolution which is different across and down
   QImage image;
   QSize size, trueSize;
   int bpp;
   QPoint dpi;
   page_info *info;

   QVERIFY(!max.find_page(0, info));
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QVERIFY(!max.store_image(*info, 0, image, QPoint(200, 100)));
   QVERIFY(!max.page_dpi(0, dpi));
   QCOMPARE(dpi, QPoint(200, 100));

   // a quarter turn swaps them; a mirror does not
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   QVERIFY(!max.page_dpi(0, dpi));
   QCOMPARE(dpi, QPoint(100, 200));
   QVERIFY(!max.transformPage(0, File::Transform_hflip));
   QVERIFY(!max.page_dpi(0, dpi));
   QCOMPARE(dpi, QPoint(100, 200));
}

void TestFile::testCropPageMax()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage orig, image, other;
   QSize origSize, size, trueSize;
   int bpp, pages = max.pagecount();
   QString title_before, title;

   QVERIFY(!max.getImage(0, false, orig, origSize, trueSize, bpp, false));
   QVERIFY(!max.getPageTitle(0, title_before));
   QVERIFY(!max.getImage(4, false, other, size, trueSize, bpp, false));

   QByteArray undo;
   QVERIFY(!max.cropPage(0, QRectF(0.25, 0.5, 0.5, 0.25), undo));
   QVERIFY(!undo.isEmpty());
   QCOMPARE(max.pagecount(), pages);

   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, Imagetrim::areaToRect(origSize,
                                        QRectF(0.25, 0.5, 0.5, 0.25)).size());
   QVERIFY(nearlySame(image,
                      orig.copy(Imagetrim::areaToRect(origSize,
                                 QRectF(0.25, 0.5, 0.5, 0.25)))));

   // the rest of the stack and the page's details are left alone
   QVERIFY(!max.getPageTitle(0, title));
   QCOMPARE(title, title_before);
   QImage same;
   QVERIFY(!max.getImage(4, false, same, size, trueSize, bpp, false));
   QCOMPARE(same, other);

   // the preview is of the cropped page
   QSize preview;
   QVERIFY(!max.getPreviewInfo(0, preview, bpp));
   QVERIFY(preview.width() < origSize.width() / 2);

   // undo returns exactly what was stored
   QVERIFY(!max.uncropPage(0, undo));
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, origSize);
   QCOMPARE(image, orig);
   QVERIFY(!max.getPageTitle(0, title));
   QCOMPARE(title, title_before);

   // cropping to the whole page changes nothing
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 1, 1), undo));
   QVERIFY(undo.isEmpty());
}

void TestFile::testCropPageText()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QSize whole, trueSize;
   int bpp, image_size, compressed;
   QDateTime stamp;

   QVERIFY(!max.getImageInfo(0, whole, trueSize, bpp, image_size,
                             compressed, stamp));

   // one word in the top-left quarter, and one outside it
   OcrPage ocr, got;
   QRect quarter = Imagetrim::areaToRect(whole, QRectF(0, 0, 0.5, 0.5));

   ocr.size = whole;
   ocr.words << OcrWord{QRect(10, 10, 80, 30), "invoice", 90, 0, 0}
             << OcrWord{QRect(whole.width() - 100, whole.height() - 50,
                              80, 30), "total", 90, 1, 0};
   QVERIFY(!max.putPageOcr(0, ocr));

   QByteArray undo;
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 0.5), undo));
   QVERIFY(!max.getPageOcr(0, got));
   QCOMPARE(got.size, quarter.size());
   QCOMPARE(got.words.size(), 1);
   QCOMPARE(got.words[0].text, QString("invoice"));
   QString text;
   QVERIFY(!max.getPageText(0, text));
   QCOMPARE(text, QString("invoice"));

   // words read from the cropped page are kept for the whole page
   OcrPage again;
   again.size = quarter.size();
   again.words << OcrWord{QRect(20, 20, 80, 30), "receipt", 90, 0, 0};
   QVERIFY(!max.putPageOcr(0, again));
   QVERIFY(!max.getPageOcr(0, got));
   QCOMPARE(got, again);

   QVERIFY(!max.uncropPage(0, undo));
   QVERIFY(!max.getPageOcr(0, got));
   QCOMPARE(got.size, whole);
   QCOMPARE(got.words.size(), 1);
   QCOMPARE(got.words[0].box, QRect(20, 20, 80, 30));

   // undo brings back the words read before the crop, in full
   QVERIFY(!max.putPageOcr(0, ocr));
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 0.5), undo));
   QVERIFY(!max.uncropPage(0, undo));
   QVERIFY(!max.getPageOcr(0, got));
   QCOMPARE(got, ocr);
}

void TestFile::testCropKeepsPage()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   QString fname = tmp.path() + "/testfile.max";
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage orig, image;
   QSize whole, size, trueSize;
   int bpp;
   QRect rect;

   QVERIFY(!max.getImage(0, false, orig, whole, trueSize, bpp, false));
   QVERIFY(!max.getPageCrop(0, rect));
   QVERIFY(rect.isNull());
   qint64 bytes = QFileInfo(fname).size();

   // the page shows exactly the part kept, without being encoded again
   QByteArray undo, undo2;
   QRectF area(0.25, 0.5, 0.5, 0.25);
   QRect first = Imagetrim::areaToRect(whole, area);

   QVERIFY(!max.cropPage(0, area, undo));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, first);
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, first.size());
   QCOMPARE(image.convertToFormat(orig.format()), orig.copy(first));

   // and the file keeps only a few more bytes, not another image
   QVERIFY(QFileInfo(fname).size() < bytes + 4096);

   // cropping again crops what is shown
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 0.5), undo2));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect.topLeft(), first.topLeft());
   QCOMPARE(rect.size(), Imagetrim::areaToRect(first.size(),
                                               QRectF(0, 0, 0.5, 0.5)).size());
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image.convertToFormat(orig.format()), orig.copy(rect));

   // the preview is cropped too
   QSize preview;
   QImage small;
   QVERIFY(!max.getPreviewInfo(0, preview, bpp));
   QVERIFY(!max.getPreviewImage(0, small, false));
   QCOMPARE(small.size(), preview);
   QVERIFY(preview.width() < whole.width() / 8);

   // the crop is no property to copy, and stays when they are changed
   QMap<QString, QString> props;
   QVERIFY(!max.getPageProps(0, props));
   QVERIFY(!props.contains("crop"));
   props.insert("note", "kept");
   props.insert("crop", "0,0,5,5");
   QVERIFY(!max.putPageProps(0, props));
   QVERIFY(!max.getPageProps(0, props));
   QCOMPARE(props, (QMap<QString, QString> {{"note", "kept"}}));
   QRect still;
   QVERIFY(!max.getPageCrop(0, still));
   QCOMPARE(still, rect);

   // each crop is undone in turn, back to the whole page
   QVERIFY(!max.uncropPage(0, undo2));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, first);
   QVERIFY(!max.uncropPage(0, undo));
   QVERIFY(!max.getPageCrop(0, rect));
   QVERIFY(rect.isNull());
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image, orig);

   // which is how it is when the file is read again
   Filemax again(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(again.load() == nullptr);
   QVERIFY(!again.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image, orig);
   QVERIFY(!again.getPageProps(0, props));
   QCOMPARE(props.value("note"), QString("kept"));

   // each kind of page in the stack is cropped exactly
   QSet<int> depths;

   for (int i = 0; i < again.pagecount(); i++) {
      QVERIFY(!again.getImage(i, false, orig, whole, trueSize, bpp, false));
      orig = orig.copy(QRect(QPoint(0, 0), whole));
      depths << bpp;
      QVERIFY(!again.cropPage(i, QRectF(0.3, 0.1, 0.4, 0.6), undo));
      QVERIFY(!again.getPageCrop(i, rect));
      QVERIFY(!again.getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, rect.size());
      QCOMPARE(trueSize, rect.size());
      QCOMPARE(image.size(), rect.size());
      QCOMPARE(image.convertToFormat(QImage::Format_RGB32),
               orig.copy(rect).convertToFormat(QImage::Format_RGB32));
   }
   QVERIFY(depths.contains(1) && depths.contains(24));
}

void TestFile::testCropTurn()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage orig, shown, image;
   QSize whole, size, trueSize;
   int bpp;
   QByteArray undo;
   QRect rect;

   QVERIFY(!max.getImage(0, false, orig, whole, trueSize, bpp, false));
   QVERIFY(!max.cropPage(0, QRectF(0.1, 0.2, 0.5, 0.3), undo));
   QVERIFY(!max.getImage(0, false, shown, size, trueSize, bpp, false));

   // turned, the page shows the same part, turned
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, shown.size().transposed());
   QVERIFY(nearlySame(image, File::transformImage(shown,
                                                  File::Transform_rotate90)));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect.size(), shown.size().transposed());

   // and turned back, it is where it was
   QVERIFY(!max.transformPage(0, File::Transform_rotate270));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, Imagetrim::areaToRect(whole, QRectF(0.1, 0.2, 0.5, 0.3)));
}

void TestFile::testRecrop()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage orig, image;
   QSize whole, size, trueSize;
   int bpp;
   QByteArray undo, undo2, undo3;
   QRect rect;
   const QRectF small(0.4, 0.4, 0.2, 0.2), big(0.2, 0.2, 0.6, 0.6);

   QVERIFY(!max.getImage(0, false, orig, whole, trueSize, bpp, false));
   QVERIFY(!max.cropPage(0, small, undo));

   // a cover on the part shown, its top-left quarter
   QMap<QString, QString> props;
   Pagecover cover = Pagecover::fromBox(QRectF(0, 0, 0.5, 0.5));
   cover.toProps(props);
   QVERIFY(!max.putPageProps(0, props));

   // cropped afresh, it shows more of the page than it did
   QVERIFY(!max.recropPage(0, big, undo2));
   QVERIFY(!undo2.isEmpty());
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, Imagetrim::areaToRect(whole, big));
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image.convertToFormat(orig.format()), orig.copy(rect));

   // the whole page is still there to be shown
   QVERIFY(!max.getWholeImage(0, image, size, trueSize, bpp));
   QCOMPARE(size, whole);
   QCOMPARE(image, orig);

   // and the cover is where it was on the page, on what is shown now
   QVERIFY(!max.getPageProps(0, props));
   Pagecover moved = Pagecover::fromProps(props);
   QCOMPARE(moved, cover.uncropped(small).cropped(big));

   // the same again changes nothing
   QByteArray none;
   QVERIFY(!max.recropPage(0, big, none));
   QVERIFY(none.isEmpty());

   // with no area, all of it is shown
   QVERIFY(!max.recropPage(0, QRectF(), undo3));
   QVERIFY(!max.getPageCrop(0, rect));
   QVERIFY(rect.isNull());
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image, orig);
   QVERIFY(!max.getPageProps(0, props));
   QCOMPARE(Pagecover::fromProps(props), cover.uncropped(small));

   // undone in turn, each crop and cover comes back
   QVERIFY(!max.uncropPage(0, undo3));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, Imagetrim::areaToRect(whole, big));
   QVERIFY(!max.uncropPage(0, undo2));
   QVERIFY(!max.getPageCrop(0, rect));
   QCOMPARE(rect, Imagetrim::areaToRect(whole, small));
   QVERIFY(!max.getPageProps(0, props));
   QCOMPARE(Pagecover::fromProps(props), cover);

   // every page of the stack at once
   QVERIFY(!max.cropPages(-1, small, undo));
   QVERIFY(!max.cropPages(-1, QRectF(), undo2, true));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getPageCrop(i, rect));
      QVERIFY(rect.isNull());
   }
   QVERIFY(!max.uncropPages(undo2));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getPageCrop(i, rect));
      QVERIFY(!rect.isNull());
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, rect.size());
   }
}

void TestFile::testCropCopy()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString dir = tmp.path() + "/";
   copyFixture("testfile.max", tmp.path());
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage shown, image;
   QSize size, trueSize;
   int bpp;
   QByteArray undo;
   QRect rect, crop;

   QVERIFY(!max.cropPage(0, QRectF(0.25, 0.25, 0.5, 0.5), undo));
   QVERIFY(!max.getPageCrop(0, crop));
   QVERIFY(!max.getImage(0, false, shown, size, trueSize, bpp, false));

   // a page drawn into another file is cropped once, not again
   std::unique_ptr<File> copy(File::createFile(dir, "copy.max", nullptr,
                                               File::Type_max));
   QVERIFY(copy);
   QVERIFY(!copy->create());
   Operation op("Copy", 0, 0);
   QVERIFY(!max.copyTo(copy.get(), 3, op, false, 0, 0));
   QVERIFY(!copy->load());
   QVERIFY(!copy->getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, shown.size());
   QVERIFY(!copy->getPageCrop(0, rect));
   QVERIFY(rect.isNull());

   // a page moved as it is keeps its whole image and its crop
   std::unique_ptr<File> moved(File::createFile(dir, "moved.max", nullptr,
                                                File::Type_max));
   QVERIFY(moved);
   QVERIFY(!moved->create());
   QVERIFY(!max.unstackPages(0, 1, false, moved.get()));
   QVERIFY(!moved->flush());
   QVERIFY(!moved->load());
   QVERIFY(!moved->getPageCrop(0, rect));
   QCOMPARE(rect, crop);
   QVERIFY(!moved->getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image, shown);
}

void TestFile::testCropPagesFit()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   Filemax max(tmp.path() + "/", "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QList<QSize> before;
   QImage image;
   QSize size, trueSize;
   int bpp;

   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      before << size;
   }

   // a proportion of every page, whatever size each one is
   QByteArray undo;
   QRectF area(0, 0, 0.5, 1);

   QVERIFY(!max.cropPages(-1, area, undo));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, Imagetrim::areaToRect(before[i], area).size());
   }
   QVERIFY(!max.uncropPages(undo));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, before[i]);
   }

   // fitting leaves each page no bigger than it was
   QVERIFY(!max.cropPages(-1, QRectF(), undo));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      QVERIFY(size.width() <= before[i].width());
      QVERIFY(size.height() <= before[i].height());
   }
   QVERIFY(!max.uncropPages(undo));
   for (int i = 0; i < max.pagecount(); i++) {
      QVERIFY(!max.getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, before[i]);
   }
}

void TestFile::testCropPageReload()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("testfile.max", tmp.path());
   const QString dir = tmp.path() + "/";

   QImage orig, image;
   QSize origSize, size, trueSize;
   int bpp;
   QByteArray undo;
   QString title_before, title;

   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);
      QVERIFY(!max.getImage(0, false, orig, origSize, trueSize, bpp, false));
      QVERIFY(!max.getPageTitle(0, title_before));
      QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 0.5), undo));
   }

   // a fresh load sees the crop, and undo still works
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, Imagetrim::areaToRect(origSize,
                                           QRectF(0, 0, 0.5, 0.5)).size());
      QVERIFY(!max.getPageTitle(0, title));
      QCOMPARE(title, title_before);
      QVERIFY(!max.uncropPage(0, undo));
   }

   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, origSize);
      QCOMPARE(image, orig);
      QVERIFY(!max.getPageTitle(0, title));
      QCOMPARE(title, title_before);
   }
}

void TestFile::testCropPageJpeg()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   copyFixture("colour_plasma.jpg", tmp.path());
   const QString path = tmp.path() + "/colour_plasma.jpg";

   QFile before(path);
   QVERIFY(before.open(QIODevice::ReadOnly));
   QByteArray original = before.readAll();
   before.close();

   Filejpeg jpeg(tmp.path() + "/", "colour_plasma.jpg", nullptr);
   QVERIFY(jpeg.load() == nullptr);

   QImage orig, image;
   QSize origSize, size, trueSize;
   int bpp;
   QByteArray undo;
   QRectF area(0, 0.5, 0.5, 0.5);

   QVERIFY(!jpeg.getImage(0, false, orig, origSize, trueSize, bpp, false));
   QVERIFY(!jpeg.cropPage(0, area, undo));
   QVERIFY(!jpeg.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, Imagetrim::areaToRect(origSize, area).size());

   QVERIFY(!jpeg.uncropPage(0, undo));
   QVERIFY(!jpeg.getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, origSize);

   QFile after(path);
   QVERIFY(after.open(QIODevice::ReadOnly));
   QCOMPARE(after.readAll(), original);
}

void TestFile::testCropPagePdf()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());

   // one PDF drawn by poppler and one whose scans are extracted directly
   for (const char *name : { "testpdf.pdf", "100pp.pdf" }) {
      copyFixture(name, tmp.path());
      Filepdf pdf(tmp.path() + "/", name, nullptr);
      QVERIFY(pdf.load() == nullptr);

      QImage orig, image;
      QSize origSize, size, trueSize, info, infoTrue;
      int bpp, image_size, compressed;
      QDateTime stamp;
      QByteArray undo;
      QRectF area(0.25, 0, 0.5, 0.5);

      QVERIFY(!pdf.getImage(0, false, orig, origSize, trueSize, bpp, false));
      QVERIFY(!pdf.cropPage(0, area, undo));
      QVERIFY(!undo.isEmpty());

      QVERIFY(!pdf.getImage(0, false, image, size, trueSize, bpp, false));
      QVERIFY2(qAbs(size.width() - origSize.width() / 2) <= 2,
               qPrintable(QString("%1: %2 of %3").arg(name)
                          .arg(size.width()).arg(origSize.width())));
      QVERIFY(qAbs(size.height() - origSize.height() / 2) <= 2);

      // the size reported without drawing the page agrees
      QVERIFY(!pdf.getImageInfo(0, info, infoTrue, bpp, image_size,
                                compressed, stamp));
      QVERIFY(qAbs(info.width() - size.width()) <= 2);
      QVERIFY(qAbs(info.height() - size.height()) <= 2);

      // the part shown is the part asked for
      QImage want = orig.copy(Imagetrim::areaToRect(origSize, area))
            .scaled(size);
      QVERIFY(nearlySame(image, want));

      // cropping again is relative to what is shown
      QByteArray undo2;
      QVERIFY(!pdf.cropPage(0, QRectF(0, 0, 0.5, 1), undo2));
      QImage half;
      QVERIFY(!pdf.getImage(0, false, half, size, trueSize, bpp, false));
      QVERIFY(qAbs(size.width() - origSize.width() / 4) <= 2);
      QVERIFY(!pdf.uncropPage(0, undo2));

      QVERIFY(!pdf.uncropPage(0, undo));
      QVERIFY(!pdf.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(size, origSize);
   }
}

void TestFile::testCropPagePdfScan()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString dir = tmp.path() + "/";

   // these pages are letter size, so they leave part of an A4 page empty
   copyFixture("testfile.max", tmp.path());
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);
   std::unique_ptr<File> pdf(File::createFile(dir, "scan.pdf", nullptr,
                                              File::Type_pdf));
   QVERIFY(pdf);
   QVERIFY(pdf->create() == nullptr);
   Operation op("Convert file", 0, 0);
   QVERIFY(max.copyTo(pdf.get(), 3, op, false) == nullptr);

   QImage orig, image;
   QSize origSize, size, trueSize, info, infoTrue;
   int bpp, image_size, compressed;
   QDateTime stamp;
   QByteArray undo;
   QRectF area(0.25, 0.1, 0.5, 0.25);

   /* the page is shown as its image where PoDoFo can decode it, which
      0.9 can, and as the whole page drawn by poppler where it cannot, as
      1.x cannot decode JPEG. Either way the crop is of what is shown */
   QVERIFY(!pdf->getImage(0, false, orig, origSize, trueSize, bpp, false));
   QVERIFY(!pdf->getImageInfo(0, info, infoTrue, bpp, image_size, compressed,
                              stamp));
   bool extracted = info == origSize;
   QVERIFY(!pdf->cropPage(0, area, undo));

   QVERIFY(!pdf->getImage(0, false, image, size, trueSize, bpp, false));
   QRect want = Imagetrim::areaToRect(origSize, area);

   QVERIFY2(qAbs(size.width() - want.width()) <= 2,
            qPrintable(QString::number(size.width())));
   QVERIFY2(qAbs(size.height() - want.height()) <= 2,
            qPrintable(QString::number(size.height())));
   QVERIFY(nearlySame(image, orig.copy(want).scaled(size)));

   // the size reported agrees with the image, where it did before
   QVERIFY(!pdf->getImageInfo(0, info, infoTrue, bpp, image_size, compressed,
                              stamp));
   if (extracted) {
      QVERIFY(qAbs(info.width() - size.width()) <= 2);
      QVERIFY(qAbs(info.height() - size.height()) <= 2);
   }

   // the preview shows the same part of the page
   QPixmap preview;
   QVERIFY(!pdf->getPreviewPixmap(0, preview, false));
   QVERIFY(qAbs(double(preview.width()) / preview.height()
                - double(size.width()) / size.height()) < 0.1);

   QVERIFY(!pdf->uncropPage(0, undo));
   QVERIFY(!pdf->getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(size, origSize);
   QVERIFY(nearlySame(image, orig));
}

void TestFile::testCropPagePdfRotated()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());

   for (const char *name : { "testpdf.pdf", "100pp.pdf" }) {
      copyFixture(name, tmp.path());
      Filepdf pdf(tmp.path() + "/", name, nullptr);
      QVERIFY(pdf.load() == nullptr);
      QVERIFY(!pdf.transformPage(0, File::Transform_rotate90));

      QImage orig, image;
      QSize origSize, size, trueSize;
      int bpp;
      QByteArray undo;
      QRectF area(0, 0, 0.5, 1);    // the left half of what is shown

      QVERIFY(!pdf.getImage(0, false, orig, origSize, trueSize, bpp, false));
      QVERIFY(!pdf.cropPage(0, area, undo));
      QVERIFY(!pdf.getImage(0, false, image, size, trueSize, bpp, false));
      QVERIFY(qAbs(size.width() - origSize.width() / 2) <= 2);
      QVERIFY(qAbs(size.height() - origSize.height()) <= 2);

      QImage want = orig.copy(Imagetrim::areaToRect(origSize, area))
            .scaled(size);
      QVERIFY(nearlySame(image, want));
   }
}

void TestFile::testTransformPage()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // --- max: rotate and mirror are applied and are reversible ---
   {
      copyFixture("testfile.max", tmp.path());
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);

      QImage orig, image;
      QSize size, trueSize;
      int bpp;
      QVERIFY(!max.getImage(0, false, orig, size, trueSize, bpp, false));
      QString title_before;
      QVERIFY(!max.getPageTitle(0, title_before));

      // rotating swaps the dimensions
      QVERIFY(!max.transformPage(0, File::Transform_rotate90));
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(image.width(), orig.height());
      QCOMPARE(image.height(), orig.width());

      // the page keeps its title
      QString title;
      QVERIFY(!max.getPageTitle(0, title));
      QCOMPARE(title, title_before);

      // rotating back restores the original content
      QVERIFY(!max.transformPage(0, File::Transform_rotate270));
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));

      /* rotating back restores the original content. The pages are
         JPEG compressed so allow for recompression loss */
      QVERIFY(nearlySame(image, orig));

      /* mirroring changes the image (the page has horizontal colour
         bars, so flip vertically) and mirroring again restores it */
      QVERIFY(!max.transformPage(0, File::Transform_vflip));
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
      QVERIFY(!nearlySame(image, orig));
      QVERIFY(!max.transformPage(0, File::Transform_vflip));
      QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));
      QVERIFY(nearlySame(image, orig));

      // the other pages are untouched
      QCOMPARE(max.pagecount(), 5);
   }

   // --- max: a 1-bit text page survives rotation ---
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);

      QImage orig, image;
      QSize size, trueSize;
      int bpp;
      QVERIFY(!max.getImage(3, false, orig, size, trueSize, bpp, false));
      qDebug() << "page 3 bpp" << bpp << "format" << orig.format();

      QVERIFY(!max.transformPage(3, File::Transform_rotate90));
      QVERIFY(!max.getImage(3, false, image, size, trueSize, bpp, false));

      // 1-bit images are stored with the width padded to 32 pixels
      QVERIFY(image.width() >= orig.height());
      QVERIFY(image.width() < orig.height() + 32);

      /* the page must not come back blank: it has text, so a fair
         number of pixels are dark */
      QImage grey = image.convertToFormat(QImage::Format_Grayscale8);
      int dark = 0;
      for (int y = 0; y < grey.height(); y += 4) {
         const uchar *p = grey.constScanLine(y);
         for (int x = 0; x < grey.width(); x += 4)
            if (p[x] < 128)
               dark++;
      }
      qDebug() << "dark pixels" << dark;
      QVERIFY(dark > 100);

      /* a fresh object reading the file from disk must see the rotated
         page too, and its preview must not be blank */
      {
         Filemax fresh(dir, "testfile.max", nullptr);
         QVERIFY(fresh.load() == nullptr);
         QImage fimage;
         QVERIFY(!fresh.getImage(3, false, fimage, size, trueSize, bpp,
                                 false));
         qDebug() << "fresh size" << fimage.size();
         QVERIFY(nearlySame(fimage, image));

         QPixmap pixmap;
         QVERIFY(!fresh.getPreviewPixmap(3, pixmap, false));
         QImage pgrey =
            pixmap.toImage().convertToFormat(QImage::Format_Grayscale8);

         /* text shrunk to a twenty-fourth is mostly light grey, and how
            much of it falls below half way varies with Qt's scaling:
            from 40 pixels on Linux to 1 on macOS. So count what is
            clearly inked, some 800 pixels on each */
         int pdark = 0;
         for (int y = 0; y < pgrey.height(); y++) {
            const uchar *p = pgrey.constScanLine(y);
            for (int x = 0; x < pgrey.width(); x++)
               if (p[x] < 192)
                  pdark++;
         }
         qDebug() << "preview size" << pixmap.size() << "dark" << pdark;
         QVERIFY(pdark > 200);

         /* the preview of a 1-bit page holds greyscale, so text scaled
            down to a twenty-fourth comes out as a range of greys, not
            the four levels the 2bpp preview MaxView uses can hold */
         QSet<int> levels;
         for (int y = 0; y < pgrey.height(); y++) {
            const uchar *p = pgrey.constScanLine(y);
            for (int x = 0; x < pgrey.width(); x++)
               levels.insert(p[x]);
         }
         qDebug() << "preview levels" << levels.size();
         QVERIFY(levels.size() > 4);
      }
   }

   // --- pdf: rotation works, mirroring is not available ---
   {
      copyFixture("testpdf.pdf", tmp.path());
      Filepdf pdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(pdf.load() == nullptr);

      QImage orig, image;
      QSize size, trueSize;
      int bpp;
      QVERIFY(!pdf.getImage(0, false, orig, size, trueSize, bpp, false));

      QVERIFY(!pdf.transformPage(0, File::Transform_rotate90));
      QVERIFY(!pdf.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(image.width(), orig.height());
      QCOMPARE(image.height(), orig.width());

      QVERIFY(!pdf.transformPage(0, File::Transform_rotate270));
      QVERIFY(!pdf.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(image.size(), orig.size());

      err_info *err = pdf.transformPage(0, File::Transform_hflip);
      QVERIFY(err && err->errnum == ERR_no_available_for_this_file_type);
   }

   // --- jpeg: rotation is applied to the page file ---
   {
      copyFixture("colour_plasma.jpg", tmp.path());
      Filejpeg jpg(dir, "colour_plasma.jpg", nullptr);
      QVERIFY(jpg.load() == nullptr);

      QImage orig, image;
      QSize size, trueSize;
      int bpp;
      QVERIFY(!jpg.getImage(0, false, orig, size, trueSize, bpp, false));

      QVERIFY(!jpg.transformPage(0, File::Transform_rotate90));
      QVERIFY(!jpg.getImage(0, false, image, size, trueSize, bpp, false));
      QCOMPARE(image.width(), orig.height());
      QCOMPARE(image.height(), orig.width());

      // the change is on disk, not just in memory
      QImage ondisk(dir + "colour_plasma.jpg");
      QCOMPARE(ondisk.width(), orig.height());
   }

   // --- the inverse helper undoes each transform ---
   QCOMPARE(File::transformInverse(File::Transform_rotate90),
            File::Transform_rotate270);
   QCOMPARE(File::transformInverse(File::Transform_rotate270),
            File::Transform_rotate90);
   QCOMPARE(File::transformInverse(File::Transform_rotate180),
            File::Transform_rotate180);
   QCOMPARE(File::transformInverse(File::Transform_hflip),
            File::Transform_hflip);
}

/* Check that PDF pages render correctly after rotation. A 1-bit page and
   a colour one both have their pictures taken from the PDF, which are
   the raw scan, so the render must apply the page's /Rotate itself */
void TestFile::testPdfMonoRender()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";

   copyFixture("testfile.max", tmp.path());
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   File *pdf = File::createFile(dir, "converted.pdf", nullptr,
                                File::Type_pdf);
   QVERIFY(pdf);
   QVERIFY(pdf->create() == nullptr);
   Operation op("Convert file", 0, 0);
   QVERIFY(max.copyTo(pdf, 3, op, false) == nullptr);
   QCOMPARE(pdf->pagecount(), max.pagecount());

   // every page must render, including the 1-bit one
   for (int page = 0; page < pdf->pagecount(); page++) {
      QImage image;
      QSize size, trueSize;
      int bpp;
      err_info *e = pdf->getImage(page, false, image, size, trueSize, bpp,
                                  false);
      QVERIFY2(!e, qPrintable(QString("page %1: %2").arg(page)
                              .arg(e ? e->errstr : "")));
      QVERIFY(!image.isNull());
   }

   /* rotating the 1-bit page and re-rendering follows the same path as
      the page view's refresh after a rotation */
   QVERIFY(!pdf->transformPage(3, File::Transform_rotate90));
   QImage image;
   QSize size, trueSize;
   int bpp;
   QVERIFY(!pdf->getImage(3, false, image, size, trueSize, bpp, false));
   QVERIFY(!image.isNull());

   /* the colour page 0 goes through PoDoFo's image extraction, which
      returns the raw scan; the render must still reflect the page's
      rotation, so a rotated page renders rotated rather than upright */
   QImage colour;
   QVERIFY(!pdf->getImage(0, false, colour, size, trueSize, bpp, false));
   QVERIFY(colour.width() != colour.height());

   QVERIFY(!pdf->transformPage(0, File::Transform_rotate90));
   QVERIFY(!pdf->getImage(0, false, image, size, trueSize, bpp, false));
   QCOMPARE(image.width(), colour.height());
   QCOMPARE(image.height(), colour.width());
   QImage want = File::transformImage(colour, File::Transform_rotate90);
   QVERIFY(nearlySame(image, want));
   delete pdf;
}


/* the black-and-white pages of a .max file, the width they are scanned
   at rather than padded as the file holds them */
static QImage monoPage(File *f, int pagenum)
{
   QImage image;
   QSize size, trueSize;
   int bpp;

   if (f->getImage(pagenum, false, image, size, trueSize, bpp, false))
      return QImage();
   return image.copy(0, 0, size.width(), size.height())
         .convertToFormat(QImage::Format_Mono);
}

void TestFile::testPdfMonoKept()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";

   copyFixture("testfile.max", tmp.path());
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());

   // pages 3 to 5 are black and white
   QList<int> mono;
   for (int page = 0; page < max.pagecount(); page++) {
      QSize size, trueSize;
      int bpp, image_size, compressed;
      QDateTime stamp;

      QVERIFY(!max.getImageInfo(page, size, trueSize, bpp, image_size,
                                compressed, stamp));
      if (bpp == 1)
         mono << page;
   }
   QCOMPARE(mono.size(), 3);

   std::unique_ptr<File> pdf(File::createFile(dir, "mono.pdf", nullptr,
                                              File::Type_pdf));
   QVERIFY(!pdf->create());
   Operation op("Convert file", 0, 0);
   QVERIFY(!max.copyTo(pdf.get(), 3, op, false));
   pdf.reset(File::createFile(dir, "mono.pdf", nullptr, File::Type_pdf));
   QVERIFY(!pdf->load());

   // the PDF gives each such page as it was scanned, not drawn in colour
   for (int page : mono) {
      QImage image;
      QSize size, trueSize;
      int bpp;

      QVERIFY(!pdf->getImage(page, false, image, size, trueSize, bpp,
                             false));
      QCOMPARE(bpp, 1);
      QCOMPARE(image.copy(0, 0, size.width(), size.height())
                  .convertToFormat(QImage::Format_Mono),
               monoPage(&max, page));
   }

   // and back in a .max file each is black and white, as it was
   std::unique_ptr<File> back(File::createFile(dir, "back.max", nullptr,
                                               File::Type_max));
   QVERIFY(!back->create());
   QVERIFY(!pdf->copyTo(back.get(), 3, op, false));
   back.reset(File::createFile(dir, "back.max", nullptr, File::Type_max));
   QVERIFY(!back->load());
   QCOMPARE(back->pagecount(), max.pagecount());
   for (int page : mono) {
      QSize size, trueSize;
      int bpp, image_size, compressed;
      QDateTime stamp;

      QVERIFY(!back->getImageInfo(page, size, trueSize, bpp, image_size,
                                  compressed, stamp));
      QCOMPARE(bpp, 1);
      QCOMPARE(monoPage(back.get(), page), monoPage(&max, page));
   }
}


/* Write a one-page PDF whose page does nothing but draw a form XObject,
   which in turn fills a black box across the middle of the page. This is
   how some programs write every page of a document */
static void writeFormPdf(const QString &fname)
{
   QList<QByteArray> objs;
   QByteArray form = "0 0 0 rg 100 300 400 200 re f\n";
   QByteArray content = "q 1 0 0 1 0 0 cm /Fm0 Do Q\n";

   objs << "<< /Type /Catalog /Pages 2 0 R >>"
        << "<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
        << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
           "/Resources << /XObject << /Fm0 5 0 R >> >> /Contents 4 0 R >>"
        << "<< /Length " + QByteArray::number(content.size())
           + " >>\nstream\n" + content + "endstream"
        << "<< /Type /XObject /Subtype /Form /BBox [0 0 612 792] /Length "
           + QByteArray::number(form.size()) + " >>\nstream\n" + form
           + "endstream";

   QByteArray out = "%PDF-1.4\n";
   QList<int> offsets;

   for (int i = 0; i < objs.size(); i++) {
      offsets << out.size();
      out += QByteArray::number(i + 1) + " 0 obj\n" + objs[i]
             + "\nendobj\n";
   }

   int xref = out.size();

   out += "xref\n0 " + QByteArray::number(objs.size() + 1)
          + "\n0000000000 65535 f \n";
   for (int offset : offsets)
      out += QByteArray::number(offset).rightJustified(10, '0')
             + " 00000 n \n";
   out += "trailer\n<< /Size " + QByteArray::number(objs.size() + 1)
          + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref)
          + "\n%%EOF\n";

   QFile f(fname);

   QVERIFY(f.open(QIODevice::WriteOnly));
   f.write(out);
}


/* A page whose content only draws an XObject looks like a scan, whose
   image can be taken out of the file as it is. When the XObject is a
   form there is no image to take, and the page must be rendered */
void TestFile::testPdfFormPageRender()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";

   writeFormPdf(dir + "form.pdf");

   File *pdf = File::createFile(dir, "form.pdf", nullptr, File::Type_pdf);
   QVERIFY(pdf);
   QVERIFY2(pdf->load() == nullptr, "load");
   QCOMPARE(pdf->pagecount(), 1);

   QImage image;
   QSize size, trueSize;
   int bpp;
   err_info *e = pdf->getImage(0, false, image, size, trueSize, bpp, false);

   QVERIFY2(!e, e ? e->errstr : "");

   // the whole page at 300 dpi, not a pixel or two
   QCOMPARE(image.size(), QSize(2550, 3300));

   // the box is black and the paper around it white
   QCOMPARE(image.pixelColor(1250, 1650), QColor(Qt::black));
   QCOMPARE(image.pixelColor(1250, 300), QColor(Qt::white));
   QCOMPARE(image.pixelColor(100, 1650), QColor(Qt::white));
   delete pdf;
}

/* Compare a page rendered after transformPage() against the original
   render transformed in memory. The stored page may be wider than the
   reference because of format padding, so compare the reference-sized
   region; lossless pages must match exactly, JPEG pages nearly */
static void checkTransformedRender(Filemax &max, int pagenum,
                                   File::e_transform op, bool lossless)
{
   QImage a, b;
   QSize size, trueSize;
   int bpp;

   QVERIFY(!max.getImage(pagenum, false, a, size, trueSize, bpp, false));

   /* crop the decode padding so the reference matches what
      transformPage() stores */
   if (a.size() != size)
      a = a.copy(QRect(QPoint(0, 0), size));

   QVERIFY(!max.transformPage(pagenum, op));
   QVERIFY(!max.getImage(pagenum, false, b, size, trueSize, bpp, false));

   QImage expected = File::transformImage(a, op);
   QVERIFY(b.width() >= expected.width());
   QVERIFY(b.width() < expected.width() + 32);
   QVERIFY(b.height() >= expected.height());
   QVERIFY(b.height() < expected.height() + 32);

   QImage got = b.copy(0, 0, expected.width(), expected.height())
                   .convertToFormat(QImage::Format_Grayscale8);
   QImage want = expected.convertToFormat(QImage::Format_Grayscale8);
   QCOMPARE(got.size(), want.size());

   if (lossless) {
      /* the two routes must produce identical bytes: compare each row
         directly (the rows are compared individually because the
         scanline padding bytes are not meaningful) */
      for (int y = 0; y < want.height(); y++)
         QVERIFY2(!memcmp(got.constScanLine(y), want.constScanLine(y),
                          want.width()),
                  qPrintable(QString("row %1 differs").arg(y)));
   } else {
      // JPEG tiles are recompressed, so allow a small mean difference
      qint64 total = 0;
      for (int y = 0; y < want.height(); y++) {
         const uchar *pg = got.constScanLine(y);
         const uchar *pw = want.constScanLine(y);
         for (int x = 0; x < want.width(); x++)
            total += qAbs(int(pg[x]) - int(pw[x]));
      }
      qint64 mean = total / (qint64(want.width()) * want.height());
      QVERIFY2(mean < 4, qPrintable(QString("mean pixel diff %1")
                                    .arg(mean)));
   }

   // put the page back for the next check
   QVERIFY(!max.transformPage(pagenum, File::transformInverse(op)));
}

void TestFile::testTransformMatchesReference()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   copyFixture("testfile.max", tmp.path());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   // page 3 is a 1-bit text page, compressed losslessly
   checkTransformedRender(max, 3, File::Transform_rotate90, true);
   checkTransformedRender(max, 3, File::Transform_rotate180, true);
   checkTransformedRender(max, 3, File::Transform_vflip, true);

   // page 0 is a colour page with JPEG tiles, so allow encoding loss
   checkTransformedRender(max, 0, File::Transform_rotate90, false);
   checkTransformedRender(max, 0, File::Transform_rotate180, false);
}

void TestFile::testTransformEmptyStack()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   /* create an empty stack, as the app does for a new stack which has
      not been scanned into yet */
   Filemax max(dir, "empty.max", nullptr);
   QVERIFY(max.create() == nullptr);
   QVERIFY(max.flush() == nullptr);
   QCOMPARE(max.pagecount(), 0);

   qint64 size_before = QFileInfo(dir + "empty.max").size();
   QVERIFY(size_before > 0);

   // there is nothing to rotate, so this must fail rather than crash
   err_info *err = max.transformPage(0, File::Transform_rotate90);
   QVERIFY(err != nullptr);

   // and the file must be untouched and still loadable
   QCOMPARE(QFileInfo(dir + "empty.max").size(), size_before);
   Filemax fresh(dir, "empty.max", nullptr);
   QVERIFY(fresh.load() == nullptr);
   QCOMPARE(fresh.pagecount(), 0);
}

void TestFile::testTransformImageCache()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   QImage before, cached, ondisk, again;
   QSize size, trueSize;
   int bpp;

   // page 0 is colour, so its rotated image is cached for reuse
   QVERIFY(!max.getImage(0, false, before, size, trueSize, bpp, false));
   QVERIFY(bpp > 1);

   // after rotating, page 0's image is cached and the next read returns
   // the rotated page
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   QCOMPARE(max._xform_page, 0);
   QVERIFY(!max.getImage(0, false, cached, size, trueSize, bpp, false));
   QCOMPARE(cached.width(), before.height());
   QCOMPARE(cached.height(), before.width());

   // the cached image agrees with a fresh decode from the file, so the
   // file was written correctly and the cache is not stale
   {
      Filemax fresh(dir, "testfile.max", nullptr);
      QVERIFY(fresh.load() == nullptr);
      QVERIFY(!fresh.getImage(0, false, ondisk, size, trueSize, bpp, false));
   }
   QCOMPARE(cached.size(), ondisk.size());
   QVERIFY(nearlySame(cached, ondisk));

   // any flush (e.g. from another edit) invalidates the cache, so a
   // later read cannot return a stale image
   QVERIFY(max.flush() == nullptr);
   QCOMPARE(max._xform_page, -1);
   QVERIFY(!max.getImage(0, false, again, size, trueSize, bpp, false));
   QVERIFY(nearlySame(again, ondisk));
}

void TestFile::testRemoveRestorePages()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);
   int orig = max.pagecount();
   QVERIFY(orig > 1);

   // capture the first page so we can check it survives the round-trip
   QImage before, restored;
   QSize size, trueSize;
   int bpp;
   QVERIFY(!max.getImage(0, false, before, size, trueSize, bpp, false));

   // mark the first page for deletion
   QBitArray pages(orig);
   pages.setBit(0);
   QByteArray del_info;
   int count = 1;

   QVERIFY(max.removePages(pages, del_info, count) == nullptr);
   QCOMPARE(max.pagecount(), orig - 1);

   // undo the delete: this reads the deleted page's chunks back from disc,
   // which used to crash because the file was left closed
   QVERIFY(max.restorePages(pages, del_info, count) == nullptr);
   QCOMPARE(max.pagecount(), orig);

   // the restored page still decodes to the same image
   QVERIFY(!max.getImage(0, false, restored, size, trueSize, bpp, false));
   QCOMPARE(restored.size(), before.size());
}


/* A page read by OCR, with a word naming it so that each page's can be
   told apart */
static OcrPage ocrFor(const QString &name)
{
   OcrPage ocr;

   ocr.size = QSize(2480, 3508);
   ocr.words << OcrWord{QRect(100, 200, 300, 40), name, 91, 0, 0}
             << OcrWord{QRect(420, 200, 180, 40), "caf\u00e9", 88, 0, 0};
   return ocr;
}


static QString ocrWord(File *f, int pagenum)
{
   OcrPage ocr;
   err_info *err = f->getPageOcr(pagenum, ocr);

   if (err)
      return QString("error: %1").arg(err->errstr);
   return ocr.isEmpty() ? QString() : ocr.words[0].text;
}


/* The text of a page comes from wherever the file keeps it: a PDF's own
   text, or nothing for a page which has none or does not exist */
/* A file whose name starts with a dot is not a stack: it is one of
   Paperman's own files, or hidden. Where a dot does not hide a file, as on
   Windows, the desk must leave these out for itself */
void TestFile::testDeskSkipsDotFiles()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   for (const char *name : {".paperlog", ".paperindex", ".hidden.max"}) {
      QFile file(dir + name);

      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("x");
   }

   // however the folder is listed, only the stack is on the desk
   Desk desk(dir, dir);
   int pos;

   desk.addMatches(dir, {".paperlog", ".paperindex", ".hidden.max",
                         "testfile.max"}, nullptr);
   QVERIFY(desk.findFile("testfile.max", pos));
   QVERIFY(!desk.findFile(".paperlog", pos));
   QVERIFY(!desk.findFile(".paperindex", pos));
   QVERIFY(!desk.findFile(".hidden.max", pos));
   QCOMPARE(desk.fileCount(), 1);
}

/* the names of the stacks on a desk in the order they sit, along each row
   and then down */
static QStringList deskOrder(Desk &desk)
{
   QList<File *> files = desk.files();

   std::sort(files.begin(), files.end(), [](File *a, File *b) {
      return a->pos().y() != b->pos().y() ? a->pos().y() < b->pos().y()
                                          : a->pos().x() < b->pos().x();
   });

   QStringList names;

   for (File *f : files)
      names << f->filename();
   return names;
}

void TestFile::testArrangeBy()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QDateTime now = QDateTime::currentDateTime();

   /* three stacks whose order by name, by size and by date all differ:
      the largest has the first name and the middle date */
   struct { const char *from, *to; int age; } stacks[] = {
      {"testfile.max", "a.max", 2},
      {"testpdf.pdf", "b.pdf", 1},
      {"greyscale_gradient.jpg", "c.jpg", 3},
   };

   for (const auto &st : stacks) {
      QString path = copyFixture(st.from, tmp.path());

      QVERIFY(!path.isEmpty());
      QVERIFY(QFile::rename(path, dir + st.to));

      QFile file(dir + st.to);

      QVERIFY(file.open(QIODevice::ReadWrite));
      QVERIFY(file.setFileTime(now.addDays(-st.age),
                               QFileDevice::FileModificationTime));
   }

   Desk desk(dir, dir);

   desk.addMatches(dir, {"a.max", "b.pdf", "c.jpg"}, nullptr);
   QCOMPARE(desk.fileCount(), 3);
   desk.arrangeBy(Mainwidget::byName);
   QCOMPARE(deskOrder(desk), QStringList({"a.max", "b.pdf", "c.jpg"}));
   desk.arrangeBy(Mainwidget::bySize);
   QCOMPARE(deskOrder(desk), QStringList({"b.pdf", "c.jpg", "a.max"}));
   desk.arrangeBy(Mainwidget::byDate);
   QCOMPARE(deskOrder(desk), QStringList({"c.jpg", "a.max", "b.pdf"}));
}

/* A stack on a server has no file here to look at, so it takes its size
   and time from the server's listing, which arranging by them then uses */
void TestFile::testArrangeListed()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QDateTime when = QDateTime::fromString("2026-03-04T05:06:07Z",
                                                Qt::ISODate);

   // the orders by name, by size and by date all differ
   struct { const char *name; qint64 size; int age; } stacks[] = {
      {"a.max", 300, 2},
      {"b.pdf", 200, 3},
      {"c.jpg", 100, 1},
   };
   DirectoryListing listing;

   for (const auto &st : stacks) {
      DirectoryEntry entry;

      entry.name = st.name;
      entry.size = st.size;
      entry.modified = when.addDays(-st.age).toString(Qt::ISODate);
      listing.entries << entry;
   }
   listing.ok = true;

   Desk desk(dir, dir);

   desk.addListing(listing, dir, nullptr);
   QCOMPARE(desk.fileCount(), 3);

   int pos;
   File *f = desk.findFile("b.pdf", pos);

   QVERIFY(f);
   QCOMPARE(f->size(), qint64(200));
   QCOMPARE(f->time(), when.addDays(-3));

   // none of the files is here, so arranging keeps what the listing said
   desk.setBackend(nullptr, "repo", true);
   desk.arrangeBy(Mainwidget::bySize);
   QCOMPARE(deskOrder(desk), QStringList({"c.jpg", "b.pdf", "a.max"}));
   desk.arrangeBy(Mainwidget::byDate);
   QCOMPARE(deskOrder(desk), QStringList({"b.pdf", "a.max", "c.jpg"}));
}

void TestFile::testTextOfPage()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());

   // a page which has not been read has none
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QCOMPARE(max.textOfPage(0), QString());

   // nor has a page which is not there
   QCOMPARE(max.textOfPage(max.pagecount()), QString());

   // a PDF cannot give words, so its text is what it has itself
   Filepdf pdf(dir, "testpdf.pdf", nullptr);
   QVERIFY(!pdf.load());

   QString own;
   QVERIFY(!pdf.getPageText(0, own));
   QVERIFY(!own.trimmed().isEmpty());
   QCOMPARE(pdf.textOfPage(0), own.trimmed());
}

void TestFile::testMaxOcr()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   int count;

   // each page keeps its own, and a new file sees it
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);
      count = max.pagecount();
      QVERIFY(count >= 3);
      QCOMPARE(ocrWord(&max, 0), QString());

      // looking leaves the file closed, so that it can be moved
      QVERIFY(!max._fin);

      for (int i = 0; i < count; i++)
         QVERIFY(!max.putPageOcr(i, ocrFor(QString("page%1").arg(i))));
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(max.load() == nullptr);
      OcrPage ocr;
      QVERIFY(!max.getPageOcr(1, ocr));
      QCOMPARE(ocr, ocrFor("page1"));

      /* the page's text is its words, though they are not in the place
         where getPageText() looks */
      QString text;
      QVERIFY(!max.getPageText(1, text));
      QCOMPARE(text, QString());
      QCOMPARE(max.textOfPage(1), QString("page1 caf\u00e9"));

      // it can be read again, larger, and then forgotten
      OcrPage big = ocrFor("again");
      for (int i = 0; i < 200; i++)
         big.words << OcrWord{QRect(i, i, 10, 10), "word", 50, 1, 1};
      QVERIFY(!max.putPageOcr(2, big));
      QVERIFY(!max.getPageOcr(2, ocr));
      QCOMPARE(ocr, big);
      err_info *err = max.putPageOcr(2, OcrPage());
      QVERIFY2(!err, err ? err->errstr : "");
      QCOMPARE(ocrWord(&max, 2), QString());
      QCOMPARE(ocrWord(&max, 1), QString("page1"));
      QVERIFY(!max.putPageOcr(2, ocrFor("page2")));
   }

   /* the link to the text PaperPort read from a page survives its
      page record being rewritten; no fixture has such text, so link
      to the image chunk, which is enough to follow the link itself */
   int text_pos;
   {
      QTemporaryDir other;
      QVERIFY(!copyFixture("testfile.max", other.path()).isEmpty());
      const QString odir = other.path() + "/";
      page_info *page;
      {
         Filemax max(odir, "testfile.max", nullptr);
         QVERIFY(!max.load());
         QVERIFY(!max.ensure_all_chunks());
         QVERIFY(!max.find_page(0, page));
         text_pos = page->image;
         page->text = text_pos;
         QVERIFY(!max.create_roswell(*page));
         QVERIFY(!max.flush());
      }
      {
         Filemax max(odir, "testfile.max", nullptr);
         QVERIFY(!max.load());
         QVERIFY(!max.putPageOcr(0, ocrFor("linked")));
      }
      Filemax max(odir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.ensure_all_chunks());
      QVERIFY(!max.find_page(0, page));
      if (!page->have_roswell)
         QVERIFY(!max.page_read_roswell(*page));
      QCOMPARE(page->text, text_pos);
      QCOMPARE(ocrWord(&max, 0), QString("linked"));
   }

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);

   // deleting a page and undoing it brings its words back with it
   {
      QBitArray pages(count);
      pages.setBit(0);
      QByteArray del_info;
      int del_count = 1;

      QVERIFY(!max.removePages(pages, del_info, del_count));
      QCOMPARE(ocrWord(&max, 0), QString("page1"));
      QVERIFY(!max.restorePages(pages, del_info, del_count));
      QCOMPARE(ocrWord(&max, 0), QString("page0"));
      QCOMPARE(ocrWord(&max, 1), QString("page1"));
   }

   // unstacking a page takes its words to the new stack
   Filemax *dest = new Filemax(dir, "unstacked.max", nullptr);
   QVERIFY(!dest->create());
   QVERIFY(!max.unstackPages(1, 1, true, dest));
   QCOMPARE(max.pagecount(), count - 1);
   QCOMPARE(ocrWord(&max, 1), QString("page2"));
   QVERIFY(!dest->load());
   QCOMPARE(ocrWord(dest, 0), QString("page1"));

   // and stacking it back brings them along
   QVERIFY(!max.stackStack(dest));
   QCOMPARE(max.pagecount(), count);
   delete dest;

   QStringList words;
   for (int i = 0; i < count; i++)
      words << ocrWord(&max, i);
   QStringList sorted = words;
   sorted.sort();
   QStringList expect;
   for (int i = 0; i < count; i++)
      expect << QString("page%1").arg(i);
   QCOMPARE(sorted, expect);

   // turning a page drops its words, since their boxes no longer fit
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   words[0].clear();
   for (int i = 0; i < count; i++)
      QCOMPARE(ocrWord(&max, i), words[i]);

   // a copy keeps them, and one which cannot is still made
   Operation op("Copy", 0, 0);
   File *copy = File::createFile(dir, "copy.max", nullptr, File::Type_max);
   QVERIFY(!copy->create());
   QVERIFY(!max.copyTo(copy, 3, op, false));
   QCOMPARE(copy->pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(ocrWord(copy, i), words[i]);
   delete copy;

   File *pdf = File::createFile(dir, "copy.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->create());
   QVERIFY(!max.copyTo(pdf, 3, op, false));
   QCOMPARE(pdf->pagecount(), count);
   delete pdf;
}


/* A page's properties, with one naming the page so that each page's can
   be told apart */
static QMap<QString, QString> propsFor(const QString &name)
{
   QMap<QString, QString> props;

   props["cover"] = "front";
   props["box"] = "0.5,0,0.5,1";
   props["name"] = name;
   props["note"] = "café = good";
   return props;
}


static QString propsName(File *f, int pagenum)
{
   QMap<QString, QString> props;
   err_info *err = f->getPageProps(pagenum, props);

   if (err)
      return QString("error: %1").arg(err->errstr);
   return props.value("name");
}


void TestFile::testMaxProps()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   int count;

   // each page keeps its own, and a new file sees them
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      count = max.pagecount();
      QVERIFY(count >= 3);
      QMap<QString, QString> props;
      QVERIFY(!max.getPageProps(0, props));
      QVERIFY(props.isEmpty());

      // looking leaves the file closed, so that it can be moved
      QVERIFY(!max._fin);

      for (int i = 0; i < count; i++)
         QVERIFY(!max.putPageProps(i, propsFor(QString("page%1").arg(i))));
      QVERIFY(!max.getPageProps(1, props));
      QCOMPARE(props, propsFor("page1"));
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QMap<QString, QString> props;
      QVERIFY(!max.getPageProps(1, props));
      QCOMPARE(props, propsFor("page1"));

      // they can be replaced, by more, and then removed
      QMap<QString, QString> big = propsFor("again");
      for (int i = 0; i < 200; i++)
         big[QString("key%1").arg(i)] = QString("value %1").arg(i);
      QVERIFY(!max.putPageProps(2, big));
      QVERIFY(!max.getPageProps(2, props));
      QCOMPARE(props, big);
      err_info *err = max.putPageProps(2, QMap<QString, QString>());
      QVERIFY2(!err, err ? err->errstr : "");
      QVERIFY(!max.getPageProps(2, props));
      QVERIFY(props.isEmpty());
      QCOMPARE(propsName(&max, 1), QString("page1"));

      // removing them twice is harmless
      QVERIFY(!max.putPageProps(2, QMap<QString, QString>()));
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QMap<QString, QString> props;
      QVERIFY(!max.getPageProps(2, props));
      QVERIFY(props.isEmpty());
      QVERIFY(!max.putPageProps(2, propsFor("page2")));

      // what OCR read is kept beside them, each in its own place
      OcrPage ocr;
      ocr.size = QSize(100, 100);
      ocr.words << OcrWord{QRect(0, 0, 8, 8), "words", 90, 0, 0};
      QVERIFY(!max.putPageOcr(2, ocr));
      QCOMPARE(propsName(&max, 2), QString("page2"));
      OcrPage got;
      QVERIFY(!max.getPageOcr(2, got));
      QCOMPARE(got, ocr);
      QVERIFY(!max.putPageOcr(2, OcrPage()));
   }

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QCOMPARE(propsName(&max, 2), QString("page2"));

   // deleting a page and undoing it brings its properties back with it
   {
      QBitArray pages(count);
      pages.setBit(0);
      QByteArray del_info;
      int del_count = 1;

      QVERIFY(!max.removePages(pages, del_info, del_count));
      QCOMPARE(propsName(&max, 0), QString("page1"));
      QVERIFY(!max.restorePages(pages, del_info, del_count));
      QCOMPARE(propsName(&max, 0), QString("page0"));
      QCOMPARE(propsName(&max, 1), QString("page1"));
   }

   // unstacking a page takes its properties to the new stack
   Filemax *dest = new Filemax(dir, "unstacked.max", nullptr);
   QVERIFY(!dest->create());
   QVERIFY(!max.unstackPages(1, 1, true, dest));
   QCOMPARE(max.pagecount(), count - 1);
   QCOMPARE(propsName(&max, 1), QString("page2"));
   QVERIFY(!dest->load());
   QCOMPARE(propsName(dest, 0), QString("page1"));
   delete dest;
   {
      Filemax again(dir, "unstacked.max", nullptr);
      QVERIFY(!again.load());
      QMap<QString, QString> props;
      QVERIFY(!again.getPageProps(0, props));
      QCOMPARE(props, propsFor("page1"));
   }

   // and stacking it into another stack brings them along
   dest = new Filemax(dir, "unstacked.max", nullptr);
   QVERIFY(!dest->load());
   QVERIFY(!max.stackStack(dest));
   QCOMPARE(max.pagecount(), count);
   delete dest;

   QStringList names;
   for (int i = 0; i < count; i++)
      names << propsName(&max, i);
   QStringList sorted = names;
   sorted.sort();
   QStringList expect;
   for (int i = 0; i < count; i++)
      expect << QString("page%1").arg(i);
   QCOMPARE(sorted, expect);

   // turning, mirroring or cropping a page keeps them
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   QVERIFY(!max.transformPage(1, File::Transform_hflip));
   for (int i = 0; i < count; i++)
      QCOMPARE(propsName(&max, i), names[i]);

   QByteArray undo;
   QVERIFY(!max.cropPage(2, QRectF(0, 0, 0.5, 0.5), undo));
   QVERIFY(!undo.isEmpty());
   QCOMPARE(propsName(&max, 2), names[2]);
   {
      Filemax again(dir, "testfile.max", nullptr);
      QVERIFY(!again.load());
      for (int i = 0; i < count; i++)
         QCOMPARE(propsName(&again, i), names[i]);
   }

   /* those set on the cropped page are kept when the crop is undone,
      here more of them than fit in the old chunk, so that they move */
   QMap<QString, QString> changed = propsFor("changed");
   for (int i = 0; i < 50; i++)
      changed[QString("key%1").arg(i)] = QString("value %1").arg(i);
   QVERIFY(!max.putPageProps(2, changed));
   QVERIFY(!max.uncropPage(2, undo));
   QCOMPARE(propsName(&max, 2), QString("changed"));
   {
      Filemax again(dir, "testfile.max", nullptr);
      QVERIFY(!again.load());
      QMap<QString, QString> props;
      QVERIFY(!again.getPageProps(2, props));
      QCOMPARE(props, changed);
   }
   QVERIFY(!max.putPageProps(2, propsFor(names[2])));

   // a copy keeps them, and one which cannot is still made
   Operation op("Copy", 0, 0);
   File *copy = File::createFile(dir, "copy.max", nullptr, File::Type_max);
   QVERIFY(!copy->create());
   QVERIFY(!max.copyTo(copy, 3, op, false));
   QCOMPARE(copy->pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(propsName(copy, i), names[i]);
   delete copy;

   // as does an adjusted one
   copy = File::createFile(dir, "adjusted.max", nullptr, File::Type_max);
   QVERIFY(!copy->create());
   QVERIFY(!max.copyToAdjusted(copy, op, ImageAdjust::Adjust_whiten));
   QCOMPARE(copy->pagecount(), count);
   for (int i = 0; i < count; i++)
      QCOMPARE(propsName(copy, i), names[i]);
   delete copy;

   File *pdf = File::createFile(dir, "copy.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->create());
   QVERIFY(!max.copyTo(pdf, 3, op, false));
   QCOMPARE(pdf->pagecount(), count);

   // a PDF keeps them too
   for (int i = 0; i < count; i++)
      QCOMPARE(propsName(pdf, i), names[i]);
   delete pdf;
}


void TestFile::testMaxPropsNoMarker()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   int roswell, image;
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.putPageProps(0, propsFor("page0")));
      QVERIFY(max._version >= 1);

      page_info *page;
      QVERIFY(!max.find_page(0, page));
      QVERIFY(!max.ensure_roswell(*page));
      roswell = page->roswell;
      image = page->image;
      QVERIFY(roswell && image);
   }

   /* PaperPort's bytes in the marker's place, and a position which is
      some other chunk, the page's image, in the link's */
   {
      QFile file(dir + "testfile.max");
      QVERIFY(file.open(QIODevice::ReadWrite));
      QVERIFY(file.seek(roswell + 0x190));
      QByteArray marker = file.read(4);
      QCOMPARE(marker, QByteArray("PRP1"));

      const unsigned words[2] = {0x12345678, unsigned(image)};
      QVERIFY(file.seek(roswell + 0x190));
      QCOMPARE(file.write((const char *)words, sizeof(words)),
               qint64(sizeof(words)));
   }

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QMap<QString, QString> props;
   err_info *err = max.getPageProps(0, props);
   QVERIFY2(!err, err ? err->errstr : "");
   QVERIFY(props.isEmpty());

   // the page's other links are left alone
   QImage before;
   QSize size, trueSize;
   int bpp;
   QVERIFY(!max.getImage(0, false, before, size, trueSize, bpp, false));

   // and properties can be given to it afresh
   QVERIFY(!max.putPageProps(0, propsFor("fresh")));
   QCOMPARE(propsName(&max, 0), QString("fresh"));
}


void TestFile::testMaxStackProps()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   QMap<QString, QString> props, big;
   int count;

   // a stack has none at first, and a new file sees those it is given
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      count = max.pagecount();
      QVERIFY(count >= 3);
      QVERIFY(!max.getStackProps(props));
      QVERIFY(props.isEmpty());

      // looking leaves the file closed, so that it can be moved
      QVERIFY(!max._fin);

      // removing what is not there is harmless
      QVERIFY(!max.putStackProps(QMap<QString, QString>()));

      err_info *err = max.putStackProps(propsFor("stack"));
      QVERIFY2(!err, err ? err->errstr : "");
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, propsFor("stack"));
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, propsFor("stack"));

      // they are apart from each page's
      QVERIFY(!max.getPageProps(0, props));
      QVERIFY(props.isEmpty());
      QVERIFY(!max.putPageProps(0, propsFor("page0")));
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, propsFor("stack"));

      // they can be replaced by more, which need a bigger chunk
      big = propsFor("again");
      for (int i = 0; i < 200; i++)
         big[QString("key%1").arg(i)] = QString("value %1").arg(i);
      QVERIFY(!max.putStackProps(big));
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, big);
      QCOMPARE(propsName(&max, 0), QString("page0"));
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, big);

      // changes to the stack's pages and notes leave them alone
      QBitArray pages(count);
      pages.setBit(0);
      QByteArray del_info;
      int del_count = 1;
      QVERIFY(!max.removePages(pages, del_info, del_count));
      QCOMPARE(max.pagecount(), count - 1);

      QHash<int, QString> updates;
      updates[File::Annot_notes] = "a note";
      QVERIFY(!max.putAnnot(updates));

      OcrPage ocr;
      ocr.size = QSize(100, 100);
      ocr.words << OcrWord{QRect(0, 0, 8, 8), "words", 90, 0, 0};
      QVERIFY(!max.putPageOcr(0, ocr));
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, big);
   }
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QCOMPARE(max.pagecount(), count - 1);
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, big);

      QString note;
      QVERIFY(!max.getAnnot(File::Annot_notes, note));
      QCOMPARE(note, QString("a note"));

      // one which would break a line is refused, and nothing is written
      QMap<QString, QString> bad = propsFor("bad");
      bad["two\nlines"] = "value";
      err_info *err = max.putStackProps(bad);
      QVERIFY(err);
      QCOMPARE(err->errnum, int(ERR_invalid_page_property1));
      QVERIFY(!max.getStackProps(props));
      QCOMPARE(props, big);

      // and they can be removed
      QVERIFY(!max.putStackProps(QMap<QString, QString>()));
      QVERIFY(!max.getStackProps(props));
      QVERIFY(props.isEmpty());
   }

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QVERIFY(!max.getStackProps(props));
   QVERIFY(props.isEmpty());
   QCOMPARE(max.pagecount(), count - 1);

   // a file type with nowhere to keep them says so
   QVERIFY(!copyFixture("colour_plasma.jpg", tmp.path()).isEmpty());
   Filejpeg jpeg(dir, "colour_plasma.jpg", nullptr);
   QVERIFY(!jpeg.load());
   QVERIFY(jpeg.getStackProps(props));
   QVERIFY(jpeg.putStackProps(propsFor("stack")));
}

//! everything in a file
static QByteArray fileBytes(const QString &fname)
{
   QFile file(fname);

   return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void TestFile::testPdfStackProps()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QString fname = dir + "testpdf.pdf";
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());

   const QByteArray orig = fileBytes(fname);
   QVERIFY(!orig.isEmpty());

   QMap<QString, QString> props, big;
   QString text;
   int count;

   // a PDF has none at first, and a new file sees those it is given
   {
      Filepdf pdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(!pdf.load());
      count = pdf.pagecount();
      QVERIFY(count >= 3);
      QVERIFY(!pdf.getPageText(0, text));
      QVERIFY(!text.isEmpty());
      QVERIFY(!pdf.getStackProps(props));
      QVERIFY(props.isEmpty());

      // removing what is not there leaves the file as it is
      QVERIFY(!pdf.putStackProps(QMap<QString, QString>()));
      QCOMPARE(fileBytes(fname), orig);

      err_info *err = pdf.putStackProps(propsFor("stack"));
      QVERIFY2(!err, err ? err->errstr : "");
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, propsFor("stack"));

      // the pages are as they were
      QString after;
      QCOMPARE(pdf.pagecount(), count);
      QVERIFY(!pdf.getPageText(0, after));
      QCOMPARE(after, text);
   }

   // they are in the place a PDF has for a program's own data
   QByteArray with = fileBytes(fname);
   QVERIFY(with.contains("/PieceInfo"));
   QVERIFY(with.contains("/Paperman"));

   {
      // a PDF not in use can be asked, and is left that way
      Filepdf pdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, propsFor("stack"));
      QVERIFY(!pdf.valid());

      // writing what it has already leaves the file as it is
      QVERIFY(!pdf.putStackProps(propsFor("stack")));
      QVERIFY(!pdf.valid());
      QCOMPARE(fileBytes(fname), with);

      // they can be replaced by more
      big = propsFor("bigger");
      for (int i = 0; i < 40; i++)
         big[QString("key%1").arg(i)] = QString("value \u65e5\u672c %1").arg(i);
      QVERIFY(!pdf.putStackProps(big));
      QVERIFY(!pdf.valid());
   }
   {
      Filepdf pdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(!pdf.load());
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);

      // changes to the stack's pages leave them alone
      QVERIFY(!pdf.transformPage(0, File::Transform_rotate90));

      OcrPage ocr;
      ocr.size = QSize(1000, 1400);
      ocr.words << OcrWord{QRect(100, 200, 300, 50), "added", 90, 0, 0};
      QVERIFY(!pdf.putPageOcr(1, ocr));
      QVERIFY(!pdf.flush());

      QBitArray pages(count);
      pages.setBit(2);
      QByteArray del_info;
      int del_count = 1;
      QVERIFY(!pdf.removePages(pages, del_info, del_count));
      QCOMPARE(pdf.pagecount(), count - 1);
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);

      // a page taken out does not take them with it
      Filepdf *dest = new Filepdf(dir, "unstacked.pdf", nullptr);
      QVERIFY(!dest->create());
      QVERIFY(!pdf.unstackPages(1, 1, true, dest));
      QCOMPARE(pdf.pagecount(), count - 2);
      QVERIFY(!dest->getStackProps(props));
      QVERIFY(props.isEmpty());
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);

      // nor does a stack put into this one bring its own
      QVERIFY(!dest->putStackProps(propsFor("other")));
      QVERIFY(!pdf.stackStack(dest));
      QCOMPARE(pdf.pagecount(), count - 1);
      delete dest;
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);
   }
   {
      Filepdf pdf(dir, "testpdf.pdf", nullptr);
      QVERIFY(!pdf.load());
      QCOMPARE(pdf.pagecount(), count - 1);
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);

      // one which would break a line is refused, and nothing is written
      QMap<QString, QString> bad = propsFor("bad");
      bad["two\nlines"] = "value";
      err_info *err = pdf.putStackProps(bad);
      QVERIFY(err);
      QCOMPARE(err->errnum, int(ERR_invalid_page_property1));
      QVERIFY(!pdf.getStackProps(props));
      QCOMPARE(props, big);

      // and they can be removed
      QVERIFY(!pdf.putStackProps(QMap<QString, QString>()));
      QVERIFY(!pdf.getStackProps(props));
      QVERIFY(props.isEmpty());
   }

   Filepdf pdf(dir, "testpdf.pdf", nullptr);
   QVERIFY(!pdf.load());
   QVERIFY(!pdf.getStackProps(props));
   QVERIFY(props.isEmpty());
   QCOMPARE(pdf.pagecount(), count - 1);

   // a PDF which Paperman makes keeps them too
   QVERIFY(!copyFixture("colour_plasma.jpg", tmp.path()).isEmpty());
   const QByteArray jpeg = fileBytes(dir + "colour_plasma.jpg");
   const QSize size = QImage::fromData(jpeg).size();
   QVERIFY(!size.isEmpty());

   Filepdf *made = new Filepdf(dir, "made.pdf", nullptr);
   QVERIFY(!made->create());
   QVERIFY(!made->addPageJpeg(jpeg, size.width(), size.height(), true));
   QVERIFY(!made->flush());
   QVERIFY(!made->putStackProps(propsFor("made")));
   delete made;

   Filepdf again(dir, "made.pdf", nullptr);
   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), 1);
   QVERIFY(!again.getStackProps(props));
   QCOMPARE(props, propsFor("made"));

   // removing them leaves nothing behind in the file
   QVERIFY(fileBytes(dir + "made.pdf").contains("/PieceInfo"));
   QVERIFY(!again.putStackProps(QMap<QString, QString>()));
   QVERIFY(!fileBytes(dir + "made.pdf").contains("/PieceInfo"));
}

/* a grey page of the given size in pixels, scanned at the given dots per
   inch across and down */
static void greyPage(Filepage &mp, int w, int h, int dpi_x, int dpi_y,
                     int rotate = 0)
{
   QByteArray data(w * h, (char)0xc0);
   QString name("page");

   mp.addData(w, h, 8, w, name, false, false, 0, data, data.size());
   mp.setDpi(dpi_x, dpi_y);
   mp._rotate = rotate;
}

void TestFile::testPdfPageSize()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage letter, unknown, turned;

   // US Letter at 100 dpi, one with no resolution and one turned as stored
   greyPage(letter, 850, 1100, 100, 100);
   greyPage(unknown, 850, 1100, 0, 0);
   greyPage(turned, 400, 300, 100, 200, 90);

   QImage image(170, 110, QImage::Format_RGB32);
   image.fill(Qt::white);
   QByteArray jpeg;
   QBuffer buf(&jpeg);
   QVERIFY(buf.open(QIODevice::WriteOnly));
   QVERIFY(image.save(&buf, "JPEG"));

   Filepdf *pdf = new Filepdf(dir, "sized.pdf", nullptr);
   QVERIFY(!pdf->create());
   QVERIFY(!pdf->addPage(&letter, false));
   QVERIFY(!pdf->addPage(&unknown, false));
   QVERIFY(!pdf->addPage(&turned, false));
   QVERIFY(!pdf->addPageJpeg(jpeg, image.width(), image.height(), true,
                             QSize(20, 20)));
   QVERIFY(!pdf->addPageJpeg(jpeg, image.width(), image.height(), true));
   QVERIFY(!pdf->flush());
   delete pdf;

   std::unique_ptr<Poppler::Document> doc(
      Poppler::Document::load(dir + "sized.pdf"));
   QVERIFY(doc);
   QCOMPARE(doc->numPages(), 5);

   /* a page scanned across at 200 dpi which was turned as it was stored
      is 200 dpi down */
   const QSizeF expect[] = {
      QSizeF(612, 792), QSizeF(595, 842), QSizeF(144, 216),
      QSizeF(612, 396), QSizeF(595, 842),
   };
   for (int i = 0; i < 5; i++) {
      std::unique_ptr<Poppler::Page> page(doc->page(i));
      QSizeF size = page->pageSizeF();

      QVERIFY2(qAbs(size.width() - expect[i].width()) < 1 &&
               qAbs(size.height() - expect[i].height()) < 1,
               qPrintable(QString("page %1: %2 x %3").arg(i + 1)
                          .arg(size.width()).arg(size.height())));
   }

   /* a stack turned into a PDF keeps the size of each page, without the
      padding of a black-and-white one to a multiple of 32 pixels */
   Filemaxpage grey, mono;
   QByteArray white(106 * 1100, (char)0xff);
   QString name("mono");

   greyPage(grey, 850, 1100, 100, 100);
   QVERIFY(!grey.compress());
   mono.addData(848, 1100, 1, 106, name, false, false, 1, white,
                white.size());
   mono.setDpi(200, 200);
   QVERIFY(!mono.compress());

   Filemax max(dir, "sized.max", nullptr);
   QVERIFY(!max.create());
   QVERIFY(!max.addPage(&grey, false));
   QVERIFY(!max.addPage(&mono, true));

   File *conv = File::createFile(dir, "conv.pdf", nullptr, File::Type_pdf);
   QVERIFY(!conv->create());
   Operation op("Convert", 0, 0);
   QVERIFY(!max.copyTo(conv, 3, op, false));
   delete conv;

   std::unique_ptr<Poppler::Document> conv_doc(
      Poppler::Document::load(dir + "conv.pdf"));
   QVERIFY(conv_doc);
   QCOMPARE(conv_doc->numPages(), 2);

   const QSizeF conv_expect[] = {QSizeF(612, 792), QSizeF(305.28, 396)};
   for (int i = 0; i < 2; i++) {
      std::unique_ptr<Poppler::Page> page(conv_doc->page(i));
      QSizeF size = page->pageSizeF();

      QVERIFY2(qAbs(size.width() - conv_expect[i].width()) < 1 &&
               qAbs(size.height() - conv_expect[i].height()) < 1,
               qPrintable(QString("converted page %1: %2 x %3").arg(i + 1)
                          .arg(size.width()).arg(size.height())));
   }
}

void TestFile::testPdfPageOcr()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage first, second;

   greyPage(first, 850, 1100, 100, 100);
   greyPage(second, 850, 1100, 100, 100);

   Filepdf *pdf = new Filepdf(dir, "words.pdf", nullptr);
   QVERIFY(!pdf->create());
   QVERIFY(!pdf->addPage(&first, false));
   QVERIFY(!pdf->addPage(&second, false));
   QVERIFY(!pdf->flush());

   // a page which has not been read has no words, so can be read
   OcrPage ocr;
   QVERIFY(!pdf->getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());

   OcrPage read;
   read.size = QSize(850, 1100);
   read.words << OcrWord{QRect(100, 100, 400, 60), "Receipt", 90, 0, 0}
              << OcrWord{QRect(100, 200, 300, 60), "caf\u00e9", 80, 1, 0};
   QVERIFY(!pdf->putPageOcr(1, read));

   // they are there at once, and are written out when asked
   QVERIFY(!pdf->getPageOcr(1, ocr));
   QCOMPARE(ocr.text(), read.text());
   QVERIFY(!pdf->flushOcr());
   delete pdf;

   pdf = new Filepdf(dir, "words.pdf", nullptr);
   auto drop = qScopeGuard([&pdf] { delete pdf; });
   QVERIFY(!pdf->load());
   QVERIFY(!pdf->getPageOcr(1, ocr));
   QCOMPARE(ocr.words.size(), 2);
   QCOMPARE(ocr.words[1].text, QString("caf\u00e9"));
   QCOMPARE(ocr.words[0].box, QRect(100, 100, 400, 60));
   QVERIFY(!pdf->getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());

   // and they are in its text, for other programs
   QString text;
   QVERIFY(!pdf->getPageText(1, text));
   QVERIFY2(text.contains("Receipt"), qPrintable(text));

   // another program's PDF cannot keep them, so is not read
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());
   Filepdf other(dir, "testpdf.pdf", nullptr);
   QVERIFY(!other.load());
   QVERIFY(other.getPageOcr(0, ocr));
}

void TestFile::testPdfInfo()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage page;

   greyPage(page, 850, 1100, 100, 100);

   Filepdf *pdf = new Filepdf(dir, "info.pdf", nullptr);
   auto drop = qScopeGuard([&pdf] { delete pdf; });
   QVERIFY(!pdf->create());
   QVERIFY(!pdf->addPage(&page, false));
   QVERIFY(!pdf->flush());
   delete pdf;

   // a new PDF says nothing of who wrote it or what it is about
   pdf = new Filepdf(dir, "info.pdf", nullptr);
   QVERIFY(!pdf->load());
   for (File::e_annot type : {File::Annot_title, File::Annot_author,
                              File::Annot_keywords, File::Annot_notes}) {
      QString text = "none yet";

      QVERIFY(!pdf->getAnnot(type, text));
      QVERIFY2(text.isEmpty(), qPrintable(text));
   }

   // the stack's details are kept, the notes in Paperman's own part
   QHash<int, QString> annots;
   annots[File::Annot_title] = "Water bill";
   annots[File::Annot_author] = "City water";
   annots[File::Annot_keywords] = "water, bills";
   annots[File::Annot_notes] = "Paid by card, \u20ac12";
   QVERIFY(!pdf->putAnnot(annots));
   delete pdf;

   pdf = new Filepdf(dir, "info.pdf", nullptr);
   QVERIFY(!pdf->load());
   for (auto it = annots.cbegin(); it != annots.cend(); ++it) {
      QString text;

      QVERIFY(!pdf->getAnnot((File::e_annot)it.key(), text));
      QCOMPARE(text, it.value());
   }

   // one changed or cleared leaves the others
   QHash<int, QString> change;
   change[File::Annot_title] = "Gas bill";
   change[File::Annot_notes] = "";
   QVERIFY(!pdf->putAnnot(change));

   QString text;
   QVERIFY(!pdf->getAnnot(File::Annot_title, text));
   QCOMPARE(text, QString("Gas bill"));
   QVERIFY(!pdf->getAnnot(File::Annot_notes, text));
   QVERIFY(text.isEmpty());
   QVERIFY(!pdf->getAnnot(File::Annot_author, text));
   QCOMPARE(text, QString("City water"));
}

void TestFile::testPdfPageTitles()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage page;

   greyPage(page, 850, 1100, 100, 100);

   Filepdf *pdf = new Filepdf(dir, "titles.pdf", nullptr);
   auto drop = qScopeGuard([&pdf] { delete pdf; });
   QVERIFY(!pdf->create());
   for (int i = 0; i < 3; i++)
      QVERIFY(!pdf->addPage(&page, false));
   QVERIFY(!pdf->flush());
   delete pdf;

   pdf = new Filepdf(dir, "titles.pdf", nullptr);
   QVERIFY(!pdf->load());

   // a page with no title is named as it is in a .max, not by its number
   QString title = "none yet";
   QVERIFY(!pdf->getPageTitle(0, title));
   QVERIFY2(title.isEmpty(), qPrintable(title));
   QCOMPARE(pdf->pageTitle(0), QString("Page 1"));

   // a page renamed keeps its title
   QString second = "Second \u00e9";
   QVERIFY(!pdf->renamePage(1, second));
   delete pdf;
   pdf = new Filepdf(dir, "titles.pdf", nullptr);
   QVERIFY(!pdf->load());
   QCOMPARE(pdf->pageTitle(1), second);
   QCOMPARE(pdf->pageTitle(2), QString("Page 3"));

   // several are titled at once, and a title can be taken away
   QVERIFY(!pdf->putPageTitles({{0, "First"}, {1, ""}, {2, "Third"}}));
   delete pdf;
   pdf = new Filepdf(dir, "titles.pdf", nullptr);
   QVERIFY(!pdf->load());
   QCOMPARE(pdf->pageTitle(0), QString("First"));
   QCOMPARE(pdf->pageTitle(1), QString("Page 2"));
   QCOMPARE(pdf->pageTitle(2), QString("Third"));
}

void TestFile::testPdfPageProps()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage page;

   greyPage(page, 850, 1100, 100, 100);

   Filepdf *pdf = new Filepdf(dir, "props.pdf", nullptr);
   auto drop = qScopeGuard([&pdf] { delete pdf; });
   QVERIFY(!pdf->create());
   QVERIFY(!pdf->addPage(&page, false));
   QVERIFY(!pdf->addPage(&page, false));
   QVERIFY(!pdf->flush());

   QMap<QString, QString> props;
   QVERIFY(!pdf->getPageProps(1, props));
   QVERIFY(props.isEmpty());

   // a page's properties are kept, and the other page has none
   const QMap<QString, QString> cover {{"cover", "0.1,0.2,0.3,0.4"},
                                       {"note", "caf\u00e9"}};
   QVERIFY(!pdf->putPageProps(1, cover));
   delete pdf;
   pdf = new Filepdf(dir, "props.pdf", nullptr);
   QVERIFY(!pdf->load());
   QVERIFY(!pdf->getPageProps(1, props));
   QCOMPARE(props, cover);
   QVERIFY(!pdf->getPageProps(0, props));
   QVERIFY(props.isEmpty());

   // a key which cannot be kept is refused, leaving what was there
   QVERIFY(pdf->putPageProps(1, {{"a=b", "c"}}));
   QVERIFY(!pdf->getPageProps(1, props));
   QCOMPARE(props, cover);

   // and they can be taken away
   QVERIFY(!pdf->putPageProps(1, QMap<QString, QString>()));
   delete pdf;
   pdf = new Filepdf(dir, "props.pdf", nullptr);
   QVERIFY(!pdf->load());
   QVERIFY(!pdf->getPageProps(1, props));
   QVERIFY(props.isEmpty());
}

void TestFile::testPdfDpi()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   Filepage low, high, mono;

   // two pages of US letter, at different resolutions
   greyPage(low, 850, 1100, 100, 100);
   greyPage(high, 1700, 2200, 200, 200);

   // and a black-and-white one, which PoDoFo 0.9 leaves Poppler to draw
   QByteArray bits(104 * 1100, '\0');
   QString name("page");
   mono.addData(832, 1100, 1, 104, name, false, false, 0, bits,
                bits.size());
   mono.setDpi(100, 100);

   Filepdf *pdf = new Filepdf(dir, "dpi.pdf", nullptr);
   auto drop = qScopeGuard([&pdf] { delete pdf; });
   QVERIFY(!pdf->create());
   QVERIFY(!pdf->addPage(&low, false));
   QVERIFY(!pdf->addPage(&high, false));
   QVERIFY(!pdf->addPage(&mono, false));
   QVERIFY(!pdf->flush());
   delete pdf;

   pdf = new Filepdf(dir, "dpi.pdf", nullptr);
   QVERIFY(!pdf->load());

   QSize dpi;
   QVERIFY(!pdf->getDpi(0, dpi));
   QCOMPARE(dpi, QSize(100, 100));
   QVERIFY(!pdf->getDpi(1, dpi));
   QCOMPARE(dpi, QSize(200, 200));

   // each page comes out the size of its image, however it is drawn
   const QSize sizes[] = {QSize(850, 1100), QSize(1700, 2200),
                          QSize(832, 1100)};
   for (int i = 0; i < 3; i++) {
      QImage image;
      QSize size, trueSize;
      int bpp;

      QVERIFY(!pdf->getImage(i, false, image, size, trueSize, bpp, false));
      QCOMPARE(image.size(), sizes[i]);
   }
}

/* What a stack holds besides its images, as read from @f */
struct StackData
{
   int pages = 0;
   QList<QSize> sizes;
   QList<QSize> dpi;
   QList<QDateTime> times;
   QStringList titles;
   QList<QStringList> words;
   QList<QMap<QString, QString>> pageProps;
   QMap<QString, QString> stackProps;
   QStringList annots;

   static StackData of(File *f)
   {
      StackData d;

      d.pages = f->pagecount();
      for (int i = 0; i < d.pages; i++) {
         QSize size, trueSize, res;
         int bpp, imageSize, compressed;
         QDateTime when;
         OcrPage ocr;
         QMap<QString, QString> props;
         QStringList texts;

         f->getImageInfo(i, size, trueSize, bpp, imageSize, compressed, when);
         d.sizes << size;     // without the padding a .max may give
         d.times << when;
         f->getDpi(i, res);
         d.dpi << res;
         d.titles << f->pageTitle(i);
         f->getPageOcr(i, ocr);
         for (const OcrWord &w : ocr.words)
            texts << w.text;
         d.words << texts;
         f->getPageProps(i, props);
         d.pageProps << props;
      }
      f->getStackProps(d.stackProps);
      for (File::e_annot type : {File::Annot_title, File::Annot_author,
                                 File::Annot_keywords, File::Annot_notes}) {
         QString text;

         f->getAnnot(type, text);
         d.annots << text;
      }
      return d;
   }
};

/* Convert @from to a new stack @name of @type in @dir, returning it */
static File *convert(File *from, const QString &dir, const QString &name,
                     File::e_type type)
{
   File *to = File::createFile(dir, name, nullptr, type);
   Operation op("convert", from->pagecount(), nullptr);

   if (!to || to->create() || from->copyTo(to, 3, op, false)
       || to->flush()) {
      delete to;
      return nullptr;
   }
   delete to;
   to = File::createFile(dir, name, nullptr, type);
   if (to->load()) {
      delete to;
      return nullptr;
   }
   return to;
}

void TestFile::testPdfRoundTrip()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   // a stack with all it can hold besides its images
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(max.pagecount() >= 3);

      QString front = "Front page";
      QVERIFY(!max.renamePage(0, front));

      OcrPage ocr;
      ocr.size = QSize(850, 1100);
      ocr.words << OcrWord{QRect(100, 100, 400, 60), "Invoice", 90, 0, 0}
                << OcrWord{QRect(100, 200, 300, 60), "caf\u00e9", 80, 1, 0};
      QVERIFY(!max.putPageOcr(1, ocr));
      QVERIFY(!max.putPageProps(2, {{"cover", "0.1,0.2,0.3,0.4"}}));
      QVERIFY(!max.putPageTimes({{0, QDateTime(QDate(2019, 5, 6),
                                                QTime(7, 8, 9))},
                                 {2, QDateTime(QDate(2021, 11, 12),
                                                QTime(13, 14, 15))}}));
      QVERIFY(!max.putStackProps({{"type", "invoice"},
                                  {"date", "2026-03-14"}}));

      QHash<int, QString> annots;
      annots[File::Annot_title] = "Water bill";
      annots[File::Annot_author] = "City water";
      annots[File::Annot_keywords] = "water, bills";
      annots[File::Annot_notes] = "Paid by card";
      QVERIFY(!max.putAnnot(annots));
      QVERIFY(!max.flush());
   }

   File *max = File::createFile(dir, "testfile.max", nullptr, File::Type_max);
   QVERIFY(max && !max->load());
   StackData want = StackData::of(max);

   QCOMPARE(want.titles.value(0), QString("Front page"));
   QCOMPARE(want.times.value(0),
            QDateTime(QDate(2019, 5, 6), QTime(7, 8, 9)));
   QCOMPARE(want.times.value(2),
            QDateTime(QDate(2021, 11, 12), QTime(13, 14, 15)));
   QCOMPARE(want.words.value(1), QStringList({"Invoice", "caf\u00e9"}));
   QCOMPARE(want.annots.value(3), QString("Paid by card"));

   // made a PDF, it holds it all
   File *pdf = convert(max, dir, "round.pdf", File::Type_pdf);
   delete max;
   QVERIFY(pdf);
   StackData got = StackData::of(pdf);

   QCOMPARE(got.pages, want.pages);
   QCOMPARE(got.sizes, want.sizes);
   QCOMPARE(got.dpi, want.dpi);
   QCOMPARE(got.times, want.times);
   QCOMPARE(got.words, want.words);
   QCOMPARE(got.titles, want.titles);
   QCOMPARE(got.pageProps, want.pageProps);
   QCOMPARE(got.stackProps, want.stackProps);
   QCOMPARE(got.annots, want.annots);

   // and back again
   File *back = convert(pdf, dir, "back.max", File::Type_max);
   delete pdf;
   QVERIFY(back);
   got = StackData::of(back);
   delete back;

   QCOMPARE(got.pages, want.pages);
   QCOMPARE(got.sizes, want.sizes);
   QCOMPARE(got.dpi, want.dpi);
   QCOMPARE(got.times, want.times);
   QCOMPARE(got.words, want.words);
   QCOMPARE(got.titles, want.titles);
   QCOMPARE(got.pageProps, want.pageProps);
   QCOMPARE(got.stackProps, want.stackProps);
   QCOMPARE(got.annots, want.annots);
}

/* A JPEG of a page whose left half is @left and right half @right */
static QByteArray halvesJpeg(int w, int h, QRgb left, QRgb right, bool colour)
{
   QImage image(w, h, QImage::Format_RGB32);
   QByteArray jpeg;
   QBuffer buf(&jpeg);

   image.fill(left);
   for (int y = 0; y < h; y++) {
      QRgb *line = (QRgb *)image.scanLine(y);

      for (int x = w / 2; x < w; x++)
         line[x] = right;
   }
   if (!colour)
      image = image.convertToFormat(QImage::Format_Grayscale8);
   buf.open(QIODevice::WriteOnly);
   image.save(&buf, "JPEG", 90);
   return jpeg;
}

/* Add @jpeg to @max as a page at @dpi */
static err_info *addJpegPage(Filemax &max, const QByteArray &jpeg, int dpi)
{
   QSize size;
   bool colour;
   QString name("page");
   Filemaxpage page;

   if (!File::jpegInfo(jpeg, size, colour))
      return err_make(ERRFN, ERR_unable_to_read_image_header_information1,
                      "test");
   int depth = colour ? 24 : 8;

   page.setDpi(dpi, dpi);
   page.addData(size.width(), size.height(), depth,
                size.width() * depth / 8, name, true, false, 0, jpeg,
                jpeg.size());
   CALL(page.compress());
   return max.addPage(&page, true);
}

void TestFile::testPdfJpegKept()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // what is not a JPEG is turned away, without ending the program
   QSize size;
   bool colour;
   QVERIFY(!File::jpegInfo(QByteArray(), size, colour));
   QVERIFY(!File::jpegInfo(QByteArray("not a picture"), size, colour));

   QByteArray grey = halvesJpeg(424, 600, qRgb(40, 40, 40),
                                qRgb(220, 220, 220), false);
   QByteArray col = halvesJpeg(600, 424, qRgb(200, 30, 30),
                               qRgb(30, 30, 200), true);
   QVERIFY(File::jpegInfo(grey, size, colour));
   QCOMPARE(size, QSize(424, 600));
   QVERIFY(!colour);
   QVERIFY(File::jpegInfo(col, size, colour));
   QVERIFY(colour);

   {
      Filemax max(dir, "jpeg.max", nullptr);
      QVERIFY(!max.create());
      QVERIFY(!addJpegPage(max, grey, 100));
      QVERIFY(!addJpegPage(max, col, 150));
   }

   File *max = File::createFile(dir, "jpeg.max", nullptr, File::Type_max);
   auto drop = qScopeGuard([&max] { delete max; });
   QVERIFY(max && !max->load());
   QCOMPARE(max->pagecount(), 2);

   // the .max gives back the JPEGs it was given
   QByteArray kept;
   QVERIFY(!max->getPageJpeg(0, kept));
   QCOMPARE(kept, grey);
   QVERIFY(!max->getPageJpeg(1, kept));
   QCOMPARE(kept, col);

   File *pdf = convert(max, dir, "jpeg.pdf", File::Type_pdf);
   QVERIFY(pdf);
   auto drop_pdf = qScopeGuard([&pdf] { delete pdf; });
   QCOMPARE(pdf->pagecount(), 2);

   // the PDF holds those same JPEGs
   QFile file(dir + "jpeg.pdf");
   QVERIFY(file.open(QIODevice::ReadOnly));
   QByteArray bytes = file.readAll();
   file.close();   // Windows cannot replace a file which is open
   QVERIFY(bytes.contains(grey));
   QVERIFY(bytes.contains(col));

   // and shows them in grey and in colour, at their size and resolution
   const struct {
      QSize size;
      int dpi;
      QRgb left, right;
   } want[] = {
      { QSize(424, 600), 100, qRgb(40, 40, 40), qRgb(220, 220, 220) },
      { QSize(600, 424), 150, qRgb(200, 30, 30), qRgb(30, 30, 200) },
   };
   for (int i = 0; i < 2; i++) {
      QImage image;
      QSize got, trueSize, dpi;
      int bpp, imageSize, compressed;
      QDateTime when;

      QVERIFY(!pdf->getImageInfo(i, got, trueSize, bpp, imageSize,
                                 compressed, when));
      QCOMPARE(got, want[i].size);
      QVERIFY(!pdf->getDpi(i, dpi));
      QCOMPARE(dpi, QSize(want[i].dpi, want[i].dpi));
      QVERIFY(!pdf->getImage(i, false, image, got, trueSize, bpp, false));

      int y = image.height() / 2;
      QRgb left = image.pixel(image.width() / 4, y);
      QRgb right = image.pixel(image.width() * 3 / 4, y);

      for (auto pair : {qMakePair(left, want[i].left),
                        qMakePair(right, want[i].right)}) {
         QVERIFY2(qAbs(qRed(pair.first) - qRed(pair.second)) < 20
                  && qAbs(qGreen(pair.first) - qGreen(pair.second)) < 20
                  && qAbs(qBlue(pair.first) - qBlue(pair.second)) < 20,
                  qPrintable(QString("page %1: %2 for %3").arg(i)
                             .arg(pair.first, 0, 16)
                             .arg(pair.second, 0, 16)));
      }
   }

   // made a .max again, it keeps them still, at their resolution
   File *back = convert(pdf, dir, "back.max", File::Type_max);
   QVERIFY(back);
   StackData got = StackData::of(back);

   QCOMPARE(got.sizes, QList<QSize>({want[0].size, want[1].size}));
   QCOMPARE(got.dpi, QList<QSize>({QSize(100, 100), QSize(150, 150)}));
   QVERIFY(!back->getPageJpeg(0, kept));
   QCOMPARE(kept, grey);
   QVERIFY(!back->getPageJpeg(1, kept));
   QCOMPARE(kept, col);
   delete back;

   // but a page turned in the PDF is shown turned, so is not kept as it is
   QVERIFY(!pdf->transformPage(0, File::Transform_rotate90));
   back = convert(pdf, dir, "turned.max", File::Type_max);
   QVERIFY(back);
   got = StackData::of(back);
   QCOMPARE(got.sizes.value(0), want[0].size.transposed());
   QVERIFY(back->getPageJpeg(0, kept) || kept != grey);
   QVERIFY(!back->getPageJpeg(1, kept));
   QCOMPARE(kept, col);
   delete back;
}

/* Looking for the text of a page which has none used to leave the file
   open, which on Windows stops the stack being renamed */
void TestFile::testMaxPageTextCloses()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QVERIFY(!max._fin);

   int count = max.pagecount();
   int silent = 0;

   QVERIFY(count >= 1);
   for (int i = 0; i < count; i++) {
      QString text;

      QVERIFY(!max.getPageText(i, text));
      silent += text.isEmpty();
      QVERIFY2(!max._fin, qPrintable(QString("page %1").arg(i)));
   }

   // the test stack has pages which say nothing, which is the case at issue
   QVERIFY(silent > 0);

   // asking for a page it does not have closes the file too
   QString text;
   QVERIFY(max.getPageText(count, text));
   QVERIFY(!max._fin);

   QString name = "renamed.max";
   QVERIFY(!max.rename(name, false));
   QVERIFY(QFile::exists(dir + "renamed.max"));
}

void TestFile::testMaxPropsInvalid()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QVERIFY(!max.putPageProps(0, propsFor("page0")));

   const QList<QPair<QString, QString>> bad = {
      {"", "value"},
      {"a=b", "value"},
      {"two\nlines", "value"},
      {"two\rlines", "value"},
      {"key", "two\nlines"},
      {"key", "two\rlines"},
   };
   for (const auto &pair : bad) {
      QMap<QString, QString> props = propsFor("bad");
      props[pair.first] = pair.second;
      err_info *err = max.putPageProps(0, props);
      QVERIFY2(err, qPrintable(pair.first + "=" + pair.second));
      QCOMPARE(err->errnum, int(ERR_invalid_page_property1));

      // nothing is written
      QCOMPARE(propsName(&max, 0), QString("page0"));
   }

   // '=' in a value is just part of it
   QMap<QString, QString> props, got;
   props["key"] = "a=b=c";
   props["empty"] = "";
   QVERIFY(!max.putPageProps(0, props));
   QVERIFY(!max.getPageProps(0, got));
   QCOMPARE(got, props);
}


//! a page's cover, as kept in its properties, or an error
static QString coverOf(File *f, int pagenum)
{
   QMap<QString, QString> props;
   err_info *err = f->getPageProps(pagenum, props);

   if (err)
      return QString("error: %1").arg(err->errstr);
   return props.value("cover");
}

//! give a page a cover, beside a property of another kind
static bool putCover(File *f, int pagenum, const QString &cover)
{
   QMap<QString, QString> props;

   props["name"] = "jacket";
   props["cover"] = cover;
   return !f->putPageProps(pagenum, props);
}

void TestFile::testCoverTransform()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(putCover(&max, 1, "0.1000,0.2000,0.3000,0.4000"));

      // a turn to the right takes the box from the left to the top
      QVERIFY(!max.transformPage(1, File::Transform_rotate90));
      QCOMPARE(coverOf(&max, 1), QString("0.4000,0.1000,0.4000,0.3000"));
      QVERIFY(!max.transformPage(1, File::Transform_rotate90));
      QCOMPARE(coverOf(&max, 1), QString("0.6000,0.4000,0.3000,0.4000"));
      QVERIFY(!max.transformPage(1, File::Transform_rotate180));
      QCOMPARE(coverOf(&max, 1), QString("0.1000,0.2000,0.3000,0.4000"));
      QVERIFY(!max.transformPage(1, File::Transform_rotate270));
      QCOMPARE(coverOf(&max, 1), QString("0.2000,0.6000,0.4000,0.3000"));
      QVERIFY(!max.transformPage(1, File::Transform_rotate90));
      QCOMPARE(coverOf(&max, 1), QString("0.1000,0.2000,0.3000,0.4000"));

      // and a mirror swaps it across
      QVERIFY(!max.transformPage(1, File::Transform_hflip));
      QCOMPARE(coverOf(&max, 1), QString("0.6000,0.2000,0.3000,0.4000"));
      QVERIFY(!max.transformPage(1, File::Transform_vflip));
      QCOMPARE(coverOf(&max, 1), QString("0.6000,0.4000,0.3000,0.4000"));

      // the other pages, and the page's other properties, stay
      QCOMPARE(coverOf(&max, 0), QString());
      QMap<QString, QString> props;
      QVERIFY(!max.getPageProps(1, props));
      QCOMPARE(props.value("name"), QString("jacket"));
   }

   // it is kept in the file
   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());
   QCOMPARE(coverOf(&max, 1), QString("0.6000,0.4000,0.3000,0.4000"));
}

void TestFile::testCoverCrop()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());

   QImage image;
   QSize size, trueSize;
   int bpp;
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));

   // what a crop keeps, as proportions of the page, once in pixels
   auto keptOf = [&size](const QRectF &area) {
      return Imagetrim::rectToArea(size, Imagetrim::areaToRect(size, area));
   };

   // the front cover, the right half of a jacket, cut down to the cover
   const QString front = "0.5000,0.0000,0.5000,1.0000";
   QVERIFY(putCover(&max, 0, front));

   const QRectF right(0.25, 0, 0.75, 1);
   QByteArray undo;
   QVERIFY(!max.cropPage(0, right, undo));
   QVERIFY(!undo.isEmpty());
   Pagecover expect = Pagecover::fromBox(QRectF(0.5, 0, 0.5, 1))
      .cropped(keptOf(right));
   QVERIFY(expect.isBox());
   QCOMPARE(coverOf(&max, 0), expect.toString());
   QVERIFY(qAbs(expect.box().x() - 1.0 / 3) < 0.01);
   QVERIFY(qAbs(expect.box().right() - 1) < 0.0001);
   {
      Filemax again(dir, "testfile.max", nullptr);
      QVERIFY(!again.load());
      QCOMPARE(coverOf(&again, 0), expect.toString());
   }

   // undo brings back the box exactly as it was
   QVERIFY(!max.uncropPage(0, undo));
   QCOMPARE(coverOf(&max, 0), front);

   // keeping just the cover leaves the whole page as the cover
   QVERIFY(!max.cropPage(0, QRectF(0.5, 0, 0.5, 1), undo));
   QCOMPARE(coverOf(&max, 0), QString("page"));
   QVERIFY(!max.uncropPage(0, undo));
   QCOMPARE(coverOf(&max, 0), front);

   // cutting all of the cover away drops it, and undo brings it back
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.4, 1), undo));
   QCOMPARE(coverOf(&max, 0), QString());
   QMap<QString, QString> props;
   QVERIFY(!max.getPageProps(0, props));
   QCOMPARE(props.value("name"), QString("jacket"));
   QVERIFY(!max.uncropPage(0, undo));
   QCOMPARE(coverOf(&max, 0), front);

   /* a cover given to the page after the crop is mapped back to the
      page as it was, when the crop is undone */
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 1), undo));
   QCOMPARE(coverOf(&max, 0), QString());
   QVERIFY(putCover(&max, 0, "0.0000,0.0000,0.5000,1.0000"));
   QVERIFY(!max.uncropPage(0, undo));
   Pagecover back = Pagecover::fromBox(QRectF(0, 0, 0.5, 1))
      .uncropped(keptOf(QRectF(0, 0, 0.5, 1)));
   QCOMPARE(coverOf(&max, 0), back.toString());
   QVERIFY(qAbs(back.box().width() - 0.25) < 0.01);

   // cropping every page leaves the cover on its own page
   QVERIFY(putCover(&max, 2, front));
   QVERIFY(!max.cropPages(-1, QRectF(0.25, 0, 0.75, 1), undo));
   QCOMPARE(coverOf(&max, 1), QString());
   QVERIFY(coverOf(&max, 2).startsWith("0.33"));
   QVERIFY(!max.uncropPages(undo));
   QCOMPARE(coverOf(&max, 2), front);
}

void TestFile::testCoverLeftAlone()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());

   // the whole page is still the whole page, however it is changed
   QVERIFY(putCover(&max, 0, "page"));
   QVERIFY(!max.transformPage(0, File::Transform_rotate90));
   QVERIFY(!max.transformPage(0, File::Transform_hflip));
   QByteArray undo;
   QVERIFY(!max.cropPage(0, QRectF(0, 0, 0.5, 0.5), undo));
   QCOMPARE(coverOf(&max, 0), QString("page"));
   QVERIFY(!max.uncropPage(0, undo));
   QCOMPARE(coverOf(&max, 0), QString("page"));

   // something else in the cover's place is not touched
   QVERIFY(putCover(&max, 1, "front"));
   QVERIFY(!max.transformPage(1, File::Transform_rotate90));
   QVERIFY(!max.cropPage(1, QRectF(0, 0, 0.5, 0.5), undo));
   QCOMPARE(coverOf(&max, 1), QString("front"));
   QVERIFY(!max.uncropPage(1, undo));
   QCOMPARE(coverOf(&max, 1), QString("front"));

   // a page with no properties gets none
   QVERIFY(!max.transformPage(2, File::Transform_rotate90));
   QVERIFY(!max.cropPage(2, QRectF(0, 0, 0.5, 0.5), undo));
   QVERIFY(!max.uncropPage(2, undo));
   QMap<QString, QString> props;
   QVERIFY(!max.getPageProps(2, props));
   QVERIFY(props.isEmpty());
}


void TestFile::testFindCover()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QString name = "100pp_from_pdf.max";
   QString path = copyFixture(name, tmp.path());
   QVERIFY(!path.isEmpty());
   int pagenum;
   QString text;

   // a stack with no cover has every page looked at
   qint64 every;
   {
      Filemax max(dir, name, nullptr);
      QVERIFY(!max.load());
      IoStats::reset();
      QVERIFY(!max.findCover(pagenum, text));
      QCOMPARE(pagenum, -1);
      QVERIFY(text.isEmpty());
      every = IoStats::forPath(path).reads;
      QVERIFY(every >= 100);

      // something other than a cover is passed over
      QVERIFY(putCover(&max, 3, "front"));
      QVERIFY(putCover(&max, 40, "0.5,0,0.5,1"));
   }

   // looking stops at the cover, with the file opened once
   IoStats::reset();
   Filemax max(dir, name, nullptr);
   QVERIFY(!max.load());
   IoStats::Counts loaded = IoStats::forPath(path);
   QVERIFY(!max.findCover(pagenum, text));
   QCOMPARE(pagenum, 40);
   QCOMPARE(text, QString("0.5000,0.0000,0.5000,1.0000"));
   IoStats::Counts got = IoStats::forPath(path);
   QCOMPARE(got.opens - loaded.opens, qint64(1));
   QVERIFY2((got.reads - loaded.reads) * 2 < every,
            qPrintable(IoStats::describe(got)));

   // the records read are kept, so another look reads little
   QVERIFY(!max.findCover(pagenum, text));
   QCOMPARE(pagenum, 40);
   QVERIFY(IoStats::forPath(path).reads - got.reads < 5);
   IoStats::reset();

   // a file which cannot keep properties has nothing to look at
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());
   File *pdf = File::createFile(dir, "testpdf.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->load());
   err_info *err = pdf->findCover(pagenum, text);
   QVERIFY(err);
   QCOMPARE(err->errnum, int(ERR_no_available_for_this_file_type));
   QCOMPARE(pagenum, -1);
   delete pdf;
}


void TestFile::testCoverNote()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());
   QFile layout(dir + ".paperdesk");
   QVERIFY(layout.open(QIODevice::WriteOnly));
   layout.write("[Files]\ntestfile.max=10,20,0\ntestpdf.pdf=150,20,0\n");
   layout.close();
   auto find = [](Desk *desk, const char *name) {
      int pos;
      return desk->findFile(name, pos);
   };

   // nothing is known of a stack's cover at first, nor kept for it
   Desk *desk = new Desk(dir, dir);
   File *f = find(desk, "testfile.max");
   QVERIFY(f);
   QCOMPARE(f->coverState(), File::Cover_unknown);
   QCOMPARE(f->coverPage(), -1);
   QVERIFY(!f->load());

   // a cover found is kept with the folder's layout, with the stack's size
   QVERIFY(putCover(f, 2, "0.5,0,0.5,1"));
   int pagenum;
   QString text;
   QVERIFY(!f->findCover(pagenum, text));
   QCOMPARE(pagenum, 2);
   f->noteCover(pagenum, text, QSize(30, 40));
   QCOMPARE(f->coverState(), File::Cover_known);
   QVERIFY(desk->writeDesk());
   delete desk;

   QVERIFY(layout.open(QIODevice::ReadOnly));
   const QString saved = QString::fromUtf8(layout.readAll());
   layout.close();
   QFileInfo info(dir + "testfile.max");
   QString expect = QString(",2,%1,%2,30,40,0.5000,0.0000,0.5000,1.0000\n")
                       .arg(info.lastModified().toSecsSinceEpoch())
                       .arg(info.size());
   QVERIFY2(saved.contains(expect), qPrintable(saved));

   // and it is taken as known while the stack stays as it was
   desk = new Desk(dir, dir);
   f = find(desk, "testfile.max");
   QCOMPARE(f->coverState(), File::Cover_noted);
   QCOMPARE(f->coverPage(), 2);
   QCOMPARE(f->coverText(), QString("0.5000,0.0000,0.5000,1.0000"));
   QCOMPARE(f->coverSize(), QSize(30, 40));
   QVERIFY(!f->load());
   QVERIFY(f->coverNoteCurrent());
   f->confirmCover();
   QCOMPARE(f->coverState(), File::Cover_known);

   // a stack with none notes that too
   File *pdf = find(desk, "testpdf.pdf");
   QVERIFY(pdf);
   pdf->noteCover(-1, QString(), QSize());
   QCOMPARE(pdf->coverPage(), -1);

   // any change to the stack may move its cover, though it is still shown
   QVERIFY(putCover(f, 2, "page"));
   QCOMPARE(f->coverState(), File::Cover_stale);
   QCOMPARE(f->coverPage(), 2);
   QVERIFY(!f->coverNoteCurrent());
   QVERIFY(desk->writeDesk());
   delete desk;

   // and one which has changed is not kept, nor is one which is stale
   desk = new Desk(dir, dir);
   f = find(desk, "testfile.max");
   QCOMPARE(f->coverState(), File::Cover_unknown);
   pdf = find(desk, "testpdf.pdf");
   QCOMPARE(pdf->coverState(), File::Cover_noted);
   QCOMPARE(pdf->coverPage(), -1);
   delete desk;

   // a stack changed since its cover was noted, by anything, is looked at
   desk = new Desk(dir, dir);
   f = find(desk, "testfile.max");
   QVERIFY(!f->load());
   f->noteCover(2, "page", QSize(30, 40));
   QVERIFY(desk->writeDesk());
   delete desk;
   {
      Filemax other(dir, "testfile.max", nullptr);
      QVERIFY(!other.load());
      QVERIFY(putCover(&other, 2, "0.2500,0.0000,0.5000,1.0000"));
   }

   // within the second, the time may not change, so make sure it does
   {
      QFile file(dir + "testfile.max");
      QVERIFY(file.open(QIODevice::ReadWrite));
      QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-100),
                               QFileDevice::FileModificationTime));
   }
   desk = new Desk(dir, dir);
   f = find(desk, "testfile.max");
   QCOMPARE(f->coverState(), File::Cover_noted);
   QVERIFY(!f->load());
   QVERIFY(!f->coverNoteCurrent());

   // as is one read again from the disk
   f->noteCover(2, "page", QSize(30, 40));
   QVERIFY(!f->reload());
   QCOMPARE(f->coverState(), File::Cover_stale);
   delete desk;

   // what is not a cover is ignored
   for (const char *rest : {",2,1,1", ",-2,1,1", ",x,1,1", ",2,1,1,0,0,page",
                            ",2,1,1,4,4,front", ",-1,0,1"}) {
      QVERIFY(layout.open(QIODevice::WriteOnly));
      layout.write(QByteArray("[Files]\ntestfile.max=10,20,0,1,2,3,4,5,6")
                   + rest + "\n");
      layout.close();
      desk = new Desk(dir, dir);
      f = find(desk, "testfile.max");
      QVERIFY2(f->coverState() == File::Cover_unknown, rest);
      QCOMPARE(f->previewMaxsize(), QSize(1, 2));
      delete desk;
   }
}


void TestFile::testPdfTextLayer()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(!max.load());

   QImage image;
   QSize size, trueSize;
   int bpp;
   QVERIFY(!max.getImage(0, false, image, size, trueSize, bpp, false));

   // words in any script, one of them at a known place
   OcrPage ocr;
   ocr.size = image.size();
   ocr.words << OcrWord{QRect(100, 200, 300, 50), "Invoice", 90, 0, 0}
             << OcrWord{QRect(450, 200, 200, 50), "caf\u00e9", 90, 0, 0}
             << OcrWord{QRect(100, 300, 200, 50), "\u65e5\u672c", 90, 1, 0};
   QVERIFY(!max.putPageOcr(0, ocr));

   File *pdf = File::createFile(dir, "out.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->create());
   Operation op("Convert", 0, 0);
   QVERIFY(!max.copyTo(pdf, 3, op, false));
   delete pdf;

   // read it afresh, as another program would
   pdf = File::createFile(dir, "out.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->load());
   QString text;
   QVERIFY(!pdf->getPageText(0, text));
   QVERIFY2(text.contains("Invoice"), qPrintable(text));
   QVERIFY2(text.contains("caf\u00e9"), qPrintable(text));
   QVERIFY2(text.contains("\u65e5\u672c"), qPrintable(text));

   // a page which was not read has no text
   QVERIFY(!pdf->getPageText(1, text));
   QCOMPARE(text.trimmed(), QString());

   /* the page is still shown straight from its image, rather than being
      rendered, since the text is invisible */
   QSize pdf_size, true_size;
   int image_size, compressed;
   QDateTime stamp;
   QVERIFY(!pdf->getImageInfo(0, pdf_size, true_size, bpp, image_size,
                              compressed, stamp));
   QCOMPARE(pdf_size, image.size());
   delete pdf;

   // and each word is over its place on the page
   std::unique_ptr<Poppler::Document> doc(
      Poppler::Document::load(dir + "out.pdf"));
   QVERIFY(doc);
   std::unique_ptr<Poppler::Page> page(doc->page(0));

   // the page's image is still drawn, under the text which is not
   QImage shown = page->renderToImage(36, 36);
   int dark = 0;

   for (int y = 0; y < shown.height(); y++)
      for (int x = 0; x < shown.width(); x++)
         dark += qGray(shown.pixel(x, y)) < 128;
   QVERIFY2(dark > 20, qPrintable(QString::number(dark)));
   QSizeF points = page->pageSizeF();
   double scale = qMin(points.width() / image.width(),
                       points.height() / image.height());
   bool found = false;
   for (auto &box : page->textList()) {
      if (box->text() != "Invoice")
         continue;
      QRectF rect = box->boundingBox();
      QVERIFY2(qAbs(rect.left() - 100 * scale) < 2, qPrintable(
                  QString::number(rect.left())));
      QVERIFY2(qAbs(rect.width() - 300 * scale) < 2, qPrintable(
                  QString::number(rect.width())));
      /* Poppler measures down from the top, and adds a descent below
         the word; the image is at the bottom of the page */
      double top = points.height() - (image.height() - 200) * scale;
      QVERIFY2(qAbs(rect.top() - top) < 2, qPrintable(
                  QString::number(rect.top())));
      found = true;
   }
   QVERIFY(found);

   // an adjusted copy keeps the words too
   pdf = File::createFile(dir, "adjusted.pdf", nullptr, File::Type_pdf);
   QVERIFY(!pdf->create());
   QVERIFY(!max.copyToAdjusted(pdf, op, ImageAdjust::Adjust_whiten));
   QVERIFY(!pdf->getPageText(0, text));
   QVERIFY2(text.contains("Invoice"), qPrintable(text));
   delete pdf;
}


/* A stack of JPEGs is one file per page, named foo_p1.jpg, foo_p2.jpg
   and so on. Pages can be taken out of it, leaving the first file on
   the desk with a page number of 3, and the stack then starts with
   three pages which have no file behind them. Those pages cannot be
   read from the disk, but asking for one is not a fault: it is simply
   blank */

/* the files a desk finds in its folder, as a listing of it gives them,
   which leaves out those whose names start with a dot, such as the
   desk's own file: only on Unix are these hidden from QDir */
static DirectoryListing listFolder(const QString &dir)
{
   DirectoryListing listing;

   for (const QString &name : QDir(dir).entryList(QDir::Files)) {
      DirectoryEntry entry;

      if (name.startsWith('.'))
         continue;

      entry.name = name;
      listing.entries << entry;
   }
   listing.ok = true;
   return listing;
}

void TestFile::testJpegCopyName()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   QFile layout(dir + ".paperdesk");
   QVERIFY(layout.open(QIODevice::WriteOnly));
   layout.write("[Files]\ntestfile.max=10,20,0\n");
   layout.close();

   Desk *desk = new Desk(dir, dir);
   int pos;
   File *max = desk->findFile("testfile.max", pos);
   QVERIFY(max);
   QVERIFY(!max->load());
   int pages = max->pagecount();
   QVERIFY(pages > 1);

   /* each page is a file, the first of which the stack is named after,
      so that the stack is the file the folder has */
   Operation op("Copy", pages, 0);
   File *copy = nullptr;
   QVERIFY(!max->duplicateAny(File::Type_jpeg, 3, op, copy));
   QVERIFY(copy);
   QCOMPARE(copy->filename(), QString("testfile_copy_p1.jpg"));
   QCOMPARE(copy->pagecount(), pages);
   for (int i = 1; i <= pages; i++)
      QVERIFY(QFile::exists(dir + QString("testfile_copy_p%1.jpg").arg(i)));
   QVERIFY(!QFile::exists(dir + "testfile_copy.jpg"));

   // a copy of that is named after it, not after the file of its first page
   File *again = nullptr;
   QVERIFY(!copy->duplicateAny(File::Type_jpeg, 3, op, again));
   QVERIFY(again);
   QCOMPARE(again->filename(), QString("testfile_copy_copy_p1.jpg"));
   QCOMPARE(again->pagecount(), pages);

   // the folder read again has the same stack, with all its pages
   QVERIFY(desk->writeDesk());
   delete desk;
   desk = new Desk(dir, dir);
   desk->addListing(listFolder(dir), dir, nullptr);
   copy = desk->findFile("testfile_copy_p1.jpg", pos);
   QVERIFY(copy);
   QCOMPARE(copy->pagecount(), pages);
   QCOMPARE(desk->files().size(), 3);
   delete desk;
}


void TestFile::testJpegStackFiles()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QString other = dir + "other";
   QVERIFY(QDir(dir).mkdir("other"));

   // a stack of three pages, as the desk finds it
   QImage img(40, 30, QImage::Format_RGB32);
   img.fill(Qt::white);
   for (int i = 1; i <= 3; i++)
      QVERIFY(img.save(dir + QString("scan_p%1.jpg").arg(i), "JPG"));
   QFile layout(dir + ".paperdesk");
   QVERIFY(layout.open(QIODevice::WriteOnly));
   layout.write("[Files]\n");
   layout.close();
   Desk *desk = new Desk(dir, dir);
   desk->addListing(listFolder(dir), dir, nullptr);
   int pos;
   File *f = desk->findFile("scan_p1.jpg", pos);
   QVERIFY(f);
   QCOMPARE(f->pagecount(), 3);
   QCOMPARE(f->files(), QStringList({"scan_p1.jpg", "scan_p2.jpg",
                                     "scan_p3.jpg"}));

   // a plain copy has every page, as files of its own
   Operation op("Copy", 1, 0);
   File *copy = nullptr;
   QVERIFY(!f->duplicateAny(File::Type_other, 3, op, copy));
   QVERIFY(copy);
   QCOMPARE(copy->filename(), QString("scan_copy_p1.jpg"));
   QCOMPARE(copy->pagecount(), 3);
   for (int i = 1; i <= 3; i++)
      QVERIFY(QFile::exists(dir + QString("scan_copy_p%1.jpg").arg(i)));

   // moving it takes every page, and leaves none behind
   QString name;
   QVERIFY(!copy->move(other, name, false));
   QCOMPARE(name, QString("scan_copy_p1.jpg"));
   for (int i = 1; i <= 3; i++) {
      QString page = QString("scan_copy_p%1.jpg").arg(i);
      QVERIFY(QFile::exists(other + "/" + page));
      QVERIFY(!QFile::exists(dir + page));
   }

   // one whose name is taken there takes a new name, for every page
   QVERIFY(QFile::copy(other + "/scan_copy_p1.jpg", other + "/scan_p1.jpg"));
   QVERIFY(!f->move(other, name, true));
   QCOMPARE(name, QString("scan_move_p1.jpg"));
   for (int i = 1; i <= 3; i++)
      QVERIFY(QFile::exists(other + QString("/scan_move_p%1.jpg").arg(i)));

   /* if one page cannot go, those which went come back, so that the
      stack is not left in two pieces */
   QStringList moved;
   QVERIFY(QFile::copy(dir + "scan_p2.jpg", other + "/scan_p2.jpg"));
   QVERIFY(File::moveFiles(f->files(), dir, other, QString(), false,
                           moved));
   QVERIFY(moved.isEmpty());
   for (int i = 1; i <= 3; i++)
      QVERIFY(QFile::exists(dir + QString("scan_p%1.jpg").arg(i)));
   QVERIFY(!QFile::exists(other + "/scan_p3.jpg"));
   delete desk;
}


void TestFile::testJpegStackMissingPages()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   QImage img(40, 30, QImage::Format_RGB32);
   img.fill(Qt::white);
   QVERIFY(img.save(dir + "scan_p3.jpg", "JPG"));
   QVERIFY(img.save(dir + "scan_p4.jpg", "JPG"));

   Filejpeg jf(dir, "scan_p3.jpg", nullptr);
   QVERIFY(jf.load() == nullptr);

   /* the desk finds the second file and hands it to the first, with
      the page number the name carries */
   QString base, ext;
   int pagenum = 0;

   QVERIFY(File::decodePageNumber("scan_p4.jpg", base, pagenum, ext));
   QVERIFY(jf.claimFileAsNewPage("scan_p4.jpg", base, pagenum));

   /* the names count from one and the pages from zero, so the stack
      runs to page 3 with its first two pages missing */
   QCOMPARE(jf.pagecount(), 4);

   // the two real pages read back as images
   QImage page;
   QSize size, true_size;
   int bpp;

   QVERIFY(jf.getImage(2, false, page, size, true_size, bpp, false) == nullptr);
   QCOMPARE(page.size(), QSize(40, 30));
   QVERIFY(jf.getImage(3, false, page, size, true_size, bpp, false) == nullptr);
   QCOMPARE(page.size(), QSize(40, 30));

   /* the two which have no file are blank rather than an error; this
      used to report "Cannot open file" with the directory as its name,
      since a page with no filename was asked for the directory itself */
   for (int i = 0; i < 2; i++)
      {
      QVERIFY(jf.getImage(i, false, page, size, true_size, bpp, false)
              == nullptr);
      QVERIFY(page.isNull());
      }

   // and re-reading the whole stack from the disk is no different
   QVERIFY(jf.reload() == nullptr);
}


/* A sheet which jams can leave a page only a few lines high. Storing
   one used to fail with 'Out of memory (-720 bytes)': the tile size
   was chosen by taking whichever wasted least measured against the
   image itself, which nothing can beat on an image smaller than a
   single tile, so no size was chosen at all and the count of tiles
   came out negative */

void TestFile::testTinyPageStored()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const int w = 2400, h = 8;

   QByteArray data(w * 3 * h, (char)0xc0);
   QString name("page 1");
   Filemaxpage mp;

   mp.addData(w, h, 24, w * 3, name, false, false, 0, data, data.size());
   QVERIFY(!mp.compress());

   Filemax max(dir, "tiny.max", nullptr);
   QVERIFY(!max.create());
   QVERIFY(!max.addPage(&mp, true));

   // and it reads back at the size it went in
   Filemax again(dir, "tiny.max", nullptr);
   QVERIFY(!again.load());
   QCOMPARE(again.pagecount(), 1);

   QImage image;
   QSize size, true_size;
   int bpp;

   QVERIFY(!again.getImage(0, false, image, size, true_size, bpp, false));
   QCOMPARE(image.size(), QSize(w, h));
}


void TestFile::testJpegAnnotations()
{
   if (QStandardPaths::findExecutable("exiftool").isEmpty())
      QSKIP("exiftool is not installed");

   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   QImage img(80, 60, QImage::Format_RGB32);
   img.fill(Qt::white);
   QVERIFY(img.save(dir + "photo.jpg", "JPG"));

   {
      Filejpeg jf(dir, "photo.jpg", nullptr);
      QVERIFY(jf.load() == nullptr);

      QHash<int, QString> updates;
      updates[File::Annot_author] = "An Author";
      updates[File::Annot_title] = "A Title";
      updates[File::Annot_ocr] = "line one\nline two";
      QVERIFY(jf.putAnnot(updates) == nullptr);
   }

   // a fresh object reads the values back from the file itself
   Filejpeg again(dir, "photo.jpg", nullptr);
   QVERIFY(again.load() == nullptr);

   QString text;
   QVERIFY(again.getAnnot(File::Annot_author, text) == nullptr);
   QCOMPARE(text, QString("An Author"));
   QVERIFY(again.getAnnot(File::Annot_title, text) == nullptr);
   QCOMPARE(text, QString("A Title"));

   /* the ocr text spans lines; it used to be dropped entirely
      because it had no exif tag to go to */
   QVERIFY(again.getAnnot(File::Annot_ocr, text) == nullptr);
   QVERIFY2(text.contains("line one"), qPrintable(text));
   QVERIFY2(text.contains("line two"), qPrintable(text));
}


void TestFile::testJpegTransform()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   /* left half black, right half white so a flip is visible */
   QImage img(60, 40, QImage::Format_RGB32);
   img.fill(Qt::white);
   {
      QPainter paint(&img);
      paint.fillRect(0, 0, 30, 40, Qt::black);
   }
   QVERIFY(img.save(dir + "photo.jpg", "JPG"));

   {
      Filejpeg jf(dir, "photo.jpg", nullptr);
      QVERIFY(jf.load() == nullptr);
      QVERIFY(jf.transformPage(0, File::Transform_rotate90) == nullptr);
   }

   // the rotation lands on disk with swapped dimensions
   QImage turned(dir + "photo.jpg");
   QCOMPARE(turned.size(), QSize(40, 60));

   {
      Filejpeg jf(dir, "photo.jpg", nullptr);
      QVERIFY(jf.load() == nullptr);
      QVERIFY(jf.transformPage(0, File::Transform_rotate270) == nullptr);
   }
   QImage back(dir + "photo.jpg");
   QCOMPARE(back.size(), QSize(60, 40));

   // a horizontal flip swaps the dark and light halves
   {
      Filejpeg jf(dir, "photo.jpg", nullptr);
      QVERIFY(jf.load() == nullptr);
      QVERIFY(jf.transformPage(0, File::Transform_hflip) == nullptr);
   }
   QImage flipped(dir + "photo.jpg");
   QVERIFY(qGray(flipped.pixel(5, 20)) > 128);    // now light on the left
   QVERIFY(qGray(flipped.pixel(55, 20)) < 128);   // and dark on the right
}


/* Feed a synthetic 24-bit page through a Paperstack with auto colour on
   and return the depth it was stored at, with the coverage string */
static int scanSynthetic (const QByteArray &rgb, int width, int height,
                          QString &coverage, int chunk = 0,
                          Paperstack::t_sideways sideways = Paperstack::Sideways_no,
                          bool front = true, Filepage **mpp = NULL,
                          bool auto_size = true)
{
   Paperstack stack ("stack", "page", false);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.setAutoColour (true);
   stack.setAutoSize (auto_size);
   stack.setSideways (sideways);
   stack.addImage (width, height, 24, width * 3, front, false);
   /* feed the page in chunks of the given size, as a back end delivering
      raw data does, or all at once */
   if (!chunk)
      chunk = rgb.size ();
   for (int pos = 0; pos < rgb.size (); pos += chunk)
      stack.addImageBytes ((unsigned char *)rgb.data () + pos,
                           qMin (chunk, rgb.size () - pos));
   coverage = stack.coverageStr ();
   err_info *err = stack.confirmImage (mp, mutex);
   if (err || !mp)
      return -1;
   int depth = mp->_depth;
   if (mpp)
      *mpp = mp;
   else
      delete mp;
   return depth;
}

//! whether the given pixel of a stored mono page is black
static bool monoPixel (const Filepage *mp, int x, int y)
{
   const unsigned char *data = (const unsigned char *)mp->_data.constData ();

   return data [y * mp->_stride + (x >> 3)] & (0x80 >> (x & 7));
}

/* Sheets fed sideways are turned upright as they are stored: the front a
   quarter turn one way and the back, seen from the other side of the
   sheet, the other way */
/* The scanner scans the full width of its window. Fed sideways the page's
   height lies along that width and nothing trims it, so a page shorter
   than the window leaves the backing showing past the sheet's edge. The
   sheet is paper-bright somewhere along every line of it; the backing
   never is, so the page is cut off where the brightness stops */
void TestFile::testSidewaysCrop()
{
   const int width = 400, height = 400, paper = 300;
   QByteArray page (width * height * 3, (char)255);
   unsigned char *p = (unsigned char *)page.data ();
   QString cov;
   Filepage *mp;

   /* the sheet fills the first 'paper' columns; the grey backing shows
      beyond it, never as bright as the paper */
   for (int y = 0; y < height; y++)
      for (int x = paper; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 215;
         }

   // a line of text on the sheet, so it is not a blank page
   for (int y = 40; y < 44; y++)
      for (int x = 20; x < 280; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }

   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_right, true, &mp), 1);
   /* turned upright the scan's width becomes the height, and it should
      stop at the sheet rather than run on to the end of the window,
      give or take the margin left for skew */
   QCOMPARE (mp->_width, height);
   QVERIFY (mp->_height >= paper);
   QVERIFY (mp->_height <= paper + width / 25);
   delete mp;

   /* a blank sheet has no content to find, but it is still paper: it
      must be cut in the same place, not thrown away */
   page.fill ((char)255);
   for (int y = 0; y < height; y++)
      for (int x = paper; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 215;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_right, true, &mp), 1);
   QVERIFY (mp->_height >= paper);
   QVERIFY (mp->_height <= paper + width / 25);
   delete mp;

   /* a scan with nothing paper-bright anywhere gives nothing to cut
      on, so the window is kept whole rather than guessed at */
   page.fill ((char)240);
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_right, true, &mp), 1);
   QCOMPARE (mp->_height, width);
   delete mp;

   /* with auto-size off the user has asked for the page size they set,
      so the sheet is stored as wide as the window */
   page.fill ((char)255);
   for (int y = 0; y < height; y++)
      for (int x = paper; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 215;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_right, true, &mp, false),
             1);
   QCOMPARE (mp->_height, width);
   delete mp;
}


void TestFile::testSideways()
{
   const int width = 200, height = 100;
   QByteArray page (width * height * 3, (char)255);
   unsigned char *p = (unsigned char *)page.data ();
   QString cov;
   Filepage *mp;

   // a black square in the top-left corner of the scan
   for (int y = 0; y < 20; y++)
      for (int x = 0; x < 20; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }

   /* the top of the page at the left of the front: a quarter turn
      clockwise puts the square top right */
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_left, true, &mp), 1);
   QCOMPARE (mp->_width, height);
   QCOMPARE (mp->_height, width);
   QVERIFY (monoPixel (mp, 90, 10));
   QVERIFY (!monoPixel (mp, 10, 10));
   QVERIFY (!monoPixel (mp, 10, 190));
   delete mp;

   // the back of that sheet turns the other way: the square goes bottom left
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_left, false, &mp), 1);
   QCOMPARE (mp->_width, height);
   QVERIFY (monoPixel (mp, 10, 190));
   QVERIFY (!monoPixel (mp, 90, 10));
   delete mp;

   // with the top at the right, the front turns anticlockwise instead
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_top_right, true, &mp), 1);
   QVERIFY (monoPixel (mp, 10, 190));
   delete mp;

   // fed upright, the page is stored as scanned
   QCOMPARE (scanSynthetic (page, width, height, cov, 0,
                            Paperstack::Sideways_no, true, &mp), 1);
   QCOMPARE (mp->_width, width);
   QVERIFY (monoPixel (mp, 10, 10));
   delete mp;
}

/* The render thread decodes a page of a stack while the GUI thread adds
   pages to the same stack, which is what happens all through a scan.
   Adding a page grows the chunk list, moving it in memory, so a decode
   walking it must not be left holding where it used to be: that crashed
   the page renderer in decode_tiledata() */

void TestFile::testAddWhileRendering()
{
   QTemporaryDir tmp;
   QVERIFY (tmp.isValid ());

   QString dir = tmp.path () + "/";

   QVERIFY (!copyFixture ("testfile.max", tmp.path ()).isEmpty ());

   Filemax max (dir, "testfile.max", nullptr);

   QVERIFY (!max.load ());
   QVERIFY (max.pagecount () > 0);

   // a page to add over and over
   const int width = 200, height = 200;
   QByteArray rgb (width * height * 3, (char)255);
   unsigned char *p = (unsigned char *)rgb.data ();

   for (int y = 20; y < height - 20; y += 8)
      for (int x = 10; x < width - 10; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;

         px [0] = px [1] = px [2] = 0;
         }

   /* a page can only be added once, since the file takes over the
      memory it holds, so make one for each */
   const int adds = 40;
   QString cov;
   QList<Filepage *> page;

   for (int i = 0; i < adds; i++)
      {
      Filepage *mp = NULL;

      QCOMPARE (scanSynthetic (rgb, width, height, cov, 0,
                               Paperstack::Sideways_no, true, &mp), 1);
      QVERIFY (mp);
      page << mp;
      }

   int pages = max.pagecount ();
   QAtomicInt decoded (0), stop (0);
   QFuture<void> render = QtConcurrent::run ([&] ()
      {
      while (!stop.loadAcquire ())
         {
         QImage image;
         QSize size, trueSize;
         int bpp;

         if (max.getImage (0, false, image, size, trueSize, bpp, false))
            break;
         decoded.fetchAndAddRelaxed (1);

         /* the file's lock is not handed to a thread waiting for it, so
            reading again at once could keep the pages out for minutes */
         QThread::usleep (200);
         }
      });

   /* the pages are added while the page is read, so wait until it is:
      on a busy machine they could otherwise all go in before the thread
      reading it has started. This does not return before the thread
      stops, which uses the file */
   QElapsedTimer started;

   started.start ();
   while (!decoded.loadRelaxed () && started.elapsed () < 5000)
      QThread::msleep (1);
   for (int i = 0; i < adds; i++)
      QVERIFY (!max.addPage (page [i], false));
   stop.storeRelease (1);
   render.waitForFinished ();

   QVERIFY (decoded.loadRelaxed () > 0);
   QCOMPARE (max.pagecount (), pages + adds);
   QVERIFY (!max.flush ());
   qDeleteAll (page);
}


/* Real pages from the scanner, with what each should be stored as, so
   that a change made for one kind of page cannot quietly change what
   happens to another. test/files/corpus/corpus.txt says where they came
   from and how to add one */

void TestFile::testCorpus()
{
   QFile manifest (QString ("test/corpus/corpus.txt"));

   QVERIFY (manifest.open (QIODevice::ReadOnly | QIODevice::Text));

   QTextStream in (&manifest);
   int pages = 0;

   while (!in.atEnd ())
      {
      QString line = in.readLine ().trimmed ();

      if (line.isEmpty () || line.startsWith ('#'))
         continue;

      QStringList field = line.split (' ', Qt::SkipEmptyParts);

      QVERIFY2 (field.size () >= 4, qPrintable (line));

      QString name = field [0];
      Paperstack::t_sideways sideways =
         field [1] == "left" ? Paperstack::Sideways_top_left
            : field [1] == "right" ? Paperstack::Sideways_top_right
            : Paperstack::Sideways_no;
      int depth = field [2].toInt ();
      int height = field [3].toInt ();

      QImage im (QString ("test/corpus/") + name);

      QVERIFY2 (!im.isNull (), qPrintable (name));
      im = im.convertToFormat (QImage::Format_RGB888);

      QByteArray rgb;

      for (int y = 0; y < im.height (); y++)
         rgb.append ((const char *)im.constScanLine (y), im.width () * 3);

      QString cov;
      Filepage *mp = NULL;
      int got = scanSynthetic (rgb, im.width (), im.height (), cov, 0,
                               sideways, true, &mp);

      QVERIFY2 (mp, qPrintable (name));
      QVERIFY2 (got == depth,
                qPrintable (QString ("%1: stored at %2 bpp, expected %3 (%4)")
                            .arg (name).arg (got).arg (depth).arg (cov)));
      if (height)
         {
         int slack = height / 50;

         QVERIFY2 (qAbs (mp->_height - height) <= slack,
                   qPrintable (QString ("%1: stored %2 high, expected %3")
                               .arg (name).arg (mp->_height).arg (height)));
         }
      delete mp;
      pages++;
      }
   QVERIFY (pages >= 5);
}


void TestFile::testAutoColour()
{
   const int width = 200, height = 200;
   QByteArray page (width * height * 3, (char)255);
   unsigned char *p = (unsigned char *)page.data ();
   QString cov;

   /* black text-like strokes on white with soft edges, and some print
      showing through from the back of the sheet: mono, as text is */
   for (int y = 10; y < height - 10; y += 10)
      for (int x = 0; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         px [-3 * width] = px [1 - 3 * width] = px [2 - 3 * width] = 150;
         px [3 * width] = px [1 + 3 * width] = px [2 + 3 * width] = 200;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 1);
   QVERIFY (cov.endsWith (" mono"));

   /* the same page in chunks that split pixels between them, as raw
      data from a back end arrives: the pixels must stay in step, or the
      stroke edges read as colour */
   QCOMPARE (scanSynthetic (page, width, height, cov, 1001), 1);
   QVERIFY (cov.endsWith (" mono"));

   /* add a bold black heading and the mid-grey shadow of the paper edge
      that the scanner leaves along the top and bottom: still mono */
   for (int y = 40; y < 60; y++)
      for (int x = 20; x < 180; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 10;
         }
   for (int y = 0; y < height; y++)
      if (y < 8 || y >= height - 12)
         for (int x = 0; x < width; x++)
            {
            unsigned char *px = p + (y * width + x) * 3;
            px [0] = px [1] = px [2] = 160;
            }
   QCOMPARE (scanSynthetic (page, width, height, cov), 1);
   QVERIFY (cov.endsWith (" mono"));

   // the same page with a dark red mark on it: enough colour to keep
   for (int y = 80; y < 100; y++)
      for (int x = 20; x < 60; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = 90; px [1] = 30; px [2] = 30;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 24);
   QVERIFY (!cov.endsWith (" mono") && !cov.endsWith (" grey"));

   /* a page of text with a note written on it in pencil: the note is
      mid-toned all through, which mono would throw away, so the page is
      kept as grey although the print on it is as black as ever */
   page.fill ((char)255);
   for (int y = 10; y < height - 10; y += 10)
      for (int x = 0; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 1);
   QVERIFY (cov.endsWith (" mono"));

   for (int y = 101; y < 110; y++)
      for (int x = 40; x < 140; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 150;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 8);
   QVERIFY (cov.endsWith (" grey"));

   /* a page of text with a small stamp in blue ink on it: by area the
      stamp is half the colour a page needs to be called colour, but it
      is coloured through and through, which the fringes along the edges
      of black print are not */
   page.fill ((char)255);
   for (int y = 10; y < height - 10; y += 10)
      for (int x = 0; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }
   for (int y = 100; y < 115; y++)
      for (int x = 60; x < 75; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = 40; px [1] = 60; px [2] = 190;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 24);
   QVERIFY (!cov.endsWith (" mono") && !cov.endsWith (" grey"));

   /* a page of text with a picture on it that is ink and paper with no
      mid-tones at all, as an engraving is: the tones say nothing, but
      no print fills a block of the page solidly */
   page.fill ((char)255);
   for (int y = 10; y < height - 10; y += 10)
      for (int x = 0; x < width; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }
   for (int y = 20; y < 100; y++)
      for (int x = 20; x < 100; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 0;
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 8);
   QVERIFY (cov.endsWith (" grey"));

   /* a blank page with a small dark photograph on it, a twentieth of
      the page in the darker mid-tones: grey */
   page.fill ((char)255);
   for (int y = 80; y < 120; y++)
      for (int x = 50; x < 100; x++)
         {
         unsigned char *px = p + (y * width + x) * 3;
         px [0] = px [1] = px [2] = 70 + ((x * 7 + y * 3) % 60);
         }
   QCOMPARE (scanSynthetic (page, width, height, cov), 8);
   QVERIFY (cov.endsWith (" grey"));
}


/* Feed a page to the scan path as the back end delivers it and say
   whether it came out marked blank

   \param rgb    the page, as RGB pixels
   \param w, h   its size
   \param jpeg   true to hand it over as JPEG, as a colour scan arrives */
static bool scanIsBlank (const QByteArray &rgb, int w, int h, bool jpeg)
{
   Paperstack stack ("stack", "page", jpeg);
   QMutex mutex;
   Filepage *mp = NULL;
   QByteArray data = rgb;

   if (jpeg)
      {
      QImage im ((const uchar *)rgb.constData (), w, h, w * 3,
                 QImage::Format_RGB888);
      QBuffer buf (&data);

      data.clear ();
      buf.open (QIODevice::WriteOnly);
      im.save (&buf, "JPEG", 90);
      }
   stack.setBlankPolicy (Paperstack::ignore, 500);
   stack.addImage (w, h, 24, w * 3, true, jpeg);
   stack.addImageBytes ((unsigned char *)data.data (), data.size ());
   if (stack.confirmImage (mp, mutex) || !mp)
      return false;

   bool blank = mp->_mark_blank;

   delete mp;
   return blank;
}


/* The scanner sends a colour page as JPEG, so blank detection has to
   work on that as well as on raw pixels: a colour scan is the only kind
   which arrives compressed, and a blank sheet in the middle of one used
   to be kept as a page like any other */
void TestFile::testBlankJpeg()
{
   const int w = 400, h = 600;
   QByteArray blank (w * h * 3, (char)255);
   QByteArray printed = blank;
   unsigned char *p = (unsigned char *)printed.data ();

   /* something on the page, well over the 1-in-500 pixels which the
      blank threshold allows */
   for (int y = 100; y < 160; y++)
      for (int x = 100; x < 300; x++)
         p [(y * w + x) * 3] = p [(y * w + x) * 3 + 1] =
            p [(y * w + x) * 3 + 2] = 0;

   QVERIFY2 (scanIsBlank (blank, w, h, false), "raw blank page");
   QVERIFY2 (!scanIsBlank (printed, w, h, false), "raw printed page");
   QVERIFY2 (scanIsBlank (blank, w, h, true), "blank page sent as JPEG");
   QVERIFY2 (!scanIsBlank (printed, w, h, true), "printed page sent as JPEG");
}


/* A scanner told to stop at the foot of the sheet ends the page early,
   and what it said about the page beforehand stands: the JPEG header
   promises the lines of the whole window while the data stops short of
   them. The page must be stored at the length which arrived, or what is
   in the file cannot be read back out of it */
void TestFile::testShortJpegPage()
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
   data.truncate (data.size () / 4);

   Paperstack stack ("stack", "page", true);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.addImage (w, h, 24, w * 3, true, true);
   stack.addImageBytes ((unsigned char *)data.data (), data.size ());
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);
   QVERIFY2 (mp->_height > 0 && mp->_height < h,
             qPrintable (QString ("stored %1 lines of a page whose data "
                                  "holds fewer than %2").arg (mp->_height)
                         .arg (h)));
   delete mp;
}


/* A sheet narrower than the window the scanner was given leaves the
   backing showing down both sides of the page. With auto-size on it is
   cut off at the edge of the sheet, and for a page kept as the
   scanner's JPEG that is done by moving the JPEG's blocks about, so
   what is left is still what the scanner sent */
void TestFile::testNarrowSheetCrop()
{
   const int w = 640, h = 480, edge = 160;
   QImage im (w, h, QImage::Format_RGB888);

   /* the sheet in the middle with a line of print down it, the
      scanner's backing either side */
   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         {
         /* the backing is a light grey, as the scanner's is: lighter
            than ink and darker than paper */
         bool sheet = x >= edge && x < w - edge;
         int v = sheet ? 254 : 225;

         if (sheet && (y % 40) < 8 && x > edge + 20 && x < w - edge - 20)
            v = 0;
         im.setPixel (x, y, qRgb (v, v, v));
         }

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 90));
   buf.close ();

   Paperstack stack ("stack", "page", true);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.setAutoSize (true);
   stack.addImage (w, h, 24, w * 3, true, true);
   stack.addImageBytes ((unsigned char *)data.data (), data.size ());
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);

   /* the sheet is 320 wide, and a margin is left round it; the cut can
      only fall on a JPEG block boundary, so a little more is kept */
   QVERIFY2 (mp->_width >= w - 2 * edge && mp->_width < w - edge,
             qPrintable (QString ("stored %1 wide for a sheet %2 wide in "
                                  "a window %3 wide").arg (mp->_width)
                         .arg (w - 2 * edge).arg (w)));
   QCOMPARE (mp->_height, h);
   delete mp;
}


/* A sheet which went through the feeder a little askew has its corners
   out beyond the rest of it. The columns they lie in are mostly
   backing, so a rule which asks for half a column of paper puts the
   edge of the sheet inside them, and cutting the page there takes the
   corners off along with the backing */
void TestFile::testSkewedSheetCrop()
{
   const int w = 800, h = 600, sheet = 500, lean = 40;
   QByteArray page (w * h * 3, (char)0);
   unsigned char *p = (unsigned char *)page.data ();

   /* the sheet leans across the window by `lean' columns from top to
      bottom, as a sheet fed a degree or two off square does */
   for (int y = 0; y < h; y++)
      {
      int at = (w - sheet) / 2 - lean / 2 + lean * y / h;

      for (int x = 0; x < w; x++)
         {
         bool on_sheet = x >= at && x < at + sheet;
         int v = on_sheet ? 254 : 225;

         // a line of print, well inside the sheet
         if (on_sheet && (y % 50) < 6 && x > at + 40 && x < at + sheet - 40)
            v = 0;
         p [(y * w + x) * 3] = p [(y * w + x) * 3 + 1] =
            p [(y * w + x) * 3 + 2] = v;
         }
      }

   QString cov;
   Filepage *mp = NULL;
   int depth = scanSynthetic (page, w, h, cov, 0, Paperstack::Sideways_no,
                              true, &mp, true);

   QVERIFY (depth > 0);
   QVERIFY (mp);

   /* the sheet reaches from the leftmost point of its top edge to the
      rightmost point of its foot, which is `sheet' plus the lean; the
      page must be at least that wide, and not the whole window */
   QVERIFY2 (mp->_width >= sheet + lean,
             qPrintable (QString ("stored %1 wide, but the sheet covers "
                                  "%2 columns of the window")
                         .arg (mp->_width).arg (sheet + lean)));
   QVERIFY2 (mp->_width < w,
             qPrintable (QString ("stored %1 wide: the backing was kept")
                         .arg (mp->_width)));
   delete mp;
}


/* Which pages to remove is decided by the page view, whose list of
   pages is not always the stack's: it can hold pages which never
   reached the file, or belong to another stack. That used to stop the
   program with an assertion at the end of a scan, taking the pages
   which had just been scanned with it */
void TestFile::testRemovePagesMismatch()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(dir, "testfile.max", nullptr);
   QVERIFY(max.load() == nullptr);
   int orig = max.pagecount();
   QVERIFY(orig > 1);

   /* a list longer than the stack, asking for a page past the end of
      it as well as one it has */
   QBitArray pages(orig + 3);
   pages.setBit(0);
   pages.setBit(orig + 2);
   QByteArray del_info;
   int count = 2;

   QVERIFY(max.removePages(pages, del_info, count) == nullptr);

   // the page the stack has is gone, and the one it does not have is
   // reported as not removed
   QCOMPARE(max.pagecount(), orig - 1);
   QCOMPARE(count, 1);

   /* asking for every page that is left, which is what a scan of
      nothing but blank sheets comes to, empties the stack rather than
      stopping the program */
   int left = max.pagecount();
   QBitArray all(left);

   all.fill(true);
   count = left;
   QVERIFY(max.removePages(all, del_info, count) == nullptr);
   QCOMPARE(max.pagecount(), 0);
}


/* The scanner's JPEG arrives in pieces, and the decoder is fed each
   piece as it comes. A marker in it can say to skip over more than has
   arrived so far, which leaves the decoder to take the rest of that
   skip out of the pieces which follow: get that wrong and it starts
   again in the middle of the marker.

   This checks that a page put together from small pieces, with a
   marker across several of them, still comes out whole. A decoder
   which loses its place here usually finds it again at the next
   marker, so this is a check that the pieces are handled at all
   rather than a test of what happens when it does not */
void TestFile::testJpegInChunks()
{
   const int w = 256, h = 400;
   QImage im (w, h, QImage::Format_RGB888);

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb ((x * 5) & 0xff, (y * 3) & 0xff,
                                  ((x + y) * 7) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 85));
   buf.close ();

   /* a comment holding more than one piece of the data, so the skip
      over it must carry from one piece to the next, as the scanner's
      own markers do */
   QByteArray marker ("\xff\xfe", 2);
   const int len = 5000;

   marker.append ((char)((len + 2) >> 8));
   marker.append ((char)((len + 2) & 0xff));

   /* what is inside it looks like the start of a picture, so a decoder
      which comes back in the middle of it goes off making one rather
      than quietly finding its way again */
   for (int i = 0; i < len; i += 4)
      marker.append ("\xff\xd8\xff\xc4", 4);
   marker.truncate (4 + len);
   /* put it where the picture starts, so that a decoder which comes
      back in the wrong place lands in the middle of the picture data
      rather than in the headers, where it would find its feet again */
   int sos = data.indexOf (QByteArray ("\xff\xda", 2));

   QVERIFY (sos > 0);
   data.insert (sos, marker);

   QString cov;
   Filepage *mp = NULL;
   Paperstack stack ("stack", "page", true);
   QMutex mutex;

   stack.addImage (w, h, 24, w * 3, true, true);
   for (int pos = 0; pos < data.size (); pos += 1024)
      stack.addImageBytes ((unsigned char *)data.data () + pos,
                           qMin (1024, data.size () - pos));
   cov = stack.coverageStr ();
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);
   QCOMPARE (mp->_height, h);

   /* every line of the page is there: a decode which lost its way
      leaves the rest of the page as a flat fill */
   QImage out;
   QVERIFY (out.loadFromData (mp->_data, "JPEG"));
   out = out.convertToFormat (QImage::Format_RGB888);
   QCOMPARE (out.height (), h);

   int last = 0;

   for (int y = 0; y < out.height (); y++)
      {
      QRgb first = out.pixel (0, y);
      bool flat = true;

      for (int x = 1; x < out.width () && flat; x++)
         flat = out.pixel (x, y) == first;
      if (!flat)
         last = y + 1;
      }
   QVERIFY2 (last == h,
             qPrintable (QString ("the page has picture down to line %1 "
                                  "of %2").arg (last).arg (h)));
   delete mp;
}


/* A scanner set to stop at the foot of the sheet cannot say how long a
   page will be, so the page starts with room for a guess and the JPEG
   header says how long it really is. Making room for a longer page used
   to move the bytes the decoder was part way through reading, and it
   carried on reading the memory they had been in: the page came out
   with an inch of picture and the rest flat grey, or not at all.

   The pages which showed this up were 11x17, well past the guess; a
   letter page is inside it and was never touched */
void TestFile::testJpegLongerThanExpected()
{
   const int w = 256, h = 900;          // far longer than w * 13 / 10
   QImage im (w, h, QImage::Format_RGB888);

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb ((x * 5) & 0xff, (y * 3) & 0xff,
                                  ((x * y) / 7) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 85));
   buf.close ();

   Paperstack stack ("stack", "page", true);
   QMutex mutex;
   Filepage *mp = NULL, *mpb = NULL;

   /* both sides of a sheet, as a duplex scan does: the memory the
      first page gives up when it makes room is taken by the second,
      so anything still reading it reads the second page's data */
   stack.addImage (w, -1, 24, w * 3, true, true);
   stack.addImageBack (w, -1, 24, w * 3, true);
   for (int pos = 0; pos < data.size (); pos += 4096)
      stack.addImageBytes ((unsigned char *)data.data () + pos,
                           qMin (4096, data.size () - pos));
   for (int pos = 0; pos < data.size (); pos += 4096)
      stack.addImageBytesBack ((unsigned char *)data.data () + pos,
                               qMin (4096, data.size () - pos));
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (!stack.confirmImageBack (mpb, mutex));
   QVERIFY (mp && mpb);
   QCOMPARE (mp->_height, h);
   QCOMPARE (mpb->_height, h);

   /* the whole page is there: a decode which lost the data it was
      reading leaves the rest of the page flat */
   QImage out;

   QVERIFY (out.loadFromData (mp->_data, "JPEG"));
   out = out.convertToFormat (QImage::Format_RGB888);
   QCOMPARE (out.height (), h);

   int last = 0;

   for (int y = 0; y < out.height (); y++)
      {
      QRgb first = out.pixel (0, y);
      bool flat = true;

      for (int x = 1; x < out.width () && flat; x++)
         flat = out.pixel (x, y) == first;
      if (!flat)
         last = y + 1;
      }
   QVERIFY2 (last == h,
             qPrintable (QString ("the page has picture down to line %1 of "
                                  "%2").arg (last).arg (h)));

   QImage back;

   QVERIFY (back.loadFromData (mpb->_data, "JPEG"));
   back = back.convertToFormat (QImage::Format_RGB888);
   last = 0;
   for (int y = 0; y < back.height (); y++)
      {
      QRgb first = back.pixel (0, y);
      bool flat = true;

      for (int x = 1; x < back.width () && flat; x++)
         flat = back.pixel (x, y) == first;
      if (!flat)
         last = y + 1;
      }
   QVERIFY2 (last == h,
             qPrintable (QString ("the back has picture down to line %1 of "
                                  "%2").arg (last).arg (h)));
   delete mp;
   delete mpb;
}


/* A scanner told to stop at the foot of the sheet says at the start how
   long the page could be - the whole window - and then ends the picture
   where the sheet ends, finishing the file off properly. The decoder
   fills the lines which never came with flat grey and reports a full
   page, so a receipt a foot long came out as a yard of grey with a
   receipt at the top */
void TestFile::testJpegStopsShort()
{
   const int w = 256, h = 600, real = 200;
   QImage im (w, h, QImage::Format_RGB888);

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb ((x * 5) & 0xff, (y * 7) & 0xff,
                                  ((x + y) * 3) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 85));
   buf.close ();

   /* cut the picture short and finish the file off, as the scanner
      does when the sheet ends before the window does */
   data.truncate (data.size () * real / h);
   data.append ("\xff\xd9", 2);

   Paperstack stack ("stack", "page", true);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.addImage (w, h, 24, w * 3, true, true);
   for (int pos = 0; pos < data.size (); pos += 4096)
      stack.addImageBytes ((unsigned char *)data.data () + pos,
                           qMin (4096, data.size () - pos));
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);

   /* stored at the length which arrived, near enough: the decoder
      works in blocks, so the last of them may be part full */
   QVERIFY2 (mp->_height > real / 2 && mp->_height < real + 32,
             qPrintable (QString ("stored %1 lines for a page which sent "
                                  "about %2 of the %3 it promised")
                         .arg (mp->_height).arg (real).arg (h)));
   delete mp;
}


/* A scanner asked to straighten each page hands it back turned upright
   and standing on a ground of its own, which is black. Ink stands in
   for the sheet when a cover is printed to its edges, and that ground
   is ink from edge to edge, so a page cut that way keeps the whole
   window: a receipt came back straight and in the middle of a foot of
   black */
void TestFile::testDeskewedSheetCrop()
{
   const int w = 800, h = 600, edge = 250;
   QByteArray page (w * h * 3, (char)0);
   unsigned char *p = (unsigned char *)page.data ();

   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         {
         // the sheet, on the black ground the scanner stands it on
         bool sheet = x >= edge && x < w - edge;
         int v = sheet ? 254 : 8;

         if (sheet && (y % 40) < 6 && x > edge + 20 && x < w - edge - 20)
            v = 0;
         p [(y * w + x) * 3] = p [(y * w + x) * 3 + 1] =
            p [(y * w + x) * 3 + 2] = v;
         }

   Paperstack stack ("stack", "page", false);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.setAutoSize (true);
   stack.setDeskewed (true);
   stack.addImage (w, h, 24, w * 3, true, false);
   stack.addImageBytes ((unsigned char *)page.data (), page.size ());
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);

   QVERIFY2 (mp->_width >= w - 2 * edge && mp->_width < w - edge,
             qPrintable (QString ("stored %1 wide for a sheet %2 wide "
                                  "standing on a black ground %3 wide")
                         .arg (mp->_width).arg (w - 2 * edge).arg (w)));
   delete mp;
}


/* The page is made ready for the window the scanner was given, or for
   what the scanner said it would send. What arrives can be longer than
   either: a page the scanner straightened for itself stands square in a
   box which has to hold it cornerwise, and a scanner reading past the
   foot of a sheet sends what it read. There has to be a line waiting
   for every line the decoder writes, or it writes past the end of them,
   which is a crash inside the JPEG library with nothing in the stack to
   say where it came from */
void TestFile::testJpegTallerThanSaid()
{
   const int w = 600, said_w = 300, said = 100, real = 800;
   QImage im (w, real, QImage::Format_RGB888);

   for (int y = 0; y < real; y++)
      for (int x = 0; x < w; x++)
         im.setPixel (x, y, qRgb (x & 0xff, y & 0xff, (x + y) & 0xff));

   QByteArray data;
   QBuffer buf (&data);

   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (im.save (&buf, "JPEG", 85));
   buf.close ();

   Paperstack stack ("stack", "page", true);
   QMutex mutex;
   Filepage *mp = NULL;

   /* the scanner said the page would be small, and sends a bigger one
      in both directions, as it does for a page it straightened */
   stack.addImage (said_w, said, 24, said_w * 3, true, true);
   for (int pos = 0; pos < data.size (); pos += 4096)
      stack.addImageBytes ((unsigned char *)data.data () + pos,
                           qMin (4096, data.size () - pos));
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);
   QCOMPARE (mp->_width, w);
   QCOMPARE (mp->_height, real);
   delete mp;
}


/* A sheet which jams ends its page wherever it stops, so the page holds
   fewer lines than the scanner said it would. Storing it at the length
   the scanner promised leaves a page with less in it than it says, and
   whatever comes to compress it is handed too few lines: the JPEG
   library says so, once for every part of the page it is asked for */
void TestFile::testRawPageCutShort()
{
   const int w = 200, said = 400, got = 150;
   QByteArray data (w * 3 * got, (char)0xc0);

   Paperstack stack ("stack", "page", false);
   QMutex mutex;
   Filepage *mp = NULL;

   stack.addImage (w, said, 24, w * 3, true, false);
   stack.addImageBytes ((unsigned char *)data.data (), data.size ());
   QVERIFY (!stack.confirmImage (mp, mutex));
   QVERIFY (mp);

   QCOMPARE (mp->_height, got);
   QVERIFY2 (mp->_data.size () >= mp->_height * mp->_stride,
             qPrintable (QString ("the page says %1 lines of %2 bytes but "
                                  "holds %3 bytes").arg (mp->_height)
                         .arg (mp->_stride).arg (mp->_data.size ())));
   delete mp;
}


/* Split one page of a stack into its own one-page file, the way the
   server's /pages/N route does */
static err_info *writePageFile(Filemax *src, int pagenum, const QString &dir)
{
   QString fname = Filemax::pageFileName(pagenum);
   File *dest = File::createFile(dir + "/", fname, nullptr, File::Type_max);
   err_info *err = dest->create();

   if (!err)
      err = src->unstackPages(pagenum, 1, false, dest);
   if (!err)
      err = dest->flush();
   delete dest;
   return err;
}


/* Describe a stack the way the server's /info route does, with an
   annotation or two; @p text gives every page a known text so a page
   that has not arrived can still answer getPageText() */
static void writeInfo(Filemax *src, const QString &dir, bool text)
{
   QJsonArray pages;

   for (int i = 0; i < src->pagecount(); i++) {
      QJsonObject pj;
      QSize size, trueSize, preview;
      int bpp = 0, bytes = 0, comp = 0, pbpp = 0;
      QDateTime stamp;
      QString title;

      pj["page"] = i + 1;
      if (!src->getImageInfo(i, size, trueSize, bpp, bytes, comp, stamp)) {
         pj["width"] = size.width();
         pj["height"] = size.height();
         pj["trueWidth"] = trueSize.width();
         pj["trueHeight"] = trueSize.height();
         pj["bpp"] = bpp;
         pj["bytes"] = bytes;
         pj["compressed"] = comp;
         pj["modified"] = stamp.toString(Qt::ISODate);
      }
      if (!src->getPreviewInfo(i, preview, pbpp)) {
         pj["previewWidth"] = preview.width();
         pj["previewHeight"] = preview.height();
      }
      if (!src->getPageTitle(i, title))
         pj["title"] = title;
      if (text)
         pj["text"] = QString("text of page %1").arg(i + 1);
      pages.append(pj);
   }

   QJsonObject annots;
   annots["author"] = "Simon";
   annots["notes"] = "sparse test";

   QJsonObject top;
   top["pagecount"] = src->pagecount();
   top["pages"] = pages;
   top["annotations"] = annots;

   QFile f(dir + "/info.json");
   QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
   f.write(QJsonDocument(top).toJson());
}


static QImage rgb(const QImage &img)
{
   return img.convertToFormat(QImage::Format_RGB32);
}


void TestFile::testSparseStack()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   Filemax *src = new Filemax(dir, "testfile.max", nullptr);
   QVERIFY(src->load() == nullptr);
   const int count = src->pagecount();
   QVERIFY(count >= 4);

   /* pages 1 and 3 have arrived; the rest have not */
   const QString pageDir = tmp.path() + "/stack.d";
   QVERIFY(QDir().mkpath(pageDir));
   QVERIFY(writePageFile(src, 0, pageDir) == nullptr);
   QVERIFY(writePageFile(src, 2, pageDir) == nullptr);
   writeInfo(src, pageDir, false);

   Filemax *sp = new Filemax(dir, "stack.max", nullptr);
   sp->setPageDir(pageDir);
   QVERIFY(sp->isSparse());
   QVERIFY(sp->load() == nullptr);
   QVERIFY(sp->valid());

   QCOMPARE(sp->pagecount(), count);
   QVERIFY(sp->hasPage(0));
   QVERIFY(!sp->hasPage(1));
   QVERIFY(sp->hasPage(2));

   /* sizes, previews and titles come from info.json for every page,
      whether or not its file is here */
   for (int i = 0; i < count; i++) {
      QSize s1, t1, s2, t2, p1, p2;
      int b1 = 0, n1 = 0, c1 = 0, b2 = 0, n2 = 0, c2 = 0, pb1 = 0, pb2 = 0;
      QDateTime d1, d2;
      QString title1, title2;

      QVERIFY(src->getImageInfo(i, s1, t1, b1, n1, c1, d1) == nullptr);
      QVERIFY(sp->getImageInfo(i, s2, t2, b2, n2, c2, d2) == nullptr);
      QCOMPARE(s2, s1);
      QCOMPARE(t2, t1);
      QCOMPARE(b2, b1);
      QCOMPARE(n2, n1);
      QCOMPARE(c2, c1);

      QVERIFY(src->getPreviewInfo(i, p1, pb1) == nullptr);
      QVERIFY(sp->getPreviewInfo(i, p2, pb2) == nullptr);
      QCOMPARE(p2, p1);
      QCOMPARE(pb2, pb1);

      QVERIFY(src->getPageTitle(i, title1) == nullptr);
      QVERIFY(sp->getPageTitle(i, title2) == nullptr);
      QCOMPARE(title2, title1);
   }

   QString annot;
   QVERIFY(sp->getAnnot(File::Annot_author, annot) == nullptr);
   QCOMPARE(annot, QString("Simon"));
   QVERIFY(sp->getAnnot(File::Annot_notes, annot) == nullptr);
   QCOMPARE(annot, QString("sparse test"));
   QVERIFY(sp->getAnnot(File::Annot_keywords, annot) == nullptr);
   QVERIFY(annot.isEmpty());

   /* a page that is here decodes to the same pixels as the whole file */
   QImage i1, i2;
   QSize s1, t1, s2, t2;
   int b1 = 0, b2 = 0;
   QVERIFY(src->getImage(0, false, i1, s1, t1, b1, false) == nullptr);
   QVERIFY(sp->getImage(0, false, i2, s2, t2, b2, false) == nullptr);
   QCOMPARE(i2.size(), i1.size());
   QCOMPARE(rgb(i2), rgb(i1));

   QImage pv1, pv2;
   QVERIFY(src->getPreviewImage(2, pv1, false) == nullptr);
   QVERIFY(sp->getPreviewImage(2, pv2, false) == nullptr);
   QCOMPARE(rgb(pv2), rgb(pv1));

   /* a page that is not here is reported, not read from a file that
      does not exist */
   err_info *err = sp->getImage(1, false, i2, s2, t2, b2, false);
   QVERIFY(err != nullptr);
   QCOMPARE(err->errnum, (int)ERR_file_not_loaded_yet1);
   QString text;
   err = sp->getPageText(1, text);
   QVERIFY(err != nullptr);
   QCOMPARE(err->errnum, (int)ERR_file_not_loaded_yet1);

   /* ...until it arrives */
   QVERIFY(writePageFile(src, 1, pageDir) == nullptr);
   sp->pageArrived(1);
   QVERIFY(sp->hasPage(1));
   QVERIFY(src->getImage(1, false, i1, s1, t1, b1, false) == nullptr);
   QVERIFY(sp->getImage(1, false, i2, s2, t2, b2, false) == nullptr);
   QCOMPARE(rgb(i2), rgb(i1));

   /* reloading rebuilds the page list and keeps working */
   QVERIFY(sp->reload() == nullptr);
   QCOMPARE(sp->pagecount(), count);
   QVERIFY(sp->getImage(1, false, i2, s2, t2, b2, false) == nullptr);
   QCOMPARE(rgb(i2), rgb(i1));

   /* text carried in info.json answers for a page that has not arrived */
   writeInfo(src, pageDir, true);
   QVERIFY(sp->reload() == nullptr);
   QVERIFY(sp->getPageText(3, text) == nullptr);
   QCOMPARE(text, QString("text of page 4"));

   delete sp;
   delete src;
}


void TestFile::testSparseOcr()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   Filemax *src = new Filemax(dir, "testfile.max", nullptr);
   QVERIFY(src->load() == nullptr);
   QVERIFY(!src->putPageOcr(1, ocrFor("second")));
   QVERIFY(!src->flush());

   /* the page read and one not read have arrived; a third has not */
   const QString pageDir = tmp.path() + "/stack.d";
   QVERIFY(QDir().mkpath(pageDir));
   QVERIFY(writePageFile(src, 0, pageDir) == nullptr);
   QVERIFY(writePageFile(src, 1, pageDir) == nullptr);
   writeInfo(src, pageDir, false);

   Filemax *sp = new Filemax(dir, "stack.max", nullptr);
   sp->setPageDir(pageDir);
   QVERIFY(sp->load() == nullptr);

   // the words come from the page's own file
   OcrPage ocr;
   QVERIFY(!sp->getPageOcr(1, ocr));
   QCOMPARE(ocr, ocrFor("second"));
   QVERIFY(!sp->getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());

   // a page which has not arrived says so, rather than that it was not read
   err_info *err = sp->getPageOcr(2, ocr);
   QVERIFY(err != nullptr);
   QCOMPARE(err->errnum, (int)ERR_file_not_loaded_yet1);

   // and nothing is written to the stack, nor to the page's file
   QVERIFY(sp->putPageOcr(0, ocrFor("nope")) != nullptr);
   QVERIFY(!sp->getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());

   delete sp;
   delete src;
}


static QList<QDateTime> pageDates(const QString &dir, const QString &fname)
{
   Filemax max(dir, fname, nullptr);
   QList<QDateTime> dates;

   if (max.load())
      return dates;
   for (int i = 0; i < max.pagecount(); i++)
      {
      QSize size, trueSize;
      int bpp, bytes, compressed;
      QDateTime stamp;

      max.getImageInfo(i, size, trueSize, bpp, bytes, compressed, stamp);
      dates << stamp;
      }
   return dates;
}


void TestFile::testOldStackDates()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QString path = copyFixture("testfile.max", tmp.path());
   QVERIFY(!path.isEmpty());

   /* make it an older stack: version 0, whose page records keep no
      dates, so that every page shows the date of the file */
   {
      QFile f(path);
      QVERIFY(f.open(QIODevice::ReadWrite));
      QVERIFY(f.seek(0x20));
      const char zero[4] = {0, 0, 0, 0};
      QCOMPARE(f.write(zero, 4), qint64(4));
   }
   QList<QDateTime> before = pageDates(dir, "testfile.max");
   QVERIFY(before.size() > 2);
   for (const QDateTime &d : before)
      QCOMPARE(d, before.first());

   // a change to one page writes the file, which makes it a current one
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.putPageOcr(1, ocrFor("one page")));
      QVERIFY(!max.flush());
   }

   // every page shows the date it showed, those not changed included
   QList<QDateTime> after = pageDates(dir, "testfile.max");
   QCOMPARE(after.size(), before.size());
   for (int i = 0; i < after.size(); i++)
      QVERIFY2(after[i] == before[i], qPrintable(
         QString("page %1: %2, was %3").arg(i + 1)
            .arg(after[i].toString(Qt::ISODate),
                 before[i].toString(Qt::ISODate))));

   // and they are kept now, so later writes leave them alone
   {
      Filemax max(dir, "testfile.max", nullptr);
      QVERIFY(!max.load());
      QVERIFY(!max.putPageOcr(2, ocrFor("another")));
      QVERIFY(!max.flush());
   }
   QCOMPARE(pageDates(dir, "testfile.max"), before);
   OcrPage ocr;
   Filemax check(dir, "testfile.max", nullptr);
   QVERIFY(!check.load());
   QVERIFY(!check.getPageOcr(1, ocr));
   QCOMPARE(ocr, ocrFor("one page"));
}


void TestFile::testStackIo()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QString maxPath = copyFixture("100pp_from_pdf.max", tmp.path());
   QVERIFY(!maxPath.isEmpty());

   IoStats::reset();

   // as the desk reads one: its page count, then its preview
   Filemax *max = new Filemax(dir, "100pp_from_pdf.max", nullptr);
   QVERIFY(max->load() == nullptr);
   QVERIFY(!max->pixmap(true).isNull());
   delete max;

   /* a .max is read in parts, so less than the whole of it, but each part
      counts, with the opens, and nothing is written */
   IoStats::Counts got = IoStats::forPath(maxPath);
   QVERIFY(got.opens >= 1);
   QVERIFY(got.reads > 0);
   QVERIFY(got.readBytes > 0);
   QVERIFY2(got.readBytes < QFileInfo(maxPath).size(),
            qPrintable(IoStats::describe(got)));
   QCOMPARE(got.writes, qint64(0));

   // a PDF or JPEG is read whole by a library, each time it is opened
   for (const QString &name : {QString("testpdf.pdf"),
                               QString("greyscale_gradient.jpg")})
      {
      QString path = copyFixture(name, tmp.path());
      QVERIFY(!path.isEmpty());

      File *f = File::createFile(dir, name, nullptr,
                                 File::typeFromName(name));
      QVERIFY(f->load() == nullptr);
      delete f;

      IoStats::Counts each = IoStats::forPath(path);
      QVERIFY2(each.opens >= 1, qPrintable(name));
      QCOMPARE(each.readBytes, each.opens * QFileInfo(path).size());
      }
   QCOMPARE(IoStats::byPath().size(), 3);
   IoStats::reset();
}


void TestFile::testDeskIo()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   // a layout which places the stack
   QString layout = dir + ".paperdesk";
   QFile file(layout);
   QVERIFY(file.open(QIODevice::WriteOnly));
   file.write("[Files]\ntestfile.max=10,20,0\n");
   file.close();
   qint64 size = file.size();

   IoStats::reset();
   Desk *desk = new Desk(dir, dir);
   IoStats::Counts got = IoStats::forPath(layout);
   QCOMPARE(got.opens, qint64(1));
   QCOMPARE(got.readBytes, size);
   QCOMPARE(got.writes, qint64(0));

   QVERIFY(desk->writeDesk());
   got = IoStats::forPath(layout);
   QCOMPARE(got.writes, qint64(1));
   QCOMPARE(got.writeBytes, QFileInfo(layout).size());
   delete desk;
   IoStats::reset();
}


void TestFile::testLazyPageRecords()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QString path = copyFixture("100pp_from_pdf.max", tmp.path());
   QVERIFY(!path.isEmpty());

   // the page titles, as they are when every record is read
   QStringList titles;
   {
      Filemax all(dir, "100pp_from_pdf.max", nullptr);
      QVERIFY(all.load() == nullptr);
      for (int i = 0; i < all.pagecount(); i++)
         titles << all.pageTitle(i);
   }
   QCOMPARE(titles.size(), 100);

   /* showing a stack on the desk reads its page table and the record and
      preview of the page shown, not a record for each of its 100 pages */
   IoStats::reset();
   Filemax *max = new Filemax(dir, "100pp_from_pdf.max", nullptr);
   QVERIFY(max->load() == nullptr);
   QCOMPARE(max->pagecount(), 100);
   QVERIFY(!max->pixmap(true).isNull());
   IoStats::Counts got = IoStats::forPath(path);
   QVERIFY2(got.reads < 30, qPrintable(IoStats::describe(got)));

   // a page further on has its record read when it is wanted
   QCOMPARE(max->pageTitle(99), titles[99]);
   QVERIFY(IoStats::forPath(path).reads > got.reads);
   QCOMPARE(max->pageTitle(50), titles[50]);

   QImage image;
   QSize size, trueSize;
   int bpp;
   QVERIFY(max->getImage(99, false, image, size, trueSize, bpp, false)
           == nullptr);
   QVERIFY(!image.isNull());
   delete max;
   IoStats::reset();
}


void TestFile::testSlowExiftool()
{
#ifdef Q_OS_WIN
   QSKIP("needs a shell script in place of exiftool");
#else
   QString real = QStandardPaths::findExecutable("exiftool");
   if (real.isEmpty())
      QSKIP("exiftool is not installed");

   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // an exiftool which takes over a second, as one can on a busy machine
   QDir().mkpath(dir + "bin");
   QFile slow(dir + "bin/exiftool");
   QVERIFY(slow.open(QIODevice::WriteOnly));
   slow.write(QString("#!/bin/sh\nsleep 1.2\nexec '%1' \"$@\"\n")
              .arg(real).toUtf8());
   slow.close();
   QVERIFY(slow.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                               | QFileDevice::ExeOwner));

   QByteArray path = qgetenv("PATH");
   qputenv("PATH", (dir + "bin:").toUtf8() + path);
   auto restore = qScopeGuard([path] { qputenv("PATH", path); });

   QImage img(80, 60, QImage::Format_RGB32);
   img.fill(Qt::white);
   QVERIFY(img.save(dir + "photo.jpg", "JPG"));

   Filejpeg jf(dir, "photo.jpg", nullptr);
   QVERIFY(jf.load() == nullptr);
   QHash<int, QString> updates;
   updates[File::Annot_author] = "An Author";
   QVERIFY(jf.putAnnot(updates) == nullptr);

   Filejpeg again(dir, "photo.jpg", nullptr);
   QVERIFY(again.load() == nullptr);
   QString text;
   QVERIFY(again.getAnnot(File::Annot_author, text) == nullptr);
   QCOMPARE(text, QString("An Author"));
#endif
}


/* the image of a page, as the page view gets it */
static QImage pageImage(File *f, int pagenum)
{
   QImage image;
   QSize size, trueSize;
   int bpp;

   if (f->getImage(pagenum, false, image, size, trueSize, bpp, false))
      return QImage();
   return image;
}

void TestFile::testPdfRemovePages()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   QVERIFY(!copyFixture("testpdf.pdf", tmp.path()).isEmpty());

   File *f = File::createFile(dir, "testpdf.pdf", nullptr, File::Type_pdf);
   QVERIFY(!f->load());
   int count = f->pagecount();
   QVERIFY(count >= 5);
   QList<QImage> before;
   for (int i = 0; i < count; i++)
      before << pageImage(f, i);
   QVERIFY(before[0] != before[1] && before[1] != before[2]);

   // the second page, and the fourth and fifth together
   QBitArray pages(count);
   pages.setBit(1);
   pages.setBit(3);
   pages.setBit(4);
   QByteArray del_info;
   int del_count = 3;

   QVERIFY(!f->removePages(pages, del_info, del_count));
   QCOMPARE(del_count, 3);
   QVERIFY(!del_info.isEmpty());
   delete f;

   // the file is without them, read afresh
   QList<QImage> left;
   for (int i = 0; i < count; i++)
      if (!pages.testBit(i))
         left << before[i];
   f = File::createFile(dir, "testpdf.pdf", nullptr, File::Type_pdf);
   QVERIFY(!f->load());
   QCOMPARE(f->pagecount(), count - 3);
   for (int i = 0; i < left.size(); i++)
      QVERIFY2(pageImage(f, i) == left[i], qPrintable(QString::number(i)));

   // each comes back to the place it had
   QVERIFY(!f->restorePages(pages, del_info, del_count));
   delete f;
   f = File::createFile(dir, "testpdf.pdf", nullptr, File::Type_pdf);
   QVERIFY(!f->load());
   QCOMPARE(f->pagecount(), count);
   for (int i = 0; i < count; i++)
      QVERIFY2(pageImage(f, i) == before[i], qPrintable(QString::number(i)));
   delete f;
}

void TestFile::testReorderPages()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";

   // the third page first, then the first, second, fourth and fifth
   const QVector<int> order = {2, 0, 1, 3, 4};

   for (const QString &name : {QString("100pp_from_pdf.max"),
                               QString("testpdf.pdf")})
      {
      QVERIFY(!copyFixture(name, tmp.path()).isEmpty());
      File::e_type type = File::typeFromName(name);

      File *f = File::createFile(dir, name, nullptr, type);
      QVERIFY(f->load() == nullptr);
      int count = f->pagecount();
      QVector<int> all(count);
      for (int i = 0; i < count; i++)
         all[i] = i < order.size() ? order[i] : i;

      QList<QImage> before;
      for (int i = 0; i < order.size(); i++)
         before << pageImage(f, i);
      // the pages moved differ, or the test could not tell
      QVERIFY(!before[0].isNull() && before[0] != before[2]);
      QVERIFY(before[1] != before[2]);

      // an order which leaves out a page, or names one twice, is refused
      QVector<int> twice = all;
      twice[1] = twice[0];
      QVERIFY(f->reorderPages(twice) != nullptr);
      QVERIFY(f->reorderPages(all.mid(1)) != nullptr);

      // the page shown goes with it
      f->setPagenum(2);
      QVERIFY2(f->reorderPages(all) == nullptr, qPrintable(name));
      QCOMPARE(f->pagenum(), 0);
      QCOMPARE(f->pagecount(), count);
      delete f;

      // the file has the new order, read afresh
      File *again = File::createFile(dir, name, nullptr, type);
      QVERIFY(again->load() == nullptr);
      QCOMPARE(again->pagecount(), count);
      for (int i = 0; i < order.size(); i++)
         QVERIFY2(pageImage(again, i) == before[order[i]],
                  qPrintable(QString("%1 page %2").arg(name).arg(i)));
      delete again;
      }

   // a JPEG stack is a file for each page, whose names follow the order
   const QList<QColor> colours = {Qt::red, Qt::green, Qt::blue};
   for (int i = 0; i < colours.size(); i++)
      {
      QImage img(40, 30, QImage::Format_RGB32);
      img.fill(colours[i]);
      QVERIFY(img.save(dir + QString("scan_p%1.jpg").arg(i + 1), "JPG", 100));
      }
   auto colourOf = [&](const QString &fname) {
      return QImage(dir + fname).pixelColor(20, 15);
   };
   auto similar = [](const QColor &a, const QColor &b) {
      return qAbs(a.red() - b.red()) < 30 && qAbs(a.green() - b.green()) < 30
             && qAbs(a.blue() - b.blue()) < 30;
   };

   Filejpeg jf(dir, "scan_p1.jpg", nullptr);
   QVERIFY(jf.load() == nullptr);
   QString base, ext;
   int pagenum = 0;
   for (const QString &fname : {QString("scan_p2.jpg"), QString("scan_p3.jpg")})
      {
      QVERIFY(File::decodePageNumber(fname, base, pagenum, ext));
      QVERIFY(jf.claimFileAsNewPage(fname, base, pagenum));
      }
   QCOMPARE(jf.pagecount(), 3);
   QVERIFY(jf.reorderPages({2, 0, 1}) == nullptr);
   QVERIFY(similar(colourOf("scan_p1.jpg"), Qt::blue));
   QVERIFY(similar(colourOf("scan_p2.jpg"), Qt::red));
   QVERIFY(similar(colourOf("scan_p3.jpg"), Qt::green));
   QStringList left = QDir(dir).entryList({"*.jpg"}, QDir::Files);
   left.sort();
   QCOMPARE(left, QStringList({"scan_p1.jpg", "scan_p2.jpg", "scan_p3.jpg"}));
   QVERIFY(QDir(dir).entryList({".reorder-*"}, QDir::Files | QDir::Hidden)
           .isEmpty());
}


void TestFile::testReorderTouchesTable()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QString name = "100pp_from_pdf.max";
   QString path = copyFixture(name, tmp.path());
   QVERIFY(!path.isEmpty());

   auto contents = [&]() {
      QFile file(path);

      return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
   };
   const QByteArray before = contents();

   Filemax *max = new Filemax(dir, name, nullptr);
   QVERIFY(max->load() == nullptr);
   int count = max->pagecount();
   QVector<int> swap(count);
   for (int i = 0; i < count; i++)
      swap[i] = i;
   std::swap(swap[0], swap[1]);

   // one read of the table and one write, whatever the length of the stack
   IoStats::reset();
   QVERIFY(max->reorderPages(swap) == nullptr);
   IoStats::Counts got = IoStats::forPath(path);
   QCOMPARE(got.reads, qint64(1));
   QCOMPARE(got.writes, qint64(1));
   QCOMPARE(got.writeBytes, qint64(count * 12));

   // the file changes in that table, and is the same size
   const QByteArray moved = contents();
   QCOMPARE(moved.size(), before.size());
   QVERIFY(moved != before);
   int first = 0, last = before.size() - 1;
   while (moved[first] == before[first])
      first++;
   while (moved[last] == before[last])
      last--;
   QVERIFY2(last - first < 24, qPrintable(QString::number(last - first)));

   // moving them back puts back the file as it was, read afresh or not
   QVERIFY(max->reorderPages(swap) == nullptr);
   QVERIFY(contents() == before);
   delete max;

   /* a stack with all its chunks in memory is saved as it always was,
      and has the same order */
   Filemax *loaded = new Filemax(dir, name, nullptr);
   QVERIFY(loaded->load() == nullptr);
   QImage first_page = pageImage(loaded, 0);
   QImage second_page = pageImage(loaded, 1);
   QVERIFY(loaded->ensure_all_chunks() == nullptr);
   QVERIFY(loaded->reorderPages(swap) == nullptr);
   delete loaded;

   Filemax again(dir, name, nullptr);
   QVERIFY(again.load() == nullptr);
   QVERIFY(pageImage(&again, 0) == second_page);
   QVERIFY(pageImage(&again, 1) == first_page);
   IoStats::reset();
}


void TestFile::testImageInfoOneChunk()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   const QString dir = tmp.path() + "/";
   const QString name = "100pp_from_pdf.max";
   QString path = copyFixture(name, tmp.path());
   QVERIFY(!path.isEmpty());

   struct Info {
      QSize size, trueSize, dpi;
      int bpp = 0, bytes = 0, compressed = 0;
      QDateTime when;
   };
   auto info = [](Filemax &f, int pagenum, Info &out) {
      QVERIFY(f.getImageInfo(pagenum, out.size, out.trueSize, out.bpp,
                             out.bytes, out.compressed, out.when) == nullptr);
      QVERIFY(f.getDpi(pagenum, out.dpi) == nullptr);
   };

   Filemax f(dir, name, nullptr);
   QVERIFY(f.load() == nullptr);

   // far fewer reads than the pages in the stack, each with its chunk
   IoStats::reset();
   Info quick;
   info(f, 50, quick);
   QVERIFY(!f._all_chunks_loaded);
   IoStats::Counts got = IoStats::forPath(path);
   QVERIFY2(got.reads < 20, qPrintable(IoStats::describe(got)));
   QVERIFY(quick.size.isValid());

   // and the answers are the same as with every chunk read
   QVERIFY(f.ensure_all_chunks() == nullptr);
   Info full;
   info(f, 50, full);
   QCOMPARE(quick.size, full.size);
   QCOMPARE(quick.trueSize, full.trueSize);
   QCOMPARE(quick.dpi, full.dpi);
   QCOMPARE(quick.bpp, full.bpp);
   QCOMPARE(quick.bytes, full.bytes);
   QCOMPARE(quick.compressed, full.compressed);
   QCOMPARE(quick.when, full.when);
   IoStats::reset();
}

void TestFile::testTileAtCorner()
{
   QTemporaryDir tmp;

   QVERIFY(tmp.isValid());
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   Filemax max(tmp.path() + "/", "testfile.max", nullptr);

   QVERIFY(!max.load());

   /* an image of 100 x 10 in tiles of 96 x 16, so that the second tile has
      only 4 bytes of each line in the image, and 10 lines */
   const int rows = 10, guard = 256, at = 12;
   chunk_info chunk = chunk_info();

   chunk.bits = 1;
   chunk.image_size.x = 100;
   chunk.image_size.y = rows;
   chunk.tile_size.x = 96;
   chunk.tile_size.y = 16;
   chunk.tile_line_bytes = 12;
   chunk.line_bytes = 16;

   QByteArray image(chunk.line_bytes * rows + guard, char(0xaa));
   byte *data = reinterpret_cast<byte *>(image.data());
   cpoint size;

   chunk.image = data;
   size.x = 8;
   size.y = rows;

   // any part of the file will do for what is in the tile
   const int pos = 0x100, bytes = chunk.tile_line_bytes * 20;
   QFile file(tmp.path() + "/testfile.max");

   QVERIFY(file.open(QIODevice::ReadOnly));
   QVERIFY(file.seek(pos));
   QByteArray source = file.read(bytes);
   QCOMPARE(source.size(), bytes);

   // only a compressed tile uses this
   qint64 unused = 0;
   Filemax::Open open(&max);

   QVERIFY(!open.err());
   QVERIFY(!max.decode_tile(chunk, reinterpret_cast<decode_info &>(unused),
                            0x44, pos, bytes, data + at, size));

   for (int y = 0; y < rows; y++) {
      const int line = y * chunk.line_bytes;

      // the tile before it is left alone, and this one has its part
      QCOMPARE(image.mid(line, at), QByteArray(at, char(0xaa)));
      QCOMPARE(image.mid(line + at, 4),
               source.mid(y * chunk.tile_line_bytes, 4));
   }

   // and nothing is written past the end
   QCOMPARE(image.right(guard), QByteArray(guard, char(0xaa)));
}


void TestFile::testAnnotSize()
{
   QTemporaryDir tmp;
   QString dir = tmp.path() + "/";
   QHash<int, QString> updates;
   QString text;

   QVERIFY(tmp.isValid());
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());
   updates[File::Annot_author] = "an author";
   updates[File::Annot_notes] = "a note";
   updates[File::Annot_ocr] = "some words";

   // put a size below zero in place of that of an annotation
   auto spoil = [&dir](File::e_annot type) {
      const int header = 0xac, first = 0x22, each = 8, size = 4;
      QFile file(dir + "testfile.max");
      uchar word[4];

      // the header says where the annotations are
      if (!file.open(QIODevice::ReadWrite) || !file.seek(header)
          || file.read(reinterpret_cast<char *>(word), 4) != 4)
         return false;

      const int annot = qFromLittleEndian<qint32>(word);

      qToLittleEndian<qint32>(-200, word);
      return annot > 0 && file.seek(annot + first + type * each + size)
         && file.write(reinterpret_cast<char *>(word), 4) == 4;
   };

   {
      Filemax max(dir, "testfile.max", nullptr);

      QVERIFY(!max.load());
      QVERIFY(!max.putAnnot(updates));
      QVERIFY(!max.flush());
   }

   // with no OCR annotation the others are there, and can be changed
   QVERIFY(spoil(File::Annot_ocr));
   {
      Filemax max(dir, "testfile.max", nullptr);

      QVERIFY(!max.load());
      QVERIFY(!max.getAnnot(File::Annot_ocr, text));
      QCOMPARE(text, QString());
      QVERIFY(!max.getAnnot(File::Annot_author, text));
      QCOMPARE(text, QString("an author"));

      QHash<int, QString> change;

      change[File::Annot_notes] = "another note";
      QVERIFY(!max.putAnnot(change));
      QVERIFY(!max.flush());
   }
   {
      Filemax max(dir, "testfile.max", nullptr);

      QVERIFY(!max.load());
      QVERIFY(!max.getAnnot(File::Annot_author, text));
      QCOMPARE(text, QString("an author"));
      QVERIFY(!max.getAnnot(File::Annot_notes, text));
      QCOMPARE(text, QString("another note"));
      QVERIFY(!max.getAnnot(File::Annot_ocr, text));
      QCOMPARE(text, QString());
   }

   // with another out of place they are refused, however often they are read
   QVERIFY(spoil(File::Annot_author));

   Filemax max(dir, "testfile.max", nullptr);

   QVERIFY(!max.load());
   for (int i = 0; i < 2; i++) {
      QVERIFY(max.getAnnot(File::Annot_author, text));
      QVERIFY(max.getAnnot(File::Annot_notes, text));
      QVERIFY(max.putAnnot(updates));
   }

   // the pages are still there to see
   QImage image;
   QSize image_size, true_size;
   int bpp;

   QVERIFY(max.pagecount() > 0);
   QVERIFY(!max.getImage(0, false, image, image_size, true_size, bpp, false));
   QVERIFY(!image.isNull());
}


void TestFile::testLoadAfterError()
{
   QTemporaryDir tmp;

   QVERIFY(tmp.isValid());
   QVERIFY(!copyFixture("testfile.max", tmp.path()).isEmpty());

   const QString dir = tmp.path() + "/";
   Filemax plain(dir, "testfile.max", nullptr);

   QVERIFY(!plain.load());
   QVERIFY(plain.pagecount() > 0);

   Filemax max(dir, "testfile.max", nullptr);

   max.setErr(err_make(ERRFN, ERR_file_not_loaded_yet1, "testfile.max"));
   QVERIFY(!max.load());
   QCOMPARE(max.pagecount(), plain.pagecount());
}
