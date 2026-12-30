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



#include <QDateTime>
#include <QDebug>
#include <QFile>

/* PoDoFo 1.x's span.hpp uses std::terminate without including <exception>,
   which libc++ 23 no longer brings in by other means */
#include <exception>
#include <algorithm>
#include <vector>

#include <QFileInfo>

#include "podofo/podofo.h"

#include "err.h"
#include "file.h"
#include "ocrpage.h"
#include <QDataStream>

#include "imagetrim.h"
#include "pdfio.h"
#include "iostats.h"
#include "utils.h"


#define EXCEPTIONS


#ifdef EXCEPTIONS
#define mytry try
#else
#define mytry
#endif


using namespace PoDoFo;


/* PoDoFo 0.10 reworked its API, which 1.x then kept: pages live in a PdfPageCollection,
   images are created by the document and described by PdfImageInfo,
   the content tokenizer became PdfContentStreamReader and most accessors
   return references rather than pointers. Debian and Ubuntu still ship
   0.9.8 while MSYS2 (used for the Windows build) has 1.x, so support
   both */
#if PODOFO_VERSION_MAJOR > 0 || PODOFO_VERSION_MINOR >= 10
#define PODOFO_1X
#endif

#ifdef PODOFO_1X

/* the few places where 0.10 and 1.x differ */
#if PODOFO_VERSION_MAJOR >= 1
typedef PdfColorSpaceType PdfColourSpace;

static inline PdfPage &create_a4_page (PdfMemDocument &doc)
   {
   return doc.GetPages ().CreatePage (PdfPageSize::A4);
   }

static inline int get_page_rotation (const PdfPage &page)
   {
   return (int)page.GetRotation ();
   }

static inline void set_page_rotation (PdfPage &page, int degrees)
   {
   page.SetRotation (degrees);
   }

//! a page's box in PDF units, as left, bottom, width and height
static inline QRectF page_box (const PdfPage &page, bool crop)
   {
   // the plain boxes are turned to suit /Rotate; these are as in the file
   Rect rect = Rect::FromCorners (crop ? page.GetCropBoxRaw ()
                                       : page.GetMediaBoxRaw ());

   return QRectF (rect.GetLeft (), rect.GetBottom (), rect.Width,
                  rect.Height);
   }

static inline void set_crop_box (PdfPage &page, const QRectF &box)
   {
   PdfArray arr;

   // SetCropBox() turns the box to suit /Rotate, so write it directly
   Rect (box.x (), box.y (), box.width (), box.height ()).ToArray (arr);
   page.GetDictionary ().AddKey (PdfName ("CropBox"), arr);
   }

static inline const PdfResources *page_resources (const PdfPage &page)
   {
   return &page.GetResources ();
   }

// report Do as a plain operator rather than resolving the XObject
static const PdfContentReaderFlags READER_FLAGS = (PdfContentReaderFlags)
      ((int)PdfContentReaderFlags::SkipFollowFormXObjects
       | (int)PdfContentReaderFlags::SkipHandleNonFormXObjects);
#else
typedef PdfColorSpace PdfColourSpace;

static inline PdfPage &create_a4_page (PdfMemDocument &doc)
   {
   return doc.GetPages ().CreatePage (
         PdfPage::CreateStandardPageSize (PdfPageSize::A4));
   }

static inline int get_page_rotation (const PdfPage &page)
   {
   return page.GetRotationRaw ();
   }

static inline void set_page_rotation (PdfPage &page, int degrees)
   {
   page.SetRotationRaw (degrees);
   }

//! a page's box in PDF units, as left, bottom, width and height
static inline QRectF page_box (const PdfPage &page, bool crop)
   {
   Rect rect = crop ? page.GetCropBox () : page.GetMediaBox ();

   return QRectF (rect.GetLeft (), rect.GetBottom (), rect.GetWidth (),
                  rect.GetHeight ());
   }

static inline void set_crop_box (PdfPage &page, const QRectF &box)
   {
   PdfArray arr;

   Rect (box.x (), box.y (), box.width (), box.height ()).ToArray (arr);
   page.GetDictionary ().AddKey (PdfName ("CropBox"), arr);
   }

static inline const PdfResources *page_resources (const PdfPage &page)
   {
   return page.GetResources ();
   }

static const PdfContentReaderFlags READER_FLAGS =
      PdfContentReaderFlags::DontFollowXObjectForms;
#endif

#else

//! a page's box in PDF units, as left, bottom, width and height
static inline QRectF page_box (const PdfPage &page, bool crop)
   {
   PdfRect rect = crop ? page.GetCropBox () : page.GetMediaBox ();

   return QRectF (rect.GetLeft (), rect.GetBottom (), rect.GetWidth (),
                  rect.GetHeight ());
   }

static inline void set_crop_box (PdfPage &page, const QRectF &box)
   {
   PdfVariant var;

   PdfRect (box.x (), box.y (), box.width (), box.height ()).ToVariant (var);
   page.GetObject ()->GetDictionary ().AddKey (PdfName ("CropBox"), var);
   }

#endif


/* the size of a page, in points, for an image of the given size in pixels
   at the given resolution, or an empty size if that is not known */
static QSizeF page_points (int width, int height, const QSize &dpi)
   {
   if (dpi.width () <= 0 || dpi.height () <= 0)
      return QSizeF ();
   return QSizeF (width * 72.0 / dpi.width (), height * 72.0 / dpi.height ());
   }


/* the resolution of a page's image as stored: one turned as it was stored
   has it the other way about */
static QSize page_dpi (const Filepage *mp)
   {
   bool turned = mp->_rotate == 90 || mp->_rotate == 270;

   return turned ? QSize (mp->_dpi_y, mp->_dpi_x)
                 : QSize (mp->_dpi_x, mp->_dpi_y);
   }


//! make a page of the size given in points, or A4 if it is empty
#ifdef PODOFO_1X
static PdfPage &create_page (PdfMemDocument &doc, const QSizeF &size)
   {
   if (size.isEmpty ())
      return create_a4_page (doc);
   return doc.GetPages ().CreatePage (Rect (0, 0, size.width (),
                                            size.height ()));
   }
#else
static PdfPage *create_page (PdfMemDocument *doc, const QSizeF &size)
   {
   return doc->CreatePage (size.isEmpty ()
         ? PdfPage::CreateStandardPageSize (ePdfPageSize_A4)
         : PdfRect (0, 0, size.width (), size.height ()));
   }
#endif


/* The catalog's /PieceInfo is where a PDF keeps data private to a program:
   a dictionary for each, under its name, holding when it last changed and
   the data itself. Paperman's holds the stack's properties as text */
#define PIECE_INFO      "PieceInfo"
#define PIECE_APP       "Paperman"
#define PIECE_MODIFIED  "LastModified"
#define PIECE_PRIVATE   "Private"
#define PIECE_PROPS     "Props"
#define PIECE_WORDS     "Words"
#define PIECE_NOTES     "Notes"
#define PIECE_TITLE     "Title"
#define PIECE_TIME      "Time"

//! what a PDF which Paperman makes gives as its creator
#define CREATOR         "Paperman - manage your paper"

//! the document's catalog
static PdfDictionary &catalog_dict (PdfMemDocument *doc)
   {
#ifdef PODOFO_1X
   return doc->GetCatalog ().GetDictionary ();
#else
   return doc->GetCatalog ()->GetDictionary ();
#endif
   }

//! look up a key, following a reference to the object it names
static PdfObject *dict_find (PdfDictionary &dict, const char *key)
   {
#ifdef PODOFO_1X
   return dict.FindKey (key);
#else
   return dict.FindKey (PdfName (std::string (key)));
#endif
   }

static void dict_remove (PdfDictionary &dict, const char *key)
   {
#ifdef PODOFO_1X
   dict.RemoveKey (key);
#else
   dict.RemoveKey (PdfName (std::string (key)));
#endif
   }

static bool dict_empty (const PdfDictionary &dict)
   {
#ifdef PODOFO_1X
   return !dict.GetSize ();
#else
   return dict.GetKeys ().empty ();
#endif
   }

/* find a dictionary held in another

   \param parent   dictionary to look in
   \param key      key it is under
   \param create   true to add an empty one if there is none
   \returns the dictionary, or nullptr if there is none */
static PdfDictionary *dict_sub (PdfDictionary &parent, const char *key,
                                bool create)
   {
   PdfObject *obj = dict_find (parent, key);

   if (obj && obj->IsDictionary ())
      return &obj->GetDictionary ();
   if (!create)
      return nullptr;
   parent.AddKey (PdfName (std::string (key)), PdfObject (PdfDictionary ()));
   obj = dict_find (parent, key);
   return obj && obj->IsDictionary () ? &obj->GetDictionary () : nullptr;
   }

