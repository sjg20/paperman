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

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/


#include <sane/sane.h>
#include <sane/saneopts.h>

#include "papersizes.h"
#include "qscanner.h"
#include "qxmlconfig.h"

namespace {

struct Predefined
{
   const char *name;
   double width, height;   // mm, or -1 for a size worked out from the scanner
};

/* A sheet longer than any paper size, such as a till receipt, is scanned
   into a window as long and as wide as the scanner takes, for the
   scanner to end at the foot of the sheet. It is offered only by a
   scanner which takes a page longer than US legal */
const double LONG_BEYOND = 356.0;

enum
{
   SIZE_FULL,
   SIZE_USER,
   SIZE_A4 = 6,
   SIZE_LEGAL = 30,
   SIZE_LETTER = 31,
   SIZE_LONG = 33,
   SIZES
};

const Predefined predefs[SIZES] =
{
   {QT_TRANSLATE_NOOP("PaperSizes", "Full size"), -1.0, -1.0},
   {QT_TRANSLATE_NOOP("PaperSizes", "User size"), -1.0, -1.0},
   {"A0 (841x1189 mm)", 841.0, 1189.0},
   {"A1 (594x841 mm)", 594.0, 841.0},
   {"A2 (420x594 mm)", 420.0, 594.0},
   {"A3 (297x420 mm)", 297.0, 420.0},
   {"A4 (210x297 mm)", 210.0, 297.0},
   {"A4L (297x210 mm)", 297.0, 210.0},
   {"A5 (148x210 mm)", 148.5, 210.0},
   {"A6 (105x148 mm)", 105.0, 148.0},
   {"A7 (74x105 mm)", 74.0, 105.0},
   {"A8 (52x74 mm)", 52.0, 74.0},
   {"A9 (37x52 mm)", 37.0, 52.0},
   {"B0 (1030x1456 mm)", 1030.0, 1456.0},
   {"B1 (728x1030 mm)", 728.0, 1030.0},
   {"B10 (32x45 mm)", 32.0, 45.0},
   {"B2 (515x728 mm)", 515.0, 728.0},
   {"B3 (364x515 mm)", 364.0, 515.0},
   {"B4 (257x364 mm)", 257.0, 364.0},
   {"B5 (182x257 mm)", 182.0, 257.0},
   {"B6 (128x182 mm)", 128.0, 182.0},
   {"B7 (91x128 mm)", 91.0, 128.0},
   {"B8 (64x91 mm)", 64.0, 91.0},
   {"B9 (45x64 mm)", 45.0, 64.0},
   {"C5E (163x229 mm)", 163.0, 229.0},
   {"Comm10E (105x241 mm)", 105.0, 241.0},
   {"DLE (110x220 mm)", 110.0, 220.0},
   {"Executive (7.5x10)", 191.0, 254.0},
   {"Folio (210x330 mm)", 210.0, 330.0},
   {"Ledger (432x279 mm)", 432.0, 279.0},
   {"Legal (8.5x14 inches)", 216.0, 356.0},
   {"Letter (8.5x11 inches)", 216.0, 279.0},
   {"Tabloid (279x432 mm)", 279.0, 432.0},
   {QT_TRANSLATE_NOOP("PaperSizes", "Long"), -1.0, -1.0},
};

}  // namespace

PaperSizes::PaperSizes(QScanner *scanner, QObject *parent)
   : QObject(parent), _scanner(scanner), _pageActive(false),
     _selecting(false)
{
   _pageActive = pageActive();
   connect(_scanner, &QScanner::signalReloadOptions, this,
           &PaperSizes::reload);
}

int PaperSizes::rangeOption(const char *name)
{
   int num = _scanner->findOption(name);

   if (num == -1 || _scanner->getConstraintType(num) != SANE_CONSTRAINT_RANGE)
      return -1;
   return num;
}

void PaperSizes::pageOptions(int *wnum, int *hnum)
{
   *wnum = rangeOption(SANE_NAME_PAGE_WIDTH);
   *hnum = rangeOption(SANE_NAME_PAGE_HEIGHT);
   if (*wnum == -1 || *hnum == -1)
   {
      *wnum = rangeOption("pagewidth");
      *hnum = rangeOption("pageheight");
   }
   if (*wnum == -1 || *hnum == -1)
      *wnum = *hnum = -1;
}

bool PaperSizes::pageActive()
{
   int wnum, hnum;

   pageOptions(&wnum, &hnum);
   return wnum != -1 && _scanner->isOptionActive(wnum);
}

/* to the hundredth of a millimetre, as the option dialog has always taken
   them, so that the sizes come out as they always have */
