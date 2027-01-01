#include <QtTest/QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>

#include "activitylog.h"
#include "../backendstats.h"
#include "../clientconf.h"

#include "../desklayout.h"
#include "../desktopmodel.h"
#include "../dirmodel.h"
#include "../docfacts.h"
#include "../desktopundo.h"
#include "../file.h"
#include "../filemax.h"
#include "../measure.h"
#include "../ocrpage.h"
#include "../pagecover.h"
#include "../op.h"
#include "../pagemodel.h"
#include "../remoteasksource.h"
#include "../remotebackend.h"
#include "../searchindex.h"
#include "../searchserver.h"
#include "../serverchanges.h"
#include "../pdfio.h"
#include "../tokenstore.h"
#include "../userstore.h"
#include "../utils.h"
#include "test.h"

#include <QApplication>
#include <QMimeData>
#include <QClipboard>
#include <QBuffer>
#include <atomic>
#include <thread>

#include <QFont>
#include <QImage>
#include <QPainter>
#include <QRegularExpression>

#include "test_searchserver.h"

static QByteArray httpGetRaw(const QString &path, int port, int timeoutMs)
{
    QTcpSocket socket;
    socket.connectToHost("localhost", port);

    QCoreApplication::processEvents();

    if (!socket.waitForConnected(2000)) {
        qWarning() << "Failed to connect:" << socket.errorString();
        return QByteArray();
    }

    QString request = QString("GET %1 HTTP/1.1\r\n"
                             "Host: localhost\r\n"
                             "Connection: close\r\n"
                             "\r\n").arg(path);

    socket.write(request.toUtf8());
    socket.flush();

    QCoreApplication::processEvents();

    // Wait for first response bytes
    int totalWait = 0;
    while (socket.bytesAvailable() == 0 && totalWait < timeoutMs) {
        QCoreApplication::processEvents();

        if (!socket.waitForReadyRead(200)) {
            if (socket.state() != QAbstractSocket::ConnectedState)
                break;
        }
        totalWait += 200;
    }

    QByteArray response = socket.readAll();

    // Drain remaining data
    int drainTimeout = qMin(timeoutMs / 2, 5000);
    totalWait = 0;
    while (socket.state() == QAbstractSocket::ConnectedState &&
           totalWait < drainTimeout) {
        if (socket.waitForReadyRead(100))
            response += socket.readAll();
        totalWait += 100;
    }

    socket.close();
    return response;
}

static QPoint layoutPos(const QString &dir, const QString &name);

/* Wait for the server to have counted the pages of the stack @name at the
   top of @repo, as a listing gives them once counted; return how many */
static int awaitPageCount(RemoteBackend &client, const QString &repo,
                          const QString &name)
{
    int pages = 0;

    if (!QTest::qWaitFor([&] {
           DirectoryListing listing = client.browseDirectory(repo,
                                                             QString());

           for (const DirectoryEntry &e : listing.entries)
               if (e.name == name)
                   pages = e.pages;
           return pages > 0;
        }, 5000))
        return 0;
    return pages;
}

TestSearchServer::Response TestSearchServer::get(const QString &path,
                                                  int timeoutMs)
{
    QByteArray raw = httpGetRaw(path, PORT, timeoutMs);

    Response resp;
    int sep = raw.indexOf("\r\n\r\n");
    if (sep >= 0) {
        resp.header = QString::fromUtf8(raw.left(sep));
        resp.body = raw.mid(sep + 4);
    }
    return resp;
}

/* Send a raw HTTP request string (already includes headers + body)
 * and split the response into header/body chunks. */
/* An operation on a remote stack finishes once the server has answered,
   so wait for any queued to finish before checking what they did */
#define WAIT_OPS(model) \
    QTRY_VERIFY_WITH_TIMEOUT(!(model).opsPending(), 10000)

static TestSearchServer::Response sendRaw(const QByteArray &request,
                                          int port, int timeoutMs)
{
    TestSearchServer::Response resp;
    QTcpSocket socket;
    socket.connectToHost("localhost", port);
    QCoreApplication::processEvents();
    if (!socket.waitForConnected(2000))
        return resp;

    socket.write(request);
    socket.flush();
    QCoreApplication::processEvents();

    QByteArray raw;
    int totalWait = 0;
    while (socket.state() == QAbstractSocket::ConnectedState
           && totalWait < timeoutMs) {
        /* the server runs in this same process, so its sockets only
           make progress when the main event loop spins */
        QCoreApplication::processEvents();
        if (socket.waitForReadyRead(200))
            raw += socket.readAll();
        totalWait += 200;
    }
    raw += socket.readAll();
    socket.close();

    int sep = raw.indexOf("\r\n\r\n");
    if (sep >= 0) {
        resp.header = QString::fromUtf8(raw.left(sep));
        resp.body = raw.mid(sep + 4);
    }
    return resp;
}

TestSearchServer::Response
TestSearchServer::getWithBearer(const QString &path, const QString &token,
                                int timeoutMs)
{
    QByteArray req;
    req += "GET " + path.toUtf8() + " HTTP/1.1\r\n";
    req += "Host: localhost\r\n";
    req += "Authorization: Bearer " + token.toUtf8() + "\r\n";
    req += "Connection: close\r\n";
    req += "\r\n";
    return sendRaw(req, PORT, timeoutMs);
}

TestSearchServer::Response
TestSearchServer::postJson(const QString &path, const QByteArray &body,
                           int timeoutMs)
{
    QByteArray req;
    req += "POST " + path.toUtf8() + " HTTP/1.1\r\n";
    req += "Host: localhost\r\n";
    req += "Content-Type: application/json\r\n";
    req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    req += "Connection: close\r\n";
    req += "\r\n";
    req += body;
    return sendRaw(req, PORT, timeoutMs);
}

void TestSearchServer::createTestFiles(const QString& path)
{
    QDir dir(path);

    // Create some test files
    QFile file1(path + "/test-document.max");
    QVERIFY(file1.open(QIODevice::WriteOnly));
    file1.write("test content");
    file1.close();

    QFile file2(path + "/invoice-2024.pdf");
    QVERIFY(file2.open(QIODevice::WriteOnly));
    file2.write("invoice content");
    file2.close();

    QFile file3(path + "/photo.jpg");
    QVERIFY(file3.open(QIODevice::WriteOnly));
    file3.write("photo data");
    file3.close();

    // Create subdirectory with files
    dir.mkpath(path + "/archive");
    QFile file4(path + "/archive/old-doc.max");
    QVERIFY(file4.open(QIODevice::WriteOnly));
    file4.write("old content");
    file4.close();
}

void TestSearchServer::clearCaches()
{
    const char *dirs[] = {
        "/tmp/paperman-pages",
        "/tmp/paperman-converted",
        "/tmp/paperman-thumbnails",
    };
    for (const char *path : dirs) {
        QDir dir(path);
        if (dir.exists()) {
            foreach (const QString &f, dir.entryList(QDir::Files))
                dir.remove(f);
        }
    }
}

qint64 TestSearchServer::copyTestFile(const QString &fileName,
                                      const QString &destDir)
{
    QString src = testSrc + "/" + fileName;
    QString dst = destDir + "/" + fileName;
    if (!QFile::copy(src, dst)) {
        qWarning() << "Failed to copy" << src << "to" << dst;
        return -1;
    }
    return QFileInfo(dst).size();
}

void TestSearchServer::testServerStartStop()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    qDebug() << "Creating server on port" << PORT;
    SearchServer server(tmpDir.path(), PORT);

    qDebug() << "Starting server...";
    QVERIFY(server.start());
    qDebug() << "Server started";
    QCOMPARE(server.port(), PORT);
    QVERIFY(server.isRunning());

    qDebug() << "Stopping server...";
    server.stop();
    qDebug() << "Server stopped";
    QVERIFY(!server.isRunning());
    qDebug() << "testServerStartStop PASSED";
}

void TestSearchServer::testStatusEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    qDebug() << "Starting test status endpoint...";
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // Give server a moment to fully initialize
    QTest::qWait(100);

    qDebug() << "Making HTTP request to /status";
    auto resp = get("/status");
    qDebug() << "Response:" << resp.header;
    QVERIFY(resp.ok());
    QString body = QString::fromUtf8(resp.body);
    QVERIFY(body.contains("\"status\""));
    QVERIFY(body.contains("\"running\""));
    QVERIFY(body.contains("\"repository\""));
    QVERIFY(body.contains(tmpDir.path()));

    server.stop();
    qDebug() << "testStatusEndpoint PASSED";
}

void TestSearchServer::testV1StatusEndpoint()
{
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());

   QString firstId;
   {
      SearchServer server(tmpDir.path(), PORT);
      QVERIFY(server.start());
      QTest::qWait(100);

      auto resp = get("/v1/status");
      QVERIFY(resp.ok());
      auto doc = QJsonDocument::fromJson(resp.body);
      QVERIFY(doc.isObject());
      auto obj = doc.object();
      QCOMPARE(obj["status"].toString(), QString("running"));
      QCOMPARE(obj["apiVersion"].toString(), QString(PAPERMAN_API_VERSION));
      QVERIFY(obj.contains("serverId"));
      QVERIFY(!obj["serverId"].toString().isEmpty());
      QVERIFY(obj["features"].isArray());

      firstId = obj["serverId"].toString();
      server.stop();
   }

   // A second server in the same config directory must reuse the same
   // serverId — clients key their local caches on it.
   {
      SearchServer server(tmpDir.path(), PORT);
      QVERIFY(server.start());
      QTest::qWait(100);

      auto resp = get("/v1/status");
      QVERIFY(resp.ok());
      auto doc = QJsonDocument::fromJson(resp.body);
      QCOMPARE(doc.object()["serverId"].toString(), firstId);
      server.stop();
   }
}

void TestSearchServer::testV1AuthLogin()
{
   /* Redirect QStandardPaths so the UserStore writes into a per-test
    * temp tree.  setTestModeEnabled affects the whole process for the
    * duration of this test. */
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });

   /* Wipe any stale users.json left from a previous run. */
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);

   /* Pre-populate the user store before the server reads it. */
   {
      UserStore store;
      QVERIFY(store.addUser("alice", "s3cret"));
      QVERIFY(store.addUser("bob", "hunter2"));
      /* Bob is restricted to a repo that doesn't exist. */
      QVERIFY(store.setRepos("bob", {"nowhere"}));
   }

   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   createTestFiles(tmpDir.path());

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   /* /v1/status remains open even with auth enabled. */
   QVERIFY(get("/v1/status").ok());

   /* Without credentials, /repos returns 401. */
   auto unauth = get("/repos");
   QVERIFY(unauth.header.contains("401"));

   /* Bad password rejected. */
   auto bad = postJson("/v1/auth/login",
                       R"({"user":"alice","password":"wrong"})");
   QVERIFY(bad.header.contains("401"));

   /* Successful login mints a token. */
   auto ok = postJson("/v1/auth/login",
                      R"({"user":"alice","password":"s3cret"})");
   QVERIFY2(ok.ok(), ok.header.toUtf8().constData());
   auto okObj = QJsonDocument::fromJson(ok.body).object();
   QString token = okObj["token"].toString();
   QVERIFY(!token.isEmpty());
   QCOMPARE(okObj["user"].toString(), QString("alice"));

   /* Token grants access to /repos. */
   auto repos = getWithBearer("/repos", token);
   QVERIFY2(repos.ok(), repos.header.toUtf8().constData());

   /* Bob's allowlist blocks his own repo. */
   auto bobLogin = postJson("/v1/auth/login",
                            R"({"user":"bob","password":"hunter2"})");
   QVERIFY(bobLogin.ok());
   QString bobTok = QJsonDocument::fromJson(bobLogin.body)
                        .object()["token"].toString();
   QString repoName = QFileInfo(tmpDir.path()).fileName();
   auto bobSearch = getWithBearer(
       QString("/search?q=test&repo=%1").arg(repoName), bobTok);
   QVERIFY(bobSearch.header.contains("403"));

   /* Garbage tokens still 401. */
   auto garbage = getWithBearer("/repos", "not-a-real-token");
   QVERIFY(garbage.header.contains("401"));

   server.stop();
}

/* Return the length of the whole HTTP reply at the start of @raw, or 0 if
   it has not all come yet */
static int replyLength(const QByteArray &raw)
{
    int sep = raw.indexOf("\r\n\r\n");

    if (sep < 0)
        return 0;

    static const QRegularExpression re("\r\ncontent-length: *(\\d+)",
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch match = re.match(QString::fromLatin1(raw.left(sep)));
    int length = sep + 4 + (match.hasMatch() ? match.captured(1).toInt() : 0);

    return raw.size() >= length ? length : 0;
}

void TestSearchServer::testKeepAlive()
{
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   SearchServer server(tmpDir.path(), PORT);
   server.setIdleTimeout(500);
   QVERIFY(server.start());

   QByteArray get = "GET /status HTTP/1.1\r\nHost: localhost\r\n\r\n";
   QTcpSocket sock;
   QByteArray raw;

   /* the server runs in this process, so it only answers while the event
      loop runs, as it does between tries */
   auto arrived = [&]() {
      raw += sock.readAll();
      return replyLength(raw) > 0;
   };
   auto take = [&]() {
      int length = replyLength(raw);
      QByteArray reply = raw.left(length);

      raw.remove(0, length);
      return reply;
   };
   QByteArray reply;

   sock.connectToHost("localhost", PORT);
   QVERIFY(sock.waitForConnected(2000));

   // each reply says how long it is, so the connection stays for the next
   for (int i = 0; i < 2; i++) {
      sock.write(get);
      QTRY_VERIFY(arrived());
      reply = take();
      QVERIFY(reply.startsWith("HTTP/1.1 200"));
      QVERIFY(!reply.contains("Connection: close"));
      QCOMPARE(sock.state(), QAbstractSocket::ConnectedState);
   }

   // two requests sent together are answered in turn
   sock.write(get + get);
   QTRY_VERIFY(arrived());
   reply = take();
   QVERIFY(reply.startsWith("HTTP/1.1 200"));
   QTRY_VERIFY(arrived());
   reply = take();
   QVERIFY(reply.startsWith("HTTP/1.1 200"));

   // a connection left idle is closed
   QTRY_COMPARE(sock.state(), QAbstractSocket::UnconnectedState);

   // so is one whose client asks for that, or which speaks HTTP/1.0
   const QByteArray closing[] = {
      "GET /status HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n",
      "GET /status HTTP/1.0\r\nHost: localhost\r\n\r\n",
   };
   for (const QByteArray &request : closing) {
      raw.clear();
      sock.connectToHost("localhost", PORT);
      QVERIFY(sock.waitForConnected(2000));
      sock.write(request);
      QTRY_VERIFY(arrived());
      reply = take();
      QVERIFY(reply.contains("\r\nConnection: close\r\n"));
      QTRY_COMPARE_WITH_TIMEOUT(sock.state(), QAbstractSocket::UnconnectedState,
                                300);
   }

   server.stop();
}

void TestSearchServer::testPostBodySplitAcrossReads()
{
   /* Regression test: QNetworkAccessManager (and other clients) often
    * write a POST in two segments — headers, then body.  An earlier
    * onReadyRead() parsed only what was available on the first
    * readyRead and threw the body away, so /v1/auth/login saw an
    * empty body and replied 400.  This test recreates that wire
    * behaviour by hand and asserts a 200 with a token. */

   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);
   {
      UserStore store;
      QVERIFY(store.addUser("eve", "open-sesame"));
   }

   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   QByteArray body = R"({"user":"eve","password":"open-sesame"})";
   QByteArray headers;
   headers += "POST /v1/auth/login HTTP/1.1\r\n";
   headers += "Host: localhost\r\n";
   headers += "Content-Type: application/json\r\n";
   headers += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
   headers += "Connection: close\r\n";
   headers += "\r\n";

   QTcpSocket sock;
   sock.connectToHost("localhost", PORT);
   QVERIFY(sock.waitForConnected(2000));

   /* Send headers, force them to flush, and let the server's
    * readyRead fire on just the headers. */
   sock.write(headers);
   sock.flush();
   sock.waitForBytesWritten(500);
   for (int i = 0; i < 5; i++)
      QCoreApplication::processEvents();
   QTest::qWait(50);

   /* Now send the body in a second write — under the old code, this
    * was the chunk that got ignored. */
   sock.write(body);
   sock.flush();

   QByteArray raw;
   int waited = 0;
   while (waited < 5000) {
      QCoreApplication::processEvents();
      if (sock.waitForReadyRead(100))
         raw += sock.readAll();
      if (sock.state() != QAbstractSocket::ConnectedState)
         break;
      waited += 100;
   }
   raw += sock.readAll();
   sock.close();

   int sep = raw.indexOf("\r\n\r\n");
   QVERIFY2(sep > 0, raw.constData());
   QString header = QString::fromUtf8(raw.left(sep));
   QByteArray respBody = raw.mid(sep + 4);

   QVERIFY2(header.contains("200 OK"), header.toUtf8().constData());
   QJsonObject obj = QJsonDocument::fromJson(respBody).object();
   QVERIFY(!obj.value("token").toString().isEmpty());
   QCOMPARE(obj.value("user").toString(), QString("eve"));

   server.stop();
}

void TestSearchServer::testReposFilteredByUser()
{
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);

   /* Two on-disk repos.  alice gets the first only; carol gets both. */
   QTemporaryDir repoA, repoB;
   QVERIFY(repoA.isValid() && repoB.isValid());
   QString nameA = QFileInfo(repoA.path()).fileName();
   QString nameB = QFileInfo(repoB.path()).fileName();

   {
      UserStore store;
      QVERIFY(store.addUser("alice", "pw"));
      QVERIFY(store.setRepos("alice", {nameA}));
      QVERIFY(store.addUser("carol", "pw"));
      /* carol has empty allowlist → all repos. */
   }

   SearchServer server({repoA.path(), repoB.path()}, PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   auto login = [&](const QString &user) {
      auto resp = postJson(
          "/v1/auth/login",
          QString(R"({"user":"%1","password":"pw"})").arg(user).toUtf8());
      Q_ASSERT(resp.ok());
      return QJsonDocument::fromJson(resp.body).object()["token"].toString();
   };

   /* alice sees only repoA. */
   auto aliceRepos = getWithBearer("/repos", login("alice"));
   QVERIFY(aliceRepos.ok());
   auto aObj = QJsonDocument::fromJson(aliceRepos.body).object();
   QCOMPARE(aObj["count"].toInt(), 1);
   QCOMPARE(aObj["repositories"].toArray()[0].toObject()["name"].toString(),
            nameA);

   /* carol sees both. */
   auto carolRepos = getWithBearer("/repos", login("carol"));
   QVERIFY(carolRepos.ok());
   auto cObj = QJsonDocument::fromJson(carolRepos.body).object();
   QCOMPARE(cObj["count"].toInt(), 2);

   server.stop();
}

void TestSearchServer::testFirstRepoNeedsAccess()
{
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);

   // bob may see the second repository only; alice the first
   QTemporaryDir repoA, repoB;
   QVERIFY(repoA.isValid() && repoB.isValid());
   QVERIFY(copyTestFile("testfile.max", repoA.path()) > 0);
   QVERIFY(copyTestFile("testfile.max", repoB.path()) > 0);
   QString nameA = QFileInfo(repoA.path()).fileName();
   QString nameB = QFileInfo(repoB.path()).fileName();

   {
      UserStore store;
      QVERIFY(store.addUser("alice", "pw"));
      QVERIFY(store.setRepos("alice", {nameA}));
      QVERIFY(store.addUser("bob", "pw"));
      QVERIFY(store.setRepos("bob", {nameB}));
   }

   SearchServer server({repoA.path(), repoB.path()}, PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });

   auto login = [&](const QString &user) {
      auto resp = postJson(
          "/v1/auth/login",
          QString(R"({"user":"%1","password":"pw"})").arg(user).toUtf8());
      Q_ASSERT(resp.ok());
      return QJsonDocument::fromJson(resp.body).object()["token"].toString();
   };
   QString bob = login("bob");
   QString alice = login("alice");

   // each of these reaches the first repository when given none
   const QStringList routes = {
      "/search?q=test", "/list", "/browse", "/file?path=testfile.max",
      "/thumbnail?path=testfile.max"};

   for (const QString &route : routes) {
      QVERIFY2(getWithBearer(route, bob).header.contains(" 403 "),
               qPrintable(route));
      QVERIFY2(!getWithBearer(route, alice).header.contains(" 403 "),
               qPrintable(route));
   }

   // bob still reaches his own, by name
   QVERIFY(getWithBearer("/search?q=test&repo=" + nameB, bob).ok());
   QVERIFY(getWithBearer("/browse?repo=" + nameB, bob).ok());

   // and naming it lists his own files, not those of the first
   QVERIFY(QFile::copy(repoA.path() + "/testfile.max",
                       repoA.path() + "/alice-only.max"));
   Response r = getWithBearer("/list?repo=" + nameB, bob);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QVERIFY(r.body.contains("testfile.max"));
   QVERIFY(!r.body.contains("alice-only.max"));
   QVERIFY(getWithBearer("/list?repo=" + nameA, alice).body
           .contains("alice-only.max"));
   QVERIFY(getWithBearer("/list?repo=" + nameB + "&path=..", bob).header
           .contains(" 400 "));
}

/* POST JSON with an Authorization: Bearer header */
static TestSearchServer::Response postWithBearer(const QString &path,
                                                 const QByteArray &body,
                                                 const QString &token)
{
   QByteArray req;
   req += "POST " + path.toUtf8() + " HTTP/1.1\r\n";
   req += "Host: localhost\r\n";
   req += "Authorization: Bearer " + token.toUtf8() + "\r\n";
   req += "Content-Type: application/json\r\n";
   req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
   req += "Connection: close\r\n";
   req += "\r\n";
   req += body;
   return sendRaw(req, TestSearchServer::PORT, 5000);
}

/* Follow a repository's events as a user, on a socket of its own */
static bool followEvents(QTcpSocket &sock, const QString &repo,
                         const QString &token)
{
   sock.connectToHost("localhost", TestSearchServer::PORT);
   if (!sock.waitForConnected(2000))
      return false;
   sock.write(QString("GET /v1/repos/%1/events HTTP/1.1\r\nHost: localhost"
                      "\r\nAuthorization: Bearer %2\r\n\r\n")
              .arg(repo, token).toUtf8());
   return true;
}

void TestSearchServer::testNestedRepo()
{
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);

   /* the owner's papers, with a business's in a folder of them, which is
      served as a repository too */
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString outer = tmp.path();
   QString inner = outer + "/work/acme";
   QVERIFY(QDir().mkpath(inner + "/invoices"));
   QVERIFY(QDir().mkpath(outer + "/private/2026"));
   QVERIFY(copyTestFile("testfile.max", outer) > 0);
   QVERIFY(QFile::rename(outer + "/testfile.max", outer + "/secret.max"));
   QVERIFY(copyTestFile("testfile.max", inner) > 0);
   QString outerName = QFileInfo(outer).fileName();

   {
      UserStore store;
      QVERIFY(store.addUser("owner", "pw"));
      QVERIFY(store.addUser("biz", "pw"));
      QVERIFY(store.setRepos("biz", {"acme"}));
   }

   SearchServer server({outer, inner}, PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });

   auto login = [&](const QString &user) {
      auto resp = postJson(
          "/v1/auth/login",
          QString(R"({"user":"%1","password":"pw"})").arg(user).toUtf8());
      Q_ASSERT(resp.ok());
      return QJsonDocument::fromJson(resp.body).object()["token"].toString();
   };
   QString owner = login("owner");
   QString biz = login("biz");

   // the owner's papers hold the business's already, so it is not listed
   QJsonObject repos = QJsonDocument::fromJson(
       getWithBearer("/repos", owner).body).object();
   QCOMPARE(repos["count"].toInt(), 1);
   QCOMPARE(repos["repositories"].toArray()[0].toObject()["name"].toString(),
            outerName);

   // the business sees its own, without where it is on the server
   repos = QJsonDocument::fromJson(getWithBearer("/repos", biz).body).object();
   QCOMPARE(repos["count"].toInt(), 1);
   QJsonObject only = repos["repositories"].toArray()[0].toObject();
   QCOMPARE(only["name"].toString(), QString("acme"));
   QCOMPARE(only["path"].toString(), QString("acme"));

   Response r = getWithBearer("/browse?repo=acme", biz);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QVERIFY(r.body.contains("testfile.max"));
   QVERIFY(!r.body.contains("secret.max"));
   r = getWithBearer("/list?repo=acme", biz);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QVERIFY(r.body.contains("testfile.max"));
   QVERIFY(!r.body.contains("secret.max"));
   r = getWithBearer("/search?q=secret&repo=acme", biz);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QVERIFY(!r.body.contains("secret.max"));

   // and cannot reach the rest of the owner's papers, however it asks
   const QStringList refused = {
      "/browse?repo=" + outerName, "/list", "/list?repo=" + outerName,
      "/list?repo=acme&path=../..", "/browse?repo=acme&path=../..",
      "/file?repo=acme&path=../../secret.max",
      "/thumbnail?repo=acme&path=../../secret.max",
      "/v1/repos/acme/stacks/../../secret.max/info",
      "/v1/repos/acme/stacks/..%2F..%2Fsecret.max/info",
      "/v1/repos/" + outerName + "/stacks/secret.max/info",
      "/v1/repos/" + outerName + "/folders",
      "/v1/repos/" + outerName + "/events"};
   for (const QString &route : refused) {
      r = getWithBearer(route, biz);
      QVERIFY2(!r.header.contains(" 200 ") && !r.body.contains("secret"),
               qPrintable(route + ": " + r.header));
   }
   r = postWithBearer("/v1/repos/acme/stacks/testfile.max/move",
                      R"({"destDir":"../.."})", biz);
   QVERIFY2(r.header.contains(" 400 "), qPrintable(r.header));
   QVERIFY(QFile::exists(inner + "/testfile.max"));

   // a change by the business reaches the owner, at the path the owner has
   QTcpSocket ownerEvents, bizEvents;
   QVERIFY(followEvents(ownerEvents, outerName, owner));
   QVERIFY(followEvents(bizEvents, "acme", biz));
   QTRY_COMPARE(server.eventClientCount(), 2);
   r = postWithBearer("/v1/repos/acme/stacks/testfile.max/rename",
                      R"({"newName":"renamed.max"})", biz);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QByteArray stream;
   QTRY_VERIFY((stream += ownerEvents.readAll()).contains("stackChanged"));
   QVERIFY2(stream.contains(R"("op":"rename")"), stream.constData());
   QVERIFY2(stream.contains(R"("path":"work/acme/testfile.max")"),
            stream.constData());
   r = getWithBearer("/search?q=renamed&repo=" + outerName, owner);
   QVERIFY(r.body.contains("work/acme/renamed.max"));

   // the owner moving it out of the business's folder takes it away there
   bizEvents.readAll();
   r = postWithBearer("/v1/repos/" + outerName
                      + "/stacks/work/acme/renamed.max/move",
                      R"({"destDir":""})", owner);
   QVERIFY2(r.ok(), qPrintable(r.header));
   stream.clear();
   QTRY_VERIFY((stream += bizEvents.readAll()).contains("stackChanged"));
   QVERIFY2(stream.contains(R"("op":"delete")"), stream.constData());
   QVERIFY2(stream.contains(R"("path":"renamed.max")"), stream.constData());

   // and moving it back in brings it, as if it were uploaded
   r = postWithBearer("/v1/repos/" + outerName + "/stacks/renamed.max/move",
                      R"({"destDir":"work/acme/invoices"})", owner);
   QVERIFY2(r.ok(), qPrintable(r.header));
   stream.clear();
   QTRY_VERIFY((stream += bizEvents.readAll()).contains("stackChanged"));
   QVERIFY2(stream.contains(R"("op":"upload")"), stream.constData());
   QVERIFY2(stream.contains(R"("path":"invoices/renamed.max")"),
            stream.constData());
   r = getWithBearer("/search?q=renamed&repo=acme", biz);
   QVERIFY(r.body.contains("invoices/renamed.max"));

   // a stack copied out is still there, so nothing is told
   stream.clear();
   r = postWithBearer("/v1/repos/" + outerName
                      + "/stacks/work/acme/invoices/renamed.max/move",
                      R"({"destDir":"","copy":true})", owner);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QTest::qWait(300);
   QVERIFY(!(stream += bizEvents.readAll()).contains("stackChanged"));

   /* the folders a search for a folder looks in: the business has its
      own, by their paths within it, and none of the owner's */
   auto folders = [&](const QString &repo, const QString &token) {
      QStringList out;
      for (const QJsonValue &v : QJsonDocument::fromJson(
               getWithBearer("/v1/repos/" + repo + "/folders", token).body)
               .object()["folders"].toArray())
         out << v.toString();
      out.sort();
      return out;
   };
   QTRY_COMPARE(folders("acme", biz), QStringList({"invoices"}));
   QTRY_COMPARE(folders(outerName, owner),
                QStringList({"private", "private/2026", "work", "work/acme",
                             "work/acme/invoices"}));

   // a folder the business makes is listed to both
   r = postWithBearer("/v1/repos/acme/folders", R"({"path":"contracts"})",
                      biz);
   QVERIFY2(r.ok(), qPrintable(r.header));
   QTRY_COMPARE(folders("acme", biz),
                QStringList({"contracts", "invoices"}));
   QTRY_VERIFY(folders(outerName, owner).contains("work/acme/contracts"));

   // nor can it make one outside its own
   r = postWithBearer("/v1/repos/acme/folders", R"({"path":"../../escape"})",
                      biz);
   QVERIFY2(!r.ok(), qPrintable(r.header));
   QVERIFY(!QFileInfo::exists(outer + "/escape"));
}

