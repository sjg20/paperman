/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "frontserver.h"
#include "keywrap.h"
#include "tokenstore.h"
#include "userstore.h"
#include "vault.h"
#include "vaultserver.h"

#include "test_vault.h"


void TestVault::initTestCase ()
   {
   QVERIFY (KeyWrap::init ());

   // the costs a server uses take a second each; these tests need only
   // check that the costs are recorded and used
   KeyWrap::setPasswordCost (1, 8192);
   }


void TestVault::testWrapPassword ()
   {
   QByteArray key = KeyWrap::randomKey ();

   QCOMPARE (key.size (), KeyWrap::kKeyBytes);
   QVERIFY (key != KeyWrap::randomKey ());

   QString wrapped = KeyWrap::wrapWithPassword (key, "corréct horse",
                                                "user alice");
   QVERIFY (!wrapped.isEmpty ());
   QVERIFY (wrapped.startsWith ("a2id$1$8192$"));

   // the key is not in the text, nor the password
   QVERIFY (!wrapped.contains (QString::fromLatin1 (key.toBase64 ())));
   QVERIFY (!wrapped.contains ("horse"));

   QCOMPARE (KeyWrap::unwrap (wrapped, QString ("corréct horse").toUtf8 (),
                              "user alice"), key);
   QVERIFY (KeyWrap::unwrap (wrapped, "correct horse", "user alice")
               .isEmpty ());
   QVERIFY (KeyWrap::unwrap (wrapped, "", "user alice").isEmpty ());

   // the same key and password wrap differently each time
   QVERIFY (KeyWrap::wrapWithPassword (key, "corréct horse", "user alice")
            != wrapped);

   // no password, or a key of the wrong size, wraps nothing
   QVERIFY (KeyWrap::wrapWithPassword (key, "", "user alice").isEmpty ());
   QVERIFY (KeyWrap::wrapWithPassword (key.left (16), "pw", "user alice")
               .isEmpty ());
   }


void TestVault::testWrapPurpose ()
   {
   QByteArray key = KeyWrap::randomKey ();
   QByteArray secret = KeyWrap::randomKey ();
   QString byPassword = KeyWrap::wrapWithPassword (key, "pw", "user alice");
   QString bySecret = KeyWrap::wrapWithSecret (key, secret, "user alice");

   QCOMPARE (KeyWrap::unwrap (byPassword, "pw", "user alice"), key);
   QVERIFY (KeyWrap::unwrap (byPassword, "pw", "user bob").isEmpty ());
   QCOMPARE (KeyWrap::unwrap (bySecret, secret, "user alice"), key);
   QVERIFY (KeyWrap::unwrap (bySecret, secret, "user bob").isEmpty ());
   }


void TestVault::testWrapSecret ()
   {
   QByteArray key = KeyWrap::randomKey ();
   QByteArray token = "0123456789abcdef0123456789abcdef";
   QString wrapped = KeyWrap::wrapWithSecret (key, token, "token");

   QVERIFY (wrapped.startsWith ("b2$"));
   QCOMPARE (KeyWrap::unwrap (wrapped, token, "token"), key);

   QByteArray other = token;
   other[0] = '1';
   QVERIFY (KeyWrap::unwrap (wrapped, other, "token").isEmpty ());

   // a secret too short to be random enough is refused
   QVERIFY (KeyWrap::wrapWithSecret (key, "short", "token").isEmpty ());
   }


