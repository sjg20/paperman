#ifndef TEST_SECRETS_H
#define TEST_SECRETS_H

#include <QObject>

#include "suite.h"

/** Tests for keeping the secrets which the user gives. None of these go
    near the user's own password store */
class TestSecrets : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   void init();
   void cleanup();

   //! With no password store, secrets go in a file for the user alone
   void testFile();

   //! With one, they go in it and not in the file
   void testStore();

   //! A store which does not work leaves it to the file, until it does
   void testFallBack();

   //! When the user says no, the secret is not put anywhere else
   void testRefused();

   //! Nothing is called once whatever asked has gone
   void testGone();
};

#endif