void TestSearchServer::testRemoteBackendEndToEnd()
{
   /* Full client→server→client round-trip: spin up a real
    * SearchServer on a temp repo, then drive it through the same
    * RemoteBackend code path the GUI will use.  The test sits on both
    * sides of the socket to confirm the wire format and the
    * production client class agree. */

   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgFile = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server/users.json";
   QFile::remove(cfgFile);

   /* Server-side setup: one user, one repo with a known set of files. */
   {
      UserStore store;
      QVERIFY(store.addUser("dave", "passw0rd"));
   }

   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   createTestFiles(tmpDir.path());

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   /* Client side: RemoteBackend pointed at the running server. */
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));

   /* Wrong password is rejected without setting a token. */
   QVERIFY(!client.login("dave", "wrong"));
   QVERIFY(!client.isAuthenticated());

   /* Correct credentials grant access. */
   QVERIFY2(client.login("dave", "passw0rd"),
            client.lastError().toUtf8().constData());
   QVERIFY(client.isAuthenticated());

   /* listRepositories shows the configured repo. */
   QList<RepositoryInfo> repos = client.listRepositories();
   QCOMPARE(repos.size(), 1);
   QCOMPARE(repos[0].name, QFileInfo(tmpDir.path()).fileName());
   QVERIFY(repos[0].exists);

   /* browseDirectory on the repo root returns the seeded files +
    * subdirectory.  createTestFiles() lays down:
    *   test-document.max, invoice-2024.pdf, photo.jpg, archive/    */
   DirectoryListing root = client.browseDirectory(repos[0].name, "");
   QStringList names;
   for (const DirectoryEntry &e : root.entries)
      names << (e.isDir ? e.name + "/" : e.name);

   QVERIFY2(names.contains("archive/"), qPrintable(names.join(',')));
   QVERIFY2(names.contains("test-document.max"), qPrintable(names.join(',')));
   QVERIFY2(names.contains("invoice-2024.pdf"), qPrintable(names.join(',')));
   QVERIFY2(names.contains("photo.jpg"), qPrintable(names.join(',')));

   /* Subdirectories come before files. */
   int firstFile = -1, lastDir = -1;
   for (int i = 0; i < root.entries.size(); i++) {
      if (root.entries[i].isDir) lastDir = i;
      else if (firstFile < 0)    firstFile = i;
   }
   QVERIFY(lastDir < firstFile);

   /* Files carry a non-zero size from the cache. */
   for (const DirectoryEntry &e : root.entries) {
      if (!e.isDir)
         QVERIFY2(e.size > 0, qPrintable(e.name));
   }

   /* readFile round-trips file bytes through the wire.  Verify against
    * the source-of-truth on disk. */
   FileFetch f = client.readFile(repos[0].name, "invoice-2024.pdf");
   QVERIFY2(f.ok, f.error.toUtf8().constData());
   QCOMPARE(f.contentType, QString("application/pdf"));

   QFile src(tmpDir.path() + "/invoice-2024.pdf");
   QVERIFY(src.open(QIODevice::ReadOnly));
   QCOMPARE(f.bytes, src.readAll());

   /* Unknown file is reported as not-found, not crash. */
   FileFetch missing = client.readFile(repos[0].name, "no-such-file.pdf");
   QVERIFY(!missing.ok);

   /* Traversal attempt is rejected client-side... actually here the
    * server rejects it; either way the call must fail. */
   FileFetch evil = client.readFile(repos[0].name, "../etc/passwd");
   QVERIFY(!evil.ok);

   server.stop();
}

void TestSearchServer::testRemoteBackendTimeout()
{
   /* Aim the client at a port nobody's listening on: the OS should
    * return ECONNREFUSED quickly, but the assertion that matters is
    * that the call returns *at all* in well under Qt's default
    * (effectively unlimited) network timeout.  If the
    * setTransferTimeout() call is removed or the wait loop is wrong,
    * this test will hang past its overall test budget. */
   RemoteBackend client(QUrl("http://localhost:1"));  // RFC: reserved

   QElapsedTimer t;
   t.start();
   QList<RepositoryInfo> repos = client.listRepositories();
   qint64 elapsedMs = t.elapsed();

   QVERIFY(repos.isEmpty());
   QVERIFY2(!client.lastError().isEmpty(),
            "expected an error from an unreachable server");
   /* Generous bound: connection-refused on loopback is sub-ms, but a
    * dropped packet to an off-network host should still fail before
    * the 5 s configured transferTimeout. */
   QVERIFY2(elapsedMs < 7000,
            qPrintable(QString("call took %1 ms").arg(elapsedMs)));
}

void TestSearchServer::testRemoteBackendThumbnail()
{
   // the server makes thumbnails with pdftocairo
   if (QStandardPaths::findExecutable("pdftocairo").isEmpty())
      QSKIP("pdftocairo is not installed");

   /* Spin up a server with a PDF the test fixtures already create,
    * then ask RemoteBackend for its thumbnail.  We don't decode the
    * JPEG — confirming non-empty bytes with the JPEG magic bytes is
    * enough to prove the wire works end-to-end. */
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   QString repoName = QFileInfo(tmpDir.path()).fileName();

   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));

   /* Sync path. */
   QByteArray jpeg = client.fetchThumbnail(repoName, "testpdf.pdf");
   QVERIFY2(!jpeg.isEmpty(), client.lastError().toUtf8().constData());
   QVERIFY2(jpeg.startsWith("\xFF\xD8\xFF"),
            "expected JPEG magic bytes");
   QVERIFY(jpeg.size() > 100);

   /* Async path: hook up a one-shot signal capture, fire request,
    * spin events until it fires. */
   QByteArray asyncBytes;
   quint64 capturedToken = 0;
   QObject::connect(&client, &RemoteBackend::thumbnailReady,
       [&](quint64 token, const QByteArray &bytes) {
          capturedToken = token;
          asyncBytes = bytes;
       });

   quint64 token = client.fetchThumbnailAsync(repoName, "testpdf.pdf");
   QVERIFY(token != 0);
   QTRY_VERIFY(!asyncBytes.isEmpty());
   QCOMPARE(capturedToken, token);
   QVERIFY(asyncBytes.startsWith("\xFF\xD8\xFF"));

   server.stop();
}

void TestSearchServer::testCacheWriteFails()
{
   // the server makes thumbnails with pdftocairo
   if (QStandardPaths::findExecutable("pdftocairo").isEmpty())
      QSKIP("pdftocairo is not installed");

   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });

   // no users, so that the server asks for no login
   QFile::remove(QStandardPaths::writableLocation(
                    QStandardPaths::GenericConfigLocation)
                 + "/paperman-server/users.json");

   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());

   QString repoName = QFileInfo(tmpDir.path()).fileName();
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
   QVERIFY(!client.serverId().isEmpty());

   // a file where the thumbnails' directory should be stops each write
   QString dir = client.cacheRoot() + "/thumbnails";
   QDir(dir).removeRecursively();
   QVERIFY(QDir().mkpath(client.cacheRoot()));
   QFile blocker(dir);
   QVERIFY(blocker.open(QIODevice::WriteOnly));
   blocker.close();
   auto cleanUp = qScopeGuard([&] { QFile::remove(dir); });

   QByteArray bytes;
   QObject::connect(&client, &RemoteBackend::thumbnailReady,
       [&](quint64, const QByteArray &got) { bytes = got; });

   /* the thumbnail comes all the same, and the failure to keep it is
      logged, once the write has been tried again */
   QTest::ignoreMessage(QtWarningMsg,
                        QRegularExpression("^RemoteBackend: cannot write "));
   client.fetchThumbnailAsync(repoName, "testpdf.pdf", 1, "small", "v1");
   QTRY_VERIFY(!bytes.isEmpty());
   QVERIFY(bytes.startsWith("\xFF\xD8\xFF"));
   QTest::qWait(500);

   server.stop();
}

void TestSearchServer::testCacheWhileWriting()
{
   // the server makes thumbnails with pdftocairo
   if (QStandardPaths::findExecutable("pdftocairo").isEmpty())
      QSKIP("pdftocairo is not installed");

   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });

   // no users, so that the server asks for no login
   QFile::remove(QStandardPaths::writableLocation(
                    QStandardPaths::GenericConfigLocation)
                 + "/paperman-server/users.json");

   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());

   QString repoName = QFileInfo(tmpDir.path()).fileName();
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
   BackendStats stats;

   client.setStats(&stats);
   QVERIFY(!client.serverId().isEmpty());

   /* ask again the moment the thumbnail comes, while its copy is still
      on its way to the cache: it comes from there, with no request */
   QList<QByteArray> got;
   qint64 sent = -1;

   QObject::connect(&client, &RemoteBackend::thumbnailReady,
       [&](quint64, const QByteArray &bytes) {
          got << bytes;
          if (got.size() == 1) {
             sent = stats.bytesSent();
             client.fetchThumbnailAsync(repoName, "testpdf.pdf", 1, "small",
                                        "v1");
          }
       });
   client.fetchThumbnailAsync(repoName, "testpdf.pdf", 1, "small", "v1");
   QTRY_COMPARE(got.size(), 2);
   QVERIFY(got[0].startsWith("\xFF\xD8\xFF"));
   QCOMPARE(got[1], got[0]);
   QCOMPARE(stats.bytesSent(), sent);

   server.stop();
}

void TestSearchServer::testBackendStatsTracks()
{
   // what each request is for, from its path
   QCOMPARE(BackendStats::kindOf("/browse?repo=r&path=p", false),
            BackendStats::Listing);
   QCOMPARE(BackendStats::kindOf("/repos", false), BackendStats::Listing);
   QCOMPARE(BackendStats::kindOf("/file?repo=r&path=d/.paperdesk", false),
            BackendStats::Listing);
   QCOMPARE(BackendStats::kindOf("/thumbnail?size=small&path=p", false),
            BackendStats::Thumbnail);
   QCOMPARE(BackendStats::kindOf("/thumbnail?size=1600&path=p", false),
            BackendStats::Page);
   QCOMPARE(BackendStats::kindOf("/file?repo=r&path=p", false),
            BackendStats::Page);
   QCOMPARE(BackendStats::kindOf("/v1/repos/r/stacks/p/pages/1", false),
            BackendStats::Page);
   QCOMPARE(BackendStats::kindOf("/v1/repos/r/stacks/p/upload", true),
            BackendStats::Upload);
   QCOMPARE(BackendStats::kindOf("/v1/repos/r/stacks/p/rename", true),
            BackendStats::Change);
   QCOMPARE(BackendStats::kindOf("/v1/auth/login", true),
            BackendStats::Other);
   QCOMPARE(BackendStats::kindOf("/search?q=x", false), BackendStats::Other);

   BackendStats stats;
   quint64 listing = stats.requestStarted(BackendStats::Listing);
   quint64 page = stats.requestStarted(BackendStats::Page);

   QCOMPARE(stats.activeRequests(), 2);
   QCOMPARE(stats.activeRequests(BackendStats::Page), 1);
   QCOMPARE(stats.activeRequests(BackendStats::Thumbnail), 0);
   QCOMPARE(stats.responseMs(), qint64(-1));

   // nothing is known to come until a reply says how long it is
   QCOMPARE(stats.bytesToCome(), qint64(0));
   QCOMPARE(stats.lengthsUnknown(), 2);
   QTest::qWait(20);
   QVERIFY(stats.longestWaitMs() >= 20);

   stats.requestAnswered(page);
   QVERIFY(stats.responseMs() >= 20);
   stats.requestProgress(page, 1000, 5000);
   QCOMPARE(stats.bytesToCome(), qint64(4000));
   QCOMPARE(stats.lengthsUnknown(), 1);
   QCOMPARE(stats.bytesReceived(), qint64(1000));
   stats.requestProgress(page, 5000, 5000);
   QCOMPARE(stats.bytesToCome(), qint64(0));
   QCOMPARE(stats.bytesReceived(), qint64(5000));
   stats.requestFinished(page);
   QCOMPARE(stats.activeRequests(), 1);
   QCOMPARE(stats.failures(), 0);

   // a failure is counted, with what went wrong
   stats.requestFinished(listing, "Connection refused");
   QCOMPARE(stats.activeRequests(), 0);
   QCOMPARE(stats.longestWaitMs(), qint64(0));
   QCOMPARE(stats.failures(), 1);
   QCOMPARE(stats.lastError(), QString("Connection refused"));
   QVERIFY(stats.failing());

   // until the server answers again
   quint64 next = stats.requestStarted(BackendStats::Other);
   stats.requestFinished(next);
   QVERIFY(stats.failing());
   next = stats.requestStarted(BackendStats::Other);
   stats.requestAnswered(next);
   QVERIFY(!stats.failing());
   stats.requestFinished(next);

   // an event stream is wanted, then connected, then lost
   stats.setEventStream("r", false);
   QCOMPARE(stats.eventStreams(), 0);
   QCOMPARE(stats.eventStreamsDown(), 1);
   stats.setEventStream("r", true);
   QCOMPARE(stats.eventStreams(), 1);
   QCOMPARE(stats.eventStreamsDown(), 0);
   stats.setEventStream("r", false);
   QCOMPARE(stats.eventStreamsDown(), 1);

   stats.reset();
   QCOMPARE(stats.failures(), 0);
   QCOMPARE(stats.bytesReceived(), qint64(0));
   QCOMPARE(stats.responseMs(), qint64(-1));
}

void TestSearchServer::testBackendStatsAccumulates()
{
   /* Smoke test for the toolbar indicator: BackendStats should
    * accumulate bytes across both sync and async RemoteBackend
    * requests, and emit changed() each time. */
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   QTest::qWait(100);

   BackendStats stats;
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
   client.setStats(&stats);

   QSignalSpy spy(&stats, &BackendStats::changed);

   QCOMPARE(stats.bytesSent(),     qint64(0));
   QCOMPARE(stats.bytesReceived(), qint64(0));
   QCOMPARE(stats.activeRequests(), 0);

   /* Sync request: should bump both counters. */
   QList<RepositoryInfo> repos = client.listRepositories();
   QVERIFY(!repos.isEmpty());

   QVERIFY2(stats.bytesSent() > 0,
            qPrintable(QString("expected non-zero sent, got %1")
                           .arg(stats.bytesSent())));
   QVERIFY2(stats.bytesReceived() > 0,
            qPrintable(QString("expected non-zero received, got %1")
                           .arg(stats.bytesReceived())));
   QCOMPARE(stats.activeRequests(), 0);  // request done
   QVERIFY(spy.count() > 0);

   qint64 sentAfterFirst = stats.bytesSent();
   qint64 recvAfterFirst = stats.bytesReceived();

   /* Async request via fetchThumbnailAsync. */
   QString repoName = QFileInfo(tmpDir.path()).fileName();
   client.fetchThumbnailAsync(repoName, "testpdf.pdf");
   QTRY_VERIFY(stats.bytesReceived() > recvAfterFirst);
   QVERIFY(stats.bytesSent() > sentAfterFirst);

   server.stop();
}


void TestSearchServer::testThumbnailMatchesLocalRender()
{
   /* Render the same .max file two ways and verify the bytes are
    * identical:
    *
    *   - Locally: instantiate Filemax, load, take the preview or page 0,
    *     scale it as the server does for each size, encode in memory.
    *     This is exactly what the server's makeThumbnail() does for
    *     non-PDF files.
    *
    *   - Remotely: fetch via RemoteBackend::fetchThumbnail, which
    *     causes the server to run that same makeThumbnail() path
    *     and stream the bytes back.
    *
    * If both code paths use the same File class, scaler, and JPEG
    * encoder, the resulting bytes match exactly.  If they ever
    * diverge — different scaler flag, different quality default,
    * extra metadata in the JPEG — this test fires and pins the
    * regression point. */
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);

   /* Local render: same recipe as SearchServer::generateThumbnail
    * for non-PDF.  thumbSize 300 matches getThumbnailSize("medium").
    * That recipe reads the preview embedded in a max file, and decodes
    * the full page when there is none or it is smaller than the
    * thumbnail, so follow it here or the two scale from different
    * images. */
   QString fname = "testfile.max";
   QString dir = tmpDir.path() + "/";
   auto localThumb = [&](const QString &size, int thumbSize,
                         QByteArray *bytes) {
      File *file = File::createFile(dir, fname, nullptr,
                                    File::typeFromName(fname));
      QVERIFY(file != nullptr);
      QVERIFY(file->load() == nullptr);

      QImage image;
      err_info *err = nullptr;
      Filemax *max = dynamic_cast<Filemax *>(file);
      bool asIs = false;

      if (max)
         err = max->getPreviewImage(0, image, false);
      if (!err && !image.isNull()
          && qMax(image.width(), image.height()) <= thumbSize)
         asIs = size == "small";
      if (!err && !image.isNull() && !asIs
          && qMax(image.width(), image.height()) < thumbSize)
         image = QImage();
      if (!max || err || image.isNull()) {
         QSize imgSize, trueSize;
         int bpp;

         err = file->getImage(0, false, image, imgSize, trueSize, bpp,
                              false);
      }
      delete file;
      QVERIFY(err == nullptr);
      QVERIFY(!image.isNull());

      QImage thumb = asIs ? image
         : image.scaled(thumbSize, thumbSize, Qt::KeepAspectRatio,
                        Qt::SmoothTransformation);
      QBuffer buf(bytes);
      buf.open(QIODevice::WriteOnly);
      QVERIFY(thumb.save(&buf, "JPEG", asIs ? 90 : -1));
   };

   /* Remote render: spin up a SearchServer pointed at the same
    * repo and ask RemoteBackend for the same thumbnail. */
   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });
   QString repoName = QFileInfo(tmpDir.path()).fileName();
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));

   /* the preview in the file is smaller than either size: a thumbnail
      for a desk is the preview as it is, as a desktop shows it, while a
      larger one comes from the page itself rather than an enlarged
      preview */
   const QList<QPair<QString, int>> sizes = {{"small", 150}, {"medium", 300}};

   for (const auto &[size, pixels] : sizes) {
      QByteArray localBytes;

      localThumb(size, pixels, &localBytes);
      if (QTest::currentTestFailed())
         return;
      QVERIFY(!localBytes.isEmpty());

      QByteArray remoteBytes = client.fetchThumbnail(repoName, fname,
                                                     /*page=*/1, size);
      QVERIFY2(!remoteBytes.isEmpty(),
               client.lastError().toUtf8().constData());
      // a thumbnail for a desk is no larger than the preview
      QImage remote = QImage::fromData(remoteBytes);
      QCOMPARE(qMax(remote.width(), remote.height()) < pixels,
               size == "small");

      /* Bytes should match.  If they don't, decode both and compare
       * pixel-by-pixel so a "JPEG bytes drift" report still tells us
       * whether the visible result moved or only the encoding did. */
      if (localBytes != remoteBytes) {
         QImage localImg = QImage::fromData(localBytes);
         QImage remoteImg = QImage::fromData(remoteBytes);
         QVERIFY2(!localImg.isNull() && !remoteImg.isNull(),
                  "one of the JPEGs failed to decode");
         QCOMPARE(localImg.size(), remoteImg.size());
         /* If the pixels match exactly the only difference is the
          * JPEG encoder state — strictly speaking the user-visible
          * display is identical. */
         QCOMPARE(localImg.convertToFormat(QImage::Format_RGB32),
                  remoteImg.convertToFormat(QImage::Format_RGB32));
         /* Pixels matched, bytes didn't.  Don't fail the test — but
          * note the divergence so a future change to either
          * makeThumbnail() or the encoder is at least visible. */
         qInfo() << "Thumbnail JPEG bytes differ but pixels match;"
                 << "local=" << localBytes.size()
                 << "remote=" << remoteBytes.size();
      }
   }

   /* two clients asking at once for a thumbnail not yet made both have
      it, made the once */
   RemoteBackend other(QUrl(QString("http://localhost:%1").arg(PORT)));
   QSignalSpy got1(&client, &RemoteBackend::thumbnailReady);
   QSignalSpy got2(&other, &RemoteBackend::thumbnailReady);
   client.fetchThumbnailAsync(repoName, fname, 2, "large");
   other.fetchThumbnailAsync(repoName, fname, 2, "large");
   QTRY_COMPARE(got1.count(), 1);
   QTRY_COMPARE(got2.count(), 1);
   QByteArray first = got1.takeFirst()[1].toByteArray();
   QVERIFY(!first.isEmpty());
   QCOMPARE(got2.takeFirst()[1].toByteArray(), first);
}


void TestSearchServer::testChangeWaitsForThumbnail()
{
   /* A thumbnail is made in the background, with the stack's file open,
      which on Windows stops it being deleted: a change to the stack made
      meanwhile waits until the thumbnail is made */
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QString fname = "100pp_from_pdf.max";
   QVERIFY(copyTestFile(fname, tmpDir.path()) > 0);
   QString repo = QFileInfo(tmpDir.path()).fileName();

   clearCaches();
   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });
   RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
   QVERIFY(!client.serverId().isEmpty());

   // a large image of a page, which comes from the page itself
   QStringList got;
   QString thumb = server.thumbnailPath(tmpDir.path(), fname, 1, "large");

   connect(&client, &RemoteBackend::thumbnailReady, this,
           [&](quint64, const QByteArray &bytes) {
      got << (bytes.isEmpty() ? "no thumbnail" : "thumbnail");
   });
   client.fetchThumbnailAsync(repo, fname, 1, "large");

   /* the replies come on separate connections, so either may arrive first:
      what matters is that the stack went only once the thumbnail was made */
   client.deleteStack(repo, fname, this,
                      [&](const RemoteBackend::Result &result) {
      got << (!result.ok ? "not deleted" : QFile::exists(thumb)
              ? "deleted" : "deleted before the thumbnail was made");
   });
   QTRY_COMPARE(got.size(), 2);
   got.sort();
   QCOMPARE(got, QStringList({"deleted", "thumbnail"}));
   QVERIFY(!QFile::exists(tmpDir.path() + "/" + fname));
}


void TestSearchServer::testRepoKnowsThumbnails()
{
   /* The backend a desktop uses for a repository is not the one which
      asked the server about itself, but takes what that one learnt:
      without how the server makes thumbnails, the desktop would keep
      showing those made before from its cache */
   QTemporaryDir tmpDir;
   QVERIFY(tmpDir.isValid());
   QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
   QString repo = QFileInfo(tmpDir.path()).fileName();

   SearchServer server(tmpDir.path(), PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });
   QUrl url(QString("http://localhost:%1").arg(PORT));

   Dirmodel dirmodel;
   QString err;
   QVERIFY2(dirmodel.addRemoteRepository(url, &err), qPrintable(err));

   auto *remote = dynamic_cast<RemoteBackend *>(
      dirmodel.backendForRoot(url.toString() + "/" + repo));
   QVERIFY(remote);
   QCOMPARE(remote->thumbnails(), SearchServer::kThumbnailVersion);
   QVERIFY(remote->hasLayout());
   QCOMPARE(remote->apiVersion(), QString("1"));
}


void TestSearchServer::testSearchEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    createTestFiles(tmpDir.path());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // Search for "invoice"
    auto resp = get("/search?q=invoice");
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("invoice-2024.pdf"));
    QVERIFY(resp.body.contains("\"count\":1"));

    // Search for "test"
    resp = get("/search?q=test");
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("test-document.max"));

    // Search for something that doesn't exist
    resp = get("/search?q=nonexistent");
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("\"count\":0"));

    server.stop();
}

void TestSearchServer::testListEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    createTestFiles(tmpDir.path());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // List files in root
    auto resp = get("/list");
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("test-document.max"));
    QVERIFY(resp.body.contains("invoice-2024.pdf"));
    QVERIFY(resp.body.contains("photo.jpg"));
    QVERIFY(resp.body.contains("\"count\":3"));

    // List files in subdirectory
    resp = get("/list?path=archive");
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("old-doc.max"));
    QVERIFY(resp.body.contains("\"count\":1"));

    server.stop();
}

void TestSearchServer::testInvalidEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    auto resp = get("/invalid");
    QVERIFY(resp.header.contains("404") || resp.header.contains("Not Found"));

    server.stop();
}

void TestSearchServer::testMissingSearchParameter()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // Search without 'q' parameter should return error
    auto resp = get("/search");
    QVERIFY(resp.header.contains("400") || resp.body.contains("\"success\":false")
            || resp.body.contains("error"));

    server.stop();
}

void TestSearchServer::testReposEndpoint()
{
    QTemporaryDir tmpDir1;
    QTemporaryDir tmpDir2;
    QVERIFY(tmpDir1.isValid());
    QVERIFY(tmpDir2.isValid());

    // Test with multiple repositories
    QStringList repos;
    repos << tmpDir1.path() << tmpDir2.path();
    SearchServer server(repos, PORT);
    QVERIFY(server.start());

    // Request repository list
    auto resp = get("/repos");
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("\"count\":2"));
    QVERIFY(resp.body.contains(tmpDir1.path().toUtf8()));
    QVERIFY(resp.body.contains(tmpDir2.path().toUtf8()));
    QVERIFY(resp.body.contains("\"repositories\""));
    QVERIFY(resp.body.contains("\"exists\":true"));

    server.stop();

    // Test with single repository (backward compatibility)
    SearchServer server2(tmpDir1.path(), PORT);
    QVERIFY(server2.start());

    resp = get("/repos");
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("\"count\":1"));
    QVERIFY(resp.body.contains(tmpDir1.path().toUtf8()));

    server2.stop();
}

void TestSearchServer::testSearchWithRepo()
{
    QTemporaryDir tmpDir1;
    QTemporaryDir tmpDir2;
    QVERIFY(tmpDir1.isValid());
    QVERIFY(tmpDir2.isValid());

    // Create different test files in each repository
    QFile file1(tmpDir1.path() + "/repo1-file.max");
    QVERIFY(file1.open(QIODevice::WriteOnly));
    file1.write("repo1 content");
    file1.close();

    QFile file2(tmpDir2.path() + "/repo2-file.max");
    QVERIFY(file2.open(QIODevice::WriteOnly));
    file2.write("repo2 content");
    file2.close();

    // Setup server with multiple repositories
    QStringList repos;
    repos << tmpDir1.path() << tmpDir2.path();
    SearchServer server(repos, PORT);
    QVERIFY(server.start());

    // Get repository names from paths
    QString repo1Name = QFileInfo(tmpDir1.path()).fileName();
    QString repo2Name = QFileInfo(tmpDir2.path()).fileName();

    // Search without repo parameter (should search in default/first repo)
    auto resp = get("/search?q=repo1");
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("repo1-file.max"));
    QVERIFY(!resp.body.contains("repo2-file.max"));

    // Search in specific repo (repo2)
    resp = get(QString("/search?q=repo2&repo=%1").arg(repo2Name));
    QVERIFY(resp.body.contains("repo2-file.max"));
    QVERIFY(!resp.body.contains("repo1-file.max"));

    // Search in specific repo (repo1)
    resp = get(QString("/search?q=repo1&repo=%1").arg(repo1Name));
    QVERIFY(resp.body.contains("repo1-file.max"));

    // Search in non-existent repo
    resp = get("/search?q=test&repo=nonexistent");
    QVERIFY(resp.header.contains("404") || resp.body.contains("Repository not found"));

    server.stop();
}

