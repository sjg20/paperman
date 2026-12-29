#include <QtTest/QtTest>
#include <QScopeGuard>
#include <QSettings>

#include "../stackname.h"
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QMessageBox>
#include <QAbstractButton>

#include <sane/saneopts.h>

#ifdef Q_OS_LINUX
#include <dlfcn.h>
#endif

#include "activitylog.h"
#include "desktopmodel.h"
#include "fakescanner.h"
#include "desktopview.h"
#include "desktopwidget.h"
#include "filemax.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "pagewidget.h"
#include "paperstack.h"
#include "pdfio.h"   // for Poppler, for Qt 5 or 6
#include "remotebackend.h"
#include "scanformat.h"
#include "pscan.h"
#include "qscanner.h"
#include "devicesettings.h"
#include "xmlconfig.h"
#include "scannerchooser.h"
#include "utils.h"

#include <functional>
#include <thread>

#include "fakescan/fakescan.h"
#include "remoteharness.h"
#include "scansettings.h"
#include "test_fakescan.h"

namespace {

/** the back door, looked up in the copy of the library libsane loads */
struct Backdoor
   {
   void (*reset) (void);
   int (*loadSheet) (const struct fakescan_sheet *);
   int (*sheetsLeft) (void);
   void (*setBacking) (unsigned int);
   int (*addFault) (const struct fakescan_fault *);
   void (*clear) (void);
   void (*setSideTime) (int);
   int (*press) (const char *);
   void (*missButtons) (int);
   void (*refuse) (int);
   const char *(*log) (void);
   int (*count) (const char *);
   int (*stall) (const char *, int, int);
   void (*listing) (int, int);
   void (*power) (int);
   };

Backdoor backdoor;
bool ready;

/* the scanner reads each sheet when it goes in the hopper, so this lasts
   as long as the tests do */
QTemporaryDir *sheet_dir;
int sheet_count;

}


bool Fakescan::setup (void)
{
#ifdef Q_OS_LINUX
   // a real scanner is wanted instead, so leave libsane as it is
   if (qEnvironmentVariableIsSet ("PAPERMAN_TEST_DEVICE"))
      return false;

   QString dir = fakescanLibDir ();
   QString lib = dir + "/" FAKESCAN_LIB;

   /* Give libsane a configuration of its own which lists only the fake
      scanner. It then loads no other back end, so a test cannot reach a
      real scanner, nor wait while the others look for theirs */
   sheet_dir = new QTemporaryDir;
   if (!sheet_dir->isValid ())
      return false;

   QString err = fakescanOffer (dir, QString (), QString ());

   if (!err.isEmpty ())
      {
      qWarning () << "Cannot offer the fake scanner:" << err;
      return false;
      }

   /* Opening the file the dll back end will open gives the same copy of
      it, so the back door leads to the scanner a test has open. Holding
      it open also keeps the paper in the hopper when sane_exit() lets
      go of the back end, as a real scanner would */
   void *handle = dlopen (qPrintable (lib), RTLD_NOW);

   if (!handle)
      {
      qWarning () << "Cannot open the fake scanner:" << dlerror ();
      return false;
      }
   backdoor.reset = (void (*) (void))dlsym (handle, "fakescan_reset");
   backdoor.loadSheet = (int (*) (const struct fakescan_sheet *))
      dlsym (handle, "fakescan_load_sheet");
   backdoor.sheetsLeft = (int (*) (void))dlsym (handle, "fakescan_sheets_left");
   backdoor.setBacking = (void (*) (unsigned int))
      dlsym (handle, "fakescan_set_backing");
   backdoor.addFault = (int (*) (const struct fakescan_fault *))
      dlsym (handle, "fakescan_add_fault");
   backdoor.clear = (void (*) (void))dlsym (handle, "fakescan_clear");
   backdoor.setSideTime = (void (*) (int))
      dlsym (handle, "fakescan_set_side_time");
   backdoor.press = (int (*) (const char *))dlsym (handle, "fakescan_press");
   backdoor.missButtons = (void (*) (int))
      dlsym (handle, "fakescan_miss_buttons");
   backdoor.refuse = (void (*) (int))dlsym (handle, "fakescan_refuse");
   backdoor.log = (const char *(*) (void))dlsym (handle, "fakescan_log");
   backdoor.count = (int (*) (const char *))dlsym (handle, "fakescan_count");
   backdoor.stall = (int (*) (const char *, int, int))
      dlsym (handle, "fakescan_stall");
   backdoor.listing = (void (*) (int, int))dlsym (handle, "fakescan_listing");
   backdoor.power = (void (*) (int))dlsym (handle, "fakescan_power");
   ready = backdoor.reset && backdoor.loadSheet && backdoor.sheetsLeft
         && backdoor.setBacking && backdoor.addFault && backdoor.clear
         && backdoor.setSideTime && backdoor.press && backdoor.missButtons
         && backdoor.refuse
         && backdoor.log
         && backdoor.count && backdoor.stall && backdoor.listing
         && backdoor.power;

   return ready;
#else
   return false;
#endif
}


bool Fakescan::available (void)
{
   return ready;
}


void Fakescan::reset (void)
{
   backdoor.reset ();
}


bool Fakescan::loadSheet (const QImage &front, const QImage &back, int dpi,
                          double skew)
{
   QByteArray path [2];
   const QImage *side [2] = { &front, &back };
   struct fakescan_sheet sheet = {};

   // there is nowhere to put the sheet until setup() has made it
   if (!sheet_dir)
      return false;

   // the scanner reads each side from a file, as a person would feed it
   for (int i = 0; i < 2; i++)
      if (!side [i]->isNull ())
         {
         QString fname = QString ("%1/sheet%2-%3.png").arg (sheet_dir->path ())
                         .arg (sheet_count).arg (i);

         if (!side [i]->save (fname, "PNG"))
            return false;
         path [i] = fname.toUtf8 ();
         }
   sheet_count++;

   sheet.front = path [0].isEmpty () ? nullptr : path [0].constData ();
   sheet.back = path [1].isEmpty () ? nullptr : path [1].constData ();
   sheet.dpi = dpi;
   sheet.skew = skew;

   return !backdoor.loadSheet (&sheet);
}


int Fakescan::sheetsLeft (void)
{
   return backdoor.sheetsLeft ();
}


void Fakescan::setBacking (QRgb rgb)
{
   backdoor.setBacking (rgb & 0xffffff);
}


void Fakescan::addFault (enum fakescan_fault_kind kind, int sheet, int line,
                         int arg, int side)
{
   struct fakescan_fault fault = { kind, sheet, side, line, arg };

   QCOMPARE (backdoor.addFault (&fault), 0);
}


void Fakescan::clear (void)
{
   backdoor.clear ();
}


void Fakescan::setSideTime (int ms)
{
   backdoor.setSideTime (ms);
}


void Fakescan::press (const char *name)
{
   QCOMPARE (backdoor.press (name), 0);
}


void Fakescan::refuse (bool refuse)
   {
   backdoor.refuse (refuse);
   }


void Fakescan::missButtons (int count)
{
   backdoor.missButtons (count);
}


QStringList Fakescan::log (void)
{
   return QString::fromUtf8 (backdoor.log ()).split ('\n');
}


void Fakescan::stall (const char *call, int ms, bool deaf)
{
   QCOMPARE (backdoor.stall (call, ms, deaf ? FAKESCAN_STALL_DEAF : 0), 0);
}


void Fakescan::listing (int ms, bool listed)
{
   backdoor.listing (ms, listed);
}


void Fakescan::power (bool on)
{
   backdoor.power (on);
}


int Fakescan::count (const char *call)
{
   return backdoor.count (call);
}


/* a sheet of US letter at 10dpi, one colour all over */
static QImage plainSheet (QRgb colour)
{
   QImage image (85, 110, QImage::Format_RGB32);

   image.fill (colour);
   return image;
}


/* Open the fake scanner as paperman does, and set it up for a test.
   Anything which goes wrong fails the test */
static void openScanner (QScanner &scanner, const char *source,
                         const char *mode, int dpi)
{
   QVERIFY (scanner.initScanner ());
   QVERIFY (scanner.getDeviceList (false));
   scanner.setDeviceName (FAKESCAN_DEVICE);
   QVERIFY (scanner.openDevice ());

   QByteArray src (source), mod (mode);
   SANE_Word res = dpi;

   QCOMPARE (scanner.setOption (scanner.findOption (SANE_NAME_SCAN_SOURCE),
                                src.data ()), SANE_STATUS_GOOD);
   QCOMPARE (scanner.setOption (scanner.findOption (SANE_NAME_SCAN_MODE),
                                mod.data ()), SANE_STATUS_GOOD);
   QCOMPARE (scanner.setOption (scanner.findOption
                                (SANE_NAME_SCAN_RESOLUTION), &res),
             SANE_STATUS_GOOD);
}


static void setBool (QScanner &scanner, const char *name, bool on)
{
   SANE_Word word = on;

   QCOMPARE (scanner.setOption (scanner.findOption (name), &word),
             SANE_STATUS_GOOD);
}


static void setString (QScanner &scanner, const char *name, const char *val)
{
   QByteArray str (val);

   QCOMPARE (scanner.setOption (scanner.findOption (name), str.data ()),
             SANE_STATUS_GOOD);
}


/* the size of picture a JPEG says it holds, from its start of frame */
static QSize jpegSize (const QByteArray &jpeg)
{
   const uchar *data = (const uchar *)jpeg.constData ();

   for (int pos = 2; pos + 9 <= jpeg.size () && data [pos] == 0xff;
        pos += 2 + (data [pos + 2] << 8 | data [pos + 3]))
      if (data [pos + 1] >= 0xc0 && data [pos + 1] <= 0xc3)
         return QSize (data [pos + 7] << 8 | data [pos + 8],
                       data [pos + 5] << 8 | data [pos + 6]);

   return QSize ();
}


/* How many restart markers a JPEG holds. The fake scanner puts one at
   the end of each row of blocks, as a real one does, so this says how
   many rows of blocks it sent whatever height it promised */
static int restartCount (const QByteArray &jpeg)
{
   int count = 0;

   for (int i = 0; i + 1 < jpeg.size (); i++)
      if ((uchar)jpeg [i] == 0xff && ((uchar)jpeg [i + 1] & 0xf8) == 0xd0)
         count++;

   return count;
}


/* Start a frame and read all of it, as a front end does

   \returns what sane_start() said if it failed, else what the reading
            ended with other than the end of the frame */
static SANE_Status readFrame (QScanner &scanner, SANE_Parameters &params,
                              QByteArray &data)
{
   SANE_Byte buf [65536];
   SANE_Int len;
   SANE_Status status = scanner.start ();

   data.clear ();
   if (status != SANE_STATUS_GOOD)
      return status;
   scanner.getParameters (&params);
   while ((status = scanner.read (buf, sizeof (buf), &len))
          == SANE_STATUS_GOOD)
      data.append ((const char *)buf, len);

   return status == SANE_STATUS_EOF ? SANE_STATUS_GOOD : status;
}


void TestFakescan::init ()
{
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is not built here, or a real one is "
             "being tested");
   Fakescan::reset ();

   /* a person has half a minute to clear a jam; a test has a second and
      a half */
   Paperscan::setTimeScale (0.05);
}


void TestFakescan::cleanup ()
{
   Paperscan::setTimeScale (1);
}


void TestFakescan::testDevice ()
{
   QScanner scanner;

   QVERIFY (scanner.initScanner ());
   QVERIFY (scanner.getDeviceList (false));

   // the only scanner libsane knows about
   QStringList names;

   for (int i = 0; i < scanner.deviceCount (); i++)
      names << scanner.name (i);
   QCOMPARE (names, QStringList () << FAKESCAN_DEVICE);

   scanner.setDeviceName (FAKESCAN_DEVICE);
   QVERIFY (scanner.openDevice ());

   // what paperman looks for by name
   for (const char *name : { SANE_NAME_SCAN_SOURCE, SANE_NAME_SCAN_MODE,
                             SANE_NAME_SCAN_RESOLUTION, SANE_NAME_SCAN_TL_X,
                             SANE_NAME_SCAN_TL_Y, SANE_NAME_SCAN_BR_X,
                             SANE_NAME_SCAN_BR_Y, SANE_NAME_PAGE_WIDTH,
                             SANE_NAME_PAGE_HEIGHT })
      QVERIFY2 (scanner.findOption (name) != -1, name);
}


/* The front of each sheet and then its back, each in a frame of its own,
   and once the hopper is empty the scanner says so */
void TestFakescan::testDuplex ()
{
   const QRgb colour [] = { qRgb (0xff, 0, 0), qRgb (0, 0xff, 0),
                            qRgb (0, 0, 0xff), qRgb (0xff, 0xff, 0) };

   QVERIFY (Fakescan::loadSheet (plainSheet (colour [0]),
                                 plainSheet (colour [1]), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (colour [2]),
                                 plainSheet (colour [3]), 10));
   QCOMPARE (Fakescan::sheetsLeft (), 2);

   QScanner scanner;

   openScanner (scanner, "ADF Duplex", SANE_VALUE_SCAN_MODE_COLOR, 50);
   if (QTest::currentTestFailed ())
      return;

   for (int side = 0; side < 4; side++)
      {
      SANE_Parameters params;
      QByteArray data;

      QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);

      // US letter at 50dpi, which the sheet fills
      QCOMPARE (params.format, SANE_FRAME_RGB);
      QCOMPARE (params.pixels_per_line, 425);
      QCOMPARE (params.lines, 550);
      QCOMPARE (data.size (), params.bytes_per_line * params.lines);

      const uchar *mid = (const uchar *)data.constData ()
         + params.lines / 2 * params.bytes_per_line
         + params.pixels_per_line / 2 * 3;

      QCOMPARE (qRgb (mid [0], mid [1], mid [2]), colour [side]);
      }

   SANE_Parameters params;
   QByteArray data;

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_NO_DOCS);
   QCOMPARE (Fakescan::sheetsLeft (), 0);
}


/* The feeder centres a sheet, and the window reaches past it to either
   side and past its foot, where the scanner sees its own backing */
