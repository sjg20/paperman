#include <QtTest/QtTest>
#include <QCryptographicHash>
#include <QMessageBox>
#include <QScopeGuard>

#include <sane/saneopts.h>

#include "pscan.h"
#include "scanneroptions.h"
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QToolButton>
#include "utils.h"
#include "mainwindow.h"
#include "desktopwidget.h"
#include "desktopmodel.h"
#include "pagewidget.h"
#include <QListView>
#include <QElapsedTimer>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include "qscanner.h"
#include "filemax.h"
#include "xmlconfig.h"
#include "test_qscanner.h"
#include "scansettings.h"
#include "test_fakescan.h"
#include "fakescan/fakescan.h"

#include "scancontrol.h"
#include "papersizes.h"
#include "devicesettings.h"
#include <QDomDocument>
#include <QScrollArea>
#include <QCheckBox>

/* The scanner a test which needs one uses: whichever one
   PAPERMAN_TEST_DEVICE names, else the fake Fujitsu, or null if there
   is neither, since the fake one is only built on Linux */
static const char *testDevice (void)
{
   const char *dev = getenv ("PAPERMAN_TEST_DEVICE");

   if (dev)
      return dev;
   return Fakescan::available () ? FAKESCAN_DEVICE : nullptr;
}

#define NO_SCANNER "no scanner to test with: set PAPERMAN_TEST_DEVICE"

/* Turn the scanner's auto-size on or off as the scan panel does, which
   has the option dialog look at the scan area again */
static bool setAutoSize (QScanner &scanner, ScannerOptions &dialog, bool on)
{
   bool ok = scanner.setAutoSize (on);

   dialog.refresh ();
   return ok;
}

// the same for straightening and cropping
static bool setDeskewCrop (QScanner &scanner, ScannerOptions &dialog, bool on)
{
   bool ok = scanner.setDeskewCrop (on);

   dialog.refresh ();
   return ok;
}

/* Give the fake scanner a sheet of US letter to scan, unless a real
   scanner is being tested, which has what the person running the test
   put in it */
static void loadLetter (void)
{
   if (!Fakescan::available ())
      return;

   QImage sheet (850, 1100, QImage::Format_RGB32);

   sheet.fill (Qt::white);
   Fakescan::reset ();
   QVERIFY (Fakescan::loadSheet (sheet, QImage (), 100));
}


void TestQscanner::testOpen()
{
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   QVERIFY (scanner.isOpen ());
   QCOMPARE (scanner.xResolutionDpi (), 300);
   QCOMPARE (scanner.yResolutionDpi (), 300);
}


void TestQscanner::testOptionInfo()
{
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is not built");

   QScanner scanner;

   // nothing is open, so there are no options to ask about
   QVERIFY (!scanner.getOptionName (1));
   QCOMPARE (scanner.getGroupCount (), 0);

   scanner.setDeviceName (FAKESCAN_DEVICE);
   QVERIFY (scanner.openDevice ());

   // option 0 says how many there are, and has the empty name
   QCOMPARE (QString (scanner.getOptionName (0)), QString ());
   QCOMPARE (scanner.getOptionType (0), SANE_TYPE_INT);
   QVERIFY (!scanner.isOptionSettable (0));
   QCOMPARE (scanner.saneWordValue (0), scanner.optionCount ());

   // the groups, counting from one
   QCOMPARE (scanner.getGroupCount (), 5);
   QCOMPARE (scanner.getGroupTitle (1), QString (SANE_TITLE_STANDARD));
   QCOMPARE (scanner.getGroupTitle (2), QString (SANE_TITLE_GEOMETRY));
   QCOMPARE (scanner.getGroupTitle (5), QString (SANE_TITLE_SENSORS));
   QVERIFY (scanner.getGroupTitle (0).isNull ());
   QVERIFY (scanner.getGroupTitle (6).isNull ());

   // a string limited to a list
   int source = scanner.findOption (SANE_NAME_SCAN_SOURCE);

   QVERIFY (source > 0);
   QCOMPARE (scanner.getOptionType (source), SANE_TYPE_STRING);
   QCOMPARE (scanner.getConstraintType (source), SANE_CONSTRAINT_STRING_LIST);
   QCOMPARE (scanner.getStringList (source),
             QStringList ({"ADF Front", "ADF Back", "ADF Duplex"}));
   QCOMPARE (scanner.saneStringValue (source), QString ("ADF Front"));
   QCOMPARE (scanner.optionValueSize (source), int (sizeof ("ADF Duplex")));
   QCOMPARE (scanner.getOptionTitle (source),
             QString (SANE_TITLE_SCAN_SOURCE));
   QCOMPARE (scanner.getOptionDescription (source),
             QString (SANE_DESC_SCAN_SOURCE));
   QVERIFY (scanner.saneWordList (source).isEmpty ());
   QCOMPARE (scanner.getRangeMin (source), INT_MIN);
   QCOMPARE (scanner.saneWordValue (source), INT_MIN);

   // a whole number limited to a range
   int res = scanner.findOption (SANE_NAME_SCAN_RESOLUTION);

   QVERIFY (res > 0);
   QCOMPARE (scanner.getOptionType (res), SANE_TYPE_INT);
   QCOMPARE (scanner.getConstraintType (res), SANE_CONSTRAINT_RANGE);
   QCOMPARE (scanner.getUnit (res), SANE_UNIT_DPI);
   QCOMPARE (scanner.getRangeMin (res), 50);
   QCOMPARE (scanner.getRangeMax (res), 600);
   QCOMPARE (scanner.getRangeQuant (res), 1);
   QCOMPARE (scanner.saneWordValue (res), 300);
   QVERIFY (scanner.saneWordArray (res).isEmpty ());
   QVERIFY (scanner.saneStringValue (res).isNull ());
   QVERIFY (scanner.getStringList (res).isEmpty ());
   QVERIFY (scanner.isOptionActive (res));
   QVERIFY (scanner.isOptionSettable (res));

   // the corners of the scan area
   QCOMPARE (scanner.getTlxOption (), scanner.findOption (SANE_NAME_SCAN_TL_X));
   QCOMPARE (scanner.getTlyOption (), scanner.findOption (SANE_NAME_SCAN_TL_Y));
   QCOMPARE (scanner.getBrxOption (), scanner.findOption (SANE_NAME_SCAN_BR_X));
   QCOMPARE (scanner.getBryOption (), scanner.findOption (SANE_NAME_SCAN_BR_Y));
   QVERIFY (scanner.getBrxOption () > 0);
   QCOMPARE (scanner.getOptionType (scanner.getBrxOption ()), SANE_TYPE_FIXED);
   QCOMPARE (scanner.getUnit (scanner.getBrxOption ()), SANE_UNIT_MM);

   // a sensor can be read but not set
   int email = scanner.findOption (SANE_NAME_EMAIL, false);

   QVERIFY (email > 0);
   QCOMPARE (scanner.getOptionType (email), SANE_TYPE_BOOL);
   QVERIFY (!scanner.isOptionSettable (email));
   QCOMPARE (scanner.saneWordValue (email), 0);

   // an option which is not there
   int none = scanner.optionCount () + 10;

   QVERIFY (!scanner.getOptionName (none));
   QCOMPARE (scanner.getOptionType (none), SANE_TYPE_GROUP);
   QVERIFY (!scanner.isOptionActive (none));
   QCOMPARE (scanner.getRangeMax (none), INT_MIN);
   QCOMPARE (scanner.optionValueSize (none), -1);

   scanner.close ();
   QVERIFY (!scanner.getOptionName (source));
   QCOMPARE (scanner.saneWordValue (res), INT_MIN);
}


void TestQscanner::testDeviceList()
{
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is not built");

   QScanner scanner;

   QVERIFY (scanner.isInit ());
   QVERIFY (!scanner.name (0));
   QVERIFY (scanner.getDeviceList (true));

   int found = -1;

   for (int i = 0; i < scanner.deviceCount (); i++)
      if (QString (scanner.name (i)) == FAKESCAN_DEVICE)
         found = i;
   QVERIFY (found != -1);
   QCOMPARE (QString (scanner.vendor (found)), QString ("FUJITSU"));
   QCOMPARE (QString (scanner.model (found)), QString ("fi-8170 (fake)"));
   QCOMPARE (QString (scanner.type (found)), QString ("scanner"));
   QVERIFY (!scanner.name (-1));
   QVERIFY (!scanner.vendor (scanner.deviceCount ()));

   // choosing it takes what the list says about it
   scanner.setDeviceName (FAKESCAN_DEVICE);
   QCOMPARE (scanner.name (), QString (FAKESCAN_DEVICE));
   QCOMPARE (scanner.vendor (), QString ("FUJITSU"));
   QCOMPARE (scanner.model (), QString ("fi-8170 (fake)"));
   QCOMPARE (scanner.type (), QString ("scanner"));
   QCOMPARE (scanner.deviceSettingsName (), QString ("FUJITSUfi-8170 (fake)"));

   QVERIFY (!scanner.isOpen ());
   QCOMPARE (scanner.optionCount (), -1);
   QVERIFY (scanner.openDevice ());
   QVERIFY (scanner.isOpen ());
   QVERIFY (scanner.optionCount () > 10);
   QVERIFY (scanner.openDevice ());

   int count = scanner.optionCount ();

   scanner.close ();
   QVERIFY (!scanner.isOpen ());
   QCOMPARE (scanner.optionCount (), -1);
   QVERIFY (scanner.isInit ());

   // it opens again, with the same options
   QVERIFY (scanner.openDevice ());
   QCOMPARE (scanner.optionCount (), count);
   QVERIFY (scanner.findOption (SANE_NAME_SCAN_RESOLUTION) > 0);

   // leaving SANE closes the device and forgets the list
   scanner.exitScanner ();
   QVERIFY (!scanner.isOpen ());
   QVERIFY (!scanner.isInit ());
   QCOMPARE (scanner.deviceCount (), 0);
   QVERIFY (!scanner.name (found));
   QVERIFY (!scanner.getDeviceList (true));

   // a device with no name cannot be opened
   QScanner other;

   QVERIFY (!other.openDevice ());
   QCOMPARE (other.saneStatus (), SANE_STATUS_INVAL);
}


void TestQscanner::testSetOption()
{
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is not built");

   QScanner scanner;

   scanner.setDeviceName (FAKESCAN_DEVICE);
   QVERIFY (scanner.openDevice ());

   // the fake has one resolution for both directions
   int res = scanner.findOption (SANE_NAME_SCAN_RESOLUTION);
   SANE_Word value = 200;

   QVERIFY (res > 0);
   QCOMPARE (scanner.setOption (res, &value), SANE_STATUS_GOOD);
   QCOMPARE (scanner.xResolutionDpi (), 200);
   QCOMPARE (scanner.yResolutionDpi (), 200);

   // a value out of range is brought within it
   QSignalSpy inexact (&scanner, &QScanner::signalInfoInexact);

   value = 9999;
   QCOMPARE (scanner.setOption (res, &value), SANE_STATUS_GOOD);
   QCOMPARE (scanner.saneWordValue (res), 600);
   value = 1;
   QCOMPARE (scanner.setOption (res, &value), SANE_STATUS_GOOD);
   QCOMPARE (scanner.saneWordValue (res), 50);
   QCOMPARE (inexact.count (), 0);

   // so is a fixed-point one
   int brx = scanner.getBrxOption ();

   value = SANE_FIX (-5);
   QCOMPARE (scanner.setOption (brx, &value), SANE_STATUS_GOOD);
   QCOMPARE (scanner.saneWordValue (brx), scanner.getRangeMin (brx));

   // changing the source has the back end reload its options
   QSignalSpy reload (&scanner, &QScanner::signalReloadOptions);
   QSignalSpy params (&scanner, &QScanner::signalReloadParams);
   QSignalSpy set (&scanner, &QScanner::signalSetOption);
   int source = scanner.findOption (SANE_NAME_SCAN_SOURCE);
   char back[] = "ADF Back";

   QCOMPARE (scanner.setOption (source, back), SANE_STATUS_GOOD);
   QCOMPARE (scanner.saneStringValue (source), QString ("ADF Back"));
   QCOMPARE (reload.count (), 1);
   QCOMPARE (params.count (), 1);
   QCOMPARE (set.count (), 1);
   QCOMPARE (set.at (0).at (0).toInt (), source);

   // which can be held back
   char front[] = "ADF Front";

   scanner.enableReloadSignal (false);
   QCOMPARE (scanner.setOption (source, front), SANE_STATUS_GOOD);
   QCOMPARE (scanner.saneStringValue (source), QString ("ADF Front"));
   QCOMPARE (reload.count (), 1);
   scanner.enableReloadSignal (true);

   scanner.reloadOptions ();
   QCOMPARE (reload.count (), 2);
}


