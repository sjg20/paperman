#ifndef TEST_SCANSTATUS_H
#define TEST_SCANSTATUS_H

#include <QObject>

#include "suite.h"

/** Tests what Paperman says about a status from a scanner */
class TestScanStatus : public Suite
{
   Q_OBJECT

private slots:
   //! Each status has its own sentence, and an unknown one says its number
   void testText();

   //! The box shows the sentence with what Paperman was doing
   void testShow();

public:
   using Suite::Suite;
};

#endif // TEST_SCANSTATUS_H