//! the dictionary of a page, or nullptr if there is no such page
static PdfDictionary *page_dict (PdfMemDocument *doc, int pagenum)
   {
#ifdef PODOFO_1X
   PdfPageCollection &pages = doc->GetPages ();

   if (pagenum < 0 || (unsigned)pagenum >= pages.GetCount ())
      return nullptr;
   return &pages.GetPageAt (pagenum).GetDictionary ();
#else
   if (pagenum < 0 || pagenum >= doc->GetPageCount ())
      return nullptr;

   PdfPage *page = doc->GetPage (pagenum);

   return page ? &page->GetObject ()->GetDictionary () : nullptr;
#endif
   }

//! text as a PDF string, which can hold any character
static PdfString pdf_string (const QByteArray &utf8)
   {
#ifdef PODOFO_1X
   return PdfString (std::string_view (utf8.constData (), utf8.size ()));
#else
   return PdfString ((const pdf_utf8 *)utf8.constData (), utf8.size ());
#endif
   }

//! the text of a PDF string, as UTF-8
static QByteArray pdf_string_text (const PdfString &str)
   {
#ifdef PODOFO_1X
   std::string text (str.GetString ());
#else
   std::string text = str.GetStringUtf8 ();
#endif

   return QByteArray (text.data (), text.size ());
   }

/* the text kept under @key in Paperman's private dictionary in @owner,
   the catalog's or a page's, or empty if there is none */
static QByteArray piece_text (PdfDictionary &owner, const char *key)
   {
   PdfDictionary *dict = dict_sub (owner, PIECE_INFO, false);

   if (dict)
      dict = dict_sub (*dict, PIECE_APP, false);
   if (dict)
      dict = dict_sub (*dict, PIECE_PRIVATE, false);

   PdfObject *obj = dict ? dict_find (*dict, key) : nullptr;

   return obj && obj->IsString () ? pdf_string_text (obj->GetString ())
                                  : QByteArray ();
   }

/* keep @text under @key in Paperman's private dictionary in @owner, noting
   when it changed, or remove it if @text is empty, along with anything
   left empty by that

   
eturns false if the dictionary cannot be made */
static bool piece_put (PdfDictionary &owner, const char *key,
                       const QByteArray &text)
   {
   bool make = !text.isEmpty ();
   PdfDictionary *info = dict_sub (owner, PIECE_INFO, make);
   PdfDictionary *app = info ? dict_sub (*info, PIECE_APP, make) : nullptr;
   PdfDictionary *priv = app ? dict_sub (*app, PIECE_PRIVATE, make)
                             : nullptr;

   if (!priv)
      return !make;
   if (!make)
      {
      // leave nothing behind, but keep what anything else has put there
      dict_remove (*priv, key);
      if (dict_empty (*priv))
         dict_remove (*info, PIECE_APP);
      if (dict_empty (*info))
         dict_remove (owner, PIECE_INFO);
      return true;
      }

   QString when = QDateTime::currentDateTimeUtc ().toString (
                        "'D:'yyyyMMddHHmmss'Z'");

   priv->AddKey (PdfName (std::string (key)), PdfObject (pdf_string (text)));
   app->AddKey (PdfName (std::string (PIECE_MODIFIED)),
                PdfObject (pdf_string (when.toLatin1 ())));
   return true;
   }


Pdfio::Pdfio (const QString &fname)
   {
   _doc = 0;
   _text_font = nullptr;
#ifdef CONFIG_use_poppler
   _pop = nullptr;
#endif
   _pathname = fname;
#ifndef PODOFO_1X
   PoDoFo::PdfError::EnableDebug(false);
#endif
   }


Pdfio::~Pdfio ()
   {
   if (_doc)
      delete _doc;
   }


#ifdef CONFIG_use_poppler

err_info *Pdfio::find_page (int pagenum, std::unique_ptr<Poppler::Page> &page)
   {
   if (!_pop)
      return err_make (ERRFN, ERR_file_is_not_open1,
                       qPrintable (_pathname));
#if QT_VERSION >= 0x060000
   page = _pop->page (pagenum);
#else
   page.reset(_pop->page (pagenum));
#endif

   if (!page)
      return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1, pagenum + 1);
   return NULL;
   }

#endif


/** a path as PoDoFo takes it: later versions want UTF-8 on any system */
static QByteArray pdfPath (const QString &path)
   {
#if PODOFO_VERSION_MAJOR > 0 || PODOFO_VERSION_MINOR >= 10
   return path.toUtf8 ();
#else
   return QFile::encodeName (path);
#endif
   }


/* poppler and PoDoFo each read the file, how much of it being up to
   them, so count the whole file each time */
static void noteRead (const QString &path)
   {
   IoStats::opened (path);
   IoStats::read (path, QFileInfo (path).size ());
   }