void TestQscanner::testSettingsByName()
{
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is not built");

   ensureXmlConfig ();
   QScanner scanner;

   scanner.setDeviceName (FAKESCAN_DEVICE);
   QVERIFY (scanner.openDevice ());

   int mode = scanner.findOption (SANE_NAME_SCAN_MODE);
   int res = scanner.findOption (SANE_NAME_SCAN_RESOLUTION);
   int ald = scanner.findOption ("ald");
   int threshold = scanner.findOption (SANE_NAME_THRESHOLD, false);

   QVERIFY (mode > 0 && res > 0 && ald > 0 && threshold > 0);

   QSignalSpy reload (&scanner, &QScanner::signalReloadOptions);

   // a flag may be given as on the command line, and unknown names are
   // passed over
   scanner.setOptionsByName ({{SANE_NAME_SCAN_MODE, SANE_VALUE_SCAN_MODE_GRAY},
                              {SANE_NAME_SCAN_RESOLUTION, "150"},
                              {"ald", "Yes"},
                              {"no-such-option", "1"}});
   QCOMPARE (scanner.saneStringValue (mode),
             QString (SANE_VALUE_SCAN_MODE_GRAY));
   QCOMPARE (scanner.saneWordValue (res), 150);
   QCOMPARE (scanner.saneWordValue (ald), 1);

   // the reload is said once, at the end
   QCOMPARE (reload.count (), 1);

   // the threshold is inactive in grey, so is left alone
   QVERIFY (!scanner.isOptionActive (threshold));
   scanner.setOptionsByName ({{SANE_NAME_THRESHOLD, "200"}, {"ald", "off"}});
   QCOMPARE (scanner.saneWordValue (ald), 0);

   // setting the mode first makes it active, so it is set too
   scanner.setOptionsByName ({{SANE_NAME_SCAN_MODE,
                               SANE_VALUE_SCAN_MODE_LINEART},
                              {SANE_NAME_THRESHOLD, "200"}});
   QVERIFY (scanner.isOptionActive (threshold));
   QCOMPARE (scanner.saneWordValue (threshold), 200);

   // the settings come out as elements, each with its type
   QDomDocument doc ("test");
   QDomElement ele = doc.createElement ("sane_device");

   ele.setAttribute ("username", "test");
   scanner.settingsDomElement (doc, ele);

   QMap<QString, QDomElement> opts;
   QDomNodeList list = ele.elementsByTagName ("sane_option");

   for (int i = 0; i < list.count (); i++)
      opts[list.item (i).toElement ().attribute ("name")]
         = list.item (i).toElement ();
   QCOMPARE (opts[SANE_NAME_SCAN_RESOLUTION].attribute ("value"),
             QString ("150"));
   QCOMPARE (opts[SANE_NAME_SCAN_RESOLUTION].attribute ("type"),
             QString::number (SANE_TYPE_INT));
   QCOMPARE (opts[SANE_NAME_SCAN_MODE].attribute ("value"),
             QString (SANE_VALUE_SCAN_MODE_LINEART));
   QCOMPARE (opts[SANE_NAME_SCAN_MODE].attribute ("type"),
             QString::number (SANE_TYPE_STRING));
   QCOMPARE (opts[SANE_NAME_THRESHOLD].attribute ("value"), QString ("200"));
   QCOMPARE (opts["ald"].attribute ("value"), QString ("0"));

   // read-only sensors and inactive options are left out
   QVERIFY (!opts.contains (SANE_NAME_EMAIL));
   QVERIFY (!opts.contains ("compression-arg"));

   // they match what settings() gives
   QMap<QString, QString> settings = scanner.settings ();

   QCOMPARE (opts.keys (), settings.keys ());
   for (auto it = settings.cbegin (); it != settings.cend (); ++it)
      QCOMPARE (opts[it.key ()].attribute ("value"), it.value ());
}


/* Answer the login prompt once it is up: fill it in and press OK, or press
   Cancel if no user is given, noting what it said */
static void answerLogin (const QString &user, const QString &pass,
                         QString *said)
{
   QTimer::singleShot (0, [=] {
      QDialog *dialog = qobject_cast<QDialog *> (
         QApplication::activeModalWidget ());

      QVERIFY (dialog);
      for (QLabel *label : dialog->findChildren<QLabel *> ())
         *said += label->text ();
      if (user.isEmpty ())
         {
         dialog->reject ();
         return;
         }
      dialog->findChild<QLineEdit *> ("user")->setText (user);
      dialog->findChild<QLineEdit *> ("password")->setText (pass);
      dialog->accept ();
   });
}


void TestQscanner::testLogin()
{
   QTemporaryDir home;
   QByteArray old_home = qgetenv ("HOME");
   char user[SANE_MAX_USERNAME_LEN];
   char pass[SANE_MAX_PASSWORD_LEN];
   QString said;

   bool headless = utilHeadless ();

   // put things back however the test ends
   auto restore = qScopeGuard ([=] {
      utilSetHeadless (headless);
      qputenv ("HOME", old_home);
   });

   QVERIFY (home.isValid ());
   qputenv ("HOME", home.path ().toUtf8 ());

   // the prompts are only shown when there is someone to see them
   utilSetHeadless (false);
   QVERIFY (QDir (home.path ()).mkpath (".sane"));

   // no file, so the user is asked; a back end taking a hash gets one
   answerLogin ("bob", "c", &said);
   QScanner::qis_authorization ("net:host:fujitsu$MD5$ab", user, pass);
   QVERIFY (!QScanner::msAuthorizationCancelled);
   QCOMPARE (QString (user), QString ("bob"));
   QCOMPARE (QString (pass),
             QString ("$MD5$900150983cd24fb0d6963f7d28e17f72"));
   QVERIFY (said.contains ("net:host:fujitsu"));
   QVERIFY (!said.contains ("others on the network"));

   // one taking the password as it is says so
   said.clear ();
   answerLogin ("bob", "plain", &said);
   QScanner::qis_authorization ("net:host:fujitsu", user, pass);
   QCOMPARE (QString (pass), QString ("plain"));
   QVERIFY (said.contains ("others on the network"));

   // the user may cancel
   answerLogin (QString (), QString (), &said);
   QScanner::qis_authorization ("net:host:fujitsu", user, pass);
   QVERIFY (QScanner::msAuthorizationCancelled);

   // the file gives the login for a device whose name it starts
   QFile file (home.path () + "/.sane/pass");

   QVERIFY (file.open (QIODevice::WriteOnly));
   file.write ("carol:other:net:otherhost\n"
               "alice:secret:net:host:fujitsu\n");
   file.close ();
   QVERIFY (file.setPermissions (QFile::ReadOwner | QFile::WriteOwner));
   QScanner::qis_authorization ("net:host:fujitsu:fi-8170", user, pass);
   QVERIFY (!QScanner::msAuthorizationCancelled);
   QCOMPARE (QString (user), QString ("alice"));
   QCOMPARE (QString (pass), QString ("secret"));
   QScanner::qis_authorization ("net:host:fujitsu$MD5$ab", user, pass);
   QCOMPARE (QString (pass), "$MD5$" + QCryptographicHash::hash (
      "absecret", QCryptographicHash::Md5).toHex ());

#ifndef Q_OS_WIN
   // but not if others can read it, which the user is told about
   QVERIFY (file.setPermissions (QFile::ReadOwner | QFile::WriteOwner |
                                 QFile::ReadOther));
   said.clear ();
   QTimer::singleShot (0, [&] {
      QMessageBox *box = qobject_cast<QMessageBox *> (
         QApplication::activeModalWidget ());

      QVERIFY (box);
      said = box->text ();
      answerLogin ("dave", "x", &said);
      box->accept ();
   });
   QScanner::qis_authorization ("net:host:fujitsu", user, pass);
   QVERIFY (said.contains ("chmod 600"));
   QCOMPARE (QString (user), QString ("dave"));
#endif

   // with no one to ask, the login is cancelled
   QVERIFY (file.remove ());
   utilSetHeadless (true);
   QTest::ignoreMessage (QtWarningMsg,
                         "Scanner \"net:host:fujitsu\" needs a login");
   QScanner::qis_authorization ("net:host:fujitsu", user, pass);
   QVERIFY (QScanner::msAuthorizationCancelled);
}


/* Drive a real GUI scan (shown window, live preview and thumbnails) and
   time how fast pages arrive, to compare the GUI path with headless.
   Device-gated; PAPERMAN_TEST_PAGES sets the count, PAPERMAN_TEST_AUTOSIZE
   turns auto-size on */
void TestQscanner::testScanGuiTiming()
{
   const char *dev = getenv ("PAPERMAN_TEST_DEVICE");
   if (!dev)
      QSKIP ("set PAPERMAN_TEST_DEVICE");
   ensureXmlConfig ();
   int pages = getenv ("PAPERMAN_TEST_PAGES")
      ? atoi (getenv ("PAPERMAN_TEST_PAGES")) : 20;
   const char *asenv = getenv ("PAPERMAN_TEST_AUTOSIZE");
   bool autosize = asenv && asenv[0];

   /* open the scanner from config without a chooser dialog, but keep the
      window shown so the preview and thumbnails still render */
   utilSetHeadless (true);

   QTemporaryDir repo;
   QVERIFY (repo.isValid ());

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();
   QVERIFY (!desktop->addDir (repo.path ()));
   Desktopmodel *model = desktop->getModel ();
   me.resize (1024, 768);
   me.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&me));
   QString path = repo.path ();
   if (path.endsWith ("/"))
      path.chop (1);
   QModelIndex repo_ind = desktop->getDirIndex (path + "/");
   QVERIFY (repo_ind.isValid ());

   Mainwidget *main = Mainwidget::singleton ();
   QVERIFY (main);
   /* the widget loaded the real config file, so set the device now */
   QString old_dev = xmlConfig->stringValue ("LAST_DEVICE", QString ());
   int old_single = xmlConfig->intValue ("SCAN_SINGLE");
   xmlConfig->setStringValue ("LAST_DEVICE", dev);
   xmlConfig->setIntValue ("SCAN_SINGLE", pages);
   QMap<QString, QString> opt;
   opt["resolution"] = "300";
   opt["mode"] = "Color";
   opt["source"] = "ADF Duplex";
   if (autosize)
      opt["auto-size"] = "yes";
   main->setScanOptions (opt);

   QElapsedTimer timer;
   QList<qint64> stamps;
   connect (model, &Desktopmodel::newScannedPage, this,
            [&] (const QString &, bool) { stamps << timer.elapsed (); });

   timer.start ();
   main->scanInto (repo_ind);          // returns when the batch is done

   if (getenv ("DUMP_PNG"))
      {
      QTest::qWait (300);
      me.grab ().save (getenv ("DUMP_PNG"));
      }
   QVERIFY2 (stamps.size () >= 2, qPrintable (QString ("only %1 pages")
                                              .arg (stamps.size ())));
   QList<qint64> gaps;
   for (int i = 1; i < stamps.size (); i++)
      gaps << stamps[i] - stamps[i - 1];
   std::sort (gaps.begin (), gaps.end ());
   qint64 total = stamps.last () - stamps.first ();
   qDebug ("GUI scan %s: %d pages, %lld ms total, %lld ms/page mean, "
           "min %lld median %lld max %lld",
           autosize ? "auto-size" : "fixed", (int) stamps.size (),
           (long long) total, (long long) (total / (stamps.size () - 1)),
           (long long) gaps.first (),
           (long long) gaps[gaps.size () / 2], (long long) gaps.last ());

   utilSetHeadless (false);
   xmlConfig->setStringValue ("LAST_DEVICE", old_dev);
   xmlConfig->setIntValue ("SCAN_SINGLE", old_single);
}


void TestQscanner::testPscanDialogGone()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions *dialog = new ScannerOptions (&scanner, 0);
   QPointer<PaperSizes> sizes = new PaperSizes (&scanner);
   Pscan pscan;

   pscan.setSizes (sizes);
   pscan.setScanDialog (dialog);
   pscan.scannerChanged (&scanner);
   QVERIFY (pscan.pageSize->count ());

   /* the sizes go with the dialog, as when another scanner is chosen; the
      panel then asks for the sizes again, and must not ask the ones which
      have gone */
   delete dialog;
   delete sizes;
   QVERIFY (!sizes);
   pscan.setScanDialog (nullptr);
}


void TestQscanner::testAutoSizePanel()
{
   const char *dev = testDevice ();
   if (!dev)
      QSKIP ("set PAPERMAN_TEST_DEVICE to a scanner with auto-size");
   ensureXmlConfig ();
   QScanner *scanner = new QScanner;
   scanner->setDeviceName (dev);
   QVERIFY (scanner->openDevice ());
   ScannerOptions *dlg = new ScannerOptions (scanner, 0);
   if (!scanner->hasAutoSize ())
      QSKIP ("scanner has no auto-size option");
   Pscan panel (0);
   QCheckBox *box = panel.findChild<QCheckBox *> ("autosize");
   QVERIFY (box);
   QVERIFY (box->isHidden ());          // hidden until a scanner is known
   panel.setScanDialog (dlg);
   panel.scannerChanged (scanner);
   QVERIFY2 (!box->isHidden (), "auto-size box stayed hidden");
}


