#include <QtTest/QtTest>
#include <QProcess>

#include "../crashreport.h"

#include "test_crashreport.h"

/** run the program, told to crash in a way, and get the report it writes

   \param how  what PAPERMAN_CRASH_TEST is set to
   \returns the report's text, or an empty array if there is none */
static QByteArray crash(const char *how)
{
   QTemporaryDir tmp;
   QString home = tmp.path() + "/home";
   QString dir = tmp.path() + "/crashes";

   QDir().mkpath(home);

   QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
   env.insert("HOME", home);
   env.insert("XDG_CONFIG_HOME", home + "/.config");
   env.insert("XDG_DATA_HOME", home + "/.local/share");
   env.insert("CFFIXED_USER_HOME", home);
   env.insert("QT_QPA_PLATFORM", "offscreen");
   env.insert("SANE_CONFIG_DIR", tmp.path());
   env.insert("PAPERMAN_CRASH_DIR", dir);
   env.insert("PAPERMAN_CRASH_TEST", how);

   QProcess proc;
   proc.setProcessEnvironment(env);
   proc.setProcessChannelMode(QProcess::MergedChannels);
   proc.start(QCoreApplication::applicationFilePath(), QStringList());
   if (!proc.waitForStarted() || !proc.waitForFinished(60000)) {
      proc.kill();
      proc.waitForFinished();
      qWarning() << "the program did not crash";
      return QByteArray();
   }

   QStringList reports = CrashReport::pending(dir);
   if (reports.size() != 1) {
      qWarning() << "reports:" << reports << proc.readAll();
      return QByteArray();
   }
   QFile file(reports[0]);
   file.open(QIODevice::ReadOnly);
   QByteArray text = file.readAll();

#ifdef Q_OS_WIN
   // Windows has a minidump too
   if (CrashReport::dumpFor(reports[0]).isEmpty()) {
      qWarning() << "no minidump";
      return QByteArray();
   }
#endif
   return text;
}

//! the module the program is in, as a report names it
static QByteArray module()
{
   return QFileInfo(QCoreApplication::applicationFilePath()).fileName()
      .toUtf8() + "+0x";
}

void TestCrashReport::testBadAddress()
{
   QByteArray text = crash("segv");

   QVERIFY(!text.isEmpty());
   QVERIFY2(text.startsWith("Paperman crash report\nprogram: paperman "),
            text.constData());
   QVERIFY2(text.contains("\nqt: "), text.constData());
   QVERIFY2(text.contains("\nsystem: "), text.constData());
   QVERIFY2(text.contains(" UTC, after "), text.constData());
   QVERIFY2(text.contains("\nthread: main\n"), text.constData());
#ifdef Q_OS_WIN
   QVERIFY2(text.contains("\ncrash: access violation (0xc0000005) writing "
                          "0x0 at " + module()), text.constData());
#else
   QVERIFY2(text.contains("\ncrash: segmentation fault (signal 11) at "
                          "address 0x0\n"), text.constData());
#endif
   QVERIFY2(text.contains("\nstack:\n  0 "), text.constData());

   // the places are in the program, and say no more than where
   QVERIFY2(text.contains(module()), text.constData());
   QVERIFY2(!text.contains(QDir::homePath().toUtf8()), text.constData());

   // what the program said last
   QVERIFY2(text.contains("\nmessages:\n"), text.constData());
   QVERIFY2(text.contains("  W crashing on purpose: segv\n"),
            text.constData());
}

void TestCrashReport::testAbort()
{
   QByteArray text = crash("abort");

   QVERIFY(!text.isEmpty());
   QVERIFY2(text.contains("\ncrash: abort ("), text.constData());
   QVERIFY2(text.contains("\nstack:\n  0 "), text.constData());
   QVERIFY2(!text.contains("uncaught exception"), text.constData());
}

void TestCrashReport::testUncaught()
{
   QByteArray text = crash("throw");

   QVERIFY(!text.isEmpty());
   QVERIFY2(text.contains("\ncrash: abort ("), text.constData());
   QVERIFY2(text.contains("\nuncaught exception: a test of the crash "
                          "report\n"), text.constData());
}

void TestCrashReport::testThread()
{
   QByteArray text = crash("thread");

   QVERIFY(!text.isEmpty());
   QVERIFY2(text.contains("\nthread: other\n"), text.constData());
   QVERIFY2(text.contains(module()), text.constData());
}

//! write a report, and a minidump if asked, as a crash would
static QString fakeReport(const QString &dir, const QString &stem,
                          int age_secs, bool dump = false)
{
   QString path = dir + "/" + stem + ".txt";
   QFile file(path);
   QDateTime when = QDateTime::currentDateTime().addSecs(-age_secs);

   file.open(QIODevice::WriteOnly);
   file.write("Paperman crash report\nprogram: paperman test\n" +
              stem.toUtf8() + "\n");
   file.flush();
   file.setFileTime(when, QFileDevice::FileModificationTime);
   file.close();
   if (dump) {
      QFile dfile(dir + "/" + stem + ".dmp");

      dfile.open(QIODevice::WriteOnly);
      dfile.write(QByteArray(2048, 'D'));
   }
   return path;
}

void TestCrashReport::testPendingDone()
{
   QTemporaryDir tmp;
   QString dir = tmp.path();

   QString older = fakeReport(dir, "crash-20261201-100000-1", 100, true);
   QString newer = fakeReport(dir, "crash-20261202-100000-2", 10);

   QCOMPARE(CrashReport::pending(dir), QStringList({newer, older}));
   QCOMPARE(CrashReport::dumpFor(older), dir + "/crash-20261201-100000-1.dmp");
   QCOMPARE(CrashReport::dumpFor(newer), QString());

   // dealt with, it is kept but no longer offered
   CrashReport::done(older);
   QCOMPARE(CrashReport::pending(dir), QStringList({newer}));
   QVERIFY(QFile::exists(dir + "/crash-20261201-100000-1.done"));
   QVERIFY(QFile::exists(dir + "/crash-20261201-100000-1.dmp"));

   // only a few are kept, the oldest going first with their dumps
   for (int i = 0; i < 6; i++) {
      QString stem = QString("crash-2026121%1-100000-9").arg(i);

      CrashReport::done(fakeReport(dir, stem, 50 - i));
   }
   QCOMPARE(QDir(dir).entryList({"*.done"}).size(), 5);
   QVERIFY(!QFile::exists(dir + "/crash-20261201-100000-1.done"));
   QVERIFY(!QFile::exists(dir + "/crash-20261201-100000-1.dmp"));
   QCOMPARE(CrashReport::pending(dir), QStringList({newer}));
}
