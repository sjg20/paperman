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
   File:       file.h
   Started:    26/6/09

   This file contains information about a single file on the desktop.
   It could potentially also hold information about a directory of files
   that are shown as a single stack on the desktop, if that file format
   didn't support multiple images.
*/


#ifndef __file_h
#define __file_h


#include <functional>

#include <QBitArray>
#include <QDateTime>
#include <QImage>
#include <QMap>
#include <QObject>

#include "imageadjust.h"
#include <QPair>
#include <QPoint>
#include <QPixmap>

#include <optional>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QVector>


#include "err.h"


class OcrPage;
class QTextStream;

class Desk;
class Operation;
class Filepage;
class Paperstack;


/** information about a single file on the desktop */

class File : public QObject
   {
   Q_OBJECT

public:
   /** file types we support. Each of these has a subclass Filexxx. If you
       want to implement multiple image types within a type, consider
       subtype instead of creating a new type */
   enum e_type
      {
      Type_other,     // generic file
      Type_max,      // max file
      Type_pdf,      // pdf file
//       Type_tiff,     // tiff file  (to be implemented)
      Type_jpeg,     // JPEG file  (to be implemented)
//       Type_djvu,     // djvu file  (to be implemented)
      // other?

      Type_count     // numer of types
      };

   File (const QString &dir, const QString &fname, Desk *desk, e_type type);
   File (File *orig, Desk *new_desk);
   ~File ();

   //! given a filename, deduce its type from its extension
   static e_type typeFromName (const QString &fname);

   /** whether a stack can be put into another: this takes one of its own
       type, or if it is a .max or a PDF, one of another, which is converted

      \param dest   the filename of the stack which gets the pages
      \param fname  the filename of the other */
   static bool canJoin (const QString &dest, const QString &fname);

   /**
    * Decode the base and page number from a filename
    *
    * This decodes filenames of the form <base>_p<page>.<ext>
    *
    * The _p is a sign that there is an embedded page number. Note that <page>
    * goes from 1..n, but we subtract one to return a proper 0-based value.
    *
    * \param fname      Filename to process
    * \param base       Returns base filename <base>
    * \param pagenum    Returns decoded page number (0..n-1)
    * \param ext        Returns extension without the '.', e.g. ("JPEG")
    * \return true if a page number was decoded, false if not
    */
   static bool decodePageNumber (const QString &fname, QString &base,
                                 int &pagenum, QString &ext);

   /**
    * Create a new filename which encodes the given page number
    *
    * The extension is taken from the file type.
    *
    * \param base       Base filename
    * \param pagenum    Page number to encode (0..n-1)
    * \return encoded filename
    */
   QString encodePageNumber (const QString &base, int pagenum);

   void setup (void);

   // annotation types

   enum e_annot
      {
      Annot_author,
      Annot_title,
      Annot_keywords,
      Annot_notes,
      Annot_ocr,

      Annot_count,
      Annot_none = Annot_count
      };

   // envelope types
   enum e_env
      {
      Env_from,      //!< username / group/ device this came from, e.g sglass
      Env_to,        //!< usernames / groups this is addressed to , e.g sglass,admin
      Env_subject,   //!< subject of file
      Env_notes,     //!< notes attached by sender

      Env_count
      };

   static File *createFile (const QString &dir, const QString fname,
         Desk *desk, e_type type);

   static Filepage *createPage (e_type type);

   /** bring along what is kept with pages, to another file, where both
       files can keep it: what OCR read, for which a PDF gets a text
       layer, the pages' properties and their titles

      \param fnew    the file to copy to, holding the pages
      \param pages   each page copied, as a (from, to) pair of page
                     numbers
      \returns error, or NULL if ok */
   err_info *copyPageDataTo (File *fnew,
                             const QList<QPair<int, int>> &pages);

   /** copy what the stack holds as a whole to another file: its title,
       author, keywords and notes, and its own properties. What the other
       file cannot keep is left out

      \param fnew    the file to copy to
      \returns error, or NULL if ok */
   err_info *copyStackDataTo (File *fnew);

   err_info *copyTo (File *fnew, int odd_even, Operation &op, bool verbose = false,
                     int first_page = 0, int last_page = -1);

   /** add a single image to a destination file as a new page, using JPEG
       encoding when the target supports it and a raw page otherwise

      \param fnew          destination file
      \param image         image to add (may be modified in place to reduce
                           its depth)
      \param bpp           bits per pixel of the source image
      \param out_page_num  zero-based page number, used to name the page
      \param dpi           dots per inch across and down, empty if not known
      \returns error, or NULL if none */
   err_info *addImageAsPage (File *fnew, QImage &image, int bpp,
                             int out_page_num, const QSize &dpi = QSize ());

   /** cut off what a page's image has beyond the width of the page, such
       as the padding of each line of a black-and-white page in a .max to
       a multiple of 32 pixels

      \param image  the image, changed in place
      \param size   the size of the page, as getImage() gives it */
   static void trimPadding (QImage &image, const QSize &size);

   /** work out the reading order for unfolding a saddle-stitched booklet

      Each scanned page holds two booklet pages side by side, so a booklet
      of 'numImages' scanned pages unfolds to 2 * numImages pages. The
      outermost scanned page carries the last and first pages, the next the
      second and second-to-last, and so on, alternating which half is the
      lower page number as the scan moves from the outer to the inner sheets.

      \param numImages  number of scanned pages (sheet sides)
      \returns a vector of 2 * numImages entries in final reading order; each
               entry gives the source scanned-page index and whether to take
               its left half (true) or right half (false) */
   static QVector<QPair<int, bool> > bookletOrder (int numImages);

   /** unfold a saddle-stitched booklet into sequential pages

      The pages of this file are taken as the sides of a booklet, each holding
      two pages side by side. They are split down the middle and reordered into
      normal reading order in a new stack on the desk.

      \param op    operation for progress tracking
      \param fnew  returns the new file
      \returns error, or NULL if none */
   err_info *unfoldBooklet (Operation &op, File *&fnew);

   /** unfold a booklet, as unfoldBooklet() does, into a new .max file

      \param pathname  the new file
      \param op        operation for progress tracking
      \param fnew      returns the new file
      \param desk      the desk the new file is for, or nullptr
      \returns error, or NULL if none */
   err_info *unfoldBookletTo (const QString &pathname, Operation &op,
                              File *&fnew, Desk *desk = nullptr);

#ifndef QT_NO_WIDGETS
   /** copy pages to a new file, applying an image adjustment to each page

      \param fnew     destination file
      \param op       operation for progress tracking
      \param adjust   which adjustment to apply
      \returns error, or NULL if none */
   err_info *copyToAdjusted (File *fnew, Operation &op,
                             ImageAdjust::e_adjust adjust);

   /** result of processing a single page in parallel */
   struct PageResult
      {
      Filepage *fp;     //!< compressed page, ready for addPage()
      QImage image;     //!< processed image (kept alive for fp's raw data ref)
      QByteArray jpeg;  //!< JPEG-encoded data (used instead of fp for PDF output)
      int width;        //!< image width (for JPEG path)
      int height;       //!< image height (for JPEG path)
      bool colour;      //!< true if colour image (for JPEG path)
      err_info *err;    //!< error, or NULL
      };

   /** callback for processing a page image; may modify image in place */
   typedef std::function<void (QImage &image, int pagenum)> page_func;

   /** process all pages in parallel using one File reader per thread

      Each worker thread opens its own File instance to read and decompress
      pages independently.  The callback is applied to each page image, then
      the result is compressed into a Filepage.  Only the final addPage()
      calls happen on the calling thread.

      \param fnew      destination file
      \param op        operation for progress tracking
      \param func      callback applied to each page image
      \param quality   JPEG quality for PDF output (1-100, default 75)
      \returns error, or NULL if none */
   err_info *processPages (File *fnew, Operation &op, page_func func,
                           int quality = 75);

   /** duplicate this file with an image adjustment applied, creating a new
       stack on the same desk

      \param adjust   which adjustment to apply
      \param op       operation for progress tracking
      \param fnew     returns the new file
      \returns error, or NULL if none */
   err_info *duplicateAdjusted (ImageAdjust::e_adjust adjust, Operation &op,
                                File *&fnew);
#endif  // QT_NO_WIDGETS

   /** converts a name into an e_env value */
   static e_env envFromName (const QString &name);

   /** converts an e_env value into a name */
   static QString envToName (e_env env);

   /*********** functions which the base class should implement **********/
public:
   // load / save / create
   virtual err_info *load (void) = 0;  // was desk->ensureMax

   /** Discard any parsed state and read the file from disk again.
       Used when the underlying bytes have changed under us, e.g. a
       remote file's cached copy was refreshed from the server.  The
       default is a plain load(), for types which keep no parsed
       state. */
   virtual err_info *reload (void) { return load (); }

   /** create the file (on the filesystem). It doesn't need to be written to
       as we will call flush() later for that */
   virtual err_info *create (void) = 0;

   virtual err_info *flush (void) = 0;

   /** drop any handles held open on the file, so that it can be renamed
       or replaced. Windows refuses to rename a file which is open. The
       next access reopens the file, so the object stays usable */
   virtual err_info *release (void) { return NULL; }

   virtual err_info *remove (void) = 0;

   /**
    * Check if this filename belongs within the existing file
    *
    * This handles the case where we see additional pages for an existing
    * File, for those File types which don't support multiple pages such as
    * JPEG. We look for a page marker
    *
    * If found, then the file is added as a new page
    *
    * \param fname           Filename of the file to check
    * \param base_fname      Filename to check (stripped of ext and page number)
    * \param pagenum         Page number for file (0..n-1)
    * \return true if found, false if not
    */
   virtual bool claimFileAsNewPage (const QString &fname, QString &base_fname,
                                    int pagenum);

   // accessing and changing metadata

   virtual int pagecount (void) = 0;

   virtual err_info *getPageTitle (int pagenum, QString &title) = 0;

   virtual err_info *getAnnot (e_annot type, QString &text)= 0;

   virtual err_info *putAnnot (QHash<int, QString> &updates) = 0;

   virtual err_info *putEnvelope (QStringList &env) = 0;

   virtual err_info *getPageText (int pagenum, QString &str) = 0;

   /** what was read from a page by OCR, kept with the page

      \param pagenum  the page, from 0
      \param page     returns what was read, empty if the page has not
                      been read
      \returns error, or NULL if ok; a file type which cannot keep it
               returns an error */
   virtual err_info *getPageOcr (int pagenum, OcrPage &page);

   /** get the resolution a page was scanned at, in dots per inch, across
       and down as the page is stored

      \returns error, or NULL if ok; a file type which does not record it
               returns an error */
   virtual err_info *getDpi (int pagenum, QSize &dpi);

   /** get a page's image as the JPEG file which the file keeps it as, so
       that it can be copied without being decoded and encoded again

      \param pagenum  the page, from 0
      \param jpeg     returns the JPEG file's bytes
      \returns error, or NULL if ok; a page which is not kept as a single
               JPEG, or a file type which does not keep pages that way,
               returns an error */
   virtual err_info *getPageJpeg (int pagenum, QByteArray &jpeg);

   /** check that a JPEG can go into another file as it is, being 8 bits
       deep with either one component (grey) or three (colour)

      \param jpeg    the JPEG file's bytes
      \param size    returns its size in pixels
      \param colour  returns true if it is in colour
      \returns true if it is such a JPEG */
   static bool jpegInfo (const QByteArray &jpeg, QSize &size, bool &colour);

   /** get a page as the JPEG which the file keeps it as, if that can go
       into another file as it is: grey or colour, and the size of the page

      \param pagenum  the page, from 0
      \param jpeg     returns the JPEG file's bytes
      \param size     returns its size in pixels
      \param colour   returns true if it is in colour
      \returns true if the page can be copied as this JPEG */
   bool pageAsJpeg (int pagenum, QByteArray &jpeg, QSize &size, bool &colour);

   /** the text of a page, however the file keeps it: the words which OCR
       read from it, or else the text the file itself has for it, such as
       a PDF's. Anything which wants what a page says should ask this, as
       getPageText() alone leaves out a page's words

      \param pagenum  the page, from 0
      \returns the text, with no space around it; empty if the page has
               none, or it cannot be read */
   QString textOfPage (int pagenum);

   /** keep what was read from a page by OCR with the page

      \param pagenum  the page, from 0
      \param page     what was read, or an empty page to forget it
      \returns error, or NULL if ok */
   virtual err_info *putPageOcr (int pagenum, const OcrPage &page);

   /** write out what putPageOcr() was given, for a file which holds it
       until then, since writing it is slow; others have written it already

      \returns error, or NULL if ok */
   virtual err_info *flushOcr (void) { return NULL; }

   /** a page's properties, kept with the page as text, one 'key=value'
       line for each

      A page's crop, which getPageCrop() gives, is not among them, and
      putPageProps() leaves it as it is

      \param pagenum  the page, from 0
      \param props    returns the properties, empty if the page has none
      \returns error, or NULL if ok; a file type which cannot keep them
               returns an error */
   virtual err_info *getPageProps (int pagenum,
                                   QMap<QString, QString> &props);

   /** keep a page's properties with the page, in place of any it has

      Each key is a plain identifier: one which is empty or holds '=', a
      line feed or a carriage return is rejected, as is a value holding
      a line feed or a carriage return, and nothing is written

      \param pagenum  the page, from 0
      \param props    the properties, or an empty map to remove them
      \returns error, or NULL if ok */
   virtual err_info *putPageProps (int pagenum,
                                   const QMap<QString, QString> &props);

   /** the stack's own properties, kept in its file as text, one
       'key=value' line for each. They belong to the stack as a whole, not
       to any page, so stay with it however its pages change

      \param props    returns the properties, empty if the stack has none
      \returns error, or NULL if ok; a file type which cannot keep them
               returns an error */
   virtual err_info *getStackProps (QMap<QString, QString> &props);

   /** keep the stack's own properties in its file, in place of any it has

      The keys and values are limited as for putPageProps()

      \param props    the properties, or an empty map to remove them
      \returns error, or NULL if ok */
   virtual err_info *putStackProps (const QMap<QString, QString> &props);

   /** gets the total size of a file in bytes. this should include data not
       yet flushed to the filesystem */
   virtual int getSize (void) = 0;

   virtual err_info *renamePage (int pagenum, QString &name) = 0;

   /** give several pages titles, as renamePage() does for each, writing
       the file once where it can

      \param titles   the title for each page, by page from 0
      \returns error, or NULL if ok */
   virtual err_info *putPageTitles (const QMap<int, QString> &titles);

   /** get when a page was scanned or added, as the file records it

      \param pagenum  the page, from 0
      \param when     returns the time
      \returns error, or NULL if ok; a file which does not record it for
               the page returns an error */
   virtual err_info *getPageTime (int pagenum, QDateTime &when);

   /** record when several pages were scanned or added, writing the file
       once

      \param times    the time for each page, by page from 0
      \returns error, or NULL if ok; a file type which cannot record it
               returns an error */
   virtual err_info *putPageTimes (const QMap<int, QDateTime> &times);

   /** transformations which can be applied to a page image */
   enum e_transform
      {
      Transform_rotate90,     //!< rotate 90 degrees clockwise
      Transform_rotate180,    //!< rotate 180 degrees
      Transform_rotate270,    //!< rotate 90 degrees anticlockwise
      Transform_hflip,        //!< mirror left to right
      Transform_vflip         //!< mirror top to bottom
      };

   /** returns the transform which undoes the given one */
   static e_transform transformInverse (e_transform op);

   /** the wire name of a transform, e.g. "rotate90", used by the
       client/server transform API */
   static QString transformName (e_transform op);

   /** parse a wire transform name back to an enum

      \param name  one of rotate90/rotate180/rotate270/hflip/vflip
      \param op    returns the transform on success
      \returns true if the name is recognised */
   static bool transformFromName (const QString &name, e_transform &op);

   /** the wire name of an annotation type, used in the server's
       annotations API: author/title/keywords/notes/ocr */
   static QString annotWireName (e_annot type);

   /** parse a wire annotation name back to an enum

      \param name  one of author/title/keywords/notes/ocr
      \param type  returns the type on success
      \returns true if the name is recognised */
   static bool annotFromWireName (const QString &name, e_annot &type);

   /** apply a transform to an image */
   static QImage transformImage (const QImage &image, e_transform op);

   /** transform the image of a page, modifying the file

      \param pagenum  page to transform
      \param op       transformation to apply
      \returns error, or NULL if ok */
   virtual err_info *transformPage (int pagenum, e_transform op) = 0;

   /** crop a page, modifying the file

      \param pagenum  page to crop
      \param area     the part to keep, as proportions of the page, or a
                      null rectangle to fit the page's content
      \param undo     returns what uncropPage() needs to put it back; left
                      empty if the page did not need to change
      \returns error, or NULL if ok */
   virtual err_info *cropPage (int pagenum, const QRectF &area,
                               QByteArray &undo);

   /** put back a page as it was before cropPage()

      Later changes to the page must be undone first

      \param pagenum  page to put back
      \param undo     what cropPage() returned
      \returns error, or NULL if ok */
   virtual err_info *uncropPage (int pagenum, const QByteArray &undo);

   /** crop a page afresh: show a part of the whole page, in place of any
       crop it has, which may show more of it than it does now. Undo
       with uncropPage()

      \param pagenum  page to crop
      \param area     the part to show, as proportions of the whole page,
                      or a null rectangle to show all of it
      \param undo     returns what uncropPage() needs to put it back; left
                      empty if the page did not need to change
      \returns error, or NULL if ok; a file type which does not keep the
               whole page when it is cropped returns an error */
   virtual err_info *recropPage (int pagenum, const QRectF &area,
                                 QByteArray &undo);

   /** the part of a page which is shown, where the file keeps the page
       whole and crops it each time it is drawn, as a .max file does

      \param pagenum  the page
      \param rect     returns the part shown, in the pixels of the whole
                      image, or a null rectangle if the page is shown
                      whole
      \returns error, or NULL if ok; a file type which does not keep
               pages this way returns an error */
   virtual err_info *getPageCrop (int pagenum, QRect &rect);

   /** read a page's image whole, without the crop getPageCrop() gives

      The arguments are as for getImage()
      \returns error, or NULL if ok; a file type which does not keep
               pages whole returns an error */
   virtual err_info *getWholeImage (int pagenum, QImage &image, QSize &Size,
                                    QSize &trueSize, int &bpp);

   /** crop a page, or every page

      If a page cannot be cropped, those done so far are put back

      \param pagenum  page to crop, or -1 for every page
      \param area     as for cropPage(), or for recropPage() if @p whole
      \param undo     returns what uncropPages() needs to put them back
      \param whole    true to crop each page afresh, with recropPage()
      \returns error, or NULL if ok */
   err_info *cropPages (int pagenum, const QRectF &area, QByteArray &undo,
                        bool whole = false);

   /** put back the pages changed by cropPages()

      \param undo   what cropPages() returned
      \returns error, or NULL if ok */
   err_info *uncropPages (const QByteArray &undo);

   virtual err_info *getImageInfo (int pagenum, QSize &size,
         QSize &true_size, int &bpp, int &image_size, int &compressed_size,
         QDateTime &timestamp) = 0;

   virtual err_info *getPreviewInfo (int pagenum, QSize &Size, int &bpp) = 0;




   // image related
   virtual QPixmap pixmap (bool recalc = false) = 0;

   /** Inject a precomputed thumbnail.  Used by Desktopmodel when the
    *  backend renders thumbnails asynchronously (e.g. RemoteBackend
    *  via /thumbnail) so that subclasses which don't compute their
    *  own pixmap (Fileother) can display the supplied one. */
   void setThumbnail(const QPixmap &pix) { _pixmap = pix; }

   //! true if this file has an image to show, made or supplied
   bool hasImage(void) const { return _pixmap && !_pixmap->isNull(); }

   /** True once this session has fetched or revalidated the remote
    *  content behind this file and parsed it.  Meaningless for a
    *  local desk.  See Desktopmodel::ensureContent(). */
   bool remoteChecked () const { return _remoteChecked; }
   void setRemoteChecked (bool checked) { _remoteChecked = checked; }

   /** The page count the server's listing gives for a remote stack,
    *  which is all that is known of it before any of it is fetched;
    *  0 if the server did not say */
   int listedPagecount () const { return _listedPagecount; }
   void setListedPagecount (int count) { _listedPagecount = count; }

   /** The titles of the stack's pages from the server's listing, by page
       from 0, shown until the stack is read. Setting them forgets the
       size measured for the pages' titles, which may differ */
   void setListedTitles (const QMap<int, QString> &titles);

   //! true if the server's listing gave the titles of the stack's pages
   bool titlesListed () const { return _titlesListed; }

   /** what the server's listing says of the stack, which changes when
       the stack does, such as its time and size; empty if not listed */
   const QString &listedVersion () const { return _listedVersion; }
   void setListedVersion (const QString &version) { _listedVersion = version; }

   /** true for a stack of a folder on a server which is only here so far,
       as one being scanned, until the server has it */
   bool localOnly () const { return _localOnly; }
   void setLocalOnly (bool local) { _localOnly = local; }

   /** The page count as far as it is known: the stack's own once it has
    *  been read, else the server's listing of it */
   int knownPagecount ()
      {
      int count = pagecount ();

      return count ? count : _listedPagecount;
      }

   /** returns the preview image for a particular page.

     If 'blank' then the image should be returned blank, either by using
     colour_image_for_blank() or setting the palette.

      \param pagenum    page number within stack
      \param pixmap     returns pixmap
      \param do_scale always false, not used (TODO: remove?)
      \param blank      true to show image as 'blank'
      \returns error, or NULL if none */
   virtual err_info *getPreviewPixmap (int pagenum, QPixmap &pixmap, bool blank) = 0;

   /** returns the image for a particular page.

     If 'blank' then the image should be returned blank, either by using
     colour_image_for_blank() or setting the palette.

      \param pagenum    page number within stack
      \param do_scale   always false, not used (TODO: remove?)
      \param image      returns image result
      \param Size     returns original size of image (image may be slightly
                           larger to accomodate padding margins)
      \param trueSize returns actual size of image (including padding margins)
      \param bpp      returns number of bits per pixel in orginal image
      \param blank      true to show image as 'blank'
      \returns error, or NULL if none */
   virtual err_info *getImage (int pagenum, bool do_scale,
               QImage &image, QSize &Size, QSize &trueSize, int &bpp, bool blank) = 0;



   // operations on files

   //FIXME: should remove 'flush' as we can just call flush()
   virtual err_info *addPage (const Filepage *mp, bool flush) = 0;

   /** add a page from pre-encoded JPEG data, at the given dots per inch
       across and down (empty if not known); returns not_impl() by
       default */
   virtual err_info *addPageJpeg (const QByteArray &jpegData, int width,
                                  int height, bool colour,
                                  const QSize &dpi = QSize ());

   /** return true if this file type supports addPageJpeg(), and so would
       have its grey and colour pages encoded as JPEG */
   virtual bool supportsJpeg () { return false; }

   /** return true if this file type can keep a page given as a JPEG, with
       addPageJpeg(), as it is; it need not encode other pages so */
   virtual bool keepsJpeg () { return supportsJpeg (); }

//    virtual err_info *unstack (int pagenum, bool remove,
//             QString &newname, QString &pagename, File **dest);

   virtual err_info *removePages (QBitArray &pages,
         QByteArray &del_info, int &count) = 0;

   virtual err_info *restorePages (QBitArray &pages,
      QByteArray &del_info, int count) = 0;

   /** put the pages in a new order. The page shown stays shown, wherever
       it goes. A type which cannot returns not_impl()

      \param order  the old number of each page, in its new place, which
                    names every page once, e.g. {1, 0, 2} swaps the first
                    two of three pages
      \returns error, or NULL if OK */
   virtual err_info *reorderPages (const QVector<int> &order);

   /** check that @p order names each of the pages once, as reorderPages()
       needs, returning an error if not */
   err_info *checkOrder (const QVector<int> &order);

   /** unstack a range of pages from a stack, creating them as a new stack.

      \param pagenum    first page number to unstack
      \param pagecount  number of pages to unstack
      \param remove     true to remove the pages (otherwise the old pages are left alone)
      \param dest       pointer to newly create file to add pages to
      \returns error, or NULL if ok */
   virtual err_info *unstackPages (int pagenum, int pagecount, bool remove,
               File *dest) = 0;

   /** stack one stack onto of this one. The stacks must be the same type.

      \param src  source stack
      \returns error, or NULL If ok */
   virtual err_info *stackStack (File *src) = 0;

   /** duplicate a file */
   virtual err_info *duplicate (File *&fnew, File::e_type type, const QString &uniq,
      int odd_even, Operation &op, bool &supported) = 0;


   /*********** end of functions which the base class should implement ******/

   /** returns the type name */
   static QString typeName (e_type type);

   /** returns the type name of this file (JPEG, PDF, etc.) */
   QString typeName (void);

   /** returns the extension of file type including the . (for example
       Type_pdf is .pdf) */
   static QString typeExt (e_type type);

   /** returns the filename for a new stack of the given type

      A JPEG stack is a file for each page, and is named after the file of
      its first page, as the desk finds it: "name" becomes "name_p1.jpg".
      Other stacks are one file, so it becomes "name.max", for example

      \param base  the name, without an extension
      \param type  the type of the stack
      \returns the filename */
   static QString newStackName (const QString &base, e_type type);

   /** returns the stack's name, without its extension, from which the
       names of stacks made from it start

      For a JPEG stack this also leaves out the page number which ends the
      name of the file of its first page: "name_p1.jpg" gives "name" */
   QString stackLeaf (void);

   bool extMatchesType (const QString &ext);

   QString getAnnotName (e_annot type);

   /** sets the file position in the viewer */
   void setPos (QPoint pos);

   QString pageTitle (int pagenum);

   e_type type (void);

   /** sets the current page number */
   void setPagenum (int pagenum);

   /** sets the number of pages */
   void setPagecount (int count);

   void setPreviewMaxsize (QSize size);
   QSize previewMaxsize (void);

   void setTitleMaxsize (QSize size);
   QSize titleMaxsize (void);

   void setPagenameMaxsize (QSize size);
   QSize pagenameMaxsize (void);

   //! how much is known of which page is the stack's cover
   enum e_cover_state
      {
      Cover_unknown,    //!< nothing: the pages have not been looked at
      Cover_noted,      //!< as the folder's .paperdesk has it, unchecked
      Cover_known,      //!< as found in the pages, which are unchanged
      Cover_stale       //!< found in the pages, which have changed since
      };

   //! how much is known of the stack's cover
   e_cover_state coverState (void) const { return _cover_state; }

   /** the page which is the stack's cover, as last noted or found, or -1
       for none or if nothing is known */
   int coverPage (void) const { return _cover_page; }

   //! the cover's text, as Pagecover::toString() gives, or empty if none
   const QString &coverText (void) const { return _cover_text; }

   //! how big the cover is shown, in preview pixels, if there is one
   QSize coverSize (void) const { return _cover_size; }

   /** note the stack's cover, as found in its pages

      \param pagenum  the page holding it, or -1 for none
      \param text     the cover's text, as Pagecover::toString() gives
      \param size     how big the cover is shown, in preview pixels
      \param keep     true to note it in the .paperdesk with the stack's
                      time and size now, so that it need not be found
                      again while the stack stays as it is */
   void noteCover (int pagenum, const QString &text, const QSize &size,
                   bool keep = true);

   /** the stack has changed, so its cover may have moved or gone; what
       was known of it stays, for showing, until it is found again */
   void coverChanged (void);

   /** whether the cover noted in the .paperdesk is for the stack as it
       was when last opened, going by its time and size then

      \returns true if it is, so it can be taken as known */
   bool coverNoteCurrent (void) const;

   //! take the cover noted as known, once coverNoteCurrent() says it is
   void confirmCover (void);

   /** look through the stack's pages for its cover: the first page whose
       'cover' property is one

      \param pagenum  returns the page, or -1 if there is none
      \param text     returns the cover's text, or empty for none
      \returns error, or NULL if ok; a file type which cannot keep page
               properties returns an error */
   virtual err_info *findCover (int &pagenum, QString &text);

   /** read a stack's line in the .paperdesk, after its name and '='

      \param line        its position, page shown, sizes and cover
      \param read_sizes  true to take the sizes and cover, false to
                         work them out again */
   void decodeFile (QString &line, bool read_sizes);

   void encodeFile (QTextStream &stream);

   QString filename (void) const;
   QString &basename (void);
   QString &leaf (void);

   /** get file extension, including leading . */
   QString &ext (void);

   /** \returns true if the file rect intersects the given rect */
   bool intersects (QRect &base);

   QPoint &pos (void);

   //! the size of the file in bytes, as last noted by setSize()
   qint64 size (void ) const { return _size; }

   //! notes the size of the file, for arranging by size
   void setSize (qint64 size) { _size = size; }

   QString pathname (void);

   int order (void) const;
   void setOrder (int order);

   void setTime (QDateTime dt);

   QDateTime time (void) const;

   bool valid (void);
   void setValid (bool valid);

   /** whether the desktop has tried to draw this stack. One loaded for
       another reason is valid, but has no picture until this is done */
   bool drawn (void) const { return _drawn; }
   void setDrawn (void) { _drawn = true; }

   int pagenum (void);

   err_info *err (void);

   /** Set the error for this file

     \param err   Error to set, or NULL To clear error
     \returns the error passed in */
   err_info *setErr (err_info *err);

   static void colour_image_for_blank (QImage &image);

   err_info *copyFile (QString from, QString to);

   void updateFilename (const QString &fname);

#ifndef QT_NO_WIDGETS
   /** find a name which no stack has, for one which is to go beside this one.
       This looks in the stack's own folder, even if it is shown among the
       results of a search, whose desk has none

      \param name  the name wanted, without an extension
      \param ext   the extension, with its dot
      \returns the name to use, without its extension */
   QString nextFilename (const QString &name,
                         const QString &ext = QString ()) const;
#endif

   /** note that the stack's file is now somewhere else

      \param dir    the folder it is in, ending with a slash
      \param fname  the name it has there */
   void movedTo (const QString &dir, const QString &fname);

   Desk *desk (void);
   void setDesk (Desk *desk);

//    err_info *moveToTrash (QString &trashname);

   /** returns the files the stack is held in, in its folder

      Most stacks are a single file. A JPEG stack is a file for each page,
      which are given in page order

      \returns the filenames, without the folder */
   virtual QStringList files (void);

   /** find the files of the stack's other pages, for a stack whose files
       have just been put in its folder

      A desk gives a JPEG stack its other pages as it finds their files in
      the folder. A stack made from one of its files alone, as when it is
      moved or copied there, must look for them itself. Other stacks are
      a single file, so have nothing to find */
   virtual void gatherPages (void);

   /** move or copy the files a stack is held in to another folder,
       giving them a new name if asked

      The file of each page of a JPEG stack keeps its page number when it
      takes the new name. If one cannot be moved or copied, those which
      were are put back, or removed, so that the stack is as it was

      \param names    the files, as files() gives them
      \param fromDir  folder they are in
      \param toDir    folder to put them in
      \param base     the new name, without an extension or page number,
                      or empty to keep the names
      \param copy     true to copy them, else they are moved
      \param moved    returns the new names, in the same order
      \returns error, or NULL if ok */
   static err_info *moveFiles (const QStringList &names,
                               const QString &fromDir, const QString &toDir,
                               const QString &base, bool copy,
                               QStringList &moved);

   /** move or copy a file into a new directory, ensuring tha the name
       is unique. If moved then you are expected to delete this file
       object as it is no longer valid

      Each of the files the stack is held in goes with it, as files()
      gives them

      \param newDir     directory to move/copy to
      \param newName    returns new name given to the file
      \param copy       true to copy, else will be moved
      \return error, or NULL if ok */
   err_info *move (QString &newDir, QString &newName, bool copy);

   err_info *rename (QString &fname, bool auto_rename);

   static err_info *not_impl (void);

signals:
   /** the file is about to be destroyed, and is still whole. A type whose
       pages can be read on another thread emits this at the start of its
       destructor, so that whatever has such a read going on can finish it
       first, in a slot connected directly

      \param file  this file */
   void goingAway (File *file);

public:

   /** properties as the text a file keeps: a 'key=value' line for each,
       in the order of their keys

      \param props    the properties
      \returns the text, as UTF-8 */
   static QByteArray propsToBytes (const QMap<QString, QString> &props);

   /** the properties in the text a file keeps; a line with no '=' is
       ignored

      \param data     the text, as UTF-8
      \param props    returns the properties */
   static void propsFromBytes (const QByteArray &data,
                               QMap<QString, QString> &props);

   /** check that properties can be kept as a 'key=value' line each

      \param props    the properties
      \returns error for the first which cannot, or NULL if all can */
   static err_info *propsCheck (const QMap<QString, QString> &props);

   /** makes a copy of a file and puts it in the provided desk. If 'type' is
      Type_other then a bytewise copy will be made, otherwise the file will be
      converted to the supplied type. The leaf of the filename to use it in
      uniq - it is known to be unique with the directory being used.

      \param desk    desk to put the new file in. If NULL then the file is
      created in the tmp directory
      \param type    required file type to convert to, also normally determines ext
      \param uniq    leaf of required filename (so for /path/to/file.ext would be 'file')
      \param odd_even   which pages to duplicate: 1 = even, 2 = odd, 3 = both
      \param op      operation to use
      \param fnew    returns the newly created file
      \returns error, or NULL If ok */
   err_info *duplicateToDesk (Desk *desk, File::e_type type, QString &uniq,
      int odd_even, Operation &op, File *&fnew,
      int first_page = 0, int last_page = -1);

   /** as above but bases uniq on the existing file's name with _copy appended,
       and puts the file in the same desk */
   err_info *duplicateAny (e_type type, int odd_even, Operation &op, File *&fnew);

   /** if compatible, stack one stack onto another. After doing some checks
       this calls the appropriate stackStack() method

      \param src  source stack to add to this one
      \returns error, or NULL if ok */
   err_info *stackItem (File *src);

   /** unstack a range of pages from a stack, creating them as a new stack.

      \param pagenum    first page number to unstack
      \param pagecount  number of pages to unstack
      \param remove     true to remove the pages (otherwise the old pages are left alone)
      \param uniq       unique filename for new stack, including extension
      \param dest       returns pointer to newly create file
      \param itemnum    returns item number of the new file within the desk
      \param seq        sequence number of operation, used to offset stacks from parent
      \returns error, or NULL if ok */
   err_info *unstackItems (int pagenum, int pagecount, bool remove,
               QString fname, File *&dest, int &itemnum, int seq = -1);

protected:
   QPixmap unknownPixmap (void);

   /** take the cover noted in a stack's line in the .paperdesk, which
       is left alone if it notes none or cannot be read

      \param args  what follows the sizes in the line */
   void decodeCover (const QStringList &args);

   /** bring a page's cover, its 'cover' property, into line with a change
       to the page: see Pagecover

      A file which cannot keep properties is left as it is, as is a page
      with none

      \param pagenum  the page, from 0
      \param change   gives the cover's new text from its text now, each
                      empty for no cover
      \returns error, or NULL if ok */
   err_info *changeCover (int pagenum,
         const std::function<QString (const QString &)> &change);

protected:
   e_type _type;        //!< file type
   int subtype;         //!< subtype information (where type refers to multiple file types)
   Desk *_desk;         //!< desk that this file belongs to, or 0 if none
   QString _filename;   //!< filename within directory (not full path)
   QString _basename;   //!< displayed filename (with or without extension)
   QString _leaf;       //!< leaf name (filename without extension)
   QString _ext;        //!< extension
   QString _dir;        //!< directory
   QString _pathname;   //!< full path name
   QPoint _pos;         //!< current position on desktop
   int _pagenum;        //!< current page visible
//   int _pagecount;      //!< number of pages
   qint64 _size;    //!< file size
   /** the preview image for this file, made when first wanted: under
       Qt 5 a QPixmap cannot even be made empty on a thread other than
       the main one without a GUI application, which the server lacks,
       yet the server reads stacks on worker threads */
   std::optional<QPixmap> _pixmap;

   /** the preview image for this file, made if need be; only for the
    *  main thread */
   QPixmap &previewPixmap (void)
      {
      if (!_pixmap)
         _pixmap.emplace ();
      return *_pixmap;
      }

   QSize _preview_maxsize;     //!< max preview size for file (this is the preview pixmap)
   QSize _title_maxsize;     //!< max pixel size for file (stack) title
   QSize _pagename_maxsize;     //!< max pixel size for all page titles

   // the stack's cover, as the desktop knows it
   e_cover_state _cover_state = Cover_unknown;
   int _cover_page = -1;       //!< see coverPage()
   QString _cover_text;        //!< see coverText()
   QSize _cover_size;          //!< see coverSize()
   qint64 _cover_mtime = 0;    //!< the stack's time when it was found, or 0
   qint64 _cover_bytes = -1;   //!< the stack's size when it was found

   //! the stack's time, in seconds, and size, as it was when opened
   qint64 _disk_mtime = 0;
   qint64 _disk_bytes = -1;
//   struct max_info *_max;  //!< max file info
//   time_t _time;             //!< last modification time
   QDateTime _timestamp;
   int _order;               //!< numerical order in list
//   QPoint _ipos;   //!< position of image
   err_info _serr;  //!< place to put error
   err_info *_err;  //!< last error which occured with this item
   bool _valid;      //!< true if we have scanned this file and know what it contains
   bool _drawn = false;          //!< desktop has tried to draw it, see drawn()
   bool _remoteChecked = false;  //!< remote content fetched/revalidated this session
   int _listedPagecount = 0;     //!< page count from the server's listing
   QMap<int, QString> _listedTitles; //!< see setListedTitles()
   bool _titlesListed = false;   //!< see titlesListed()
   QString _listedVersion;       //!< see listedVersion()
   bool _localOnly = false;      //!< see localOnly()

   // annotation data
   bool _annot_loaded;               // true if data has been loaded
   QStringList _annot_data;   // the annotation data that was loaded

   // envelope data
   bool _env_loaded;               // true if data has been loaded
   QStringList _env_data;   // the envelope data that was loaded
   File *_ref_to;          //!< file that this one is a reference to, for virtual file
   };