/* Auto-size, when the backend offers it, must round-trip through the
   scan dialog and disable the manual scan-area options. Runs only when
   PAPERMAN_TEST_DEVICE names a scanner that supports it */
void TestQscanner::testAutoSize()
{
   const char *dev = getenv ("PAPERMAN_TEST_DEVICE");
   if (!dev)
      QSKIP ("set PAPERMAN_TEST_DEVICE to a scanner with auto-size");
   ensureXmlConfig ();
   QScanner *scanner = new QScanner;
   scanner->setDeviceName (dev);
   QVERIFY (scanner->openDevice ());
   ScannerOptions dlg (scanner, 0);
   if (!scanner->hasAutoSize ())
      QSKIP ("scanner has no auto-size option");
   QVERIFY (!scanner->autoSize ());
   QVERIFY (scanner->setAutoSize (true));
   QVERIFY (scanner->autoSize ());
   if (getenv ("DUMP_PNG"))
      {
      dlg.show ();
      QTest::qWait (200);
      dlg.grab ().save (getenv ("DUMP_PNG"));
      }
   /* the scan-area options should now be inactive */
   int tlx = -1;
   for (int i = 1; i < scanner->optionCount (); i++)
      {
      SANE_String_Const nm = scanner->getOptionName (i);
      if (nm && !strcmp (nm, SANE_NAME_SCAN_TL_X))
         tlx = i;
      }
   QVERIFY (tlx > 0);
   QVERIFY (!scanner->isOptionActive (tlx));
   QVERIFY (scanner->setAutoSize (false));
   QVERIFY (!scanner->autoSize ());
   QVERIFY (scanner->isOptionActive (tlx));
}


/* The option window shows the panel's settings first, then the rest in
   the scanner's groups, folded, without a setting shown twice */
void TestQscanner::testOptionDialogLayout()
{
   ensureXmlConfig ();
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   QScanner scanner;
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   QVERIFY (scanner.getGroupCount () > 0);

   QSettings ().remove ("scanneroptions");
   ScannerOptions dlg (&scanner, 0);
   dlg.show ();
   QTest::qWait (200);
   if (getenv ("DUMP_PNG"))
      dlg.grab ().save (getenv ("DUMP_PNG"));

   QVERIFY (dlg.groupOpen ("Main"));
   for (int opt : scanner.mainOptions ())
      {
      QString name = scanner.getOptionName (opt);
      QWidget *row = dlg.rowFor (name);

      QVERIFY2 (row, qPrintable (name));
      if (scanner.isOptionActive (opt))
         QVERIFY2 (row->isVisible (), qPrintable (name));
      }

   // just once each
   QStringList names;

   for (int opt = 1; opt < scanner.optionCount (); opt++)
      if (scanner.getOptionType (opt) != SANE_TYPE_GROUP)
         names << scanner.getOptionName (opt);
   names.removeDuplicates ();
   for (const QString &name : names)
      QCOMPARE (dlg.findChildren<QWidget *> ().count (dlg.rowFor (name)), 1);

   // the scanner's groups start folded and open when asked
   QString group = scanner.getGroupTitle (scanner.getGroupCount ());

   QVERIFY (!dlg.groupOpen (group));
   dlg.setGroupOpen (group, true);
   QVERIFY (dlg.groupOpen (group));

   if (getenv ("DUMP_PNG"))
      {
      for (int i = 1; i <= scanner.getGroupCount (); i++)
         dlg.setGroupOpen (scanner.getGroupTitle (i), true);
      dlg.resize (560, 1400);
      QTest::qWait (200);
      dlg.grab ().save (QString (getenv ("DUMP_PNG")) + "-open.png");
      }
   QScrollArea *sa = dlg.findChild<QScrollArea *> ();
   QVERIFY (sa && sa->widget ());
   QTRY_VERIFY2 (sa->widget ()->width () <= sa->viewport ()->width (),
                 qPrintable (QString ("content %1 wide, viewport %2")
                             .arg (sa->widget ()->width ())
                             .arg (sa->viewport ()->width ())));
   QSettings ().remove ("scanneroptions");
}


void TestQscanner::testReconnectKeepsOpen()
{
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   QVERIFY (scanner.reconnect ());
   QVERIFY (scanner.isOpen ());
   // option cache is refreshed during reconnect, so getters still work
   QCOMPARE (scanner.xResolutionDpi (), 300);
}


void TestQscanner::testReapplyDpiAfterReconnect()
{
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   // Set DPI to a non-default value. reconnect() now snapshots and
   // restores state so the value should still be there afterwards.
   scanner.setDpi (400);
   QCOMPARE (scanner.xResolutionDpi (), 400);

   QVERIFY (scanner.reconnect ());
   QCOMPARE (scanner.xResolutionDpi (), 400);

   // Subsequent explicit setDpi must also still work.
   scanner.setDpi (300);
   QCOMPARE (scanner.xResolutionDpi (), 300);
}


void TestQscanner::testDialogFollowsPanel()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   scanner.setDpi (300);

   ScannerOptions dialog (&scanner, 0);
   QSpinBox *res = qobject_cast<QSpinBox *> (
      dialog.editorFor (SANE_NAME_SCAN_RESOLUTION));

   if (!res)
      QSKIP ("the scanner's resolution is not a whole number");

   QScanControl ctl;
   PaperSizes sizes (&scanner);

   ctl.setScanner (&scanner);
   ctl.setDialog (&dialog);
   QVERIFY (!ctl.settable ());
   ctl.setSizes (&sizes);
   QVERIFY (ctl.settable ());

   // hidden, it catches up when shown
   ctl.setDpi (400);
   QCOMPARE (scanner.xResolutionDpi (), 400);
   dialog.show ();
   QCOMPARE (res->value (), 400);

   // showing, it follows straight away
   ctl.setDpi (200);
   QCOMPARE (scanner.xResolutionDpi (), 200);
   QCOMPARE (res->value (), 200);
   dialog.hide ();
}


void TestQscanner::testSetFormat()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   QSignalSpy warn (&scanner, &QScanner::signalWarning);

   scanner.setFormat (QScanner::grey, true);
   QCOMPARE (scanner.format (), QScanner::grey);
   QCOMPARE (warn.size (), 1);
   bool jpeg = warn.last ().at (0).toString ().isEmpty ();
   QCOMPARE (scanner.compression (), jpeg);

   // JPEG is only for grey and colour
   scanner.setFormat (QScanner::mono, true);
   QCOMPARE (scanner.format (), QScanner::mono);
   QVERIFY (!scanner.compression ());
   QVERIFY (warn.last ().at (0).toString ().isEmpty ());

   scanner.setFormat (QScanner::colour, false);
   QCOMPARE (scanner.format (), QScanner::colour);
   QVERIFY (!scanner.compression ());
   QVERIFY (warn.last ().at (0).toString ().isEmpty ());
}


void TestQscanner::testHoldWhileScanning()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   if (!Fakescan::available ())
      QSKIP ("needs the fake scanner, to start a scan without paper");
   loadLetter ();
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   scanner.setDpi (300);
   scanner.setFormat (QScanner::colour);

   QSignalSpy done (&scanner, &QScanner::signalPendingDone);

   QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
   QVERIFY (scanner.isScanning ());

   // the back end is not told anything while it scans
   int bright = scanner.findOption (SANE_NAME_BRIGHTNESS);

   scanner.setDpi (200);
   scanner.setFormat (QScanner::grey);
   scanner.setDpi (400);
   if (bright != -1)
      scanner.setOptionsByName ({{SANE_NAME_BRIGHTNESS, "10"}});
   QCOMPARE (scanner.xResolutionDpi (), 300);
   QCOMPARE (scanner.format (), QScanner::colour);
   QCOMPARE (done.size (), 0);

   // but is once the scan is over, the last change winning
   scanner.cancel ();
   QCOMPARE (scanner.xResolutionDpi (), 400);
   QCOMPARE (scanner.format (), QScanner::grey);
   if (bright != -1)
      QCOMPARE (scanner.saneWordValue (bright), 10);
   QCOMPARE (done.size (), 1);

   // with nothing held, nothing more is said
   loadLetter ();
   QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
   scanner.cancel ();
   QCOMPARE (done.size (), 1);
}


void TestQscanner::testScanDialogRebuildAfterReconnect()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   // Make a dialog and prove it can push settings.
   {
      ScannerOptions dialog (&scanner, 0);
      scanner.setDpi (400);
      QCOMPARE (scanner.xResolutionDpi (), 400);
   }

   // Reconnect preserves settings via the QScanner snapshot.
   QVERIFY (scanner.reconnect ());
   QCOMPARE (scanner.xResolutionDpi (), 400);

   // A freshly-built dialog can be created against the reconnected
   // scanner without crashing - that's the rebuild-on-reconnect contract.
   ScannerOptions rebuilt (&scanner, 0);
   Q_UNUSED (rebuilt);
}


void TestQscanner::testStaleScanDialogAfterReconnect()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   scanner.setDpi (400);
   QCOMPARE (scanner.xResolutionDpi (), 400);

   // Reconnect preserves the setting via the QScanner snapshot, so we no
   // longer need the dialog to push it back.
   QVERIFY (scanner.reconnect ());
   QCOMPARE (scanner.xResolutionDpi (), 400);

   // After reconnect the stale dialog still references the QScanner; it
   // doesn't crash to keep using it (the rebuild is a precaution, not a
   // hard requirement now that QScanner preserves its own state).
   Q_UNUSED (dialog);
}


void TestQscanner::testPscanControls()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);

   /* setting a lower resolution must not snap to the maximum; this
      used to fail because changing a slider's range pushed the clamped
      slider position to the scanner */
   scanner.setDpi (200);
   QCOMPARE (scanner.xResolutionDpi (), 200);
   QCOMPARE (scanner.yResolutionDpi (), 200);

   Pscan pscan;
   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);

   // The scanner controls should be available
   QVERIFY (pscan.res->isEnabled ());
   QVERIFY (pscan.duplex->isEnabled ());

   // Choosing a resolution from the combo reaches the scanner
   pscan.res_activated (0);
   QCOMPARE (scanner.xResolutionDpi (), 200);
   pscan.res_activated (2);
   QCOMPARE (scanner.xResolutionDpi (), 400);
   pscan.res_activated (1);
   QCOMPARE (scanner.xResolutionDpi (), 300);

   // Clicking the duplex checkbox toggles duplex scanning
   bool was_duplex = scanner.duplex ();
   QTest::mouseClick (pscan.duplex, Qt::LeftButton);
   QCOMPARE (scanner.duplex (), !was_duplex);
   QTest::mouseClick (pscan.duplex, Qt::LeftButton);
   QCOMPARE (scanner.duplex (), was_duplex);
}


void TestQscanner::testPscanPaperToggle()
{
   ensureXmlConfig ();
   /* the paper sizes are handed to the scanner the other way round when
      the sheets are fed sideways, so pin the feed: this test is about
      the sizes themselves */
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);

   Pscan pscan;
   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   PaperSizes *pv = &sizes;
   if (pv->letter () == -1 || pv->legal () == -1)
      QSKIP ("scanner does not offer both Letter and Legal sizes");

   QString legalName = pv->name (pv->legal ());
   QString letterName = pv->name (pv->letter ());

   /* Toggle repeatedly and check the scan area the scanner actually ends up
      with. This used to get stuck on the first size chosen: the combo changed
      but the scanner's bottom-right y stayed put, so a Letter scan came out
      Legal-length (or vice versa). */
   QMap<QString, double> bryForName;
   QString prev;
   for (int i = 0; i < 6; i++)
   {
      pscan.toggleLetter ();
      QString name = pscan.pageSize->currentText ();
      double bry = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ()));

      // each toggle must actually switch the shown size
      QVERIFY (name != prev);
      prev = name;

      // the same paper size must always give the same scan height
      if (bryForName.contains (name))
         QVERIFY2 (qAbs (bryForName[name] - bry) < 1.0,
            "scan height changed for an unchanged paper size");
      else
         bryForName[name] = bry;
   }

   // We should have seen exactly the two sizes, and Legal (356mm) must scan
   // clearly taller than Letter (279mm) - before the fix both stayed equal
   QCOMPARE (bryForName.size (), 2);
   QVERIFY (bryForName.contains (legalName));
   QVERIFY (bryForName.contains (letterName));
   QVERIFY (bryForName[legalName] > bryForName[letterName] + 50.0);
}


/* Sheets fed sideways go through with the page's height across the
   scanner, so the size the user picks describes the page and has to
   reach the scanner the other way round. Letter fed sideways must give
   a scan area 11 inches across and 8.5 down, not the reverse */