void TestFakescan::testSheetOnBacking ()
{
   QImage narrow (40, 80, QImage::Format_RGB32);   // 100 x 200mm, roughly

   narrow.fill (Qt::white);
   Fakescan::setBacking (qRgb (0, 0, 0));
   QVERIFY (Fakescan::loadSheet (narrow, QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (params.format, SANE_FRAME_GRAY);
   QCOMPARE (params.depth, 8);

   auto at = [&] (int x, int y)
      {
      return (uchar)data [y * params.bytes_per_line + x];
      };
   int mid = params.pixels_per_line / 2;

   // the sheet is 200 of the window's 425 pixels across, in the middle
   QCOMPARE (at (mid, 100), 0xff);
   QCOMPARE (at (mid - 90, 100), 0xff);
   QCOMPARE (at (mid + 90, 100), 0xff);
   QCOMPARE (at (mid - 110, 100), 0);
   QCOMPARE (at (mid + 110, 100), 0);

   // and 400 of its 550 lines down
   QCOMPARE (at (mid, 390), 0xff);
   QCOMPARE (at (mid, 410), 0);
}


namespace {

/** a scan the whole way through paperman, and what it made */
struct ScanRun
   {
   /** scanner options to set first, by name, as --set does */
   QMap<QString, QString> options;

   /** if set, called every few milliseconds while the scan goes on, until
       it returns true: this is the person at the scanner */
   std::function<bool (Mainwidget *)> during;

   /** if set, called before the scan to change paperman's own settings,
       which are put back afterwards */
   std::function<void ()> configure;

   QString stack;             //!< the stack's file name, if one was made
   /** if set, called once the scan is over, before what it made is
       looked at: this is the person at the window */
   std::function<void (Desktopwidget *)> after;

   QString dir;               //!< the folder scanned into, while it lasts
   QStringList files;         //!< the files the folder then holds

   QList<QImage> pages;       //!< the pages of the stack, if one was made
   QStringList titles;        //!< and their titles
   QList<QSize> dpis;         //!< and the resolution each was stored at
   QList<bool> blank;         //!< which of them paperman found blank
   QStringList messages;      //!< what the status bar was given meanwhile
   QList<Activity> activity;  //!< what the record of activity then holds
   };

}


/* Scan what is in the hopper into a new stack, the whole way through
   paperman as the user would */
static void scanStack (ScanRun &run)
{
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   QVERIFY (!desktop->addDir (repo.path ()));
   QString path = repo.path ();
   if (path.endsWith ("/"))
      path.chop (1);
   QModelIndex repo_ind = desktop->getDirIndex (path + "/");
   QVERIFY (repo_ind.isValid ());

   Mainwidget *main = Mainwidget::singleton ();
   QVERIFY (main);

   Scansettings settings (0, FAKESCAN_DEVICE);

   if (run.configure)
      run.configure ();
   QVERIFY (main->ensureScanner ());
   main->setScanOptions (run.options);

   QObject::connect (desktop->getModel (), &Desktopmodel::newScannedPage,
                     [&run] (const QString &, bool blank)
      {
      run.blank << blank;
      });
   QObject::connect (desktop, &Desktopwidget::newContents,
                     [&run] (const QString &message)
      {
      run.messages << message;
      });

   QTimer person;

   if (run.during)
      {
      person.setInterval (5);
      QObject::connect (&person, &QTimer::timeout, [&] ()
         {
         if (run.during (main))
            person.stop ();
         });
      person.start ();
      }
   main->scanInto (repo_ind);
   person.stop ();
   run.dir = path;
   if (run.after)
      run.after (desktop);

   // the scanner is only ever driven from one thread at a time
   QVERIFY2 (!Fakescan::log ().join (" ").contains ("concurrent"),
             qPrintable (Fakescan::log ().join ("\n")));

   run.files = QDir (path).entryList (QDir::Files);
   if (run.after)
      return;

   QStringList stacks = QDir (path).entryList (QStringList () << "*.max",
                                               QDir::Files);
   run.pages.clear ();
   run.titles.clear ();
   run.dpis.clear ();
   QVERIFY (stacks.size () <= 1);
   QVERIFY (!ActivityLog (path).read (run.activity));
   run.stack = stacks.isEmpty () ? QString () : stacks [0];
   if (stacks.isEmpty ())
      return;
   Filemax max (path + "/", stacks [0], nullptr);
   QVERIFY (!max.load ());

   for (int pagenum = 0; pagenum < max.pagecount (); pagenum++)
      {
      QImage image;
      QSize size, true_size;
      int bpp;
      QString title;

      QVERIFY (!max.getImage (pagenum, false, image, size, true_size, bpp,
                              false));
      QVERIFY (!max.getPageTitle (pagenum, title));

      QSize dpi;

      QVERIFY (!max.getDpi (pagenum, dpi));
      run.pages << image;
      run.titles << title;
      run.dpis << dpi;
      }
}


/* the same, for the tests which need only the pages

   \param options   scanner options to set first, by name, as --set does
   \param pages     set to the pages of the stack, which is none if the scan
                    made no stack
   \param during    see ScanRun
   \param titles    if not null, set to the titles of the pages */
static void scanStack (const QMap<QString, QString> &options,
                       QList<QImage> &pages,
                       std::function<bool (Mainwidget *)> during = nullptr,
                       QStringList *titles = nullptr)
{
   ScanRun run;

   run.options = options;
   run.during = during;
   scanStack (run);
   pages = run.pages;
   if (titles)
      *titles = run.titles;
}


/* The whole way through: sheets in the hopper become pages of a stack,
   each where it belongs */
void TestFakescan::testScanShowsNoError ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   ScanRun run;

   scanStack (run);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (run.pages.size (), 2);

   /* the new stack is shown before its first page comes, which is not
      to be reported as a page out of range */
   for (const QString &message : run.messages)
      QVERIFY2 (!message.contains ("out of range"), qPrintable (message));
}


/* A scan which the scan panel gives no name takes one from the pattern
   chosen in the options */
void TestFakescan::testScanNamePattern ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   QString old = QSettings ().value ("files/stackName").toString ();
   auto restore = qScopeGuard ([old] { StackName::setPattern (old); });
   ScanRun run;

   run.configure = [] { StackName::setPattern ("'Scan' yyyy-MM-dd"); };
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (run.pages.size (), 1);
   QCOMPARE (run.stack,
             "Scan " + QDate::currentDate ().toString ("yyyy-MM-dd") + ".max");
}


void TestFakescan::testScanIntoStack ()
{
   // a black band across the top of one sheet and the foot of the other
   QImage top = plainSheet (qRgb (0xff, 0xff, 0xff));
   QImage foot = top.copy ();

   for (int y = 0; y < 20; y++)
      for (int x = 0; x < top.width (); x++)
         {
         top.setPixel (x, 10 + y, qRgb (0, 0, 0));
         foot.setPixel (x, foot.height () - 30 + y, qRgb (0, 0, 0));
         }
   QVERIFY (Fakescan::loadSheet (top, QImage (), 10));
   QVERIFY (Fakescan::loadSheet (foot, QImage (), 10));

   QList<QImage> pages;

   scanStack (QMap<QString, QString> (), pages);
   if (QTest::currentTestFailed ())
      return;

   // every sheet went through, and made a page each
   QCOMPARE (Fakescan::sheetsLeft (), 0);
   QCOMPARE (pages.size (), 2);

   // with the band in the half of each page it was put in
   for (int pagenum = 0; pagenum < 2; pagenum++)
      {
      QImage image = pages [pagenum].convertToFormat
         (QImage::Format_Grayscale8);

      int dark [2] = { 0, 0 };

      for (int y = 0; y < image.height (); y++)
         {
         const uchar *line = image.constScanLine (y);

         for (int x = 0; x < image.width (); x++)
            if (line [x] < 0x80)
               dark [y >= image.height () / 2]++;
         }
      QVERIFY2 (dark [pagenum] > 10 * dark [!pagenum],
                qPrintable (QString ("page %1 has %2 dark pixels in its top "
                                     "half and %3 in its foot")
                            .arg (pagenum + 1).arg (dark [0])
                            .arg (dark [1])));
      }
}


/* A scan is put in the repository's record of activity: the stack, and
   under it each of its pages */
void TestFakescan::testScanRecorded ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xe0, 0xe0, 0xe0)),
                                 QImage (), 10));

   ScanRun run;

   scanStack (run);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (run.pages.size (), 2);

   QCOMPARE (int (run.activity.size ()), 3);

   const Activity &scan = run.activity [0];

   QCOMPARE (scan.action, Activity::A_scan);
   QCOMPARE (scan.who, Activity::W_user);
   QCOMPARE (scan.count, 2);
   QVERIFY2 (scan.path.endsWith (".max") && !scan.path.contains ('/'),
             qPrintable (scan.path));
   QVERIFY (scan.describe ().contains ("(2 pages)"));
   for (int pagenum = 0; pagenum < 2; pagenum++)
      {
      const Activity &page = run.activity [1 + pagenum];

      QCOMPARE (page.action, Activity::A_scan_page);
      QCOMPARE (page.group, scan.id);
      QCOMPARE (page.path, scan.path);
      QCOMPARE (page.page, pagenum);
      QCOMPARE (page.note, run.titles [pagenum]);
      }
}


/* Scan two sheets with the fake scanner into a folder two levels down on a
   server, as the scan dialog does, holding back each of the server's
   replies by @delayMs while it scans.  Check that the stack lands there
   with a page for each sheet, without the window waiting for the server,
   and set @requests to what the scan asked of the server and @stackSize to
   the size of the stack */
