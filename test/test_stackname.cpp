#include <QtTest/QtTest>
#include <QSettings>

#include "../stackname.h"
#include "test_stackname.h"

// a time with every field different, so that a mix-up shows
static const QDateTime when (QDate (2026, 12, 5), QTime (14, 7, 9));

void TestStackName::init()
{
   _saved = QSettings().value("files/stackName");
}

void TestStackName::cleanup()
{
   QSettings qs;

   if (_saved.isValid())
      qs.setValue("files/stackName", _saved);
   else
      qs.remove("files/stackName");
}

void TestStackName::testMake()
{
   // the default is the name Paperman has always used
   QCOMPARE(StackName::make(StackName::defaultPattern(), when),
            "05-" + when.toString("MMM") + "-26");

   QCOMPARE(StackName::make("yyyy-MM-dd hh.mm", when),
            QString("2026-12-05 14.07"));
   QCOMPARE(StackName::make("yyyyMMdd_hhmmss", when),
            QString("20261205_140709"));

   // text in quotes is kept as it is
   QCOMPARE(StackName::make("'Scan' d MMMM", when),
            "Scan 5 " + when.toString("MMMM"));

   // a pattern which gives nothing falls back to the default
   QCOMPARE(StackName::make("", when),
            StackName::make(StackName::defaultPattern(), when));
   QCOMPARE(StackName::make("'  '", when),
            StackName::make(StackName::defaultPattern(), when));
}

void TestStackName::testUnsafe()
{
   QCOMPARE(StackName::make("yyyy/MM/dd", when), QString("2026-12-05"));
   QCOMPARE(StackName::make("hh:mm", when), QString("14-07"));
   QCOMPARE(StackName::make("'a\\b*c?d\"e<f>g|h'", when),
            QString("a-b-c-d-e-f-g-h"));

   // a leading dot would hide the stack, and space at the ends goes
   QCOMPARE(StackName::make("'.hidden' yyyy", when), QString("hidden 2026"));
   QCOMPARE(StackName::make("' x '", when), QString("x"));
   QCOMPARE(StackName::make("'...'", when),
            StackName::make(StackName::defaultPattern(), when));
}

void TestStackName::testPattern()
{
   QSettings().remove("files/stackName");
   QCOMPARE(StackName::pattern(), StackName::defaultPattern());

   StackName::setPattern("yyyy-MM-dd");
   QCOMPARE(StackName::pattern(), QString("yyyy-MM-dd"));
   QCOMPARE(StackName::make(), QDate::currentDate().toString("yyyy-MM-dd"));

   // an empty pattern, or the default, is not kept
   StackName::setPattern("  ");
   QCOMPARE(StackName::pattern(), StackName::defaultPattern());
   QVERIFY(!QSettings().contains("files/stackName"));
   StackName::setPattern("yyyy");
   StackName::setPattern(StackName::defaultPattern());
   QVERIFY(!QSettings().contains("files/stackName"));
}