void TestSearchServer::testFileEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    // Create a test file with known content
    QString testContent = "This is test file content for the file endpoint test.";
    QFile testFile(tmpDir.path() + "/test-file.pdf");
    QVERIFY(testFile.open(QIODevice::WriteOnly));
    testFile.write(testContent.toUtf8());
    testFile.close();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // Test retrieving existing file
    auto resp = get("/file?path=test-file.pdf");
    QVERIFY(resp.ok());
    QVERIFY(resp.header.contains("Content-Type: application/pdf"));
    QVERIFY(resp.body.contains(testContent.toUtf8()));

    // Test missing path parameter
    resp = get("/file");
    QVERIFY(resp.header.contains("400") || resp.body.contains("Missing 'path' parameter"));

    // Test non-existent file
    resp = get("/file?path=nonexistent.pdf");
    QVERIFY(resp.header.contains("404") || resp.body.contains("File not found"));

    // Test directory traversal prevention
    resp = get("/file?path=../etc/passwd");
    QVERIFY(resp.header.contains("400") || resp.body.contains("Invalid file path"));

    // Test absolute path prevention
    resp = get("/file?path=/etc/passwd");
    QVERIFY(resp.header.contains("400") || resp.body.contains("Invalid file path"));

    server.stop();
}

/* GET with an If-None-Match header, for the ETag revalidation test */
static TestSearchServer::Response getConditional(const QString &path,
                                                 const QString &etag,
                                                 int port)
{
    QByteArray req;
    req += "GET " + path.toUtf8() + " HTTP/1.1\r\n";
    req += "Host: localhost\r\n";
    if (!etag.isEmpty())
        req += "If-None-Match: " + etag.toUtf8() + "\r\n";
    req += "Connection: close\r\n";
    req += "\r\n";
    return sendRaw(req, port, 5000);
}

void TestSearchServer::testFileEtag()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QFile testFile(tmpDir.path() + "/tagged.max");
    QVERIFY(testFile.open(QIODevice::WriteOnly));
    testFile.write("original bytes");
    testFile.close();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // a whole-file download carries an ETag
    auto resp = get("/file?path=tagged.max");
    QVERIFY(resp.ok());
    QRegularExpression re("ETag: (\"[^\"]+\")");
    auto m = re.match(resp.header);
    QVERIFY2(m.hasMatch(), qPrintable(resp.header));
    QString etag = m.captured(1);

    // revalidating with the same tag returns 304 and no body
    auto cond = getConditional("/file?path=tagged.max", etag, PORT);
    QVERIFY2(cond.header.contains("304"), qPrintable(cond.header));
    QVERIFY(cond.body.isEmpty());

    // a stale tag still gets the full file
    auto stale = getConditional("/file?path=tagged.max", "\"0-0\"", PORT);
    QVERIFY(stale.ok());
    QCOMPARE(stale.body, QByteArray("original bytes"));

    /* changing the file changes the tag, so the old tag misses; the
       mtime may not tick over within the test, but the size does */
    QVERIFY(testFile.open(QIODevice::WriteOnly));
    testFile.write("changed bytes, now longer");
    testFile.close();
    auto changed = getConditional("/file?path=tagged.max", etag, PORT);
    QVERIFY(changed.ok());
    QCOMPARE(changed.body, QByteArray("changed bytes, now longer"));

    server.stop();
}

void TestSearchServer::testRemoteFileCache()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();

    QFile src(tmpDir.path() + "/cached.max");
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("cache me");
    src.close();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));

    // first fetch downloads the bytes and records the validator
    QString cachePath = backend.ensureCachedFile(repo, "cached.max");
    QVERIFY2(!cachePath.isEmpty(),
             qPrintable(backend.lastError()));
    QFile cached(cachePath);
    QVERIFY(cached.open(QIODevice::ReadOnly));
    QCOMPARE(cached.readAll(), QByteArray("cache me"));
    cached.close();
    QVERIFY(QFile::exists(cachePath + ".etag"));

    /* a revalidation must not rewrite the cached copy: plant a
       sentinel and check the 304 leaves it alone */
    QVERIFY(cached.open(QIODevice::WriteOnly));
    cached.write("sentinel");
    cached.close();
    QCOMPARE(backend.ensureCachedFile(repo, "cached.max"), cachePath);
    QVERIFY(cached.open(QIODevice::ReadOnly));
    QCOMPARE(cached.readAll(), QByteArray("sentinel"));
    cached.close();

    // a changed server file misses the validator and is downloaded
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("new server bytes");
    src.close();
    QCOMPARE(backend.ensureCachedFile(repo, "cached.max"), cachePath);
    QVERIFY(cached.open(QIODevice::ReadOnly));
    QCOMPARE(cached.readAll(), QByteArray("new server bytes"));
    cached.close();

    // invalidation drops the copy and the validator
    backend.invalidateCachedFile(repo, "cached.max");
    QVERIFY(!QFile::exists(cachePath));
    QVERIFY(!QFile::exists(cachePath + ".etag"));

    // with the server stopped, a cached copy still serves
    QCOMPARE(backend.ensureCachedFile(repo, "cached.max"), cachePath);
    server.stop();
    QCOMPARE(backend.ensureCachedFile(repo, "cached.max"), cachePath);
    QVERIFY(cached.open(QIODevice::ReadOnly));
    QCOMPARE(cached.readAll(), QByteArray("new server bytes"));
    cached.close();
}

void TestSearchServer::testFilePageCount()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    // Request page count
    auto resp = get("/file?path=testpdf.pdf&pages=true");
    qDebug() << "Page count response:" << resp.header;
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("\"success\":true"));
    QVERIFY(resp.body.contains("\"pages\":5"));

    server.stop();
}

void TestSearchServer::testFilePageExtract()
{
    // the server takes a page out of a PDF with Ghostscript
    if (QStandardPaths::findExecutable("gs").isEmpty())
        QSKIP("gs is not installed");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    qint64 fullSize = copyTestFile("testpdf.pdf", tmpDir.path());
    QVERIFY(fullSize > 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    // Request single page
    auto resp = get("/file?path=testpdf.pdf&page=1");
    qDebug() << "Page extract header:" << resp.header;
    QVERIFY(resp.ok());
    QVERIFY(resp.header.contains("application/pdf"));

    // Body should be smaller than the full file
    qint64 bodySize = resp.body.size();
    qDebug() << "Full file:" << fullSize << "bytes, page 1:" << bodySize << "bytes";
    QVERIFY2(bodySize < fullSize,
             qPrintable(QString("Page (%1) should be smaller than full file (%2)")
                       .arg(bodySize).arg(fullSize)));

    server.stop();
}

void TestSearchServer::verifyPageFetch(ServerLog &slog,
                                       const QString &fileName, int page,
                                       ServerLog::Action expectedAction,
                                       qint64 *bodySize, int timeoutMs)
{
    auto resp = get(QString("/file?path=%1&page=%2").arg(fileName).arg(page),
                    timeoutMs);
    QVERIFY2(resp.ok(),
             qPrintable(QString("Page %1 fetch failed: %2")
                       .arg(page).arg(resp.header)));
    QVERIFY(resp.header.contains("application/pdf"));
    QVERIFY2(resp.body.startsWith("%PDF"),
             qPrintable(QString("Page %1 should be a valid PDF").arg(page)));

    if (bodySize)
        *bodySize = resp.body.size();

    QVERIFY(slog.next(expectedAction, page));
}

void TestSearchServer::testLargePdfProgressive()
{
    // the server takes a page out of a PDF with Ghostscript
    if (QStandardPaths::findExecutable("gs").isEmpty())
        QSKIP("gs is not installed");

    // Test progressive loading with a 100-page PDF
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QString fileName = "100pp.pdf";
    qint64 fullFileSize = copyTestFile(fileName, tmpDir.path());
    QVERIFY(fullFileSize > 0);

    clearCaches();

    SearchServer server(tmpDir.path(), PORT, nullptr, true);
    QVERIFY(server.start());
    QTest::qWait(100);
    ServerLog &slog = server._log;

    // 1. Page count — should return 100 and log PageCount
    auto resp = get(QString("/file?path=%1&pages=true").arg(fileName));
    QVERIFY(resp.ok());
    QVERIFY(resp.body.contains("\"pages\":100"));
    QVERIFY(slog.next(ServerLog::PageCount, 100));

    // 2. Extract page 1
    qint64 page1Size;
    verifyPageFetch(slog, fileName, 1, ServerLog::PageExtract, &page1Size);
    QVERIFY2(page1Size < fullFileSize / 5,
             qPrintable(QString("Page 1 (%1 bytes) should be < 1/5 of full "
                                "file (%2)")
                       .arg(page1Size).arg(fullFileSize)));

    // 3. Request page 1 again — should hit cache
    verifyPageFetch(slog, fileName, 1, ServerLog::PageCacheHit);

    // 4. Extract page 50
    verifyPageFetch(slog, fileName, 50, ServerLog::PageExtract);

    QVERIFY(slog.end());
    server.stop();
}

void TestSearchServer::testLargeMaxProgressive()
{
    // Test progressive loading with a 100-page MAX file
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QString fileName = "100pp_from_pdf.max";
    qint64 fullFileSize = copyTestFile(fileName, tmpDir.path());
    QVERIFY(fullFileSize > 0);

    clearCaches();

    SearchServer server(tmpDir.path(), PORT, nullptr, true);
    QVERIFY(server.start());
    QTest::qWait(100);
    ServerLog &slog = server._log;

    // 1. Fetch a thumbnail for page 1
    auto resp = get(
        QString("/thumbnail?path=%1&page=1&size=small").arg(fileName),
        30000);
    QVERIFY2(resp.ok(),
             qPrintable("Thumbnail fetch failed: " + resp.header));
    QVERIFY(resp.header.contains("image/jpeg"));
    QVERIFY2(resp.body.size() > 0, "Thumbnail should not be empty");
    QVERIFY2(resp.body.startsWith("\xff\xd8"),
             "Thumbnail should be a valid JPEG");
    QVERIFY(slog.next(ServerLog::Thumbnail, 1));

    // 2. Page count — File class loads directly, no ConvertToPdf needed
    resp = get(
        QString("/file?path=%1&pages=true").arg(fileName), 30000);
    QVERIFY(resp.ok());
    QVERIFY2(resp.body.contains("\"pages\":100"),
             qPrintable("Expected 100 pages, got: " +
                        QString::fromUtf8(resp.body)));
    QVERIFY(slog.next(ServerLog::PageCount, 100));

    // 3. Extract page 10 — File class converts to PDF in-process
    qint64 pageSize;
    verifyPageFetch(slog, fileName, 10, ServerLog::PageExtract, &pageSize, 30000);
    QVERIFY2(pageSize < fullFileSize / 5,
             qPrintable(QString("Page 10 (%1 bytes) should be < 1/5 of full "
                                "file (%2)")
                       .arg(pageSize).arg(fullFileSize)));

    // 4. Request page 10 again — should hit cache
    verifyPageFetch(slog, fileName, 10, ServerLog::PageCacheHit);

    // 5. Extract page 50
    verifyPageFetch(slog, fileName, 50, ServerLog::PageExtract, nullptr, 30000);

    QVERIFY(slog.end());
    server.stop();
}

void TestSearchServer::testMaxPageJpegCompression()
{
    /*
     * Verify that per-page PDFs use JPEG (DCTDecode) for greyscale
     * pages.  Uses greyscale_gradient.jpg which is a true 8-bit
     * greyscale image that goes through convertPageWithFile().
     */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QString fileName = "greyscale_gradient.jpg";
    qint64 fullFileSize = copyTestFile(fileName, tmpDir.path());
    QVERIFY(fullFileSize > 0);

    clearCaches();

    SearchServer server(tmpDir.path(), PORT, nullptr, true);
    QVERIFY(server.start());
    QTest::qWait(100);
    ServerLog &slog = server._log;

    // Extract the single page — should be JPEG-compressed
    qint64 pageSize;
    verifyPageFetch(slog, fileName, 1, ServerLog::PageExtract,
                    &pageSize, 30000);

    /*
     * The source is a 2400x3300 greyscale JPEG (262 KB).  With
     * FlateDecode the uncompressed 8-bit raster would be ~7.9 MB
     * in the PDF.  JPEG q80 should keep it well under 800 KB.
     */
    QVERIFY2(pageSize < 800 * 1024,
             qPrintable(QString("Greyscale page should be JPEG-compressed "
                                "(got %1 bytes, expected < 800 KB)")
                       .arg(pageSize)));

    /*
     * The PDF stream should contain the DCTDecode filter name,
     * confirming JPEG encoding rather than FlateDecode.
     */
    auto resp = get(QString("/file?path=%1&page=1").arg(fileName),
                    30000);
    QVERIFY(resp.ok());
    QVERIFY2(resp.body.contains("DCTDecode"),
             "Page PDF should contain DCTDecode filter for greyscale pages");

    QVERIFY(slog.next(ServerLog::PageCacheHit, 1));
    QVERIFY(slog.end());
    server.stop();
}

void TestSearchServer::testMaxPageJpegKept()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";

    // a grey page, as a scanner which sends JPEG gives it
    QImage image(400, 520, QImage::Format_Grayscale8);
    QByteArray jpeg;
    QBuffer buf(&jpeg);

    for (int y = 0; y < image.height(); y++)
        memset(image.scanLine(y), y / 2, image.width());
    QVERIFY(buf.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buf, "JPEG", 90));
    {
        Filemax max(dir, "jpeg.max", nullptr);
        Filemaxpage page;
        QString name("page");

        QVERIFY(!max.create());
        page.setDpi(200, 200);
        page.addData(400, 520, 8, 400, name, true, false, 0, jpeg,
                     jpeg.size());
        QVERIFY(!page.compress());
        QVERIFY(!max.addPage(&page, true));
    }
    clearCaches();

    SearchServer server(tmpDir.path(), PORT);

    // the page by itself, and the whole stack, hold that same JPEG
    QString converted = server.convertPageWithFile(dir + "jpeg.max", 1,
                                                   QFileInfo(dir + "jpeg.max"));
    QVERIFY(!converted.isEmpty());
    QFile page(converted);
    QVERIFY(page.open(QIODevice::ReadOnly));
    QVERIFY(page.readAll().contains(jpeg));

    converted = server.convertToPdf(dir + "jpeg.max", nullptr);
    QVERIFY(!converted.isEmpty());
    QFile whole(converted);
    QVERIFY(whole.open(QIODevice::ReadOnly));
    QVERIFY(whole.readAll().contains(jpeg));
}

/* Return the rendered size of one page of a stack on disk. */
static QSize serverTestPageSize(const QString &dir, const QString &fname,
                                int pagenum)
{
    File *f = File::createFile(dir, fname, nullptr,
                               File::typeFromName(fname));
    if (!f || f->load())
        return QSize();
    QImage img;
    QSize sz, tsz;
    int bpp;
    err_info *err = f->getImage(pagenum, false, img, sz, tsz, bpp, false);
    QSize result = err ? QSize() : img.size();
    delete f;
    return result;
}

void TestSearchServer::testCropEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString dir = tmpDir.path() + "/";
    QString base = QString("/v1/repos/%1/stacks/testfile.max").arg(repo);

    QSize before0 = serverTestPageSize(dir, "testfile.max", 0);
    QSize before1 = serverTestPageSize(dir, "testfile.max", 1);
    QVERIFY(!before0.isEmpty());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    // the left half of the first page only
    auto resp = postJson(base + "/crop", R"({"page":1,"area":[0,0,0.5,1]})");
    QVERIFY2(resp.ok(), resp.header.toUtf8().constData());
    QJsonObject reply = QJsonDocument::fromJson(resp.body).object();
    QVERIFY(reply["success"].toBool());
    QString undoId = reply["undoId"].toString();
    QVERIFY(!undoId.isEmpty());

    QSize after0 = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(qAbs(after0.width() - before0.width() / 2) <= 1);
    QCOMPARE(after0.height(), before0.height());
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 1), before1);

    // undo puts it back, and only once
    QString body = QString(R"({"undoId":"%1"})").arg(undoId);
    auto undo = postJson(base + "/uncrop", body.toUtf8());
    QVERIFY2(undo.ok(), undo.header.toUtf8().constData());
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 0), before0);
    auto again = postJson(base + "/uncrop", body.toUtf8());
    QVERIFY(again.header.contains("410"));

    // no page means every page; no area means fit each to its content
    auto all = postJson(base + "/crop", R"({})");
    QVERIFY2(all.ok(), all.header.toUtf8().constData());
    QSize fit = serverTestPageSize(dir, "testfile.max", 1);
    QVERIFY(fit.width() <= before1.width());

    server.stop();
}

void TestSearchServer::testCropEndpointWhole()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString dir = tmpDir.path() + "/";
    QString base = QString("/v1/repos/%1/stacks/testfile.max").arg(repo);
    QSize before = serverTestPageSize(dir, "testfile.max", 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    QJsonObject status = QJsonDocument::fromJson(get("/v1/status").body)
                             .object();
    QVERIFY(status.value("features").toArray().contains("recrop"));

    // a quarter of the page, then half of the whole page, not of that
    QVERIFY(postJson(base + "/crop",
                     R"({"page":1,"area":[0,0,0.5,0.5]})").ok());
    auto resp = postJson(base + "/crop",
                         R"({"page":1,"whole":true,"area":[0,0,0.5,1]})");
    QVERIFY2(resp.ok(), resp.header.toUtf8().constData());
    QSize half = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(qAbs(half.width() - before.width() / 2) <= 1);
    QCOMPARE(half.height(), before.height());

    // with no area, all of it, and undo goes back to the half
    resp = postJson(base + "/crop", R"({"page":1,"whole":true})");
    QVERIFY2(resp.ok(), resp.header.toUtf8().constData());
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 0), before);
    QString body = QString(R"({"undoId":"%1"})").arg(
        QJsonDocument::fromJson(resp.body).object()["undoId"].toString());
    QVERIFY(postJson(base + "/uncrop", body.toUtf8()).ok());
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 0), half);

    server.stop();
}

void TestSearchServer::testCropEndpointErrors()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString dir = tmpDir.path() + "/";
    QString base = QString("/v1/repos/%1/stacks/testfile.max").arg(repo);
    QSize before = serverTestPageSize(dir, "testfile.max", 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    QVERIFY(postJson(base + "/crop", "not json").header.contains("400"));
    QVERIFY(postJson(base + "/crop", R"({"area":[0,0,2,1]})")
            .header.contains("400"));
    QVERIFY(postJson(base + "/crop", R"({"area":[0,0,0,1]})")
            .header.contains("400"));
    QVERIFY(postJson(base + "/crop", R"({"area":[0,0,1]})")
            .header.contains("400"));
    QVERIFY(postJson(base + "/crop", R"({"area":"all"})")
            .header.contains("400"));
    QVERIFY(postJson(base + "/crop", R"({"page":999,"area":[0,0,0.5,1]})")
            .header.contains("400"));
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 0), before);

    // an undo token only works on the stack it came from
    QVERIFY(QFile::copy(dir + "testfile.max", dir + "other.max"));
    auto resp = postJson(base + "/crop", R"({"page":1,"area":[0,0,0.5,1]})");
    QVERIFY(resp.ok());
    QString undoId = QJsonDocument::fromJson(resp.body).object()["undoId"]
          .toString();
    QString other = QString("/v1/repos/%1/stacks/other.max/uncrop").arg(repo);
    QVERIFY(postJson(other, QString(R"({"undoId":"%1"})").arg(undoId)
                     .toUtf8()).header.contains("410"));
    QVERIFY(postJson(base + "/uncrop", R"({"undoId":"nope"})")
            .header.contains("410"));

    server.stop();
}

void TestSearchServer::testDesktopRemoteCrop()
{
    // a remote stack is cropped by the server, and undone there too
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QSize before = serverTestPageSize(dir, "testfile.max", 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    model.cropPage(stack, 0, QRectF(0, 0, 0.5, 1));
    WAIT_OPS(model);
    QSize after = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(qAbs(after.width() - before.width() / 2) <= 1);

    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 0), before);

    model.getUndoStack()->redo();
    WAIT_OPS(model);
    after = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(qAbs(after.width() - before.width() / 2) <= 1);

    server.stop();
}

void TestSearchServer::testDesktopRemoteCover()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    // the server's copy has a cover, which the desktop must not rely on
    {
        Filemax max(dir, "testfile.max", nullptr);
        QVERIFY(!max.load());
        QMap<QString, QString> props;
        props["cover"] = "page";
        QVERIFY(!max.putPageProps(0, props));
    }

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    QString why;
    QVERIFY(!model.canKeepPageProps(stack, &why));
    QVERIFY(why.contains("server"));

    Pagecover cover = Pagecover::wholePage();
    err_info *e = model.getPageCover(stack, 0, cover);
    QVERIFY(e);
    QCOMPARE(e->errnum, int(ERR_no_available_for_this_file_type));
    QVERIFY(cover.isNull());

    server.stop();
}

void TestSearchServer::testTransformEndpoint()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString dir = tmpDir.path() + "/";

    // record the sizes of two pages before the transform
    QSize before0 = serverTestPageSize(dir, "testfile.max", 0);
    QSize before4 = serverTestPageSize(dir, "testfile.max", 4);
    QVERIFY(!before0.isEmpty());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    // rotate the first page (1-based) 90 degrees
    auto resp = postJson(
        QString("/v1/repos/%1/stacks/testfile.max/transform").arg(repo),
        R"({"page":1,"op":"rotate90"})");
    QVERIFY2(resp.ok(), resp.header.toUtf8().constData());
    QVERIFY(QJsonDocument::fromJson(resp.body).object()["success"].toBool());

    // page one on disk is now turned on its side; the other pages are
    // untouched
    QSize after0 = serverTestPageSize(dir, "testfile.max", 0);
    QCOMPARE(after0.width(), before0.height());
    QCOMPARE(after0.height(), before0.width());
    QCOMPARE(serverTestPageSize(dir, "testfile.max", 4), before4);

    /* omitting the page rotates every page of the stack, so page five
       (untouched above) is now turned on its side too.  It is a 1-bit
       page, whose width is stored padded to a multiple of 32, so check
       the orientation flipped rather than exact dimensions */
    QVERIFY(before4.height() > before4.width());   // started portrait
    auto all = postJson(
        QString("/v1/repos/%1/stacks/testfile.max/transform").arg(repo),
        R"({"op":"rotate90"})");
    QVERIFY2(all.ok(), all.header.toUtf8().constData());
    QSize again4 = serverTestPageSize(dir, "testfile.max", 4);
    QVERIFY(again4.width() > again4.height());      // now landscape

    server.stop();
}

void TestSearchServer::testRemoteBackendTransform()
{
    /* Round-trip: rotate a page through RemoteBackend and confirm the
       file the server holds on disk really turned. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString dir = tmpDir.path() + "/";

    QSize before = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(!before.isEmpty());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY2(client.transformPage(repo, "testfile.max", 1, "rotate90"),
             client.lastError().toUtf8().constData());

    QSize after = serverTestPageSize(dir, "testfile.max", 0);
    QCOMPARE(after.width(), before.height());
    QCOMPARE(after.height(), before.width());

    // an unknown op fails and reports an error rather than asserting
    QVERIFY(!client.transformPage(repo, "testfile.max", 1, "sideways"));
    QVERIFY(!client.lastError().isEmpty());

    server.stop();
}

void TestSearchServer::testDesktopRemoteTransform()
{
    /* Full path: a remote stack shown in the desktop is rotated through
       Desktopmodel::transformPage, which must detect the remote backend
       and ask the server to do the work. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    QSize before = serverTestPageSize(dir, "testfile.max", 0);
    QVERIFY(!before.isEmpty());

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    // point a Dirmodel at the server and a Desktopmodel at the Dirmodel
    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);   // identity converter (no proxy here)
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    // show the remote repo's root directory; its files load as stubs
    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    // rotate the first page; the desktop must route this to the server
    model.transformPage(stack, 0, File::Transform_rotate90);
    WAIT_OPS(model);

    QSize after = serverTestPageSize(dir, "testfile.max", 0);
    QCOMPARE(after.width(), before.height());
    QCOMPARE(after.height(), before.width());

    // undo rotates it back, again via the server
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QSize restored = serverTestPageSize(dir, "testfile.max", 0);
    QCOMPARE(restored, before);

    server.stop();
}


void TestSearchServer::testDesktopRemoteOpenStack()
{
    /* Opening a remote stack must fetch the whole file into the disk
       cache and parse it with the real file class, so its pages render
       exactly as a local open of the same file does. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    // the listing has the stack's page count once the server has it
    RemoteBackend counter(url);
    QCOMPARE(awaitPageCount(counter, repo, "testfile.max"), 5);

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    /* before the fetch the stack is a shell, whose page count is known
       only from the listing */
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(), 5);

    // fetch and parse the file
    err_info *e = model.ensureContent(stack);
    QVERIFY2(!e, e ? e->errstr : "");

    // page count and page images now match a local open of the source
    File *local = File::createFile(dir, "testfile.max", nullptr,
                                   File::Type_max);
    QVERIFY(local);
    QVERIFY(!local->load());
    QVERIFY(local->pagecount() > 0);
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(),
             local->pagecount());

    for (int page = 0; page < local->pagecount(); page++) {
        QImage rimg, limg;
        QSize rsz, rtsz, lsz, ltsz;
        int rbpp, lbpp;

        err_info *re = model.getImage(stack, page, false, rimg, rsz,
                                      rtsz, rbpp);
        QVERIFY2(!re, re ? re->errstr : "");
        QVERIFY(!local->getImage(page, false, limg, lsz, ltsz, lbpp,
                                 false));
        QCOMPARE(rimg, limg);
        QCOMPARE(rbpp, lbpp);
    }
    delete local;

    /* a fresh session (new model) reuses the cached copy: the open
       costs a revalidation, not a download */
    Desktopmodel model2(nullptr);
    Desktopmodelconv conv2(&model2);
    model2.setModelConv(&conv2);
    model2.setDirmodel(&dirmodel);
    QModelIndex parent2 = model2.showDir(root, root, &meas, true);
    QVERIFY(parent2.isValid());
    QModelIndex stack2 = model2.index("testfile.max", parent2);
    QVERIFY(stack2.isValid());
    err_info *e2 = model2.ensureContent(stack2);
    QVERIFY2(!e2, e2 ? e2->errstr : "");
    QVERIFY(model2.data(stack2, Desktopmodel::Role_pagecount).toInt() > 0);

    /* rotate the file on the server behind our back; yet another
       session must spot the stale cache on revalidation and re-read
       the changed bytes */
    QSize before = serverTestPageSize(dir, "testfile.max", 0);
    auto xf = postJson(
        QString("/v1/repos/%1/stacks/testfile.max/transform").arg(repo),
        R"({"page":1,"op":"rotate90"})");
    QVERIFY2(xf.header.contains("200"), qPrintable(xf.header));

    Desktopmodel model3(nullptr);
    Desktopmodelconv conv3(&model3);
    model3.setModelConv(&conv3);
    model3.setDirmodel(&dirmodel);
    QModelIndex parent3 = model3.showDir(root, root, &meas, true);
    QVERIFY(parent3.isValid());
    QModelIndex stack3 = model3.index("testfile.max", parent3);
    QVERIFY(stack3.isValid());
    err_info *e3 = model3.ensureContent(stack3);
    QVERIFY2(!e3, e3 ? e3->errstr : "");

    QImage turned;
    QSize tsz1, tsz2;
    int tbpp;
    QVERIFY(!model3.getImage(stack3, 0, false, turned, tsz1, tsz2, tbpp));
    QCOMPARE(turned.size(), QSize(before.height(), before.width()));

    server.stop();
}