static void scanIntoServer (int delayMs,
                            QList<ServerThread::Exchange> &requests,
                            qint64 &stackSize, QString *scannedName = nullptr)
{
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026"));

   // with some stacks there already, for the scan to go after
   const QStringList there = {"one.max", "two.max", "three.max"};

   for (const QString &name : there)
      QVERIFY (QFile::copy (Test::testSrc + "/testfile.max",
                            repo.path () + "/bills/2026/" + name));

   ServerThread server (repo.path (), 9879);
   QVERIFY (server.begin ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   bool attached = false;
   QString error;

   desktop->addRemoteServer (server.url (), [&] (const QString &err) {
      error = err;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (error, QString ());

   // the folder, once the folders above it have been listed
   QString folder = server.url ().toString () + "/"
                    + QFileInfo (repo.path ()).fileName () + "/bills/2026";
   QModelIndex ind;

   QTRY_VERIFY ((ind = desktop->getDirIndex (folder)).isValid ());

   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   Mainwidget *main = Mainwidget::singleton ();
   Scansettings settings (0, FAKESCAN_DEVICE);

   QVERIFY (main->ensureScanner ());

   // count only what the scan asks for, once all before it is done
   QTRY_COMPARE (server.openExchanges (), 0);
   server.takeExchanges ();
   server.setDelay (delayMs);

   AsyncCheck check;

   /* the scanner is driven here, on the main thread, as headless; only
      a wait for the server is a fault */
   check.allowStall ();
   main->scanInto (ind);
   QCOMPARE (Fakescan::sheetsLeft (), 0);

   // the stack goes up to the server, with a page for each sheet
   QString dir = repo.path () + "/bills/2026/";
   QStringList stacks;

   QTRY_VERIFY_WITH_TIMEOUT ((stacks = QDir (dir).entryList (
                                 QStringList () << "*.max", QDir::Files))
                             .size () > there.size (), 10000);
   for (const QString &name : there)
      stacks.removeAll (name);
   QCOMPARE (stacks.size (), 1);
   QVERIFY2 (check.ok (), qPrintable (check.report ()));

   /* the scan goes after the stacks there, though it began before the
      folder's listing came, as it does from a slow server */
   Desktopmodel *model = desktop->getModel ();
   QModelIndex desk = desktop->getView ()->rootIndex ();

   desktop->getModelconv ()->indexToSource (desktop->getView ()->model (),
                                            desk);
   QTRY_VERIFY (model->index (there [0], desk).isValid ());

   auto placed = [&] (const QString &name) {
      return model->data (model->index (name, desk),
                          Desktopmodel::Role_position).toPoint ();
   };
   QPoint scanned = placed (stacks [0]);

   for (const QString &name : there)
      {
      QPoint other = placed (name);

      QVERIFY2 (scanned.y () > other.y ()
                || (scanned.y () == other.y () && scanned.x () > other.x ()),
                qPrintable (QString ("the scan at %1,%2 is not after %3 at "
                                     "%4,%5")
                            .arg (scanned.x ()).arg (scanned.y ()).arg (name)
                            .arg (other.x ()).arg (other.y ())));
      }

   Filemax max (dir, stacks [0], nullptr);

   QVERIFY (!max.load ());
   QCOMPARE (max.pagecount (), 2);
   stackSize = QFileInfo (dir + stacks [0]).size ();
   if (scannedName)
      *scannedName = stacks [0];

   /* all that the scan asked for, once the stack is up: the event stream
      for the folder stays open, so is not counted */
   requests.clear ();
   auto uploaded = [&requests] () {
      for (const ServerThread::Exchange &ex : requests)
         if (ex.request.contains ("/upload"))
            return true;
      return false;
   };

   QTRY_VERIFY_WITH_TIMEOUT ((requests << server.takeExchanges (),
                              uploaded ()), 10000);
   QTest::qWait (delayMs * 2 + 200);
   requests << server.takeExchanges ();
}


void TestFakescan::testScanIntoServer ()
{
   QList<ServerThread::Exchange> requests;
   qint64 stackSize = 0;
   QString scanned;

   scanIntoServer (0, requests, stackSize, &scanned);
   if (QTest::currentTestFailed ())
      return;

   /* opening the folder lists it, fetches its layout and a thumbnail of
      each of the three stacks there, and the stack goes up once, with
      little more than its own bytes; nothing is asked for the stack being
      scanned, which is not on the server yet */
   QStringList lines;
   qint64 sent = 0, received = 0;
   int thumbnails = 0;

   for (const ServerThread::Exchange &ex : requests)
      {
      lines << ex.request.section ('?', 0, 0);
      if (ex.request.contains ("/thumbnail"))
         {
         thumbnails++;
         QVERIFY2 (!ex.request.contains (scanned), qPrintable (ex.request));
         continue;
         }
      sent += ex.sent;
      received += ex.received;
      }
   QVERIFY2 (requests.size () <= 3 + 3, qPrintable (lines.join (", ")));
   QCOMPARE (thumbnails, 3);
   QCOMPARE (lines.filter ("/upload").size (), 1);
   QVERIFY2 (sent < stackSize + 1500,
             qPrintable (QString ("sent %1 for a stack of %2")
                         .arg (sent).arg (stackSize)));
   QVERIFY2 (received < 1500, qPrintable (QString ("received %1")
                                          .arg (received)));
}


void TestFakescan::testScanIntoSlowServer ()
{
   // each reply comes 300ms late, as from a server far away
   QList<ServerThread::Exchange> requests;
   qint64 stackSize = 0;

   scanIntoServer (300, requests, stackSize);
}


void TestFakescan::testScanNameTaken_data ()
{
   QTest::addColumn<int> ("delayMs");
   QTest::addColumn<bool> ("listedFirst");

   // the scan begins before the folder's listing comes
   QTest::newRow ("before the listing") << 300 << false;
   QTest::newRow ("after the listing") << 0 << true;
}


/* A scan into a folder on a server with a stack named as the scan would be
   is a stack of its own, with a name of its own, and the stack there stays
   on the desk */
void TestFakescan::testScanNameTaken ()
{
   QFETCH (int, delayMs);
   QFETCH (bool, listedFirst);
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026"));

   // a scan is named for the day, when the scanner is not told otherwise
   QString dir = repo.path () + "/bills/2026/";
   QString taken = StackName::make () + ".max";

   QVERIFY (QFile::copy (Test::testSrc + "/testfile.max", dir + taken));

   ServerThread server (repo.path (), 9879);
   QVERIFY (server.begin ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   bool attached = false;
   QString error;

   desktop->addRemoteServer (server.url (), [&] (const QString &err) {
      error = err;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (error, QString ());

   QString folder = server.url ().toString () + "/"
                    + QFileInfo (repo.path ()).fileName () + "/bills/2026";
   QModelIndex ind;

   QTRY_VERIFY ((ind = desktop->getDirIndex (folder)).isValid ());

   Desktopmodel *model = desktop->getModel ();
   auto deskIndex = [&] () {
      QModelIndex desk = desktop->getView ()->rootIndex ();

      desktop->getModelconv ()->indexToSource (desktop->getView ()->model (),
                                               desk);
      return desk;
   };

   if (listedFirst)
      {
      desktop->selectDir (ind);
      QTRY_VERIFY (model->index (taken, deskIndex ()).isValid ());
      }

   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   Mainwidget *main = Mainwidget::singleton ();
   Scansettings settings (0, FAKESCAN_DEVICE);

   QVERIFY (main->ensureScanner ());

   // the event stream of a folder shown stays open
   QTRY_COMPARE (server.openExchanges (), listedFirst ? 1 : 0);
   server.takeExchanges ();
   server.setDelay (delayMs);
   main->scanInto (ind);

   // the scan goes up beside the stack there, under a name of its own
   QStringList stacks;

   QTRY_VERIFY_WITH_TIMEOUT ((stacks = QDir (dir).entryList (
                                 QStringList () << "*.max", QDir::Files))
                             .size () == 2, 10000);
   stacks.removeAll (taken);
   QCOMPARE (stacks.size (), 1);

   /* with the folder listed, it is sent up under its own name, rather
      than the server having to find it one: until then its copy here was
      where the stack there is kept, which the scan wrote over.  A scan
      which is done before the listing comes could not know */
   QStringList uploads;
   auto uploaded = [&] () {
      for (const ServerThread::Exchange &ex : server.takeExchanges ())
         if (ex.request.contains ("/upload"))
            uploads << ex.request;
      return !uploads.isEmpty ();
   };

   QTRY_VERIFY (uploaded ());
   QCOMPARE (uploads.size (), 1);
   if (listedFirst)
      QVERIFY2 (!uploads [0].contains (taken), qPrintable (uploads [0]));

   // both are on the desk, the scan with the name it has on the server
   QModelIndex desk = deskIndex ();

   QTRY_VERIFY (model->index (stacks [0], desk).isValid ());
   QVERIFY2 (model->index (taken, desk).isValid (), qPrintable (taken));

   // and the stack there was not overwritten by the scan
   Filemax max (dir, taken, nullptr);

   QVERIFY (!max.load ());
   QCOMPARE (max.pagecount (), 5);
}


/* The pscan dialogue showing, if any */
static Pscan *shownPscan ()
{
   for (QWidget *w : QApplication::topLevelWidgets ())
      if (auto *p = qobject_cast<Pscan *> (w))
         if (p->isVisible ())
            return p;
   return nullptr;
}


/* Quit Paperman, with its window @me, as someone at the screen does: by
   File > Exit if @exit, else by closing the window, while Paperman runs */
static void quitPaperman (Mainwindow &me, bool exit)
{
   QAction *exitAction = me.findChild<QAction *> ("actionExit");

   QVERIFY (exitAction);
   if (exit)
      QTimer::singleShot (0, exitAction, &QAction::trigger);
   else
      QTimer::singleShot (0, &me, [&me] () {
         me.close ();

         /* Qt 5 can keep running with the dialogue still showing; Paperman
            is gone by then, so end it as the window manager would */
         QCoreApplication::quit ();
      });
   qApp->exec ();
}


/* The pscan dialogue opens again as Paperman starts, if it was open when
   it closed */
void TestFakescan::testReopenPscan ()
{
   // a window is shown, as for someone at the screen
   bool headless = utilHeadless ();
   auto restore = qScopeGuard ([headless] { utilSetHeadless (headless); });

   utilSetHeadless (false);
   {
      Mainwindow me;
      Scansettings settings (0, FAKESCAN_DEVICE);

      me.show ();
      Mainwidget::singleton ()->pscan ();
      QVERIFY (shownPscan ());

      /* quitting has Qt close each window, the dialogue before the main
         window, which saves its settings again as it closes */
      quitPaperman (me, true);
   }
   QVERIFY (!shownPscan ());

   // it opens again each time, however Paperman is quit
   for (bool exit : {true, false})
      {
      Mainwindow me;
      Scansettings settings (0, FAKESCAN_DEVICE);

      me.show ();
      Mainwidget::singleton ()->reopenPscan ();
      QVERIFY (shownPscan ());
      quitPaperman (me, exit);
      }

   {
      Mainwindow me;
      Scansettings settings (0, FAKESCAN_DEVICE);

      me.show ();
      Mainwidget::singleton ()->reopenPscan ();
      QVERIFY (shownPscan ());

      // closed before Paperman is, it stays closed
      shownPscan ()->hide ();
      quitPaperman (me, true);
   }

   {
      Mainwindow me;
      Scansettings settings (0, FAKESCAN_DEVICE);

      me.show ();
      Mainwidget::singleton ()->reopenPscan ();
      QVERIFY (!shownPscan ());
      Mainwidget::singleton ()->pscan ();
      quitPaperman (me, true);
   }

   /* a scanner which cannot be opened yet, as one just let go by the
      Paperman before, is tried again until it can */
   Mainwindow me;
   Scansettings settings (0, FAKESCAN_DEVICE);

   me.show ();
   xmlConfig->setStringValue ("LAST_DEVICE", "nosuch:scanner");
   Mainwidget::singleton ()->reopenPscan ();
   QVERIFY (!shownPscan ());
   xmlConfig->setStringValue ("LAST_DEVICE", FAKESCAN_DEVICE);
   QTRY_VERIFY_WITH_TIMEOUT (shownPscan (),
                             2 * Mainwidget::kReopenRetryMs);
}


void TestFakescan::testFindFolderKeys ()
{
   Mainwindow me;
   Scansettings settings (0, FAKESCAN_DEVICE);

   me.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&me));
   Mainwidget::singleton ()->pscan ();
   Pscan *pscan = shownPscan ();

   QVERIFY (pscan);

   /* F4 reaches the panel's folder box, from the main window too, as
      Go to folder gives up that key, which neither would have if both
      did */
   Desktopview *view = me.getDesktop ()->getView ();

   me.activateWindow ();
   QVERIFY (QTest::qWaitForWindowActive (&me));
   view->setFocus ();
   QTRY_VERIFY (view->hasFocus ());
   QTest::keyClick (view, Qt::Key_F4);
   QTRY_VERIFY (pscan->folderName->hasFocus ());

   /* Ctrl-F opens Go to folder, as it does with the panel closed; close
      the dialogue as soon as it comes up */
   QSignalSpy went (me.actionGotoFolder, &QAction::triggered);
   bool closed = false;
   QTimer closer;

   connect (&closer, &QTimer::timeout, [&] () {
      QWidget *diag = QApplication::activeModalWidget ();

      if (!diag)
         return;
      closer.stop ();
      closed = true;
      diag->close ();
   });
   closer.start (50);
   me.activateWindow ();
   QVERIFY (QTest::qWaitForWindowActive (&me));
   view->setFocus ();
   QTRY_VERIFY (view->hasFocus ());
   QTest::keyClick (view, Qt::Key_F, Qt::ControlModifier);
   QTRY_VERIFY (closed);
   closer.stop ();
   QCOMPARE (went.count (), 1);
   QVERIFY (!me.actionGotoFolder->shortcuts ().contains (
               QKeySequence (Qt::Key_F4)));

   // both go to a folder once the panel is closed
   pscan->close ();
   QVERIFY (me.actionGotoFolder->shortcuts ().contains (
               QKeySequence (Qt::Key_F4)));
   QVERIFY (me.actionGotoFolder->shortcuts ().contains (
               QKeySequence (Qt::CTRL | Qt::Key_F)));
}


/* The arrow keys move from the stack being scanned, which is selected as
   the scan begins, not from the stack chosen before it */
void TestFakescan::testKeysMoveFromScan ()
{
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026"));
   QString dir = repo.path () + "/bills/2026/";
   const QStringList there = {"one.max", "two.max", "three.max"};

   for (const QString &name : there)
      QVERIFY (QFile::copy (Test::testSrc + "/testfile.max", dir + name));

   ServerThread server (repo.path (), 9879);
   QVERIFY (server.begin ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   bool attached = false;
   QString error;

   desktop->addRemoteServer (server.url (), [&] (const QString &err) {
      error = err;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (error, QString ());

   QString folder = server.url ().toString () + "/"
                    + QFileInfo (repo.path ()).fileName () + "/bills/2026";
   QModelIndex ind;

   QTRY_VERIFY ((ind = desktop->getDirIndex (folder)).isValid ());
   desktop->selectDir (ind);

   Desktopview *view = desktop->getView ();
   QAbstractItemModel *vm = view->model ();
   auto nameOf = [&] (QModelIndex i) {
      desktop->getModelconv ()->indexToSource (vm, i);
      return desktop->getModel ()->data (i, Desktopmodel::Role_filename)
         .toString ();
   };
   auto viewIndex = [&] (const QString &name) {
      QModelIndex root = view->rootIndex ();

      for (int row = 0; row < vm->rowCount (root); row++)
         if (nameOf (vm->index (row, 0, root)) == name)
            return vm->index (row, 0, root);
      return QModelIndex ();
   };

   QTRY_VERIFY (viewIndex (there [0]).isValid ());

   // a stack chosen first, as by a click on it
   view->setCurrentIndex (viewIndex (there [0]));

   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   Mainwidget *main = Mainwidget::singleton ();
   Scansettings settings (0, FAKESCAN_DEVICE);

   QVERIFY (main->ensureScanner ());
   main->scanInto (ind);

   QStringList stacks;

   QTRY_VERIFY_WITH_TIMEOUT ((stacks = QDir (dir).entryList (
                                 QStringList () << "*.max", QDir::Files))
                             .size () == there.size () + 1, 10000);
   for (const QString &name : there)
      stacks.removeAll (name);
   QCOMPARE (stacks.size (), 1);

   // the scan is selected, and the keys move from there
   QTRY_COMPARE (nameOf (view->currentIndex ()), stacks [0]);

   // to the stack beside it on its left
   auto posOf = [&] (const QString &name) {
      return vm->data (viewIndex (name), Desktopmodel::Role_position)
         .toPoint ();
   };
   QPoint scanned = posOf (stacks [0]);
   QString left;

   for (const QString &name : there)
      {
      QPoint p = posOf (name);

      if (p.y () == scanned.y () && p.x () < scanned.x ()
          && (left.isEmpty () || p.x () > posOf (left).x ()))
         left = name;
      }
   QVERIFY (!left.isEmpty ());
   QTest::keyClick (view, Qt::Key_Left);
   QCOMPARE (nameOf (view->currentIndex ()), left);
   QTest::keyClick (view, Qt::Key_Right);
   QCOMPARE (nameOf (view->currentIndex ()), stacks [0]);
}


/* Left and right move to the stack beside on the desk, not to the one
   before or after in the order the stacks came, which differs */
void TestFakescan::testKeysFollowPlaces ()
{
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026"));
   QString dir = repo.path () + "/bills/2026/";

   // across a row out of the order of their names, and one below
   for (const char *name : {"one.max", "two.max", "three.max", "four.max",
                            "five.max"})
      QVERIFY (QFile::copy (Test::testSrc + "/testfile.max", dir + name));
   {
      QFile layout (dir + ".paperdesk");

      QVERIFY (layout.open (QIODevice::WriteOnly));
      layout.write ("[Files]\ntwo.max=25,35,0\none.max=165,35,0\n"
                    "four.max=305,35,0\nthree.max=445,35,0\n"
                    "five.max=25,285,0\n");
   }

   ServerThread server (repo.path (), 9879);
   QVERIFY (server.begin ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   bool attached = false;
   QString error;

   desktop->addRemoteServer (server.url (), [&] (const QString &err) {
      error = err;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (error, QString ());

   QString folder = server.url ().toString () + "/"
                    + QFileInfo (repo.path ()).fileName () + "/bills/2026";
   QModelIndex ind;

   QTRY_VERIFY ((ind = desktop->getDirIndex (folder)).isValid ());
   desktop->selectDir (ind);

   Desktopview *view = desktop->getView ();
   QAbstractItemModel *vm = view->model ();
   auto nameOf = [&] (QModelIndex i) {
      desktop->getModelconv ()->indexToSource (vm, i);
      return desktop->getModel ()->data (i, Desktopmodel::Role_filename)
         .toString ();
   };
   auto viewIndex = [&] (const QString &name) {
      QModelIndex root = view->rootIndex ();

      for (int row = 0; row < vm->rowCount (root); row++)
         if (nameOf (vm->index (row, 0, root)) == name)
            return vm->index (row, 0, root);
      return QModelIndex ();
   };

   QTRY_VERIFY (viewIndex ("five.max").isValid ());
   QTRY_COMPARE (vm->data (viewIndex ("three.max"),
                           Desktopmodel::Role_position).toPoint (),
                 QPoint (445, 35));

   auto press = [&] (Qt::Key key) {
      QTest::keyClick (view, key);
      return nameOf (view->currentIndex ());
   };

   view->setCurrentIndex (viewIndex ("two.max"));
   QCOMPARE (press (Qt::Key_Left), QString ("two.max"));
   QCOMPARE (press (Qt::Key_Right), QString ("one.max"));
   QCOMPARE (press (Qt::Key_Right), QString ("four.max"));
   QCOMPARE (press (Qt::Key_Right), QString ("three.max"));

   // past the end of a row to the next, and back
   QCOMPARE (press (Qt::Key_Right), QString ("five.max"));
   QCOMPARE (press (Qt::Key_Left), QString ("three.max"));
   QCOMPARE (press (Qt::Key_Left), QString ("four.max"));
}


/* Each stack in a folder on a server is laid out for the image it shows,
   not for a size noted from images made before, nor for the stand-in
   shown while its image comes, which put its page controls well below it */
void TestFakescan::testPreviewSizeFromImage ()
{
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026"));
   QString dir = repo.path () + "/bills/2026/";
   const QStringList there = {"one.max", "two.max"};

   for (const QString &name : there)
      QVERIFY (QFile::copy (Test::testSrc + "/testfile.max", dir + name));

   ServerThread server (repo.path (), 9879);
   QVERIFY (server.begin ());
   QString repoName = QFileInfo (repo.path ()).fileName ();

   // this desktop noted a larger image of one than the server now gives
   {
      RemoteBackend client (server.url ());
      QString notes = client.cacheDirFor (repoName, "bills/2026");

      QVERIFY (!notes.isEmpty ());
      QVERIFY (QDir ().mkpath (notes));
      QFile file (notes + "/.paperdesk");

      QVERIFY (file.open (QIODevice::WriteOnly));
      file.write ("[Files]\none.max=25,35,0,115,250,47,18,-1,-1\n");
   }

   Mainwindow me;
   me.resize (1600, 1000);
   me.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&me));
   Desktopwidget *desktop = me.getDesktop ();
   bool attached = false;
   QString error;

   desktop->addRemoteServer (server.url (), [&] (const QString &err) {
      error = err;
      attached = true;
   });
   QTRY_VERIFY (attached);
   QCOMPARE (error, QString ());

   QString folder = server.url ().toString () + "/" + repoName
                    + "/bills/2026";
   QModelIndex ind;

   QTRY_VERIFY ((ind = desktop->getDirIndex (folder)).isValid ());
   desktop->selectDir (ind);

   Desktopmodel *model = desktop->getModel ();
   QModelIndex desk;

   QTRY_VERIFY ((desk = model->index (folder + "/", QModelIndex ()))
                   .isValid ());
   for (const QString &name : there)
      {
      QModelIndex stack;

      QTRY_VERIFY ((stack = model->index (name, desk)).isValid ());

      // once drawn with its image, the preview held in the stack
      auto laidOut = [&] () {
         desktop->getView ()->viewport ()->repaint ();
         return model->data (stack, Desktopmodel::Role_preview_maxsize)
                   .toSize ();
      };

      QTRY_COMPARE (laidOut (), QSize (106, 137));
      QCOMPARE (model->data (stack, Desktopmodel::Role_pixmap)
                   .value<QPixmap> ().size (), QSize (106, 137));
      }
}


/* a sheet at 10dpi which is US letter wide and 101.6mm long, which at
   50dpi is 425 pixels across and 200 lines down */
static QImage shortSheet ()
{
   QImage image (85, 40, QImage::Format_RGB32);

   image.fill (Qt::white);
   return image;
}


/* A scanner asked to find the foot of the sheet cannot say how long the
   page will be, and ends it there */
void TestFakescan::testAld ()
{
   QVERIFY (Fakescan::loadSheet (shortSheet (), QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   setBool (scanner, "ald", true);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   scanner.getParameters (&params);
   QCOMPARE (params.lines, -1);

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (params.lines, -1);
   QCOMPARE (params.pixels_per_line, 425);

   // the sheet is 200 lines long, in a window of 550
   int lines = data.size () / params.bytes_per_line;

   QVERIFY2 (qAbs (lines - 200) <= 1, qPrintable (QString::number (lines)));
}


/* A scanner which finds the foot of the sheet while sending a JPEG has
   already said in the JPEG's header how long the picture is, and says
   the whole window. It then ends the picture at the foot of the sheet
   and finishes the file off properly */
void TestFakescan::testAldJpeg ()
{
   QVERIFY (Fakescan::loadSheet (shortSheet (), QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_COLOR, 50);
   setString (scanner, "compression", "JPEG");
   setBool (scanner, "ald", true);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE ((int)params.format, 0x0b);   // SANE_FRAME_JPEG
   QCOMPARE (params.lines, -1);

   // a whole file, which promises the whole window
   QVERIFY (data.startsWith ("\xff\xd8"));
   QVERIFY (data.endsWith ("\xff\xd9"));
   QCOMPARE (jpegSize (data), QSize (425, 550));

   /* but holds only the sheet: the scanner's rows of blocks are 8 lines
      high, with a restart marker between each pair */
   QCOMPARE (restartCount (data), (200 + 7) / 8 - 1);
}


/* A scanner which straightens each sheet and crops it reads the whole
   sheet before sending any, so it can say the size of the sheet. The
   JPEG it sends is bigger, since it holds the box the sheet went through
   in, with the sheet upright in the middle */
void TestFakescan::testDeskewCrop ()
{
   // 101.6 x 152.4mm, which at 50dpi is 200 x 300
   QImage sheet (40, 60, QImage::Format_RGB32);

   sheet.fill (Qt::white);
   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 10, 10));
   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 10, 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_COLOR, 50);
   setString (scanner, "compression", "JPEG");
   setBool (scanner, "hwdeskewcrop", true);
   setBool (scanner, "ald", true);
   if (QTest::currentTestFailed ())
      return;

   // until the sheet is read, all the scanner knows is the window
   SANE_Parameters params;
   QByteArray data;

   scanner.getParameters (&params);
   QCOMPARE (params.pixels_per_line, 425);
   QCOMPARE (params.lines, 550);

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (params.pixels_per_line, 200);
   QCOMPARE (params.lines, 300);

   QSize box = jpegSize (data);

   QVERIFY2 (box.width () > 200 && box.height () > 300,
             qPrintable (QString ("the JPEG is %1 x %2").arg (box.width ())
                         .arg (box.height ())));

   // sent as lines, it is the size it says
   scanner.cancel ();
   setString (scanner, "compression", "None");
   setString (scanner, SANE_NAME_SCAN_MODE, SANE_VALUE_SCAN_MODE_GRAY);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (params.format, SANE_FRAME_GRAY);
   QCOMPARE (data.size (), 200 * 300);
}


void TestFakescan::testScanRecordsDpi_data ()
{
   QTest::addColumn<int> ("dpi");

   QTest::newRow ("50dpi") << 50;
   QTest::newRow ("100dpi") << 100;
}


/* Each page records the resolution it was scanned at, so that its size on
   paper can be known */
void TestFakescan::testScanRecordsDpi ()
{
   QFETCH (int, dpi);

   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   ScanRun run;

   run.options ["resolution"] = QString::number (dpi);
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (run.pages.size (), 2);
   for (const QSize &stored : std::as_const (run.dpis))
      QCOMPARE (stored, QSize (dpi, dpi));
}


/* a sheet with a dark band across it, so that it is not taken to be blank */
static QImage bandedSheet ()
{
   QImage image = plainSheet (qRgb (0xff, 0xff, 0xff));

   for (int y = 40; y < 60; y++)
      for (int x = 0; x < image.width (); x++)
         image.setPixel (x, y, qRgb (0, 0, 0));
   return image;
}


/* the PDF a scan left, if there is just one, by name, with the size in
   points of each of its pages */
static void scannedPdf (const ScanRun &run, QString &name,
                        QList<QSizeF> &sizes)
{
   QStringList pdfs = QDir (run.dir).entryList (QStringList () << "*.pdf",
                                                QDir::Files);

   name.clear ();
   sizes.clear ();
   if (pdfs.size () != 1)
      return;
   name = pdfs [0];

   std::unique_ptr<Poppler::Document> doc (
      Poppler::Document::load (run.dir + "/" + name));

   QVERIFY (doc);
   for (int i = 0; i < doc->numPages (); i++)
      {
      std::unique_ptr<Poppler::Page> page (doc->page (i));

      sizes << page->pageSizeF ();
      }
}


/* A scan to be kept as a PDF is made as a .max, so that its pages show as
   they arrive, and becomes a PDF of the same name once it is done */
void TestFakescan::testScanKeptAsPdf ()
{
   for (int i = 0; i < 2; i++)
      QVERIFY (Fakescan::loadSheet (bandedSheet (), QImage (), 10));

   ScanRun run;
   auto restore = qScopeGuard ([] { ScanFormat::setPdf (false); });
   QString name;
   QList<QSizeF> sizes;

   ScanFormat::setPdf (true);
   run.after = [&] (Desktopwidget *) {
      scannedPdf (run, name, sizes);
      QVERIFY (!ActivityLog (run.dir).read (run.activity));
   };
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   // the .max has gone, and the PDF has its name
   QStringList stacks = run.files.filter (QRegularExpression (
      "\\.(max|pdf)$"));

   QCOMPARE (stacks, QStringList () << name);
   QCOMPARE (name, QDate::currentDate ().toString ("dd-MMM-yy") + ".pdf");
   QCOMPARE (sizes.size (), 2);

   // each page is the size of the sheet, US letter
   for (const QSizeF &size : std::as_const (sizes))
      QVERIFY2 (qAbs (size.width () - 612) < 2
                && qAbs (size.height () - 792) < 2,
                qPrintable (QString ("%1 x %2").arg (size.width ())
                            .arg (size.height ())));

   // the record says the scan was kept as a PDF
   QVERIFY (run.activity.size () >= 2);
   const Activity &kept = run.activity.last ();

   QCOMPARE (kept.action, Activity::A_rename);
   QCOMPARE (kept.path, name);
   QCOMPARE (kept.from, QFileInfo (name).completeBaseName () + ".max");
}


/* A scan with a blank page waits as a .max while the user decides about
   the page, and becomes a PDF once they have */
void TestFakescan::testScanPdfWaitsForBlank ()
{
   QVERIFY (Fakescan::loadSheet (bandedSheet (), QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   ScanRun run;
   auto restore = qScopeGuard ([] { ScanFormat::setPdf (false); });
   QString name;
   QList<QSizeF> sizes;
   QStringList before;

   ScanFormat::setPdf (true);
   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "100";
   run.configure = []
      {
      xmlConfig->setIntValue ("SCAN_BLANK", Paperstack::ignore);
      };
   run.after = [&] (Desktopwidget *desktop) {
      before = QDir (run.dir).entryList (QDir::Files);

      // leaving the stack lets the blank page go, and the PDF is made
      desktop->getPagewidget ()->slotCommitScanStack ();
      QTRY_VERIFY (!QDir (run.dir).entryList (QStringList () << "*.pdf",
                                              QDir::Files).isEmpty ());
      scannedPdf (run, name, sizes);
   };
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (run.blank, QList<bool> () << false << true);

   // until then the blank page is still to be decided about
   QVERIFY2 (before.filter (QRegularExpression ("\\.max$")).size () == 1
             && before.filter (QRegularExpression ("\\.pdf$")).isEmpty (),
             qPrintable (before.join (" ")));

   QVERIFY2 (run.files.filter (QRegularExpression ("\\.max$")).isEmpty (),
             qPrintable (run.files.join (" ")));
   QCOMPARE (name, QDate::currentDate ().toString ("dd-MMM-yy") + ".pdf");
   QCOMPARE (sizes.size (), 1);
}


/* a till receipt, 80 x 150mm at 100dpi, with lines of print on it */
static QImage receipt ()
{
   QImage image (315, 591, QImage::Format_RGB32);

   image.fill (Qt::white);
   for (int y = 30; y < image.height () - 30; y += 40)
      for (int x = 20; x < image.width () - 20; x++)
         for (int i = 0; i < 8; i++)
            image.setPixel (x, y + i, qRgb (0, 0, 0));

   return image;
}


/* A receipt scanned in colour with ald comes back as a JPEG which says
   it is the length of the whole window, and is stored at the length of
   the receipt, cut down to its width. It came out a yard long with the
   receipt at the top and flat grey below it, and then kept the width of
   the window since the grey looked like ink */
void TestFakescan::testReceiptStored ()
{
   QVERIFY (Fakescan::loadSheet (receipt (), QImage (), 100));

   QMap<QString, QString> options;
   QList<QImage> pages;

   options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   options ["resolution"] = "100";
   options ["ald"] = "yes";
   scanStack (options, pages);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (pages.size (), 1);

   // US letter at 100dpi is 850 x 1100
   QSize size = pages [0].size ();

   QVERIFY2 (qAbs (size.height () - 591) < 20 && size.width () > 300
             && size.width () < 400,
             qPrintable (QString ("the receipt is 315 x 591 but was stored "
                                  "%1 x %2").arg (size.width ())
                         .arg (size.height ())));
}


/* A sheet which goes through askew with the scanner straightening it
   comes back bigger than the scanner says, upright on a black ground.
   It crashed inside the JPEG library and later corrupted the heap, and
   was then kept at the full width of the ground */
void TestFakescan::testStraightenedSheetStored ()
{
   // 120 x 180mm at 100dpi, askew by 8 degrees
   QImage sheet = receipt ().scaled (472, 709);

   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 100, 8));
   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 100, -8));

   QMap<QString, QString> options;
   QList<QImage> pages;

   options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   options ["resolution"] = "100";
   options ["ald"] = "yes";
   options ["hwdeskewcrop"] = "yes";
   scanStack (options, pages);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (pages.size (), 2);

   /* the box the scanner sends is about 566 wide; the page is cut to
      the sheet, and none of the sheet is lost */
   for (const QImage &page : pages)
      QVERIFY2 (page.width () > 450 && page.width () < 520
                && page.height () >= 709,
                qPrintable (QString ("the sheet is 472 x 709 but was stored "
                                     "%1 x %2").arg (page.width ())
                            .arg (page.height ())));
}


/* A jam stops the scanner until the paper path is cleared. The sheet
   which jammed is in the paper path, not the hopper, so clearing it
   takes it away; the next sheet goes through as normal */
void TestFakescan::testJam ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0, 0)), QImage (),
                                 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0, 0, 0xff)), QImage (),
                                 10));
   Fakescan::addFault (FAKESCAN_JAM, 1);

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_COLOR, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_JAMMED);
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_JAMMED);
   QCOMPARE (Fakescan::sheetsLeft (), 1);

   Fakescan::clear ();
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE ((uchar)data [data.size () / 2 / 3 * 3 + 2], 0xff);   // blue
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_NO_DOCS);
   QVERIFY (Fakescan::log ().contains ("start: Jammed"));

   // a jam part-way down a page stops the frame there
   Fakescan::clear ();
   QVERIFY (Fakescan::loadSheet (shortSheet (), QImage (), 10));
   Fakescan::addFault (FAKESCAN_JAM, 3, 100);
   scanner.cancel ();
   setString (scanner, SANE_NAME_SCAN_MODE, SANE_VALUE_SCAN_MODE_GRAY);
   if (QTest::currentTestFailed ())
      return;
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_JAMMED);
   QCOMPARE (data.size (), 100 * params.bytes_per_line);
}


