#ifndef TEST_MAIL_H
#define TEST_MAIL_H

#include <QObject>

#include "suite.h"

/** Tests for finding papers in Gmail, against a small web server standing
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

   //! What is put in Gmail's search box
   void testQuery();

   //! Names from a message are safe for a file, and say what it is
   void testSafeName_data();
   void testSafeName();

   //! The papers are found in a message, whatever part they are in
   void testPapersIn();

   //! The file from Google's console is taken, and others are refused
   void testClientFile();

   //! Signing in gives a token, which is kept for the user alone
   void testSignIn();

   //! Signing in can be refused, given up or go wrong
   void testSignInFails();

   //! A new token is got when it is needed, and signing out ends that
   void testToken();

   //! Papers are found in order, a lot of messages at a time
   void testFind();

   //! Google being busy is waited out, and other trouble is told of
   void testFindTrouble();

   //! Papers are fetched, unless they are not what they claim to be
   void testFetch();

   //! What has become of each paper is remembered for each account
   void testRecord();

   //! The window takes the user from nothing to papers in their inbox
   void testWindow();
};

#endif
