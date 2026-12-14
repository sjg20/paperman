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
   File:       filepdfx.h
   Started:    26/6/09

   This file implmenents a PDF stack, which is just a PDF file containing a set
   of scanned images and other information.

   Unfortunately we have had to use two different libraries here:

      Poppler  - for rendering PDF
      PoDoFo   - for fiddling with it

   So we have done this by creating a new pdfio layer which handles this.
   Putting all this code into filepdf would be too ugly. Perhaps one day
   the libraries will join and we can do that
*/

#include "file.h"


class Pdfio;


class Filepdf : public File
   {
   Q_OBJECT
public:
   Filepdf (const QString &dir, const QString &filename, Desk *desk);
   ~Filepdf ();

   /*********** functions which the base class should implement **********/

   // load / save / create

   err_info *load (void) override;  // was desk->ensureMax

   err_info *reload (void) override;

   err_info *create (void) override;

   err_info *flush (void) override;

   err_info *release (void) override;

   err_info *remove (void) override;


   // accessing and changing metadata

   int pagecount (void) override;

   err_info *getPageTitle (int pagenum, QString &title) override;

   err_info *getAnnot (e_annot type, QString &text) override;

   err_info *putAnnot (QHash<int, QString> &updates) override;

   err_info *putEnvelope (QStringList &env) override;

   err_info *getStackProps (QMap<QString, QString> &props) override;

   /** keeps them in the PDF itself, which is written again in full */
   err_info *putStackProps (const QMap<QString, QString> &props) override;
   err_info *getDpi (int pagenum, QSize &dpi) override;

   //! a page which is only a JPEG, shown whole, gives that JPEG
   err_info *getPageJpeg (int pagenum, QByteArray &jpeg) override;
   err_info *getPageProps (int pagenum,
                           QMap<QString, QString> &props) override;
   err_info *putPageProps (int pagenum,
                           const QMap<QString, QString> &props) override;

   err_info *getPageText (int pagenum, QString &str) override;

   /** a PDF which Paperman made gives the words kept with the page;
       any other cannot keep them, so as to leave other PDFs alone */
   err_info *getPageOcr (int pagenum, OcrPage &page) override;

   /** adds the words as an invisible layer of text on the page, so the
       PDF can be searched, and keeps them with the page; the change is
       written by flush() or flushOcr() */
   err_info *putPageOcr (int pagenum, const OcrPage &page) override;

   err_info *flushOcr (void) override;

   int getSize (void) override;

   err_info *renamePage (int pagenum, QString &name) override;
   err_info *putPageTitles (const QMap<int, QString> &titles) override;

   //! a page's time, if Paperman recorded it in the PDF
   err_info *getPageTime (int pagenum, QDateTime &when) override;
   err_info *putPageTimes (const QMap<int, QDateTime> &times) override;

   err_info *transformPage (int pagenum, e_transform op) override;
   err_info *cropPage (int pagenum, const QRectF &area,
                       QByteArray &undo) override;
   err_info *uncropPage (int pagenum, const QByteArray &undo) override;

   err_info *getImageInfo (int pagenum, QSize &size,
         QSize &true_size, int &bpp, int &image_size, int &compressed_size,
         QDateTime &timestamp) override;

   err_info *getPreviewInfo (int pagenum, QSize &Size, int &bpp) override;



   // image related
   QPixmap pixmap (bool recalc = false) override;

   err_info *getPreviewPixmap (int pagenum, QPixmap &pixmap,
                               bool blank) override;

   err_info *getImage (int pagenum, bool do_scale,
       QImage &image, QSize &Size, QSize &trueSize, int &bpp,
       bool blank) override;


   // operations on files

   err_info *addPage (const Filepage *mp, bool flush) override;

   err_info *addPageJpeg (const QByteArray &jpegData, int width,
                          int height, bool colour,
                          const QSize &dpi = QSize ()) override;

   bool supportsJpeg () override { return true; }

   err_info *removePages (QBitArray &pages,
         QByteArray &del_info, int &count) override;

   err_info *restorePages (QBitArray &pages,
      QByteArray &del_info, int count) override;

   virtual err_info *reorderPages (const QVector<int> &order) override;

   err_info *unstackPages (int pagenum, int pagecount, bool remove,
       File *dest) override;

   err_info *stackStack (File *src) override;

   err_info *duplicate (File *&fnew, File::e_type type, const QString &uniq,
      int odd_even, Operation &op, bool &supported) override;


   /*********** end of functions which the base class should implement ******/

private:
   //! the error for reading a PDF which has not been opened yet
   err_info *notOpen (void);

   Pdfio *_pdfio;
   int _released_pages;  //!< page count remembered across release()
   bool _ocr_unsaved = false;  //!< true if words are not yet written
   };