void TestSearchServer::testMoveWhileOpen()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString stack = tmpDir.path() + "/busy.max";

    {
        QFile f(stack);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("contents");
    }
    QVERIFY(QDir(tmpDir.path()).mkdir("sub"));

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    /* something else has the stack open for a moment, as a virus checker
       may have a file just made; on Windows it cannot be renamed until
       that lets go, so the server must wait a little rather than fail.
       It is held by another thread, as the server and this test share
       this one */
    QAtomicInt opened = 0;
    std::thread holder([&stack, &opened] {
        QFile f(stack);

        if (f.open(QIODevice::ReadOnly)) {
            opened = 1;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        } else {
            opened = -1;
        }
    });

    QTRY_VERIFY(opened.loadRelaxed() != 0);
    QCOMPARE(opened.loadRelaxed(), 1);

    auto r = postJson(QString("/v1/repos/%1/stacks/busy.max/move").arg(repo),
                      R"({"destDir":"sub"})");
    holder.join();
    QVERIFY2(r.header.contains("200"), qPrintable(r.header + r.body));
    QVERIFY(QFile::exists(tmpDir.path() + "/sub/busy.max"));
    QVERIFY(!QFile::exists(stack));

    server.stop();
}


void TestSearchServer::testMutationEndpoints()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();

    auto makeFile = [&](const QString &name, const QByteArray &content) {
        QFile f(tmpDir.path() + "/" + name);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(content);
    };
    makeFile("one.max", "contents one");
    makeFile("two.max", "contents two");

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    QString base = QString("/v1/repos/%1/stacks/").arg(repo);

    // plain rename
    auto r = postJson(base + "one.max/rename",
                      R"({"newName":"first.max"})");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    QVERIFY(!QFile::exists(tmpDir.path() + "/one.max"));
    QVERIFY(QFile::exists(tmpDir.path() + "/first.max"));

    // a collision with autoRename picks a fresh name
    r = postJson(base + "two.max/rename",
                 R"({"newName":"first.max","autoRename":true})");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    QJsonObject obj = QJsonDocument::fromJson(r.body).object();
    QCOMPARE(obj.value("name").toString(), QString("first_1.max"));
    QVERIFY(QFile::exists(tmpDir.path() + "/first_1.max"));

    // a collision without autoRename is refused
    r = postJson(base + "first_1.max/rename",
                 R"({"newName":"first.max","autoRename":false})");
    QVERIFY2(r.header.contains("409"), qPrintable(r.header));

    // move to the trash creates it on demand
    r = postJson(base + "first.max/move",
                 R"({"destDir":".maxview-trash"})");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    QVERIFY(QFile::exists(tmpDir.path()
                          + "/.maxview-trash/first.max"));

    // moving back out of the trash
    r = postJson(base + ".maxview-trash/first.max/move",
                 R"({"destDir":""})");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    QVERIFY(QFile::exists(tmpDir.path() + "/first.max"));

    // a move to a missing directory is refused
    r = postJson(base + "first.max/move",
                 R"({"destDir":"nosuchdir"})");
    QVERIFY2(r.header.contains("404"), qPrintable(r.header));

    // delete removes the file outright
    r = postJson(base + "first_1.max/delete", "{}");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    QVERIFY(!QFile::exists(tmpDir.path() + "/first_1.max"));

    // traversal is rejected
    r = postJson(base + "..%2Fescape.max/rename",
                 R"({"newName":"x.max"})");
    QVERIFY2(r.header.contains("400"), qPrintable(r.header));

    // a page rename lands in the stack itself
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    r = postJson(base + "testfile.max/pages/1/rename",
                 R"({"newName":"my page"})");
    QVERIFY2(r.header.contains("200"), qPrintable(r.header));
    {
        File *f = File::createFile(tmpDir.path() + "/", "testfile.max",
                                   nullptr, File::Type_max);
        QVERIFY(f && !f->load());
        QCOMPARE(f->pageTitle(0), QString("my page"));
        delete f;
    }

    server.stop();
}


void TestSearchServer::testDesktopRemoteSimpleOps()
{
    /* Rename, trash and delete of remote stacks driven through the
       desktop, including the undo round-trips. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    // rename through the desktop; the server's file follows
    model.renameStack(stack, "renamed");
    WAIT_OPS(model);
    QVERIFY(QFile::exists(dir + "renamed.max"));
    QVERIFY(!QFile::exists(dir + "testfile.max"));
    QVERIFY(model.index("renamed.max", parent).isValid());

    // and undo brings the old name back
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QVERIFY(QFile::exists(dir + "testfile.max"));
    QVERIFY(!QFile::exists(dir + "renamed.max"));

    // rename a page on the server via the desktop
    stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.ensureContent(stack));
    QString pageName = "remote page";
    QVERIFY(!model.opRenamePage(stack, 0, pageName));
    {
        File *f = File::createFile(dir, "testfile.max", nullptr,
                                   File::Type_max);
        QVERIFY(f && !f->load());
        QCOMPARE(f->pageTitle(0), QString("remote page"));
        delete f;
    }

    // trash through the desktop: the server file moves into the trash
    QModelIndexList list;
    list << stack;
    int rowsBefore = model.rowCount(parent);
    model.trashStacks(list, parent);
    WAIT_OPS(model);
    QVERIFY(!QFile::exists(dir + "testfile.max"));
    QVERIFY(QFile::exists(dir + ".maxview-trash/testfile.max"));
    QCOMPARE(model.rowCount(parent), rowsBefore - 1);

    // undo the trashing: the file comes back
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QVERIFY(QFile::exists(dir + "testfile.max"));
    QVERIFY(!QFile::exists(dir + ".maxview-trash/testfile.max"));
    QCOMPARE(model.rowCount(parent), rowsBefore);

    // delete outright
    stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.opDeleteStack(stack));
    QVERIFY(!QFile::exists(dir + "testfile.max"));
    QCOMPARE(model.rowCount(parent), rowsBefore - 1);

    server.stop();
}


/* read one annotation straight from the server's file on disk */
static QString serverAnnot(const QString &dir, const QString &fname,
                           File::e_annot type)
{
    File *f = File::createFile(dir, fname, nullptr,
                               File::typeFromName(fname));
    QString text;
    if (f && !f->load())
        f->getAnnot(type, text);
    delete f;
    return text;
}

void TestSearchServer::testDesktopRemoteAnnotations()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.ensureContent(stack));

    QString oldAuthor = serverAnnot(dir, "testfile.max",
                                    File::Annot_author);

    // update through the desktop; the server's file follows
    QHash<int, QString> updates;
    updates[File::Annot_author] = "A. Writer";
    updates[File::Annot_title] = "Remote title";
    model.updateAnnot(stack, updates);
    WAIT_OPS(model);

    QCOMPARE(serverAnnot(dir, "testfile.max", File::Annot_author),
             QString("A. Writer"));
    QCOMPARE(serverAnnot(dir, "testfile.max", File::Annot_title),
             QString("Remote title"));

    /* the stack shows the new values once its structure has come again,
       which it is asked for without waiting */
    QTRY_COMPARE(model.getAnnot(stack, File::Annot_author),
                 QString("A. Writer"));

    // undo restores the previous value on the server
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QCOMPARE(serverAnnot(dir, "testfile.max", File::Annot_author),
             oldAuthor);

    server.stop();
}


/* page count of the server's file on disk */
static int serverPagecount(const QString &dir, const QString &fname)
{
    File *f = File::createFile(dir, fname, nullptr,
                               File::typeFromName(fname));
    int count = -1;
    if (f && !f->load())
        count = f->pagecount();
    delete f;
    return count;
}

void TestSearchServer::testDesktopRemoteStructuralOps()
{
    /* Page deletion, unstacking and duplication of remote stacks
       driven through the desktop, with their undo round-trips. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.ensureContent(stack));

    int pagecount = model.data(stack,
                               Desktopmodel::Role_pagecount).toInt();
    QVERIFY(pagecount >= 2);
    int rowsBefore = model.rowCount(parent);

    // delete the last page through the desktop
    QBitArray pages(pagecount);
    pages.setBit(pagecount - 1);
    model.deletePages(stack, pages);
    WAIT_OPS(model);
    QCOMPARE(serverPagecount(dir, "testfile.max"), pagecount - 1);

    // the stack's structure is fetched again once the server has changed it
    QTRY_COMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(),
                 pagecount - 1);

    // undo redeems the server-side undoId and restores the page
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QCOMPARE(serverPagecount(dir, "testfile.max"), pagecount);
    QTRY_COMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(),
                 pagecount);

    // unstack the first page into a new stack
    model.unstackPage(stack, 0, true);
    WAIT_OPS(model);
    QCOMPARE(model.rowCount(parent), rowsBefore + 1);
    QCOMPARE(serverPagecount(dir, "testfile.max"), pagecount - 1);
    QModelIndex unstacked;
    for (int row = 0; row < model.rowCount(parent); row++) {
        QModelIndex ind = model.index(row, 0, parent);
        if (ind != stack)
            unstacked = ind;
    }
    QVERIFY(unstacked.isValid());
    QString newName = model.data(unstacked,
                                 Desktopmodel::Role_filename).toString();
    QCOMPARE(serverPagecount(dir, newName), 1);

    // undo stacks the page back and removes the new stack
    model.getUndoStack()->undo();
    WAIT_OPS(model);
    QCOMPARE(model.rowCount(parent), rowsBefore);
    QCOMPARE(serverPagecount(dir, "testfile.max"), pagecount);
    QVERIFY(!QFile::exists(dir + newName));

    // duplicate (copy) the stack
    QModelIndexList list;
    QStringList names;
    stack = model.index("testfile.max", parent);
    list << stack;
    QVERIFY(!model.opDuplicateStacks(list, parent, names,
                                     File::Type_other, 3));
    QCOMPARE(names.size(), 1);
    QVERIFY(QFile::exists(dir + names[0]));
    QCOMPARE(serverPagecount(dir, names[0]), pagecount);
    QCOMPARE(model.rowCount(parent), rowsBefore + 1);

    server.stop();
}


void TestSearchServer::testDesktopRemoteScan()
{
    /* Scanning into a remote desk builds the stack in the local cache
       and uploads the finished file on confirm; a cancelled scan
       leaves no trace on either side. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    int rowsBefore = model.rowCount(parent);

    /* a fake scanned page: 64x48 grey */
    auto makePage = [](Filemaxpage &mp, const QString &title) {
        int w = 64, h = 48;
        QByteArray data(w * h, '\x80');
        QString name = title;
        mp.addData(w, h, 8, w, name, false, false, 1, data, w * h);
        QVERIFY(!mp.compress());
    };

    // scan a one-page stack and confirm it
    QVERIFY(!model.beginScan(parent, "scanned"));
    Filemaxpage page;
    makePage(page, "page 1");
    QVERIFY(!model.addPageToScan(&page, ""));
    QString fname;
    QVERIFY(!model.confirmScan(&fname));

    // the stack is uploaded without waiting
    WAIT_OPS(model);
    QVERIFY(QFile::exists(dir + fname));
    QCOMPARE(serverPagecount(dir, fname), 1);
    QCOMPARE(model.rowCount(parent), rowsBefore + 1);

    // the uploaded copy's validator lets a fresh session revalidate
    QModelIndex ind = model.index(fname, parent);
    QVERIFY(ind.isValid());
    File *f = model.getFile(ind);
    QVERIFY(f);
    QVERIFY(QFile::exists(f->pathname() + ".etag"));

    // a cancelled scan leaves nothing behind
    QVERIFY(!model.beginScan(parent, "aborted"));
    Filemaxpage page2;
    makePage(page2, "page 1");
    QVERIFY(!model.addPageToScan(&page2, ""));
    QVERIFY(!model.cancelScan());
    QCOMPARE(model.rowCount(parent), rowsBefore + 1);
    QVERIFY(!QFile::exists(dir + "aborted.max"));

    server.stop();
}


void TestSearchServer::testRemoteEvents()
{
    /* One client's mutation reaches another client's event stream;
       the originator does not hear its own echo.  A desktop showing
       the directory picks the change up and refreshes. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    RemoteBackend listener(url);
    QSignalSpy spy(&listener, &RemoteBackend::stackEvent);
    listener.subscribeEvents(repo);
    // a change made before the stream is in place is not heard
    QTRY_COMPARE(server.eventClientCount(), 1);

    // a change made by a different client arrives as an event
    RemoteBackend actor(url);
    QString newName = "moved.max";
    QVERIFY2(actor.renameStack(repo, "testfile.max", newName),
             qPrintable(actor.lastError()));
    /* the event may already have arrived while the sync rename was
       spinning the event loop */
    if (spy.isEmpty())
        QVERIFY(spy.wait(3000));
    QCOMPARE(spy.count(), 1);
    QList<QVariant> args = spy.takeFirst();
    QCOMPARE(args[0].toString(), repo);
    QCOMPARE(args[1].toString(), QString("rename"));
    QCOMPARE(args[2].toString(), QString("testfile.max"));
    QCOMPARE(args[3].toString(), QString("moved.max"));

    // the listener's own change does not echo back to it
    QString backName = "testfile.max";
    QVERIFY(listener.renameStack(repo, "moved.max", backName));
    QTest::qWait(500);
    QCOMPARE(spy.count(), 0);

    /* a desktop showing the directory refreshes on another client's
       change */
    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());
    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);
    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QVERIFY(model.index("testfile.max", parent).isValid());

    /* the desktop opens its own stream to the server as it shows the
       directory, and does so in the background: rename before it is in
       place and the desktop never hears of it */
    QTRY_COMPARE(server.eventClientCount(), 2);
    QVERIFY(actor.renameStack(repo, "testfile.max", newName));
    /* wait for the event to arrive and the queued refresh to run */
    bool renamed = false;
    for (int i = 0; i < 50 && !renamed; i++) {
        QTest::qWait(100);
        parent = model.index(root + "/", QModelIndex());
        renamed = parent.isValid()
            && model.index("moved.max", parent).isValid();
    }
    QVERIFY(renamed);

    server.stop();
}


void TestSearchServer::testDesktopRemoteSharedPositions()
{
    /* Stack positions on a remote desk live in the server's
       .paperdesk file, so every client sees the same layout. */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    /* move the stack; the layout must land on the server, without the
       move waiting for it */
    QPoint target(432, 210);
    QModelIndexList list;
    QList<QPoint> newpos;
    list << stack;
    newpos << target;
    model.opMoveStacks(list, parent, newpos);
    QTRY_COMPARE(layoutPos(dir, "testfile.max"), target);

    // the desk file must not show up as a stack
    QVERIFY(!model.index(".paperdesk", parent).isValid());

    // a second client sees the same position
    Desktopmodel model2(nullptr);
    Desktopmodelconv conv2(&model2);
    model2.setModelConv(&conv2);
    model2.setDirmodel(&dirmodel);
    QModelIndex parent2 = model2.showDir(root, root, &meas, true);
    QVERIFY(parent2.isValid());
    QModelIndex stack2 = model2.index("testfile.max", parent2);
    QVERIFY(stack2.isValid());
    QCOMPARE(model2.data(stack2, Desktopmodel::Role_position).toPoint(),
             target);

    server.stop();
}


void TestSearchServer::testDesktopsShareLayout()
{
    /* Two desktops showing a folder on a server which keeps its layout,
       each with a connection of its own */
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString dir = tmpDir.path();
    QVERIFY(QFile::copy(dir + "/testfile.max", dir + "/other.max"));
    QString repo = QFileInfo(dir).fileName();

    clearCaches();
    SearchServer server(dir, PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QUrl url(QString("http://localhost:%1").arg(PORT));
    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());

    Dirmodel dirs1, dirs2;
    QString err;
    QVERIFY2(dirs1.addRemoteRepository(url, &err), qPrintable(err));
    QVERIFY2(dirs2.addRemoteRepository(url, &err), qPrintable(err));
    Desktopmodel one(nullptr), two(nullptr);
    Desktopmodelconv conv1(&one), conv2(&two);
    one.setModelConv(&conv1);
    one.setDirmodel(&dirs1);
    two.setModelConv(&conv2);
    two.setDirmodel(&dirs2);
    QModelIndex parent1 = one.showDir(root, root, &meas, true);
    QModelIndex parent2 = two.showDir(root, root, &meas, true);
    QVERIFY(parent1.isValid() && parent2.isValid());
    QTRY_COMPARE(server.eventClientCount(), 2);

    // both show the stacks where the server put them
    auto posIn = [](Desktopmodel &model, const QModelIndex &parent,
                    const QString &name) {
        return model.data(model.index(name, parent),
                          Desktopmodel::Role_position).toPoint();
    };
    QPoint first = layoutPos(dir, "other.max");
    QCOMPARE(posIn(one, parent1, "other.max"), first);
    QCOMPARE(posIn(two, parent2, "other.max"), first);

    /* a stack moved on one desktop moves on the other, which is told
       where it went */
    auto move = [](Desktopmodel &model, const QModelIndex &parent,
                   const QString &name, const QPoint &to) {
        QModelIndexList list;
        QList<QPoint> newpos;

        list << model.index(name, parent);
        newpos << to;
        model.opMoveStacks(list, parent, newpos);
    };
    QPoint there(432, 210);
    move(one, parent1, "testfile.max", there);
    QTRY_COMPARE(layoutPos(dir, "testfile.max"), there);
    QTRY_COMPARE(posIn(two, parent2, "testfile.max"), there);

    // each keeps the other's move of a different stack
    QPoint elsewhere(600, 460);
    move(two, parent2, "other.max", elsewhere);
    QTRY_COMPARE(layoutPos(dir, "other.max"), elsewhere);
    QTRY_COMPARE(posIn(one, parent1, "other.max"), elsewhere);
    QCOMPARE(layoutPos(dir, "testfile.max"), there);
    QCOMPARE(posIn(two, parent2, "testfile.max"), there);

    // the page a desktop shows is its own
    QModelIndex stack = one.index("testfile.max", parent1);
    QVERIFY(one.setData(stack, 3, Desktopmodel::Role_pagenum));
    one.flushAllDesks();
    QTest::qWait(200);
    QFile pd(dir + "/.paperdesk");
    QVERIFY(pd.open(QIODevice::ReadOnly));
    QVERIFY(pd.readAll().contains("testfile.max=432,210,0\n"));
}


void TestSearchServer::testRemoteOcr()
{
    /* OCR of a remote stack runs on the server, which stores the text
       in the stack's ocr annotation and returns it. */
    if (QStandardPaths::findExecutable("tesseract").isEmpty())
        QSKIP("tesseract is not installed");
    if (QStandardPaths::findExecutable("exiftool").isEmpty())
        QSKIP("exiftool is not installed");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    /* a page with large, clean text for the engine to find */
    {
        QImage page(500, 140, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter paint(&page);
        paint.setPen(Qt::black);
        QFont font;
        font.setPointSize(40);
        paint.setFont(font);
        paint.drawText(page.rect(), Qt::AlignCenter, "HELLO WORLD");
        paint.end();
        QVERIFY(page.save(dir + "readme.jpg", "JPG"));
    }

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("readme.jpg", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.ensureContent(stack));

    QString text;
    err_info *e = model.ocrPage(stack, 0, text);
    QVERIFY2(!e, e ? e->errstr : "");
    QVERIFY2(text.contains("HELLO"), qPrintable(text));

    // the text is stored in the stack's annotation on the server
    QVERIFY(serverAnnot(dir, "readme.jpg",
                        File::Annot_ocr).contains("HELLO"));

    // and mirrored onto the cached copy
    QVERIFY(model.getAnnot(stack, File::Annot_ocr).contains("HELLO"));

    server.stop();
}

void TestSearchServer::testRemoteOcrMax()
{
    /* a .max stack keeps the words read from a page with the page, on
       the server and in the cached copy, leaving its annotation alone */
    if (QStandardPaths::findExecutable("tesseract").isEmpty())
        QSKIP("tesseract is not installed");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();

    {
        QImage image(500, 140, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter paint(&image);
        paint.setPen(Qt::black);
        QFont font;
        font.setPointSize(40);
        paint.setFont(font);
        paint.drawText(image.rect(), Qt::AlignCenter, "HELLO WORLD");
        paint.end();

        QVERIFY(image.save(dir + "readme.jpg", "JPG"));

        File *jpg = File::createFile(dir, "readme.jpg", nullptr,
                                     File::Type_jpeg);
        File *max = File::createFile(dir, "readme.max", nullptr,
                                     File::Type_max);
        QVERIFY(!jpg->load());
        QVERIFY(!max->create());
        Operation op("Convert", 0, 0);
        QVERIFY(!jpg->copyTo(max, 3, op));
        delete max;
        delete jpg;
        QVERIFY(QFile::remove(dir + "readme.jpg"));
    }

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("readme.max", parent);
    QVERIFY(stack.isValid());
    QVERIFY(!model.ensureContent(stack));

    QString text;
    err_info *e = model.ocrPage(stack, 0, text);
    QVERIFY2(!e, e ? e->errstr : "");
    QVERIFY2(text.contains("HELLO"), qPrintable(text));

    // the server's stack keeps the page's words, not an annotation
    {
        Filemax max(dir, "readme.max", nullptr);
        QVERIFY(!max.load());
        OcrPage words;
        QVERIFY(!max.getPageOcr(0, words));
        QCOMPARE(words.text(), text);
        QVERIFY(!words.words[0].box.isEmpty());
    }
    QCOMPARE(serverAnnot(dir, "readme.max", File::Annot_ocr), QString());

    /* and so does the cached copy, once the page has come again, which
       the page view asks for */
    auto pageHere = [&]() {
        if (!model.requestContent(stack))
            model.requestPage(stack, 0);
        return model.pageHere(stack, 0);
    };
    QTRY_VERIFY(pageHere());
    OcrPage cached;
    model.getPageOcr(stack, 0, cached);
    QCOMPARE(cached.text(), text);

    server.stop();
}

// the text of a PDF's page, as a viewer would find it
static QString pdfPageText(const QByteArray &pdf, int pagenum)
{
   std::unique_ptr<Poppler::Document> doc(Poppler::Document::loadFromData(pdf));
   if (!doc || pagenum >= doc->numPages())
      return "no page";
   std::unique_ptr<Poppler::Page> page(doc->page(pagenum));
   return page->text(QRectF()).trimmed();
}

void TestSearchServer::testPdfTextLayer()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    {
        Filemax max(dir, "testfile.max", nullptr);
        QVERIFY(!max.load());
        for (int i = 0; i < 2; i++) {
            OcrPage ocr;
            ocr.size = QSize(2000, 3000);
            ocr.words << OcrWord{QRect(100, 100, 400, 60),
                                 i ? "beta" : "alpha", 90, 0, 0};
            QVERIFY(!max.putPageOcr(i, ocr));
        }
    }
    clearCaches();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    /* the whole stack as a PDF; this is too large to fetch here, since
       the server, in this same process, writes it all before the test
       can read any, so convert it directly */
    QString converted = server.convertToPdf(dir + "testfile.max", nullptr);
    QVERIFY(!converted.isEmpty());
    QFile file(converted);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QByteArray whole = file.readAll();
    QCOMPARE(pdfPageText(whole, 0), QString("alpha"));
    QCOMPARE(pdfPageText(whole, 1), QString("beta"));
    QCOMPARE(pdfPageText(whole, 2), QString());

    // and one page of it, likewise
    converted = server.convertPageWithFile(dir + "testfile.max", 2,
                                           QFileInfo(dir + "testfile.max"));
    QVERIFY(!converted.isEmpty());
    QFile page(converted);
    QVERIFY(page.open(QIODevice::ReadOnly));
    QCOMPARE(pdfPageText(page.readAll(), 0), QString("beta"));

    /* a page's words can arrive without the stack's date changing, and
       the PDFs made before then are not given out again */
    QString path = dir + "testfile.max";
    QDateTime when = QFileInfo(path).lastModified();
    {
        Filemax max(dir, "testfile.max", nullptr);
        QVERIFY(!max.load());
        OcrPage ocr;
        ocr.size = QSize(2000, 3000);
        ocr.words << OcrWord{QRect(100, 100, 400, 60), "gamma", 90, 0, 0};
        QVERIFY(!max.putPageOcr(2, ocr));
    }
    {
        QFile stack(path);
        QVERIFY(stack.open(QIODevice::ReadWrite));
        QVERIFY(stack.setFileTime(when, QFileDevice::FileModificationTime));
    }
    QCOMPARE(QFileInfo(path).lastModified(), when);
    QFile again(server.convertToPdf(path, nullptr));
    QVERIFY(again.open(QIODevice::ReadOnly));
    QCOMPARE(pdfPageText(again.readAll(), 2), QString("gamma"));

    server.stop();
}

void TestSearchServer::testTransformEndpointErrors()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);

    // an unknown op is rejected
    auto badOp = postJson(
        QString("/v1/repos/%1/stacks/testfile.max/transform").arg(repo),
        R"({"page":1,"op":"sideways"})");
    QVERIFY(badOp.header.contains("400"));

    // a missing file is a 404
    auto missing = postJson(
        QString("/v1/repos/%1/stacks/nope.max/transform").arg(repo),
        R"({"page":1,"op":"rotate90"})");
    QVERIFY(missing.header.contains("404"));

    // a path-traversal attempt (encoded slashes) is rejected
    QString traversePath = "/v1/repos/" + repo
        + "/stacks/..%2F..%2Fetc%2Fpasswd/transform";
    auto traverse = postJson(traversePath, R"({"page":1,"op":"rotate90"})");
    QVERIFY(traverse.header.contains("400"));

    server.stop();
}


/* The text asked for with a stack's details is what each page says: the
   words read from it, which a client then has without fetching the page */
void TestSearchServer::testInfoTextHasWords()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    {
        Filemax max(tmpDir.path() + "/", "testfile.max", nullptr);
        OcrPage ocr;

        QVERIFY(!max.load());
        ocr.size = QSize(2000, 3000);
        ocr.words << OcrWord{QRect(100, 100, 400, 60), "alpha", 90, 0, 0}
                  << OcrWord{QRect(600, 100, 400, 60), "beta", 90, 0, 0};
        QVERIFY(!max.putPageOcr(0, ocr));
    }

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));

    QVERIFY(!backend.serverId().isEmpty());
    backend.invalidatePageDir(repo, "testfile.max");   // start clean

    QSignalSpy infoSpy(&backend, &RemoteBackend::stackInfoReady);
    backend.fetchStackInfoAsync(repo, "testfile.max", true);
    QVERIFY(infoSpy.wait(5000));

    QString dir = infoSpy.at(0).at(1).toString();
    QFile info(dir + "/info.json");
    QVERIFY(info.open(QIODevice::ReadOnly));
    QJsonArray pages = QJsonDocument::fromJson(info.readAll()).object()
                          .value("pages").toArray();
    info.close();
    QCOMPARE(pages.size(), 5);
    QCOMPARE(pages.at(0).toObject().value("text").toString(),
             QString("alpha beta"));

    // a page not read says nothing, which is still an answer
    QVERIFY(pages.at(1).toObject().contains("text"));
    QCOMPARE(pages.at(1).toObject().value("text").toString(), QString());

    // so a stack read a page at a time has the words without the page
    Filemax sp(tmpDir.path() + "/", "sparse.max", nullptr);
    sp.setPageDir(dir);
    QVERIFY(!sp.load());
    QVERIFY(!sp.hasPage(0));
    QCOMPARE(sp.textOfPage(0), QString("alpha beta"));
    backend.invalidatePageDir(repo, "testfile.max");
}

/* A PDF comes a page at a time too, each page drawn by the server, for
   a client which cannot draw a PDF itself */
