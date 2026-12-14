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


#include <QDebug>
#include <QFile>
#include <QTemporaryDir>

#include "imagetrim.h"
#include "filepdf.h"
#include "ocrpage.h"
#include "pdfio.h"



#define DPI 300.0



Filepdf::Filepdf (const QString &dir, const QString &filename, Desk *desk)
   : File (dir, filename, desk, Type_pdf)
   {
   _pdfio = 0;
   _released_pages = 1;
   }


Filepdf::~Filepdf ()
   {
   if (_pdfio)
      delete _pdfio;
   }

err_info *Filepdf::load (void)
   {
   if (!_pdfio)
      _pdfio = new Pdfio (_pathname);
   if (!_valid)
      {
      CALL (_pdfio->open ());
      _valid = true;
      }
   return NULL;
   }


err_info *Filepdf::reload (void)
   {
   if (_pdfio)
      {
      delete _pdfio;
      _pdfio = NULL;
      }
   _valid = false;
   return load ();
   }


  // was desk->ensureMax

/** create the file (on the filesystem). It doesn't need to be written to
      as we will call flush() later for that */
err_info *Filepdf::create (void)
   {
   if (!_pdfio)
      _pdfio = new Pdfio (_pathname);
   CALL (_pdfio->create ());

   // the document is in memory, so there is nothing for load() to open
   _valid = true;
   return NULL;
   }


err_info *Filepdf::flush (void)
   {
   _ocr_unsaved = false;
   return _pdfio->flush ();
   }


err_info *Filepdf::release (void)
   {
   /* both PoDoFo and poppler keep the file open, so drop them; load()
      creates a fresh Pdfio from the (possibly new) pathname */
   if (_pdfio)
      {
      _released_pages = _pdfio->numPages ();
      delete _pdfio;
      _pdfio = nullptr;
      }
   _valid = false;
   return NULL;
   }




err_info *Filepdf::remove (void)
   {
   //FIXME: perhaps this should be implemented by File
   // currently only works if the object is about to be destroyed
   QFile file (_dir + _filename);

   // a file which is held open cannot be removed on Windows
   release ();

   if (file.exists () && !file.remove ())
      return err_make (ERRFN, ERR_could_not_remove_file2,
                file.fileName ().toLatin1 ().constData(),
                file.errorString ().toLatin1 ().constData());
   return NULL;
   }


/* a PDF not opened yet, such as one still coming from a server, has
   nothing to read */
err_info *Filepdf::notOpen (void)
   {
   return err_make (ERRFN, ERR_file_not_loaded_yet1, qPrintable (_filename));
   }


int Filepdf::pagecount (void)
   {
   if (_pdfio)
      return _pdfio->numPages ();
   return _released_pages;
   }


// accessing and changing metadata

err_info *Filepdf::getPageTitle (int pagenum, QString &title)
   {
   if (!_pdfio)
      return notOpen ();
   return _pdfio->getPageTitle (pagenum, title);
   }




err_info *Filepdf::getAnnot (e_annot type, QString &text)
   {
   QString name = getAnnotName (type);

   if (!_pdfio)
      return notOpen ();
   return _pdfio->getAnnot (name, text);
   }




err_info *Filepdf::putAnnot (QHash<int, QString> &updates)
   {
   bool loaded = _pdfio && _valid;
   err_info *err = load ();

   // the PDF keeps the stack's details, though not the text OCR read
   for (auto it = updates.cbegin (); !err && it != updates.cend (); ++it)
      if (it.key () != Annot_ocr)
         err = _pdfio->putAnnot (getAnnotName ((e_annot)it.key ()),
                                 it.value ());
   if (!err)
      err = _pdfio->flush ();
   if (!loaded)
      release ();
   return err;
   }


err_info *Filepdf::putEnvelope (QStringList &)
   {
   return not_impl ();
   }


err_info *Filepdf::getStackProps (QMap<QString, QString> &props)
   {
   bool loaded = _pdfio && _valid;
   err_info *err;

   props.clear ();
   err = load ();
   if (!err)
      err = _pdfio->getStackProps (props);

   // one which was not in use goes back to that, so it is not held open
   if (!loaded)
      release ();
   return err;
   }


