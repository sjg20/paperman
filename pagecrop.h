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

#ifndef __pagecrop_h
#define __pagecrop_h

#include <QMap>
#include <QRect>
#include <QString>

#include "file.h"

class OcrPage;

/** the part of a page which is shown, when the page is kept whole

A .max page which is cropped keeps its image as it was, with the part
to show as its 'crop' property: "x,y,w,h", in the image's own pixels.
The page is cropped each time it is drawn, so nothing is lost, and the
crop is undone by taking the property away.

Since the image itself does not change, pixels are exact; turning or
mirroring the page moves the box with it */
class Pagecrop
   {
public:
   //! the name of the property which holds the crop
   static const char *const key;

   //! no crop: the whole page is shown
   Pagecrop ();

   /** a crop to a box

      \param rect  the part of the image to show, in its pixels */
   explicit Pagecrop (const QRect &rect);

   /** read a crop from the text a page keeps for it

      \param str   "x,y,w,h", in pixels, each a whole number, the width
                   and height more than 0
      \param crop  returns the crop, or no crop if @p str is not one
      \returns true if @p str is a crop */
   static bool parse (const QString &str, Pagecrop &crop);

   /** the crop in a page's properties

      \param props  the properties
      \returns the crop, or no crop if they hold none, or one which
               cannot be read */
   static Pagecrop fromProps (const QMap<QString, QString> &props);

   /** put the crop in a page's properties, or take it out for none

      \param props  the properties to change */
   void toProps (QMap<QString, QString> &props) const;

   //! the text kept for the crop, or an empty string for none
   QString toString () const;

   //! true if there is no crop
   bool isNull () const { return _rect.isNull (); }

   //! the box kept, in pixels, or a null rectangle for no crop
   QRect rect () const { return _rect; }

   /** the part of an image which is shown

      \param size  the size of the whole image
      \returns the box, kept to the image, or the whole image if there is
               no crop or none of the box is on it */
   QRect shown (const QSize &size) const;

   /** the part of a smaller copy of the image which is shown, such as
       its preview

      \param size   the size of the whole image
      \param small  the size of the copy
      \returns the box on the copy, at least a pixel each way */
   QRect shownOn (const QSize &size, const QSize &small) const;

   /** the crop once what it shows is cropped again

      \param size  the size of the whole image
      \param part  the part to keep of what is shown, in its pixels
      \returns the crop, or no crop if that is the whole image */
   Pagecrop within (const QSize &size, const QRect &part) const;

   /** the crop once the page is turned or mirrored

      \param op    the change to the page
      \param size  the size of the whole image before the change
      \returns the crop, showing the same part of what is on the page */
   Pagecrop transformed (File::e_transform op, const QSize &size) const;

   /** the words read from the whole page, as on the part shown: those
       outside it are left out and the rest moved to match

      \param ocr   the words, with the size of the image they were read
                   from
      \param size  the size of the whole image
      \returns the words; @p ocr itself if there is no crop, or it was
               not read from an image of @p size */
   OcrPage wordsShown (const OcrPage &ocr, const QSize &size) const;

   /** the opposite of wordsShown(): words read from the part shown, as
       on the whole page

      \param ocr   the words, with the size of the image they were read
                   from
      \param size  the size of the whole image
      \returns the words; @p ocr itself if there is no crop, or it was
               not read from the part shown */
   OcrPage wordsWhole (const OcrPage &ocr, const QSize &size) const;

   bool operator== (const Pagecrop &other) const
      { return _rect == other._rect; }
   bool operator!= (const Pagecrop &other) const
      { return !(*this == other); }

private:
   QRect _rect;   //!< the box kept, or null for none
   };

#endif