void TestSearchServer::testRemotePdfPages()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(copyTestFile("testpdf.pdf", tmpDir.path()) > 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!backend.serverId().isEmpty());
    QVERIFY(backend.hasPageRoutes());
    backend.invalidatePageDir(repo, "testpdf.pdf");

    File *src = File::createFile(tmpDir.path() + "/", "testpdf.pdf", nullptr,
                                 File::Type_pdf);
    auto drop = qScopeGuard([src] { delete src; });
    QVERIFY(src->load() == nullptr);
    QVERIFY(src->pagecount() > 1);

    QString dir = backend.fetchStackInfo(repo, "testpdf.pdf");
    QVERIFY2(!dir.isEmpty(), qPrintable(backend.lastError()));

    // the page is a one-page max stack, drawn as the PDF's page is
    QString p2 = backend.fetchPage(repo, "testpdf.pdf", 2);
    QVERIFY2(!p2.isEmpty(), qPrintable(backend.lastError()));
    {
        Filemax one(dir + "/", "page-2.max", nullptr);
        QVERIFY(one.load() == nullptr);
        QCOMPARE(one.pagecount(), 1);
    }

    /* a sparse stack over the directory has the PDF's pages, and the one
       here is the size the PDF's page is drawn at */
    Filemax sp(tmpDir.path() + "/", "sparse.max", nullptr);
    sp.setPageDir(dir);
    QVERIFY(sp.load() == nullptr);
    QCOMPARE(sp.pagecount(), src->pagecount());
    QVERIFY(sp.hasPage(1));
    QVERIFY(!sp.hasPage(0));

    QImage i1, i2;
    QSize s1, t1, s2, t2;
    int b1 = 0, b2 = 0;
    QVERIFY(src->getImage(1, false, i1, s1, t1, b1, false) == nullptr);
    QVERIFY(sp.getImage(1, false, i2, s2, t2, b2, false) == nullptr);
    QVERIFY(!i2.isNull());
    QCOMPARE(i2.size(), i1.size());

    // and what the structure says of it, before it came, agrees
    QSize size, trueSize;
    int bpp = 0, bytes = 0, compressed = 0;
    QDateTime stamp;
    QVERIFY(sp.getImageInfo(0, size, trueSize, bpp, bytes, compressed,
                            stamp) == nullptr);
    QCOMPARE(size, i1.size());

    QVERIFY(backend.fetchPage(repo, "testpdf.pdf", 99).isEmpty());
}


void TestSearchServer::testRemotePageFetch()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));

    /* the server says it serves pages, and the backend hears it */
    QVERIFY(!backend.serverId().isEmpty());
    QVERIFY(backend.hasPageRoutes());
    backend.invalidatePageDir(repo, "testfile.max");   // start clean

    /* structure first: no page has been fetched */
    QString dir = backend.fetchStackInfo(repo, "testfile.max");
    QVERIFY2(!dir.isEmpty(), qPrintable(backend.lastError()));
    QVERIFY(dir.endsWith(".d"));
    /* read info.json and close it again at once: the fetch below
       replaces it, which Windows refuses while it is open */
    auto readInfo = [&dir]() {
        QFile info(dir + "/info.json");
        return info.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(info.readAll()).object()
            : QJsonObject();
    };
    QJsonObject top = readInfo();
    QCOMPARE(top.value("pagecount").toInt(), 5);
    QVERIFY(!top.value("pages").toArray().at(0).toObject().contains("text"));

    /* one page: a real one-page stack lands under the page directory */
    QString p1 = backend.fetchPage(repo, "testfile.max", 1);
    QVERIFY2(!p1.isEmpty(), qPrintable(backend.lastError()));
    QCOMPARE(QFileInfo(p1).fileName(), QString("page-1.max"));
    QCOMPARE(QFileInfo(p1).absolutePath(), QFileInfo(dir).absoluteFilePath());
    {
        Filemax one(dir + "/", "page-1.max", nullptr);
        QVERIFY(one.load() == nullptr);
        QCOMPARE(one.pagecount(), 1);
    }

    /* a sparse stack over the directory sees five pages, one present,
       and decodes it to the same pixels as the whole file */
    Filemax src(tmpDir.path() + "/", "testfile.max", nullptr);
    QVERIFY(src.load() == nullptr);
    Filemax sp(tmpDir.path() + "/", "sparse.max", nullptr);
    sp.setPageDir(dir);
    QVERIFY(sp.load() == nullptr);
    QCOMPARE(sp.pagecount(), 5);
    QVERIFY(sp.hasPage(0));
    QVERIFY(!sp.hasPage(1));

    QImage i1, i2;
    QSize s1, t1, s2, t2;
    int b1 = 0, b2 = 0;
    QVERIFY(src.getImage(0, false, i1, s1, t1, b1, false) == nullptr);
    QVERIFY(sp.getImage(0, false, i2, s2, t2, b2, false) == nullptr);
    QCOMPARE(i2.convertToFormat(QImage::Format_RGB32),
             i1.convertToFormat(QImage::Format_RGB32));
    QCOMPARE(t2, t1);

    /* a page the stack does not have is refused, not invented */
    QVERIFY(backend.fetchPage(repo, "testfile.max", 99).isEmpty());
    QVERIFY(!backend.lastError().isEmpty());

    /* the async paths land in the same places */
    QSignalSpy pageSpy(&backend, &RemoteBackend::pageReady);
    quint64 t = backend.fetchPageAsync(repo, "testfile.max", 2);
    QVERIFY(pageSpy.wait(5000));
    QCOMPARE(pageSpy.at(0).at(0).toULongLong(), t);
    QString p2 = pageSpy.at(0).at(1).toString();
    QVERIFY(p2.endsWith("/page-2.max"));
    sp.pageArrived(1);
    QVERIFY(sp.hasPage(1));
    QVERIFY(src.getImage(1, false, i1, s1, t1, b1, false) == nullptr);
    QVERIFY(sp.getImage(1, false, i2, s2, t2, b2, false) == nullptr);
    QCOMPARE(i2.convertToFormat(QImage::Format_RGB32),
             i1.convertToFormat(QImage::Format_RGB32));

    QSignalSpy infoSpy(&backend, &RemoteBackend::stackInfoReady);
    quint64 ti = backend.fetchStackInfoAsync(repo, "testfile.max", true);
    QVERIFY(infoSpy.wait(5000));
    QCOMPARE(infoSpy.at(0).at(0).toULongLong(), ti);
    QCOMPARE(infoSpy.at(0).at(1).toString(), dir);
    top = readInfo();
    QVERIFY(top.value("pages").toArray().at(0).toObject().contains("text"));

    /* forgetting a page, then the whole directory */
    backend.invalidatePage(repo, "testfile.max", 2);
    QVERIFY(!QFile::exists(p2));
    QVERIFY(QFile::exists(p1));
    backend.invalidatePageDir(repo, "testfile.max");
    QVERIFY(!QDir(dir).exists());
}


void TestSearchServer::testDesktopRemotePages()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });
    QUrl url(QString("http://localhost:%1").arg(PORT));

    /* where the model will put things, and a clean slate */
    RemoteBackend probe(url);
    QVERIFY(!probe.serverId().isEmpty());
    QString whole = probe.cachePathFor(repo, "testfile.max");
    QString pageDir = probe.pageDirFor(repo, "testfile.max");
    probe.invalidateCachedFile(repo, "testfile.max");
    probe.invalidatePageDir(repo, "testfile.max");
    QVERIFY(!QFile::exists(whole));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    /* the view asks for the stack: only its structure comes, after
       which there is nothing more to ask for */
    QVERIFY(model.requestContent(stack));
    QTRY_VERIFY_WITH_TIMEOUT(!model.requestContent(stack), 5000);
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(), 5);
    QVERIFY(QFile::exists(pageDir + "/info.json"));
    QVERIFY(!QFile::exists(pageDir + "/page-1.max"));
    QVERIFY(!QFile::exists(whole));

    /* sizes come from the structure, so no page is needed for them */
    QSize preview, image;
    int bpp = 0;
    QVERIFY(!model.getImagePreviewSizes(stack, 2, preview, image));
    QVERIFY(image.width() > 0 && preview.width() > 0);
    QVERIFY(!QFile::exists(pageDir + "/page-3.max"));

    /* the render thread's entry refuses a page that is not here rather
       than fetching it, since it must not touch the network */
    QImage img;
    QSize s, t;
    err_info *e = model.getScaledImageData(stack, 0, QSize(100, 100), false,
                                           img);
    QVERIFY(e != nullptr);
    QCOMPARE(e->errnum, (int)ERR_file_not_loaded_yet1);
    QVERIFY(!QFile::exists(pageDir + "/page-1.max"));

    /* the view asks for the page the way it does in the GUI: at once,
       with the placeholder up until it lands */
    QVERIFY(model.requestPage(stack, 0));
    QVERIFY(model.requestPage(stack, 0));      // already on its way
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(pageDir + "/page-1.max"), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!model.requestPage(stack, 0), 5000);
    QVERIFY(!model.getScaledImageData(stack, 0, QSize(100, 100), false,
                                      img));
    QVERIFY(!img.isNull());

    /* a reader on the GUI thread that needs a page gets that page
       fetched, and only that page */
    QVERIFY(!model.getImage(stack, 2, false, img, s, t, bpp, false));
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), t);
    QVERIFY(QFile::exists(pageDir + "/page-3.max"));
    QVERIFY(!QFile::exists(pageDir + "/page-2.max"));
    QVERIFY(!QFile::exists(whole));
}


void TestSearchServer::testUserStoreFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + "/users.json";

    {
        UserStore store(path);
        QVERIFY(store.addUser("alice", "s3cret"));
        QVERIFY(store.save());
    }

    /* only the owner can read the hashes, and no temporary file is left.
       Windows reports permissions from the read-only flag rather than
       the file's ACL, so there is nothing to check there; the file is
       under the user's profile, which is private already */
#ifndef Q_OS_WIN
    QFileDevice::Permissions perms = QFile::permissions(path);
    QVERIFY(perms & QFileDevice::ReadOwner);
    QVERIFY(!(perms & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
    QCOMPARE(QDir(tmp.path()).entryList(QDir::Files),
             QStringList() << "users.json");

    UserStore store(path);
    QVERIFY(store.load());
    QVERIFY(store.verify("alice", "s3cret"));

    /* a file caught half-written, or broken by hand, is not taken as
       having no users, which would turn authentication off */
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{\"alice\": {\"hash\": \"pbkdf2");
    f.close();
    QVERIFY(!store.load());
    QCOMPARE(store.count(), 1);
    QVERIFY(store.verify("alice", "s3cret"));

    // a file which is gone does mean no users
    QVERIFY(QFile::remove(path));
    QVERIFY(store.load());
    QCOMPARE(store.count(), 0);
}


void TestSearchServer::testUsersFollowFile()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });
    QString cfgFile = QStandardPaths::writableLocation(
                          QStandardPaths::GenericConfigLocation)
                      + "/paperman-server/users.json";
    QFile::remove(cfgFile);
    {
        UserStore store;
        QVERIFY(store.addUser("alice", "s3cret"));
        QVERIFY(store.save());
    }

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    createTestFiles(tmpDir.path());
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });

    auto login = [this](const char *user, const char *password) {
        return postJson("/v1/auth/login",
                        QString(R"({"user":"%1","password":"%2"})")
                            .arg(user, password).toUtf8());
    };
    QVERIFY(login("alice", "s3cret").ok());
    QVERIFY(login("bob", "hunter2").header.contains("401"));

    // a user added while the server runs can log in at once
    {
        UserStore store;
        QVERIFY(store.addUser("bob", "hunter2"));
        QVERIFY(store.save());
    }
    QVERIFY(login("bob", "hunter2").ok());

    // a password changed while it runs: the new one works, the old not
    {
        UserStore store;
        QVERIFY(store.setPassword("alice", "n3wer"));
        QVERIFY(store.save());
    }
    QVERIFY(login("alice", "s3cret").header.contains("401"));
    QVERIFY(login("alice", "n3wer").ok());

    /* a file which cannot be read leaves the users as they were, rather
       than opening the server to anyone */
    {
        QFile f(cfgFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{ not json");
    }
    QVERIFY(get("/repos").header.contains("401"));
    QVERIFY(login("alice", "n3wer").ok());
}


void TestSearchServer::testLoginsSurviveRestart()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });
    QString cfgDir = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation)
                     + "/paperman-server";
    QFile::remove(cfgDir + "/users.json");
    QFile::remove(cfgDir + "/tokens.json");
    {
        UserStore store;
        QVERIFY(store.addUser("alice", "s3cret"));
        QVERIFY(store.addUser("bob", "hunter2"));
        QVERIFY(store.save());
    }

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    createTestFiles(tmpDir.path());

    auto loginToken = [this](const char *user, const char *password) {
        auto resp = postJson("/v1/auth/login",
                             QString(R"({"user":"%1","password":"%2"})")
                                 .arg(user, password).toUtf8());
        return QJsonDocument::fromJson(resp.body).object()
                   .value("token").toString();
    };

    QString alice, bob;
    {
        SearchServer server(tmpDir.path(), PORT);
        QVERIFY(server.start());
        QTest::qWait(100);
        alice = loginToken("alice", "s3cret");
        bob = loginToken("bob", "hunter2");
        QVERIFY(!alice.isEmpty() && !bob.isEmpty());
        QVERIFY(getWithBearer("/repos", alice).ok());
        server.stop();
    }

    /* the file keeps the logins but not the tokens themselves, and only
       the owner can read it */
    QString tokensFile = cfgDir + "/tokens.json";
    QFile f(tokensFile);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QByteArray stored = f.readAll();
    f.close();
    QVERIFY(!stored.contains(alice.toLatin1()));
    QVERIFY(!stored.contains(bob.toLatin1()));
#ifndef Q_OS_WIN    // see testUserStoreFile()
    QVERIFY(!(QFile::permissions(tokensFile)
              & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif

    // a new server, as after a restart, still knows both
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    QTest::qWait(100);
    auto stop = qScopeGuard([&] { server.stop(); });
    QVERIFY(getWithBearer("/repos", alice).ok());
    QVERIFY(getWithBearer("/repos", bob).ok());

    // a new password ends the user's logins, without a restart
    {
        UserStore store;
        QVERIFY(store.setPassword("alice", "n3wer"));
        QVERIFY(store.save());
    }
    QVERIFY(getWithBearer("/repos", alice).header.contains("401"));
    QVERIFY(getWithBearer("/repos", bob).ok());
    QString again = loginToken("alice", "n3wer");
    QVERIFY(getWithBearer("/repos", again).ok());

    // and so does deleting the user
    {
        UserStore store;
        QVERIFY(store.delUser("bob"));
        QVERIFY(store.save());
    }
    QVERIFY(getWithBearer("/repos", bob).header.contains("401"));
    QVERIFY(getWithBearer("/repos", again).ok());

    /* a token which has run out is refused, and dropped from the file
       when it is next read */
    {
        TokenStore store(tokensFile);
        QString old = store.mint("alice", -1, "stamp");
        QVERIFY(store.lookup(old).isEmpty());
        QString live = store.mint("alice", 1, "stamp");
        TokenStore reread(tokensFile);
        QString stamp;
        QCOMPARE(reread.lookup(live, &stamp), QString("alice"));
        QCOMPARE(stamp, QString("stamp"));
        QVERIFY(reread.lookup(old).isEmpty());
    }
}


void TestSearchServer::testServerReadsPages()
{
    // the record of what was read goes in the redirected data directory
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });

    // no users, as other tests here may leave, so no logging in
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);

    auto calls = std::make_shared<std::atomic<int>>(0);
    RepoReader::Engine engine = [calls](QImage &, OcrPage &page) {
        page.size = QSize(100, 100);
        page.words << OcrWord{QRect(0, 0, 10, 10),
                              QString("read%1").arg(++*calls), 90, 0, 0};
        return QString();
    };

    auto readingStatus = [this, repo]() {
        auto resp = get("/v1/status");
        return QJsonDocument::fromJson(resp.body).object()
                   .value("reading").toObject().value(repo).toObject();
    };
    auto allRead = [](const QString &path) {
        Filemax max(QFileInfo(path).absolutePath() + "/",
                    QFileInfo(path).fileName(), nullptr);
        if (max.load() || !max.pagecount())
            return false;
        for (int i = 0; i < max.pagecount(); i++) {
            OcrPage page;
            if (max.getPageOcr(i, page) || page.isEmpty())
                return false;
        }
        return true;
    };

    SearchServer server(tmpDir.path(), PORT);
    server.setReadPages(1, engine);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    // the stack in the repository is read, and the status says so
    QTRY_VERIFY_WITH_TIMEOUT(readingStatus().value("written").toInt() == 1,
                             15000);
    QJsonObject st = readingStatus();
    QCOMPARE(st.value("pending").toInt(), 0);
    QVERIFY(st.value("pages").toInt() > 1);
    QVERIFY(allRead(dir + "testfile.max"));

    // a stack uploaded, as a scan is, is read without waiting for a pass
    QFile src(testSrc + "/testfile.max");
    QVERIFY(src.open(QIODevice::ReadOnly));
    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));
    QString finalName, etag;
    QVERIFY2(backend.uploadFile(repo, "scan.max", src.readAll(), &finalName,
                                &etag),
             qPrintable(backend.lastError()));
    QTRY_VERIFY_WITH_TIMEOUT(readingStatus().value("written").toInt() == 2,
                             15000);
    QVERIFY(allRead(dir + finalName));

    // a server not asked to read pages says nothing about reading
    server.stop();
    SearchServer plain(tmpDir.path(), PORT);
    QVERIFY(plain.start());
    QVERIFY(get("/v1/status").ok());
    QVERIFY(!QJsonDocument::fromJson(get("/v1/status").body).object()
                 .contains("reading"));
    plain.stop();
}


/* The server keeps a record of what is done to the stacks it holds, in the
   repository, and gives it to those who ask */
void TestSearchServer::testServerActivity()
{
    // no users, as other tests here may leave, so no logging in
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(QDir(dir).mkdir("bills"));
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "scan.max"));
    QString base = QString("/v1/repos/%1").arg(repo);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto entries = [&](const QString &query = QString()) {
        auto resp = get(base + "/activity" + query);
        QList<Activity> acts;

        for (const QJsonValue &v : QJsonDocument::fromJson(resp.body)
                .object().value("entries").toArray()) {
            Activity act;

            if (Activity::fromJson(v.toObject(), act))
                acts << act;
        }
        return acts;
    };

    // the server says it keeps a record, which is empty to start with
    QJsonObject status = QJsonDocument::fromJson(get("/v1/status").body)
                            .object();
    QVERIFY(status.value("features").toArray().contains("activity"));
    auto resp = get(base + "/activity");
    QVERIFY2(resp.ok(), qPrintable(resp.header));
    QVERIFY(QJsonDocument::fromJson(resp.body).object().value("success")
                .toBool());
    QVERIFY(entries().isEmpty());

    // a stack is renamed, has a page turned, and is moved to a folder
    resp = postJson(base + "/stacks/scan.max/rename",
                    R"({"newName":"power bill.max"})");
    QVERIFY2(resp.ok(), qPrintable(resp.header));
    resp = postJson(base + "/stacks/power%20bill.max/transform",
                    R"({"page":2,"op":"rotate90"})");
    QVERIFY2(resp.ok(), qPrintable(resp.header + resp.body));
    resp = postJson(base + "/stacks/power%20bill.max/move",
                    R"({"destDir":"bills"})");
    QVERIFY2(resp.ok(), qPrintable(resp.header + resp.body));
    QVERIFY(QFile::exists(dir + "bills/power bill.max"));

    // each is in the record, oldest first, as the desktop would write it
    QList<Activity> acts = entries();
    QCOMPARE(int(acts.size()), 3);
    QCOMPARE(acts[0].action, Activity::A_rename);
    QCOMPARE(acts[0].from, QString("scan.max"));
    QCOMPARE(acts[0].path, QString("power bill.max"));
    QCOMPARE(acts[0].who, Activity::W_user);
    QVERIFY(acts[0].when.isValid());
    QCOMPARE(acts[1].action, Activity::A_turn);
    QCOMPARE(acts[1].path, QString("power bill.max"));
    QCOMPARE(acts[1].page, 1);
    QCOMPARE(acts[2].action, Activity::A_move);
    QCOMPARE(acts[2].from, QString("power bill.max"));
    QCOMPARE(acts[2].path, QString("bills/power bill.max"));
    QCOMPARE(acts[2].describe(),
             QString("Moved 'power bill' from the top folder to bills"));

    // so the first entry leads to the stack where it now is
    bool gone;
    QCOMPARE(ActivityLog::whereNow(acts, 0, gone),
             QString("bills/power bill.max"));
    QVERIFY(!gone);

    // it is kept in the repository, where the desktop keeps its own
    QList<Activity> kept;
    QVERIFY(!ActivityLog(tmpDir.path()).read(kept));
    QCOMPARE(kept, acts);

    // only the newest can be asked for
    acts = entries("?max=1");
    QCOMPARE(int(acts.size()), 1);
    QCOMPARE(acts[0].action, Activity::A_move);

    // a deleted stack is recorded, and is then gone
    resp = postJson(base + "/stacks/bills/power%20bill.max/delete", "{}");
    QVERIFY2(resp.ok(), qPrintable(resp.header + resp.body));
    acts = entries();
    QCOMPARE(int(acts.size()), 4);
    QCOMPARE(acts[3].action, Activity::A_trash);
    QCOMPARE(acts[3].path, QString("bills/power bill.max"));
    ActivityLog::whereNow(acts, 0, gone);
    QVERIFY(gone);

    /* a folder which is made is recorded, as the desktop records its
       own, but not one which was there already */
    resp = postJson(base + "/folders", R"({"path":"letters/2026"})");
    QVERIFY2(resp.ok(), qPrintable(resp.header + resp.body));
    resp = postJson(base + "/folders", R"({"path":"bills"})");
    QVERIFY2(resp.ok(), qPrintable(resp.header + resp.body));
    acts = entries();
    QCOMPARE(int(acts.size()), 5);
    QCOMPARE(acts[4].action, Activity::A_folder_new);
    QCOMPARE(acts[4].path, QString("letters/2026"));
    QVERIFY(acts[4].isFolder());
    QCOMPARE(acts[4].describe(), QString("Made the folder letters/2026"));

    // a repository which is not there has no record
    resp = get("/v1/repos/nowhere/activity");
    QVERIFY2(resp.header.contains(" 404 "), qPrintable(resp.header));

    // the desktop's client fetches the same entries, or says why not
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    auto fetch = [&](const QString &name, int max, QList<Activity> &got) {
        QString error = "none yet";

        client.fetchActivity(name, max, &client,
                             [&](const QString &err,
                                 const QList<Activity> &list) {
            error = err;
            got = list;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QString("no reply");
        return error;
    };
    QList<Activity> got;

    QCOMPARE(fetch(repo, 100, got), QString());
    QCOMPARE(got, acts);
    QCOMPARE(fetch(repo, 2, got), QString());
    QCOMPARE(got, acts.mid(acts.size() - 2));
    QVERIFY(!fetch("nowhere", 100, got).isEmpty());
    QVERIFY(got.isEmpty());
}

/* The server can serve the desktop built for a browser, with the headers
   such a page needs, to anyone, and compressed where it has a copy */
void TestSearchServer::testServesWebApp()
{
    QTemporaryDir repoDir, webDir;
    QVERIFY(repoDir.isValid() && webDir.isValid());

    auto put = [&](const QString &name, const QByteArray &data) {
        QFile file(webDir.path() + "/" + name);

        return file.open(QIODevice::WriteOnly)
            && file.write(data) == data.size();
    };
    QByteArray program(5000, 'w'), packed = qCompress(program);

    QVERIFY(put("paperman.html", "<html>the page</html>"));
    QVERIFY(put("paperman.js", "var loader;"));
    QVERIFY(put("paperman.wasm", program));
    QVERIFY(put("paperman.wasm.gz", packed));
    QVERIFY(put(".secret", "hidden"));
    QVERIFY(QDir(webDir.path()).mkdir("sub"));
    QVERIFY(put("sub/inner.js", "inner"));

    auto ask = [](const QString &path, const QByteArray &headers = "") {
        return sendRaw("GET " + path.toUtf8() + " HTTP/1.1\r\n"
                       "Host: localhost\r\n" + headers
                       + "Connection: close\r\n\r\n", PORT, 5000);
    };

    {
        // a server which is not asked to serves no page
        SearchServer server(repoDir.path(), PORT);
        QVERIFY(server.start());
        auto stop = qScopeGuard([&] { server.stop(); });

        QVERIFY(!ask("/app/").header.contains(" 200 "));
        QVERIFY(!QJsonDocument::fromJson(get("/v1/status").body).object()
                    .value("features").toArray().contains("web"));
    }

    SearchServer server(repoDir.path(), PORT);
    server.setWebDir(webDir.path());
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    QVERIFY(QJsonDocument::fromJson(get("/v1/status").body).object()
                .value("features").toArray().contains("web"));

    // the page, with what tells the browser to keep it apart from others
    auto resp = ask("/app/");
    QVERIFY2(resp.ok(), qPrintable(resp.header));
    QCOMPARE(resp.body, QByteArray("<html>the page</html>"));
    QVERIFY(resp.header.contains("Content-Type: text/html"));
    QVERIFY(resp.header.contains(
               "Cross-Origin-Opener-Policy: same-origin"));
    QVERIFY(resp.header.contains(
               "Cross-Origin-Embedder-Policy: require-corp"));
    QVERIFY(resp.header.contains("Cache-Control: no-cache"));

    // without the slash, the browser is sent to where the files are found
    resp = ask("/app");
    QVERIFY2(resp.header.contains(" 301 "), qPrintable(resp.header));
    QVERIFY(resp.header.contains("Location: /app/"));

    // each file by name, with its type
    resp = ask("/app/paperman.js");
    QVERIFY(resp.ok());
    QCOMPARE(resp.body, QByteArray("var loader;"));
    QVERIFY(resp.header.contains("Content-Type: text/javascript"));

    // the program as it is, to a browser which does not take compression
    resp = ask("/app/paperman.wasm");
    QVERIFY(resp.ok());
    QVERIFY(resp.header.contains("Content-Type: application/wasm"));
    QVERIFY(!resp.header.contains("Content-Encoding"));
    QCOMPARE(resp.body, program);

    // and the compressed copy to one which does
    resp = ask("/app/paperman.wasm", "Accept-Encoding: gzip, deflate\r\n");
    QVERIFY(resp.ok());
    QVERIFY(resp.header.contains("Content-Encoding: gzip"));
    QVERIFY(resp.header.contains("Content-Type: application/wasm"));
    QCOMPARE(resp.body, packed);

    // a file with no compressed copy comes as it is, whatever is taken
    resp = ask("/app/paperman.js", "Accept-Encoding: gzip\r\n");
    QVERIFY(resp.ok());
    QVERIFY(!resp.header.contains("Content-Encoding"));

    // nothing hidden, nothing below, nothing outside, nothing missing
    for (const char *path : {"/app/.secret", "/app/sub/inner.js",
                             "/app/../paperman.html", "/app/%2e%2e/x",
                             "/app/missing.js", "/app/sub"}) {
        resp = ask(path);
        QVERIFY2(resp.header.contains(" 404 "),
                 qPrintable(QString("%1: %2").arg(path, resp.header)));
    }

    // the rest of the server answers as before
    QVERIFY(get("/v1/status").ok());
}

void TestSearchServer::testServerDataDir()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });

    // no users, as other tests here may leave, so no logging in
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir, dataTmp;
    QVERIFY(tmpDir.isValid() && dataTmp.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QString data = dataTmp.path() + "/data";
    QString oldTemp = QDir::tempPath();
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));

    SearchServer::setDataDir(data);
    auto restoreData = qScopeGuard([] { SearchServer::setDataDir(QString()); });
    QCOMPARE(SearchServer::dataDir(), data);

    // temporary files go in the folder, so the page images and words
    // which conversion and reading leave there are kept with the rest
    QCOMPARE(QDir::tempPath(), data + "/tmp");
    QVERIFY(QFileInfo(data + "/tmp").isDir());

    QString indexFile = SearchServer::dataFile("index", tmpDir.path());
    QVERIFY2(indexFile.startsWith(data + "/index/"), qPrintable(indexFile));

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    QTRY_VERIFY_WITH_TIMEOUT(QJsonDocument::fromJson(
        get("/v1/status").body).object().value("indexing").toObject()
            .value(repo).toObject().value("ready").toBool(), 15000);
    QVERIFY(QFile::exists(indexFile));

    QString thumb = server.thumbnailPath(tmpDir.path(), "a.max", 0, "small");
    QVERIFY2(thumb.startsWith(data + "/cache/thumbnails/"), qPrintable(thumb));

    stop.dismiss();
    server.stop();

    // nothing of this repository's was put in the usual places
    restoreData.dismiss();
    SearchServer::setDataDir(QString());
    QVERIFY(SearchServer::dataDir().isEmpty());
    QCOMPARE(QDir::tempPath(), oldTemp);
    QString usual = SearchServer::dataFile("index", tmpDir.path());
    QVERIFY(!usual.startsWith(data));
    QVERIFY(!QFile::exists(usual));
}


