#include <QtTest/QtTest>
#include <QMessageBox>
#include <QSet>
#include <QTimer>

#include "../scanstatus.h"
#include "test_scanstatus.h"

void TestScanStatus::testText()
{
   QSet<QString> seen;

   for (int status = SANE_STATUS_GOOD; status <= SANE_STATUS_ACCESS_DENIED;
        status++) {
      QString text = ScanStatus::text((SANE_Status)status);

      QVERIFY(!text.isEmpty());
      QVERIFY2(!seen.contains(text), qPrintable(text));
      seen << text;
   }
   QVERIFY(ScanStatus::text(SANE_STATUS_JAMMED).contains("jammed"));
   QVERIFY(ScanStatus::text(SANE_STATUS_NO_DOCS).contains("feeder"));
   QVERIFY(ScanStatus::text((SANE_Status)99).contains("99"));
}

void TestScanStatus::testShow()
{
   QString title, text, detail;

   // read the box once it is up, then close it
   QTimer::singleShot(0, [&] {
      QMessageBox *box = qobject_cast<QMessageBox *>(
         QApplication::activeModalWidget());

      QVERIFY(box);
      title = box->windowTitle();
      text = box->text();
      detail = box->informativeText();
      box->accept();
   });
   ScanStatus::show(nullptr, SANE_STATUS_COVER_OPEN, "Scanning page 3");
#ifndef Q_OS_MACOS
   // macOS shows no title on a message box
   QCOMPARE(title, QString("Scan problem"));
#endif
   QCOMPARE(text, ScanStatus::text(SANE_STATUS_COVER_OPEN));
   QCOMPARE(detail, QString("Scanning page 3"));
}
