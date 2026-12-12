#include <QtTest/QtTest>
#include <QLabel>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>

#include "../sliderbox.h"
#include "test_sliderbox.h"

void TestSliderBox::testValue()
{
   SliderBox widget;
   QSlider *slider = widget.findChild<QSlider *>("slider");
   QSpinBox *box = widget.findChild<QSpinBox *>("box");

   QVERIFY(slider && box);
   widget.setTitle("Blank threshold n:1");
   QLabel *title = widget.findChild<QLabel *>();

   QVERIFY(title);
   QCOMPARE(title->text(), QString("Blank threshold n:1"));
   QCOMPARE(title->buddy(), box);

   widget.setRange(10, 5000);
   QCOMPARE(slider->minimum(), 10);
   QCOMPARE(slider->maximum(), 5000);
   QCOMPARE(box->minimum(), 10);
   QCOMPARE(box->maximum(), 5000);
   QCOMPARE(slider->pageStep(), 499);

   QSignalSpy spy(&widget, &SliderBox::valueChanged);

   widget.setValue(500);
   QCOMPARE(widget.value(), 500);
   QCOMPARE(slider->value(), 500);
   QCOMPARE(box->value(), 500);
   QCOMPARE(spy.count(), 1);
   QCOMPARE(spy.at(0).at(0).toInt(), 500);

   // the same value again says nothing; one out of range is clamped
   widget.setValue(500);
   QCOMPARE(spy.count(), 1);
   widget.setValue(9000);
   QCOMPARE(widget.value(), 5000);
   QCOMPARE(slider->value(), 5000);
   QCOMPARE(spy.count(), 2);
}

void TestSliderBox::testBox()
{
   SliderBox widget;
   QSlider *slider = widget.findChild<QSlider *>("slider");
   QSpinBox *box = widget.findChild<QSpinBox *>("box");

   widget.setRange(-100, 100);
   widget.setValue(0);

   QSignalSpy spy(&widget, &SliderBox::valueChanged);

   box->setFocus();
   box->selectAll();
   QTest::keyClicks(box, "-25");
   QCOMPARE(widget.value(), -25);
   QCOMPARE(slider->value(), -25);
   QVERIFY(spy.count() >= 1);
   QCOMPARE(spy.last().at(0).toInt(), -25);
}

void TestSliderBox::testDrag()
{
   SliderBox widget;
   QSlider *slider = widget.findChild<QSlider *>("slider");
   QSpinBox *box = widget.findChild<QSpinBox *>("box");

   widget.setRange(0, 100);
   widget.setValue(10);

   QSignalSpy spy(&widget, &SliderBox::valueChanged);

   // as the user drags, the box shows where the slider is
   slider->setSliderDown(true);
   slider->setSliderPosition(40);
   slider->setSliderPosition(60);
   QCOMPARE(box->value(), 60);
   QCOMPARE(spy.count(), 0);

   // letting go sets the value, once
   slider->setSliderDown(false);
   QCOMPARE(slider->value(), 60);
   QCOMPARE(widget.value(), 60);
   QCOMPARE(spy.count(), 1);
   QCOMPARE(spy.at(0).at(0).toInt(), 60);
}

void TestSliderBox::testKeys()
{
   SliderBox widget;
   QSlider *slider = widget.findChild<QSlider *>("slider");

   widget.setRange(0, 100);
   widget.setValue(50);

   QSignalSpy spy(&widget, &SliderBox::valueChanged);

   QTest::keyClick(slider, Qt::Key_Right);
   QCOMPARE(widget.value(), 51);
   QTest::keyClick(slider, Qt::Key_PageUp);
   QCOMPARE(widget.value(), 61);
   QTest::keyClick(slider, Qt::Key_Home);
   QCOMPARE(widget.value(), 0);
   QCOMPARE(spy.count(), 3);
}

void TestSliderBox::testBlocked()
{
   SliderBox widget;
   QSlider *slider = widget.findChild<QSlider *>("slider");

   widget.setRange(0, 100);

   QSignalSpy spy(&widget, &SliderBox::valueChanged);

   {
      const QSignalBlocker hold(&widget);

      widget.setRange(20, 80);
      widget.setValue(70);
   }
   QCOMPARE(widget.value(), 70);
   QCOMPARE(slider->value(), 70);
   QCOMPARE(spy.count(), 0);
}