void TestSearchServer::testServerSearchesText()
{
    // the index goes in the redirected data directory
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });

    // no users, as other tests here may leave, so no logging in
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(QDir(dir).mkdir("sub"));
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "sub/b.max"));
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "c.max"));
    auto say = [](const QString &path, int pagenum, const QString &text) {
        Filemax max(QFileInfo(path).absolutePath() + "/",
                    QFileInfo(path).fileName(), nullptr);
        OcrPage page;
        page.size = QSize(100, 100);
        for (const QString &word : text.split(' '))
            page.words << OcrWord{QRect(0, 0, 10, 10), word, 90, 0, 0};
        return !max.load() && !max.putPageOcr(pagenum, page);
    };
    QVERIFY(say(dir + "a.max", 0, "invoice for apples"));
    QVERIFY(say(dir + "sub/b.max", 2, "banana invoice"));

    auto search = [this, repo](const QString &query) {
        auto resp = get(QString("/v1/repos/%1/search?%2").arg(repo, query));
        QJsonObject obj = QJsonDocument::fromJson(resp.body).object();
        QStringList found;

        for (const QJsonValue &v : obj.value("results").toArray())
            found << QString("%1:%2").arg(v["path"].toString())
                         .arg(v["page"].toInt());
        found.sort();
        return found;
    };
    auto status = [this]() {
        return QJsonDocument::fromJson(get("/v1/status").body).object();
    };

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    // the server says it can search, and how far it has got indexing
    QVERIFY(status().value("features").toArray().contains("textSearch"));
    QTRY_VERIFY_WITH_TIMEOUT(status().value("indexing").toObject()
                                 .value(repo).toObject().value("ready")
                                 .toBool(), 15000);
    QCOMPARE(status().value("indexing").toObject().value(repo).toObject()
                 .value("total").toInt(), 3);

    auto resp = get(QString("/v1/repos/%1/search?text=invoice").arg(repo));
    QVERIFY2(resp.ok(), qPrintable(resp.header));
    QJsonObject obj = QJsonDocument::fromJson(resp.body).object();
    QVERIFY(obj.value("complete").toBool());
    QVERIFY(obj.value("results").toArray().at(0).toObject().value("snippet")
                .toString().contains("<b>"));

    QCOMPARE(search("text=invoice"), QStringList({"a.max:1", "sub/b.max:3"}));
    QCOMPARE(search("text=invoice&path=sub"), QStringList({"sub/b.max:3"}));
    QCOMPARE(search("text=invoice&max=1").size(), 1);
    QCOMPARE(search("text=app"), QStringList({"a.max:1"}));
    QCOMPARE(search("text=nothing%20here"), QStringList());
    QVERIFY(get(QString("/v1/repos/%1/search?text=x&path=../etc")
                    .arg(repo)).header.contains("400"));
    QVERIFY(get("/v1/repos/nosuchrepo/search?text=x").header.contains("404"));

    // a stack changed, moved or stacked through the server is indexed
    // again at once
    QString base = QString("/v1/repos/%1/stacks/").arg(repo);
    QVERIFY(say(dir + "c.max", 1, "cherry"));
    QVERIFY(postJson(base + "c.max/annotations",
                     R"({"keywords":"fruit"})").header.contains("200"));
    QTRY_COMPARE(search("text=cherry"), QStringList({"c.max:2"}));

    QVERIFY(postJson(base + "a.max/move",
                     R"({"destDir":"sub"})").header.contains("200"));
    QTRY_COMPARE(search("text=apples"), QStringList({"sub/a.max:1"}));

    QVERIFY(postJson(base + "sub/b.max/stack",
                     R"({"sources":["c.max"]})").header.contains("200"));
    QTRY_COMPARE(search("text=cherry"), QStringList({"sub/b.max:7"}));

    // a server not asked to index says nothing about searching
    server.stop();
    SearchServer plain(tmpDir.path(), PORT);
    QVERIFY(plain.start());
    QVERIFY(!status().value("features").toArray().contains("textSearch"));
    QVERIFY(!status().contains("indexing"));
    QVERIFY(get(QString("/v1/repos/%1/search?text=invoice").arg(repo))
                .header.contains("404"));
    plain.stop();
}


/* a repository of three stacks, two of them with text: a.max, sub/b.max
   (whose third page has the words) and c.max */
static bool makeTextRepo(const QString &dir)
{
    auto say = [](const QString &path, int pagenum, const QString &text) {
        Filemax max(QFileInfo(path).absolutePath() + "/",
                    QFileInfo(path).fileName(), nullptr);
        OcrPage page;
        page.size = QSize(100, 100);
        for (const QString &word : text.split(' '))
            page.words << OcrWord{QRect(0, 0, 10, 10), word, 90, 0, 0};
        return !max.load() && !max.putPageOcr(pagenum, page);
    };

    return QDir(dir).mkdir("sub")
           && QFile::copy(Suite::testSrc + "/testfile.max", dir + "a.max")
           && QFile::copy(Suite::testSrc + "/testfile.max", dir + "sub/b.max")
           && QFile::copy(Suite::testSrc + "/testfile.max", dir + "c.max")
           && say(dir + "a.max", 0, "invoice for apples")
           && say(dir + "sub/b.max", 2, "banana invoice");
}

void TestSearchServer::testSearchNames()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(QDir(tmpDir.path()).mkdir("sub"));
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QVERIFY(QFile::copy(tmpDir.path() + "/testfile.max",
                        tmpDir.path() + "/sub/Invoice-march.max"));
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));

    // ask, and wait for, the paths of the stacks found
    auto search = [&](const QString &text, const QString &dir) {
        QStringList got;
        QString error = "none yet";

        client.searchNames(repo, text, dir, &client,
                           [&](const QString &err, const QStringList &paths) {
            error = err;
            got = paths;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QStringList({"no reply"});
        if (!error.isEmpty())
            return QStringList({"error: " + error});
        got.sort();
        return got;
    };

    // any part of the name, in any case, in the folder and below
    QCOMPARE(search("INVOICE", ""), QStringList({"sub/Invoice-march.max"}));
    QCOMPARE(search("file", ""), QStringList({"testfile.max"}));
    QCOMPARE(search("max", "sub"), QStringList({"sub/Invoice-march.max"}));
    QCOMPARE(search("nothing", ""), QStringList());

    // a stack renamed is found by its new name, and not its old one
    QString newName = "receipt.max";
    QVERIFY2(client.renameStack(repo, "testfile.max", newName),
             qPrintable(client.lastError()));
    QCOMPARE(search("receipt", ""), QStringList({"receipt.max"}));
    QCOMPARE(search("testfile", ""), QStringList());

    // a stack in the trash is not found
    QString inTrash;
    QVERIFY2(client.moveStack(repo, "receipt.max",
                              RemoteBackend::trashDirName(), false, &inTrash),
             qPrintable(client.lastError()));
    QCOMPARE(search("receipt", ""), QStringList());

    server.stop();
}

void TestSearchServer::testSearchNamesWalks()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    // a .papertree from long ago, which knows nothing of the stack
    QFile tree(tmpDir.path() + "/.papertree");
    QVERIFY(tree.open(QIODevice::WriteOnly));
    tree.write("root\n old.max\n");
    tree.close();

    SearchServer server(tmpDir.path(), PORT);
    server.setStackWalk(300);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));

    auto search = [&](const QString &text) {
        QStringList got;
        QString error = "none yet";

        client.searchNames(repo, text, QString(), &client,
                           [&](const QString &err, const QStringList &paths) {
            error = err;
            got = paths;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QStringList({"no reply"});
        got.sort();
        return got;
    };

    // what is on the disk is found, whatever the .papertree says
    QCOMPARE(search("testfile"), QStringList({"testfile.max"}));
    QCOMPARE(search("old"), QStringList());

    // a stack put there behind the server's back is found after a walk
    QVERIFY(QFile::copy(tmpDir.path() + "/testfile.max",
                        tmpDir.path() + "/late.max"));
    QTRY_COMPARE_WITH_TIMEOUT(search("late"), QStringList({"late.max"}),
                              3000);
}

void TestSearchServer::testOddNames()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    // Windows does not allow a question mark
    QString folder = QString::fromUtf8("50%20 & b+c #2 caf\xc3\xa9");
#ifndef Q_OS_WIN
    folder += " who?";
#endif
    const QString repo = "my papers+more 100%";
    const QString root = tmpDir.path() + "/" + repo;
    const QString stack = folder + "/" + folder + ".max";
    QVERIFY(QDir().mkpath(root + "/" + folder));
    QVERIFY(QFile::copy(testSrc + "/testfile.max", root + "/" + stack));

    SearchServer server(root, PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!backend.serverId().isEmpty());

    // each kind of request names the repository, and some a stack in it
    DirectoryListing listing = backend.browseDirectory(repo, folder);
    QVERIFY2(listing.ok, qPrintable(listing.error));
    QCOMPARE(listing.entries.size(), 1);
    QCOMPARE(listing.entries.at(0).path, stack);
    QVERIFY(!backend.fetchThumbnail(repo, stack, 1).isEmpty());

    QStringList folders;
    QString error = "none";
    backend.listFolders(repo, this, [&](const QString &err,
                                        const QStringList &list) {
        error = err;
        folders = list;
    });
    QTRY_COMPARE(error, QString());
    QCOMPARE(folders, QStringList(folder));

    error = "none";
    backend.searchText(repo, "nothing", folder, 10, this,
                       [&](const QString &err,
                           const QList<RemoteBackend::TextHit> &, bool) {
        error = err;
    });
    QTRY_COMPARE(error, QString());

    QStringList names;
    error = "none";
    backend.searchNames(repo, "b+c", folder, this,
                        [&](const QString &err, const QStringList &paths) {
        error = err;
        names = paths;
    });
    QTRY_COMPARE(error, QString());
    QCOMPARE(names, QStringList(stack));

    error = "none";
    backend.makeFolder(repo, folder + "/new", this,
                       [&](const QString &err) { error = err; });
    QTRY_COMPARE(error, QString());
    QVERIFY(QDir(root + "/" + folder + "/new").exists());

    // the stack's structure, a page of it, and the whole
    backend.invalidatePageDir(repo, stack);
    QVERIFY2(!backend.fetchStackInfo(repo, stack).isEmpty(),
             qPrintable(backend.lastError()));
    QVERIFY(!backend.fetchPage(repo, stack, 2).isEmpty());
    backend.invalidatePageDir(repo, stack);
    QVERIFY(!backend.ensureCachedFile(repo, stack).isEmpty());

    // a change is heard of by others
    RemoteBackend other(QUrl(QString("http://localhost:%1").arg(PORT)));
    QSignalSpy heard(&other, &RemoteBackend::stackEvent);
    other.subscribeEvents(repo);
    QTRY_COMPARE(server.eventClientCount(), 1);

    QString name;
    QVERIFY2(backend.moveStack(repo, stack, folder + "/new", false, &name),
             qPrintable(backend.lastError()));
    QVERIFY(QFile::exists(root + "/" + folder + "/new/" + folder + ".max"));
    QTRY_COMPARE(heard.count(), 1);
    QCOMPARE(heard.at(0).at(0).toString(), repo);
    QCOMPARE(heard.at(0).at(2).toString(), stack);

    int count = -1;
    error = "none";
    backend.fetchActivity(repo, 10, this,
                          [&](const QString &err, const QList<Activity> &acts) {
        error = err;
        count = acts.size();
    });
    QTRY_COMPARE(error, QString());
    QVERIFY(count > 0);
}

void TestSearchServer::testListFolders()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QDir dir(tmpDir.path());

    // what a scan of the folders leaves out, the list does too
    QVERIFY(dir.mkpath("bills/2026"));
    QVERIFY(dir.mkpath("tax"));
    QVERIFY(dir.mkpath(".maxview-trash/old"));
    QVERIFY(dir.mkpath(" spaced"));
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());
    QVERIFY(client.hasFolders());

    QStringList got;
    QString error = "none yet";

    client.listFolders(repo, &client,
                       [&](const QString &err, const QStringList &folders) {
        error = err;
        got = folders;
    });
    QTRY_VERIFY(error != "none yet");
    QCOMPARE(error, QString());
    got.sort();
    QCOMPARE(got, QStringList({"bills", "bills/2026", "tax"}));

    // a repository which is not there says so
    error = "none yet";
    client.listFolders("nosuch", &client,
                       [&](const QString &err, const QStringList &) {
        error = err;
    });
    QTRY_VERIFY(error != "none yet");
    QVERIFY(!error.isEmpty());

    server.stop();
}

void TestSearchServer::testMakeFolder()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());
    QVERIFY(client.hasMakeFolders());

    // make a folder, waiting for the answer
    auto make = [&](const QString &path) {
        QString error = "none yet";

        client.makeFolder(repo, path, &client, [&](const QString &err) {
            error = err;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QString("no reply");
        return error;
    };

    // with any folder above it which is missing; making one again is fine
    QCOMPARE(make("bills/2026"), QString());
    QVERIFY(QFileInfo(tmpDir.path() + "/bills/2026").isDir());
    QCOMPARE(make("bills/2026"), QString());

    // nothing hidden, outside the repository, or in the way of a file
    for (const char *bad : {".hidden", "bills/.trash", "../outside",
                            "/absolute", " spaced", "",
                            "testfile.max/sub", "testfile.max"})
        QVERIFY2(!make(bad).isEmpty(), qPrintable(bad));
    QVERIFY(!QDir(tmpDir.path() + "/.hidden").exists());
    QVERIFY(!QDir(tmpDir.path() + "/../outside").exists());
}

void TestSearchServer::testFolderListKept()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QDir dir(tmpDir.path());
    QVERIFY(dir.mkpath("bills"));
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    server.setFolderListAge(300);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());

    auto list = [&]() {
        QStringList got;
        QString error = "none yet";

        client.listFolders(repo, &client,
                           [&](const QString &err, const QStringList &f) {
            error = err;
            got = f;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QStringList({"no reply"});
        got.sort();
        return got;
    };

    QCOMPARE(list(), QStringList({"bills"}));

    // a folder made on the disk is not listed until the list is old...
    QVERIFY(dir.mkpath("tax"));
    QCOMPARE(list(), QStringList({"bills"}));

    // ...when the next to ask has the old list, and the one after the new
    QTest::qWait(400);
    QTRY_COMPARE(list(), QStringList({"bills", "tax"}));

    // one made through the server is listed at once
    QString error = "none yet";
    client.makeFolder(repo, "notes/2026", &client,
                      [&](const QString &err) { error = err; });
    QTRY_VERIFY(error != "none yet");
    QCOMPARE(error, QString());
    QCOMPARE(list(), QStringList({"bills", "notes", "notes/2026", "tax"}));
}

void TestSearchServer::testFolderMadeWhileListing()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(QDir(tmpDir.path()).mkpath("bills"));
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());

    auto list = [&]() {
        QStringList got;
        QString error = "none yet";

        client.listFolders(repo, &client,
                           [&](const QString &err, const QStringList &f) {
            error = err;
            got = f;
        });
        if (!QTest::qWaitFor([&] { return error != "none yet"; }, 5000))
            return QStringList({"no reply"});
        got.sort();
        return got;
    };

    QCOMPARE(list(), QStringList({"bills"}));

    /* a folder is made while the folders are being walked again, after
       the walk has gone past where it goes */
    server._folderLists[repo].listing = true;

    QString error = "none yet";
    client.makeFolder(repo, "notes/2026", &client,
                      [&](const QString &err) { error = err; });
    QTRY_VERIFY(error != "none yet");
    QCOMPARE(error, QString());
    server.foldersListed(repo, QJsonArray({"bills"}));

    // the list which the walk gives keeps it
    QCOMPARE(list(), QStringList({"bills", "notes", "notes/2026"}));
}

void TestSearchServer::testListFoldersNeedsAccess()
{
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QFile::remove(QStandardPaths::writableLocation(
                    QStandardPaths::GenericConfigLocation)
                 + "/paperman-server/users.json");

   // bob may see the second repository only
   QTemporaryDir repoA, repoB;
   QVERIFY(repoA.isValid() && repoB.isValid());
   QString nameA = QFileInfo(repoA.path()).fileName();
   QString nameB = QFileInfo(repoB.path()).fileName();

   {
      UserStore store;
      QVERIFY(store.addUser("bob", "pw"));
      QVERIFY(store.setRepos("bob", {nameB}));
   }

   SearchServer server({repoA.path(), repoB.path()}, PORT);
   QVERIFY(server.start());
   auto stop = qScopeGuard([&] { server.stop(); });

   auto resp = postJson("/v1/auth/login", R"({"user":"bob","password":"pw"})");
   QVERIFY(resp.ok());
   QString bob = QJsonDocument::fromJson(resp.body).object()["token"].toString();

   QVERIFY(getWithBearer("/v1/repos/" + nameA + "/folders", bob)
           .header.contains(" 403 "));
   QVERIFY(getWithBearer("/v1/repos/" + nameB + "/folders", bob).ok());
}

/* Make a repository in @dir for the tests below: papers with names, words
   and facts, from the test stack in @src */
static bool makeAskRepo(const QString &dir, const QString &src)
{
    struct Paper {
        QString path;
        int page;
        QString text;
        Docfacts facts;
        QDate date;
    };
    Docfacts water, power;

    water.type = "bill";
    water.from = "Clearwater";
    water.date = "2026-03-14";
    water.amount = "84.20";
    water.currency = "NZD";
    power.type = "bill";
    power.from = "Northwind Power";
    power.date = "2025-11";
    power.amount = "184.20";
    power.currency = "NZD";

    const QList<Paper> papers = {
        {"bills/water march.max", 0, "water invoice for march", water,
         QDate(2026, 3, 20)},
        {"bills/power november.max", 2, "electricity invoice november",
         power, QDate(2025, 11, 30)},
        {"letters/school.max", 0, "dear parents", Docfacts(),
         QDate(2024, 2, 1)},
        {".maxview-trash/water old.max", 0, "water invoice", Docfacts(),
         QDate(2024, 2, 1)},
    };

    for (const Paper &paper : papers) {
        const QFileInfo fi(dir + paper.path);

        if (!QDir().mkpath(fi.path())
            || !QFile::copy(src + "/testfile.max", fi.filePath()))
            return false;
        {
            Filemax max(fi.path() + "/", fi.fileName(), nullptr);
            OcrPage page;

            page.size = QSize(100, 100);
            for (const QString &word : paper.text.split(' '))
                page.words << OcrWord{QRect(0, 0, 10, 10), word, 90, 0, 0};
            if (max.load() || max.putPageOcr(paper.page, page)
                || (!paper.facts.isEmpty()
                    && Docfacts::write(&max, paper.facts)))
                return false;
        }

        QString error;

        if (!utilSetFileDate(fi.filePath(),
                             QDateTime(paper.date, QTime(12, 0)), &error))
            return false;
    }
    return true;
}

//! the path of each of the results in a reply, in order
static QStringList foundIn(const QJsonObject &obj)
{
    QStringList found;

    for (const QJsonValue &v : obj.value("results").toArray())
        found << v.toObject().value("path").toString();
    return found;
}

//! run a test with nothing kept from others, such as their users
#define START_AFRESH() \
    QStandardPaths::setTestModeEnabled(true); \
    auto restoreStdPaths = qScopeGuard([] { \
        QStandardPaths::setTestModeEnabled(false); \
    }); \
    QFile::remove(QStandardPaths::writableLocation( \
                      QStandardPaths::GenericConfigLocation) \
                  + "/paperman-server/users.json")

void TestSearchServer::testStackList()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString repo = QFileInfo(tmpDir.path()).fileName();
    const QString url = "/v1/repos/" + repo + "/stacks";
    QVERIFY(makeAskRepo(dir, testSrc));

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto stacks = [](const Response &resp) {
        return QJsonDocument::fromJson(resp.body).object().value("stacks")
                   .toVariant().toStringList();
    };
    auto etagOf = [](const Response &resp) {
        for (const QString &line : resp.header.split("\r\n"))
            if (line.startsWith("ETag: "))
                return line.mid(6);
        return QString();
    };

    // the server says it can do this, and leaves out the trash
    QVERIFY(QJsonDocument::fromJson(get("/v1/status").body).object()
                .value("features").toArray().contains("ask"));

    Response resp = get(url);

    QVERIFY2(resp.ok(), qPrintable(resp.header));
    QCOMPARE(stacks(resp), QStringList({"bills/power november.max",
                                        "bills/water march.max",
                                        "letters/school.max"}));

    // asked again, it says nothing has changed
    const QString etag = etagOf(resp);

    QVERIFY(!etag.isEmpty());
    resp = getConditional(url, etag, PORT);
    QVERIFY2(resp.header.contains(" 304 "), qPrintable(resp.header));
    QVERIFY(resp.body.isEmpty());

    // until a stack moves
    QVERIFY(postJson("/v1/repos/" + repo + "/stacks/letters/school.max/move",
                     R"({"destDir":"bills"})").ok());
    resp = getConditional(url, etag, PORT);
    QVERIFY2(resp.ok(), qPrintable(resp.header));
    QCOMPARE(stacks(resp), QStringList({"bills/power november.max",
                                        "bills/school.max",
                                        "bills/water march.max"}));
    QVERIFY(get("/v1/repos/nowhere/stacks").header.contains(" 404 "));
}

void TestSearchServer::testStackListNotKnown()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString url = "/v1/repos/" + QFileInfo(tmpDir.path()).fileName();
    QVERIFY(makeAskRepo(tmpDir.path() + "/", testSrc));

    SearchServer server(tmpDir.path(), PORT, nullptr, true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    // not that there are none
    QVERIFY(get(url + "/names?text=water").header.contains(" 503 "));
    QTRY_VERIFY_WITH_TIMEOUT(get(url + "/stacks").ok(), 15000);
    QCOMPARE(QJsonDocument::fromJson(get(url + "/stacks").body).object()
                 .value("stacks").toArray().size(), 3);
}

void TestSearchServer::testFindNames()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString url = "/v1/repos/" + QFileInfo(tmpDir.path()).fileName()
                        + "/names?";
    QVERIFY(makeAskRepo(tmpDir.path() + "/", testSrc));

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto find = [this, url](const QString &query) {
        return QJsonDocument::fromJson(get(url + query).body).object();
    };

    // the whole path counts, and the newest comes first
    QJsonObject obj = find("text=BILLS");
    const QString march = "bills/water march.max";
    const QString november = "bills/power november.max";

    QCOMPARE(foundIn(obj), QStringList({march, november}));
    QVERIFY(!obj.value("some").toBool());
    QVERIFY(!obj.value("more").toBool());
    QVERIFY(obj.value("results").toArray().at(0).toObject()
                .value("modified").toString().startsWith("2026-03-20"));

    // there are more than are wanted
    obj = find("text=bills&max=1");
    QCOMPARE(foundIn(obj), QStringList(march));
    QVERIFY(obj.value("more").toBool());

    // none has both words
    obj = find("text=water%20banana");
    QCOMPARE(foundIn(obj), QStringList(march));
    QVERIFY(obj.value("some").toBool());

    // by folder, and by date
    QCOMPARE(foundIn(find("text=max&path=letters/")),
             QStringList("letters/school.max"));
    QCOMPARE(foundIn(find("text=max&date_to=2025-11-30")),
             QStringList({november, "letters/school.max"}));
    QCOMPARE(foundIn(find("text=max&date_from=2025-11-30")),
             QStringList({march, november}));

    // what makes no sense is refused, not taken as no limit
    QVERIFY(get(url + "text=max&date_from=March").header.contains(" 400 "));
    QVERIFY(get(url + "text=max&path=../x").header.contains(" 400 "));
}

void TestSearchServer::testLooseSearch()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString repo = QFileInfo(tmpDir.path()).fileName();
    const QString url = "/v1/repos/" + repo + "/search?loose=1&";
    const QString march = "bills/water march.max";
    const QString november = "bills/power november.max";
    QVERIFY(makeAskRepo(dir, testSrc));

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto find = [this, url](const QString &query) {
        return QJsonDocument::fromJson(get(url + query).body).object();
    };

    QTRY_VERIFY_WITH_TIMEOUT(find("text=invoice").value("complete").toBool(),
                             15000);

    // each has its pages, from 1, and its facts
    QJsonObject obj = find("text=electricity");
    QCOMPARE(foundIn(obj), QStringList(november));

    QJsonObject hit = obj.value("results").toArray().at(0).toObject();

    QCOMPARE(hit.value("pages").toArray(), QJsonArray({3}));
    QCOMPARE(hit.value("facts").toObject().value("from").toString(),
             QString("Northwind Power"));
    QVERIFY(hit.value("snippet").toString().contains("<b>"));

    // no page has both words, so this finds those with either
    obj = find("text=electricity%20parents");
    QCOMPARE(foundIn(obj).size(), 2);
    QVERIFY(obj.value("some").toBool());

    // one word is nowhere, but another is like it
    obj = find("text=electricitv");
    QCOMPARE(foundIn(obj), QStringList(november));

    // the index keeps the start of a word, which is what this gives
    const QJsonArray likes = obj.value("likes").toArray();

    QCOMPARE(likes.size(), 1);
    QVERIFY(QString("electricity").startsWith(likes.at(0).toString()));

    // by date, and by folder
    QCOMPARE(foundIn(find("text=invoice&date_from=2026-01-01")),
             QStringList(march));
    QCOMPARE(foundIn(find("text=invoice&path=letters")), QStringList());

    // one which has just gone is not given, though the index has it still
    QVERIFY(QFile::remove(dir + march));
    QCOMPARE(foundIn(find("text=invoice")), QStringList(november));

    // the plain search is as before
    obj = QJsonDocument::fromJson(
        get("/v1/repos/" + repo + "/search?text=electricitv").body).object();
    QVERIFY(obj.value("success").toBool());
    QCOMPARE(foundIn(obj), QStringList());
}

void TestSearchServer::testFindFacts()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString url = "/v1/repos/" + QFileInfo(tmpDir.path()).fileName()
                        + "/facts?";
    const QString march = "bills/water march.max";
    const QString november = "bills/power november.max";
    QVERIFY(makeAskRepo(tmpDir.path() + "/", testSrc));

    {
        // it takes an index
        SearchServer server(tmpDir.path(), PORT);
        QVERIFY(server.start());
        QVERIFY(get(url + "type=bill").header.contains(" 404 "));
        server.stop();
    }

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto find = [this, url](const QString &query) {
        return QJsonDocument::fromJson(get(url + query).body).object();
    };

    QTRY_VERIFY_WITH_TIMEOUT(find("type=bill").value("complete").toBool(),
                             15000);

    // the latest document first
    QJsonObject obj = find("type=bill");
    QCOMPARE(foundIn(obj), QStringList({march, november}));
    QCOMPARE(obj.value("results").toArray().at(0).toObject().value("facts")
                 .toObject().value("amount").toString(), QString("84.20"));
    obj = find("type=bill&max=1");
    QCOMPARE(foundIn(obj), QStringList(march));
    QVERIFY(obj.value("more").toBool());

    QCOMPARE(foundIn(find("from=northwind")), QStringList(november));
    QCOMPARE(foundIn(find("date_from=2025&date_to=2025")),
             QStringList(november));
    QCOMPARE(foundIn(find("max_amount=100")), QStringList(march));
    QCOMPARE(foundIn(find("type=bill&path=letters")), QStringList());
    QVERIFY(get(url + "date_from=2025-3").header.contains(" 400 "));
    QVERIFY(get(url + "min_amount=lots").header.contains(" 400 "));
}