void TestVault::testWrapDamaged ()
   {
   QByteArray key = KeyWrap::randomKey ();
   QByteArray secret = KeyWrap::randomKey ();

   for (const QString &wrapped : {
           KeyWrap::wrapWithPassword (key, "pw", "user alice"),
           KeyWrap::wrapWithSecret (key, secret, "user alice")})
      {
      QByteArray password = wrapped.startsWith ("b2") ? secret : "pw";
      QStringList fields = wrapped.split ('$');
      QByteArray sealed = QByteArray::fromBase64 (fields.last ().toLatin1 ());

      QCOMPARE (KeyWrap::unwrap (wrapped, password, "user alice"), key);

      // one bit changed in the encrypted key
      sealed[3] = sealed[3] ^ 1;
      fields.last () = QString::fromLatin1 (sealed.toBase64 ());
      QVERIFY (KeyWrap::unwrap (fields.join ('$'), password, "user alice")
                  .isEmpty ());

      // cut short, or with a method which is not known
      QVERIFY (KeyWrap::unwrap (wrapped.left (wrapped.size () - 8),
                                password, "user alice").isEmpty ());
      QVERIFY (KeyWrap::unwrap ("x" + wrapped, password, "user alice")
                  .isEmpty ());
      QVERIFY (KeyWrap::unwrap ("", password, "user alice").isEmpty ());
      }

   // costs which libsodium will not take are not tried
   QStringList fields = KeyWrap::wrapWithPassword (key, "pw", "a").split ('$');
   fields[2] = "1";
   QVERIFY (KeyWrap::unwrap (fields.join ('$'), "pw", "a").isEmpty ());
   fields[2] = "lots";
   QVERIFY (KeyWrap::unwrap (fields.join ('$'), "pw", "a").isEmpty ());
   }


void TestVault::testRecoveryCode ()
   {
   QByteArray secret, back;
   QString code = KeyWrap::makeRecoveryCode (secret);

   QCOMPARE (secret.size (), 20);
   QVERIFY2 (QRegularExpression ("^([0-9A-HJKMNP-TV-Z]{4}-){7}"
                                 "[0-9A-HJKMNP-TV-Z]{4}$")
                .match (code).hasMatch (), qPrintable (code));

   QVERIFY (KeyWrap::readRecoveryCode (code, back));
   QCOMPARE (back, secret);

   // lower case, spaces for dashes, and letters for the digits they
   // look like
   QString typed = code.toLower ().replace ('-', ' ').replace ('1', 'l')
                      .replace ('0', 'O');
   QVERIFY (KeyWrap::readRecoveryCode (typed, back));
   QCOMPARE (back, secret);

   // a code to wrap with
   QByteArray key = KeyWrap::randomKey ();
   QString wrapped = KeyWrap::wrapWithSecret (key, secret, "recovery");
   QVERIFY (KeyWrap::readRecoveryCode (typed, back));
   QCOMPARE (KeyWrap::unwrap (wrapped, back, "recovery"), key);

   // too short, too long, or with a character not in a code
   QVERIFY (!KeyWrap::readRecoveryCode (code.left (code.size () - 1), back));
   QVERIFY (back.isEmpty ());
   QVERIFY (!KeyWrap::readRecoveryCode (code + "A", back));
   QVERIFY (!KeyWrap::readRecoveryCode ("U" + code.mid (1), back));
   QVERIFY (!KeyWrap::readRecoveryCode ("", back));

   // each code is new
   QByteArray other;
   QVERIFY (KeyWrap::makeRecoveryCode (other) != code);
   }


void TestVault::testTokenStoreShared ()
   {
   QTemporaryDir tmp;
   QString path = tmp.path () + "/tokens.json";
   TokenStore front (path), back (path);

   QString token = front.mint ("alice", 30, "stamp");
   QVERIFY (front.setWrapped (token, "b2$wrapped"));
   QVERIFY (!front.setWrapped ("not a token", "b2$wrapped"));

   // the other store sees the token, and the key kept with it
   QString stamp;
   QCOMPARE (back.lookup (token, &stamp), QString ("alice"));
   QCOMPARE (stamp, QString ("stamp"));
   QCOMPARE (back.wrapped (token), QString ("b2$wrapped"));

   // a token made by one is not lost when the other writes
   QString second = back.mint ("bob", 30);
   QCOMPARE (front.lookup (second), QString ("bob"));
   QCOMPARE (front.wrapped (token), QString ("b2$wrapped"));

   // the file holds neither token
   QFile file (path);
   QVERIFY (file.open (QIODevice::ReadOnly));
   QByteArray text = file.readAll ();
   QVERIFY (!text.contains (token.toLatin1 ()));
   QVERIFY (!text.contains (second.toLatin1 ()));
   file.close ();

   // logging out in one ends it in both
   back.revoke (token);
   QVERIFY (front.lookup (token).isEmpty ());
   QVERIFY (front.wrapped (token).isEmpty ());

   // as does ending all of a user's logins
   QString third = front.mint ("bob", 30);
   back.revokeUser ("bob");
   QVERIFY (front.lookup (second).isEmpty ());
   QVERIFY (front.lookup (third).isEmpty ());
   QCOMPARE (front.liveCount (), 0);
   }