/* A frame can end short of what it promised, or have nothing in it */
void TestFakescan::testShortFrames ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   Fakescan::addFault (FAKESCAN_SHORT, 1, -1, 8);
   Fakescan::addFault (FAKESCAN_EOF_EMPTY, 2);

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (params.lines, 550);
   QCOMPARE (data.size (), 8 * params.bytes_per_line);

   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (data.size (), 0);
}


/* A press of a button on the scanner waits until the front end has
   looked, and the double-feed sensor says what happened until the
   paper path is cleared */
void TestFakescan::testButtons ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   Fakescan::addFault (FAKESCAN_DOUBLE_FEED, 1);

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (scanner.checkButtons (), 0);
   Fakescan::press ("scan");
   QCOMPARE (scanner.checkButtons (), 1 << QScanner::BUT_scan);
   QCOMPARE (scanner.checkButtons (), 0);

   SANE_Parameters params;
   QByteArray data;

   QVERIFY (!scanner.checkDoubleFeed ());
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_JAMMED);
   QVERIFY (scanner.checkDoubleFeed ());
   Fakescan::clear ();
   QVERIFY (!scanner.checkDoubleFeed ());
}


/* A scanner which has stopped handing anything over says it is busy,
   and takes its time about it, until it is set going again */
void TestFakescan::testBusy ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   Fakescan::addFault (FAKESCAN_BUSY, 1, -1, 100);

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;
   QElapsedTimer timer;

   timer.start ();
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_DEVICE_BUSY);
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_DEVICE_BUSY);
   QVERIFY (timer.elapsed () >= 200);

   Fakescan::clear ();
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
}