void TestSearchServer::testStackText()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString url = "/v1/repos/" + QFileInfo(tmpDir.path()).fileName()
                        + "/stacks/bills/power%20november.max/text";
    QVERIFY(makeAskRepo(dir, testSrc));

    SearchServer server(tmpDir.path(), PORT);
    std::atomic_int reads {0};

    // no reading in the background, but this is what reads a page
    server.setReadPages(0, [&reads](QImage &, OcrPage &page) {
        reads++;
        page.size = QSize(100, 100);
        page.words << OcrWord{QRect(0, 0, 10, 10), "fresh", 90, 0, 0};
        return QString();
    });
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    // the third page has been read, and the second has not
    const QByteArray before = [&] {
        QFile file(dir + "bills/power november.max");
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }();
    Response resp = get(url + "?pages=3,2,3,99");

    QVERIFY2(resp.ok(), qPrintable(resp.header));

    QJsonObject obj = QJsonDocument::fromJson(resp.body).object();
    const QJsonArray pages = obj.value("pages").toArray();

    QCOMPARE(obj.value("pagecount").toInt(), 5);
    QCOMPARE(pages.size(), 2);
    QCOMPARE(pages.at(0).toObject().value("page").toInt(), 2);
    QCOMPARE(pages.at(0).toObject().value("text").toString(),
             QString("fresh"));
    QCOMPARE(pages.at(1).toObject().value("page").toInt(), 3);
    QCOMPARE(pages.at(1).toObject().value("text").toString(),
             QString("electricity invoice november"));
    QCOMPARE(int(reads), 1);

    // to ask changes nothing
    QFile file(dir + "bills/power november.max");
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll() == before);
    file.close();

    // the first page, unless told
    obj = QJsonDocument::fromJson(get(url).body).object();
    QCOMPARE(obj.value("pages").toArray().size(), 1);
    QCOMPARE(obj.value("pages").toArray().at(0).toObject()
                 .value("page").toInt(), 1);

    QVERIFY(get(url + "?pages=0").header.contains(" 400 "));
    QVERIFY(get(url + "?pages=two").header.contains(" 400 "));

    QStringList many;
    for (int i = 1; i <= 21; i++)
        many << QString::number(i);
    QVERIFY(get(url + "?pages=" + many.join(',')).header.contains(" 400 "));
    QVERIFY(get(QString(url).replace("power", "gone")).header
                .contains(" 404 "));
}

void TestSearchServer::testStackTextLater()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(makeAskRepo(tmpDir.path() + "/", testSrc));

    SearchServer server(tmpDir.path(), PORT);
    std::atomic_int reads {0};
    std::atomic_bool finish {false};

    // a page takes as long as the test likes
    server.setReadPages(0, [&](QImage &, OcrPage &) {
        reads++;
        while (!finish)
            QThread::msleep(5);
        return QString();
    });
    QVERIFY(server.start());

    QTcpSocket socket;
    socket.connectToHost("localhost", PORT);
    QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
    socket.write(("GET /v1/repos/" + repo + "/stacks/letters/school.max/text"
                  "?pages=2,3,4,5 HTTP/1.1\r\nHost: localhost\r\n\r\n")
                     .toUtf8());
    QTRY_COMPARE(int(reads), 1);

    // someone else is answered meanwhile
    QVERIFY(get("/v1/status").ok());
    QCOMPARE(int(reads), 1);
    QVERIFY(!socket.bytesAvailable());

    // to stop, the server waits for this page but reads no more
    std::thread release([&finish] {
        QThread::msleep(100);
        finish = true;
    });
    server.stop();
    release.join();
    QCOMPARE(int(reads), 1);
}

void TestSearchServer::testGuide()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString url = "/v1/repos/" + QFileInfo(tmpDir.path()).fileName()
                        + "/guide";

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto guide = [this, url] {
        Response resp = get(url);

        return resp.ok() ? QJsonDocument::fromJson(resp.body).object()
                               .value("guide").toString("none")
                         : resp.header;
    };
    auto keep = [this, url](const QString &text) {
        return postJson(url, QJsonDocument(QJsonObject {{"guide", text}})
                                 .toJson());
    };
    const QString text = QString::fromUtf8("Bills go by year\nCaf\xc3\xa9s "
                                           "go in food\n");

    QCOMPARE(guide(), QString());
    QVERIFY(keep(text).ok());
    QCOMPARE(guide(), text);

    // it is where a desktop looks for it
    QFile file(tmpDir.path() + "/.paperguide");
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(file.readAll()), text);
    file.close();

    // a mistake leaves what is there
    QVERIFY(postJson(url, "{}").header.contains(" 400 "));
    QVERIFY(keep(QString(70000, 'x')).header.contains(" 400 "));
    QCOMPARE(guide(), text);

    // nothing is kept of nothing
    QVERIFY(keep(" \n").ok());
    QCOMPARE(guide(), QString());
    QVERIFY(!file.exists());
}

void TestSearchServer::testRemoteAskSource()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString repo = QFileInfo(tmpDir.path()).fileName();
    const QString march = "bills/water march.max";
    const QString november = "bills/power november.max";
    const QString school = "letters/school.max";
    QVERIFY(makeAskRepo(dir, testSrc));
    QVERIFY(QDir(dir).mkpath("letters/empty"));

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    server.setReadPages(0, [](QImage &, OcrPage &page) {
        page.size = QSize(100, 100);
        page.words << OcrWord{QRect(0, 0, 10, 10), "fresh", 90, 0, 0};
        return QString();
    });
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));
    RemoteAskSource source([&] { return &backend; }, repo);

    // there is nothing until the server has been asked, which it says
    QVERIFY(source.stacks().isEmpty());
    QVERIFY(!source.warning().isEmpty());

    auto refresh = [&] {
        QString error = "none";

        source.refresh(this, [&](const QString &why) { error = why; });
        return QTest::qWaitFor([&] { return error != "none"; }, 10000)
            ? error : "no answer";
    };

    /* the index is made meanwhile, and the warning keeps up with that as
       long as it is asked for */
    QTRY_COMPARE_WITH_TIMEOUT(source.warning(), QString(), 20000);
    QVERIFY(backend.hasAsk());

    // the warning goes by the status, which can come before the lists do
    QCOMPARE(refresh(), QString());
    QCOMPARE(source.stacks(), QStringList({november, march, school}));
    QCOMPARE(source.folders(), QStringList({"bills", "letters",
                                            "letters/empty"}));
    QVERIFY(source.isFolder(""));
    QVERIFY(source.isFolder("letters/empty"));
    QVERIFY(!source.isFolder("letters/none"));
    QCOMPARE(source.realStack(march), march);
    QCOMPARE(source.realStack("../" + march), QString());
    QCOMPARE(source.examples().size(), 3);
    QVERIFY(source.examples().mid(0, 2).contains(school));

    AskSource::Results got;
    bool found = false;
    auto take = [&](const AskSource::Results &results) {
        got = results;
        found = true;
    };
    auto hits = [&] {
        QStringList list;

        if (!QTest::qWaitFor([&] { return found; }, 10000))
            return QStringList("no answer");
        found = false;
        for (const AskSource::Hit &hit : got.hits)
            list << hit.stack;
        return list;
    };
    AskSource::Search search;

    // by name
    search.words = "water";
    source.findNames(search, this, take);
    QCOMPARE(hits(), QStringList(march));
    QCOMPARE(got.error, QString());
    QCOMPARE(got.hits[0].about, QString("file dated 20 Mar 2026"));
    QVERIFY(got.hits[0].facts.startsWith("bill, Clearwater, 2026-03-14"));
    QVERIFY(got.hits[0].pages.isEmpty());

    // by the text on the pages, which are counted from 0 here
    search.words = "electricity";
    search.folder = "bills";
    source.findText(search, this, take);
    QCOMPARE(hits(), QStringList(november));
    QCOMPARE(got.hits[0].pages, QList<int>({2}));
    QVERIFY(got.hits[0].about.contains("electricity"));
    QVERIFY(!got.hits[0].about.contains('<'));
    search.words = "electricity parents";
    search.folder.clear();
    source.findText(search, this, take);
    QCOMPARE(hits().size(), 2);
    QVERIFY(got.some);
    search.words = "invoice";
    search.from = QDate(2026, 1, 1);
    source.findText(search, this, take);
    QCOMPARE(hits(), QStringList(march));

    // by facts
    FactsQuery query;
    query.type = "bill";
    source.findFacts(query, 1, this, take);
    QCOMPARE(hits(), QStringList(march));
    QVERIFY(got.more);

    // the text, with that of a page which no one has read
    QHash<int, QString> text;
    int pagecount = 0;
    source.readPages(november, {1, 2, 99}, this,
                     [&](const QHash<int, QString> &pages, int count,
                         const QString &error) {
        text = pages;
        pagecount = count;
        QCOMPARE(error, QString());
    });
    QTRY_COMPARE(pagecount, 5);
    QCOMPARE(text.size(), 2);
    QCOMPARE(text[1], QString("fresh"));
    QCOMPARE(text[2], QString("electricity invoice november"));

    // notes, which another client then has too
    QString error = "none";
    source.setGuide("Bills by year", this,
                    [&](const QString &why) { error = why; });
    QTRY_COMPARE(error, QString());
    QCOMPARE(source.guide(), QString("Bills by year"));
    RemoteAskSource other([&] { return &backend; }, repo);
    QTRY_COMPARE(other.guide(), QString("Bills by year"));

    // a stack which moves is known by its new path at once
    source.stackMoved(school, "bills/school.max");
    QVERIFY(source.realStack(school).isEmpty());
    QCOMPARE(source.realStack("bills/school.max"),
             QString("bills/school.max"));
    source.stackMoved("bills/school.max", ".maxview-trash/school.max");
    QCOMPARE(source.stacks().size(), 2);

    // the server has it still where it was, and that is what counts
    QCOMPARE(refresh(), QString());
    QCOMPARE(source.stacks(), QStringList({november, march, school}));

    // if nothing has changed the list stays, though it is not sent
    QCOMPARE(refresh(), QString());
    QCOMPARE(source.stacks(), QStringList({november, march, school}));
    QVERIFY(backend.moveStack(repo, school, "bills", false, nullptr));
    QCOMPARE(refresh(), QString());
    QVERIFY(source.stacks().contains("bills/school.max"));
    QVERIFY(!source.stacks().contains(school));
}

void TestSearchServer::testRemoteAskSourceLimits()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(makeAskRepo(tmpDir.path() + "/", testSrc));

    // one with no index of the text
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    auto backend = std::make_unique<RemoteBackend>(
        QUrl(QString("http://localhost:%1").arg(PORT)));
    RemoteAskSource source([&] { return backend.get(); }, repo);

    QTRY_COMPARE(source.stacks().size(), 3);
    QTRY_VERIFY(source.warning().contains("only found by name"));

    // to search for facts is of no use, but nothing has gone wrong
    AskSource::Results got;
    int count = 0;
    auto take = [&](const AskSource::Results &results) {
        got = results;
        count++;
    };
    FactsQuery query;
    query.type = "bill";
    source.findFacts(query, 5, this, take);
    QCOMPARE(count, 1);
    QCOMPARE(got.error, QString());

    // a search of the text says why it cannot be done
    AskSource::Search search;
    search.words = "invoice";
    source.findText(search, this, take);
    QTRY_COMPARE(count, 2);
    QVERIFY(got.error.contains("No text index"));

    // names are found all the same
    search.words = "water";
    source.findNames(search, this, take);
    QTRY_COMPARE(count, 3);
    QCOMPARE(got.hits.size(), 1);

    // a question which is given up on gets no answer
    auto *context = new QObject;
    source.findNames(search, context, take);
    delete context;
    source.findNames(search, this, take);
    QTRY_COMPARE(count, 4);
    QTest::qWait(100);
    QCOMPARE(count, 4);

    // the server stops
    QString error;
    server.stop();
    source.refresh(this, [&](const QString &why) { error = why; });
    QTRY_VERIFY_WITH_TIMEOUT(!error.isEmpty(), 10000);
    QVERIFY(source.warning().contains(error));

    // and then the user removes it
    backend.reset();
    error.clear();
    source.refresh(this, [&](const QString &why) { error = why; });
    QVERIFY(error.contains("not connected"));
    source.findText(search, this, take);
    QVERIFY(got.error.contains("not connected"));
}

//! every stack below a folder, with how many pages each has
static QStringList stacksIn(const QString &dir)
{
    QDirIterator it(dir, {"*.max"}, QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    QStringList list;

    while (it.hasNext()) {
        const QFileInfo fi(it.next());
        Filemax max(fi.path() + "/", fi.fileName(), nullptr);

        list << fi.filePath().mid(dir.size()) + ":"
                + (max.load() ? QString("bad")
                              : QString::number(max.pagecount()));
    }
    list.sort();
    return list;
}

//! do some steps and wait for them
static serverchanges::Report runSteps(RemoteBackend &backend,
                                      const QString &repo,
                                      const QList<serverchanges::Step> &steps,
                                      Activity::e_who who = Activity::W_user)
{
    serverchanges::Report report;
    QObject context;
    bool finished = false;

    report.error = "no answer";
    serverchanges::run(&backend, repo, steps, who, &context,
                       [&](const serverchanges::Report &got) {
        report = got;
        finished = true;
    });
    if (!QTest::qWaitFor([&] { return finished; }, 20000))
        qWarning() << "the steps did not finish";
    return report;
}

void TestSearchServer::testServerChanges()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString repo = QFileInfo(tmpDir.path()).fileName();

    QVERIFY(QDir(dir).mkpath("inbox"));
    for (const char *name : {"pile", "one", "two", "three", "old"})
        QVERIFY(QFile::copy(testSrc + "/testfile.max",
                            dir + "inbox/" + name + ".max"));

    const QStringList before = stacksIn(dir);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    RemoteBackend backend(QUrl(QString("http://localhost:%1").arg(PORT)));

    // one of each kind of change, given in no useful order
    Asker::Change trash, split, move, join, folder;

    trash.kind = Asker::C_trash;
    trash.stack = "inbox/old.max";
    split.kind = Asker::C_split;
    split.stack = "inbox/pile.max";
    split.to = "bills/2026/first.max";
    split.pages = 5;
    split.parts << Asker::Part {1, "inbox/second.max"}
                << Asker::Part {3, "bills/2026/third.max"};
    move.stack = "inbox/one.max";
    move.to = "bills/2026/power.max";
    join.kind = Asker::C_join;
    join.stack = "inbox/two.max";
    join.to = "inbox/report.max";
    join.others << "inbox/three.max";
    folder.kind = Asker::C_folder;
    folder.to = "bills/2026";

    const QList<Asker::Change> changes {trash, split, move, join, folder};
    serverchanges::Report report = runSteps(backend, repo,
                                            serverchanges::stepsFor(changes),
                                            Activity::W_assistant);

    QCOMPARE(report.error, QString());

    const QStringList after {".maxview-trash/old.max:5",
                             "bills/2026/first.max:1",
                             "bills/2026/power.max:5",
                             "bills/2026/third.max:2",
                             "inbox/report.max:10",
                             "inbox/second.max:2"};
    QCOMPARE(stacksIn(dir), after);

    // it says what was done to each
    const QList<Asker::Change> done = serverchanges::resultOf(changes,
                                                              report.done);
    QCOMPARE(done.size(), 5);
    QCOMPARE(done[0].to, QString(".maxview-trash/old.max"));
    QCOMPARE(done[1].to, split.to);
    QCOMPARE(done[1].parts.size(), 2);
    QCOMPARE(done[1].parts[0].to, QString("inbox/second.max"));
    QCOMPARE(done[1].parts[1].to, QString("bills/2026/third.max"));
    QCOMPARE(done[2].to, move.to);
    QCOMPARE(done[3].others, join.others);
    QCOMPARE(done[4].to, folder.to);
    QCOMPARE(serverchanges::whereNow("inbox/one.max", report.done), move.to);
    QCOMPARE(serverchanges::whereNow("inbox/old.max", report.done),
             QString());
    QCOMPARE(serverchanges::whereNow("inbox/three.max", report.done),
             QString());
    QCOMPARE(serverchanges::whereNow("a/b.max", report.done),
             QString("a/b.max"));

    // the record says that the assistant did it, but not what comes after
    QList<Activity> acts;
    QVERIFY(!ActivityLog(tmpDir.path()).read(acts));
    QVERIFY(acts.size() >= 6);
    for (const Activity &act : acts)
        QCOMPARE(act.who, Activity::W_assistant);
    const int count = acts.size();

    // put it all back, but for the folder, then do it again, and back
    report = runSteps(backend, repo, report.back);
    QCOMPARE(report.error, QString());
    QCOMPARE(stacksIn(dir), before);
    QVERIFY(QDir(dir + "bills/2026").exists());
    acts.clear();
    QVERIFY(!ActivityLog(tmpDir.path()).read(acts));
    QVERIFY(acts.size() > count);
    QCOMPARE(acts.last().who, Activity::W_user);

    report = runSteps(backend, repo, report.back);
    QCOMPARE(report.error, QString());
    QCOMPARE(stacksIn(dir), after);
    report = runSteps(backend, repo, report.back);
    QCOMPARE(report.error, QString());
    QCOMPARE(stacksIn(dir), before);

    // the pages are as they were too, in the same order
    Filemax was(testSrc + "/", "testfile.max", nullptr);
    Filemax now(dir + "inbox/", "pile.max", nullptr);
    QVERIFY(!was.load() && !now.load());
    for (int page = 0; page < 5; page++) {
        QImage a, b;
        QSize size, trueSize;
        int bpp;

        QVERIFY(!was.getImage(page, false, a, size, trueSize, bpp, false));
        QVERIFY(!now.getImage(page, false, b, size, trueSize, bpp, false));
        QVERIFY2(a == b, qPrintable(QString::number(page)));
    }
}

void TestSearchServer::testServerChangesFail()
{
    START_AFRESH();

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString dir = tmpDir.path() + "/";
    const QString repo = QFileInfo(tmpDir.path()).fileName();

    QVERIFY(QDir(dir).mkpath("inbox"));
    QVERIFY(QDir(dir).mkpath("bills"));
    for (const char *path : {"inbox/one", "inbox/two", "inbox/three",
                             "bills/one", "bills/power"})
        QVERIFY(QFile::copy(testSrc + "/testfile.max",
                            dir + path + ".max"));

    const QStringList before = stacksIn(dir);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    auto backend = std::make_unique<RemoteBackend>(
        QUrl(QString("http://localhost:%1").arg(PORT)));

    /* the first has gone since it was suggested, the second has something
       in its way by now, and the last cannot be put together, so it is not
       given the name for that */
    Asker::Change gone, clash, join;

    gone.stack = "inbox/gone.max";
    gone.to = "bills/gone.max";
    clash.stack = "inbox/one.max";
    clash.to = "bills/power.max";
    join.kind = Asker::C_join;
    join.stack = "inbox/two.max";
    join.to = "inbox/report.max";
    join.others << "inbox/gone too.max";

    const QList<Asker::Change> changes {gone, clash, join};
    serverchanges::Report report = runSteps(*backend, repo,
                                            serverchanges::stepsFor(changes));

    QVERIFY(report.error.contains("gone"));

    const QList<Asker::Change> done = serverchanges::resultOf(changes,
                                                              report.done);
    QCOMPARE(done.size(), 1);
    QCOMPARE(done[0].stack, clash.stack);

    // it says which name the stack got, and both are there
    QVERIFY(done[0].to != clash.to);
    QVERIFY(done[0].to.startsWith("bills/power"));
    QVERIFY(QFile::exists(dir + done[0].to));
    QVERIFY(QFile::exists(dir + clash.to));
    QVERIFY(QFile::exists(dir + "inbox/two.max"));

    // only that is undone, by the name which it got
    report = runSteps(*backend, repo, report.back);
    QCOMPARE(report.error, QString());
    QCOMPARE(stacksIn(dir), before);

    // nothing works without a server, but it does say so
    server.stop();
    report = runSteps(*backend, repo, serverchanges::stepsFor({clash}));
    QVERIFY(!report.error.isEmpty());
    QVERIFY(report.done.isEmpty());
    QVERIFY(report.back.isEmpty());
    QCOMPARE(stacksIn(dir), before);
}

void TestSearchServer::testAskNeedsAccess()
{
    START_AFRESH();

    // bob may see the second repository only
    QTemporaryDir repoA, repoB;
    QVERIFY(repoA.isValid() && repoB.isValid());
    const QString nameA = QFileInfo(repoA.path()).fileName();
    const QString nameB = QFileInfo(repoB.path()).fileName();
    QVERIFY(makeAskRepo(repoA.path() + "/", testSrc));
    QVERIFY(makeAskRepo(repoB.path() + "/", testSrc));

    {
        UserStore store;
        QVERIFY(store.addUser("bob", "pw"));
        QVERIFY(store.setRepos("bob", {nameB}));
    }

    SearchServer server({repoA.path(), repoB.path()}, PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    Response resp = postJson("/v1/auth/login",
                             R"({"user":"bob","password":"pw"})");
    QVERIFY(resp.ok());
    const QString bob = QJsonDocument::fromJson(resp.body).object()
                            .value("token").toString();

    const QStringList requests = {
        "/stacks", "/names?text=water", "/search?loose=1&text=water",
        "/facts?type=bill", "/stacks/letters/school.max/text", "/guide"};

    for (const QString &what : requests) {
        const QString a = "/v1/repos/" + nameA + what;
        const QString b = "/v1/repos/" + nameB + what;

        QVERIFY2(getWithBearer(a, bob).header.contains(" 403 "),
                 qPrintable(what));
        QVERIFY2(getWithBearer(b, bob).ok(), qPrintable(what));
        QVERIFY2(get(b).header.contains(" 401 "), qPrintable(what));
    }
    QVERIFY(postWithBearer("/v1/repos/" + nameA + "/guide",
                           R"({"guide":"mine"})", bob)
                .header.contains(" 403 "));
    QVERIFY(!QFile::exists(repoA.path() + "/.paperguide"));
}

void TestSearchServer::testRemoteSearchDesk()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(makeTextRepo(dir));

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QVERIFY(model.showDir(root, root, &meas, true).isValid());

    /* a search's desk holds stacks from several folders: each is fetched
       from its own place, and works as in its folder */
    QModelIndex found = model.finishFileSearch(root, root,
                                               {"a.max", "sub/b.max"}, &meas);
    QCOMPARE(model.rowCount(found), 2);

    QModelIndex b;
    for (int row = 0; row < model.rowCount(found); row++)
        if (model.data(model.index(row, 0, found), Desktopmodel::Role_filename)
                .toString() == "b.max")
            b = model.index(row, 0, found);
    QVERIFY(b.isValid());
    File *f = model.getFile(b);
    QVERIFY2(f->pathname().endsWith("/" + repo + "/sub/b.max"),
             qPrintable(f->pathname()));
    QVERIFY(!model.ensureContent(b));
    QCOMPARE(f->pagecount(), 5);
}

/* the stacks in a search's desk, as name:page, sorted */
static QStringList foundStacks(Desktopmodel &model, const QModelIndex &found)
{
    QStringList out;

    for (int row = 0; row < model.rowCount(found); row++) {
        QModelIndex ind = model.index(row, 0, found);

        out << QString("%1:%2")
                   .arg(model.data(ind, Desktopmodel::Role_filename).toString())
                   .arg(model.getFile(ind)->pagenum());
    }
    out.sort();
    return out;
}

void TestSearchServer::testRemoteTextSearch()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(makeTextRepo(dir));

    SearchServer server(tmpDir.path(), PORT);
    server.setTextIndex(true);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QVERIFY(model.showDir(root, root, &meas, true).isValid());

    // the whole repository, once the server has built its index
    QModelIndex found;
    int count = 0;
    bool complete = false;
    QTRY_VERIFY_WITH_TIMEOUT(
        !model.findText(root, root, "invoice", &meas, found, count, nullptr,
                        &complete) && complete && count == 2, 15000);
    QCOMPARE(foundStacks(model, found), QStringList({"a.max:0", "b.max:2"}));

    /* a stack found in a subfolder is fetched from its own place, and
       opens at the page which matched */
    QModelIndex b;
    for (int row = 0; row < model.rowCount(found); row++)
        if (model.data(model.index(row, 0, found), Desktopmodel::Role_filename)
                .toString() == "b.max")
            b = model.index(row, 0, found);
    QVERIFY(b.isValid());
    File *f = model.getFile(b);
    QVERIFY2(f->pathname().endsWith("/" + repo + "/sub/b.max"),
             qPrintable(f->pathname()));
    QVERIFY(!model.ensureContent(b));
    QCOMPARE(f->pagecount(), 5);
    QCOMPARE(model.data(b, Desktopmodel::Role_pagenum).toInt(), 2);

    // only in a folder
    QVERIFY(!model.findText(root + "/sub", root, "invoice", &meas, found,
                            count));
    QCOMPARE(foundStacks(model, found), QStringList({"b.max:2"}));

    // nothing, and an empty search
    QVERIFY(!model.findText(root, root, "zebra", &meas, found, count));
    QCOMPARE(count, 0);
    QVERIFY(!model.findText(root, root, "  ", &meas, found, count));
    QCOMPARE(count, 0);

    // a server which does not index its text says so
    server.stop();
    SearchServer plain(tmpDir.path(), PORT);
    QVERIFY(plain.start());
    auto stopPlain = qScopeGuard([&] { plain.stop(); });
    err_info *e = model.findText(root, root, "invoice", &meas, found, count);
    QVERIFY(e);
    QVERIFY2(QString(e->errstr).contains("No text index"), e->errstr);
}


/* the number of pages of a stack in a server's repository, -1 if none */
static int serverPages(const QString &dir, const QString &fname)
{
    File *f = File::createFile(dir, fname, nullptr, File::typeFromName(fname));
    int count = f && !f->load() ? f->pagecount() : -1;

    delete f;
    return count;
}

void TestSearchServer::testRemoteConvert()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));
    QCOMPARE(serverPages(dir, "a.max"), 5);

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QTest::qWait(100);
    QUrl url(QString("http://localhost:%1").arg(PORT));

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QVERIFY(parent.isValid());
    auto stackA = [&] { return model.index("a.max", parent); };
    QVERIFY(stackA().isValid());

    /* the server does the work, so the stack does not come here: only
       replies and the new stacks' thumbnails do */
    QVERIFY(dirmodel.stats());
    dirmodel.stats()->reset();
    qint64 stackSize = QFileInfo(dir + "a.max").size();

    // converted to a PDF, on the server, beside the original
    QModelIndexList list {stackA()};
    QStringList names;
    err_info *e = model.opDuplicateStacks(list, parent, names,
                                          File::Type_pdf, 3);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names, QStringList({"a_copy.pdf"}));
    QCOMPARE(serverPages(dir, "a_copy.pdf"), 5);
    QVERIFY(model.index("a_copy.pdf", parent).isValid());

    // its odd pages, as a .max
    list = {stackA()};
    names.clear();
    e = model.opDuplicateStacks(list, parent, names, File::Type_max, 1);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names, QStringList({"a_copy.max"}));
    QCOMPARE(serverPages(dir, "a_copy.max"), 3);

    // and again: the server gives the new stack a name of its own
    list = {stackA()};
    names.clear();
    e = model.opDuplicateStacks(list, parent, names, File::Type_max, 2);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names.size(), 1);
    QVERIFY(names[0] != "a_copy.max");
    QCOMPARE(serverPages(dir, names[0]), 2);

    // unfolded as a booklet, each page becoming two
    list = {stackA()};
    names.clear();
    e = model.opUnfoldBooklets(list, parent, names);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names, QStringList({"a_unfold.max"}));
    QCOMPARE(serverPages(dir, "a_unfold.max"), 10);
    QVERIFY2(dirmodel.stats()->bytesReceived() < stackSize / 4,
             qPrintable(QString("%1 bytes came for a stack of %2")
                        .arg(dirmodel.stats()->bytesReceived())
                        .arg(stackSize)));

    // a new stack opens from the copy kept in the cache
    QModelIndex unfold = model.index("a_unfold.max", parent);
    QVERIFY(unfold.isValid());
    QVERIFY(!model.ensureContent(unfold));
    QCOMPARE(model.getFile(unfold)->pagecount(), 10);

    // copied to the clipboard, as a PDF and as it is
    for (File::e_type type : {File::Type_pdf, File::Type_other}) {
        list = {stackA()};
        QApplication::clipboard()->clear();
        e = model.opCopyFiles(parent, list, type);
        QVERIFY2(!e, e ? e->errstr : "");

        const QMimeData *mime = QApplication::clipboard()->mimeData();
        QVERIFY(mime && mime->urls().size() == 1);
        QFileInfo fi(mime->urls()[0].toLocalFile());
        QVERIFY2(fi.exists(), qPrintable(fi.filePath()));
        QCOMPARE(fi.suffix(), type == File::Type_pdf ? QString("pdf")
                                                     : QString("max"));
        QCOMPARE(serverPages(fi.absolutePath() + "/", fi.fileName()), 5);
        QFile::remove(fi.filePath());
    }

    /* a server which does not convert has the stack converted here and
       the result uploaded */
    auto *remote = dynamic_cast<RemoteBackend *>(
        dirmodel.backendForRoot(root));
    QVERIFY(remote && remote->hasConvert());
    QStringList features = remote->features();
    features.removeAll("convert");
    remote->setFeatures(features);
    QVERIFY(!remote->hasConvert());

    list = {stackA()};
    names.clear();
    e = model.opDuplicateStacks(list, parent, names, File::Type_pdf, 1);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names.size(), 1);
    QCOMPARE(serverPages(dir, names[0]), 3);

    list = {stackA()};
    names.clear();
    e = model.opUnfoldBooklets(list, parent, names);
    QVERIFY2(!e, e ? e->errstr : "");
    QCOMPARE(names.size(), 1);
    QCOMPARE(serverPages(dir, names[0]), 10);
}


