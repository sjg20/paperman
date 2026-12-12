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

   This file implmenents a JPEG file, which is just a single one page image.

   This is implemented using QT's built-in JPEG features (QImage).
*/

#include "file.h"

class Filejpegpage;

class Filejpeg : public File
   {
   Q_OBJECT
public:
   enum op_t {
      op_copy,
      op_move,
   };
   Filejpeg (const QString &dir, const QString &filename, Desk *desk);
   ~Filejpeg ();

   /*********** functions which the base class should implement **********/

   // load / save / create

   err_info *load (void) override;  // was desk->ensureMax

   err_info *reload (void) override;

   err_info *create (void) override;

   err_info *flush (void) override;

   err_info *remove (void) override;

   /** the file of each page, leaving out a page whose file has not been
       seen, or the stack's own file if it has no pages yet */
   virtual QStringList files (void) override;

   /** find the files of the other pages, which are named as the stack's
       own file is, with their own page numbers */
   virtual void gatherPages (void) override;

   bool claimFileAsNewPage (const QString &fname, QString &base_fname,
                            int pagenum) override;

   // accessing and changing metadata

   int pagecount (void) override;

   err_info *getPageTitle (int pagenum, QString &title) override;

   err_info *getAnnot (e_annot type, QString &text) override;

   err_info *putAnnot (QHash<int, QString> &updates) override;

   err_info *putEnvelope (QStringList &env) override;

   err_info *getPageText (int pagenum, QString &str) override;

   int getSize (void) override;

   err_info *renamePage (int pagenum, QString &name) override;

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

   err_info *transformPage (int pagenum, e_transform op) override;
   err_info *cropPage (int pagenum, const QRectF &area,
                       QByteArray &undo) override;
   err_info *uncropPage (int pagenum, const QByteArray &undo) override;

   err_info *addPage (const Filepage *mp, bool flush) override;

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
   err_info *load_annot (void);

   err_info *create_annot (void);

   e_annot fromTag (QString tag);

   QString toTag (e_annot annot);

   /** Check if a page number is valid. This returns an error unless the
     page is 0.

     \param pagenum  page number to check
     \return NULL if ok, else an error */
   err_info *checkPage (int pagenum);

   err_info *getPage (int pagenum, const Filejpegpage *&page);
   err_info *getPage (int pagenum, Filejpegpage *&page);

   /**
    * Add the given filename as a new page in this File
    *
    * If there is already a page in this position, this function ignores the
    * new page and the old filename remains the same.
    *
    * \param filename   Filename to add
    * \param pagenum    Page number to add it at (0..n-1)
    * \return true if OK, false if there was already a page there
    */
   bool addSubPage(const QString &filename, int pagenum);

   /**
    * Load the image for a page
    *
    * \param pagenum    Page number (0..n-1)
    * \param image      Returns image for the page
    * \return error, or 0 if OK
    */
   err_info *loadPage (int pagenum, QImage &image);

   err_info *setFilename (int pagenum, QString fname);

   err_info *copyOrMovePageFile (Filejpeg *src, int src_pagenum,
                                 int dst_pagenum, Filejpeg::op_t op,
                                 QString &dest_fname);

private:
   QString _page_title; /* Title of first (only) page */
   int _has_pagenum;    //!< true if the filename has an embedded page number
   QList<Filejpegpage *> _pages;
   QString _base_fname; //!< base filename for page (without ext and page num)
   int _base_pagenum;
   };

/**
 * A page that holds a single JPEG image
 */
class Filejpegpage : public Filepage
{
public:
   Filejpegpage (void);

   /*
    * Create a page with a filename
    *
    * Multiple JPEG files can be combined into a stack, and each file has a
    * separate filename, recorded here
    *
    * \param fname   Filename for this page
    */
   Filejpegpage (const QString &fname);
   ~Filejpegpage (void);

   /** compress the page */
   err_info *compress (void);

   /**
    * Load the JPEG into memory
    *
    * The filename is _filename, the directory is passed in so that we don't
    * have to store state from our parent.
    *
    * \param dir     Directory containing file
    * \return error, or 0 if none
    */
   err_info *load (const QString &dir);

   /**
    * Flash the JPEG to its file
    *
    * The filename is _filename, the directory is passed in so that we don't
    * have to store state from our parent.
    *
    * \param dir     Directory containing file
    * \return error, or 0 if none
    */
   err_info *flush (const QString &dir);

   /**
    * Get the image for this page
    *
    * \return JPEG image
    */
   const QImage &getImage () const;

   /**
    * Set the image for this page, replacing the old one
    *
    * \param image   New image for this page
    */
   void setImage (const QImage &image);

   /**
    * Write back the contents the page's file had before
    *
    * \param dir     Directory containing the page
    * \param data    What the file held
    * \return error, or NULL if ok
    */
   err_info *restore (const QString &dir, const QByteArray &data);

   /**
    * Return the uncompressed size of this image
    *
    * \return uncompressed data size
    */
   int size (void) const;

   QString pathname (const QString &dir) const;

   /** The filename of this page, empty for a placeholder standing in
    *  for a page whose file has not been seen */
   QString filename (void) const { return _filename; }

   void setFilename (const QString &fname);

   err_info *remove (const QString &dir) const;

private:
   QString _filename;   //!< Filename of this JPEG
   QImage _image;       //!< Image, if loaded
   bool _changed;       //!< true if the image has been changed
   };
