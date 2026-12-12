#ifndef TEST_STACKNAME_H
#define TEST_STACKNAME_H

#include <QObject>
#include <QVariant>

#include "suite.h"

/** Tests the names new stacks take from a pattern of the date and time */
class TestStackName : public Suite
{
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   void init();
   void cleanup();

   //! A pattern gives the date and time it asks for
   void testMake();

   //! Characters a file name cannot have are replaced
   void testUnsafe();

   //! The pattern chosen is kept, and an empty one means the default
   void testPattern();

private:
   //! the pattern kept before the test, to put back after
   QVariant _saved;
};

#endif // TEST_STACKNAME_H