void TestVault::testUserInvite ()
   {
   QTemporaryDir tmp;
   QString path = tmp.path () + "/users.json";
   UserStore users (path);
   QString code, again;

   QVERIFY (users.addInvite ("alice", code));
   QVERIFY (!users.addInvite ("alice", again));
   QVERIFY (users.hasUser ("alice"));
   QVERIFY (!users.anyKey ());

   // the code works, in any case, and logs nobody in by itself
   QVERIFY (users.verifyInvite ("alice", code));
   QVERIFY (users.verifyInvite ("alice", code.toLower ()));
   QVERIFY (!users.verifyInvite ("alice", "AAAA-AAAA-AAAA"));
   QVERIFY (!users.verifyInvite ("bob", code));
   QVERIFY (!users.verify ("alice", code));
   QVERIFY (!users.verify ("alice", ""));

   // only a hash of the code is kept
   QFile file (path);
   QVERIFY (file.open (QIODevice::ReadOnly));
   QVERIFY (!file.readAll ().contains (code.toLatin1 ()));
   file.close ();

   // choosing a password, with the key, ends the invite
   QString before = users.stamp ("alice");
   QVERIFY (users.setPassword ("alice", "alice password", "a2id$key"));
   QVERIFY (!users.verifyInvite ("alice", code));
   QVERIFY (users.verify ("alice", "alice password"));
   QCOMPARE (users.lookup ("alice")->key, QString ("a2id$key"));
   QVERIFY (users.anyKey ());
   QVERIFY (users.stamp ("alice") != before);
   QVERIFY (users.stamp ("nobody").isEmpty ());

   // both are kept
   UserStore read (path);
   QVERIFY (read.verify ("alice", "alice password"));
   QCOMPARE (read.lookup ("alice")->key, QString ("a2id$key"));
   QVERIFY (read.lookup ("alice")->invite.isEmpty ());
   }


/* Whether any file under @p dir has @p text in its name or contents */
static bool holds (const QString &dir, const QByteArray &text)
   {
   QDirIterator it (dir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);

   while (it.hasNext ())
      {
      QString path = it.next ();
      QFile file (path);

      if (path.contains (QString::fromLatin1 (text)))
         return true;
      if (file.open (QIODevice::ReadOnly) && file.readAll ().contains (text))
         return true;
      }
   return false;
   }


