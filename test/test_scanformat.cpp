#include <QtTest/QtTest>
#include <QSettings>

#include "../scanformat.h"
#include "test_scanformat.h"

void TestScanFormat::init()
{
   _saved = QSettings().value("files/scanAsPdf");
   QSettings().remove("files/scanAsPdf");
}

void TestScanFormat::cleanup()
{
   QSettings qs;

   if (_saved.isValid())
      qs.setValue("files/scanAsPdf", _saved);
   else
      qs.remove("files/scanAsPdf");
}

void TestScanFormat::testChoice()
{
   QVERIFY(ScanFormat::pdf());

   ScanFormat::setPdf(false);
   QVERIFY(!ScanFormat::pdf());
   QCOMPARE(QSettings().value("files/scanAsPdf"), QVariant(false));

   // choosing the default again leaves nothing in the settings
   ScanFormat::setPdf(true);
   QVERIFY(ScanFormat::pdf());
   QVERIFY(!QSettings().contains("files/scanAsPdf"));
}