/* A scanner which has stopped answering holds each call up until USB
   gives up on it. SANE lets another thread cut sane_start() short with
   sane_cancel(), though a back end part-way through a command may not
   notice, and a scanner set going again lets the call carry on */
void TestFakescan::testStall ()
{
   for (int i = 0; i < 2; i++)
      QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                    QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;
   QElapsedTimer timer;

   // it waits out its time and fails, as a USB timeout does
   Fakescan::stall ("start", 100);
   timer.start ();
   QCOMPARE (scanner.start (), SANE_STATUS_IO_ERROR);
   QVERIFY (timer.elapsed () >= 100);
   QVERIFY (Fakescan::log ().contains ("start: stalled"));

   SANE_Status status = SANE_STATUS_GOOD;

   /* Start a scan on a thread of its own, wait until the call is held
      up, then cancel it from here as SANE allows, or set the scanner
      going again, leaving what sane_start() said in 'status'

      \param deaf    true if the back end takes no notice of the cancel
      \param clear   true to set the scanner going rather than cancel */
   auto stalled_start = [&] (int ms, bool deaf, bool clear) {
      int stalls = Fakescan::log ().filter ("start: stalled").size ();

      Fakescan::stall ("start", ms, deaf);
      std::thread thread ([&] () { status = scanner.start (); });
      auto join = qScopeGuard ([&] () {
         Fakescan::clear ();
         thread.join ();
      });

      QTRY_COMPARE (Fakescan::log ().filter ("start: stalled").size (),
                    stalls + 1);
      if (clear)
         Fakescan::clear ();
      else
         scanner.cancel ();
      join.dismiss ();
      thread.join ();
   };

   // a cancel from another thread ends the wait, long before its time
   timer.start ();
   stalled_start (60 * 1000, false, false);
   QCOMPARE (status, SANE_STATUS_CANCELLED);
   QVERIFY (timer.elapsed () < 60 * 1000);
   QVERIFY (Fakescan::log ().contains ("cancel from another thread"));

   // unless the back end takes no notice, when it fails in its own time
   stalled_start (200, true, false);
   QCOMPARE (status, SANE_STATUS_IO_ERROR);

   // a scanner set going again carries on with the call
   timer.start ();
   stalled_start (60 * 1000, false, true);
   QCOMPARE (status, SANE_STATUS_GOOD);
   QVERIFY (timer.elapsed () < 60 * 1000);
   scanner.getParameters (&params);

   SANE_Byte buf [4096];
   SANE_Int len;

   while ((status = scanner.read (buf, sizeof (buf), &len))
          == SANE_STATUS_GOOD)
      ;
   QCOMPARE (status, SANE_STATUS_EOF);

   // a read can stall too, and so can telling the scanner to stop
   Fakescan::stall ("read", 50);
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_IO_ERROR);
   Fakescan::stall ("cancel", 50);
   timer.start ();
   scanner.cancel ();
   QVERIFY (timer.elapsed () >= 50);

   // none of this was two calls at once on the handle
   QVERIFY2 (!Fakescan::log ().join (" ").contains ("concurrent"),
             qPrintable (Fakescan::log ().join ("\n")));
}


/* A sane_start() held up by a scanner which has stopped answering shows
   how long it has been waiting, and another thread can interrupt it. At
   any other time there is nothing to interrupt, and a cancel would be a
   second call made at once, so none is made */
void TestFakescan::testInterrupt ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (scanner.callTime (), -1);
   QVERIFY (!scanner.interrupt ());
   QCOMPARE (Fakescan::count ("cancel"), 0);

   SANE_Status status = SANE_STATUS_GOOD;

   Fakescan::stall ("start", 60 * 1000);
   std::thread thread ([&] () { status = scanner.start (); });
   auto join = qScopeGuard ([&] () {
      Fakescan::clear ();
      thread.join ();
   });

   QTRY_VERIFY (Fakescan::log ().contains ("start: stalled"));

   QString call;

   QVERIFY (scanner.callTime (&call) >= 0);
   QCOMPARE (call, QString ("sane_start"));
   QVERIFY (scanner.interrupt ());
   join.dismiss ();
   thread.join ();
   QCOMPARE (status, SANE_STATUS_CANCELLED);
   QCOMPARE (scanner.callTime (), -1);
   QVERIFY (Fakescan::log ().contains ("cancel from another thread"));
   QVERIFY2 (!Fakescan::log ().join (" ").contains ("concurrent"),
             qPrintable (Fakescan::log ().join ("\n")));

   // telling the scanner to stop can hang too, but is not interrupted
   Fakescan::stall ("cancel", 60 * 1000);
   std::thread cancel ([&] () { scanner.cancel (); });
   auto join_cancel = qScopeGuard ([&] () {
      Fakescan::clear ();
      cancel.join ();
   });

   QTRY_VERIFY (Fakescan::log ().contains ("cancel: stalled"));
   QVERIFY (scanner.callTime (&call) >= 0);
   QCOMPARE (call, QString ("sane_cancel"));
   QVERIFY (!scanner.interrupt ());
}


/* Leaving SANE closes the scanner, which sends it a command. One which
   does not answer is left to time out on a thread of its own, and is
   counted until it does */
void TestFakescan::testExitWithin ()
{
   QCOMPARE (QScanner::callsLeft (), 0);

   QScanner *scanner = new QScanner;

   openScanner (*scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      {
      delete scanner;
      return;
      }
   QVERIFY (scanner->exitWithin (10 * 1000));
   QCOMPARE (QScanner::callsLeft (), 0);
   QVERIFY (Fakescan::log ().contains ("close"));
   QVERIFY (!scanner->isOpen ());
   delete scanner;

   scanner = new QScanner;
   openScanner (*scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   if (QTest::currentTestFailed ())
      {
      delete scanner;
      return;
      }
   Fakescan::stall ("close", 60 * 1000);

   QElapsedTimer timer;

   timer.start ();
   QVERIFY (!scanner->exitWithin (100));
   QVERIFY (timer.elapsed () < 60 * 1000);
   QCOMPARE (QScanner::callsLeft (), 1);

   // the scanner can go while the calls carry on
   delete scanner;
   QCOMPARE (Fakescan::log ().filter (QRegularExpression ("^close$")).size (),
             1);

   // and they finish once it answers
   Fakescan::clear ();
   QTRY_COMPARE (QScanner::callsLeft (), 0);
   QCOMPARE (Fakescan::log ().filter (QRegularExpression ("^close$")).size (),
             2);
}


/* a white sheet of US letter at 10dpi with a black band a fifth of the
   way down it, in the middle, or four fifths down */
static QImage bandSheet (int where)
{
   QImage image = plainSheet (qRgb (0xff, 0xff, 0xff));
   int top = 12 + where * 38;

   for (int y = top; y < top + 10; y++)
      for (int x = 0; x < image.width (); x++)
         image.setPixel (x, y, qRgb (0, 0, 0));

   return image;
}


/* which third of a page is darkest, to tell bandSheet()s apart */
static int darkThird (const QImage &page)
{
   QImage grey = page.convertToFormat (QImage::Format_Grayscale8);
   int dark [3] = { 0, 0, 0 };

   for (int y = 0; y < grey.height (); y++)
      {
      const uchar *line = grey.constScanLine (y);

      for (int x = 0; x < grey.width (); x++)
         if (line [x] < 0x80)
            dark [y * 3 / grey.height ()]++;
      }

   return dark [0] > dark [1] && dark [0] > dark [2] ? 0
      : dark [1] > dark [2] ? 1 : 2;
}


/* Three sheets, the second of which jams

   The feeder is kept from running ahead, which would take the third
   sheet into the scanner before the jam, where what becomes of it
   depends on what a real scanner does with such a sheet on a jam, which
   is not known */
static QMap<QString, QString> loadJamming (void)
{
   QMap<QString, QString> options;

   for (int i = 0; i < 3; i++)
      if (!Fakescan::loadSheet (bandSheet (i), QImage (), 10))
         QTest::qFail ("cannot load a sheet", __FILE__, __LINE__);
   Fakescan::addFault (FAKESCAN_JAM, 2);
   options ["buffermode"] = "Off";

   return options;
}


/* The scan waits while the user clears a jam, and Scan in the panel
   says to carry on */
void TestFakescan::testResumeFromPanel ()
{
   QList<QImage> pages;
   bool resumed = false;

   scanStack (loadJamming (), pages, [&] (Mainwidget *main)
      {
      if (!main->scanWaiting ())
         return false;
      Fakescan::clear ();
      main->resumeScan ();
      resumed = true;
      return true;
      });
   if (QTest::currentTestFailed ())
      return;

   // the jammed sheet was taken away, and the batch went on after it
   QVERIFY (resumed);
   QCOMPARE (pages.size (), 2);
   QCOMPARE (darkThird (pages [0]), 0);
   QCOMPARE (darkThird (pages [1]), 2);
   QCOMPARE (Fakescan::sheetsLeft (), 0);
}


/* The same, with the user pressing Scan on the scanner instead */
void TestFakescan::testResumeFromScanner ()
{
   QList<QImage> pages;
   bool pressed = false;

   scanStack (loadJamming (), pages, [&] (Mainwidget *main)
      {
      if (!main->scanWaiting ())
         return false;
      Fakescan::clear ();
      Fakescan::press ("scan");
      pressed = true;
      return true;
      });
   if (QTest::currentTestFailed ())
      return;

   QVERIFY (pressed);
   QCOMPARE (pages.size (), 2);
   QCOMPARE (darkThird (pages [1]), 2);
   QCOMPARE (Fakescan::sheetsLeft (), 0);
}


/* A scanner can miss a question about its buttons for a moment after
   its cover is shut, while it settles. The scan still waits for Scan to
   be pressed, rather than taking that as a scanner which cannot say and
   starting again by itself before the user has put the paper back */
void TestFakescan::testResumeAfterMissedButton ()
{
   QList<QImage> pages;
   QElapsedTimer cleared;
   bool missed = false;
   bool pressed = false;

   scanStack (loadJamming (), pages, [&] (Mainwidget *main)
      {
      if (!main->scanWaiting ())
         return false;
      if (!missed)
         {
         Fakescan::missButtons (1);
         missed = true;
         return false;
         }
      if (!cleared.isValid ())
         {
         if (Fakescan::log ().filter ("get button:").isEmpty ())
            return false;
         Fakescan::clear ();
         cleared.start ();
         return false;
         }

      // a few checks go by with the way clear and nothing pressed
      if (cleared.elapsed () < 300)
         return false;
      Fakescan::press ("scan");
      pressed = true;
      return true;
      });
   if (QTest::currentTestFailed ())
      return;

   QVERIFY (pressed);
   QCOMPARE (pages.size (), 2);
   QCOMPARE (darkThird (pages [1]), 2);
   QCOMPARE (Fakescan::sheetsLeft (), 0);
}


/* With nobody to clear the jam the scan gives up waiting, and the page
   scanned before it is kept */
void TestFakescan::testJamNotCleared ()
{
   QList<QImage> pages;

   scanStack (loadJamming (), pages);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (pages.size (), 1);
   QCOMPARE (darkThird (pages [0]), 0);
   QCOMPARE (Fakescan::sheetsLeft (), 1);
}


/* A scanner which ends a page early, as one does when a sheet jams and
   is fed again, sends fewer lines than it said. Such a page is stored at
   the length which arrived: a hundred lines of one used to fill the
   terminal with "Application transferred too few scanlines", and eight
   lines of another failed with "Out of memory (-720 bytes)" */
void TestFakescan::testShortPagesStored ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::addFault (FAKESCAN_SHORT, 1, -1, 100);
   Fakescan::addFault (FAKESCAN_SHORT, 2, -1, 8);

   QMap<QString, QString> options;
   QList<QImage> pages;

   options ["mode"] = SANE_VALUE_SCAN_MODE_GRAY;
   options ["resolution"] = "100";
   scanStack (options, pages);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (pages.size (), 2);
   QCOMPARE (pages [0].size (), QSize (850, 100));
   QCOMPARE (pages [1].size (), QSize (850, 8));
}


/* A scanner which stays busy, taking a while to say so each time, is
   given up on after a few seconds rather than asked thirty times over */
void TestFakescan::testBusyScanner ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::addFault (FAKESCAN_BUSY, 1, -1, 200);

   QList<QImage> pages;

   scanStack (QMap<QString, QString> (), pages);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (pages.size (), 0);

   int tries = Fakescan::log ().filter ("start: Device busy").size ();

   QVERIFY2 (tries >= 1 && tries <= 3,
             qPrintable (QString ("the scanner was asked %1 times")
                         .arg (tries)));
}


