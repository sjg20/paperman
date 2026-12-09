#ifndef TEST_CRASHREPORT_H
#define TEST_CRASHREPORT_H

#include <QObject>

#include "suite.h"

/** Tests for the reports written when Paperman crashes. The crashes
    happen in a copy of the program run for the purpose, which is told to
    crash by PAPERMAN_CRASH_TEST */
class TestCrashReport : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! Reading from a bad address gives a report with the stack
   void testBadAddress();

   //! Aborting gives a report too
   void testAbort();

   //! An exception which nothing catches is named in the report
   void testUncaught();

   //! A crash in another thread is reported as such
   void testThread();

   //! Reports are offered newest first and kept, a few, once dealt with
   void testPendingDone();
};

#endif // TEST_CRASHREPORT_H