void TestQscanner::testPscanPaperSideways()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;
   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   PaperSizes *pv = &sizes;
   if (pv->letter () == -1)
      QSKIP ("scanner does not offer a Letter size");

   int letter = pv->letter ();
   double upright_x, upright_y, sideways_x, sideways_y;

   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);
   pscan.selectSize (letter);
   upright_x = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ()));
   upright_y = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ()));

   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 2);
   pscan.selectSize (letter);
   sideways_x = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ()));
   sideways_y = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ()));
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   /* Upright, Letter is taller than it is wide. Fed sideways the page's
      width becomes the length of the scan, so the scan must get shorter
      by that much. The width should grow to the page's height to match,
      but a scanner too narrow to take the page lengthways caps it, as
      an fi-8170 does, so only the length is checked here */
   QVERIFY2 (upright_y > upright_x, "Letter upright should be taller than wide");
   QVERIFY2 (qAbs (sideways_y - upright_x) < 2.0,
             "fed sideways, the scan length should be the page's width");
   QVERIFY2 (sideways_y < upright_y - 20.0,
             "fed sideways, the scan should be shorter than upright");
   QVERIFY2 (sideways_x >= upright_x - 2.0,
             "fed sideways, the scan should be no narrower than upright");

   /* A page narrow enough to go across the scanner either way, such as
      A5, has to be scanned whole when fed sideways: across, its height,
      not the square the upright window turned round would give, which
      cut the foot off every page */
   int a5 = -1;

   for (int i = 0; !pv->name (i).isEmpty (); i++)
      if (pv->name (i).startsWith ("A5"))
         a5 = i;
   QVERIFY (a5 != -1);
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 2);
   pscan.selectSize (a5);
   sideways_x = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ()));
   sideways_y = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ()));
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);
   QVERIFY2 (qAbs (sideways_x - 210) < 2.0 && qAbs (sideways_y - 148) < 2.0,
             qPrintable (QString ("A5 fed sideways gives a window %1 x %2mm")
                         .arg (sideways_x).arg (sideways_y)));
}


void TestQscanner::testReconnectPreservesSettings()
{
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   // Set non-default values directly via QScanner.
   scanner.setDpi (400);
   QCOMPARE (scanner.xResolutionDpi (), 400);
   scanner.setBrightness (17);
   scanner.setContrast (-9);

   /* the geometry options too: a Legal-length page and scan window,
      plus a small top margin, must survive the reconnect */
   int pageHeight = scanner.findOption ("page-height");
   int bry = scanner.getBryOption ();
   int tly = scanner.findOption (SANE_NAME_SCAN_TL_Y);
   QVERIFY (pageHeight != -1);
   QVERIFY (bry != -1);
   QVERIFY (tly != -1);
   SANE_Word legal = SANE_FIX (355.6);
   SANE_Word margin = SANE_FIX (5.0);
   scanner.setOption (pageHeight, &legal);
   scanner.setOption (bry, &legal);
   scanner.setOption (tly, &margin);

   /* the backend stores millimetres in scanner units, so read-backs
      can be a fraction of a millimetre off */
   auto nearMm = [&](int opt, SANE_Word want) {
      return qAbs (SANE_UNFIX (scanner.saneWordValue (opt))
                   - SANE_UNFIX (want)) < 0.1;
   };
   QVERIFY (nearMm (pageHeight, legal));

   /* a string option stands in for things like the Fujitsu's buffer
      mode, which no hand-picked restore list would ever cover. The
      scanner only compresses a colour or grey page, so ask for colour */
   int mode = scanner.findOption (SANE_NAME_SCAN_MODE);
   char colour[] = SANE_VALUE_SCAN_MODE_COLOR;
   QVERIFY (mode != -1);
   scanner.setOption (mode, colour);
   int compress = scanner.findOption ("compression");
   QVERIFY (compress != -1);
   char jpegName[] = "JPEG";
   scanner.setOption (compress, jpegName);
   QCOMPARE (scanner.saneStringValue (compress), QString ("JPEG"));

   // After reconnect the settings should still be there, without any
   // explicit reapply by the caller.
   QVERIFY (scanner.reconnect ());
   QCOMPARE (scanner.xResolutionDpi (), 400);
   QCOMPARE (scanner.yResolutionDpi (), 400);
   QCOMPARE (scanner.getBrightness (), 17);
   QCOMPARE (scanner.getContrast (), -9);

   /* option numbers may have moved on the fresh handle; look the
      geometry up again by name */
   pageHeight = scanner.findOption ("page-height");
   bry = scanner.getBryOption ();
   tly = scanner.findOption (SANE_NAME_SCAN_TL_Y);
   QVERIFY (nearMm (pageHeight, legal));
   QVERIFY (nearMm (bry, legal));
   QVERIFY (nearMm (tly, margin));
   compress = scanner.findOption ("compression");
   QCOMPARE (scanner.saneStringValue (compress), QString ("JPEG"));
}


/* Sheets fed sideways go through with the page's height across the
   scanner, so a scan turns the scan window round. What the scanner
   holds afterwards is saved with the device and used by the next scan,
   so the window has to be put back: a scanner too narrow to take the
   page lengthways caps the width, and the page's length goes with it,
   after which an upright page is cut off at the foot */
void TestQscanner::testSidewaysPageSizeRestored()
{
   ensureXmlConfig ();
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

   if (!testDevice ())
      QSKIP (NO_SCANNER);
   Scansettings settings (1, testDevice ());

   settings.setSideways (2);
   loadLetter ();

   QVERIFY (main->ensureScanner ());
   QScanner *scanner = main->_scanner;
   QVERIFY (scanner);

   int wnum = scanner->findOption ("page-width");
   int hnum = scanner->findOption ("page-height");
   int brx = scanner->getBrxOption ();
   int bry = scanner->getBryOption ();
   QVERIFY (wnum != -1 && hnum != -1 && brx != -1 && bry != -1);

   // an upright Letter page, as the user would have set it up
   SANE_Word wide = SANE_FIX (215.9);
   SANE_Word tall = SANE_FIX (279.4);
   scanner->setOption (wnum, &wide);
   scanner->setOption (hnum, &tall);
   scanner->setOption (brx, &wide);
   scanner->setOption (bry, &tall);

   SANE_Word was_w = scanner->saneWordValue (wnum);
   SANE_Word was_h = scanner->saneWordValue (hnum);
   SANE_Word was_brx = scanner->saneWordValue (brx);
   SANE_Word was_bry = scanner->saneWordValue (bry);
   QVERIFY2 (was_h > was_w, "Letter upright should be taller than wide");

   main->scanInto (repo_ind);

   /* the scan really was turned round: fed on its side the page is as
      long as the paper is wide, well short of the 11in it stands when
      it is upright (the width cannot grow to match on a scanner too
      narrow to take the page lengthways, as this one is) */
   QStringList stacks = QDir (path).entryList (QStringList () << "*.max",
                                               QDir::Files);
   QCOMPARE (stacks.size (), 1);
   Filemax max (path + "/", stacks [0], nullptr);
   QVERIFY (!max.load ());
   QSize size, true_size;
   int bpp, image_size, compressed_size;
   QDateTime when;
   QVERIFY (!max.getImageInfo (0, size, true_size, bpp, image_size,
                               compressed_size, when));
   QVERIFY2 (size.height () < 10 * scanner->yResolutionDpi (),
             qPrintable (QString ("fed sideways the page should be shorter "
                                  "than 10in, got %1x%2 at %3 dpi")
                         .arg (size.width ()).arg (size.height ())
                         .arg (scanner->yResolutionDpi ())));

   /* look the options up again, since the scan may have been through a
      reconnect and the numbers with it */
   wnum = scanner->findOption ("page-width");
   hnum = scanner->findOption ("page-height");
   brx = scanner->getBrxOption ();
   bry = scanner->getBryOption ();
   QCOMPARE (scanner->saneWordValue (wnum), was_w);
   QCOMPARE (scanner->saneWordValue (hnum), was_h);
   QCOMPARE (scanner->saneWordValue (brx), was_brx);
   QCOMPARE (scanner->saneWordValue (bry), was_bry);

   utilSetHeadless (false);
}


/* A window as wide as the scanner takes, such as Full size, is the
   scanner's own reach, not a page on its side. A scan with a sideways
   feed turned it round all the same, putting its length across the
   scanner, which capped it at its width: a square window, which a
   longer sheet ran past, and the scanner called that a jam */
void TestQscanner::testSidewaysFullWidthKept()
{
   ensureXmlConfig ();
   utilSetHeadless (true);

   Mainwindow me;
   Mainwidget *main = Mainwidget::singleton ();
   QVERIFY (main);

   if (!testDevice ())
      QSKIP (NO_SCANNER);
   Scansettings settings (1, testDevice ());

   settings.setSideways (2);
   QVERIFY (main->ensureScanner ());
   QScanner *scanner = main->_scanner;
   QVERIFY (scanner);

   int wnum = scanner->findOption ("page-width");
   int hnum = scanner->findOption ("page-height");
   int brx = scanner->getBrxOption ();
   int bry = scanner->getBryOption ();
   QVERIFY (wnum != -1 && hnum != -1 && brx != -1 && bry != -1);

   // as wide as the scanner takes, and longer than any paper
   SANE_Word wide = scanner->getRangeMax (wnum);
   SANE_Word tall = qMin (scanner->getRangeMax (hnum), SANE_FIX (600.0));

   scanner->setOption (wnum, &wide);
   scanner->setOption (hnum, &tall);
   scanner->setOption (brx, &wide);
   scanner->setOption (bry, &tall);

   SANE_Word was_w = scanner->saneWordValue (wnum);
   SANE_Word was_h = scanner->saneWordValue (hnum);
   SANE_Word was_brx = scanner->saneWordValue (brx);
   SANE_Word was_bry = scanner->saneWordValue (bry);
   QVERIFY2 (was_h > was_w, "the window should be longer than it is wide");

   main->applySidewaysPageSize ();
   QCOMPARE (scanner->saneWordValue (wnum), was_w);
   QCOMPARE (scanner->saneWordValue (hnum), was_h);
   QCOMPARE (scanner->saneWordValue (brx), was_brx);
   QCOMPARE (scanner->saneWordValue (bry), was_bry);
   main->restorePageSize ();

   utilSetHeadless (false);
}


/* The panel shows a paper size from the moment it is built, while the
   scanner holds whatever window was saved with the device, which may be
   from another session, another scanner, or one turned round for sheets
   fed sideways. The two are brought together when the panel is built.

   Only then: a window set by hand in the options dialog is the user's
   own, and a scan must use it rather than putting the panel's size back */
void TestQscanner::testPanelPageSizeApplied()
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

   if (!testDevice ())
      QSKIP (NO_SCANNER);
   Scansettings settings (1, testDevice ());

   loadLetter ();
   QVERIFY (main->ensureScanner ());
   QScanner *scanner = main->_scanner;
   QVERIFY (scanner);

   int hnum = scanner->findOption ("page-height");
   int bry = scanner->getBryOption ();
   QVERIFY (hnum != -1 && bry != -1);

   /* the window the scanner was left holding, too short for the page
      the panel is about to show */
   SANE_Word squat = SANE_FIX (150.0);

   scanner->setOption (hnum, &squat);
   scanner->setOption (bry, &squat);

   // opens the scan panel, as the user would
   main->pscan ();
   QVERIFY (main->_pscan && main->_sizes);

   // the size the panel shows has reached the scanner
   bry = scanner->getBryOption ();
   QVERIFY2 (SANE_UNFIX (scanner->saneWordValue (bry)) > 200.0,
             qPrintable (QString ("the window is still %1mm, so the size "
                                  "the panel shows never reached the "
                                  "scanner")
                         .arg (SANE_UNFIX (scanner->saneWordValue (bry)))));

   /* now the user sets a window by hand, as the options dialog does.
      A scan must use it: putting the panel's size back would throw
      away what was asked for */
   hnum = scanner->findOption ("page-height");
   scanner->setOption (hnum, &squat);
   scanner->setOption (bry, &squat);

   main->scanInto (repo_ind);

   QStringList stacks = QDir (path).entryList (QStringList () << "*.max",
                                               QDir::Files);
   QCOMPARE (stacks.size (), 1);
   Filemax max (path + "/", stacks [0], nullptr);
   QVERIFY (!max.load ());
   QSize size, true_size;
   int bpp, image_size, compressed_size;
   QDateTime when;

   /* say what the stack holds if this goes wrong: a scan which left no
      pages behind, or a file still half-written, look the same from
      the error that getImageInfo gives back */
   QVERIFY2 (max.pagecount () == 1,
             qPrintable (QString ("the scan left %1 pages in %2, %3 bytes")
                         .arg (max.pagecount ()).arg (stacks [0])
                         .arg (QFileInfo (path + "/" + stacks [0]).size ())));
   QVERIFY (!max.getImageInfo (0, size, true_size, bpp, image_size,
                               compressed_size, when));

   int want = (int)(150.0 / 25.4 * scanner->yResolutionDpi ());

   QVERIFY2 (qAbs (size.height () - want) < want / 10,
             qPrintable (QString ("the page is %1 lines: the scan wanted "
                                  "%2, for the 150mm window set by hand")
                         .arg (size.height ()).arg (want)));

   utilSetHeadless (false);
}