err_info *Filepdf::putStackProps (const QMap<QString, QString> &props)
   {
   bool loaded = _pdfio && _valid;
   err_info *err;

   CALL (propsCheck (props));
   err = load ();
   if (!err)
      err = _pdfio->putStackProps (props);
   if (!loaded)
      release ();
   return err;
   }


err_info *Filepdf::getDpi (int pagenum, QSize &dpi)
   {
   if (!_pdfio)
      return notOpen ();
   return _pdfio->getDpi (pagenum, dpi);
   }


err_info *Filepdf::getPageJpeg (int pagenum, QByteArray &jpeg)
   {
   if (!_pdfio)
      return notOpen ();
   return _pdfio->getPageJpeg (pagenum, jpeg);
   }


err_info *Filepdf::getPageProps (int pagenum,
                                 QMap<QString, QString> &props)
   {
   bool loaded = _pdfio && _valid;
   err_info *err;

   // a stack's cover is looked for before it is opened
   props.clear ();
   err = load ();
   if (!err)
      err = _pdfio->getPageProps (pagenum, props);

   // one which was not in use goes back to that, so it is not held open
   if (!loaded)
      release ();
   return err;
   }


err_info *Filepdf::putPageProps (int pagenum,
                                 const QMap<QString, QString> &props)
   {
   bool loaded = _pdfio && _valid;
   QMap<QString, QString> old;
   err_info *err;

   CALL (propsCheck (props));
   err = load ();

   // writing a PDF writes all of it, so leave it alone if nothing changes
   if (!err)
      err = _pdfio->getPageProps (pagenum, old);
   if (!err && props != old)
      {
      err = _pdfio->putPageProps (pagenum, props);
      if (!err)
         err = flush ();
      }
   if (!loaded)
      release ();
   return err;
   }


err_info *Filepdf::getPageText (int pagenum, QString &str)
   {
   if (!_pdfio)
      return notOpen ();
   return _pdfio->getPageText (pagenum, str);
   }


err_info *Filepdf::getPageOcr (int pagenum, OcrPage &page)
   {
   if (!_pdfio)
      return notOpen ();
   if (!_pdfio->madeByPaperman ())
      return File::getPageOcr (pagenum, page);
   return _pdfio->getPageOcr (pagenum, page);
   }


err_info *Filepdf::putPageOcr (int pagenum, const OcrPage &page)
   {
   if (!_pdfio)
      return notOpen ();
   CALL (_pdfio->putPageOcr (pagenum, page));
   _ocr_unsaved |= !page.isEmpty ();
   return NULL;
   }


err_info *Filepdf::flushOcr (void)
   {
   return _ocr_unsaved ? flush () : NULL;
   }




/** gets the total size of a file in bytes. this should include data not
      yet flushed to the filesystem */
int Filepdf::getSize (void)
   {
   return _size;
   }




err_info *Filepdf::renamePage (int pagenum, QString &name)
   {
   if (!_pdfio)
      return notOpen ();
   CALL (_pdfio->putPageTitle (pagenum, name));
   return flush ();
   }


err_info *Filepdf::putPageTitles (const QMap<int, QString> &titles)
   {
   if (!_pdfio)
      return notOpen ();

   // writing a PDF writes all of it, so do so once for them all
   for (auto it = titles.cbegin (); it != titles.cend (); ++it)
      CALL (_pdfio->putPageTitle (it.key (), it.value ()));
   return titles.isEmpty () ? NULL : flush ();
   }


err_info *Filepdf::getPageTime (int pagenum, QDateTime &when)
   {
   if (!_pdfio)
      return notOpen ();
   CALL (_pdfio->getPageTime (pagenum, when));

   // a PDF from elsewhere records none
   return when.isValid () ? NULL : not_impl ();
   }


