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

#include <cmath>

#include <QStringList>

#include "ocrpage.h"
#include "pagecrop.h"

const char *const Pagecrop::key = "crop";


Pagecrop::Pagecrop ()
   {
   }


Pagecrop::Pagecrop (const QRect &rect)
      : _rect (rect.isEmpty () ? QRect () : rect.normalized ())
   {
   }


bool Pagecrop::parse (const QString &str, Pagecrop &crop)
   {
   const QStringList parts = str.split (',');
   int value [4];

   crop = Pagecrop ();
   if (parts.size () != 4)
      return false;
   for (int i = 0; i < 4; i++)
      {
      bool ok;

      value [i] = parts [i].trimmed ().toInt (&ok);
      if (!ok || value [i] < 0)
         return false;
      }
   if (!value [2] || !value [3])
      return false;
   crop = Pagecrop (QRect (value [0], value [1], value [2], value [3]));
   return true;
   }


Pagecrop Pagecrop::fromProps (const QMap<QString, QString> &props)
   {
   Pagecrop crop;

   parse (props.value (key), crop);
   return crop;
   }


void Pagecrop::toProps (QMap<QString, QString> &props) const
   {
   if (isNull ())
      props.remove (key);
   else
      props.insert (key, toString ());
   }


QString Pagecrop::toString () const
   {
   if (isNull ())
      return QString ();
   return QString ("%1,%2,%3,%4").arg (_rect.x ()).arg (_rect.y ())
      .arg (_rect.width ()).arg (_rect.height ());
   }


QRect Pagecrop::shown (const QSize &size) const
   {
   QRect whole (QPoint (0, 0), size);
   QRect part = _rect & whole;

   return part.isEmpty () ? whole : part;
   }


QRect Pagecrop::shownOn (const QSize &size, const QSize &small) const
   {
   QRect part = shown (size);

   if (size.isEmpty () || part.size () == size)
      return QRect (QPoint (0, 0), small);

   double sx = double (small.width ()) / size.width ();
   double sy = double (small.height ()) / size.height ();
   int left = qBound (0, int (part.left () * sx), small.width () - 1);
   int top = qBound (0, int (part.top () * sy), small.height () - 1);
   int right = qBound (left + 1, int (std::ceil ((part.right () + 1) * sx)),
                       small.width ());
   int bottom = qBound (top + 1, int (std::ceil ((part.bottom () + 1) * sy)),
                        small.height ());

   return QRect (left, top, right - left, bottom - top);
   }


Pagecrop Pagecrop::within (const QSize &size, const QRect &part) const
   {
   QRect now = shown (size);
   QRect kept = part.translated (now.topLeft ()) & now;

   if (kept.isEmpty () || kept == QRect (QPoint (0, 0), size))
      return Pagecrop ();
   return Pagecrop (kept);
   }


Pagecrop Pagecrop::transformed (File::e_transform op, const QSize &size) const
   {
   if (isNull ())
      return *this;

   QRect r = shown (size);
   int x = r.x (), y = r.y (), w = r.width (), h = r.height ();
   int width = size.width (), height = size.height ();

   // where the box's top-left corner goes, and how big it is then
   switch (op)
      {
      case File::Transform_rotate90 :     // clockwise
         return Pagecrop (QRect (height - y - h, x, h, w));
      case File::Transform_rotate180 :
         return Pagecrop (QRect (width - x - w, height - y - h, w, h));
      case File::Transform_rotate270 :    // anticlockwise
         return Pagecrop (QRect (y, width - x - w, h, w));
      case File::Transform_hflip :
         return Pagecrop (QRect (width - x - w, y, w, h));
      case File::Transform_vflip :
         return Pagecrop (QRect (x, height - y - h, w, h));
      }
   return *this;
   }


OcrPage Pagecrop::wordsShown (const OcrPage &ocr, const QSize &size) const
   {
   QRect part = shown (size);

   if (isNull () || ocr.size != size || part.size () == size)
      return ocr;

   OcrPage out;

   out.size = part.size ();

   // a word belongs to the part which holds its middle
   for (const OcrWord &word : ocr.words)
      if (part.contains (word.box.center ()))
         {
         OcrWord moved = word;

         moved.box = (word.box & part).translated (-part.topLeft ());
         out.words << moved;
         }
   return out;
   }


OcrPage Pagecrop::wordsWhole (const OcrPage &ocr, const QSize &size) const
   {
   QRect part = shown (size);

   if (isNull () || ocr.size != part.size () || part.size () == size)
      return ocr;

   OcrPage out = ocr;

   out.size = size;
   for (OcrWord &word : out.words)
      word.box.translate (part.topLeft ());
   return out;
   }