void TestVault::testVaultLockUnlock ()
   {
   QString why;

   if (!Vault::available (&why))
      QSKIP (qPrintable ("Cannot run gocryptfs: " + why));

   QTemporaryDir tmp;
   QVERIFY (tmp.isValid ());
   Vault vault (tmp.path () + "/cipher", tmp.path () + "/plain");
   QByteArray key = KeyWrap::randomKey ();
   QString error;

   QVERIFY (!vault.exists ());
   QVERIFY (!vault.isUnlocked ());
   QVERIFY2 (vault.create (key, error), qPrintable (error));
   QVERIFY (vault.exists ());
   QVERIFY (!vault.create (key, error));

   QVERIFY2 (vault.unlock (key, error), qPrintable (error));
   auto lockAtEnd = qScopeGuard ([&vault] {
      QString err;
      vault.lock (err);
   });
   QVERIFY (vault.isUnlocked ());
   QVERIFY (vault.unlock (key, error));   // already unlocked

   // a file put in the folder is kept encrypted, name and all
   QVERIFY (QDir (vault.mountPoint ()).mkdir ("papers"));
   QFile file (vault.mountPoint () + "/papers/statement-secret.txt");
   QVERIFY (file.open (QIODevice::WriteOnly));
   file.write ("balance owing: plaintext-marker\n");
   file.close ();
   QVERIFY (!holds (vault.cipherDir (), "statement-secret"));
   QVERIFY (!holds (vault.cipherDir (), "plaintext-marker"));

   // locked, the mount point is empty and the file is not to be found
   QVERIFY2 (vault.lock (error), qPrintable (error));
   QVERIFY (!vault.isUnlocked ());
   QVERIFY (QDir (vault.mountPoint ()).isEmpty ());
   QVERIFY (vault.lock (error));   // already locked

   // unlocked again, it is there as it was
   QVERIFY2 (vault.unlock (key, error), qPrintable (error));
   QVERIFY (file.open (QIODevice::ReadOnly));
   QCOMPARE (file.readAll (), QByteArray ("balance owing: plaintext-marker\n"));
   file.close ();

   // a file held open keeps it unlocked
   QVERIFY (file.open (QIODevice::ReadOnly));
   QVERIFY (!vault.lock (error));
   QVERIFY (vault.isUnlocked ());
   file.close ();
   QVERIFY2 (vault.lock (error), qPrintable (error));
   }


void TestVault::testVaultWrongKey ()
   {
   QString why;

   if (!Vault::available (&why))
      QSKIP (qPrintable ("Cannot run gocryptfs: " + why));

   QTemporaryDir tmp;
   QVERIFY (tmp.isValid ());
   Vault vault (tmp.path () + "/cipher", tmp.path () + "/plain");
   QString error;

   // nothing to unlock yet
   QVERIFY (!vault.unlock (KeyWrap::randomKey (), error));

   QVERIFY2 (vault.create (KeyWrap::randomKey (), error), qPrintable (error));
   QVERIFY (!vault.unlock (KeyWrap::randomKey (), error));
   QCOMPARE (error, QString ("The key is wrong"));
   QVERIFY (!vault.isUnlocked ());

   // a key of the wrong size is not even tried
   QVERIFY (!vault.unlock ("short", error));
   QVERIFY (!vault.isUnlocked ());
   }


QByteArray TestVault::request (const QByteArray &method, const QString &path,
                               const QString &token, const QJsonObject &body)
   {
   QTcpSocket sock;
   QByteArray data = body.isEmpty () ? QByteArray ()
                     : QJsonDocument (body).toJson (QJsonDocument::Compact);
   QByteArray req = method + " " + path.toUtf8 () + " HTTP/1.1\r\n"
                    "Host: localhost\r\nConnection: close\r\n";
   QByteArray got;

   sock.connectToHost (QHostAddress::LocalHost, _server->serverPort ());
   if (!QTest::qWaitFor ([&] {
          return sock.state () == QAbstractSocket::ConnectedState; }, 5000))
      return QByteArray ();
   if (!token.isEmpty ())
      req += "Authorization: Bearer " + token.toLatin1 () + "\r\n";
   if (method == "POST")
      req += "Content-Type: application/json\r\nContent-Length: "
             + QByteArray::number (data.size ()) + "\r\n";
   sock.write (req + "\r\n" + data);

   /* the server and the client share this thread, so let both run, until
      the server closes the connection, having answered */
   if (!QTest::qWaitFor ([&] {
          got += sock.readAll ();
          return sock.state () == QAbstractSocket::UnconnectedState;
       }, 20000))
      qWarning () << "the server did not close the connection";
   return got + sock.readAll ();
   }


QJsonObject TestVault::bodyOf (const QByteArray &resp)
   {
   int sep = resp.indexOf ("\r\n\r\n");

   return sep < 0 ? QJsonObject ()
                  : QJsonDocument::fromJson (resp.mid (sep + 4)).object ();
   }


//! the status code of a response
static int codeOf (const QByteArray &resp)
   {
   return resp.mid (9, 3).toInt ();
   }


