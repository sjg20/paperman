#include <QSettings>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <csignal>
#include <cstring>

#include "test.h"
#include "../camera.h"
#include "../mainwindow.h"
#include "../ocrreader.h"
#include "../secrets.h"
#include "../scanformat.h"

#include "test_desktopui.h"
#include "test_dirmodel.h"
#include "test_dirview.h"
#include "test_file.h"
#include "test_ops.h"
#include "test_pageinfo.h"
#include "test_pagewidget.h"
#include "test_pscan.h"
#include "test_qscanner.h"
#include "test_utils.h"
#include "test_imagetrim.h"
#include "test_pagecover.h"
#include "test_pagecrop.h"
#include "test_docfacts.h"
#include "test_activitylog.h"
#include "test_backgroundwork.h"
#include "test_pagefind.h"
#include "test_camera.h"
#include "test_searchserver.h"
#include "test_async.h"
#include "test_traffic.h"
#include "test_clientconf.h"
#include "test_fakescan.h"
#include "test_localbackend.h"
#include "test_ocrsearch.h"
#include "test_screenshots.h"
#include "test_video.h"
#include "test_viewer.h"
#include "test_demoserver.h"
#ifdef HAVE_VAULT
#include "test_vault.h"
#endif
#include "test_updatecheck.h"
#include "test_mail.h"
#include "test_secrets.h"
#include "test_crashreport.h"
#include "test_help.h"
#include "test_assistant.h"
#include "test_claudeapi.h"
#include "test_asker.h"
#include "test_mcp.h"
#include "test_sliderbox.h"
#include "test_scanstatus.h"
#include "test_xmlconfig.h"
#include "test_stackname.h"
#include "test_scanformat.h"

//QTEST_MAIN(TestPaperman)

static TestUtils TEST_UTILS("utils");
static TestSliderBox TEST_SLIDERBOX("sliderbox");
static TestScanStatus TEST_SCANSTATUS("scanstatus");
static TestXmlConfig TEST_XMLCONFIG("xmlconfig");
static TestStackName TEST_STACKNAME("stackname");
static TestScanFormat TEST_SCANFORMAT("scanformat");
static TestImagetrim TEST_IMAGETRIM("imagetrim");
static TestPagecover TEST_PAGECOVER("pagecover");
static TestPagecrop TEST_PAGECROP("pagecrop");
static TestDocfacts TEST_DOCFACTS("docfacts");
static TestActivityLog TEST_ACTIVITYLOG("activitylog");
static TestBackgroundwork TEST_BACKGROUNDWORK("backgroundwork");
static TestPagefind TEST_PAGEFIND("pagefind");
static TestOps TEST_OPS("ops");
static TestDesktopUi TEST_DESKTOPUI("desktopui");
static TestDirmodel TEST_DIRMODEL("dirmodel");
static TestDirview TEST_DIRVIEW("dirview");
static TestFile TEST_FILE("file");
static TestPageinfo TEST_PAGEINFO("pageinfo");
static TestPagewidget TEST_PAGEWIDGET("pagewidget");
static TestPscan TEST_PSCAN("pscan");
static TestQscanner TEST_QSCANNER("qscanner");
static TestSearchServer TEST_SEARCHSERVER("searchserver");
static TestDemoServer TEST_DEMOSERVER("demoserver");
#ifdef HAVE_VAULT
static TestVault TEST_VAULT("vault");
#endif
static TestOcrSearch TEST_OCRSEARCH("ocrsearch");
static TestLocalBackend TEST_LOCALBACKEND("localbackend");
static TestClientConf TEST_CLIENTCONF("clientconf");
static TestUpdateCheck TEST_UPDATECHECK("updatecheck");
static TestMail TEST_MAIL("mail");
static TestSecrets TEST_SECRETS("secrets");
static TestCrashReport TEST_CRASHREPORT("crashreport");
static TestHelp TEST_HELP("help");
static TestAssistant TEST_ASSISTANT("assistant");
static TestClaudeApi TEST_CLAUDEAPI("claudeapi");
static TestAsker TEST_ASKER("asker");
static TestMcp TEST_MCP("mcp");
static TestAsync TEST_ASYNC("async");
static TestTraffic TEST_TRAFFIC("traffic");
static TestFakescan TEST_FAKESCAN("fakescan");
static TestCamera TEST_CAMERA("camera");
static TestScreenshots TEST_SCREENSHOTS("screenshots");
static TestVideo TEST_VIDEO("video");
static TestViewer TEST_VIEWER("viewer");