void TestFakescan::testQuitDuringStall_data ()
{
   QTest::addColumn<bool> ("deaf");

   QTest::newRow ("interrupted") << false;
   QTest::newRow ("deaf") << true;
}


/* A scanner can stop answering part-way through a batch, here as it is
   asked to carry on after a jam, holding sane_start() up for as long as
   its timeout. Quitting then does not wait for it, and keeps the pages
   scanned so far. A back end which takes the cancel lets the scan end
   there and then; one which does not is left to finish once the scanner
   answers, keeping the scanner until then */
void TestFakescan::testQuitDuringStall ()
{
   QFETCH (bool, deaf);

   for (int i = 0; i < 3; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (i), QImage (), 10));
   Fakescan::addFault (FAKESCAN_JAM, 3);

   QList<QImage> pages;
   QElapsedTimer timer;
   bool stalled = false;

   timer.start ();
   scanStack (QMap<QString, QString> (), pages, [&] (Mainwidget *main)
      {
      if (!stalled)
         {
         if (!Fakescan::log ().contains ("start: Jammed"))
            return false;
         Fakescan::clear ();
         Fakescan::stall ("start", 60 * 1000, deaf);
         main->resumeScan ();
         stalled = true;
         return false;
         }
      if (!Fakescan::log ().contains ("start: stalled"))
         return false;
      main->closing ();
      return true;
      });
   auto release = qScopeGuard ([] () {
      Fakescan::clear ();
      QTRY_COMPARE (QScanner::callsLeft (), 0);
   });
   if (QTest::currentTestFailed ())
      return;

   QVERIFY (timer.elapsed () < 30 * 1000);
   QCOMPARE (pages.size (), 2);
   QCOMPARE (darkThird (pages [1]), 1);
   QVERIFY (Fakescan::log ().contains ("cancel from another thread"));
   if (!deaf)
      {
      QCOMPARE (QScanner::callsLeft (), 0);
      QCOMPARE (Fakescan::log ().filter (QRegularExpression ("^close$"))
                .size (), 1);
      return;
      }

   // the scanning thread is still waiting, and has the scanner
   QCOMPARE (QScanner::callsLeft (), 1);
   QCOMPARE (Fakescan::log ().filter (QRegularExpression ("^close$")).size (),
             0);

   // once the scanner answers, both are tidied away
   release.dismiss ();
   Fakescan::clear ();
   QTRY_COMPARE (QScanner::callsLeft (), 0);
   QTRY_COMPARE (Fakescan::log ().filter (QRegularExpression ("^close$"))
                 .size (), 1);
}


/* A scanner which has stopped answering holds sane_close() up for as long
   as its timeout. Quitting leaves it to time out on its own */
void TestFakescan::testQuitAfterStall ()
{
   utilSetHeadless (true);

   QElapsedTimer timer;

   {
      Mainwindow me;
      Scansettings settings (0, FAKESCAN_DEVICE);

      QVERIFY (Mainwidget::singleton ()->ensureScanner ());
      Fakescan::stall ("close", 60 * 1000);
      timer.start ();
   }
   auto release = qScopeGuard ([] () {
      Fakescan::clear ();
      QTRY_COMPARE (QScanner::callsLeft (), 0);
   });

   QVERIFY (timer.elapsed () < 30 * 1000);
   QCOMPARE (QScanner::callsLeft (), 1);
}


void TestFakescan::testCancelStall_data ()
{
   QTest::addColumn<bool> ("deaf");

   QTest::newRow ("interrupted") << false;
   QTest::newRow ("deaf") << true;
}


/* A scanner which stops answering holds sane_start() up for as long as
   its timeout. Long before that the panel says so, and Cancel ends the
   scan: at once if the back end takes the cancel, else once a short wait
   is over, leaving the scanning thread to finish once the scanner
   answers. Until then there is no scanner to scan with, and afterwards
   it scans as before */
void TestFakescan::testCancelStall ()
{
   QFETCH (bool, deaf);

   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();

   QVERIFY (!desktop->addDir (repo.path ()));

   QString path = QDir (repo.path ()).absolutePath ();
   QModelIndex repo_ind = desktop->getDirIndex (path + "/");

   QVERIFY (repo_ind.isValid ());

   Mainwidget *main = Mainwidget::singleton ();
   Scansettings settings (0, FAKESCAN_DEVICE);
   QStringList messages;

   QVERIFY (main->ensureScanner ());
   QObject::connect (main, &Mainwidget::newContents,
                     [&messages] (const QString &message)
      {
      messages << message;
      });

   auto release = qScopeGuard ([] () {
      Fakescan::clear ();
      QTRY_COMPARE (QScanner::callsLeft (), 0);
   });

   Fakescan::stall ("start", 60 * 1000, deaf);

   QTimer person;
   bool cancelled = false;

   person.setInterval (5);
   QObject::connect (&person, &QTimer::timeout, [&] ()
      {
      if (!messages.filter ("not responding").isEmpty ())
         {
         main->stopScan (true);
         cancelled = true;
         person.stop ();
         }
      });
   person.start ();

   QElapsedTimer timer;

   timer.start ();
   main->scanInto (repo_ind);
   person.stop ();
   QVERIFY (cancelled);
   QVERIFY (timer.elapsed () < 30 * 1000);
   QVERIFY2 (messages.filter ("sane_start() has been waiting").size (),
             qPrintable (messages.join ("\n")));
   QVERIFY (!main->_scanning);

   // nothing was scanned, so no stack is left
   QTRY_COMPARE (QDir (path).entryList (QStringList () << "*.max",
                                        QDir::Files).size (), 0);

   if (deaf)
      {
      // the scanning thread is still waiting, with the scanner
      QVERIFY (main->_stuck_scan);
      QCOMPARE (QScanner::callsLeft (), 1);
      QVERIFY (!main->_watchButtons);

      // so another scan is not started
      int starts = Fakescan::count ("start");

      main->scanInto (repo_ind);
      QCOMPARE (Fakescan::count ("start"), starts);

      // until the scanner answers
      Fakescan::clear ();
      QTRY_VERIFY (!main->_stuck_scan);
      QTRY_VERIFY (main->_watchButtons);
      }
   QCOMPARE (QScanner::callsLeft (), 0);

   /* and then it scans as before. The sheet stays in the hopper if the
      cancel was taken, and else is fed as the scanner answers */
   Fakescan::clear ();
   QVERIFY (Fakescan::loadSheet (bandSheet (1), QImage (), 10));
   main->scanInto (repo_ind);
   QVERIFY2 (main->scanOk (), qPrintable (main->scanSummary ()));
   QCOMPARE (main->scanPages (), deaf ? 1 : 2);
   QVERIFY2 (!Fakescan::log ().join (" ").contains ("concurrent"),
             qPrintable (Fakescan::log ().join ("\n")));
}


/* A scanner which stops answering part-way through a batch leaves the
   pages it did scan */
void TestFakescan::testStopsAnswering ()
{
   for (int i = 0; i < 3; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (i), QImage (), 10));
   Fakescan::addFault (FAKESCAN_IO_ERROR, 3);

   QList<QImage> pages;

   scanStack (QMap<QString, QString> (), pages);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (pages.size (), 2);
   QCOMPARE (darkThird (pages [1]), 1);
}


/* A scanner which has stopped answering can hold up the window for as
   long as a USB timeout each time it is asked about its buttons, so it
   is given up on once it has missed a few in a row */
void TestFakescan::testButtonsLeftAloneOnceWedged ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::addFault (FAKESCAN_IO_ERROR, 1);

   utilSetHeadless (true);

   Mainwindow me;
   Scansettings settings (0, FAKESCAN_DEVICE);
   Mainwidget *main = Mainwidget::singleton ();

   QVERIFY (main->ensureScanner ());

   QByteArray source ("ADF Front");

   QCOMPARE (main->_scanner->setOption (main->_scanner->findOption
                                        (SANE_NAME_SCAN_SOURCE),
                                        source.data ()), SANE_STATUS_GOOD);
   QCOMPARE (main->_scanner->start (), SANE_STATUS_IO_ERROR);

   QVERIFY (main->_watchButtons);
   for (int i = 0; i < QScanner::kButtonFailLimit + 2; i++)
      main->checkButtons ();
   QCOMPARE (Fakescan::log ().filter ("get button:").size (),
             QScanner::kButtonFailLimit);
   QVERIFY (!main->_watchButtons);

   // a closed scanner costs nothing to ask, so is not given up on
   main->_watchButtons = true;
   main->_scanner->close ();
   main->checkButtons ();
   QVERIFY (main->_watchButtons);
}


/* A scanner can miss a question about its buttons for a moment after
   its cover is shut, while it settles. That is just when the user is
   about to press Scan on it, after clearing a jam, so the buttons are
   still watched */
void TestFakescan::testButtonsWatchedAfterMiss ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));

   utilSetHeadless (true);

   Mainwindow me;
   Scansettings settings (0, FAKESCAN_DEVICE);
   Mainwidget *main = Mainwidget::singleton ();

   QVERIFY (main->ensureScanner ());
   main->_watchButtons = true;

   // an answer between the misses means the count starts again
   int misses = qMax (1, QScanner::kButtonFailLimit - 1);

   for (int round = 0; round < 2; round++)
      {
      Fakescan::missButtons (misses);
      for (int i = 0; i <= misses; i++)
         main->checkButtons ();
      QVERIFY (main->_watchButtons);
      }
   QCOMPARE (Fakescan::log ().filter ("get button:").size (), 2 * misses);
}


/* The list of scanners can take seconds to find, so it is only asked for
   if the scanner used last cannot simply be opened */
void TestFakescan::testOpenLastWithoutListing ()
{
   Mainwindow me;
   Scansettings settings (0, FAKESCAN_DEVICE);

   // with no window there would be no list to fill in anyway
   bool was_headless = utilHeadless ();

   utilSetHeadless (false);
   auto headless = qScopeGuard ([was_headless]
      { utilSetHeadless (was_headless); });

   {
      ScannerChooser chooser;

      QVERIFY (chooser.openLast ());
      QCOMPARE (Fakescan::log ().filter ("get devices").size (), 0);

      QScanner *scanner = chooser.takeScanner ();

      QVERIFY (scanner && scanner->isOpen ());
      QVERIFY (!chooser.takeScanner ());
      scanner->close ();
      scanner->exitScanner ();
      delete scanner;
   }

   xmlConfig->setStringValue ("LAST_DEVICE", FAKESCAN_BACKEND ":nosuch");

   ScannerChooser chooser;

   QVERIFY (!chooser.openLast ());
   QCOMPARE (Fakescan::log ().filter ("get devices").size (), 1);
   QVERIFY (!chooser.takeScanner ());
}


namespace {

/* Use the fake scanner as the one used last, with its settings kept in a
   folder of their own, and put things back as they were afterwards */
class LastScanner
{
public:
   LastScanner (const QString &name, const QString &vendor,
                const QString &model)
   {
      _path = xmlConfig->filepath ();
      for (const char *key : keys)
         _old << xmlConfig->stringValue (key);
      xmlConfig->setFilePath (_tmp.path () + "/maxview.xml");
      xmlConfig->setStringValue ("LAST_DEVICE", name);
      xmlConfig->setStringValue ("LAST_DEVICE_VENDOR", vendor);
      xmlConfig->setStringValue ("LAST_DEVICE_MODEL", model);
      xmlConfig->setStringValue ("LAST_DEVICE_TYPE", "scanner");
   }

   ~LastScanner ()
   {
      xmlConfig->setFilePath (_path);
      for (int i = 0; i < 4; i++)
         xmlConfig->setStringValue (keys [i], _old [i]);
   }

private:
   static constexpr const char *keys [] = { "LAST_DEVICE",
      "LAST_DEVICE_VENDOR", "LAST_DEVICE_MODEL", "LAST_DEVICE_TYPE" };
   QTemporaryDir _tmp;
   QString _path;
   QStringList _old;
};

constexpr const char *LastScanner::keys [];

//! shut a scanner taken from the chooser
void dropScanner (QScanner *scanner)
{
   scanner->close ();
   scanner->exitScanner ();
   delete scanner;
}

}  // namespace


