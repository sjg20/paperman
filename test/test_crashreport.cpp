#include <QtTest/QtTest>
#include <QCheckBox>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTcpServer>
#include <QTcpSocket>

#include "../crashdialog.h"
#include "../crashreport.h"
#include "../crashsend.h"

#include "test_crashreport.h"

/** A web server standing in for the website, which takes each report and
    answers as told */
class ReportSite : public QTcpServer
{
public:
   ReportSite(const QByteArray &status, const QByteArray &answer)
      : _status(status), _answer(answer)
   {
      listen(QHostAddress::LocalHost);
      connect(this, &QTcpServer::newConnection, this, &ReportSite::take);
   }

   QUrl url() const
   {
      return QUrl(QString("http://127.0.0.1:%1/crash-report")
                  .arg(serverPort()));
   }

   QList<QByteArray> bodies;  //!< the body of each request

private:
   void take()
   {
      QTcpSocket *sock = nextPendingConnection();
      QByteArray *got = new QByteArray;

      connect(sock, &QTcpSocket::readyRead, sock, [this, sock, got]() {
         *got += sock->readAll();

         // wait for the whole body, as the headers say how long it is
         int end = got->indexOf("\r\n\r\n");
         if (end < 0)
            return;
         QByteArray head = got->left(end).toLower();
         int at = head.indexOf("content-length:");
         qint64 len = at < 0 ? 0 : head.mid(at + 15).split('\r').value(0)
                                        .trimmed().toLongLong();
         if (got->size() < end + 4 + len)
            return;
         bodies << got->mid(end + 4, len);
         sock->write("HTTP/1.1 " + _status + "\r\n"
                     "Content-Type: text/plain\r\n"
                     "Content-Length: " + QByteArray::number(_answer.size())
                     + "\r\nConnection: close\r\n\r\n" + _answer);
         sock->disconnectFromHost();
      });
      connect(sock, &QTcpSocket::disconnected, sock, [sock, got]() {
         delete got;
         sock->deleteLater();
      });
   }

   QByteArray _status;
   QByteArray _answer;
};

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
   if (!file.open(QIODevice::ReadOnly))
      return QByteArray();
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