QJsonObject TestVault::startWithAlice (const QString &dir)
   {
   QString code, error;
   UserStore users (VaultServer::usersPath (dir));

   if (!users.addInvite ("alice", code))
      return QJsonObject ();
   _server = new VaultServer (dir, 0);
   if (!_server->start (error))
      {
      qWarning () << error;
      return QJsonObject ();
      }

   QByteArray resp = request ("POST", "/v1/auth/invite", QString (),
                              {{"user", "alice"}, {"invite", code},
                               {"password", "alice password"}});

   return codeOf (resp) == 200 ? bodyOf (resp) : QJsonObject ();
   }


/* Skip a test which needs gocryptfs, if it cannot be run here */
#define NEED_VAULT() \
   do { \
      QString why; \
      if (!Vault::available (&why)) \
         QSKIP (qPrintable ("Cannot run gocryptfs: " + why)); \
   } while (0)


void TestVault::testServerInvite ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QString code, error;
   UserStore users (VaultServer::usersPath (dir));

   QVERIFY (users.addInvite ("alice", code));
   QVERIFY (QRegularExpression ("^\\w{4}-\\w{4}-\\w{4}$").match (code)
               .hasMatch ());
   _server = new VaultServer (dir, 0);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QVERIFY2 (_server->start (error), qPrintable (error));

   // locked and empty to start with, and saying how to begin
   QJsonObject status = bodyOf (request ("GET", "/v1/status"));
   QVERIFY (status.value ("locked").toBool ());
   QVERIFY (status.value ("features").toArray ().contains ("invite"));
   QVERIFY (status.value ("features").toArray ().contains ("recover"));
   QCOMPARE (codeOf (request ("GET", "/repos")), 401);

   // there is no password to log in with yet
   QCOMPARE (codeOf (request ("POST", "/v1/auth/login", QString (),
                              {{"user", "alice"}, {"password", ""}})), 401);

   // the wrong code, or too short a password, does nothing
   QCOMPARE (codeOf (request ("POST", "/v1/auth/invite", QString (),
                              {{"user", "alice"}, {"invite", "AAAA-AAAA-AAAA"},
                               {"password", "alice password"}})), 401);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/invite", QString (),
                              {{"user", "alice"}, {"invite", code},
                               {"password", "short"}})), 400);
   QVERIFY (!QFile::exists (dir + "/cipher/gocryptfs.conf"));

   // the code in lower case is fine
   QByteArray resp = request ("POST", "/v1/auth/invite", QString (),
                              {{"user", "alice"}, {"invite", code.toLower ()},
                               {"password", "alice password"}});
   QCOMPARE (codeOf (resp), 200);
   QJsonObject login = bodyOf (resp);
   QString token = login.value ("token").toString ();
   QByteArray secret;
   QVERIFY (!token.isEmpty ());
   QCOMPARE (login.value ("user").toString (), QString ("alice"));
   QVERIFY (KeyWrap::readRecoveryCode (login.value ("recoveryCode")
                                          .toString (), secret));
   QVERIFY (_server->isUnlocked ());
   QVERIFY (!bodyOf (request ("GET", "/v1/status")).value ("locked")
               .toBool ());

   // the papers have a repository to start with
   resp = request ("GET", "/repos", token);
   QCOMPARE (codeOf (resp), 200);
   QVERIFY2 (resp.contains (VaultServer::firstRepo ()), resp.constData ());

   // a stack put there is kept encrypted, as are the server's own files
   QVERIFY (QFile::copy (testSrc + "/testfile.max",
                         dir + "/open/Papers/bank-statement.max"));
   QVERIFY (QFileInfo (dir + "/open/.paperman-server/tmp").isDir ());
   QVERIFY (!holds (dir + "/cipher", "bank-statement"));

   // the code has been used, and only the wrapped key is kept
   users.reloadIfChanged ();
   QVERIFY (users.lookup ("alice")->invite.isEmpty ());
   QVERIFY (users.lookup ("alice")->key.startsWith ("a2id$"));
   QVERIFY (!users.verifyInvite ("alice", code));
   for (const QString &file : {VaultServer::usersPath (dir),
                               VaultServer::tokensPath (dir),
                               VaultServer::recoveryPath (dir)})
      {
      QFile f (file);
      QVERIFY (f.open (QIODevice::ReadOnly));
      QByteArray text = f.readAll ();
      QVERIFY (!text.contains ("alice password"));
      QVERIFY (!text.contains (token.toLatin1 ()));
      QVERIFY (!text.contains (login.value ("recoveryCode").toString ()
                                  .toLatin1 ()));
      QVERIFY (!(f.permissions () & (QFile::ReadOther | QFile::ReadGroup)));
      }

   // locked, nothing of the papers is to be seen
   _server->lock ();
   QVERIFY (!_server->isUnlocked ());
   QVERIFY (QDir (dir + "/open").isEmpty ());
   QVERIFY (!holds (dir, "bank-statement"));
   }