/* The scanner used last is there to choose at once, and choosing it
   while the others are looked for waits for the search, then opens it
   with the settings it had */
void TestFakescan::testChooser ()
{
   Mainwindow me;
   LastScanner last (FAKESCAN_DEVICE, "FUJITSU", "fi-8170 (fake)");

   // keep its settings, as the program does when it closes
   {
      ScannerChooser chooser;

      QVERIFY (chooser.openLast ());
      QScanner *scanner = chooser.takeScanner ();

      scanner->setDpi (400);
      QVERIFY (DeviceSettings::save (scanner, DeviceSettings::last));
      scanner->setDpi (200);
      dropScanner (scanner);
   }

   Fakescan::listing (300);
   ScannerChooser chooser;

   chooser.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&chooser));
   QVERIFY (chooser.looking ());
   QCOMPARE (chooser.list ()->topLevelItemCount (), 1);
   QVERIFY (chooser.list ()->currentItem ());
   QVERIFY (chooser.list ()->currentItem ()->text (0).endsWith ("(used last)"));
   if (getenv ("DUMP_PNG"))
      chooser.grab ().save (QString ("%1-looking.png").arg (getenv ("DUMP_PNG")));

   chooser.accept ();
   QVERIFY (chooser.status ().startsWith ("Waiting"));
   QTRY_VERIFY_WITH_TIMEOUT (!chooser.isVisible (), 5000);
   QCOMPARE (chooser.result (), int (QDialog::Accepted));

   // it was found, so is listed once, as found
   QCOMPARE (chooser.list ()->topLevelItemCount (), 1);
   QCOMPARE (chooser.list ()->topLevelItem (0)->text (2),
             QString (FAKESCAN_DEVICE));

   QScanner *scanner = chooser.takeScanner ();

   QVERIFY (scanner && scanner->isOpen ());
   QCOMPARE (scanner->xResolutionDpi (), 400);
   dropScanner (scanner);
}


/* The window says when no scanner is found, or the one chosen does not
   open, and finds the scanner used last under another name */
void TestFakescan::testChooserNone ()
{
   Mainwindow me;
   LastScanner last (FAKESCAN_BACKEND ":nosuch", "FUJITSU", "fi-8170 (fake)");
   ScannerChooser chooser;

   Fakescan::listing (0, false);
   chooser.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&chooser));
   QTRY_VERIFY_WITH_TIMEOUT (!chooser.looking (), 5000);
   QVERIFY (chooser.status ().startsWith ("No scanners were found"));

   // the one used last is kept, as it may open all the same
   QCOMPARE (chooser.list ()->topLevelItemCount (), 1);
   QTreeWidgetItem *item = chooser.list ()->currentItem ();

   QVERIFY (item);
   QCOMPARE (item->text (1), QString ("not found just now"));
   chooser.accept ();
   QVERIFY (chooser.status ().contains ("could not be opened"));
   QVERIFY (chooser.isVisible ());
   if (getenv ("DUMP_PNG"))
      {
      QTest::qWait (100);
      chooser.grab ().save (QString ("%1-failed.png").arg (getenv ("DUMP_PNG")));
      }
   QVERIFY (!chooser.takeScanner ());

   // looking again finds the scanner, which is the same make and model
   Fakescan::listing (0, true);
   chooser.look ();
   QTRY_VERIFY_WITH_TIMEOUT (!chooser.looking (), 5000);
   QVERIFY (chooser.status ().isEmpty ());
   QCOMPARE (chooser.list ()->topLevelItemCount (), 1);
   item = chooser.list ()->currentItem ();
   QCOMPARE (item->text (2), QString (FAKESCAN_DEVICE));
   QVERIFY (item->text (0).endsWith ("(used last)"));
   if (getenv ("DUMP_PNG"))
      chooser.grab ().save (QString ("%1-found.png").arg (getenv ("DUMP_PNG")));

   chooser.accept ();
   QCOMPARE (chooser.result (), int (QDialog::Accepted));
   QCOMPARE (xmlConfig->stringValue ("LAST_DEVICE"), QString (FAKESCAN_DEVICE));
   dropScanner (chooser.takeScanner ());
}


namespace {

/* A folder to scan into, in the main window, with the fake scanner open,
   for a test which drives the scan itself */
class ScanFolder
{
public:
   ScanFolder (bool headless) : _was (utilHeadless ())
   {
      utilSetHeadless (headless);
      _me.reset (new Mainwindow);
      _settings.reset (new Scansettings (0, FAKESCAN_DEVICE));

      Desktopwidget *desktop = _me->getDesktop ();

      QVERIFY (_repo.isValid ());
      QVERIFY (!desktop->addDir (_repo.path ()));
      _path = QDir::cleanPath (_repo.path ());
      ind = desktop->getDirIndex (_path + "/");
      QVERIFY (ind.isValid ());
      main = Mainwidget::singleton ();
      QVERIFY (main);
   }

   ~ScanFolder ()
   {
      _settings.reset ();
      _me.reset ();
      utilSetHeadless (_was);
   }

   //! how many pages the stack scanned into holds, or -1 if there is none
   int pages () const
   {
      QStringList stacks = QDir (_path).entryList (QStringList () << "*.max",
                                                   QDir::Files);

      if (stacks.size () != 1)
         return stacks.isEmpty () ? -1 : -2;

      Filemax max (_path + "/", stacks [0], nullptr);

      return max.load () ? -3 : max.pagecount ();
   }

   QModelIndex ind;            //!< of the folder
   Mainwidget *main = nullptr;

private:
   bool _was;
   QTemporaryDir _repo;
   QString _path;
   std::unique_ptr<Mainwindow> _me;
   std::unique_ptr<Scansettings> _settings;
};

/* Answer each box which asks whether the scanner is on, as a person
   would. Any other box which comes up is noted and closed */
class Answerer
{
public:
   /** \param answer  called with the box and how many came before it;
                      returns the button to press */
   explicit Answerer (std::function<QMessageBox::StandardButton
                                    (QMessageBox *, int)> answer)
   {
      QObject::connect (&_timer, &QTimer::timeout, [this, answer] ()
         {
         QWidget *modal = QApplication::activeModalWidget ();
         auto *box = qobject_cast<QMessageBox *> (modal);

         if (!modal)
            return;
         if (!box || box->objectName () != "scannerOff")
            {
            others << (box ? box->text () : modal->objectName ());
            modal->close ();
            return;
            }
         texts << box->text ();
         QAbstractButton *button = box->button (answer (box, asked++));

         if (button)
            button->click ();
         });
      _timer.start (20);
   }

   int asked = 0;          //!< how many times the person was asked
   QStringList texts;      //!< what each box said
   QStringList others;     //!< what any other box said

private:
   QTimer _timer;
};

}  // namespace


void TestFakescan::testTurnedOffAndOn ()
{
   ScanFolder folder (true);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   main->_scanner->setDpi (200);
   int opens = Fakescan::log ().filter ("open").size ();

   Fakescan::power (false);
   Fakescan::power (true);
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   main->scanInto (folder.ind);

   // the old handle is dead, so it is opened afresh and the scan goes on
   QVERIFY2 (main->scanOk (), qPrintable (main->scanSummary ()));
   QCOMPARE (folder.pages (), 1);
   QCOMPARE (Fakescan::log ().filter ("open").size (), opens + 1);
   QVERIFY (Fakescan::log ().contains ("start: I/O error"));

   // with the settings it had
   QCOMPARE (main->_scanner->xResolutionDpi (), 200);
}


void TestFakescan::testTurnedOff ()
{
   ScanFolder folder (false);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   main->_scanner->setDpi (200);
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::power (false);

   // the first time it is still off; then it is turned on
   Answerer person ([] (QMessageBox *box, int before)
      {
      if (before)
         Fakescan::power (true);
      return box->button (QMessageBox::Retry) ? QMessageBox::Retry
                                               : QMessageBox::NoButton;
      });

   main->scanInto (folder.ind);
   QCOMPARE (person.asked, 2);
   QVERIFY2 (person.others.isEmpty (), qPrintable (person.others.join ("\n")));
   QVERIFY2 (person.texts [0].contains ("turned on and connected"),
             qPrintable (person.texts [0]));
   QVERIFY2 (main->scanOk (), qPrintable (main->scanSummary ()));
   QCOMPARE (folder.pages (), 1);

   // the settings outlast the scanner being off
   QCOMPARE (main->_scanner->xResolutionDpi (), 200);
}


void TestFakescan::testTurnedOffGiveUp ()
{
   ScanFolder folder (false);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::power (false);

   Answerer person ([] (QMessageBox *, int) { return QMessageBox::Cancel; });

   main->scanInto (folder.ind);
   QCOMPARE (person.asked, 1);
   QVERIFY2 (person.others.isEmpty (), qPrintable (person.others.join ("\n")));
   QVERIFY (!main->scanOk ());
   QCOMPARE (folder.pages (), -1);
   QCOMPARE (Fakescan::sheetsLeft (), 1);

   // once it is on, the next scan finds it without asking
   Fakescan::power (true);
   main->scanInto (folder.ind);
   QCOMPARE (person.asked, 1);
   QVERIFY2 (main->scanOk (), qPrintable (main->scanSummary ()));
   QCOMPARE (folder.pages (), 1);
}


void TestFakescan::testTurnedOffHeadless ()
{
   ScanFolder folder (true);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::power (false);
   int starts = Fakescan::count ("start");

   QTest::ignoreMessage (QtWarningMsg, QRegularExpression ("turned on and "
                                                           "connected"));
   main->scanInto (folder.ind);
   QVERIFY (!main->scanOk ());
   QCOMPARE (folder.pages (), -1);

   // it was tried once, then looked for once, then left
   QCOMPARE (Fakescan::count ("start"), starts + 1);
   QCOMPARE (Fakescan::sheetsLeft (), 1);
}


void TestFakescan::testOffAtStart ()
{
   ScanFolder folder (false);
   LastScanner last (FAKESCAN_DEVICE, "FUJITSU", "fi-8170 (fake)");
   Mainwidget *main = folder.main;

   Fakescan::power (false);

   Answerer person ([] (QMessageBox *, int)
      {
      Fakescan::power (true);
      return QMessageBox::Retry;
      });

   QVERIFY (main->ensureScanner ());
   QCOMPARE (person.asked, 1);
   QVERIFY2 (person.texts [0].contains ("FUJITSU fi-8170 (fake)"),
             qPrintable (person.texts [0]));
   QVERIFY2 (person.others.isEmpty (), qPrintable (person.others.join ("\n")));
   QVERIFY (main->_scanner->isOpen ());
}


/* It answers at once, so it is opened afresh in case it was turned off
   and on, but once it is found it is plainly there */
void TestFakescan::testStuckAtFirstSheet ()
{
   ScanFolder folder (false);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::addFault (FAKESCAN_IO_ERROR, 1);
   int opens = Fakescan::log ().filter ("open").size ();
   QSignalSpy said (main, &Mainwidget::newContents);
   Answerer person ([] (QMessageBox *, int) { return QMessageBox::Cancel; });

   main->scanInto (folder.ind);
   QCOMPARE (person.asked, 0);
   QVERIFY2 (person.others.isEmpty (), qPrintable (person.others.join ("\n")));
   QCOMPARE (Fakescan::log ().filter ("open").size (), opens + 1);
   QCOMPARE (Fakescan::count ("start"), 2);
   QVERIFY (!said.isEmpty ());
   QVERIFY2 (said.last ().at (0).toString ().contains ("misfeed"),
             qPrintable (said.last ().at (0).toString ()));
   QCOMPARE (folder.pages (), -1);
}


/* It waits out a USB timeout, so it is there; opening it afresh would
   only wait out more of them */
void TestFakescan::testStuckAfterTimeout ()
{
   ScanFolder folder (false);
   Mainwidget *main = folder.main;

   QVERIFY (main->ensureScanner ());
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::stall ("start", Paperscan::stallMs () + 200);
   int opens = Fakescan::log ().filter ("open").size ();
   QSignalSpy said (main, &Mainwidget::newContents);
   Answerer person ([] (QMessageBox *, int) { return QMessageBox::Cancel; });

   main->scanInto (folder.ind);
   QCOMPARE (person.asked, 0);
   QVERIFY2 (person.others.isEmpty (), qPrintable (person.others.join ("\n")));
   QCOMPARE (Fakescan::log ().filter ("open").size (), opens);
   QCOMPARE (Fakescan::count ("start"), 1);

   // it is said in the scan window, before the scan's own last word
   QStringList messages;

   for (const QList<QVariant> &args : said)
      messages << args.at (0).toString ();
   QVERIFY2 (!messages.filter ("misfeed").isEmpty (),
             qPrintable (messages.join ("\n")));
   QCOMPARE (folder.pages (), -1);
}


/* A JPEG with some of its data spoilt still makes a page */
void TestFakescan::testCorruptJpegStored ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (1), QImage (), 10));
   Fakescan::addFault (FAKESCAN_CORRUPT_JPEG, 1);

   QMap<QString, QString> options;
   QList<QImage> pages;

   options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   options ["resolution"] = "100";
   scanStack (options, pages);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (pages.size (), 1);
   QCOMPARE (pages [0].size (), QSize (850, 1100));
}


/* With buffermode on the feeder takes sheets ahead of the one being
   read. Stopping the feed keeps them, and the batch ends once they have
   been read; cancelling sends them through unread */
void TestFakescan::testFeeder ()
{
   for (int i = 0; i < 8; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));

   QScanner scanner;

   openScanner (scanner, "ADF Front", SANE_VALUE_SCAN_MODE_GRAY, 50);
   setString (scanner, "buffermode", "On");
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   // reading one sheet leaves four more in the scanner
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (Fakescan::sheetsLeft (), 3);

   // there is nothing to stop between batches
   int stop = scanner.findOption ("stop-feed");

   QVERIFY (stop != -1);
   QCOMPARE (scanner.setOption (stop, nullptr), SANE_STATUS_GOOD);

   // the four it took are read, then no more
   for (int i = 0; i < 4; i++)
      QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_NO_DOCS);
   QCOMPARE (Fakescan::sheetsLeft (), 3);

   // a new batch takes some more, which a cancel sends through unread
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);
   QCOMPARE (Fakescan::sheetsLeft (), 0);
   scanner.cancel ();
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_NO_DOCS);
}