err_info *Filepdf::putPageTimes (const QMap<int, QDateTime> &times)
   {
   if (!_pdfio)
      return notOpen ();
   for (auto it = times.cbegin (); it != times.cend (); ++it)
      CALL (_pdfio->putPageTime (it.key (), it.value ()));
   return times.isEmpty () ? NULL : flush ();
   }


err_info *Filepdf::cropPage (int pagenum, const QRectF &area, QByteArray &undo)
   {
   QRectF keep = area;

   undo.clear ();
   CALL (load ());
   if (area.isNull ())
      {
      QImage image;
      QSize size, trueSize;
      int bpp;

      CALL (getImage (pagenum, false, image, size, trueSize, bpp, false));

      QRect rect = Imagetrim::cropRect (image, area);

      if (rect.isNull ())
         return NULL;
      keep = Imagetrim::rectToArea (image.size (), rect);
      }
   if (keep == QRectF (0, 0, 1, 1))
      return NULL;
   return _pdfio->cropPage (pagenum, keep, undo);
   }


err_info *Filepdf::uncropPage (int pagenum, const QByteArray &undo)
   {
   CALL (load ());
   return _pdfio->uncropPage (pagenum, undo);
   }


err_info *Filepdf::transformPage (int pagenum, e_transform op)
   {
   int degrees;

   switch (op)
      {
      case Transform_rotate90 :
         degrees = 90;
         break;
      case Transform_rotate180 :
         degrees = 180;
         break;
      case Transform_rotate270 :
         degrees = 270;
         break;
      default :
         // mirroring cannot be expressed with the page /Rotate key
         return not_impl ();
      }
   CALL (load ());
   return _pdfio->rotatePage (pagenum, degrees);
   }


err_info *Filepdf::getImageInfo (int pagenum, QSize &size,
      QSize &true_size, int &bpp, int &image_size, int &compressed_size,
      QDateTime &timestamp)
   {
   if (!_pdfio)
      return NULL;
   CALL (_pdfio->getImageSize (pagenum, false, size, bpp));
   true_size = size;
   image_size = size.width () * size.height () * bpp / 8;
   compressed_size = -1;

   // a page's own time where Paperman recorded it, else the file's
   QDateTime when;

   timestamp = !_pdfio->getPageTime (pagenum, when) && when.isValid ()
               ? when : _timestamp;
   return NULL;
   }


err_info *Filepdf::getPreviewInfo (int pagenum, QSize &size, int &bpp)
   {
   if (!_pdfio)
      return notOpen ();
   return _pdfio->getImageSize (pagenum, true, size, bpp);
   }


// image related
QPixmap Filepdf::pixmap (bool recalc)
   {
   err_info *err = NULL;

   if (recalc)
      err = getPreviewPixmap (_pagenum, previewPixmap (), false);
   return err || previewPixmap ().isNull () ? unknownPixmap ()
      : previewPixmap ();
   }


err_info *Filepdf::getPreviewPixmap (int pagenum, QPixmap &pixmap, bool blank)
   {
   QImage image;

   if (!_pdfio)
      return notOpen ();
   CALL (_pdfio->getImage (_filename, pagenum, image, DPI / 24, DPI / 24, true));
   if (blank)
      colour_image_for_blank (image);
   pixmap = QPixmap::fromImage(image);
//    qDebug () << "pixmap" << pixmap.width () << pixmap.height ();
   return NULL;
   }


err_info *Filepdf::getImage (int pagenum, bool,
            QImage &image, QSize &size, QSize &trueSize, int &bpp, bool blank)
   {
   if (!_pdfio)
      return notOpen ();

   /* a page which is only an image is drawn at that image's resolution,
      where PoDoFo cannot give the image itself, as with a JPEG under
      PoDoFo 1.x, so that it comes out the size it is; others at ours */
   QSize dpi;
   double xres = DPI, yres = DPI;

   if (!_pdfio->getDpi (pagenum, dpi) && dpi.width () > 0
       && dpi.height () > 0)
      {
      xres = dpi.width ();
      yres = dpi.height ();
      }
   CALL (_pdfio->getImage (_filename, pagenum, image, xres, yres, false));
   if (blank)
      colour_image_for_blank (image);
   trueSize = size = image.size ();
   bpp = image.depth ();
//    qDebug () << "pixmap" << pixmap.width () << pixmap.height ();
   return NULL;
   }