/* A scanner which can straighten a sheet and cut the page down to it
   does that better than anything which can be done to the page
   afterwards, at the cost of reading each page in full before passing
   it on. The panel offers it where the scanner has it and says nothing
   where it does not, and the page size is the scanner's business while
   it is on */
/* A scan which stops for a misfeed waits for the user to say that the
   paper path is clear. The scanner's own Scan button says that, but it
   is not always within reach, so the Scan button in the panel says it
   too: while the scan waits it is offered again, and means carry on
   rather than start another scan */

/* A scanner may give a page no width, as one did for a paper size it
   could not take. There is nothing to scan, so the scan must say so and
   stop: it divided by the width and crashed */
void TestQscanner::testScanNoWidth()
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

   // only the fake scanner can be told to do this
   if (!Fakescan::available ())
      QSKIP (NO_SCANNER);
   Scansettings settings (1, FAKESCAN_DEVICE);

   loadLetter ();
   QVERIFY (main->ensureScanner ());
   QScanner *scanner = main->_scanner;
   QVERIFY (scanner);

   // a window with no width
   int tlx = scanner->getTlxOption ();
   int brx = scanner->getBrxOption ();
   SANE_Word left = scanner->saneWordValue (tlx);

   scanner->setOption (brx, &left);

   SANE_Parameters params;
   QCOMPARE (scanner->getParameters (&params), SANE_STATUS_GOOD);
   QCOMPARE (params.pixels_per_line, 0);

   QTest::ignoreMessage (QtWarningMsg, QRegularExpression ("^Scan status:"));
   main->scanInto (repo_ind);

   // nothing scanned, and no stack left behind
   QStringList stacks = QDir (path).entryList (QStringList () << "*.max",
                                               QDir::Files);
   QCOMPARE (stacks.size (), 0);
}


void TestQscanner::testPscanResume()
{
   ensureXmlConfig ();
   Pscan pscan;

   // with nothing going on, Scan starts a scan and there is none to stop
   pscan.checkEnabled (false, false);
   QVERIFY (pscan.scan->isEnabled ());
   QVERIFY (!pscan.stop->isEnabled ());

   // while a scan runs there is nothing for Scan to do
   pscan.checkEnabled (true, false);
   QVERIFY (!pscan.scan->isEnabled ());
   QVERIFY (pscan.stop->isEnabled ());

   // while it waits for the scanner to be cleared, Scan means carry on
   pscan.checkEnabled (true, true);
   QVERIFY (pscan.scan->isEnabled ());
   QVERIFY (pscan.stop->isEnabled ());

   // and the scan going on again takes the offer away
   pscan.checkEnabled (true, false);
   QVERIFY (!pscan.scan->isEnabled ());

   /* a scan left waiting for a scanner which stopped answering has it
      still, so there is nothing to scan with, nor to stop */
   pscan.checkEnabled (false, false, true);
   QVERIFY (!pscan.scan->isEnabled ());
   QVERIFY (!pscan.stop->isEnabled ());
   QVERIFY (!pscan.cancel->isEnabled ());
}


/* With the scanner cutting each page down to the sheet, the size the
   user chose is the window it scans within rather than the size a page
   comes out at, so the panel calls it a maximum */

void TestQscanner::testPscanMaxSize()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);

   if (!scanner.hasAutoSize ())
      {
      // nothing crops the page, so the size is the size
      pscan.updateAutoSize ();
      QCOMPARE (pscan.sizeLabel->text (), QString ("Size"));
      QSKIP ("scanner cannot find the size of a sheet itself");
      }

   QVERIFY (setAutoSize (scanner, dialog, false));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.sizeLabel->text (), QString ("Size"));

   QVERIFY (setAutoSize (scanner, dialog, true));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.sizeLabel->text (), QString ("Max size"));

   // and the label is greyed along with the box it belongs to
   QCOMPARE (pscan.sizeLabel->isEnabled (), pscan.pageSize->isEnabled ());

   QVERIFY (setAutoSize (scanner, dialog, false));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.sizeLabel->text (), QString ("Size"));
   QVERIFY (pscan.pageSize->isEnabled ());
   QVERIFY (pscan.sizeLabel->isEnabled ());
}


/* A sheet longer than any paper size, such as a till receipt, is
   scanned into the long size: a window as long as the scanner takes,
   with the scanner ending the page at the foot of the sheet. That is
   only offered while the scanner is doing that, since otherwise every
   page would be the whole length of the window */
/* A scan from the command line with no scanner to be had must say so and
   stop, not wait on a message box which there is no one to close: in CI,
   and on a Mac with no scanner, --scan hung there. Run paperman as it is
   run, with a fresh configuration and a libsane which finds nothing */
void TestQscanner::testHeadlessNoScanner()
{
#ifdef Q_OS_WIN
   /* its settings are in the registry, which another paperman would
      share, and its TWAIN scanners cannot be hidden from it */
   QSKIP("cannot give a second paperman settings of its own on Windows");
#endif
   QTemporaryDir tmp;
   QString home = tmp.path() + "/home";

   QVERIFY(QDir().mkpath(home));
   QVERIFY(QDir().mkpath(tmp.path() + "/sane"));
   QVERIFY(QDir().mkpath(tmp.path() + "/repo/inbox"));

   // everything else as it is, so that it finds what it needs to run
   QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
   env.insert("HOME", home);
   env.insert("XDG_CONFIG_HOME", home + "/.config");
   env.insert("CFFIXED_USER_HOME", home);   // macOS's settings
   env.insert("QT_QPA_PLATFORM", "offscreen");
   env.insert("SANE_CONFIG_DIR", tmp.path() + "/sane");

   QProcess proc;
   proc.setProcessEnvironment(env);
   proc.setProcessChannelMode(QProcess::MergedChannels);
   proc.start(QCoreApplication::applicationFilePath(),
              {"--scan", "--repo", tmp.path() + "/repo", "--dir", "inbox",
               "--device", "nosuch:scanner", "--pages", "1"});
   QVERIFY(proc.waitForStarted());
   bool done = proc.waitForFinished(30000);

   if (!done) {
      proc.kill();
      proc.waitForFinished();
   }
   QByteArray out = proc.readAll();
   QVERIFY2(done, qPrintable("paperman --scan did not finish:\n" + out));
   QVERIFY(proc.exitCode() != 0);
   QVERIFY2(out.contains("No scanner selected"), out.constData());
}


/* On a first run, with no scanner chosen yet, the scan panel starts with
   the default preset, auto at 200dpi; after that it keeps the settings
   last used rather than resetting them every time */
void TestQscanner::testPscanFirstPreset()
{
   ensureXmlConfig();
   QString last = xmlConfig->stringValue("LAST_DEVICE");
   auto restore = qScopeGuard([&] {
      xmlConfig->setStringValue("LAST_DEVICE", last);
   });

   xmlConfig->setStringValue("LAST_DEVICE", "");
   {
      Pscan pscan;

      pscan.setMainwidget(nullptr);
      QCOMPARE(pscan.format->checkedId(), (int)Pscan::AutoId);
      QCOMPARE(pscan.res->currentText().toInt(), 200);
   }

   // with a scanner chosen before, what the panel shows is left alone
   xmlConfig->setStringValue("LAST_DEVICE", "some:scanner");
   {
      Pscan pscan;

      pscan.presetSelect(0);
      pscan.res->setCurrentIndex(2);   // 400dpi, which no preset has
      pscan.setMainwidget(nullptr);
      QCOMPARE(pscan.format->checkedId(), (int)QScanner::mono);
      QCOMPARE(pscan.res->currentText().toInt(), 400);
   }
}


/* A Mac package carries its own SANE, and libsane is pointed at it when
   paperman runs from the bundle; a program not in one is left alone */
void TestQscanner::testBundledSane()
{
   QByteArray conf = qgetenv("SANE_CONFIG_DIR");
   QByteArray path = qgetenv("LD_LIBRARY_PATH");
   auto restore = qScopeGuard([&] {
      qputenv("SANE_CONFIG_DIR", conf);
      qputenv("LD_LIBRARY_PATH", path);
   });
   QTemporaryDir tmp;
   QString contents = tmp.path() + "/Paperman.app/Contents";

   QVERIFY(QDir().mkpath(contents + "/MacOS"));
   QVERIFY(!QScanner::useBundledSane(contents + "/MacOS"));
   QCOMPARE(qgetenv("SANE_CONFIG_DIR"), conf);

   QVERIFY(QDir().mkpath(contents + "/PlugIns/sane"));
   QVERIFY(QDir().mkpath(contents + "/Resources/sane.d"));
   QFile dll(contents + "/Resources/sane.d/dll.conf");
   QVERIFY(dll.open(QIODevice::WriteOnly));
   dll.close();

   qputenv("LD_LIBRARY_PATH", "/somewhere");
   QVERIFY(QScanner::useBundledSane(contents + "/MacOS"));
   QCOMPARE(QString::fromLocal8Bit(qgetenv("SANE_CONFIG_DIR")),
            contents + "/Resources/sane.d");
   QCOMPARE(QString::fromLocal8Bit(qgetenv("LD_LIBRARY_PATH")),
            contents + "/PlugIns/sane:/somewhere");

   /* a snap's, with the user's own configuration first, which libsane
      takes a file from when it has one */
   qputenv("LD_LIBRARY_PATH", "");
   QVERIFY(QScanner::useSaneIn(contents + "/PlugIns/sane",
                               contents + "/Resources/sane.d",
                               tmp.path() + "/user"));
   QCOMPARE(QString::fromLocal8Bit(qgetenv("SANE_CONFIG_DIR")),
            tmp.path() + "/user:" + contents + "/Resources/sane.d");
   QCOMPARE(QString::fromLocal8Bit(qgetenv("LD_LIBRARY_PATH")),
            contents + "/PlugIns/sane");
}


/* Auto is one of the modes: it scans in colour, with paperman storing
   each page without colour as grey or mono, and presets keep it */
void TestQscanner::testPscanAutoMode()
{
   ensureXmlConfig();
   bool was = xmlConfig->boolValue("SCAN_AUTO_COLOUR");
   QSettings qs;
   auto restore = qScopeGuard([&] {
      xmlConfig->setBoolValue("SCAN_AUTO_COLOUR", was);
      qs.remove("preset");
   });

   // choosing it asks for colour pages to be judged, and others do not
   {
      Pscan pscan;

      pscan.on_format_idClicked(Pscan::AutoId);
      QVERIFY(xmlConfig->boolValue("SCAN_AUTO_COLOUR"));
      pscan.on_format_idClicked(QScanner::colour);
      QVERIFY(!xmlConfig->boolValue("SCAN_AUTO_COLOUR"));

      // the standard presets have it, and choosing that one sets it
      int item = pscan.preset->findText("Auto 200dpi duplex");
      QVERIFY(item != -1);
      pscan.presetSelect(item);
      QVERIFY(pscan.autoMode->isChecked());
      QVERIFY(xmlConfig->boolValue("SCAN_AUTO_COLOUR"));
      pscan.presetSelect(0);
      QVERIFY(!pscan.autoMode->isChecked());
      QVERIFY(!xmlConfig->boolValue("SCAN_AUTO_COLOUR"));
   }

   // a preset saved as auto comes back as auto, and one in colour does not
   qs.beginWriteArray("preset");
   qs.setArrayIndex(0);
   qs.setValue("name", "Mine");
   qs.setValue("format", "auto");
   qs.setValue("dpi", 300);
   qs.setValue("duplex", false);
   qs.setArrayIndex(1);
   qs.setValue("name", "Theirs");
   qs.setValue("format", "colour");
   qs.setValue("dpi", 300);
   qs.setValue("duplex", false);
   qs.endArray();
   {
      Pscan pscan;

      QCOMPARE(pscan._presets.size(), 2u);
      QVERIFY(pscan._presets[0]._auto);
      QCOMPARE(pscan._presets[0]._format, QScanner::colour);
      QVERIFY(!pscan._presets[1]._auto);
      QVERIFY(!pscan._presets[0].matches(pscan._presets[1]));
   }

   // a scanner in colour shows as Auto when paperman is to judge the pages
   const char *dev = testDevice();

   if (!dev)
      return;
   QScanner scanner;

   scanner.setDeviceName(dev);
   QVERIFY(scanner.openDevice());
   scanner.setFormat(QScanner::colour);
   for (bool judge : {true, false}) {
      xmlConfig->setBoolValue("SCAN_AUTO_COLOUR", judge);
      ScannerOptions dialog(&scanner, 0);
      Pscan pscan;

      pscan.setScanDialog(&dialog);
      pscan.scannerChanged(&scanner);
      QCOMPARE(pscan.format->checkedId(),
               judge ? (int)Pscan::AutoId : (int)QScanner::colour);
   }
}


