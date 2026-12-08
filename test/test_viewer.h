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

#ifndef TEST_VIEWER_H
#define TEST_VIEWER_H

#include "suite.h"

class TestViewer : public Suite
{
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   //! text is found within and across words and lines, ignoring case
   void testMatch();

   //! a stack opens with its pages' sizes, and its pages are drawn
   void testOpenMax();

   //! a PDF's pages are drawn at the width asked, and its text is found
   void testOpenPdf();

   //! an image is a file with one page
   void testOpenImage();

   //! a file which is not there, or not one which can be shown, says why
   void testOpenBad();

   //! the words read from a stack's pages are found, where they are
   void testFindMax();

   //! a stack and an image are saved as PDFs with the same pages
   void testSavePdf();

   //! the window shows the pages, goes to a page and sizes them
   void testWindow();

   //! the window moves through the places text is found
   void testWindowFind();

   //! the first place is not chosen until the pages before it are looked
   //! at, whatever order they come in
   void testWindowFindOrder();

   //! turning the pages turns where they are and what is marked on them
   void testRotate();

   //! the pages chosen are printed, each on a sheet of its own
   void testPrint();

   /** a file is shown in a window given nothing to show, else a new one,
       as is a file macOS asks to open */
   void testShowFile();
};

#endif
