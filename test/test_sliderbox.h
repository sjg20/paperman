#ifndef TEST_SLIDERBOX_H
#define TEST_SLIDERBOX_H

#include <QObject>

#include "suite.h"

/** Tests the slider with a number box, used for scan and blank settings */
class TestSliderBox : public Suite
{
   Q_OBJECT

private slots:
   //! The range and value reach both parts, with a signal for a change
   void testValue();

   //! Typing a number moves the slider and says so
   void testBox();

   //! Dragging shows the number but only letting go sets it
   void testDrag();

   //! Keys on the slider change the value, a tenth of the range a page
   void testKeys();

   //! Blocking the widget's signals holds back its own
   void testBlocked();

public:
   using Suite::Suite;
};

#endif // TEST_SLIDERBOX_H
