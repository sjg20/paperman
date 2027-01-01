#ifndef TEST_MAIL_H
#define TEST_MAIL_H

#include <QObject>

#include "suite.h"

/** Tests for signing in to Google, against a small web server standing
    in for Google's */
class TestMail : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! each test starts with nobody signed in
   void init();
   void cleanup();

   //! The file from Google's console is taken, and others are refused
   void testClientFile();

   //! Signing in gives a token, which is kept for the user alone
   void testSignIn();

   //! Signing in can be refused, given up or go wrong
   void testSignInFails();

   //! A new token is got when it is needed, and signing out ends that
   void testToken();
};

#endif
