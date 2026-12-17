/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
 .
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA
*/

#ifndef TEST_PAGECROP_H
#define TEST_PAGECROP_H

#include "suite.h"

class TestPagecrop : public Suite
{
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   //! a box in whole pixels is read, and anything else is refused
   void testParse();

   //! a crop goes in and out of a page's properties
   void testProps();

   //! the part shown is kept to the image, on it and on a smaller copy
   void testShown();

   //! cropping again keeps part of what is shown
   void testWithin();

   //! a box follows the page as it is turned or mirrored
   void testTransform();

   //! a box shows the same part of an image after it is turned
   void testTransformImage();

   //! words read from the whole page are moved to the part shown, and
   //! back
   void testWords();
};

#endif
