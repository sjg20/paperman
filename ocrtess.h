/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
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

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/


#pragma once

#include "ocr.h"


class Ocrtess : public Ocr
   {
public:
   Ocrtess (void);
   ~Ocrtess ();

   /** convert an image to text */
   err_info *imageToText (QImage &image, QString &text) override;

   //! the words, with their boxes, from tesseract's TSV output
   err_info *imageToPage (QImage &image, OcrPage &page) override;

   err_info *init (void) override;

   /** Run tesseract as background work: at low priority, where the
       system can lower it, and on one thread, since several readers
       each running a thread per core only get in each other's way.
       OCR that someone is waiting for should not use this */
   void setBackground (bool background) { _background = background; }

   /** how long tesseract may take over a page. After that the page is read
       again in a simpler way, with as long for that */
   void setLimit (int ms) { _limit_ms = ms; }

   /** the resolution to tell tesseract a page has, in dots per inch.

       An image says about 100 unless it is told otherwise, which makes a
       page scanned at the usual 300 seem to be over two feet wide.
       tesseract splits words up more often then, and with some pages goes
       on for ever over how the page is laid out

       \param size  the size of the page, in pixels */
   static int resolutionFor (const QSize &size);

private:
   //! what became of running tesseract
   enum e_run
      {
      Run_ok,
      Run_failed,
      Run_too_long,
      };

   //! run tesseract, giving it as long as it may have
   e_run run (const QString &exe, const QStringList &exe_args,
              const QSize &size, QString &error);

   int _limit_ms = 2 * 60 * 1000;
   bool _background = false;
   };

