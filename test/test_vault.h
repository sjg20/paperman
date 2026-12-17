/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#pragma once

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
   };