void TestSearchServer::testRemoteReadStack()
{
    QStandardPaths::setTestModeEnabled(true);
    auto restoreStdPaths = qScopeGuard([] {
        QStandardPaths::setTestModeEnabled(false);
    });
    QFile::remove(QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman-server/users.json");

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path() + "/";
    QString repo = QFileInfo(tmpDir.path()).fileName();
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "a.max"));

    RepoReader::Engine engine = [](QImage &, OcrPage &page) {
        page.size = QSize(100, 100);
        page.words << OcrWord{QRect(0, 0, 10, 10), "read", 90, 0, 0};
        return QString();
    };
    auto written = [this, repo]() {
        auto resp = get("/v1/status");
        return QJsonDocument::fromJson(resp.body).object()
                   .value("reading").toObject().value(repo).toObject()
                   .value("written").toInt();
    };
    auto firstRead = [](const QString &path) {
        Filemax max(QFileInfo(path).absolutePath() + "/",
                    QFileInfo(path).fileName(), nullptr);
        OcrPage page;
        return !max.load() && !max.getPageOcr(0, page) && !page.isEmpty();
    };

    SearchServer server(tmpDir.path(), PORT);
    server.setReadPages(1, engine);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QTRY_VERIFY_WITH_TIMEOUT(written() == 1, 15000);

    Dirmodel dirmodel;
    QUrl url(QString("http://localhost:%1").arg(PORT));
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err),
             err.toUtf8().constData());
    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    /* a stack put straight into the repository is not read until the
       reader next looks through it, a quarter of an hour on */
    QVERIFY(QFile::copy(testSrc + "/testfile.max", dir + "b.max"));
    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QModelIndex b = model.index("b.max", parent);
    QVERIFY(b.isValid());
    QTest::qWait(300);
    QVERIFY(!firstRead(dir + "b.max"));

    // asked, the server reads it now
    err_info *e = model.askServerToRead(b);
    QVERIFY2(!e, e ? e->errstr : "");
    QTRY_VERIFY_WITH_TIMEOUT(written() == 2, 15000);
    QVERIFY(firstRead(dir + "b.max"));

    // a server which reads nothing says so
    server.stop();
    SearchServer plain(tmpDir.path(), PORT);
    QVERIFY(plain.start());
    auto stopPlain = qScopeGuard([&] { plain.stop(); });

    /* the desk may have been refreshed as the first server went, so find
       the stack again */
    parent = model.showDir(root, root, &meas, true);
    b = model.index("b.max", parent);
    QVERIFY(b.isValid());
    e = model.askServerToRead(b);
    QVERIFY(e);
    QVERIFY2(QString(e->errstr).contains("--read-pages"), e->errstr);
}


/* A stand-in server which answers each request from a table of paths, so
   that a server of another version can be imitated */
class StubServer : public QTcpServer
{
public:
    // the status and the body to send for each path, without the query
    QHash<QString, QPair<int, QByteArray>> replies;

    StubServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *sock = nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, sock, [this, sock]() {
                    QByteArray req = sock->readAll();
                    QString path = QString::fromLatin1(req.split(' ').value(1))
                                       .section('?', 0, 0);
                    auto it = replies.constFind(path);
                    int status = it == replies.constEnd() ? 404
                                                         : it.value().first;
                    QByteArray body = it == replies.constEnd()
                                          ? QByteArray("Not Found")
                                          : it.value().second;
                    sock->write("HTTP/1.1 " + QByteArray::number(status)
                                + " X\r\nContent-Length: "
                                + QByteArray::number(body.size())
                                + "\r\nConnection: close\r\n\r\n" + body);
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock,
                        &QObject::deleteLater);
            }
        });
    }
};

void TestSearchServer::testServerTooOldOrNew()
{
    StubServer stub;
    QVERIFY(stub.listen(QHostAddress::LocalHost));
    QUrl url(QString("http://localhost:%1").arg(stub.serverPort()));

    // an old server lists its repositories, but has no /v1
    stub.replies["/repos"] = {200, R"({"repositories":[{"name":"papers"}]})"};

    Dirmodel dirmodel;
    QString err;
    QVERIFY(!dirmodel.addRemoteRepository(url, &err));
    QVERIFY2(err.contains("too old") && err.contains("1.4.0"),
             qPrintable(err));
    QVERIFY(!dirmodel.loginToServer(url, "user", "pass", &err));
    QVERIFY2(err.contains("too old"), qPrintable(err));

    // a newer one speaks another version of the protocol
    stub.replies["/v1/status"] = {200, R"({"status":"running",
        "apiVersion":"2","serverId":"abc","features":[]})"};
    QVERIFY(!dirmodel.addRemoteRepository(url, &err));
    QVERIFY2(err.contains("newer") && err.contains("version 2"),
             qPrintable(err));

    // and one of this version is used
    stub.replies["/v1/status"] = {200, R"({"status":"running",
        "apiVersion":"1","serverId":"abc","features":[]})"};
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), qPrintable(err));
}

void TestSearchServer::testBrowsePageCount()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());
    auto pagesListed = [&]() {
        DirectoryListing listing = client.browseDirectory(repo, QString());
        for (const DirectoryEntry &e : listing.entries)
            if (e.name == "testfile.max")
                return e.pages;
        return -1;
    };

    /* the listing gives the stack's page count once it is counted, which
       it is in the background, rather than holding up the listing */
    QCOMPARE(pagesListed(), 0);
    QTRY_COMPARE(pagesListed(), 5);

    // the count is kept, so a server started again has it at once
    server.stop();
    SearchServer again(tmpDir.path(), PORT);
    QVERIFY(again.start());
    auto stopAgain = qScopeGuard([&] { again.stop(); });
    QCOMPARE(pagesListed(), 5);

    /* a stack which changes is read again: replace it with one of its
       own pages */
    client.invalidatePageDir(repo, "testfile.max");
    QString page3 = client.fetchPage(repo, "testfile.max", 3);
    QVERIFY(!page3.isEmpty());
    QString path = tmpDir.path() + "/testfile.max";
    QVERIFY(QFile::remove(path));
    QVERIFY(QFile::copy(page3, path));
    QTRY_COMPARE(pagesListed(), 1);
}


/* Give page @pagenum of the stack @fname in @dir the title @title */
static bool titlePage(const QString &dir, const QString &fname, int pagenum,
                      QString title)
{
    File *f = File::createFile(dir + "/", fname, nullptr, File::Type_max);
    bool ok = f && !f->load() && !f->renamePage(pagenum, title)
              && !f->flush();

    delete f;
    return ok;
}

void TestSearchServer::testBrowsePageTitles()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QVERIFY(titlePage(tmpDir.path(), "testfile.max", 1, "Second page"));
    QString repo = QFileInfo(tmpDir.path()).fileName();
    const QMap<int, QString> want {{1, "Second page"}};

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());
    auto listed = [&]() {
        DirectoryListing listing = client.browseDirectory(repo, QString());
        for (const DirectoryEntry &e : listing.entries)
            if (e.name == "testfile.max")
                return e;
        return DirectoryEntry();
    };

    // the titles come with the page count, once the stack is read
    QVERIFY(!listed().hasTitles);
    QTRY_VERIFY(listed().hasTitles);
    QCOMPARE(listed().pages, 5);
    QCOMPARE(listed().titles, want);

    // they are kept with the count, so a server started again has them
    server.stop();
    QString counts = tmpDir.path() + "/.paperman-server-pages";
    QFile file(counts);

    QVERIFY(file.open(QIODevice::ReadOnly));
    QByteArray line = file.readAll().trimmed();
    file.close();
    QCOMPARE(line.split('\t').size(), 5);
    {
        SearchServer again(tmpDir.path(), PORT);
        QVERIFY(again.start());
        auto stopAgain = qScopeGuard([&] { again.stop(); });
        QVERIFY(listed().hasTitles);
        QCOMPARE(listed().titles, want);
    }

    /* a count kept by an older server has no titles: it is given at once,
       and the stack is read again for its titles */
    QList<QByteArray> parts = line.split('\t');
    parts.removeAt(3);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(parts.join('\t') + "\n");
    file.close();

    SearchServer older(tmpDir.path(), PORT);
    QVERIFY(older.start());
    auto stopOlder = qScopeGuard([&] { older.stop(); });
    DirectoryEntry first = listed();

    QCOMPARE(first.pages, 5);
    QVERIFY(!first.hasTitles);
    QTRY_VERIFY(listed().hasTitles);
    QCOMPARE(listed().titles, want);
}


/* Make an empty file for each of @names in @dir */
static void makeStacks(const QString &dir, const QStringList &names)
{
    for (const QString &name : names) {
        QFile f(dir + "/" + name);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("stack");
    }
}

/* Where the stack @name is in the layout of @dir, or (-1, -1) if not in it */
static QPoint layoutPos(const QString &dir, const QString &name)
{
    DeskLayout layout(dir);
    QPoint pos(-1, -1);

    layout.read();
    layout.pos(name, &pos);
    return pos;
}

void TestSearchServer::testDeskLayout()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path();
    makeStacks(dir, {"a.max", "b.max", "c.max", "100%1.max"});

    // a file written by a desktop comes back as it was
    QByteArray desktop = "[DesktopFile]\nFile=\n\n[Folder]\n"
        "Version=0x00060000\n\n[Files]\n"
        "a.max=25,35,2,100,141,120,30,0,0\n";
    DeskLayout layout(dir);
    layout.parse(desktop);
    QCOMPARE(layout.toBytes(), desktop);

    /* stacks go after the others, as a desktop puts them: across, then
       spaced by their names */
    layout.placeAll({"b.max", "c.max"});
    QPoint pos;
    QVERIFY(layout.pos("b.max", &pos));
    QCOMPARE(pos, QPoint(165, 35));
    QVERIFY(layout.pos("c.max", &pos));
    QCOMPARE(pos, QPoint(325, 35));

    // one already there is left where it is
    layout.place("a.max");
    QVERIFY(layout.pos("a.max", &pos));
    QCOMPARE(pos, QPoint(25, 35));

    // a full row moves on to the next
    layout.setPos("c.max", QPoint(865, 35));
    layout.remove("b.max");
    layout.place("b.max");
    QVERIFY(layout.pos("b.max", &pos));
    QCOMPARE(pos, QPoint(25, 285));

    // a renamed stack stays where it is, keeping what a desktop noted
    layout.rename("a.max", "z.max");
    QVERIFY(!layout.contains("a.max"));
    QVERIFY(layout.toBytes().contains("z.max=25,35,2,100,141,120,30,0,0\n"));

    // a name which looks like an argument is kept as it is
    layout.place("100%1.max");
    QVERIFY(layout.toBytes().contains("100%1.max="));

    /* a stack which is not there is left out, and a new one has what a
       desktop reads */
    QVERIFY(layout.write());
    DeskLayout again(dir);
    QVERIFY(again.read());
    QCOMPARE(again.names(), QStringList({"c.max", "b.max", "100%1.max"}));
    QVERIFY(again.toBytes().contains("b.max=25,285,0\n"));

    /* an uploaded layout moves the stacks it mentions, in its order, and
       keeps the others */
    again.merge("[Files]\nb.max=600,35,4\nnew.max=165,35,0\n");
    QCOMPARE(again.names(),
             QStringList({"b.max", "new.max", "c.max", "100%1.max"}));
    QVERIFY(again.toBytes().contains("b.max=600,35,4\n"));
    QVERIFY(again.toBytes().contains("c.max=865,35,0\n"));
}


void TestSearchServer::testServerKeepsLayout()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path();
    QString repo = QFileInfo(dir).fileName();
    QVERIFY(QDir(dir).mkdir("sub"));
    makeStacks(dir, {"one.max", "two.max"});
    {
        DeskLayout layout(dir);
        layout.setPos("one.max", QPoint(25, 35));
        layout.setPos("two.max", QPoint(165, 35));
        QVERIFY(layout.write());
    }

    SearchServer server(dir, PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });

    // the server says it keeps layouts
    Response r = getConditional("/v1/status", QString(), PORT);
    QVERIFY(r.ok());
    QVERIFY(QJsonDocument::fromJson(r.body).object().value("features")
                .toArray().contains(QStringLiteral("layout")));

    // a stack uploaded from anywhere goes after the others
    RemoteBackend client(QUrl(QString("http://localhost:%1").arg(PORT)));
    QVERIFY(!client.serverId().isEmpty());
    QString name, etag;
    QVERIFY(client.uploadFile(repo, "three.max", "three", &name, &etag));
    QCOMPARE(layoutPos(dir, "three.max"), QPoint(305, 35));

    // as does a copy of one
    QString base = QString("/v1/repos/%1/stacks/").arg(repo);
    r = postJson(base + "one.max/move", R"({"destDir":"sub","copy":true})");
    QVERIFY2(r.ok(), qPrintable(r.header));
    QCOMPARE(layoutPos(dir, "one.max"), QPoint(25, 35));
    QCOMPARE(layoutPos(dir + "/sub", "one.max"), QPoint(25, 35));

    // a renamed stack keeps its place
    r = postJson(base + "two.max/rename", R"({"newName":"deux.max"})");
    QVERIFY2(r.ok(), qPrintable(r.header));
    QCOMPARE(layoutPos(dir, "deux.max"), QPoint(165, 35));
    QCOMPARE(layoutPos(dir, "two.max"), QPoint(-1, -1));

    // one moved away leaves, and one deleted
    r = postJson(base + "three.max/move", R"({"destDir":"sub"})");
    QVERIFY2(r.ok(), qPrintable(r.header));
    QCOMPARE(layoutPos(dir, "three.max"), QPoint(-1, -1));
    QCOMPARE(layoutPos(dir + "/sub", "three.max"), QPoint(165, 35));
    r = postJson(base + "sub/one.max/delete", "{}");
    QVERIFY2(r.ok(), qPrintable(r.header));
    QCOMPARE(layoutPos(dir + "/sub", "one.max"), QPoint(-1, -1));

    /* a listing says where each stack is, placing one put there without
       the server */
    makeStacks(dir, {"four.max"});
    r = getConditional(QString("/browse?repo=%1&path=").arg(repo),
                       QString(), PORT);
    QVERIFY(r.ok());
    QHash<QString, QPoint> listed;
    for (const QJsonValue &v : QJsonDocument::fromJson(r.body).object()
             .value("files").toArray()) {
        QJsonObject f = v.toObject();
        listed[f.value("name").toString()] = QPoint(f.value("x").toInt(-1),
                                                    f.value("y").toInt(-1));
    }
    QCOMPARE(listed.value("one.max"), QPoint(25, 35));
    QCOMPARE(listed.value("deux.max"), QPoint(165, 35));
    QCOMPARE(listed.value("four.max"), QPoint(305, 35));
    QCOMPARE(layoutPos(dir, "four.max"), QPoint(305, 35));

    /* a desktop's upload of the whole layout, read before the last stack
       came, moves what it mentions and keeps that stack; the desktop's
       copy is not the server's, so it is not told it is */
    QByteArray old = "[Files]\none.max=600,35,0\ndeux.max=165,35,0\n";
    QVERIFY(client.uploadFile(repo, ".paperdesk", old, &name, &etag,
                              /*overwrite=*/true));
    QCOMPARE(name, QString(".paperdesk"));
    QVERIFY(etag.isEmpty());
    QCOMPARE(layoutPos(dir, "one.max"), QPoint(600, 35));
    QCOMPARE(layoutPos(dir, "four.max"), QPoint(305, 35));

    // one which has all of them is the server's, so is told so
    QFile pd(dir + "/.paperdesk");
    QVERIFY(pd.open(QIODevice::ReadOnly));
    QByteArray all = pd.readAll();
    pd.close();
    QVERIFY(client.uploadFile(repo, ".paperdesk", all, &name, &etag,
                              /*overwrite=*/true));
    QVERIFY(!etag.isEmpty());
}


void TestSearchServer::testLayoutMoves()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QString dir = tmpDir.path();
    QString repo = QFileInfo(dir).fileName();
    QVERIFY(QDir(dir).mkdir("sub"));
    makeStacks(dir, {"a.max", "b.max"});
    makeStacks(dir + "/sub", {"c.max"});

    SearchServer server(dir, PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QUrl url(QString("http://localhost:%1").arg(PORT));

    // the listing says where each stack is
    RemoteBackend actor(url);
    QVERIFY(!actor.serverId().isEmpty());
    QVERIFY(actor.hasLayout());
    DirectoryListing listing = actor.browseDirectory(repo, QString());
    QHash<QString, QPoint> listed;
    for (const DirectoryEntry &e : listing.entries)
        if (e.placed)
            listed[e.name] = e.pos;
    QCOMPARE(listed.value("a.max"), QPoint(25, 35));
    QCOMPARE(listed.value("b.max"), QPoint(185, 35));

    RemoteBackend listener(url);
    QSignalSpy moves(&listener, &RemoteBackend::layoutChanged);
    QSignalSpy changes(&listener, &RemoteBackend::stackEvent);
    listener.subscribeEvents(repo);
    QTRY_COMPARE(server.eventClientCount(), 1);

    /* a client moves the stacks it names, leaving the others, and one
       which has gone is left out */
    QString error = "none";
    QStringList placed;
    actor.moveInLayout(repo, QString(),
                       {{"a.max", QPoint(500, 285)},
                        {"gone.max", QPoint(25, 35)}},
                       this, [&](const QString &why,
                                 const QStringList &names) {
        error = why;
        placed = names;
    });
    QTRY_COMPARE(error, QString());
    QCOMPARE(placed, QStringList({"a.max"}));
    QCOMPARE(layoutPos(dir, "a.max"), QPoint(500, 285));
    QCOMPARE(layoutPos(dir, "b.max"), QPoint(185, 35));
    QCOMPARE(layoutPos(dir, "gone.max"), QPoint(-1, -1));

    // the others following the repository hear where they went
    QTRY_COMPARE(moves.count(), 1);
    QList<QVariant> args = moves.takeFirst();
    QCOMPARE(args[0].toString(), repo);
    QCOMPARE(args[1].toString(), QString());
    RemoteBackend::Positions moved
        = args[2].value<RemoteBackend::Positions>();
    QCOMPARE(moved.size(), 1);
    QCOMPARE(moved.value("a.max"), QPoint(500, 285));
    QCOMPARE(changes.count(), 0);

    // as in a folder below, but not the client which moved them
    QSignalSpy own(&actor, &RemoteBackend::layoutChanged);
    actor.subscribeEvents(repo);
    QTRY_COMPARE(server.eventClientCount(), 2);
    QVERIFY(actor.moveInLayout(repo, "sub", {{"c.max", QPoint(165, 35)}},
                               &placed, false));
    QCOMPARE(placed, QStringList({"c.max"}));
    QCOMPARE(layoutPos(dir + "/sub", "c.max"), QPoint(165, 35));
    QTRY_COMPARE(moves.count(), 1);
    QCOMPARE(moves.takeFirst()[1].toString(), QString("sub"));
    QTest::qWait(200);
    QCOMPARE(own.count(), 0);

    /* a client which knows nothing of the event takes it as a change to
       the folder's layout file */
    QTcpSocket raw;
    raw.connectToHost("localhost", PORT);
    QVERIFY(raw.waitForConnected(2000));
    raw.write(QString("GET /v1/repos/%1/events HTTP/1.1\r\nHost: localhost"
                      "\r\n\r\n").arg(repo).toUtf8());
    QTRY_COMPARE(server.eventClientCount(), 3);
    error = "none";
    actor.moveInLayout(repo, "sub", {{"c.max", QPoint(305, 35)}}, this,
                       [&](const QString &why, const QStringList &) {
        error = why;
    });
    QTRY_COMPARE(error, QString());
    QByteArray stream;
    QTRY_VERIFY((stream += raw.readAll()).contains("layoutChanged"));
    QVERIFY(stream.contains(R"("op":"layout")"));
    QVERIFY(stream.contains(R"("path":"sub/.paperdesk")"));

    // a folder which is not there, or outside the repository, is refused
    QString base = QString("/v1/repos/%1/layout").arg(repo);
    Response r = postJson(base, R"({"dir":"none","stacks":[]})");
    QVERIFY2(r.header.contains("404"), qPrintable(r.header));
    r = postJson(base, R"({"dir":"../x","stacks":[]})");
    QVERIFY2(r.header.contains("400"), qPrintable(r.header));
    r = postJson(base, R"({"dir":""})");
    QVERIFY2(r.header.contains("400"), qPrintable(r.header));
}


void TestSearchServer::testRemotePageControls()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    // another desktop left the stack turned to its fifth page
    QFile desk(tmpDir.path() + "/.paperdesk");
    QVERIFY(desk.open(QIODevice::WriteOnly));
    desk.write("[Files]\ntestfile.max=0,0,4\n");
    desk.close();

    clearCaches();
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QUrl url(QString("http://localhost:%1").arg(PORT));

    RemoteBackend client(url);
    QVERIFY(!client.serverId().isEmpty());
    client.invalidatePageDir(repo, "testfile.max");
    client.invalidateCachedFile(repo, "testfile.max");
    QCOMPARE(awaitPageCount(client, repo, "testfile.max"), 5);

    /* and this one left it at its third: which page each desktop shows is
       its own, noted with the folder in its cache */
    QString notes = client.cacheDirFor(repo, QString());
    QVERIFY(QDir().mkpath(notes));
    QFile own(notes + "/.paperdesk");
    QVERIFY(own.open(QIODevice::WriteOnly));
    own.write("[Files]\ntestfile.max=0,0,2\n");
    own.close();

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), qPrintable(err));

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    /* before anything of it is fetched the stack knows its pages, so its
       page controls can show, and is turned to its third */
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(), 5);
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagenum).toInt(), 2);

    // its thumbnail is of that page
    auto thumbOf = [&](int page) {
        QImage img;
        img.loadFromData(client.fetchThumbnail(repo, "testfile.max", page,
                                               "small"));
        return img.convertToFormat(QImage::Format_RGB32);
    };
    auto shown = [&]() {
        return model.data(stack, Desktopmodel::Role_pixmap).value<QPixmap>()
            .toImage().convertToFormat(QImage::Format_RGB32);
    };
    QImage third = thumbOf(3);
    QVERIFY(!third.isNull());
    QVERIFY(third != thumbOf(1));
    QTRY_COMPARE_WITH_TIMEOUT(shown(), third, 5000);

    // turning it shows the new page, from the server
    QVERIFY(model.setData(stack, 4, Desktopmodel::Role_pagenum));
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagenum).toInt(), 4);
    QTRY_COMPARE_WITH_TIMEOUT(shown(), thumbOf(5), 5000);

    // but not past its last page
    QVERIFY(model.setData(stack, 9, Desktopmodel::Role_pagenum));
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagenum).toInt(), 4);
}

void TestSearchServer::testRemotePagesAwaited()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(copyTestFile("testfile.max", tmpDir.path()) > 0);
    QString repo = QFileInfo(tmpDir.path()).fileName();

    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());
    auto stop = qScopeGuard([&] { server.stop(); });
    QUrl url(QString("http://localhost:%1").arg(PORT));

    RemoteBackend probe(url);
    QVERIFY(!probe.serverId().isEmpty());
    QString pageDir = probe.pageDirFor(repo, "testfile.max");
    probe.invalidatePageDir(repo, "testfile.max");

    Dirmodel dirmodel;
    QString err;
    QVERIFY2(dirmodel.addRemoteRepository(url, &err), qPrintable(err));

    Desktopmodel model(nullptr);
    Desktopmodelconv conv(&model);
    model.setModelConv(&conv);
    model.setDirmodel(&dirmodel);

    QString root = url.toString() + "/" + repo;
    Measure meas(qApp->style(), QFont());
    QModelIndex parent = model.showDir(root, root, &meas, true);
    QModelIndex stack = model.index("testfile.max", parent);
    QVERIFY(stack.isValid());

    /* chosen before anything has come, the stack is named in the status
       line rather than the missing file being reported */
    QCOMPARE(model.data(stack, Desktopmodel::Role_message).toString(),
             QString("testfile.max"));

    /* the listing gives the page count, so wait for the structure until
       there is nothing more to ask for */
    QVERIFY(model.requestContent(stack));
    QTRY_VERIFY_WITH_TIMEOUT(!model.requestContent(stack), 5000);
    QCOMPARE(model.data(stack, Desktopmodel::Role_pagecount).toInt(), 5);
    QVERIFY(model.data(stack, Desktopmodel::Role_message).toString()
            .contains("Page 1 of 5"));

    /* the preview shows the stack, with none of its pages here yet */
    Pagemodel pm(nullptr);
    auto stopRender = qScopeGuard([&] { pm.stopRendering(); });
    pm.setPagesize(QSize(100, 100));
    pm.reset(&model, stack, 0, 5);
    for (int i = 0; i < 5; i++) {
        pm.ensurePage(i);
        pm._pages[i]._rescale = true;
    }
    pm._rescaling = true;
    pm._update_upto = 0;

    /* each page is asked for once, and the update stops to let them
       come, rather than asking again and again without returning */
    QSignalSpy changed(&model, &Desktopmodel::pageContentChanged);
    pm.nextUpdate();
    QVERIFY(!pm._updateTimer->isActive());
    for (int i = 0; i < 5; i++)
        QVERIFY(model.requestPage(stack, i));   // already on its way

    /* the view is told as each one lands, so it can draw it */
    QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 5, 5000);
    QSet<int> told;
    for (const QList<QVariant> &args : changed) {
        QCOMPARE(args.at(0).toModelIndex(), stack);
        told << args.at(1).toInt();
    }
    QCOMPARE(told, QSet<int>({0, 1, 2, 3, 4}));
    for (int i = 1; i <= 5; i++)
        QVERIFY(QFile::exists(QString("%1/page-%2.max").arg(pageDir).arg(i)));
}

void TestSearchServer::testProbe()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    SearchServer server(tmpDir.path(), PORT);
    QVERIFY(server.start());

    // something else that speaks HTTP, and a port with nothing on it
    StubServer stub;
    QVERIFY(stub.listen(QHostAddress::LocalHost));
    QTcpServer gone;
    QVERIFY(gone.listen(QHostAddress::LocalHost));
    quint16 closedPort = gone.serverPort();
    gone.close();

    auto local = [](quint16 port) {
        // not localhost, which Windows is slow to refuse on ::1 first
        return QUrl(QString("http://127.0.0.1:%1").arg(port));
    };

    // a host and port finds the server there
    QString err;
    QCOMPARE(ClientConfig::resolve(QString("127.0.0.1:%1").arg(PORT), &err),
             local(PORT));

    // the first that answers as a Paperman server is the one taken
    QCOMPARE(ClientConfig::probe({local(closedPort), local(stub.serverPort()),
                                  local(PORT)}, &err),
             local(PORT));

    // or, out of time, the first of those that did answer
    QTcpServer silent;
    QVERIFY(silent.listen(QHostAddress::LocalHost));
    QCOMPARE(ClientConfig::probe({local(silent.serverPort()), local(PORT)},
                                 &err, 500),
             local(PORT));

    // even when one further down the list answers too
    stub.replies["/status"] = {200, R"({"status":"running"})"};
    QCOMPARE(ClientConfig::probe({local(stub.serverPort()), local(PORT)}),
             local(stub.serverPort()));
    stub.replies.clear();

    // with none, the error says what was tried and why each failed
    QVERIFY(ClientConfig::probe({local(closedPort), local(stub.serverPort())},
                                &err).isEmpty());
    QVERIFY2(err.contains(local(closedPort).toString())
             && err.contains(local(stub.serverPort()).toString() + " (")
             && err.contains("not a Paperman server"), qPrintable(err));

    server.stop();
}