/** this holds information about a page image which can be added to a file */

class Filepage
   {
public:
   Filepage ();
   virtual ~Filepage ();

   void setPaperstack (Paperstack *stack);

   /** set the resolution the page was scanned at, in dots per inch, across
       and down as scanned; 0 if unknown */
   void setDpi (int x, int y) { _dpi_x = x; _dpi_y = y; }

   void addData (int width, int height, int depth, int stride,
      QString &name, bool jpeg, bool blank, int pagenum, QByteArray data, int size);

   bool markBlank (void) const;

   Paperstack *stack (void) const;

   int pagenum (void) const;

   static void getImageFromLines (const char *data, int width, int height, int depth,
      int stride, QImage &image, bool restride32 = false, bool blank = false);

   static void getImageFromLines (char *data, int width, int height, int depth,
      int stride, QImage &image, bool restride32, bool blank, bool invert);

   QImage getThumbnail (bool invert) const;

   /** returns the thumbnail as a raw data block

      \param word_align   true to word-align the start of each scan line,
                          false to pack to nearest byte */
   QByteArray getThumbnailRaw (bool invert, QImage &image, bool
         word_align = true) const;

public:
   // functions which should be implemented by the subclass

   /** compress the page, store the compressed data internally within the class */
   virtual err_info *compress (void);

   QString name (void) { return _name; }

   void getImage (QImage &image) const;

   /* copy the data out of an image, packing it down so that lines
      do not necessarily start on a word boundary (but on a byte
      boundary) */
   QByteArray copyData (bool invert, bool force_24bpp) const;

public:
   int _width;   //!< width in pixels
   int _height;  //!< height in pixels
   int _depth;   //!< depth in bpp
   int _stride;  //!< bytes per line
   int _rotate;  //!< degrees the page was turned as it was stored: 0, 90, 270
   int _size;       //!< size of data
   QString _name; //!< the page name
   int _jpeg;           //!< true if page is already JPEG compressed
   int _mark_blank;     //!< true if the page should be marked blank (to be deleted)
   int _pagenum;        //!< page number (used by Paperstack)
   int _dpi_x = 0;      //!< resolution across as scanned, 0 if unknown
   int _dpi_y = 0;      //!< resolution down as scanned, 0 if unknown
   Paperstack *_stack;  //!< the Paperstack which is creating this page
   QDateTime _timestamp;   //!< timestamp for page
   QByteArray _data;    //!< the image data
   };

#endif