void TestVault::testServerTokenUnlocks ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QString token = login.value ("token").toString ();
   QVERIFY (!token.isEmpty ());

   _server->lock ();
   QVERIFY (!_server->isUnlocked ());

   // an event stream is held, without unlocking the papers
   QTcpSocket events;
   events.connectToHost (QHostAddress::LocalHost, _server->serverPort ());
   QVERIFY (events.waitForConnected (5000));
   events.write ("GET /v1/repos/Papers/events HTTP/1.1\r\nHost: localhost\r\n"
                 "Authorization: Bearer " + token.toLatin1 () + "\r\n\r\n");
   QByteArray got;
   QVERIFY (QTest::qWaitFor ([&] {
      got += events.readAll ();
      return got.contains (": connected");
   }, 5000));
   QVERIFY (got.startsWith ("HTTP/1.1 200"));
   QVERIFY (!_server->isUnlocked ());

   // a bad token unlocks nothing
   QCOMPARE (codeOf (request ("GET", "/repos", "0123abcd")), 401);
   QVERIFY (!_server->isUnlocked ());

   // anything else asked with the token unlocks them, and the event
   // stream is closed, so that it joins the server's own
   QByteArray resp = request ("GET", "/repos", token);
   QCOMPARE (codeOf (resp), 200);
   QVERIFY (_server->isUnlocked ());
   QVERIFY (QTest::qWaitFor ([&] {
      return events.state () == QAbstractSocket::UnconnectedState;
   }, 5000));

   // a restart leaves them locked, until the token is used again
   delete _server;
   _server = new VaultServer (dir, 0);
   QString error;
   QVERIFY2 (_server->start (error), qPrintable (error));
   QVERIFY (!_server->isUnlocked ());
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 200);
   QVERIFY (_server->isUnlocked ());

   // logging out through the server ends the token, so it unlocks
   // nothing more
   TokenStore tokens (VaultServer::tokensPath (dir));
   tokens.revoke (token);
   _server->lock ();
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 401);
   QVERIFY (!_server->isUnlocked ());
   }


void TestVault::testServerPassword ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QVERIFY (!login.isEmpty ());

   _server->lock ();
   QCOMPARE (codeOf (request ("POST", "/v1/auth/login", QString (),
                              {{"user", "alice"}, {"password", "wrong"}})),
             401);
   QVERIFY (!_server->isUnlocked ());

   QByteArray resp = request ("POST", "/v1/auth/login", QString (),
                              {{"user", "alice"},
                               {"password", "alice password"}});
   QCOMPARE (codeOf (resp), 200);
   QVERIFY (_server->isUnlocked ());
   QString token = bodyOf (resp).value ("token").toString ();
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 200);

   // no recovery code is given out again
   QVERIFY (!bodyOf (resp).contains ("recoveryCode"));
   }