/* A preset keeps the paper size, feed, auto-size, straightening,
   brightness and contrast, and can be updated from the panel and renamed.
   One without them means the usual ones */
void TestQscanner::testPscanPresetSettings()
{
   ensureXmlConfig();
   int was_sideways = xmlConfig->intValue("SCAN_SIDEWAYS");
   QSettings qs;
   qs.remove("preset");
   auto restore = qScopeGuard([&] {
      xmlConfig->setIntValue("SCAN_SIDEWAYS", was_sideways);
      qs.remove("preset");
   });
   xmlConfig->setIntValue("SCAN_SIDEWAYS", 0);

   const char *dev = testDevice();

   if (!dev)
      QSKIP(NO_SCANNER);
   QScanner scanner;

   scanner.setDeviceName(dev);
   QVERIFY(scanner.openDevice());
   QString size, usual;
   int bright, min, max;
   {
      ScannerOptions dialog(&scanner, 0);
      Pscan pscan;

      pscan.setScanDialog(&dialog);
      pscan.scannerChanged(&scanner);
      PaperSizes sizes (&scanner);
      pscan.setSizes (&sizes);
      bool has_auto = scanner.hasAutoSize();

      /* the standard presets have none of these, so choosing one gives
         the usual ones */
      pscan.presetSelect(0);
      QCOMPARE(pscan._chosen, 0);
      QVERIFY(pscan._presets[0]._size.isEmpty());
      usual = pscan.pageSize->currentText();
      QCOMPARE(usual, sizes.name(
                         pscan._default_papersize_id));
      QVERIFY(scanner.getRangeExposure(&min, &max));
      QCOMPARE(pscan.bright->value(), (min + max + 1) / 2);
      if (has_auto)
         QVERIFY(!pscan.autosize->isChecked());
      int update = pscan._presets.size() + Preset::update;
      QCOMPARE(pscan.preset->itemText(update),
               QString("Update 'Monochrome 300dpi duplex'"));

      // so any other is not that preset, though it is still the one to update
      int custom = pscan._presets.size() + Preset::custom;
      int row = pscan.pageSize->currentIndex() ? 0 : 1;
      size = pscan.pageSize->itemText(row);
      pscan.pageSize->setCurrentIndex(row);
      pscan.size_activated(row);
      QCOMPARE(pscan.preset->currentIndex(), custom);
      QCOMPARE(pscan._chosen, 0);
      QCOMPARE(pscan.preset->itemText(update),
               QString("Update 'Monochrome 300dpi duplex'"));
      bright = pscan.bright->value() + 10;
      pscan.bright->setValue(bright);
      pscan.brightChanged(bright);
      if (has_auto) {
         pscan.autosize->setChecked(true);
         pscan.autosize_clicked();
      }
      QCOMPARE(pscan.preset->currentIndex(), custom);

      // Update gives the preset what the panel has now
      pscan.presetUpdateUser();
      QCOMPARE(pscan._presets[0]._size, size);
      QCOMPARE(pscan._presets[0]._bright, bright);
      QCOMPARE(pscan._presets[0]._feed, 0);
      if (has_auto)
         QCOMPARE(pscan._presets[0]._autosize, 1);
      QCOMPARE(pscan.preset->currentIndex(), 0);

      // choosing another puts the usual ones back, and this one its own
      pscan.presetSelect(1);
      QCOMPARE(pscan.pageSize->currentText(), usual);
      if (has_auto)
         QVERIFY(!pscan.autosize->isChecked());
      pscan.presetSelect(0);
      QCOMPARE(pscan.pageSize->currentText(), size);
      QCOMPARE(pscan.bright->value(), bright);
      if (has_auto)
         QVERIFY(pscan.autosize->isChecked());
      QCOMPARE(pscan.preset->currentIndex(), 0);

      pscan.presetRename(0, "Letters");
      QCOMPARE(pscan.preset->itemText(0), QString("Letters"));
      QCOMPARE(pscan.preset->itemText(update), QString("Update 'Letters'"));
   }

   // they are saved, and a preset without them still has none
   {
      Pscan pscan;

      QCOMPARE(pscan._presets.size(), 2u);
      QCOMPARE(pscan._presets[0]._name, QString("Letters"));
      QCOMPARE(pscan._presets[0]._size, size);
      QCOMPARE(pscan._presets[0]._bright, bright);
      QCOMPARE(pscan._presets[0]._feed, 0);
      QVERIFY(pscan._presets[1]._size.isEmpty());
      QCOMPARE((int)pscan._presets[1]._bright, (int)Preset::Any);
      QCOMPARE((int)pscan._presets[1]._autosize, (int)Preset::Any);
   }
}


void TestQscanner::testPscanLong()
{
   ensureXmlConfig ();
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   PaperSizes *pv = &sizes;

   if (!scanner.hasAutoSize () || pv->longSize () == -1)
      QSKIP ("scanner cannot find the foot of a sheet, or take a long one");

   QString longName = pv->name (pv->longSize ());

   // not while every page would be the whole window
   QVERIFY (setAutoSize (scanner, dialog, false));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.pageSize->findText (longName), -1);

   QVERIFY (setAutoSize (scanner, dialog, true));
   pscan.updateAutoSize ();
   int row = pscan.pageSize->findText (longName);

   QVERIFY (row != -1);

   // choosing it asks for a page longer than US legal
   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);

   int bry = scanner.getBryOption ();
   double length = SANE_UNFIX (scanner.saneWordValue (bry));

   QVERIFY2 (length > 1000,
             qPrintable (QString ("the window is %1mm").arg (length)));

   // and as wide as the scanner takes, which is wider than US letter
   double width = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ())
                  - scanner.saneWordValue (scanner.getTlxOption ()));

   QVERIFY2 (width > 220,
             qPrintable (QString ("the window is %1mm wide").arg (width)));

   /* a receipt 600mm long, more than half as long again as US legal,
      comes out whole, if the scanner is the fake one */
   if (!strcmp (dev, FAKESCAN_DEVICE))
      {
      QImage receipt (315, 2362, QImage::Format_RGB32);   // 80 x 600mm

      receipt.fill (Qt::white);
      Fakescan::reset ();
      QVERIFY (Fakescan::loadSheet (receipt, QImage (), 100));

      SANE_Parameters params;
      SANE_Byte buf [65536];
      SANE_Int len;
      int bytes = 0;

      QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
      scanner.getParameters (&params);
      while (scanner.read (buf, sizeof (buf), &len) == SANE_STATUS_GOOD)
         bytes += len;
      scanner.cancel ();

      int lines = bytes / params.bytes_per_line;
      int want = 600 * scanner.yResolutionDpi () / 25.4;

      QVERIFY2 (qAbs (lines - want) < want / 50,
                qPrintable (QString ("the receipt came out %1 lines long, "
                                     "not %2").arg (lines).arg (want)));
      }

   // and with the scanner no longer finding the foot, it goes again
   QVERIFY (setAutoSize (scanner, dialog, false));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.pageSize->findText (longName), -1);
   QVERIFY (pscan.pageSize->currentText () != longName);
   QVERIFY2 (SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ()))
             < 400, "the window is still long");
}


/* A long sheet fed sideways, such as a banner printed along its length,
   still goes through the scanner lengthways, so the long size is
   offered with a sideways feed too. It is the scanner's window, not a
   page, so it is not turned round: turned, its length went across the
   scanner, which capped it at its width, and the sheet ran past the
   foot of a square window */
void TestQscanner::testPscanLongSideways()
{
   ensureXmlConfig ();
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   PaperSizes *pv = &sizes;

   if (!scanner.hasAutoSize () || pv->longSize () == -1)
      QSKIP ("scanner cannot find the foot of a sheet, or take a long one");

   QString longName = pv->name (pv->longSize ());

   QVERIFY (setAutoSize (scanner, dialog, true));
   pscan.sideways_activated (2);
   pscan.updateAutoSize ();
   int row = pscan.pageSize->findText (longName);

   QVERIFY (row != -1);
   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);

   int wnum = scanner.findOption ("page-width");
   int hnum = scanner.findOption ("page-height");
   double width = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ())
                  - scanner.saneWordValue (scanner.getTlxOption ()));
   double length = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ())
                   - scanner.saneWordValue (scanner.getTlyOption ()));
   double most_w = SANE_UNFIX (scanner.getRangeMax (wnum));
   double most_h = SANE_UNFIX (scanner.getRangeMax (hnum));

   QVERIFY2 (qAbs (width - most_w) < 1.0 && qAbs (length - most_h) < 1.0,
             qPrintable (QString ("fed sideways the window is %1 x %2mm, "
                                  "not %3 x %4mm")
                         .arg (width).arg (length).arg (most_w)
                         .arg (most_h)));

   /* a sheet 600mm long, half as long again as US legal, comes out
      whole, if the scanner is the fake one */
   if (!strcmp (dev, FAKESCAN_DEVICE))
      {
      QImage banner (787, 2362, QImage::Format_RGB32);   // 200 x 600mm

      banner.fill (Qt::white);
      Fakescan::reset ();
      QVERIFY (Fakescan::loadSheet (banner, QImage (), 100));

      SANE_Parameters params;
      SANE_Byte buf [65536];
      SANE_Int len;
      SANE_Status status;
      int bytes = 0;

      QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
      scanner.getParameters (&params);
      while ((status = scanner.read (buf, sizeof (buf), &len))
             == SANE_STATUS_GOOD)
         bytes += len;
      scanner.cancel ();
      QCOMPARE (status, SANE_STATUS_EOF);

      int lines = bytes / params.bytes_per_line;
      int want = 600 * scanner.yResolutionDpi () / 25.4;

      QVERIFY2 (qAbs (lines - want) < want / 50,
                qPrintable (QString ("the sheet came out %1 lines long, "
                                     "not %2").arg (lines).arg (want)));
      }

   // it goes with the cutting, as it does upright
   QVERIFY (setAutoSize (scanner, dialog, false));
   pscan.updateAutoSize ();
   QCOMPARE (pscan.pageSize->findText (longName), -1);
   pscan.sideways_activated (0);
}


/* Full size scans the largest page the scanner takes. Its paper size is
   held as -1 by -1, meaning none in particular, and that went to the
   scanner as the paper size, which took it as the smallest it could, or
   gave pages no width at all */
void TestQscanner::testPscanFullSize()
{
   ensureXmlConfig ();
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   int row = pscan.pageSize->findText ("Full size");

   QVERIFY (row != -1);
   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);

   double width = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ())
                  - scanner.saneWordValue (scanner.getTlxOption ()));
   double length = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ())
                   - scanner.saneWordValue (scanner.getTlyOption ()));

   qDebug () << "full size window" << width << "x" << length << "mm";
   QVERIFY2 (width > 200 && length > 250,
             qPrintable (QString ("the window is %1 x %2mm").arg (width)
                         .arg (length)));

   loadLetter ();
   SANE_Parameters params;

   QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
   QCOMPARE (scanner.getParameters (&params), SANE_STATUS_GOOD);
   scanner.cancel ();
   QVERIFY2 (params.pixels_per_line > 0,
             qPrintable (QString ("the page is %1 pixels wide")
                         .arg (params.pixels_per_line)));
}


/* On a sheet feeder which takes sheets metres long, Full size asked for
   a window that long, so that without anything to end the page at the
   foot of the sheet, every page came out metres long, most of it the
   scanner's backing. It is as long as the longest paper size the
   scanner takes, leaving the whole length to the long size, which is
   offered while the scanner ends each page at the foot of the sheet */
void TestQscanner::testPscanFullSizeLength()
{
   ensureXmlConfig ();
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   PaperSizes *pv = &sizes;
   int hnum = scanner.findOption ("page-height");

   if (hnum == -1 || pv->longSize () == -1)
      QSKIP ("scanner takes no sheet longer than US legal");

   // the longest of the paper sizes on offer
   double longest = 0;

   for (int i = 0; !pv->name (i).isEmpty (); i++)
      {
      PaperSize sca = pv->size (i);

      if (!sca.scannerSized && sca.width > 0)
         longest = qMax (longest, sca.height);
      }
   QVERIFY (longest > 0);

   int row = pscan.pageSize->findText ("Full size");

   QVERIFY (row != -1);
   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);

   int wnum = scanner.findOption ("page-width");
   double width = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ())
                  - scanner.saneWordValue (scanner.getTlxOption ()));
   double length = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ())
                   - scanner.saneWordValue (scanner.getTlyOption ()));
   double most = SANE_UNFIX (scanner.getRangeMax (wnum));

   QVERIFY2 (qAbs (width - most) < 1.0 && qAbs (length - longest) < 1.0,
             qPrintable (QString ("the window is %1 x %2mm, not %3 x %4mm")
                         .arg (width).arg (length).arg (most)
                         .arg (longest)));

   // the whole length is still there, as the long size
   PaperSize lng = pv->size (pv->longSize ());

   QVERIFY2 (lng.height > length + 100,
             qPrintable (QString ("the long size is %1mm")
                         .arg (lng.height)));
}


