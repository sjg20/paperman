/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#pragma once

#include <QJsonObject>

#include "suite.h"

/** Tests of keeping a customer's papers encrypted at rest: wrapping keys
    (KeyWrap) and the encrypted folder (Vault) */
class TestVault : public Suite
   {
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   void initTestCase ();

   //! a key wrapped by a password comes back with that password only
   void testWrapPassword ();

   //! a key wrapped for one purpose cannot be unwrapped for another
   void testWrapPurpose ();

   //! a key wrapped by a token or recovery code comes back with it only
   void testWrapSecret ();

   //! a wrapped key which has been changed is not unwrapped
   void testWrapDamaged ();

   //! recovery codes are read back however they are typed
   void testRecoveryCode ();

   //! logins carry a wrapped key, and stores sharing a file follow one
   //! another
   void testTokenStoreShared ();

   //! an invited user has no password until they choose one with the
   //! code, which then stops working
   void testUserInvite ();

   //! an encrypted folder is made, unlocked and locked again, and holds
   //! nothing readable while locked
   void testVaultLockUnlock ();

   //! the wrong key does not unlock a folder
   void testVaultWrongKey ();

   //! an invite code chooses a password, makes the key and gives the
   //! recovery code, and the papers are kept encrypted
   void testServerInvite ();

   //! a saved login unlocks the papers, even after a restart, but an
   //! event stream alone does not
   void testServerTokenUnlocks ();

   //! the password unlocks the papers, and a wrong one does not
   void testServerPassword ();

   //! the recovery code sets a new password and ends the old logins
   void testServerRecover ();

   //! someone logged in changes their password, ending their other logins
   void testServerChangePassword ();

   //! someone invited later joins only while the papers are unlocked
   void testServerSecondUser ();

   //! the desktop built for a browser is served while the papers are
   //! locked, without unlocking them, and nothing else is
   void testServerWeb ();

   //! a request's headers give its method, path, token and encoding
   void testFrontParse ();

private:
   //! a request to the server, returning the whole response
   QByteArray request (const QByteArray &method, const QString &path,
                       const QString &token = QString (),
                       const QJsonObject &body = QJsonObject ());

   //! the JSON object in a response's body
   static QJsonObject bodyOf (const QByteArray &resp);

   //! start a server in @p dir, inviting alice, and have her accept
   //! with the password "alice password", returning her login
   QJsonObject startWithAlice (const QString &dir);

   class VaultServer *_server = nullptr;
   };