/* Stop means finish the batch rather than abandon it. The feeder has
   taken sheets which have not been read, and on a cancel they would go
   through to the output tray unscanned, to be found and scanned again.
   Stopping the feed instead has them read, so every sheet is either a
   page or still in the hopper */
void TestFakescan::testStopKeepsSheets ()
{
   for (int i = 0; i < 8; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (i % 3), QImage (), 10));

   // slow enough to press Stop part-way through
   Fakescan::setSideTime (100);

   QList<QImage> pages;

   scanStack (QMap<QString, QString> (), pages, [&] (Mainwidget *main)
      {
      if (!Fakescan::log ().contains ("read: EOF"))
         return false;
      main->stopScan (false);
      return true;
      });
   if (QTest::currentTestFailed ())
      return;

   QVERIFY2 (pages.size () + Fakescan::sheetsLeft () == 8,
             qPrintable (QString ("%1 pages scanned and %2 sheets left in "
                                  "the hopper, of 8")
                         .arg (pages.size ()).arg (Fakescan::sheetsLeft ())));
   QVERIFY2 (pages.size () < 8, "the scan did not stop");
   QVERIFY (Fakescan::log ().contains ("set stop-feed"));
}


/* A person can drive the scanner by hand through the directory named by
   FAKESCAN_DIR, putting pictures of sheets in its hopper and pressing
   buttons by making files */
void TestFakescan::testControlDir ()
{
   QTemporaryDir dir;

   QVERIFY (dir.isValid ());
   QVERIFY (QDir (dir.path ()).mkpath ("hopper"));

   // US letter at 100dpi, which the pictures say they are at
   QImage side [2] = { QImage (850, 1100, QImage::Format_RGB32),
                       QImage (850, 1100, QImage::Format_RGB32) };

   side [0].fill (qRgb (0xff, 0, 0));
   side [1].fill (qRgb (0, 0, 0xff));
   for (QImage &image : side)
      {
      image.setDotsPerMeterX (qRound (100 / 0.0254));
      image.setDotsPerMeterY (qRound (100 / 0.0254));
      }
   QVERIFY (side [0].save (dir.path () + "/hopper/page.png"));
   QVERIFY (side [1].save (dir.path () + "/hopper/page.back.png"));

   // named for this test only, whether it passes or not
   qputenv ("FAKESCAN_DIR", dir.path ().toLocal8Bit ());
   auto unset = qScopeGuard ([] { qunsetenv ("FAKESCAN_DIR"); });

   QScanner scanner;

   openScanner (scanner, "ADF Duplex", SANE_VALUE_SCAN_MODE_COLOR, 50);
   if (QTest::currentTestFailed ())
      return;

   SANE_Parameters params;
   QByteArray data;

   for (QRgb colour : { qRgb (0xff, 0, 0), qRgb (0, 0, 0xff) })
      {
      QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_GOOD);

      const uchar *mid = (const uchar *)data.constData ()
         + params.lines / 2 * params.bytes_per_line
         + params.pixels_per_line / 2 * 3;

      QCOMPARE (qRgb (mid [0], mid [1], mid [2]), colour);
      }
   QCOMPARE (readFrame (scanner, params, data), SANE_STATUS_NO_DOCS);

   // what went through is put aside
   QVERIFY (QDir (dir.path () + "/hopper").isEmpty ());
   QVERIFY (QFile::exists (dir.path () + "/fed/page.back.png"));

   QFile press (dir.path () + "/press-scan");

   QVERIFY (press.open (QIODevice::WriteOnly));
   press.close ();
   QCOMPARE (scanner.checkButtons (), 1 << QScanner::BUT_scan);
   QVERIFY (!press.exists ());
}


/* The pages of a stack are named for the day they were scanned, and
   numbered after the first. They were numbered by the year in the date,
   so that each page was a year after the one before */
void TestFakescan::testPageNames ()
{
   for (int i = 0; i < 3; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (i), QImage (), 10));

   QList<QImage> pages;
   QStringList titles;
   QString today = QDate::currentDate ().toString ("d_MMMM_yyyy");

   scanStack (QMap<QString, QString> (), pages, nullptr, &titles);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (titles, QStringList () << today << today + "_2"
                                    << today + "_3");
}


/* The problems found with a real scanner this week, tried again with the
   fake one */


/* A printed page with a note written on it in blue ink was stored as
   grey by auto-colour, which looked for colour over the whole page and
   found too little of it. The page from the corpus goes through the
   scanner, as a JPEG, beside a grey page which should stay grey */
void TestFakescan::testPenNoteKept ()
{
   QImage pen ("test/corpus/pen-colour.jpg");
   QImage grey ("test/corpus/lkd-chapter-grey.jpg");

   QVERIFY (!pen.isNull () && !grey.isNull ());
   QVERIFY (Fakescan::loadSheet (pen, QImage (), 200));
   QVERIFY (Fakescan::loadSheet (grey, QImage (),
                                 qRound (grey.dotsPerMeterX () * 0.0254)));

   ScanRun run;

   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "200";
   run.configure = [] { xmlConfig->setBoolValue ("SCAN_AUTO_COLOUR", true); };
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   /* a colour page comes back 24 or 32 bits deep, grey 8 and mono 1 */
   QCOMPARE (run.pages.size (), 2);
   QVERIFY2 (run.pages [0].depth () >= 24,
             qPrintable (QString ("the page with a note was stored %1 bits "
                                  "deep").arg (run.pages [0].depth ())));
   QCOMPARE (run.pages [1].depth (), 8);
}


/* A blank page scanned in colour was not found to be blank, so it was
   kept however the user asked for blank pages to be treated */
void TestFakescan::testBlankColourPage ()
{
   QVERIFY (Fakescan::loadSheet (plainSheet (qRgb (0xff, 0xff, 0xff)),
                                 QImage (), 10));
   QVERIFY (Fakescan::loadSheet (bandSheet (1), QImage (), 10));

   ScanRun run;

   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "100";
   run.configure = []
      {
      xmlConfig->setIntValue ("SCAN_BLANK", Paperstack::ignore);
      };
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (run.blank, QList<bool> () << true << false);
}


/* collects the warnings given while it is alive */
namespace {
class Warnings
   {
public:
   Warnings ()
      {
      _self = this;
      _old = qInstallMessageHandler (handler);
      }

   ~Warnings ()
      {
      qInstallMessageHandler (_old);
      _self = nullptr;
      }

   QStringList seen;

private:
   static void handler (QtMsgType type, const QMessageLogContext &context,
                        const QString &msg)
      {
      if (_self && type == QtWarningMsg)
         _self->seen << msg;
      _old (type, context, msg);
      }

   static Warnings *_self;
   static QtMessageHandler _old;
   };

Warnings *Warnings::_self;
QtMessageHandler Warnings::_old;
}


/* A colour page cut short, as by a jam, is stored at the length which
   arrived. Reading it back, the decoder stopped before the height its
   JPEG promised and then asked the library to finish, which said
   "Application transferred too few scanlines", again and again */
void TestFakescan::testShortColourPageRead ()
{
   QVERIFY (Fakescan::loadSheet (bandSheet (0), QImage (), 10));
   Fakescan::addFault (FAKESCAN_SHORT, 1, -1, 100);

   Warnings warnings;
   ScanRun run;

   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "100";
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   /* the scanner's JPEG holds its lines eight at a time, so the last row
      of them is filled out and the page can be up to seven lines long */
   QCOMPARE (run.pages.size (), 1);
   QCOMPARE (run.pages [0].width (), 850);
   QVERIFY2 (run.pages [0].height () >= 100 && run.pages [0].height () < 108,
             qPrintable (QString::number (run.pages [0].height ())));
   QVERIFY2 (warnings.seen.filter ("scanlines").isEmpty (),
             qPrintable (warnings.seen.join ("\n")));
}


/* A sheet which went through a little askew had its corners cut off
   when the backing was cut away from its sides: the corners stand out
   beyond the rest of the sheet, in columns which hold only a little of
   it, and nothing but white margin */
void TestFakescan::testSkewedCornersKept ()
{
   // 150 x 200mm at 100dpi, printed in the middle, 5 degrees askew
   QImage sheet (591, 787, QImage::Format_RGB32);

   sheet.fill (Qt::white);
   for (int y = 100; y < sheet.height () - 100; y += 30)
      for (int x = 80; x < sheet.width () - 80; x++)
         for (int i = 0; i < 6; i++)
            sheet.setPixel (x, y + i, qRgb (0, 0, 0));
   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 100, 5));

   ScanRun run;

   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "100";
   run.options ["ald"] = "yes";
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   /* askew, the sheet spans 591 * cos 5 + 787 * sin 5 = 658 pixels, in
      a window of 850. Without following the corners out, the page is
      cut to about 606, taking some 25 pixels off each side of the
      sheet. Beyond about 7 degrees the corners reach further than
      PAPER_EDGE_MOST lets the edge be followed, so some is still lost */
   QCOMPARE (run.pages.size (), 1);
   QVERIFY2 (run.pages [0].width () >= 658 && run.pages [0].width () < 720,
             qPrintable (QString ("the sheet spans 658 pixels but the page "
                                  "is %1 wide")
                         .arg (run.pages [0].width ())));
}


/* A sheet in a window much longer than any page: the page cannot be
   made ready for all of the window, so it starts smaller and grows as
   the JPEG's header asks. Growing it moved the data out from under the
   decoder which was reading it, and the back of an 11x17 sheet came out
   grey from an inch down. What the decoder read was freed memory, which
   usually still holds what it did, so this passes either way in an
   ordinary build. Built with the address sanitiser and run with freed
   memory overwritten, as doc/develop.rst says, the page comes out eight
   lines long without the fix */
void TestFakescan::testLongWindow ()
{
   // 216 x 300mm at 100dpi, with a band near its foot on either side
   QImage side (850, 1181, QImage::Format_RGB32);

   side.fill (Qt::white);
   for (int y = 1100; y < 1120; y++)
      for (int x = 0; x < side.width (); x++)
         side.setPixel (x, y, qRgb (0, 0, 0));
   QVERIFY (Fakescan::loadSheet (side, side, 100));

   // in a window 600mm long
   ScanRun run;

   run.options ["mode"] = SANE_VALUE_SCAN_MODE_COLOR;
   run.options ["resolution"] = "100";
   run.options ["source"] = "ADF Duplex";
   run.options ["page-height"] = "600";
   run.options ["ald"] = "yes";
   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   // both sides whole, down to the band near the foot
   QCOMPARE (run.pages.size (), 2);
   for (const QImage &page : run.pages)
      {
      QVERIFY2 (qAbs (page.height () - 1181) < 10,
                qPrintable (QString ("the sheet is 1181 lines but the page "
                                     "is %1").arg (page.height ())));

      QImage grey = page.convertToFormat (QImage::Format_Grayscale8);

      QVERIFY2 (grey.pixelColor (grey.width () / 2, 1110).value () < 0x40,
                "the band near the foot of the page is missing");
      }
}


/* A scan which seemed to hang was spending its time asking the scanner
   the name of every one of its options, over and over, to find a few of
   them by name. With the back end's debugging on, each question was a
   line in the log */
void TestFakescan::testOptionLookups ()
{
   for (int i = 0; i < 5; i++)
      QVERIFY (Fakescan::loadSheet (bandSheet (i % 3), QImage (), 10));

   ScanRun run;

   scanStack (run);
   if (QTest::currentTestFailed ())
      return;

   QCOMPARE (run.pages.size (), 5);

   /* asking once for each option, and a few more for each page, is
      under a hundred; asking for all of them at each lookup is some
      eight hundred, on a scanner with a third of the fi-8170's options */
   int asked = Fakescan::count ("get_option_descriptor");

   QVERIFY2 (asked < 200,
             qPrintable (QString ("asked for %1 option descriptors to scan "
                                  "5 sheets").arg (asked)));
}


/* paperman can offer the fake scanner beside the scanners libsane knows
   of, with --fake-scanner, which gives libsane a copy of its own
   configuration with the fake one added */
void TestFakescan::testOfferedBeside ()
{
   QTemporaryDir sys;

   QVERIFY (sys.isValid ());
   QVERIFY (QDir (sys.path ()).mkpath ("dll.d"));

   // a configuration with libsane's own test back end, and a dll.d
   QFile conf (sys.path () + "/dll.conf");
   QFile extra (sys.path () + "/dll.d/extra");

   QVERIFY (conf.open (QIODevice::WriteOnly));
   conf.write ("test\n");
   conf.close ();
   QVERIFY (extra.open (QIODevice::WriteOnly));
   extra.close ();

   // whatever happens, the rest of the tests see the fake scanner alone
   auto restore = qScopeGuard ([]
      {
      fakescanOffer (fakescanLibDir (), QString (), QString ());
      });

   QCOMPARE (fakescanOffer (fakescanLibDir (), QString (), sys.path ()),
             QString ());

   // libsane looks at the copy first, and then where it did before
   QStringList search = QString::fromLocal8Bit (qgetenv ("SANE_CONFIG_DIR"))
      .split (':');

   QCOMPARE (search.size (), 2);
   QFile copy (search [0] + "/dll.conf");

   QVERIFY (copy.open (QIODevice::ReadOnly));
   QCOMPARE (QString::fromLatin1 (copy.readAll ()).split ('\n',
                                                           Qt::SkipEmptyParts),
             QStringList () << "test" << FAKESCAN_BACKEND);
   QVERIFY (QFile::exists (search [0] + "/dll.d/extra"));

   QScanner scanner;
   QStringList names;

   QVERIFY (scanner.initScanner ());
   QVERIFY (scanner.getDeviceList (false));
   for (int i = 0; i < scanner.deviceCount (); i++)
      names << scanner.name (i);
   QVERIFY2 (names.contains (FAKESCAN_DEVICE), qPrintable (names.join (" ")));
}