err_info *Pdfio::open (void)
   {
   /* a document from an earlier open() or create() would otherwise leak,
      keeping the file open, which stops it being renamed on Windows */
   if (_doc)
      {
      delete _doc;
      _doc = 0;
      _text_font = nullptr;
      }
#ifdef CONFIG_use_poppler
#if QT_VERSION >= 0x060000
   _pop = Poppler::Document::load (_pathname);
#else
   _pop.reset(Poppler::Document::load (_pathname));
#endif
   if (!_pop)
      return err_make (ERRFN, ERR_cannot_open_file1,
                       qPrintable (_pathname));
   noteRead (_pathname);
   if (_pop->isLocked ())
      return err_make (ERRFN, ERR_cannot_open_document_as_it_is_locked1,
                       qPrintable (_pathname));
   _ours = _pop->info ("Creator") == CREATOR;
#endif
   PoDoFo::PdfMemDocument *doc = 0;

   try
      {
      doc = new PdfMemDocument ();
      doc->Load (pdfPath (_pathname).constData ());
      noteRead (_pathname);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   _doc = doc;
   _text_font = nullptr;
#ifndef CONFIG_use_poppler
   return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
   return NULL;
   }


err_info *Pdfio::create (void)
   {
   _ours = true;
   try
      {
//       qDebug () << _pathname;
      _doc = new PdfMemDocument ();
      _text_font = nullptr;
      /* the program which made it; the title, author and the rest are
         the stack's own, so are left out until it has them */
#ifdef PODOFO_1X
      _doc->GetMetadata ().SetCreator (PdfString (CREATOR));
#else
      _doc->GetInfo()->SetCreator ( PdfString(CREATOR) );
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::close (void)
   {
   /* PdfMemDocument loads objects on demand, so writing over the file
      it is still reading from fails with an unexpected end of file.
      Write to a temporary file and rename it into place */
   QString tmpname = _pathname + ".tmp";

   try
      {
#ifdef PODOFO_1X
      _doc->Save (pdfPath (tmpname).constData ());
#else
      _doc->Write (pdfPath (tmpname).constData ());
#endif
      }
   catch (const PdfError &eCode)
      {
      QFile::remove (tmpname);
      return make_error (eCode);
      }

   /* drop both libraries' views of the old file first: Windows will not
      remove or rename a file which is still open */
   delete _doc;
   _doc = 0;
   _text_font = nullptr;
#ifdef CONFIG_use_poppler
   _pop.reset();
#endif
   QString error;
   if (!utilReplaceFile (tmpname, _pathname, &error))
      return err_make (ERRFN, ERR_could_not_rename_file2,
            qPrintable (tmpname), qPrintable (_pathname + ": " + error));

   // reopen both libraries' views of the new file
   return open ();
   }


#ifdef PODOFO_1X

/* PoDoFo 1.x helpers */

/* scale an image to fill the page, keeping its aspect ratio, and draw it
   at the bottom left */
static void draw_scaled (PdfPage &page, const PdfImage &image)
   {
   PdfPainter painter;
   Rect rect = page.GetRect ();
   double xscale = rect.Width / image.GetWidth ();
   double yscale = rect.Height / image.GetHeight ();
   double scale = qMin (xscale, yscale);

   painter.SetCanvas (page);
   painter.DrawImage (image, rect.X, rect.Y, scale, scale);
   painter.FinishDrawing ();
   }


/* store uncompressed pixel data in an image, flate-compressing it. Uses
   the raw path so 1-bit images are supported */
static void set_image_pixels (PdfImage &image, const QByteArray &ba,
                              int width, int height, int depth)
   {
   PdfImageInfo info;

   info.Width = width;
   info.Height = height;
   info.BitsPerComponent = depth == 1 ? 1 : 8;
   info.ColorSpace = depth <= 8 ? PdfColourSpace::DeviceGray
         : PdfColourSpace::DeviceRGB;
   image.SetDataRaw (bufferview (ba.constData (), ba.size ()), info);

   /* SetDataRaw() stores the bytes as they are, so compress them now */
   SpanStreamDevice stream (bufferview (ba.constData (), ba.size ()));
   image.GetObject ().GetOrCreateStream ().SetData (stream,
         PdfFilterList {PdfFilterType::FlateDecode}, false);
   }

#endif


err_info *Pdfio::addPage (const Filepage *mp)
   {
   mytry
      {
      Q_ASSERT (_doc);
      QSizeF size = page_points (mp->_width, mp->_height, page_dpi (mp));
#ifdef PODOFO_1X
      PdfPage &page = create_page (*_doc, size);

      QImage imthumb;
      QByteArray ba = mp->getThumbnailRaw (false, imthumb, false);
      std::unique_ptr<PdfImage> thumb = _doc->CreateImage ();

      set_image_pixels (*thumb, ba, imthumb.width (), imthumb.height (),
                        imthumb.depth ());
      page.GetDictionary ().AddKey (PdfName ("Thumb"),
            PdfObject (thumb->GetObject ().GetIndirectReference ()));

      // now the main image
      std::unique_ptr<PdfImage> image = _doc->CreateImage ();

      ba = mp->copyData (mp->_depth == 1, true);
      set_image_pixels (*image, ba, mp->_width, mp->_height, mp->_depth);
      draw_scaled (page, *image);
#else
//       _doc = new PdfMemDocument (_fname.latin1 ());
      PdfPage *page;
      PdfPainter painter;

      page = create_page (_doc, size);
      if (!page)
         PODOFO_RAISE_ERROR (ePdfError_InvalidHandle);

      QImage imthumb;
//       QByteArray ba = mp->getThumbnailJpeg (false, imthumb);
//       bool jpeg = ba.size () != 0;
      QByteArray ba = mp->getThumbnailRaw (false, imthumb, false);
      bool jpeg = false;

      PdfImage *thumb = new PdfImage (_doc);
      thumb->SetImageColorSpace (imthumb.depth () <= 8 ? ePdfColorSpace_DeviceGray
            : ePdfColorSpace_DeviceRGB);
      PdfMemoryInputStream *tinput;
      TVecFilters filters;
//       if (jpeg)
         tinput = new PdfMemoryInputStream ((const char *)ba.constData (), ba.size ());
//       else
//          tinput = new PdfMemoryInputStream ((const char *)imthumb.bits (), imthumb.numBytes ());

      if (!jpeg)
         filters.push_back (ePdfFilter_FlateDecode);

      thumb->SetImageData (imthumb.width (), imthumb.height (),
         imthumb.depth () == 1 ? 1 : 8, tinput, filters);
      delete tinput;
//       PdfObject *thumbobj = _doc->GetObjects().CreateObject (thumb);
//       PdfVariant thumbref (thumb->Reference ());

      PdfObject *obj;

      obj = thumb->GetObject ();
      if (jpeg)
         obj->GetDictionary().AddKey ("Filter", PdfName ("DCTDecode"));

      obj = page->GetObject ();

      obj->GetDictionary().AddKey ("Thumb", thumb->GetObjectReference ());


      // now the main image
      painter.SetPage (page);

      PdfImage *image = new PdfImage (_doc);

      ba = mp->copyData (mp->_depth == 1, true);
      PdfMemoryInputStream input ((const char *)ba.constData (), ba.size ());

      image->SetImageColorSpace (mp->_depth <= 8 ? ePdfColorSpace_DeviceGray
            : ePdfColorSpace_DeviceRGB);
      image->SetImageData (mp->_width, mp->_height, mp->_depth == 1 ? 1 : 8, &input);
      // qDebug () << "pdfio: added image depth" << mp->_depth;
      PdfRect rect = page->GetPageSize ();
      double w = image->GetWidth ();
      double h = image->GetHeight ();
      double xscale = rect.GetWidth () / w;
      double yscale = rect.GetHeight () / h;
      double scale = xscale;
      if (scale > yscale)
         scale = yscale;
      painter.DrawImage (rect.GetLeft (), rect.GetBottom (), image, scale, scale);
      painter.FinishPage();
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   return NULL;
   }


err_info *Pdfio::addPageJpeg(const QByteArray &jpegData, int width, int height,
                             bool colour, const QSize &dpi)
   {
   mytry
      {
      Q_ASSERT (_doc);
      QSizeF size = page_points (width, height, dpi);
#ifdef PODOFO_1X
      PdfPage &page = create_page (*_doc, size);
      std::unique_ptr<PdfImage> image = _doc->CreateImage ();
      PdfImageInfo info;

      /* Write the pre-compressed JPEG stream with DCTDecode filter */
      info.Width = width;
      info.Height = height;
      info.BitsPerComponent = 8;
      info.Filters = PdfFilterList {PdfFilterType::DCTDecode};
      info.ColorSpace = colour ? PdfColourSpace::DeviceRGB
            : PdfColourSpace::DeviceGray;
      image->SetDataRaw (bufferview (jpegData.constData (), jpegData.size ()),
                         info);
      draw_scaled (page, *image);
#else
      PdfPage *page;
      PdfPainter painter;

      page = create_page (_doc, size);
      if (!page)
         PODOFO_RAISE_ERROR (ePdfError_InvalidHandle);

      painter.SetPage (page);

      PdfImage *image = new PdfImage (_doc);
      image->SetImageColorSpace (colour ? ePdfColorSpace_DeviceRGB
                                        : ePdfColorSpace_DeviceGray);

      /* Write the pre-compressed JPEG stream with DCTDecode filter */
      PdfObject *obj = image->GetObject ();
      obj->GetDictionary().AddKey ("Filter", PdfName ("DCTDecode"));

      PdfMemoryInputStream input (jpegData.constData (), jpegData.size ());
      image->SetImageDataRaw (width, height, 8, &input);

      PdfRect rect = page->GetPageSize ();
      double xscale = rect.GetWidth () / width;
      double yscale = rect.GetHeight () / height;
      double scale = qMin (xscale, yscale);
      painter.DrawImage (rect.GetLeft (), rect.GetBottom (), image,
                         scale, scale);
      painter.FinishPage();
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   return NULL;
   }


/* The text layer's font has no glyphs: its text is never drawn, only
   placed, and each character code is its UTF-16 code unit, which the
   ToUnicode map gives back as it is. Every character is half an em
   wide, so a word is stretched to its box with Tz. This is what
   tesseract does in the PDFs it writes */
static const char *text_cmap =
   "/CIDInit /ProcSet findresource begin\n"
   "12 dict begin\n"
   "begincmap\n"
   "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
   "/CMapName /Adobe-Identity-UCS def\n"
   "/CMapType 2 def\n"
   "1 begincodespacerange\n"
   "<0000> <FFFF>\n"
   "endcodespacerange\n"
   "1 beginbfrange\n"
   "<0000> <FFFF> <0000>\n"
   "endbfrange\n"
   "endcmap\n"
   "CMapName currentdict /CMap defineresource pop\n"
   "end\n"
   "end\n";

// the width of each character, in thousandths of an em
static const int text_char_width = 500;

#ifdef PODOFO_1X
static PdfObject *new_object (PdfMemDocument *doc)
   {
   return &doc->GetObjects ().CreateDictionaryObject ();
   }

static PdfObject ref_to (PdfObject *obj)
   {
   return PdfObject (obj->GetIndirectReference ());
   }

static void set_stream (PdfObject *obj, const QByteArray &data)
   {
   obj->GetOrCreateStream ().SetData (bufferview (data.constData (),
                                                  data.size ()));
   }

static void array_add (PdfArray &array, const PdfObject &obj)
   {
   array.Add (obj);
   }
#else
static PdfObject *new_object (PdfMemDocument *doc)
   {
   return doc->GetObjects ().CreateObject ();
   }

static PdfObject ref_to (PdfObject *obj)
   {
   return PdfObject (obj->Reference ());
   }

static void set_stream (PdfObject *obj, const QByteArray &data)
   {
   obj->GetStream ()->Set (data.constData (), data.size ());
   }

static void array_add (PdfArray &array, const PdfObject &obj)
   {
   array.push_back (obj);
   }
#endif

static PdfObject name_obj (const char *name)
   {
   return PdfObject (PdfName (name));
   }

static PdfObject int_obj (int value)
   {
   return PdfObject (static_cast<int64_t> (value));
   }


PdfObject *Pdfio::text_font (void)
   {
   if (_text_font)
      return _text_font;

   PdfObject *cmap = new_object (_doc);

   set_stream (cmap, QByteArray (text_cmap));

   PdfObject *desc = new_object (_doc);
   PdfDictionary &dd = desc->GetDictionary ();
   PdfArray bbox;

   for (int val : {0, 0, text_char_width, 1000})
      array_add (bbox, int_obj (val));
   dd.AddKey (PdfName ("Type"), name_obj ("FontDescriptor"));
   dd.AddKey (PdfName ("FontName"), name_obj ("GlyphLessFont"));
   dd.AddKey (PdfName ("Flags"), int_obj (5));
   dd.AddKey (PdfName ("FontBBox"), PdfObject (bbox));
   dd.AddKey (PdfName ("ItalicAngle"), int_obj (0));
   dd.AddKey (PdfName ("Ascent"), int_obj (1000));
   dd.AddKey (PdfName ("Descent"), int_obj (0));
   dd.AddKey (PdfName ("CapHeight"), int_obj (1000));
   dd.AddKey (PdfName ("StemV"), int_obj (80));

   PdfObject *cid = new_object (_doc);
   PdfDictionary &cd = cid->GetDictionary ();
   PdfDictionary info;

   info.AddKey (PdfName ("Registry"), PdfObject (PdfString ("Adobe")));
   info.AddKey (PdfName ("Ordering"), PdfObject (PdfString ("Identity")));
   info.AddKey (PdfName ("Supplement"), int_obj (0));
   cd.AddKey (PdfName ("Type"), name_obj ("Font"));
   cd.AddKey (PdfName ("Subtype"), name_obj ("CIDFontType2"));
   cd.AddKey (PdfName ("BaseFont"), name_obj ("GlyphLessFont"));
   cd.AddKey (PdfName ("CIDSystemInfo"), PdfObject (info));
   cd.AddKey (PdfName ("FontDescriptor"), ref_to (desc));
   cd.AddKey (PdfName ("DW"), int_obj (text_char_width));
   cd.AddKey (PdfName ("CIDToGIDMap"), name_obj ("Identity"));

   PdfObject *font = new_object (_doc);
   PdfDictionary &fd = font->GetDictionary ();
   PdfArray descendants;

   array_add (descendants, ref_to (cid));
   fd.AddKey (PdfName ("Type"), name_obj ("Font"));
   fd.AddKey (PdfName ("Subtype"), name_obj ("Type0"));
   fd.AddKey (PdfName ("BaseFont"), name_obj ("GlyphLessFont"));
   fd.AddKey (PdfName ("Encoding"), name_obj ("Identity-H"));
   fd.AddKey (PdfName ("DescendantFonts"), PdfObject (descendants));
   fd.AddKey (PdfName ("ToUnicode"), ref_to (cmap));

   _text_font = font;
   return font;
   }


// a number for a content stream, which must not use the locale's comma
static QByteArray pdf_num (double val)
   {
   return QByteArray::number (val, 'f', 2);
   }


err_info *Pdfio::addTextLayer (int pagenum, const OcrPage &ocr)
   {
   if (ocr.isEmpty () || ocr.size.isEmpty ())
      return NULL;
   if (!_doc)
      CALL (open ());
   try
      {
#ifdef PODOFO_1X
      PdfPageCollection &pages = _doc->GetPages ();

      if (pagenum < 0 || (unsigned)pagenum >= pages.GetCount ())
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      PdfPage *page = &pages.GetPageAt (pagenum);
      Rect rect = page->GetRect ();
      double left = rect.X, bottom = rect.Y;
      double width = rect.Width, height = rect.Height;
#else
      PdfPage *page = _doc->GetPage (pagenum);

      if (!page)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      PdfRect rect = page->GetPageSize ();
      double left = rect.GetLeft (), bottom = rect.GetBottom ();
      double width = rect.GetWidth (), height = rect.GetHeight ();
#endif

      // the words' boxes are for the image the right way up
#ifdef PODOFO_1X
      if (get_page_rotation (*page))
#else
      if (page->GetRotation ())
#endif
         return NULL;

      /* the image fills the page as far as it can, at the bottom left,
         as draw_scaled() puts it */
      double scale = qMin (width / ocr.size.width (),
                           height / ocr.size.height ());
      QByteArray out = "q\nBT\n3 Tr\n";

      for (const OcrWord &word : ocr.words)
         {
         if (word.box.isEmpty () || word.text.isEmpty ())
            continue;

         double size = word.box.height () * scale;
         double x = left + word.box.left () * scale;
         double y = bottom + (ocr.size.height () - word.box.top ()
                              - word.box.height ()) * scale;
         double stretch = word.box.width () * scale * 1000
               / (word.text.size () * text_char_width * size) * 100;
         QByteArray hex;

         for (QChar ch : word.text)
            hex += QByteArray::number (ch.unicode (), 16).rightJustified (4, '0');
         out += "/PmOcr " + pdf_num (size) + " Tf\n"
                + pdf_num (stretch) + " Tz\n"
                + "1 0 0 1 " + pdf_num (x) + " " + pdf_num (y) + " Tm\n"
                + "<" + hex.toUpper () + "> Tj\n";
         }
      out += "ET\nQ\n";

      PdfObject *font = text_font ();

#ifdef PODOFO_1X
#if PODOFO_VERSION_MAJOR >= 1
      PdfObjectStream &stream =
            page->GetOrCreateContents ().CreateStreamForAppending ();

      // adding a resource is private in 1.x, so add it to the dictionary
      PdfDictionary &res = page->GetResources ().GetDictionary ();
      PdfObject *fonts = res.FindKey ("Font");

      if (!fonts)
         {
         res.AddKey (PdfName ("Font"), PdfObject (PdfDictionary ()));
         fonts = res.FindKey ("Font");
         }
      fonts->GetDictionary ().AddKey (PdfName ("PmOcr"), ref_to (font));
#else
      PdfObjectStream &stream =
            page->GetOrCreateContents ().GetStreamForAppending ();

      page->GetOrCreateResources ().AddResource (PdfName ("Font"),
            PdfName ("PmOcr"), *font);
#endif
      stream.SetData (bufferview (out.constData (), out.size ()));
#else
      /* where the page's contents are a single stream, this gives that
         stream rather than a new one, so keep what it holds: it draws
         the page's image */
      PdfStream *stream = page->GetContentsForAppending ()->GetStream ();
      char *before;
      pdf_long before_len;

      stream->GetFilteredCopy (&before, &before_len);
      if (before_len)
         out = QByteArray (before, before_len) + "\n" + out;
      podofo_free (before);
      stream->Set (out.constData (), out.size ());
      page->AddResource (PdfName ("PmOcr"), font->Reference (),
                         PdfName ("Font"));
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::make_error (const PdfError &eCode)
   {
#ifdef PODOFO_1X
   eCode.PrintErrorMsg ();
   for (const PdfErrorInfo &info : eCode.GetCallStack ())
      qDebug () << info.GetInformation ().c_str ();
   return err_make (ERRFN, ERR_pdf_creation_error1, eCode.what ());
#else
   TDequeErrorInfo info = eCode.GetCallstack ();
   TCIDequeErrorInfo it = info.begin ();

   eCode.PrintErrorMsg();
   while (it != info.end ())
      {
      qDebug () << (*it).GetInformation ().c_str ();
      it++;
      }
   return err_make (ERRFN, ERR_pdf_creation_error1, eCode.ErrorMessage (eCode.GetError()));
#endif
   }


/* returns the /Rotate value of a page, normalised to 0-359 */
/* the part of a page which is shown, in PDF units. Some files have no
   crop box, and one may stick out past the paper */
static QRectF visible_box (const PdfPage &page)
   {
   QRectF media = page_box (page, false);
   QRectF crop = page_box (page, true).intersected (media);

   return crop.isEmpty () ? media : crop;
   }


/* where a page's image sits on it, in PDF units. It is taken to be drawn
   as addPage() draws it, in the bottom left corner at the largest size
   which fits, which also covers an image that fills the page */
static QRectF image_box (const QRectF &media, const QSize &image)
   {
   double scale = qMin (media.width () / image.width (),
                        media.height () / image.height ());

   return QRectF (media.left (), media.top (), image.width () * scale,
                  image.height () * scale);
   }


QRectF Pdfio::shown_area (int pagenum, const QSize &image) const
   {
#ifdef PODOFO_1X
   const PdfPage &page = _doc->GetPages ().GetPageAt (pagenum);
#else
   const PdfPage &page = *_doc->GetPage (pagenum);
#endif
   QRectF media = page_box (page, false);

   if (media.isEmpty () || image.isEmpty ())
      return QRectF (0, 0, 1, 1);

   QRectF place = image_box (media, image);
   QRectF shown = visible_box (page).intersected (place);

   if (shown.isEmpty ())
      return QRectF (0, 0, 1, 1);

   // the file counts up from the bottom of the page, and images go down
   return QRectF ((shown.left () - place.left ()) / place.width (),
                  (place.bottom () - shown.bottom ()) / place.height (),
                  shown.width () / place.width (),
                  shown.height () / place.height ());
   }


/* the name an object holds, or empty if it is not a name */
static QByteArray name_of (const PdfObject *obj)
   {
   if (!obj || !obj->IsName ())
      return QByteArray ();
#ifdef PODOFO_1X
   std::string_view name = obj->GetName ().GetString ();

   return QByteArray (name.data (), name.size ());
#else
   return QByteArray (obj->GetName ().GetName ().c_str ());
#endif
   }


/* the one filter an image's stream is encoded with, which may also be
   given as a list of one; NULL if there is none, or more than one */
static const PdfObject *single_filter (const PdfDictionary *dict)
   {
   const PdfObject *filter = dict->GetKey ("Filter");

   if (filter && filter->IsArray ())
      {
      const PdfArray &list = filter->GetArray ();
#ifdef PODOFO_1X
      filter = list.GetSize () == 1 ? &list [0] : nullptr;
#else
      filter = list.size () == 1 ? &list [0] : nullptr;
#endif
      }
   return filter;
   }


/* the pixels an image's stream holds, at least 'expected' bytes of them.
   PoDoFo 0.9.8 refuses to decode the stream of an image with under 8
   bits per pixel, as a black-and-white page is, since its predictor
   checks misread the image's BitsPerComponent as predictor parameters.
   A plain grey stream which is only Flate-compressed, as Paperman writes
   a black-and-white page, is inflated here instead. This throws a
   PdfError for a stream which neither can decode */
static QByteArray image_pixels (const PdfObject *obj,
                                const PdfDictionary *dict, int expected)
   {
   try
      {
#ifdef PODOFO_1X
      charbuff copy = obj->MustGetStream ().GetCopy ();

      return QByteArray (copy.data (), copy.size ());
#else
      char *buff;
      pdf_long len;

      obj->GetStream ()->GetFilteredCopy (&buff, &len);
      QByteArray pixels (buff, len);
      podofo_free (buff);
      return pixels;
#endif
      }
   catch (const PdfError &)
      {
      /* only a plain black-and-white picture: a /Decode or a mask
         changes what is shown, so that is left to poppler */
      if (name_of (single_filter (dict)) != "FlateDecode"
          || name_of (dict->GetKey ("ColorSpace")) != "DeviceGray"
          || dict->GetKey ("DecodeParms") || dict->GetKey ("Decode")
          || dict->GetKey ("ImageMask") || dict->GetKey ("Mask")
          || dict->GetKey ("SMask") || expected <= 0)
         throw;

#ifdef PODOFO_1X
      charbuff copy = obj->MustGetStream ().GetCopy (true);
      QByteArray raw (copy.data (), copy.size ());
#else
      char *buff;
      pdf_long len;

      obj->GetStream ()->GetCopy (&buff, &len);
      QByteArray raw (buff, len);
      podofo_free (buff);
#endif

      // qUncompress() wants the size it comes to first, big-endian
      QByteArray size (4, 0);

      for (int i = 0; i < 4; i++)
         size [i] = char ((expected >> (24 - 8 * i)) & 0xff);
      QByteArray pixels = qUncompress (size + raw);

      if (pixels.size () < expected)
         throw;
      return pixels;
      }
   }


QImage Pdfio::apply_crop (int pagenum, const QImage &image) const
   {
   if (!_doc || image.isNull ())
      return image;

   QRectF area = shown_area (pagenum, image.size ());

   return area == QRectF (0, 0, 1, 1) ? image
         : image.copy (Imagetrim::areaToRect (image.size (), area));
   }


bool Pdfio::extracted_size (int pagenum, QSize &size)
   {
   try
      {
      const PdfDictionary *dict;
      const PdfObject *obj = get_image_obj (pagenum, dict);
      int width, height, bpp;

      if (!obj)
         return false;
      get_image_details (dict, width, height, bpp);

      // this throws for a stream which getImage() would leave to poppler
      image_pixels (obj, dict, (width * bpp + 7) / 8 * height);
      size = QSize (width, height);
      return true;
      }
   catch (const PdfError &)
      {
      return false;
      }
   }


err_info *Pdfio::cropPage (int pagenum, const QRectF &area, QByteArray &undo)
   {
   undo.clear ();
   if (!_doc)
      CALL (open ());
   try
      {
#ifdef PODOFO_1X
      PdfPageCollection &pages = _doc->GetPages ();

      if (pagenum < 0 || (unsigned)pagenum >= pages.GetCount ())
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      PdfPage &page = pages.GetPageAt (pagenum);
#else
      if (pagenum < 0 || pagenum >= _doc->GetPageCount ())
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      PdfPage &page = *_doc->GetPage (pagenum);
#endif
      QRectF box = visible_box (page);
      QRectF base = box;
      QSize image;
      double left, top, width, height;

      /* what the user sees is either the page's image, which may not
         cover the page, or the whole page drawn by poppler */
      if (extracted_size (pagenum, image))
         {
         base = box.intersected (image_box (page_box (page, false), image));
         if (base.isEmpty ())
            base = box;
         }

      /* the area is of the page as it is shown, which /Rotate has turned
         clockwise, so turn it back to how the file holds the page */
      switch (page_rotation (pagenum))
         {
         case 90 :
            left = area.top ();
            top = 1 - area.right ();
            width = area.height ();
            height = area.width ();
            break;
         case 180 :
            left = 1 - area.right ();
            top = 1 - area.bottom ();
            width = area.width ();
            height = area.height ();
            break;
         case 270 :
            left = 1 - area.bottom ();
            top = area.left ();
            width = area.height ();
            height = area.width ();
            break;
         default :
            left = area.left ();
            top = area.top ();
            width = area.width ();
            height = area.height ();
            break;
         }

      QDataStream out (&undo, QIODevice::WriteOnly);

      out << box;
      set_crop_box (page, QRectF (base.left () + left * base.width (),
                                  base.top () + (1 - top - height)
                                     * base.height (),
                                  width * base.width (),
                                  height * base.height ()));
      }
   catch (const PdfError &eCode)
      {
      undo.clear ();
      return make_error (eCode);
      }
   return flush ();
   }


err_info *Pdfio::uncropPage (int pagenum, const QByteArray &undo)
   {
   QRectF box;
   QDataStream in (undo);

   in >> box;
   if (!_doc)
      CALL (open ());
   try
      {
#ifdef PODOFO_1X
      set_crop_box (_doc->GetPages ().GetPageAt (pagenum), box);
#else
      set_crop_box (*_doc->GetPage (pagenum), box);
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return flush ();
   }


int Pdfio::page_rotation (int pagenum) const
   {
#ifdef PODOFO_1X
   return ((get_page_rotation (_doc->GetPages ().GetPageAt (pagenum)) % 360)
           + 360) % 360;
#else
   return ((_doc->GetPage (pagenum)->GetRotation () % 360) + 360) % 360;
#endif
   }


err_info *Pdfio::getPageTitle (int pagenum, QString &title)
   {
   title.clear ();

   // a title given in Paperman comes first
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (dict)
         title = QString::fromUtf8 (piece_text (*dict, PIECE_TITLE));
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   if (!title.isEmpty ())
      return NULL;

#ifdef CONFIG_use_poppler
   /* else the page's label, as another program may give it, though not
      one which is just the page's number, as a PDF without labels gives
      each page, so that it is named as a page with no title is */
   std::unique_ptr<Poppler::Page> page;

   CALL (find_page (pagenum, page));
   title = page->label ();
   if (title == QString::number (pagenum + 1))
      title.clear ();
   return NULL;
#else
   return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
   }


err_info *Pdfio::putPageTitle (int pagenum, const QString &title)
   {
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (!dict)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);
      if (!piece_put (*dict, PIECE_TITLE, title.toUtf8 ()))
         return err_make (ERRFN, ERR_pdf_creation_error1, PIECE_INFO);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getPageTime (int pagenum, QDateTime &when)
   {
   when = QDateTime ();
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (dict)
         when = QDateTime::fromString (QString::fromLatin1 (
                  piece_text (*dict, PIECE_TIME)), Qt::ISODate);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getPageJpeg (int pagenum, QByteArray &jpeg)
   {
   jpeg.clear ();
   if (!_doc)
      CALL (open ());
   try
      {
      const PdfDictionary *dict;
      const PdfObject *obj = get_image_obj (pagenum, dict);

      if (!obj || !dict)
         return err_make (ERRFN, ERR_no_available_for_this_file_type);

      const PdfObject *filter = single_filter (dict);
      const PdfObject *bits = dict->GetKey ("BitsPerComponent");
      QByteArray space = name_of (dict->GetKey ("ColorSpace"));
      int width, height, bpp;

      // a /Decode or /SMask changes what is shown
      get_image_details (dict, width, height, bpp);
      if (name_of (filter) != "DCTDecode" || !bits || bits->GetNumber () != 8
          || (space != "DeviceGray" && space != "DeviceRGB")
          || dict->GetKey ("Decode") || dict->GetKey ("SMask")
          || page_rotation (pagenum)
          || shown_area (pagenum, QSize (width, height))
             != QRectF (0, 0, 1, 1))
         return err_make (ERRFN, ERR_no_available_for_this_file_type);

#ifdef PODOFO_1X
      charbuff copy = obj->MustGetStream ().GetCopy (true);

      jpeg = QByteArray (copy.data (), copy.size ());
#else
      char *buff;
      pdf_long len;

      obj->GetStream ()->GetCopy (&buff, &len);
      jpeg = QByteArray (buff, len);
      podofo_free (buff);
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::putPageTime (int pagenum, const QDateTime &when)
   {
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (!dict)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);

      // in UTC, so that it reads back the same wherever it is read
      QByteArray text = when.isValid ()
            ? when.toUTC ().toString (Qt::ISODate).toLatin1 () : QByteArray ();

      if (!piece_put (*dict, PIECE_TIME, text))
         return err_make (ERRFN, ERR_pdf_creation_error1, PIECE_INFO);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getAnnot (QString type, QString &str)
   {
   // notes have no place in a PDF's information, so are Paperman's own
   if (type == "Notes")
      {
      if (!_doc)
         CALL (open ());
      try
         {
         str = QString::fromUtf8 (piece_text (catalog_dict (_doc),
                                              PIECE_NOTES));
         }
      catch (const PdfError &eCode)
         {
         return make_error (eCode);
         }
      return NULL;
      }
#ifdef CONFIG_use_poppler
   if (!_pop)
      return err_make (ERRFN, ERR_cannot_read_pdf_file1, qPrintable (_pathname));
   str = _pop->info (type);
   return NULL;
#else
   return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
   }


err_info *Pdfio::putAnnot (const QString &type, const QString &text)
   {
   if (!_doc)
      CALL (open ());
   try
      {
      QByteArray utf8 = text.toUtf8 ();

      if (type == "Notes")
         {
         if (!piece_put (catalog_dict (_doc), PIECE_NOTES, utf8))
            return err_make (ERRFN, ERR_pdf_creation_error1, PIECE_INFO);
         return NULL;
         }
#ifdef PODOFO_1X
      PdfMetadata &meta = _doc->GetMetadata ();

      if (type == "Title")
         meta.SetTitle (pdf_string (utf8));
      else if (type == "Author")
         meta.SetAuthor (pdf_string (utf8));
      else if (type == "Keywords")
         meta.SetKeywords (text.isEmpty () ? std::vector<std::string> ()
               : std::vector<std::string> {utf8.toStdString ()});
#else
      PdfInfo *info = _doc->GetInfo ();

      if (type == "Title")
         info->SetTitle (pdf_string (utf8));
      else if (type == "Author")
         info->SetAuthor (pdf_string (utf8));
      else if (type == "Keywords")
         info->SetKeywords (pdf_string (utf8));
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getStackProps (QMap<QString, QString> &props)
   {
   props.clear ();
   if (!_doc)
      return err_make (ERRFN, ERR_cannot_read_pdf_file1, qPrintable (_pathname));
   try
      {
      PdfDictionary *dict = dict_sub (catalog_dict (_doc), PIECE_INFO, false);

      if (dict)
         dict = dict_sub (*dict, PIECE_APP, false);
      if (dict)
         dict = dict_sub (*dict, PIECE_PRIVATE, false);

      PdfObject *obj = dict ? dict_find (*dict, PIECE_PROPS) : nullptr;

      if (obj && obj->IsString ())
         File::propsFromBytes (pdf_string_text (obj->GetString ()), props);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::putStackProps (const QMap<QString, QString> &props)
   {
   QMap<QString, QString> old;

   // writing a PDF writes all of it, so leave it alone if nothing changes
   CALL (getStackProps (old));
   if (props == old)
      return NULL;
   try
      {
      PdfDictionary &cat = catalog_dict (_doc);
      PdfDictionary *info = dict_sub (cat, PIECE_INFO, true);
      PdfDictionary *app = info ? dict_sub (*info, PIECE_APP, true) : nullptr;
      PdfDictionary *priv = app ? dict_sub (*app, PIECE_PRIVATE, true)
                                : nullptr;

      if (!priv)
         return err_make (ERRFN, ERR_pdf_creation_error1, PIECE_INFO);
      if (props.isEmpty ())
         {
         // leave nothing behind, but keep what anything else has put there
         dict_remove (*priv, PIECE_PROPS);
         if (dict_empty (*priv))
            dict_remove (*info, PIECE_APP);
         if (dict_empty (*info))
            dict_remove (cat, PIECE_INFO);
         }
      else
         {
         QString when = QDateTime::currentDateTimeUtc ().toString (
                              "'D:'yyyyMMddHHmmss'Z'");

         priv->AddKey (PdfName (std::string (PIECE_PROPS)),
                       PdfObject (pdf_string (File::propsToBytes (props))));
         app->AddKey (PdfName (std::string (PIECE_MODIFIED)),
                      PdfObject (pdf_string (when.toLatin1 ())));
         }
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }

   // write the change and reopen the renderer's view of the file
   return flush ();
   }


err_info *Pdfio::getPageProps (int pagenum, QMap<QString, QString> &props)
   {
   props.clear ();
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (!dict)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);
      File::propsFromBytes (piece_text (*dict, PIECE_PROPS), props);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::putPageProps (int pagenum,
                               const QMap<QString, QString> &props)
   {
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (!dict)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);
      if (!piece_put (*dict, PIECE_PROPS, props.isEmpty () ? QByteArray ()
                      : File::propsToBytes (props)))
         return err_make (ERRFN, ERR_pdf_creation_error1, PIECE_INFO);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getPageOcr (int pagenum, OcrPage &ocr)
   {
   ocr = OcrPage ();
   if (!_doc)
      CALL (open ());
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);

      if (!dict)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);
      dict = dict_sub (*dict, PIECE_INFO, false);
      if (dict)
         dict = dict_sub (*dict, PIECE_APP, false);
      if (dict)
         dict = dict_sub (*dict, PIECE_PRIVATE, false);

      PdfObject *obj = dict ? dict_find (*dict, PIECE_WORDS) : nullptr;

      if (obj && obj->IsString ())
         OcrPage::fromBytes (pdf_string_text (obj->GetString ()), ocr);
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::putPageOcr (int pagenum, const OcrPage &ocr)
   {
   if (ocr.isEmpty ())
      return NULL;
   CALL (addTextLayer (pagenum, ocr));
   try
      {
      PdfDictionary *dict = page_dict (_doc, pagenum);
      PdfDictionary *info = dict ? dict_sub (*dict, PIECE_INFO, true)
                                 : nullptr;
      PdfDictionary *app = info ? dict_sub (*info, PIECE_APP, true) : nullptr;
      PdfDictionary *priv = app ? dict_sub (*app, PIECE_PRIVATE, true)
                                : nullptr;

      if (!priv)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
                          pagenum + 1);

      QString when = QDateTime::currentDateTimeUtc ().toString (
                           "'D:'yyyyMMddHHmmss'Z'");

      priv->AddKey (PdfName (std::string (PIECE_WORDS)),
                    PdfObject (pdf_string (ocr.toBytes ())));
      app->AddKey (PdfName (std::string (PIECE_MODIFIED)),
                   PdfObject (pdf_string (when.toLatin1 ())));
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
   return NULL;
   }


err_info *Pdfio::getPageText (int pagenum, QString &str)
   {
#ifdef CONFIG_use_poppler
   std::unique_ptr<Poppler::Page> page;

   CALL (find_page (pagenum, page));
   str = page->text (QRectF ());
   return NULL;
#else
   return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
   }


err_info *Pdfio::getImageSize (int pagenum, bool preview, QSize &size,
                               int &bpp)
   {
   mytry
      {
      const PdfDictionary *dict;
      const PdfObject *obj = 0;

      if (preview)
         obj = get_thumbnail_obj (pagenum, dict);
      else
         obj = get_image_obj (pagenum, dict);
      if (obj)
         {
         int width, height;

         get_image_details (dict, width, height, bpp);
         size = Imagetrim::areaToRect (QSize (width, height),
                                       shown_area (pagenum,
                                          QSize (width, height))).size ();

         /* a 90 or 270 degree /Rotate swaps the displayed dimensions,
            to match the rotated image apply_rotation() produces */
         int rot = page_rotation (pagenum);
         if (rot == 90 || rot == 270)
            size.transpose ();
         return NULL;
         }
      }
#ifdef EXCEPTIONS
   catch (const PdfError &)
      {
      /* if PoDoFo cannot handle the page, fall back to poppler below.
         For example PoDoFo 0.9.8 refuses to decode the streams of
         images with under 8 bits per pixel, since its predictor checks
         misread the image's BitsPerComponent as predictor parameters */
      }
#endif
   if (preview)
      size = QSize (); // we have no preview
   else
      {
#ifdef CONFIG_use_poppler
      std::unique_ptr<Poppler::Page> page;
      QSizeF fsize;

      CALL (find_page (pagenum, page));
      fsize = page->pageSize ();
      fsize *= 300;
      fsize /= 72;      // make some assumptions!
      size = fsize.toSize ();
      bpp = 24;
#else
      return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
      }
   return NULL;
   }


err_info *Pdfio::getDpi (int pagenum, QSize &dpi)
   {
   dpi = QSize ();
   if (!_doc)
      CALL (open ());
   mytry
      {
      const PdfDictionary *dict;
      const PdfObject *obj = get_image_obj (pagenum, dict);

      if (obj)
         {
         int width, height, bpp;
#ifdef PODOFO_1X
         const PdfPage &page = _doc->GetPages ().GetPageAt (pagenum);
#else
         const PdfPage &page = *_doc->GetPage (pagenum);
#endif
         QRectF media = page_box (page, false);

         get_image_details (dict, width, height, bpp);
         if (!media.isEmpty () && width > 0 && height > 0)
            {
            // the image's pixels over the inches of the page it covers
            QRectF place = image_box (media, QSize (width, height));

            dpi = QSize (qRound (width * 72.0 / place.width ()),
                         qRound (height * 72.0 / place.height ()));
            if (page_rotation (pagenum) % 180)
               dpi.transpose ();
            return NULL;
            }
         }
      }
#ifdef EXCEPTIONS
   catch (const PdfError &)
      {
      // as getImageSize(), the page is drawn instead
      }
#endif

   // a page which is drawn is drawn at the resolution getImage() uses
   dpi = QSize (300, 300);
   return NULL;
   }


QImage Pdfio::apply_rotation (int pagenum, const QImage &image) const
   {
   if (!_doc)
      return image;

   /* /Rotate is the clockwise rotation a viewer applies to the page,
      so map it to the matching image transform */
   int rotation = page_rotation (pagenum);
   switch (rotation)
      {
      case 90 :
         return File::transformImage (image, File::Transform_rotate90);
      case 180 :
         return File::transformImage (image, File::Transform_rotate180);
      case 270 :
         return File::transformImage (image, File::Transform_rotate270);
      }
   return image;
   }


void Pdfio::get_image_details (const PdfDictionary *dict, int &width, int &height, int &bpp) const
   {
   const PdfObject *pwidth = dict->GetKey( "Width" );
   const PdfObject *pheight = dict->GetKey( "Height" );
   const PdfObject *pbits = dict->GetKey( "BitsPerComponent" );
   const PdfObject *pcolor = dict->GetKey( "ColorSpace" );

   if (!pwidth) {
       width = 1;
       height = 1;
       bpp = 24;
       return;
   }
   width = pwidth->GetNumber();
   height = pheight->GetNumber();
   int bpc = pbits->GetNumber();
#ifdef PODOFO_1X
   QString cs = pcolor && pcolor->IsName ()
         ? QString::fromStdString (std::string (pcolor->GetName ().GetString ()))
         : QString ();
#else
   QString cs = pcolor->GetName().GetName ().c_str ();
#endif
   bpp = bpc;
   if (cs == "DeviceRGB")
      bpp *= 3;
   }


err_info *Pdfio::getImage (QString fname, int pagenum, QImage &image, double xscale,
      double yscale, bool preview)
   {
   // try to find the image with PoDoFo
   try
      {
      const PdfDictionary *dict;
      const PdfObject *obj = 0;

      if (preview)
         obj = get_thumbnail_obj (pagenum, dict);
      else
         obj = get_image_obj (pagenum, dict);

      if (obj)
         {
         int width, height, bpp;

         get_image_details (dict, width, height, bpp);
         // qDebug () << "image" << width << height << bpp;
         int stride = (width * bpp + 7) / 8;

         /* this throws for filters which cannot be decoded here, such as
            DCTDecode, which drops us into the poppler fallback below */
         QByteArray pixels = image_pixels (obj, dict, stride * height);
         int len = pixels.size ();

         if (len < stride * height)
            return err_make (ERRFN, ERR_pdf_decoder_returned_too_little_data_for_page_expected_got4,
               qPrintable (fname), pagenum + 1, stride * height, len);
         Filepage::getImageFromLines (pixels.data (), width, height, bpp,
               stride, image, true, false, bpp == 1);

         /* podofo extracts the raw embedded scan, which does not
            reflect the page's /Rotate attribute; apply it so the
            rendered image matches what a PDF viewer (and the poppler
            fallback) shows */
         image = apply_rotation (pagenum, apply_crop (pagenum, image));
         return NULL;
         }
      }
   catch (const PdfError &)
      {
      /* if PoDoFo cannot decode the page image, fall back to rendering
         with poppler below. For example PoDoFo 0.9.8 refuses to decode
         the streams of images with under 8 bits per pixel, since its
         predictor checks misread the image's BitsPerComponent as
         predictor parameters */
      }

#ifdef CONFIG_use_poppler
   std::unique_ptr<Poppler::Page> page;

   CALL (find_page (pagenum, page));
   image = page->renderToImage (xscale, yscale);
#else
   return err_make (ERRFN, ERR_pdf_previewing_requires_poppler);
#endif
   return NULL;
   }


err_info *Pdfio::flush (void)
   {
   return close ();
   }


err_info *Pdfio::rotatePage (int pagenum, int degrees)
   {
   if (!_doc)
      CALL (open ());
   try
      {
#ifdef PODOFO_1X
      PdfPageCollection &pages = _doc->GetPages ();

      if (pagenum < 0 || (unsigned)pagenum >= pages.GetCount ())
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      PdfPage &page = pages.GetPageAt (pagenum);
      set_page_rotation (page, (get_page_rotation (page) + degrees) % 360);
#else
      PdfPage *page = _doc->GetPage (pagenum);

      if (!page)
         return err_make (ERRFN, ERR_could_not_find_image_chunk_for_page1,
               pagenum + 1);
      page->SetRotation ((page->GetRotation () + degrees) % 360);
#endif
      }
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }

   // write the change and reopen the renderer's view of the file
   return flush ();
   }


int Pdfio::numPages (void)
   {
#ifdef CONFIG_use_poppler
   // perhaps we don't know
   return _pop ? _pop->numPages () : 1;
#else
   return 1;
#endif
   }


const PdfObject *Pdfio::get_image_obj (int pagenum, const PdfDictionary *&dict)
   {
   if (!_doc)
      return 0;
   bool image_only = true;
   QString image_name;
   PdfReference ref;

   dict = 0;
#ifdef PODOFO_1X
   /* walk the content stream: the page is a plain image if it only
      uses the transform, state and Do operators */
   PdfPage &page = _doc->GetPages ().GetPageAt (pagenum);
   PdfContentReaderArgs args;

   args.Flags = READER_FLAGS;
   PdfContentStreamReader reader (page, args);
   PdfContent content;

   /* the text render mode: a text layer drawn invisibly (mode 3), as
      addTextLayer() adds, leaves the page a plain image */
   int64_t text_mode = 0;

   while (image_only && reader.TryReadNext (content))
      {
#if PODOFO_VERSION_MAJOR >= 1
      PdfContentType type = content.GetType ();
      PdfOperator op = content.GetOperator ();
      const PdfVariantStack &stack = content.GetStack ();
      const PdfName *name = NULL;
#else
      PdfContentType type = content.Type;
      PdfOperator op = content.Operator;
      const PdfVariantStack &stack = content.Stack;
      const PdfName *name = content.Name;
#endif
      switch (type)
         {
         case PdfContentType::Operator :
            if (op == PdfOperator::Tr && stack.GetSize () == 1
                && stack [0].IsNumber ())
               text_mode = stack [0].GetNumber ();
            if (op == PdfOperator::Tj && text_mode != 3)
               image_only = false;
            else if (op != PdfOperator::q && op != PdfOperator::Q
                && op != PdfOperator::cm && op != PdfOperator::Do
                && op != PdfOperator::BT && op != PdfOperator::ET
                && op != PdfOperator::Tr && op != PdfOperator::Tf
                && op != PdfOperator::Tz && op != PdfOperator::Tm
                && op != PdfOperator::Tj)
               image_only = false;
            if (op == PdfOperator::Do && stack.GetSize () == 1
                && stack [0].IsName () && image_name.isEmpty ())
               image_name = QString::fromStdString (
                     std::string (stack [0].GetName ().GetString ()));
            break;

         /* 0.10 resolves the Do itself and reports the XObject's name */
         case PdfContentType::DoXObject :
            if (name && image_name.isEmpty ())
               image_name = QString::fromStdString (
                     std::string (name->GetString ()));
            break;

         case PdfContentType::UnexpectedKeyword :
            image_only = false;
            break;

         default :
            break;
         }
      }
   if (!image_only)
      return 0;

   /* find the XObject the page draws: the one named by Do if we saw it,
      otherwise the last one in the resources */
   const PdfResources *res = page_resources (page);
   const PdfObject *xobjects = res
         ? res->GetDictionary ().FindKey ("XObject") : nullptr;
   if (xobjects && xobjects->IsDictionary ())
      {
      for (auto &pair : xobjects->GetDictionary ())
         {
         if (!pair.second.IsReference ())
            continue;
         ref = pair.second.GetReference ();
         if (QString::fromStdString (std::string (pair.first.GetString ()))
             == image_name)
            break;
         }
      }
#else
   PdfPage *page = _doc->GetPage (pagenum);
   const PdfObject *obj = page->GetContents ();

//    qDebug () << "has stream" << _pathname << obj->HasStream ();
   PdfContentsTokenizer token (page); //stream->Get(), stream->GetLength());
   EPdfContentsType t;
   const char *text;
   char str [10], *s;
   const char *p;
   PdfVariant var;
   bool ok;
   QList <PdfVariant> stack;

//    qDebug () << "decoding file" << _pathname;
   QString allowed = ",cm,q,Q,Do,BT,ET,Tr,Tf,Tz,Tm,Tj,";
   long text_mode = 0;  // see the text render mode above
   *str = ',';
   while (ok = token.ReadNext (t, text, var), ok && image_only)
      {
      switch (t)
         {
         case ePdfContentsType_Keyword :
            for (s = str + 1, p = text; *p;)
               *s++ = *p++;
            *s++ = ',';
            *s = '\0';
            if (!allowed.contains (str))
               image_only = false;
            if (0 == strcmp (text, "Tr") && stack.size () == 1
                && stack [0].IsNumber ())
               text_mode = stack [0].GetNumber ();
            if (0 == strcmp (text, "Tj") && text_mode != 3)
               image_only = false;
//             qDebug () << "   keyword" << text << stack.size ();
            if (0 == strcmp (text, "Do") && stack.size () == 1
               && stack [0].IsName () && image_name.isEmpty ())
               image_name = stack [0].GetName ().GetName ().c_str ();
            stack.clear ();
            break;

         case ePdfContentsType_Variant :
            stack << var;
            break;

         case ePdfContentsType_ImageData:
            break;
         }
      }
//    qDebug () << "decoding done" << image_only << image_name;
   if (!image_only)
      return 0;
   obj = page->GetResources ();
   QString refstr;

   if (obj->IsDictionary ())
      {
      const TKeyMap resmap = obj->GetDictionary ().GetKeys();

      for (TCIKeyMap itres = resmap.begin(); itres != resmap.end(); ++itres )
         {
         const PdfObject *o = itres->second;

//          qDebug () << itres->first.GetName ().c_str ();
         if (0 == strcmp (itres->first.GetName ().c_str (), "XObject"))
            {
//             qDebug () << "dict" << o << o->GetDataTypeString () << o->Reference ().ToString ().c_str ();
            const TKeyMap resmap2 = o->GetDictionary ().GetKeys();

            for (TCIKeyMap itres2 = resmap2.begin(); itres2 != resmap2.end(); ++itres2 )
               {
               const PdfObject *o2 = itres2->second;

               ref = o2->GetReference ();
//                qDebug () << itres2->first.GetName ().c_str ();
//                qDebug () << "obj" << o2->GetDataTypeString () << o2->GetReference ().ToString ().c_str ();
               }
            }
         }
      }
#endif

//    qDebug () << "ref" << ref.ToString ().c_str ();
   return get_xobject_image (ref, dict);
   }


#if 0
       PdfMemDocument input1( pszInput1 );
    printf("Reading file: %s\n", pszInput2 );
    PdfMemDocument input2( pszInput2 );

    input1.InsertPages( input2, 1, 2 );
#endif


const PdfObject *Pdfio::get_thumbnail_obj (int pagenum, const PdfDictionary *&dict)
   {
   if (!_doc)
      return 0;
#ifdef PODOFO_1X
   const PdfObject *obj = &_doc->GetPages ().GetPageAt (pagenum).GetObject ();
#else
   const PdfPage *page = _doc->GetPage (pagenum);
   const PdfObject *obj = page->GetObject ();
#endif
   const PdfObject *thumb;

   thumb = obj->GetDictionary().GetKey ("Thumb");
   if (!thumb || !thumb->IsReference())
      return 0;
   return get_xobject_image (thumb->GetReference (), dict);
   }



const PdfObject *Pdfio::get_xobject_image (const PdfReference &ref, const PdfDictionary *&dict)
   {
   PdfObject *obj;

   obj = _doc->GetObjects ().GetObject (ref);
//    qDebug () << "obj" << obj;
   if (!obj->IsDictionary())
      return 0;
   dict = &obj->GetDictionary();

   const PdfObject* pObjType = dict->GetKey( "Type" );
   const PdfObject* pObjSubType = dict->GetKey( "Subtype" );
#ifdef PODOFO_1X
   bool is_xobject = pObjType && pObjType->IsName()
      && pObjType->GetName().GetString() == "XObject";
   bool has_subtype = pObjSubType && pObjSubType->IsName();
   bool is_image = has_subtype
      && pObjSubType->GetName().GetString() == "Image";
#else
   bool is_xobject = pObjType && pObjType->IsName()
      && pObjType->GetName().GetName() == "XObject";
   bool has_subtype = pObjSubType && pObjSubType->IsName();
   bool is_image = has_subtype
      && pObjSubType->GetName().GetName() == "Image";
#endif

   /* an XObject can also be a form, which holds drawing of its own
      rather than an image: a page which draws one is not a scan, and
      has to be rendered */
   if (has_subtype && !is_image)
      return 0;

   // an image has a size; without one there is nothing to decode
   if ((is_xobject || is_image) && dict->GetKey ("Width")
       && dict->GetKey ("Height"))
      return obj;
   return 0;
   }


err_info *Pdfio::appendFrom (Pdfio *from)
{
   mytry
      {
#ifdef PODOFO_1X
      _doc->GetPages ().AppendDocumentPages (*from->_doc);
#else
      _doc->Append (*from->_doc);
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   // close and write changes
   return close ();
}


err_info *Pdfio::appendPages (Pdfio *from)
{
   mytry
      {
#ifdef PODOFO_1X
      _doc->GetPages ().AppendDocumentPages (*from->_doc);
#else
      _doc->Append (*from->_doc);
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   return NULL;
}


err_info *Pdfio::insertPages (Pdfio *from, int start, int count)
{
   mytry
      {
#ifdef PODOFO_1X
      _doc->GetPages ().AppendDocumentPages (*from->_doc, start, count);
#else
      _doc->InsertPages (*from->_doc, start, count);
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   // close and write changes
   return close ();
}


err_info *Pdfio::reorderPages (const QVector<int> &order)
{
   mytry
      {
#ifdef PODOFO_1X
      /* once every page is a kid of the top of the page tree, the order
         of the pages is the order of its kids */
      PdfPageCollection &pages = _doc->GetPages ();

      pages.FlattenStructure ();

      PdfArray &kids = pages.GetDictionary ().MustFindKey ("Kids")
                          .GetArray ();
      std::vector<PdfObject> was;

      for (unsigned i = 0; i < kids.GetSize (); i++)
         was.push_back (kids [i]);
      for (int i = 0; i < order.size (); i++)
         kids [i] = was [order [i]];
#else
      // move each page into its new place in turn, in the page tree
      PdfPagesTree *tree = _doc->GetPagesTree ();
      std::vector<PdfObject *> now;

      for (int i = 0; i < tree->GetTotalNumberOfPages (); i++)
         now.push_back (tree->GetPage (i)->GetObject ());

      const std::vector<PdfObject *> was = now;

      for (int i = 0; i < order.size (); i++)
         {
         PdfObject *page = was [order [i]];
         int at = std::find (now.begin (), now.end (), page) - now.begin ();

         if (at == i)
            continue;
         tree->DeletePage (at);
         now.erase (now.begin () + at);
         tree->InsertPage (i ? i - 1
                             : ePdfPageInsertionPoint_InsertBeforeFirstPage,
                           page);
         now.insert (now.begin () + i, page);
         }
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   // close and write changes
   return close ();
}


/* how many pages PoDoFo's view of the file has */
static int page_count (PdfMemDocument *doc)
{
#ifdef PODOFO_1X
   return doc->GetPages ().GetCount ();
#else
   return doc->GetPageCount ();
#endif
}


err_info *Pdfio::takePages (const QBitArray &pages, Pdfio *to, int &count)
{
   count = 0;
   if (!_doc)
      CALL (open ());

   int last = qMin (page_count (_doc), (int)pages.size ());

   mytry
      {
      // copy each run of pages, in order, then remove them from the end
      QList<QPair<int, int>> runs;

      for (int start = 0; start < last; start++)
         {
         if (!pages.testBit (start))
            continue;

         int end = start;

         while (end + 1 < last && pages.testBit (end + 1))
            end++;
         runs << qMakePair (start, end - start + 1);
         start = end;
         }
      for (const QPair<int, int> &run : runs)
         {
#ifdef PODOFO_1X
         to->_doc->GetPages ().AppendDocumentPages (*_doc, run.first,
                                                    run.second);
#else
         to->_doc->InsertPages (*_doc, run.first, run.second);
#endif
         count += run.second;
         }
      for (int i = runs.size () - 1; i >= 0; i--)
         {
#ifdef PODOFO_1X
         for (int j = 0; j < runs [i].second; j++)
            _doc->GetPages ().RemovePageAt (runs [i].first);
#else
         _doc->DeletePages (runs [i].first, runs [i].second);
#endif
         }
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   if (!count)
      return NULL;

   // the pages are safe in the other file before they leave this one
   CALL (to->close ());
   return close ();
}


err_info *Pdfio::putBackPages (const QBitArray &pages, Pdfio *from)
{
   if (!_doc)
      CALL (open ());
   if (!from->_doc)
      CALL (from->open ());

   int had = page_count (_doc);
   int count = page_count (from->_doc);
   int total = had + count;

   CALL (appendPages (from));

   /* they are at the end: each goes to the place it had, as the pages
      which stayed keep their order around them */
   QVector<int> order;
   int kept = 0, back = had;

   for (int i = 0; i < total; i++)
      {
      if (back < total && i < pages.size () && pages.testBit (i))
         order << back++;
      else if (kept < had)
         order << kept++;
      else
         order << back++;
      }
   return reorderPages (order);
}


err_info *Pdfio::deletePages (int start, int count)
{
   mytry
      {
#ifdef PODOFO_1X
      for (int i = 0; i < count; i++)
         _doc->GetPages ().RemovePageAt (start);
#else
      _doc->DeletePages (start, count);
#endif
      }
#ifdef EXCEPTIONS
   catch (const PdfError &eCode)
      {
      return make_error (eCode);
      }
#endif
   // close and write changes
   return close ();
}