void TestVault::testServerRecover ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QString old = login.value ("token").toString ();
   QString code = login.value ("recoveryCode").toString ();
   QVERIFY (!code.isEmpty ());

   _server->lock ();

   // a wrong code, or another user's name, does nothing
   QByteArray other;
   QString wrong = KeyWrap::makeRecoveryCode (other);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/recover", QString (),
                              {{"user", "alice"}, {"recoveryCode", wrong},
                               {"password", "new password"}})), 401);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/recover", QString (),
                              {{"user", "bob"}, {"recoveryCode", code},
                               {"password", "new password"}})), 401);
   QVERIFY (!_server->isUnlocked ());

   // the code, typed loosely, sets a new password
   QByteArray resp = request ("POST", "/v1/auth/recover", QString (),
                              {{"user", "alice"},
                               {"recoveryCode", code.toLower ().replace ('-', ' ')},
                               {"password", "new password"}});
   QCOMPARE (codeOf (resp), 200);
   QVERIFY (_server->isUnlocked ());
   QString token = bodyOf (resp).value ("token").toString ();
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 200);

   // the old login is gone, and so is the key kept with it
   QCOMPARE (codeOf (request ("GET", "/repos", old)), 401);
   TokenStore tokens (VaultServer::tokensPath (dir));
   QVERIFY (tokens.wrapped (old).isEmpty ());

   _server->lock ();
   QCOMPARE (codeOf (request ("POST", "/v1/auth/login", QString (),
                              {{"user", "alice"},
                               {"password", "alice password"}})), 401);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/login", QString (),
                              {{"user", "alice"},
                               {"password", "new password"}})), 200);
   }


void TestVault::testServerChangePassword ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QString token = login.value ("token").toString ();

   // a second device
   QString phone = bodyOf (request ("POST", "/v1/auth/login", QString (),
                                    {{"user", "alice"},
                                     {"password", "alice password"}}))
                      .value ("token").toString ();
   QVERIFY (!phone.isEmpty ());

   // the old password is needed, and the new one must be long enough
   QCOMPARE (codeOf (request ("POST", "/v1/auth/password", token,
                              {{"password", "wrong"},
                               {"newPassword", "new password"}})), 401);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/password", token,
                              {{"password", "alice password"},
                               {"newPassword", "short"}})), 400);
   QCOMPARE (codeOf (request ("POST", "/v1/auth/password", QString (),
                              {{"password", "alice password"},
                               {"newPassword", "new password"}})), 401);

   QByteArray resp = request ("POST", "/v1/auth/password", token,
                              {{"password", "alice password"},
                               {"newPassword", "new password"}});
   QCOMPARE (codeOf (resp), 200);
   QString fresh = bodyOf (resp).value ("token").toString ();
   QCOMPARE (codeOf (request ("GET", "/repos", fresh)), 200);
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 401);
   QCOMPARE (codeOf (request ("GET", "/repos", phone)), 401);

   // the new login unlocks the papers by itself
   _server->lock ();
   QCOMPARE (codeOf (request ("GET", "/repos", fresh)), 200);
   QVERIFY (_server->isUnlocked ());
   }


void TestVault::testServerSecondUser ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QString token = login.value ("token").toString ();
   QString code;
   UserStore users (VaultServer::usersPath (dir));

   QVERIFY (users.addInvite ("bob", code));
   QJsonObject bob {{"user", "bob"}, {"invite", code},
                    {"password", "bob password"}};

   // while locked, there is no key to give him
   _server->lock ();
   QCOMPARE (codeOf (request ("POST", "/v1/auth/invite", QString (), bob)),
             409);

   // once alice is about, he joins, with no recovery code of his own
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 200);
   QByteArray resp = request ("POST", "/v1/auth/invite", QString (), bob);
   QCOMPARE (codeOf (resp), 200);
   QVERIFY (!bodyOf (resp).contains ("recoveryCode"));

   // and can unlock the papers himself from then on
   _server->lock ();
   QCOMPARE (codeOf (request ("POST", "/v1/auth/login", QString (),
                              {{"user", "bob"},
                               {"password", "bob password"}})), 200);
   QVERIFY (_server->isUnlocked ());

   // each sees the same papers
   QByteArray mine = request ("GET", "/repos", token);
   QByteArray his = request ("GET", "/repos",
                             bodyOf (resp).value ("token").toString ());
   QCOMPARE (codeOf (his), 200);
   QCOMPARE (his.mid (his.indexOf ("\r\n\r\n")),
             mine.mid (mine.indexOf ("\r\n\r\n")));
   }