// operations on files

err_info *Filepdf::addPage (const Filepage *mp, bool do_flush)
   {
   CALL (_pdfio->addPage (mp));
   if (do_flush)
      CALL (flush ());
   return NULL;
   }


err_info *Filepdf::addPageJpeg (const QByteArray &jpegData, int width,
                                int height, bool colour, const QSize &dpi)
   {
   return _pdfio->addPageJpeg (jpegData, width, height, colour, dpi);
   }




/* somewhere to keep the pages taken from a PDF, which PoDoFo writes to
   a file of their own */
static err_info *pages_file (QTemporaryDir &tmp, QString &path)
   {
   if (!tmp.isValid ())
      return err_make (ERRFN, ERR_could_not_create_directory1,
                       qPrintable (tmp.path ()));
   path = tmp.filePath ("pages.pdf");
   return NULL;
   }


err_info *Filepdf::removePages (QBitArray &pages,
      QByteArray &del_info, int &count)
   {
   QTemporaryDir tmp;
   QString path;

   /* the pages removed are kept as a PDF of their own, so that
      restorePages() can put them back as they were */
   CALL (load ());
   CALL (pages_file (tmp, path));

   Pdfio taken (path);

   CALL (taken.create ());
   CALL (_pdfio->takePages (pages, &taken, count));

   QFile in (path);

   del_info.clear ();
   if (count)
      {
      if (!in.open (QIODevice::ReadOnly))
         return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (path));
      del_info = in.readAll ();
      }
   if (_pagenum >= pagecount ())
      _pagenum = qMax (0, pagecount () - 1);
   return NULL;
   }




err_info *Filepdf::restorePages (QBitArray &pages,
   QByteArray &del_info, int )
   {
   QTemporaryDir tmp;
   QString path;

   if (del_info.isEmpty ())
      return NULL;
   CALL (load ());
   CALL (pages_file (tmp, path));

   QFile out (path);

   if (!out.open (QIODevice::WriteOnly)
       || out.write (del_info) != del_info.size ())
      return err_make (ERRFN, ERR_failed_to_write_bytes1,
                       (int)del_info.size ());
   out.close ();

   Pdfio taken (path);

   CALL (taken.open ());
   return _pdfio->putBackPages (pages, &taken);
   }




err_info *Filepdf::unstackPages (int pagenum, int pagecount, bool remove,
            File *fdest)
   {
   Filepdf *dest = (Filepdf *)fdest;

   CALL (dest->_pdfio->insertPages (_pdfio, pagenum, pagecount));

   // now remove from src file if required
   if (remove)
      CALL (_pdfio->deletePages (pagenum, pagecount));

   return NULL;
   }




err_info *Filepdf::reorderPages (const QVector<int> &order)
   {
   CALL (checkOrder (order));
   CALL (_pdfio->reorderPages (order));
   _pagenum = order.indexOf (_pagenum);
   return NULL;
   }


err_info *Filepdf::stackStack (File *fsrc)
   {
   Filepdf *src = (Filepdf *)fsrc;
   int before = _pdfio->numPages ();
   int at = qBound (0, _pagenum, before);

   CALL (_pdfio->appendFrom (src->_pdfio));

   // they are at the end: move them to before the page shown
   int total = _pdfio->numPages ();
   QVector<int> order;

   if (at == before || total == before)
      return NULL;
   for (int pagenum = 0; pagenum < at; pagenum++)
      order << pagenum;
   for (int pagenum = before; pagenum < total; pagenum++)
      order << pagenum;
   for (int pagenum = at; pagenum < before; pagenum++)
      order << pagenum;
   return _pdfio->reorderPages (order);
   }




err_info *Filepdf::duplicate (File *&, File::e_type, const QString &,
      int, Operation &, bool &supported)
   {
   supported = false;
   return NULL;
   }




