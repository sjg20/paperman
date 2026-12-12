#ifndef TEST_SCANFORMAT_H
#define TEST_SCANFORMAT_H

#include <QObject>
#include <QVariant>

#include "suite.h"

/** Tests the choice of whether new scans are kept as PDFs */
class TestScanFormat : public Suite
{
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   void init();
   void cleanup();

   //! New scans are kept as PDFs unless the user says otherwise
   void testChoice();

private:
   //! the choice kept before the test, to put back after
   QVariant _saved;
};

#endif // TEST_SCANFORMAT_H
