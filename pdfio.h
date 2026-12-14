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
/*
   Project:    Maxview
   Author:     Simon Glass
   Copyright:  2001-2009 Bluewater Systems Ltd, www.bluewatersys.com
   File:       pdfwrite.h
   Started:    2/7/09

   This file implmenents a simple PDF writer, sufficient for out purposes.
   It uses the PoDoFo library. Unfortunately libpdf's open source version
   doesn't handle modification of existing PDFs, which is needed
*/


#include <memory>

#include <QBitArray>
#include <QDateTime>
#include <QImage>
#include <QMap>
#include <QString>

#include "config.h"
#include "err.h"


#ifdef CONFIG_use_poppler
# if QT_VERSION >= 0x060000
#  include <poppler-qt6.h>
# elif QT_VERSION >= 0x050000
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#  include <poppler-qt5.h>
#  pragma GCC diagnostic pop
# endif
#endif


/* PoDoFo 1.x's span.hpp uses std::terminate without including <exception>,
   which libc++ 23 no longer brings in by other means */
#include <exception>
#include "podofo/podofo.h"


namespace PoDoFo
   {
   class PdfMemDocument;
   class PdfObject;
   };

class Filepage;
class OcrPage;


class Pdfio
   {
public :
   Pdfio (const QString &fname);
   ~Pdfio ();

   err_info *create (void);

   /** add a page holding a page's image, with a thumbnail

      The page is the size of the image at the resolution it was scanned
      at, or A4 if that is not known, with the image scaled to fill it */
   err_info *addPage (const Filepage *mp);

   /** add a single page containing a pre-encoded JPEG image
    *
    *  The page is the size of the image at the resolution given, or A4 if
    *  that is not known, with the image scaled to fill it (preserving
    *  aspect ratio). No thumbnail is created.
    *
    *  @param jpegData   JPEG-compressed image bytes
    *  @param width      image width in pixels
    *  @param height     image height in pixels
    *  @param colour     true for RGB, false for greyscale
    *  @param dpi        dots per inch across and down, empty if not known */
   err_info *addPageJpeg(const QByteArray &jpegData, int width, int height,
                         bool colour, const QSize &dpi = QSize ());

   err_info *open (void);

   err_info *close (void);

   err_info *flush (void);

   /** rotate a page by adjusting its /Rotate key (lossless)

      \param pagenum  page to rotate
      \param degrees  clockwise rotation to add: 90, 180 or 270 */
   err_info *rotatePage (int pagenum, int degrees);

   /** show only part of a page, by setting its /CropBox (lossless)

      What is cut away stays in the file

      \param pagenum  page to crop
      \param area     the part to keep, as proportions of the page as shown
      \param undo     returns what uncropPage() needs to put it back
      \returns error, or NULL if ok */
   err_info *cropPage (int pagenum, const QRectF &area, QByteArray &undo);

   /** put back the part of a page shown before cropPage()

      \param pagenum  page to put back
      \param undo     what cropPage() returned
      \returns error, or NULL if ok */
   err_info *uncropPage (int pagenum, const QByteArray &undo);

   int numPages (void);

   err_info *getImage (QString fname, int pagenum, QImage &image, double xscale,
         double yscale, bool preview);

   /** looks at the image/preview for the given page and returns its size
       in pixels, or QSize() if none

       For preview = false:
          If the page consists of a single image only, then we will return the
          size of that image. If the page needs rendering, then we will return
          the image size of that page at 300dpi (so for A4 about 2400x3500).
          We will never return a zero size.

       For preview = true:
          If the page has a preview image, we return its size. If not, we
          return QSize ()

       \param pagenum   page number to check
       \param preview   true to return info on preview, false to look at image
       \param size      returns size
       \param bpp       returns bits per pixels
       \returns error, or NULL if ok */
   err_info *getImageSize (int pagenum, bool preview, QSize &size, int &bpp);

   /** the resolution of a page: that of its image on the page, if it is
       one image, else that at which getImage() draws it

      \param pagenum  the page, from 0
      \param dpi      returns the dots per inch across and down
      \returns error, or NULL if ok */
   err_info *getDpi (int pagenum, QSize &dpi);
   err_info *getPageText (int pagenum, QString &str);
   /** the title of a page: one given in Paperman, else the page's label
       unless that is only its number

      \param pagenum  the page, from 0
      \param title    returns the title, empty if it has none
      \returns error, or NULL if ok */
   err_info *getPageTitle (int pagenum, QString &title);

   /** give a page a title, kept in Paperman's own part of the page

      Use flush() to write the result.

      \param pagenum  the page, from 0
      \param title    the title, or empty to remove it
      \returns error, or NULL if ok */
   err_info *putPageTitle (int pagenum, const QString &title);

   /** when a page was scanned or added, as Paperman records it in its own
       part of the page

      \param pagenum  the page, from 0
      \param when     returns the time, invalid if none is recorded
      \returns error, or NULL if ok */
   err_info *getPageTime (int pagenum, QDateTime &when);

   /** record when a page was scanned or added

      Use flush() to write the result.

      \param pagenum  the page, from 0
      \param when     the time
      \returns error, or NULL if ok */
   err_info *putPageTime (int pagenum, const QDateTime &when);

   /** get a page's image as the JPEG which the PDF holds it as, where the
       page is only that image, shown whole and unturned, in grey or RGB

      \param pagenum  the page, from 0
      \param jpeg     returns the JPEG file's bytes
      \returns error, or NULL if ok; a page which is not such a JPEG gives
               ERR_no_available_for_this_file_type */
   err_info *getPageJpeg (int pagenum, QByteArray &jpeg);
   /** get one of the document's details

      \param type   Title, Author or Keywords, from the document's
                    information, or Notes, which is Paperman's own
      \param str    returns the text, empty if there is none
      \returns error, or NULL if ok */
   err_info *getAnnot (QString type, QString &str);

   /** set one of the document's details, as getAnnot() gives them

      Use flush() to write the result.

      \param type   Title, Author, Keywords or Notes
      \param text   the text, or empty to clear it
      \returns error, or NULL if ok */
   err_info *putAnnot (const QString &type, const QString &text);

   /** the properties kept for the document as a whole

      They are held as text in the catalog's /PieceInfo, the place a PDF
      has for data private to one program, so they stay with the document
      and are not copied with any of its pages

      \param props    returns the properties, empty if there are none
      \returns error, or NULL if ok */
   err_info *getStackProps (QMap<QString, QString> &props);

   /** keep properties for the document as a whole, in place of any it
       has, and write the file

      The file is left alone if it has these already

      \param props    the properties, or an empty map to remove them
      \returns error, or NULL if ok */
   err_info *putStackProps (const QMap<QString, QString> &props);

   /** the properties kept for a page, in Paperman's own part of it

      \param pagenum  the page, from 0
      \param props    returns the properties, empty if there are none
      \returns error, or NULL if ok */
   err_info *getPageProps (int pagenum, QMap<QString, QString> &props);

   /** keep properties for a page, in place of any it has

      Use flush() to write the result.

      \param pagenum  the page, from 0
      \param props    the properties, or an empty map to remove them
      \returns error, or NULL if ok */
   err_info *putPageProps (int pagenum, const QMap<QString, QString> &props);

   /** appends a pdf file into another file

      \param from    source PDF files
      \returns error, or NULL if ok */
   err_info *appendFrom (Pdfio *from);

   /** append pages from another document without writing to disk

      Use flush() to write the combined result after all pages are
      appended.

      \param from    source PDF document
      \returns error, or NULL if ok */
   err_info *appendPages (Pdfio *from);

   /** inserts pages from a pdf file into another

      \param from    source PDF file
      \param start   start page (0-based)
      \param count   number of pages */
   err_info *insertPages (Pdfio *from, int start, int count);

   /** add an invisible layer of text to a page, so that its words can be
       searched for, selected and copied in a PDF viewer

      Each word is placed over where it is on the page's image, which is
      taken to fill the page as addPage() draws it. A page which has been
      turned with /Rotate is left alone.

      Use flush() to write the result.

      \param pagenum  page to add to (0-based)
      \param ocr      the words read from the page's image
      \returns error, or NULL if ok */
   err_info *addTextLayer (int pagenum, const OcrPage &ocr);

   /** \returns true if Paperman made the PDF, as its creator says */
   bool madeByPaperman (void) const { return _ours; }

   /** get the words which OCR read from a page, as putPageOcr() kept
       them with the page

      \param pagenum  page to look at (0-based)
      \param ocr      returns the words, empty if none were kept
      \returns error, or NULL if ok */
   err_info *getPageOcr (int pagenum, OcrPage &ocr);

   /** keep the words which OCR read from a page with it, in Paperman's own
       part of the page, and add them as an invisible layer of text, as
       addTextLayer() does. Use flush() to write the result

      \param pagenum  page to add to (0-based)
      \param ocr      the words read from the page's image
      \returns error, or NULL if ok */
   err_info *putPageOcr (int pagenum, const OcrPage &ocr);

   /** delete pages from a pdf file

      \param start   first page to delete
      \param count   number of pages to delete */
   err_info *deletePages (int start, int count);

   /** move pages from this file to the end of another, and write both

      The pages go in the order they are in here. Only the pages this file
      has are taken: a page number past its end is left out

      \param pages  a bit for each page, set for those to move
      \param to     file to put them in, as from create() or open()
      \param count  returns how many pages were moved
      \returns error, or NULL if ok */
   err_info *takePages (const QBitArray &pages, Pdfio *to, int &count);

   /** put back pages which takePages() moved to another file, each in the
       place it had, and write this file

      \param pages  the bits given to takePages()
      \param from   the file the pages were moved to
      \returns error, or NULL if ok */
   err_info *putBackPages (const QBitArray &pages, Pdfio *from);

   /** put the pages of a pdf file in a new order, and write it

      \param order  the old number of each page, in its new place, e.g.
                    {1, 0, 2} swaps the first two pages
      \returns error, or NULL if ok */
   err_info *reorderPages (const QVector<int> &order);

protected:
#ifdef CONFIG_use_poppler
   /** finds the given page

      \param pagenum    page number to find
      \param page       returns pointer to page
      \returns error if any, else NULL */
   err_info *find_page (int pagenum, std::unique_ptr<Poppler::Page> &page);
#endif

   /** looks up a page number in the PDF file to see if it consists
       solely of an image. If so, return the object containing that
       image and its dictionary. This function will ignore objects
       which have other drawing commands, or don't have a dictionary

       \param pagenum   page number to look for (0...n-1)
       \param dict      returns object dictionary if found
       \return pointer to object, or 0 if nothing suitable found */
   const PoDoFo::PdfObject *get_image_obj (int pagenum,
         const PoDoFo::PdfDictionary *&dict);

   const PoDoFo::PdfObject *get_xobject_image (const PoDoFo::PdfReference &ref,
      const PoDoFo::PdfDictionary *&dict);

   /** the font which the text layer uses, created on first use

      \returns the font's object */
   PoDoFo::PdfObject *text_font (void);

   const PoDoFo::PdfObject *get_thumbnail_obj (int pagenum,
         const PoDoFo::PdfDictionary *&dict);

   /** given an image dictionary, get the image details from it.

      We only support RGB images with 24bpp and grey images with 1 or 8bpp

      So for example CMYK images will return garbage

      \param dict    dictionary to look at
      \param width   returns image width
      \param height  returns image height
      \param bpp     returns bits per pixel (1, 8 or 24) */
   void get_image_details (const PoDoFo::PdfDictionary *dict, int &width, int &height,
         int &bpp) const;

   /** apply a page's /Rotate attribute to an extracted image

      PoDoFo's image extraction returns the raw embedded scan, which
      does not reflect the page's /Rotate attribute. This rotates the
      image to match what a PDF viewer would display.

      \param pagenum  page whose rotation to apply
      \param image    image to rotate
      \returns the rotated image */
   QImage apply_rotation (int pagenum, const QImage &image) const;

   /** cut an extracted image down to the page's /CropBox

      As with /Rotate, PoDoFo's image extraction takes no notice of it

      \param pagenum  page the image is from
      \param image    image of the page before it is rotated
      \returns the part of the image which is shown */
   QImage apply_crop (int pagenum, const QImage &image) const;

   /** the part of a page's image shown, as proportions of the image
       before it is rotated, measured from the top left

      \param pagenum  page the image is from
      \param image    size of the image
      \returns the part shown */
   QRectF shown_area (int pagenum, const QSize &image) const;

   /** get the size of the image which getImage() will extract for a page

      \param pagenum  page to look at
      \param size     returns the size of the image
      \returns true if a page's image is extracted, false if the page is
               drawn by poppler instead */
   bool extracted_size (int pagenum, QSize &size);

   /** returns the /Rotate value of a page, normalised to 0-359 */
   int page_rotation (int pagenum) const;

   err_info *make_error (const PoDoFo::PdfError &eCode);

private:
   PoDoFo::PdfMemDocument *_doc; //!< document handle

   //! the text layer's font in _doc, or nullptr if not created yet
   PoDoFo::PdfObject *_text_font = nullptr;
#ifdef CONFIG_use_poppler
   std::unique_ptr<Poppler::Document> _pop;
#endif
   QString _pathname;            //!< filename (full path)
   bool _ours = false;           //!< true if Paperman made the PDF
   };

