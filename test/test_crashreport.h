#ifndef TEST_CRASHREPORT_H
#define TEST_CRASHREPORT_H

#include <QObject>

#include "suite.h"

/** Tests for the reports written when Paperman crashes, and for offering
    and sending them. The crashes happen in a copy of the program run for
    the purpose, which is told to crash by PAPERMAN_CRASH_TEST */
class TestCrashReport : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! each test starts with reports offered
   void init();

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

   //! Sending gives the text, and the minidump only when asked
   void testSend();

   //! A report which cannot be sent is kept to be offered again
   void testSendFails();

   //! The window shows the reports and deals with them as asked
   void testDialog();

   //! Nothing is offered once the user has said not to ask again
   void testNeverAsk();

   //! reports are sent without asking, once the user has chosen that
   void testSendQuietly();
};

#endif // TEST_CRASHREPORT_H