double PaperSizes::rangeMax(int num)
{
   SANE_Word max = _scanner->getRangeMax(num);

   if (_scanner->getOptionType(num) != SANE_TYPE_FIXED)
      return max;
   return int(SANE_UNFIX(max) * 100.0) / 100.0;
}

double PaperSizes::rangeMin(int num)
{
   SANE_Word min = _scanner->getRangeMin(num);

   if (_scanner->getOptionType(num) != SANE_TYPE_FIXED)
      return min;
   return int(SANE_UNFIX(min) * 100.0) / 100.0;
}

PaperSizes::List PaperSizes::build()
{
   List list;
   int tlx = rangeOption(SANE_NAME_SCAN_TL_X);
   int tly = rangeOption(SANE_NAME_SCAN_TL_Y);
   int brx = rangeOption(SANE_NAME_SCAN_BR_X);
   int bry = rangeOption(SANE_NAME_SCAN_BR_Y);

   // with no window to set, there is no size to choose
   if (tlx == -1 || tly == -1 || brx == -1 || bry == -1)
      return list;

   double reach_x = rangeMax(brx) - rangeMin(tlx);
   double reach_y = rangeMax(bry) - rangeMin(tly);

   // the largest page, where the scanner has one to set, as a feeder does
   double page_w = -1, page_h = -1;
   int wnum, hnum;

   pageOptions(&wnum, &hnum);
   if (wnum != -1 && _scanner->isOptionActive(wnum))
   {
      page_w = rangeMax(wnum);
      page_h = rangeMax(hnum);
   }

   /* Full size on a scanner with a paper size, such as a sheet feeder,
      is as wide as the scanner takes and as long as the longest paper
      size it takes. A feeder may take a sheet metres long, but unless
      something ends the page at the foot of the sheet, every page is as
      long as the window, most of it the scanner's own backing. The long
      size offers the whole length while the scanner does that */
   double longest = -1.0;

   if (page_w != -1)
      for (int a = SIZE_USER + 1; a < SIZE_LONG; a++)
         if (predefs[a].width <= page_w && predefs[a].height <= page_h)
            longest = qMax(longest, predefs[a].height);

   for (int a = 0; a < SIZES; a++)
   {
      double width = predefs[a].width;
      double height = predefs[a].height;

      // it fits in the window, or in the largest page the scanner takes
      bool fits = width <= reach_x && height <= reach_y;
      bool fits_page = page_w != -1 && width <= page_w && height <= page_h;

      // the long size is as long and as wide as the page can be made
      if (a == SIZE_LONG)
      {
         width = page_w;
         height = page_h;
         fits = false;
         fits_page = page_w != -1 && page_h > LONG_BEYOND;
         if (fits_page)
            list.lng = list.sizes.size();
      }
      if (!fits && !fits_page)
         continue;

      if (list.a4 == -1 && a >= SIZE_A4)
         list.a4 = list.sizes.size();
      if (list.letter == -1 && a >= SIZE_LETTER && a < SIZE_LONG)
         list.letter = list.sizes.size();
      if (list.legal == -1 && a >= SIZE_LEGAL && a < SIZE_LONG)
         list.legal = list.sizes.size();

      PaperSize size;

      size.name = a == SIZE_FULL || a == SIZE_USER || a == SIZE_LONG
                  ? tr(predefs[a].name) : QString(predefs[a].name);
      if (a == SIZE_FULL)
      {
         size.tlx = size.tly = 0.0;
         size.brx = size.bry = 1.0;

         /* the largest paper the scanner takes, where it has a paper
            size: -1 would ask it for the smallest */
         if (page_w != -1)
         {
            width = page_w;
            height = longest > 0.0 ? longest : page_h;
         }
      }
      else if (a != SIZE_USER)
      {
         size.tlx = size.tly = 0.0;
         size.brx = width / reach_x;
         size.bry = height / reach_y;
      }
      size.width = width;
      size.height = height;

      /* Full size and Long are what the scanner takes, however the
         sheets go through it, so they are never turned round */
      size.scannerSized = (a == SIZE_FULL || a == SIZE_LONG) && page_w != -1;
      list.sizes << size;
   }

   return list;
}

int PaperSizes::count()
{
   return build().sizes.size();
}

QString PaperSizes::name(int id)
{
   return size(id).name;
}

PaperSize PaperSizes::size(int id)
{
   List list = build();

   return id >= 0 && id < list.sizes.size() ? list.sizes[id] : PaperSize();
}

int PaperSizes::a4()
{
   return build().a4;
}