/* Full size is as wide as the scanner takes, whichever way the sheets
   go through it. Turned round for a sideways feed, its length went
   across the scanner, which capped it at its width, giving a square
   window which a longer sheet ran past, and the scanner called that a
   jam */
void TestQscanner::testPscanFullSizeSideways()
{
   ensureXmlConfig ();
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);
   PaperSizes sizes (&scanner);
   pscan.setSizes (&sizes);

   int row = pscan.pageSize->findText ("Full size");

   QVERIFY (row != -1);

   auto window = [&](double &width, double &length) {
      width = SANE_UNFIX (scanner.saneWordValue (scanner.getBrxOption ())
              - scanner.saneWordValue (scanner.getTlxOption ()));
      length = SANE_UNFIX (scanner.saneWordValue (scanner.getBryOption ())
               - scanner.saneWordValue (scanner.getTlyOption ()));
   };
   double up_width, up_length, width, length;

   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);
   window (up_width, up_length);
   QVERIFY2 (up_length > up_width,
             qPrintable (QString ("upright the window is %1 x %2mm")
                         .arg (up_width).arg (up_length)));

   // choose a paper size between, so that Full size is set afresh
   pscan.selectSize (sizes.a4 ());

   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 2);
   row = pscan.pageSize->findText ("Full size");
   QVERIFY (row != -1);
   pscan.pageSize->setCurrentIndex (row);
   pscan.size_activated (row);
   window (width, length);
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);

   QVERIFY2 (qAbs (width - up_width) < 1.0 && qAbs (length - up_length) < 1.0,
             qPrintable (QString ("fed sideways the window is %1 x %2mm, "
                                  "upright %3 x %4mm")
                         .arg (width).arg (length)
                         .arg (up_width).arg (up_length)));
}


void TestQscanner::testPscanDeskew()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   ScannerOptions dialog (&scanner, 0);
   Pscan pscan;

   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);

   if (!scanner.hasDeskewCrop ())
      {
      // nothing to offer, so nothing is shown
      QVERIFY (!pscan.deskew->isVisible ());
      QSKIP ("scanner cannot straighten and crop pages itself");
      }

   QVERIFY (setDeskewCrop (scanner, dialog, true));
   QVERIFY (scanner.deskewCrop ());
   pscan.updateDeskew ();
   pscan.updateAutoSize ();
   QVERIFY (pscan.deskew->isChecked ());

   /* the scanner cuts the page to the sheet, but within the window, so
      the size is the most a page can be, and still ours to set */
   QVERIFY (pscan.pageSize->isEnabled ());
   QCOMPARE (pscan.sizeLabel->text (), QString ("Max size"));

   QVERIFY (setDeskewCrop (scanner, dialog, false));
   QVERIFY (!scanner.deskewCrop ());
   pscan.updateDeskew ();
   pscan.updateAutoSize ();
   QVERIFY (!pscan.deskew->isChecked ());
}


// the page size the scanner holds, in mm
static void pageSize (QScanner &scanner, double *w, double *h)
{
   int wnum = scanner.findOption (SANE_NAME_PAGE_WIDTH);
   int hnum = scanner.findOption (SANE_NAME_PAGE_HEIGHT);

   *w = SANE_UNFIX (scanner.saneWordValue (wnum));
   *h = SANE_UNFIX (scanner.saneWordValue (hnum));
}

// and the bottom-right corner of the window
static void windowCorner (QScanner &scanner, double *x, double *y)
{
   *x = SANE_UNFIX (scanner.saneWordValue (
           scanner.findOption (SANE_NAME_SCAN_BR_X)));
   *y = SANE_UNFIX (scanner.saneWordValue (
           scanner.findOption (SANE_NAME_SCAN_BR_Y)));
}


/* The sizes are those the option dialog's preview has always offered,
   with the same windows */
void TestQscanner::testPaperSizes()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   PaperSizes sizes (&scanner);

   QVERIFY (sizes.count () > 2);
   QCOMPARE (sizes.name (0), QString ("Full size"));
   QCOMPARE (sizes.name (1), QString ("User size"));
   QVERIFY (sizes.name (sizes.count ()).isEmpty ());
   QVERIFY (sizes.name (-1).isEmpty ());
   QVERIFY (sizes.a4 () != -1);
   QVERIFY (sizes.name (sizes.a4 ()).startsWith ("A4"));
   if (sizes.letter () != -1)
      QVERIFY (sizes.name (sizes.letter ()).startsWith ("Letter"));
   if (sizes.legal () != -1)
      QVERIFY (sizes.name (sizes.legal ()).startsWith ("Legal"));

   // Full size is all of the scanner's reach; the user's size has none
   PaperSize full = sizes.size (0);

   QVERIFY (full.scannerSized);
   QCOMPARE (full.tlx, 0.0);
   QCOMPARE (full.tly, 0.0);
   QCOMPARE (full.brx, 1.0);
   QCOMPARE (full.bry, 1.0);

   PaperSize user = sizes.size (1);

   QVERIFY (!user.scannerSized);
   QCOMPARE (user.tlx, -1.0);
   QCOMPARE (user.brx, -1.0);

   // each sheet is its own size, with a window in proportion to it
   const struct
   {
      const char *name;
      double width, height;
   } sheets[] = {
      { "A4", 210, 297 },
      { "A5", 148.5, 210 },
      { "Letter", 216, 279 },
      { "Legal", 216, 356 },
   };
   double across = -1, down = -1;
   int found = 0;

   for (const auto &sheet : sheets)
   {
      for (int i = 0; i < sizes.count (); i++)
      {
         PaperSize size = sizes.size (i);

         if (!size.name.startsWith (QString (sheet.name) + " "))
            continue;
         found++;
         QVERIFY2 (!size.scannerSized, sheet.name);
         QVERIFY2 (qAbs (size.width - sheet.width) < 0.05, sheet.name);
         QVERIFY2 (qAbs (size.height - sheet.height) < 0.05, sheet.name);
         // the window may run past the reach until the page is set
         QVERIFY2 (size.tlx >= 0 && size.tlx < size.brx, sheet.name);
         QVERIFY2 (size.tly >= 0 && size.tly < size.bry, sheet.name);

         // the window's share of the reach per mm is the same for all
         double x = (size.brx - size.tlx) / sheet.width;
         double y = (size.bry - size.tly) / sheet.height;

         if (across < 0)
         {
            across = x;
            down = y;
         }
         QVERIFY2 (qAbs (x - across) < 1e-3, sheet.name);
         QVERIFY2 (qAbs (y - down) < 1e-3, sheet.name);
      }
   }
   QVERIFY (found >= 2);
}


/* Choosing a size sets the page and the window, the other way round for
   sheets fed sideways, except for a size the scanner takes */
void TestQscanner::testPaperSizeSelect()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());
   if (scanner.findOption (SANE_NAME_PAGE_WIDTH) == -1)
      QSKIP ("the scanner has no page size to set");

   int old_sideways = xmlConfig->intValue ("SCAN_SIDEWAYS");
   PaperSizes sizes (&scanner);
   double w, h, x, y;

   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 0);
   QVERIFY (sizes.select (sizes.a4 ()));
   pageSize (scanner, &w, &h);
   QVERIFY2 (qAbs (w - 210) < 0.1 && qAbs (h - 297) < 0.1,
             qPrintable (QString ("page %1 x %2").arg (w).arg (h)));
   windowCorner (scanner, &x, &y);
   QVERIFY2 (qAbs (x - 210) < 0.1 && qAbs (y - 297) < 0.1,
             qPrintable (QString ("window to %1, %2").arg (x).arg (y)));

   // the user's own size leaves the page as it is
   QVERIFY (sizes.select (1));
   pageSize (scanner, &w, &h);
   QVERIFY (qAbs (w - 210) < 0.1 && qAbs (h - 297) < 0.1);

   QVERIFY (!sizes.select (sizes.count ()));
   QVERIFY (!sizes.select (-1));

   /* fed sideways, the page goes through the other way round: A5, since
      A4 is wider across than a feeder takes */
   int a5 = -1;

   for (int i = 0; i < sizes.count (); i++)
      if (sizes.name (i).startsWith ("A5"))
         a5 = i;
   QVERIFY (a5 != -1);
   xmlConfig->setIntValue ("SCAN_SIDEWAYS", 2);
   QVERIFY (sizes.select (a5));
   pageSize (scanner, &w, &h);
   QVERIFY2 (qAbs (w - 210) < 0.1 && qAbs (h - 148.5) < 0.1,
             qPrintable (QString ("page %1 x %2").arg (w).arg (h)));
   windowCorner (scanner, &x, &y);
   QVERIFY2 (qAbs (x - 210) < 0.1 && qAbs (y - 148.5) < 0.1,
             qPrintable (QString ("window to %1, %2").arg (x).arg (y)));

   // but the scanner's full size is not turned
   PaperSize full = sizes.size (0);

   QVERIFY (full.scannerSized);
   QVERIFY (sizes.select (0));
   pageSize (scanner, &w, &h);
   QVERIFY2 (qAbs (w - full.width) < 0.1 && qAbs (h - full.height) < 0.1,
             qPrintable (QString ("page %1 x %2, not %3 x %4").arg (w)
                         .arg (h).arg (full.width).arg (full.height)));

   xmlConfig->setIntValue ("SCAN_SIDEWAYS", old_sideways);
}


// the settings kept for a scanner under a name, as name and value
static QMap<QString, QString> keptSettings (const QString &device,
                                            const QString &name, int *count)
{
   QMap<QString, QString> opts;
   QDomDocument doc;
   QFile f (DeviceSettings::path ());

   *count = 0;
   if (!f.open (QIODevice::ReadOnly) || !doc.setContent (&f))
      return opts;

   QDomNodeList devices = doc.documentElement ().elementsByTagName (
      "sane_device");

   for (int i = 0; i < devices.count (); i++)
   {
      QDomElement ele = devices.item (i).toElement ();

      if (ele.attribute ("name") != device || ele.attribute ("username") != name)
         continue;
      ++*count;

      QDomNodeList list = ele.elementsByTagName ("sane_option");

      for (int j = 0; j < list.count (); j++)
      {
         QDomElement opt = list.item (j).toElement ();

         opts[opt.attribute ("name")] = opt.attribute ("value");
      }
   }
   return opts;
}


/* The settings kept for a scanner replace those kept under the same name,
   beside any kept under another, in the file older versions kept */
void TestQscanner::testDeviceSettingsSave()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   QTemporaryDir tmp;
   QString old_path = xmlConfig->filepath ();

   QVERIFY (tmp.isValid ());
   xmlConfig->setFilePath (tmp.path () + "/maxview.xml");
   QCOMPARE (DeviceSettings::path (), tmp.path () + "/devicesettings.xml");

   QString device = scanner.deviceSettingsName ();
   int count;

   scanner.setDpi (400);
   QVERIFY (DeviceSettings::save (&scanner, DeviceSettings::last));
   QMap<QString, QString> kept = keptSettings (device, "Last settings",
                                               &count);

   QCOMPARE (count, 1);
   QCOMPARE (kept.value (SANE_NAME_SCAN_RESOLUTION), QString ("400"));

   // the next save takes the place of that one
   scanner.setDpi (200);
   QVERIFY (DeviceSettings::save (&scanner, DeviceSettings::last));
   kept = keptSettings (device, "Last settings", &count);
   QCOMPARE (count, 1);
   QCOMPARE (kept.value (SANE_NAME_SCAN_RESOLUTION), QString ("200"));

   // and those under another name are kept beside it
   scanner.setDpi (300);
   QVERIFY (DeviceSettings::save (&scanner, "Other"));
   QCOMPARE (keptSettings (device, "Other", &count)
             .value (SANE_NAME_SCAN_RESOLUTION), QString ("300"));
   QCOMPARE (count, 1);
   QCOMPARE (keptSettings (device, "Last settings", &count)
             .value (SANE_NAME_SCAN_RESOLUTION), QString ("200"));

   // each comes back by its name, and nothing for one not kept
   QCOMPARE (DeviceSettings::load (device, DeviceSettings::last),
             keptSettings (device, "Last settings", &count));
   QCOMPARE (DeviceSettings::load (device, "Other")
             .value (SANE_NAME_SCAN_RESOLUTION), QString ("300"));
   QVERIFY (DeviceSettings::load (device, "Nosuch").isEmpty ());
   QVERIFY (DeviceSettings::load ("Nosuch scanner", DeviceSettings::last)
            .isEmpty ());

   // a file which is something else is left alone
   QFile f (DeviceSettings::path ());

   QVERIFY (f.open (QIODevice::WriteOnly));
   f.write ("<!DOCTYPE other>\n<other/>\n");
   f.close ();
   QVERIFY (!DeviceSettings::save (&scanner, DeviceSettings::last));
   QVERIFY (f.open (QIODevice::ReadOnly));
   QCOMPARE (f.readAll (), QByteArray ("<!DOCTYPE other>\n<other/>\n"));
   f.close ();
   QVERIFY (DeviceSettings::load (device, DeviceSettings::last).isEmpty ());

   xmlConfig->setFilePath (old_path);
}