//! write @p data to @p fname
static bool writeFile (const QString &fname, const QByteArray &data)
   {
   QFile file (fname);

   return file.open (QIODevice::WriteOnly) && file.write (data) == data.size ();
   }


void TestVault::testServerWeb ()
   {
   NEED_VAULT ();
   QTemporaryDir tmp;
   QString dir = tmp.path () + "/alice";
   QString web = tmp.path () + "/web";
   QJsonObject login = startWithAlice (dir);
   auto end = qScopeGuard ([this] { delete _server; _server = nullptr; });
   QString token = login.value ("token").toString ();
   const QByteArray page = "<html>the desktop</html>";

   QVERIFY (QDir ().mkpath (web));
   QVERIFY (writeFile (web + "/paperman.html", page));
   QVERIFY (writeFile (web + "/.hidden", "not for anyone"));

   // with no web build, the page is not served
   _server->lock ();
   QCOMPARE (codeOf (request ("GET", "/app/")), 401);
   QVERIFY (!bodyOf (request ("GET", "/v1/status")).value ("features")
             .toArray ().contains ("web"));

   VaultServer::Options opts;

   opts.webDir = web;
   _server->setOptions (opts);

   // it is there while locked, and loading it does not unlock anything
   QJsonObject status = bodyOf (request ("GET", "/v1/status"));
   QVERIFY (status.value ("features").toArray ().contains ("web"));
   QVERIFY (status.value ("locked").toBool ());

   QByteArray resp = request ("GET", "/app/");
   QCOMPARE (codeOf (resp), 200);
   QVERIFY (resp.contains ("Content-Type: text/html"));
   QVERIFY (resp.contains ("Cross-Origin-Embedder-Policy: require-corp"));
   QVERIFY (resp.endsWith (page));
   QVERIFY (!_server->isUnlocked ());

   QCOMPARE (codeOf (request ("GET", "/app")), 301);
   QCOMPARE (codeOf (request ("GET", "/app/.hidden")), 404);
   QCOMPARE (codeOf (request ("GET", "/app/missing.js")), 404);
   QCOMPARE (codeOf (request ("GET", "/app/..%2Fusers.json")), 404);

   // only the page is public: the papers still need a login
   QCOMPARE (codeOf (request ("GET", "/repos")), 401);
   QVERIFY (!_server->isUnlocked ());

   // unlocked, the page is still there, and so is the feature
   QCOMPARE (codeOf (request ("GET", "/repos", token)), 200);
   QVERIFY (_server->isUnlocked ());
   QVERIFY (bodyOf (request ("GET", "/v1/status")).value ("features")
            .toArray ().contains ("web"));
   QVERIFY (request ("GET", "/app/paperman.html", token).endsWith (page));
   }


void TestVault::testFrontParse ()
   {
   FrontServer::Request req = FrontServer::parse (
      "GET /app/paperman.js?v=2 HTTP/1.1\r\n"
      "Host: localhost\r\n"
      "accept-encoding: br, GZIP\r\n"
      "Authorization: Bearer abc123\r\n");

   QCOMPARE (req.method, QByteArray ("GET"));
   QCOMPARE (req.path, QByteArray ("/app/paperman.js"));
   QCOMPARE (req.token, QByteArray ("abc123"));
   QVERIFY (req.gzip);

   req = FrontServer::parse ("POST /v1/auth/login HTTP/1.1\r\n"
                             "Accept-Encoding: identity\r\n"
                             "Authorization: Basic abc\r\n"
                             "Broken line\r\n");
   QCOMPARE (req.method, QByteArray ("POST"));
   QCOMPARE (req.path, QByteArray ("/v1/auth/login"));
   QVERIFY (req.token.isEmpty ());
   QVERIFY (!req.gzip);
   }