int PaperSizes::letter()
{
   return build().letter;
}

int PaperSizes::legal()
{
   return build().legal;
}

int PaperSizes::longSize()
{
   return build().lng;
}

void PaperSizes::setPageSize(double width, double height)
{
   int wnum, hnum;

   pageOptions(&wnum, &hnum);
   if (wnum == -1)
      return;

   SANE_Word w, h;

   if (_scanner->getOptionType(wnum) == SANE_TYPE_FIXED)
   {
      w = SANE_FIX(width);
      h = SANE_FIX(height);
   }
   else
   {
      w = (SANE_Word)width;
      h = (SANE_Word)height;
   }
   _scanner->setOption(wnum, &w);
   _scanner->setOption(hnum, &h);
}

void PaperSizes::setPart(int num, double part)
{
   if (num == -1 || part < 0.0 || !_scanner->isOptionActive(num))
      return;

   SANE_Word val;

   if (_scanner->getOptionType(num) == SANE_TYPE_FIXED)
      val = SANE_FIX(part * SANE_UNFIX(_scanner->getRangeMax(num)));
   else
   {
      SANE_Word min = _scanner->getRangeMin(num);

      val = min + SANE_Word(part * (_scanner->getRangeMax(num) - min));
   }
   _scanner->setOption(num, &val);
}

bool PaperSizes::select(int id)
{
   /* Setting the page reloads the scanner's options, and whoever hears of
      that may look at the sizes again, so do not let it choose one while
      this is choosing */
   if (_selecting)
      return false;

   PaperSize size = this->size(id);

   if (size.name.isEmpty())
      return false;
   _selecting = true;

   bool turned = false;

   /* set the page size, if there is one to set. The user size has none,
      so leave it as it is: -1 would ask the scanner for its smallest page */
   if (size.width > 0 && size.height > 0 && pageActive())
   {
      /* Sheets fed sideways go through with the page's height across the
         scanner, so the size the user picked describes the page, not the
         window: hand it over the other way round. Without this a page
         longer than the paper width is cut off at the foot, and on a back
         end that only trims the length there is nothing to put it back.

         Full size and Long are another matter: they describe the scanner,
         as wide as it takes, not a page. Turned round, their length would
         go across, where the scanner caps it at its width, leaving a
         square window which a longer sheet runs past, and the scanner
         calls that a jam */
      turned = xmlConfig && xmlConfig->intValue("SCAN_SIDEWAYS")
               && !size.scannerSized;
      if (turned)
         setPageSize(size.height, size.width);
      else
         setPageSize(size.width, size.height);

      // the window is now smaller, so the parts of it are too
      QString name = size.name;
      List list = build();

      size = PaperSize();
      for (const PaperSize &other : list.sizes)
         if (other.name == name)
            size = other;
      if (size.name.isEmpty())
      {
         _selecting = false;
         return false;
      }
   }

   double tlx = size.tlx, tly = size.tly, brx = size.brx, bry = size.bry;

   /* The size's window is worked out for the page upright, as a part of
      the scanner's range: A5 is 148/210 of it across once the page is
      210mm wide. Turned round, that part is no longer the page, and the
      window comes out square, cutting off everything past the page's
      width. The page size now is the page, so the window is all of it */
   if (turned && tlx >= 0.0)
   {
      tlx = tly = 0.0;
      brx = bry = 1.0;
   }
   setPart(rangeOption(SANE_NAME_SCAN_TL_X), tlx);
   setPart(rangeOption(SANE_NAME_SCAN_TL_Y), tly);
   setPart(rangeOption(SANE_NAME_SCAN_BR_X), brx);
   setPart(rangeOption(SANE_NAME_SCAN_BR_Y), bry);
   _selecting = false;

   return true;
}

void PaperSizes::reload()
{
   bool active = pageActive();

   /* Moving from a flatbed to a feeder brings the page size into use, and
      it may be smaller than the window the flatbed had, which it holds,
      so make it as large as that window */
   if (active && !_pageActive)
   {
      int brx = rangeOption(SANE_NAME_SCAN_BR_X);
      int bry = rangeOption(SANE_NAME_SCAN_BR_Y);

      _pageActive = true;
      if (brx != -1 && bry != -1)
      {
         double w = _scanner->saneWordValue(brx);
         double h = _scanner->saneWordValue(bry);

         if (_scanner->getOptionType(brx) == SANE_TYPE_FIXED)
         {
            w = SANE_UNFIX(w);
            h = SANE_UNFIX(h);
         }
         setPageSize(w, h);
      }
   }
   _pageActive = active;
}