/* A preset which keeps the scanner's other settings puts back one the
   panel does not show, through the scanner itself */
void TestQscanner::testPresetKeepsScannerSettings()
{
   ensureXmlConfig ();
   QScanner scanner;
   const char *dev = testDevice ();

   if (!dev)
      QSKIP (NO_SCANNER);
   scanner.setDeviceName (dev);
   QVERIFY (scanner.openDevice ());

   int bm = scanner.findOption ("buffermode");

   if (bm == -1)
      QSKIP ("the scanner has no buffer mode to keep");

   QSettings ().remove ("preset");

   ScannerOptions dialog (&scanner, 0);
   PaperSizes sizes (&scanner);
   Pscan pscan;

   pscan.setSizes (&sizes);
   pscan.setScanDialog (&dialog);
   pscan.scannerChanged (&scanner);

   QByteArray on ("On"), off ("Off");

   scanner.setOption (bm, on.data ());
   QCOMPARE (pscan.presetAddNamed ("Kept", true), QString ());

   int item = pscan._presets.size () - 1;

   QCOMPARE (pscan._presets[item]._device, scanner.deviceSettingsName ());
   QCOMPARE (pscan._presets[item]._options.value ("buffermode"),
             QString ("On"));

   scanner.setOption (bm, off.data ());
   QCOMPARE (scanner.saneStringValue (bm), QString ("Off"));
   pscan.presetSelect (item);
   QCOMPARE (scanner.saneStringValue (bm), QString ("On"));

   QSettings ().remove ("preset");
}


/* Open the scanner a test of the option window uses, with colour at 300dpi
   so that each test starts the same

   \returns false if there is no scanner */
static bool openForOptions (QScanner &scanner)
{
   const char *dev = testDevice ();

   if (!dev)
      return false;
   ensureXmlConfig ();
   scanner.setDeviceName (dev);
   if (!scanner.openDevice ())
      return false;
   scanner.setFormat (QScanner::colour);
   scanner.setDpi (300);
   return true;
}


void TestQscanner::testOptionsSet()
{
   QScanner scanner;

   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   ScannerOptions dlg (&scanner, 0);
   dlg.show ();

   QSpinBox *res = qobject_cast<QSpinBox *> (
      dlg.editorFor (SANE_NAME_SCAN_RESOLUTION));
   if (!res)
      QSKIP ("the scanner's resolution is not a whole number");
   QCOMPARE (res->value (), 300);
   res->setValue (200);
   QCOMPARE (scanner.xResolutionDpi (), 200);

   // a threshold is only for black and white, so only shown for it
   QComboBox *mode = qobject_cast<QComboBox *> (
      dlg.editorFor (SANE_NAME_SCAN_MODE));
   QWidget *threshold = dlg.rowFor (SANE_NAME_THRESHOLD);

   QVERIFY (mode);
   if (!threshold)
      QSKIP ("the scanner has no threshold");
   QVERIFY (!threshold->isVisible ());
   mode->setCurrentIndex (mode->findData (SANE_VALUE_SCAN_MODE_LINEART));
   QCOMPARE (scanner.format (), QScanner::mono);
   QVERIFY (threshold->isVisible ());

   // and the window follows a change made elsewhere
   scanner.setFormat (QScanner::colour);
   scanner.reloadOptions ();
   QCOMPARE (mode->currentData ().toString (),
             QString (SANE_VALUE_SCAN_MODE_COLOR));
   QVERIFY (!threshold->isVisible ());
}


void TestQscanner::testOptionsFind()
{
   QScanner scanner;

   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   QSettings ().remove ("scanneroptions");
   ScannerOptions dlg (&scanner, 0);
   dlg.show ();

   int bm = scanner.findOption ("buffermode");

   if (bm == -1)
      QSKIP ("the scanner has no buffer mode to find");

   QString group;

   for (int opt = bm; opt > 0 && group.isEmpty (); opt--)
      if (scanner.getOptionType (opt) == SANE_TYPE_GROUP)
         group = scanner.getOptionTitle (opt);
   QVERIFY (!dlg.groupOpen (group));
   QVERIFY (!dlg.rowFor ("buffermode")->isVisible ());

   // by part of its description, which opens its group while finding
   QLineEdit *find = dlg.findChild<QLineEdit *> ();
   QVERIFY (find);
   find->setText ("INTERNAL MEMORY");
   QVERIFY (dlg.groupOpen (group));
   QVERIFY (dlg.rowFor ("buffermode")->isVisible ());
   QVERIFY (!dlg.rowFor (SANE_NAME_SCAN_MODE)->isVisible ());

   // and the group folds again once nothing is being found
   find->clear ();
   QVERIFY (!dlg.groupOpen (group));
   QVERIFY (dlg.rowFor (SANE_NAME_SCAN_MODE)->isVisible ());
   QSettings ().remove ("scanneroptions");
}


void TestQscanner::testOptionsRevert()
{
   QScanner scanner;

   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   int bm = scanner.findOption ("buffermode");

   if (bm == -1)
      QSKIP ("the scanner has no buffer mode to change");

   QString def = scanner.defaults ().value ("buffermode");
   QString other = def == "On" ? "Off" : "On";

   QVERIFY (!def.isEmpty ());
   ScannerOptions dlg (&scanner, 0);
   dlg.show ();

   QPushButton *revert = nullptr, *defaults = nullptr;

   for (QPushButton *but : dlg.findChildren<QPushButton *> ())
      {
      if (but->text () == "&Revert")
         revert = but;
      else if (but->text () == "Scanner &defaults")
         defaults = but;
      }
   QVERIFY (revert && defaults);
   QVERIFY (!revert->isEnabled ());

   QLabel *label = dlg.rowFor ("buffermode")->findChild<QLabel *> ();
   QComboBox *combo = qobject_cast<QComboBox *> (dlg.editorFor ("buffermode"));

   QVERIFY (label && combo);
   QVERIFY (!label->font ().bold ());

   // a changed setting is marked, with what it was
   combo->setCurrentIndex (combo->findData (other));
   QCOMPARE (scanner.saneStringValue (bm), other);
   QVERIFY (label->font ().bold ());
   QVERIFY (label->toolTip ().contains (def));
   QVERIFY (revert->isEnabled ());
   QVERIFY (defaults->isEnabled ());

   // Revert puts back the settings the window was opened with
   revert->click ();
   QCOMPARE (scanner.saneStringValue (bm), def);
   QVERIFY (!label->font ().bold ());
   QVERIFY (!revert->isEnabled ());

   // the scanner's defaults are those it was opened with
   dlg.hide ();
   scanner.setOption (bm, other.toLatin1 ().data ());
   dlg.show ();
   QVERIFY (label->font ().bold ());
   QVERIFY (!revert->isEnabled ());
   defaults->click ();
   QCOMPARE (scanner.saneStringValue (bm), def);
   QCOMPARE (combo->currentData ().toString (), def);
   QVERIFY (revert->isEnabled ());
}


/* The scanner chooses a setting it can choose itself, once any scan is
   over */
void TestQscanner::testScannerAuto()
{
   QScanner scanner;

   if (!Fakescan::available ())
      QSKIP ("needs the fake scanner, which chooses its own brightness");
   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   int bright = scanner.findOption (SANE_NAME_BRIGHTNESS);

   QVERIFY (scanner.automaticOption (bright));
   QVERIFY (!scanner.automaticOption (scanner.findOption (
                                          SANE_NAME_CONTRAST)));
   QVERIFY (!scanner.automaticOption (-1));

   scanner.setWord (bright, 40);
   scanner.setAuto (bright);
   QCOMPARE (scanner.saneWordValue (bright), FAKESCAN_AUTO_BRIGHTNESS);

   // during a scan it is done once the scan is over
   scanner.setWord (bright, 40);
   loadLetter ();
   QCOMPARE (scanner.start (), SANE_STATUS_GOOD);
   scanner.setAuto (bright);
   QCOMPARE (scanner.saneWordValue (bright), 40);
   scanner.cancel ();
   QCOMPARE (scanner.saneWordValue (bright), FAKESCAN_AUTO_BRIGHTNESS);
}


/* A setting the scanner can choose itself has a button to have it do so,
   with a space in the other rows so that they line up */
void TestQscanner::testOptionsAuto()
{
   QScanner scanner;

   if (!Fakescan::available ())
      QSKIP ("needs the fake scanner, which chooses its own brightness");
   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   ScannerOptions dlg (&scanner, 0);
   dlg.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&dlg));

   QToolButton *autob = dlg.rowFor (SANE_NAME_BRIGHTNESS)
                           ->findChild<QToolButton *> ();
   QSpinBox *spin = qobject_cast<QSpinBox *> (
      dlg.editorFor (SANE_NAME_BRIGHTNESS));
   QSpinBox *contrast = qobject_cast<QSpinBox *> (
      dlg.editorFor (SANE_NAME_CONTRAST));

   QVERIFY (autob && spin && contrast);
   QCOMPARE (autob->text (), QString ("Auto"));
   QVERIFY (!dlg.rowFor (SANE_NAME_CONTRAST)->findChild<QToolButton *> ());
   QTRY_COMPARE (contrast->mapTo (&dlg, QPoint ()).x (),
                 spin->mapTo (&dlg, QPoint ()).x ());

   // the scanner chooses, and the window shows what it chose
   spin->setValue (40);
   autob->click ();
   QCOMPARE (scanner.saneWordValue (scanner.findOption (
                                       SANE_NAME_BRIGHTNESS)),
             FAKESCAN_AUTO_BRIGHTNESS);
   QCOMPARE (spin->value (), FAKESCAN_AUTO_BRIGHTNESS);
}


void TestQscanner::testOptionsWhileScanning()
{
   QScanner scanner;

   if (!Fakescan::available ())
      QSKIP ("needs the fake scanner, to start a scan without paper");
   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   ScannerOptions dlg (&scanner, 0);
   dlg.show ();

   QSpinBox *res = qobject_cast<QSpinBox *> (
      dlg.editorFor (SANE_NAME_SCAN_RESOLUTION));
   QVERIFY (res);

   loadLetter ();
   QCOMPARE (scanner.start (), SANE_STATUS_GOOD);

   // the window keeps the change until the scanner can take it
   res->setValue (200);
   QCOMPARE (scanner.xResolutionDpi (), 300);
   QCOMPARE (res->value (), 200);
   scanner.reloadOptions ();
   QCOMPARE (res->value (), 200);

   scanner.cancel ();
   QCOMPARE (scanner.xResolutionDpi (), 200);
   QCOMPARE (res->value (), 200);
}


void TestQscanner::testOptionsRefused()
{
   QScanner scanner;

   if (!Fakescan::available ())
      QSKIP ("needs the fake scanner, to refuse a change");
   if (!openForOptions (scanner))
      QSKIP (NO_SCANNER);

   ScannerOptions dlg (&scanner, 0);
   dlg.show ();

   QSpinBox *res = qobject_cast<QSpinBox *> (
      dlg.editorFor (SANE_NAME_SCAN_RESOLUTION));
   QVERIFY (res);

   auto said = [&dlg] {
      for (const QLabel *label : dlg.findChildren<QLabel *> ())
         if (!label->isHidden () && label->text ().contains ("did not take"))
            return label->text ();
      return QString ();
   };
   QSignalSpy refused (&scanner, &QScanner::signalOptionRefused);
   const int was = scanner.xResolutionDpi ();

   // it goes back to what the scanner has, and says why
   Fakescan::refuse (true);
   res->setValue (200);
   QCOMPARE (refused.count (), 1);
   QCOMPARE (scanner.xResolutionDpi (), was);
   QCOMPARE (res->value (), was);
   QVERIFY2 (said ().contains ("busy"), qPrintable (said ()));

   // which is no longer said once one is taken
   Fakescan::refuse (false);
   res->setValue (200);
   QCOMPARE (scanner.xResolutionDpi (), 200);
   QCOMPARE (said (), QString ());
   QCOMPARE (refused.count (), 1);

   // nor if it is something else which changes a setting
   Fakescan::refuse (true);
   scanner.setWord (scanner.findOption (SANE_NAME_SCAN_RESOLUTION), 150);
   QCOMPARE (refused.count (), 2);
   QCOMPARE (said (), QString ());

   // nor when the window is opened again
   res->setValue (300);
   QVERIFY (!said ().isEmpty ());
   dlg.hide ();
   dlg.show ();
   QCOMPARE (said (), QString ());
   Fakescan::refuse (false);
}