int test_run(int, char **in_argv, QApplication *,
             const char *filter)
{
   int status = 0;
   const char *className = filter;
   const char *funcName = nullptr;

   /* Keep the tests away from the user's own settings. The widgets read
    * the saved splitter sizes and repository list from QSettings and
    * write them back on close, so without this the results depend on
    * the machine and a test run scribbles on the real configuration */
   QTemporaryDir settings_dir;
   if (!settings_dir.isValid()) {
      fprintf(stderr, "Cannot create a temporary settings directory\n");
      return 1;
   }
   QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                      settings_dir.path());
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
   /* the native settings are kept in the registry on Windows, and on
      macOS as preferences, by a service; neither takes any notice of
      setPath(), so use files there instead */
   QSettings::setDefaultFormat(QSettings::IniFormat);
   QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                      settings_dir.path());
#endif

   // nor are they to touch the user's password store
   Secrets::setForTest(settings_dir.path() + "/secrets.json");

   /* Likewise keep them away from the user's scanners: libsane is told
    * about the fake one in test/fakescan and nothing else. This has to
    * happen before anything asks libsane for a scanner */
   Fakescan::setup();

   /* and from any camera: only the fake ones a test offers are there,
    * so no test opens a camera which something else may be using */
   FakeCamera::use({});

   /* A stack still being read when a test's window closes would be noted
    * in the settings and read during a later test, changing a file which
    * that test may be looking at */
   OcrReader::allowRemembering(false);

   /* Nor is a page read again when a test turns it, which would run the
    * engine in the background and change the file a moment later */
   OcrReader::allowRereading(false);

   /* nor is anyone there to say whether to quit while pages are still
    * being read */
   Mainwindow::allowQuitQuestion(false);

   /* Scans are kept as they are made, as .max files, which most tests
    * look inside; those about keeping scans as PDFs ask for that */
   ScanFormat::setPdf(false);

#ifndef Q_OS_WIN
   /* A client can be writing to a server just as a test stops it, which
    * raises SIGPIPE where a write cannot ask for it not to, as on macOS.
    * Qt has this ignored when a program first uses the network, but each
    * suite sets its own handler, which takes it to be a crash and stops
    * the run while it gets a backtrace. It leaves alone one ignored
    * already */
   signal(SIGPIPE, SIG_IGN);
#endif

   /* QtTest stops a run when a test takes over five minutes, but when
    * tests follow each other quickly it can miss that a new one has
    * started and so time the whole suite, which for the client-server
    * ones takes that long. Allow for that unless told otherwise */
   if (!qEnvironmentVariableIsSet("QTEST_FUNCTION_TIMEOUT"))
      qputenv("QTEST_FUNCTION_TIMEOUT", "1200000");

   // Split "Class::function" into class filter and function filter
   static char filterBuf[256];
   if (filter) {
      const char *sep = strstr(filter, "::");
      if (sep) {
         size_t len = sep - filter;
         if (len >= sizeof(filterBuf))
            len = sizeof(filterBuf) - 1;
         memcpy(filterBuf, filter, len);
         filterBuf[len] = '\0';
         className = filterBuf;
         funcName = sep + 2;
      }
   }

   /* Build argv for QTest, optionally including function name.  QtTest
      stops printing messages after 2000 in the process, which the
      server's log of each request uses up long before the later suites
      run, so show every one */
   static char maxwarnings[] = "-maxwarnings";
   static char unlimited[] = "0";
   char *qt_argv[5] = { in_argv[0], maxwarnings, unlimited, nullptr,
                        nullptr };
   int qt_argc = 3;
   if (funcName) {
      qt_argv[qt_argc++] = const_cast<char *>(funcName);
   }

   auto runTest = [&status, qt_argc, &qt_argv](QObject* obj) {
       status |= QTest::qExec(obj, qt_argc, qt_argv);
   };

   auto &suite = Suite::suite();

   // List available suites and exit
   if (filter && !strcmp(filter, "list")) {
      for (auto it = suite.begin(); it != suite.end(); ++it) {
         const Test *test = *it;
         printf("  %s\n", test->metaObject()->className());
      }
      return 0;
   }

   /* suites to leave out, named in PAPERMAN_TEST_SKIP and separated by
      commas, such as those whose logic is the same everywhere, on all
      but one platform */
   const QStringList skip = qEnvironmentVariable("PAPERMAN_TEST_SKIP")
                               .split(',', Qt::SkipEmptyParts);

   // Run suites
   for (auto it = suite.begin(); it != suite.end(); ++it) {
      const Test *test = *it;
      const char *name = test->metaObject()->className();

      if (className && strcmp(name, className))
         continue;
      if (!className && skip.contains(QString(name).trimmed())) {
         printf("Skipping %s, as PAPERMAN_TEST_SKIP asks\n", name);
         continue;
      }
      qDebug() << "suite" << test->_name;
      runTest(*it);
   }

   return status;
}