void TestCrashReport::init()
{
   CrashDialog::setMode(CrashDialog::Ask);
   CrashDialog::setSendDump(false);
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

   if (!file.open(QIODevice::WriteOnly))
      return QString();
   file.write("Paperman crash report\nprogram: paperman test\n" +
              stem.toUtf8() + "\n");
   file.flush();
   file.setFileTime(when, QFileDevice::FileModificationTime);
   file.close();
   if (dump) {
      QFile dfile(dir + "/" + stem + ".dmp");

      if (dfile.open(QIODevice::WriteOnly))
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

void TestCrashReport::testSend()
{
   QTemporaryDir tmp;
   ReportSite site("200 OK", "ok r1234\n");
   QString first = fakeReport(tmp.path(), "crash-20261201-100000-1", 100,
                              true);
   QString second = fakeReport(tmp.path(), "crash-20261202-100000-2", 10,
                               true);

   // the text only
   {
      CrashSend send;
      QSignalSpy done(&send, &CrashSend::done);

      send.setUrl(site.url());
      send.send({second}, false);
      QVERIFY(done.wait(10000));
      QCOMPARE(done[0][0].toBool(), true);
      QCOMPARE(send.refs(), QStringList({"r1234"}));
      QCOMPARE(site.bodies.size(), 1);
      QVERIFY(site.bodies[0].contains("crash-20261202-100000-2"));
      QVERIFY(site.bodies[0].contains("name=\"report\""));
      QVERIFY(!site.bodies[0].contains("name=\"dump\""));
      QVERIFY(!site.bodies[0].contains("DDDD"));
      QCOMPARE(CrashReport::pending(tmp.path()), QStringList({first}));
   }

   // with the minidump
   {
      CrashSend send;
      QSignalSpy done(&send, &CrashSend::done);

      send.setUrl(site.url());
      send.send({first}, true);
      QVERIFY(done.wait(10000));
      QCOMPARE(done[0][0].toBool(), true);
      QCOMPARE(site.bodies.size(), 2);
      QVERIFY(site.bodies[1].contains("name=\"dump\""));
      QVERIFY(site.bodies[1].contains(QByteArray(2048, 'D')));
      QVERIFY(CrashReport::pending(tmp.path()).isEmpty());
   }
}

void TestCrashReport::testSendFails()
{
   QTemporaryDir tmp;
   ReportSite site("500 Internal Server Error", "broken");
   QString report = fakeReport(tmp.path(), "crash-20261201-100000-1", 100);
   CrashSend send;
   QSignalSpy done(&send, &CrashSend::done);

   send.setUrl(site.url());
   send.send({report}, false);
   QVERIFY(done.wait(10000));
   QCOMPARE(done[0][0].toBool(), false);
   QVERIFY(!done[0][1].toString().isEmpty());
   QCOMPARE(CrashReport::pending(tmp.path()), QStringList({report}));

   // a site which answers but not as the website does is no better
   ReportSite odd("200 OK", "<html>hello</html>");
   QSignalSpy done2(&send, &CrashSend::done);

   send.setUrl(odd.url());
   send.send({report}, false);
   QVERIFY(done2.wait(10000));
   QCOMPARE(done2[0][0].toBool(), false);
   QCOMPARE(CrashReport::pending(tmp.path()), QStringList({report}));
}

void TestCrashReport::testDialog()
{
   QTemporaryDir tmp;
   ReportSite site("200 OK", "ok r42\n");
   QString first = fakeReport(tmp.path(), "crash-20261201-100000-1", 100,
                              true);
   QString second = fakeReport(tmp.path(), "crash-20261202-100000-2", 10);

   // both reports are shown, exactly as they would be sent
   {
      CrashDialog dlg({second, first});
      QPlainTextEdit *text = dlg.findChild<QPlainTextEdit *>();

      QVERIFY(text);
      QVERIFY(text->toPlainText().contains("crash-20261201-100000-1"));
      QVERIFY(text->toPlainText().contains("crash-20261202-100000-2"));

      // one has a minidump, which is not sent unless asked for
      QVERIFY(dlg.offersDump());

      // a picture of the window, to look at
      if (getenv("DUMP_PNG")) {
         dlg.show();
         QVERIFY(QTest::qWaitForWindowExposed(&dlg));
         dlg.grab().save(getenv("DUMP_PNG"));
      }
      dlg.crashSend()->setUrl(site.url());

      QSignalSpy done(&dlg, &CrashDialog::sendDone);
      dlg.sendReports();
      QVERIFY(done.wait(10000));
      QCOMPARE(done[0][0].toBool(), true);
      QCOMPARE(site.bodies.size(), 2);
      QVERIFY(!site.bodies[0].contains("name=\"dump\""));
      QVERIFY(!site.bodies[1].contains("name=\"dump\""));
      QVERIFY2(dlg.status().contains("r42, r42"), qPrintable(dlg.status()));
      QVERIFY(CrashReport::pending(tmp.path()).isEmpty());
   }

   // without a minidump there is no box for it, and Don't send keeps the
   // report from being offered again
   QString third = fakeReport(tmp.path(), "crash-20261203-100000-3", 5);
   {
      CrashDialog dlg({third});

      QVERIFY(!dlg.offersDump());
      dlg.dontSend();
      QCOMPARE(site.bodies.size(), 2);
      QVERIFY(CrashReport::pending(tmp.path()).isEmpty());
      QCOMPARE(CrashDialog::mode(), CrashDialog::Ask);
   }
}

//! the box to do the same next time, in a window
static QCheckBox *sameBox(CrashDialog *dlg)
{
   for (QCheckBox *box : dlg->findChildren<QCheckBox *>())
      if (box->text().contains("next time"))
         return box;
   return nullptr;
}

void TestCrashReport::testNeverAsk()
{
   QTemporaryDir tmp;
   QString report = fakeReport(tmp.path(), "crash-20261201-100000-1", 100);
   QByteArray old = qgetenv("PAPERMAN_CRASH_DIR");

   qputenv("PAPERMAN_CRASH_DIR", tmp.path().toUtf8());

   // offered at first
   CrashDialog *dlg = CrashDialog::offer(nullptr);
   QVERIFY(dlg);

   // ticking the box and not sending turns it off
   QCheckBox *same = sameBox(dlg);
   QVERIFY(same);
   same->setChecked(true);
   dlg->dontSend();
   QCOMPARE(CrashDialog::mode(), CrashDialog::Never);

   fakeReport(tmp.path(), "crash-20261202-100000-2", 10);
   QVERIFY(!CrashDialog::offer(nullptr));
   QCOMPARE(CrashReport::pending(tmp.path()).size(), 1);

   CrashDialog::setMode(CrashDialog::Ask);
   dlg = CrashDialog::offer(nullptr);
   QVERIFY(dlg);
   dlg->close();

   if (old.isNull())
      qunsetenv("PAPERMAN_CRASH_DIR");
   else
      qputenv("PAPERMAN_CRASH_DIR", old);
}

void TestCrashReport::testSendQuietly()
{
   QTemporaryDir tmp;
   ReportSite site("200 OK", "ok r77\n");
   QByteArray old = qgetenv("PAPERMAN_CRASH_DIR");

   qputenv("PAPERMAN_CRASH_DIR", tmp.path().toUtf8());
   CrashSend::setDefaultUrl(site.url());

   // ticking the box and sending chooses to send without asking
   fakeReport(tmp.path(), "crash-20261201-100000-1", 100);
   {
      CrashDialog *dlg = CrashDialog::offer(nullptr);
      QVERIFY(dlg);
      QCheckBox *same = sameBox(dlg);
      QVERIFY(same);
      same->setChecked(true);

      QSignalSpy done(dlg, &CrashDialog::sendDone);
      dlg->sendReports();
      QVERIFY(done.wait(10000));
      QCOMPARE(CrashDialog::mode(), CrashDialog::Send);
      dlg->close();
   }
   QCOMPARE(site.bodies.size(), 1);

   // the next reports go without a window, and without their minidumps,
   // with what happened in the main window's status bar
   fakeReport(tmp.path(), "crash-20261202-100000-2", 10, true);
   fakeReport(tmp.path(), "crash-20261203-100000-3", 5);
   {
      QMainWindow main;

      QVERIFY(!CrashDialog::offer(&main));
      QTRY_COMPARE_WITH_TIMEOUT(site.bodies.size(), 3, 10000);
      QVERIFY(!site.bodies[1].contains("name=\"dump\""));
      QVERIFY(!site.bodies[2].contains("name=\"dump\""));
      QTRY_VERIFY(CrashReport::pending(tmp.path()).isEmpty());
      QTRY_VERIFY2(main.statusBar()->currentMessage().contains("r77, r77"),
                   qPrintable(main.statusBar()->currentMessage()));
   }

   // the minidumps go too once the user chooses that, here in a window
   // with the box for them ticked
   fakeReport(tmp.path(), "crash-20261203-110000-3", 4, true);
   CrashDialog::setMode(CrashDialog::Ask);
   QVERIFY(!CrashDialog::sendDump());
   {
      CrashDialog *dlg = CrashDialog::offer(nullptr);
      QVERIFY(dlg);
      QVERIFY(dlg->offersDump());
      dlg->tickDump(true);
      sameBox(dlg)->setChecked(true);

      QSignalSpy done(dlg, &CrashDialog::sendDone);
      dlg->sendReports();
      QVERIFY(done.wait(10000));
      QCOMPARE(CrashDialog::mode(), CrashDialog::Send);
      QVERIFY(CrashDialog::sendDump());
      dlg->close();
   }
   QCOMPARE(site.bodies.size(), 4);
   QVERIFY(site.bodies[3].contains("name=\"dump\""));

   fakeReport(tmp.path(), "crash-20261203-120000-3", 3, true);
   {
      QVERIFY(!CrashDialog::offer(nullptr));
      QTRY_COMPARE_WITH_TIMEOUT(site.bodies.size(), 5, 10000);
      QVERIFY(site.bodies[4].contains("name=\"dump\""));
      QTRY_VERIFY(CrashReport::pending(tmp.path()).isEmpty());
   }

   // nothing to send, so nothing is sent
   QVERIFY(!CrashDialog::sendQuietly(nullptr));

   // a report which cannot be sent stays, to be tried next time
   ReportSite broken("500 Internal Server Error", "broken");
   CrashSend::setDefaultUrl(broken.url());
   QString report = fakeReport(tmp.path(), "crash-20261204-100000-4", 5);
   CrashSend *send = CrashDialog::sendQuietly(nullptr);
   QVERIFY(send);
   QSignalSpy done(send, &CrashSend::done);
   QVERIFY(done.wait(10000));
   QCOMPARE(done[0][0].toBool(), false);
   QCOMPARE(CrashReport::pending(tmp.path()), QStringList({report}));

   CrashSend::setDefaultUrl(QUrl());
   CrashDialog::setMode(CrashDialog::Ask);
   CrashDialog::setSendDump(false);
   if (old.isNull())
      qunsetenv("PAPERMAN_CRASH_DIR");
   else
      qputenv("PAPERMAN_CRASH_DIR", old);
}
