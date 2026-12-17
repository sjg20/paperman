/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "keywrap.h"
#include "tokenstore.h"
#include "userstore.h"
#include "vault.h"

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

