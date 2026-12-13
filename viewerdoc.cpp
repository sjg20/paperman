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

#include <algorithm>
#include <memory>

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>
#include <QPainter>
#include <QPdfWriter>
#include <QSemaphore>

#include "config.h"
#include "err.h"
#include "file.h"
#include "filemax.h"
#include "ocrpage.h"
#include "op.h"
#include "viewerdoc.h"

#ifdef CONFIG_use_poppler
# if QT_VERSION >= 0x060000
#  include <poppler-qt6.h>
# else
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#  include <poppler-qt5.h>
#  pragma GCC diagnostic pop
# endif
#endif

// resolution assumed for a scan which does not say what it was scanned at
static const double scan_dpi = 300;

// resolution assumed for an image which does not say
static const double image_dpi = 150;

// the most pages kept drawn to show, beyond those asked to be kept
static const int keep_pages = 6;


/* an image the width asked, from one which may be larger */
static QImage scaledTo (const QImage &image, int width)
   {
   if (image.isNull () || width <= 0 || image.width () == width)
      return image;

   // a bilevel scan scales badly; grey keeps its strokes readable
   QImage src = image.depth () == 1
      ? image.convertToFormat (QImage::Format_Grayscale8) : image;

   return src.scaledToWidth (width, Qt::SmoothTransformation);
   }


/* a size in points, from one in pixels at a resolution */
static QSizeF toPoints (const QSize &size, double dpi_x, double dpi_y)
   {
   return QSizeF (size.width () * 72.0 / dpi_x,
                  size.height () * 72.0 / dpi_y);
   }


/* a size in points, written in millimetres */
static QString sizeText (const QSizeF &pts)
   {
   return QObject::tr ("%1 × %2 mm")
      .arg (qRound (pts.width () * 25.4 / 72))
      .arg (qRound (pts.height () * 25.4 / 72));
   }


/* properties every file has */
static void addFileProperties (QList<QPair<QString, QString>> &props,
                               const QString &path)
   {
   QFileInfo fi (path);
   QLocale locale;

   props << qMakePair (QObject::tr ("File"), fi.fileName ());
   props << qMakePair (QObject::tr ("Folder"), fi.absolutePath ());
   props << qMakePair (QObject::tr ("Size"),
                       locale.formattedDataSize (fi.size ()));
   props << qMakePair (QObject::tr ("Modified"),
                       locale.toString (fi.lastModified (),
                                        QLocale::LongFormat));
   }


QList<Viewerword> Viewersource::wordsOf (int page)
   {
   auto it = _words.constFind (page);

   if (it != _words.constEnd ())
      return *it;

   QList<Viewerword> words = this->words (page);

   _words.insert (page, words);
   return words;
   }


/** the pages of a .max stack, through the same code as the desktop uses */
class Maxsource : public Viewersource
   {
public:
   explicit Maxsource (const QString &path) : _path (path) {}
   ~Maxsource () { delete _file; }

   bool open (QString &error) override
      {
      QFileInfo fi (_path);

      _file = File::createFile (fi.absolutePath () + "/", fi.fileName (),
                                nullptr, File::Type_max);
      if (!_file)
         {
         error = QObject::tr ("This is not a stack Paperman can read");
         return false;
         }
      err_info *err = _file->load ();
      if (err)
         {
         error = QString::fromUtf8 (err->errstr);
         return false;
         }
      return true;
      }

   int pageCount () override
      {
      return _file->pagecount ();
      }

   QSizeF pageSize (int page) override
      {
      QSize size, true_size, dpi;
      QDateTime timestamp;
      int bpp, image_size, compressed_size;

      if (_file->getImageInfo (page, size, true_size, bpp, image_size,
                               compressed_size, timestamp)
          || size.isEmpty ())
         return QSizeF (8.27 * 72, 11.69 * 72);  // A4, until it is drawn
      if (max ()->getDpi (page, dpi) || dpi.width () <= 0
          || dpi.height () <= 0)
         dpi = QSize (scan_dpi, scan_dpi);
      return toPoints (size, dpi.width (), dpi.height ());
      }

   QImage render (int page, int width) override
      {
      if (page != _full_page)
         {
         QImage image;
         QSize size, true_size;
         int bpp;

         _full = QImage ();
         _full_page = -1;
         if (_file->getImage (page, false, image, size, true_size, bpp,
                              false))
            return QImage ();

         // the image may be padded out beyond the page
         if (size.isValid () && !size.isEmpty ()
             && (size.width () < image.width ()
                 || size.height () < image.height ()))
            image = image.copy (QRect (QPoint (0, 0), size));
         _full = image;
         _full_page = page;
         }
      return scaledTo (_full, width);
      }

   QImage thumbnail (int page, int width) override
      {
      QImage image;

      if (!max ()->getPreviewImage (page, image, false) && !image.isNull ()
          && image.width () >= width / 2)
         return scaledTo (image, width);
      return render (page, width);
      }

   QList<Viewerword> words (int page) override
      {
      QList<Viewerword> out;
      OcrPage ocr;

      if (!_file->getPageOcr (page, ocr) && !ocr.isEmpty ()
          && !ocr.size.isEmpty ())
         {
         double w = ocr.size.width (), h = ocr.size.height ();

         for (const OcrWord &word : ocr.words)
            {
            QRectF box (word.box.x () / w, word.box.y () / h,
                        word.box.width () / w, word.box.height () / h);

            out << Viewerword {word.text, box, word.line};
            }
         return out;
         }

      // text without where it is, as from an older scan
      QString text = _file->textOfPage (page);
      const QStringList lines = text.split ('\n');

      for (int line = 0; line < lines.size (); line++)
         {
         const QStringList parts = lines [line].simplified ().split (' ',
            Qt::SkipEmptyParts);

         for (const QString &part : parts)
            out << Viewerword {part, QRectF (), line};
         }
      return out;
      }

   QString pageName (int page) override
      {
      QString title;

      if (_file->getPageTitle (page, title))
         return QString ();
      return title;
      }

   QList<QPair<QString, QString>> properties () override
      {
      QList<QPair<QString, QString>> props;
      static const struct
         {
         File::e_annot type;
         const char *name;
         } annots [] = {
            {File::Annot_title, QT_TRANSLATE_NOOP ("Viewerdoc", "Title")},
            {File::Annot_author, QT_TRANSLATE_NOOP ("Viewerdoc", "Author")},
            {File::Annot_keywords,
               QT_TRANSLATE_NOOP ("Viewerdoc", "Keywords")},
            {File::Annot_notes, QT_TRANSLATE_NOOP ("Viewerdoc", "Notes")},
         };

      addFileProperties (props, _path);
      props << qMakePair (QObject::tr ("Kind"),
                          QObject::tr ("Paperman stack (.max)"));
      props << qMakePair (QObject::tr ("Pages"),
                          QString::number (pageCount ()));
      if (pageCount ())
         {
         QSize dpi;

         props << qMakePair (QObject::tr ("Page size"),
                             sizeText (pageSize (0)));
         if (!max ()->getDpi (0, dpi) && dpi.width () > 0)
            props << qMakePair (QObject::tr ("Resolution"),
                                QObject::tr ("%1 dpi").arg (dpi.width ()));
         }
      for (const auto &annot : annots)
         {
         QString text;

         if (!_file->getAnnot (annot.type, text) && !text.isEmpty ())
            props << qMakePair (QCoreApplication::translate ("Viewerdoc",
                                                             annot.name),
                                text);
         }
      return props;
      }

   bool savePdf (const QString &dest, QString &error) override
      {
      QFileInfo fi (dest);
      std::unique_ptr<File> fnew (File::createFile (fi.absolutePath () + "/",
                                                    fi.fileName (), nullptr,
                                                    File::Type_pdf));
      err_info *err;

      if (!fnew)
         {
         error = QObject::tr ("PDFs cannot be written here");
         return false;
         }
      QFile::remove (dest);
      Operation op (QObject::tr ("Saving"), pageCount (), nullptr);

      err = fnew->create ();
      if (!err)
         err = _file->copyTo (fnew.get (), 3, op);
      if (!err)
         err = fnew->flush ();
      if (err)
         {
         error = QString::fromUtf8 (err->errstr);
         fnew.reset ();
         QFile::remove (dest);
         return false;
         }
      return true;
      }

private:
   Filemax *max () { return static_cast<Filemax *> (_file); }

   QString _path;
   File *_file = nullptr;
   QImage _full;          //!< the last page drawn, as it is in the file
   int _full_page = -1;   //!< which page that is
   };


#ifdef CONFIG_use_poppler

/** the pages of a PDF, drawn by Poppler at the size they are wanted */
class Pdfsource : public Viewersource
   {
public:
   explicit Pdfsource (const QString &path) : _path (path) {}

   bool open (QString &error) override
      {
#if QT_VERSION >= 0x060000
      _doc = Poppler::Document::load (_path);
#else
      _doc.reset (Poppler::Document::load (_path));
#endif
      if (!_doc)
         {
         error = QObject::tr ("This PDF cannot be read");
         return false;
         }
      if (_doc->isLocked ())
         {
         error = QObject::tr ("This PDF is locked with a password");
         return false;
         }
      _doc->setRenderHint (Poppler::Document::Antialiasing);
      _doc->setRenderHint (Poppler::Document::TextAntialiasing);
      return true;
      }

   int pageCount () override
      {
      return _doc->numPages ();
      }

   QSizeF pageSize (int page) override
      {
      auto pg = loadPage (page);

      return pg ? pg->pageSizeF () : QSizeF (595, 842);
      }

   QImage render (int page, int width) override
      {
      auto pg = loadPage (page);

      if (!pg)
         return QImage ();
      QSizeF pts = pg->pageSizeF ();
      if (pts.width () <= 0)
         return QImage ();
      double dpi = width * 72.0 / pts.width ();

      return pg->renderToImage (dpi, dpi);
      }

   QList<Viewerword> words (int page) override
      {
      QList<Viewerword> out;
      auto pg = loadPage (page);

      if (!pg)
         return out;
      QSizeF pts = pg->pageSizeF ();
      if (pts.isEmpty ())
         return out;

      int line = 0;
#if QT_VERSION >= 0x060000
      const auto boxes = pg->textList ();

      for (const auto &tb : boxes)
         {
         Poppler::TextBox *box = tb.get ();
#else
      const QList<Poppler::TextBox *> boxes = pg->textList ();

      for (Poppler::TextBox *box : boxes)
         {
#endif
         QRectF bb = box->boundingBox ();

         out << Viewerword {box->text (),
                            QRectF (bb.x () / pts.width (),
                                    bb.y () / pts.height (),
                                    bb.width () / pts.width (),
                                    bb.height () / pts.height ()),
                            line};
         // the last word of a line leads to no other
         if (!box->nextWord ())
            line++;
         }
#if QT_VERSION < 0x060000
      qDeleteAll (boxes);
#endif
      return out;
      }

   QString pageName (int page) override
      {
      auto pg = loadPage (page);

      if (!pg)
         return QString ();
      return pg->label ();
      }

   QList<QPair<QString, QString>> properties () override
      {
      QList<QPair<QString, QString>> props;
      static const struct
         {
         const char *key;
         const char *name;
         } infos [] = {
            {"Title", QT_TRANSLATE_NOOP ("Viewerdoc", "Title")},
            {"Author", QT_TRANSLATE_NOOP ("Viewerdoc", "Author")},
            {"Subject", QT_TRANSLATE_NOOP ("Viewerdoc", "Subject")},
            {"Keywords", QT_TRANSLATE_NOOP ("Viewerdoc", "Keywords")},
            {"Creator", QT_TRANSLATE_NOOP ("Viewerdoc", "Made with")},
            {"Producer", QT_TRANSLATE_NOOP ("Viewerdoc", "Written by")},
         };

      addFileProperties (props, _path);
      props << qMakePair (QObject::tr ("Kind"), QObject::tr ("PDF"));
      props << qMakePair (QObject::tr ("Pages"),
                          QString::number (pageCount ()));
      if (pageCount ())
         props << qMakePair (QObject::tr ("Page size"),
                             sizeText (pageSize (0)));
      for (const auto &info : infos)
         {
         QString text = _doc->info (info.key).trimmed ();

         if (!text.isEmpty ())
            props << qMakePair (QCoreApplication::translate ("Viewerdoc",
                                                             info.name),
                                text);
         }
      return props;
      }

   bool savePdf (const QString &dest, QString &error) override
      {
      if (QFileInfo (dest).absoluteFilePath ()
          == QFileInfo (_path).absoluteFilePath ())
         return true;
      QFile::remove (dest);
      if (!QFile::copy (_path, dest))
         {
         error = QObject::tr ("The PDF cannot be copied there");
         return false;
         }
      return true;
      }

private:
   std::unique_ptr<Poppler::Page> loadPage (int page)
      {
      if (page < 0 || page >= _doc->numPages ())
         return nullptr;
#if QT_VERSION >= 0x060000
      return _doc->page (page);
#else
      return std::unique_ptr<Poppler::Page> (_doc->page (page));
#endif
      }

   QString _path;
   std::unique_ptr<Poppler::Document> _doc;
   };

#endif // CONFIG_use_poppler


/** the pages of an image file: one for most, more for a TIFF which holds
    several */
class Imagesource : public Viewersource
   {
public:
   explicit Imagesource (const QString &path) : _path (path) {}

   bool open (QString &error) override
      {
      QImageReader reader (_path);
      int count;

      reader.setAutoTransform (true);
      count = std::max (reader.imageCount (), 1);
      for (int i = 0; i < count; i++)
         {
         if (i && !reader.jumpToNextImage ())
            break;
         QImage image = reader.read ();
         if (image.isNull ())
            break;
         _pages << image;
         }
      if (_pages.isEmpty ())
         {
         error = reader.errorString ();
         return false;
         }
      return true;
      }

   int pageCount () override
      {
      return _pages.size ();
      }

   QSizeF pageSize (int page) override
      {
      const QImage &image = _pages [page];
      double dpi_x = image.dotsPerMeterX () * 0.0254;
      double dpi_y = image.dotsPerMeterY () * 0.0254;

      // many images say 72 or 96 whatever they are, or nothing
      if (dpi_x < 100 || dpi_y < 100)
         dpi_x = dpi_y = image_dpi;
      return toPoints (image.size (), dpi_x, dpi_y);
      }

   QImage render (int page, int width) override
      {
      return scaledTo (_pages [page], width);
      }

   QList<Viewerword> words (int) override
      {
      return QList<Viewerword> ();
      }

   QList<QPair<QString, QString>> properties () override
      {
      QList<QPair<QString, QString>> props;
      QByteArray format = QImageReader::imageFormat (_path);

      addFileProperties (props, _path);
      props << qMakePair (QObject::tr ("Kind"),
                          QObject::tr ("%1 image")
                          .arg (QString::fromLatin1 (format).toUpper ()));
      props << qMakePair (QObject::tr ("Pages"),
                          QString::number (pageCount ()));
      props << qMakePair (QObject::tr ("Pixels"),
                          QObject::tr ("%1 × %2")
                          .arg (_pages [0].width ())
                          .arg (_pages [0].height ()));
      return props;
      }

   bool savePdf (const QString &dest, QString &error) override
      {
      QPdfWriter writer (dest);
      QPainter painter;

      writer.setCreator (QStringLiteral ("Paperman Viewer"));
      for (int i = 0; i < _pages.size (); i++)
         {
         QSizeF pts = pageSize (i);

         writer.setPageSize (QPageSize (pts, QPageSize::Point));
         writer.setPageMargins (QMarginsF ());
         if (!i)
            {
            if (!painter.begin (&writer))
               {
               error = QObject::tr ("The PDF cannot be written there");
               return false;
               }
            }
         else
            {
            writer.newPage ();
            }
         painter.drawImage (QRect (QPoint (0, 0),
                                   QSize (writer.width (), writer.height ())),
                            _pages [i]);
         }
      painter.end ();
      return true;
      }

private:
   QString _path;
   QList<QImage> _pages;
   };


Viewersource *Viewersource::create (const QString &path)
   {
   QString ext = QFileInfo (path).suffix ().toLower ();

   if (ext == "max")
      return new Maxsource (path);
#ifdef CONFIG_use_poppler
   if (ext == "pdf")
      return new Pdfsource (path);
#endif
   if (!QImageReader::imageFormat (path).isEmpty ())
      return new Imagesource (path);
   return nullptr;
   }


Viewerworker::Viewerworker (QObject *parent)
      : QThread (parent)
   {
   }


Viewerworker::~Viewerworker ()
   {
   shutdown ();
   }


void Viewerworker::add (const QString &key, Job job)
   {
   QMutexLocker locker (&_lock);

   for (int i = 0; i < _jobs.size (); i++)
      if (_jobs [i].first == key)
         {
         _jobs.removeAt (i);
         break;
         }
   _jobs.prepend (qMakePair (key, job));
   _wake.wakeOne ();
   }


void Viewerworker::drop (const QString &prefix)
   {
   QMutexLocker locker (&_lock);

   for (int i = _jobs.size () - 1; i >= 0; i--)
      if (_jobs [i].first.startsWith (prefix))
         _jobs.removeAt (i);
   }


void Viewerworker::runNow (Job job)
   {
   if (!isRunning ())
      {
      job ();
      return;
      }

   QSemaphore done;

   add (QString (), [&done, job] () {
      job ();
      done.release ();
      });
   done.acquire ();
   }


void Viewerworker::shutdown ()
   {
      {
      QMutexLocker locker (&_lock);

      _jobs.clear ();
      _stop = true;
      _wake.wakeOne ();
      }
   wait ();
   }


void Viewerworker::run ()
   {
   forever
      {
      Job job;

         {
         QMutexLocker locker (&_lock);

         while (!_stop && _jobs.isEmpty ())
            _wake.wait (&_lock);
         if (_stop)
            return;
         job = _jobs.takeFirst ().second;
         }
      job ();
      }
   }


Viewerdoc::Viewerdoc (QObject *parent)
      : QObject (parent)
   {
   qRegisterMetaType<QList<Viewerhit>> ("QList<Viewerhit>");
   }


Viewerdoc::~Viewerdoc ()
   {
   close ();
   }


bool Viewerdoc::open (const QString &path, QString &error)
   {
   std::unique_ptr<Viewersource> source (Viewersource::create (path));

   close ();
   if (!QFileInfo (path).isFile ())
      {
      error = tr ("There is no such file");
      return false;
      }
   if (!source)
      {
      error = tr ("Paperman Viewer cannot show this kind of file");
      return false;
      }
   if (!source->open (error))
      return false;

   int count = source->pageCount ();
   if (count <= 0)
      {
      error = tr ("There are no pages in it");
      return false;
      }
   for (int page = 0; page < count; page++)
      {
      QString name = source->pageName (page).trimmed ();

      // a name which only says which page it is says nothing more
      if (name == QString::number (page + 1)
          || name == QString ("Page %1").arg (page + 1))
         name.clear ();
      _sizes << source->pageSize (page);
      _names << name;
      }
   _source = source.release ();
   _path = path;
   _worker = new Viewerworker (this);
   _worker->start ();
   return true;
   }


void Viewerdoc::close ()
   {
   if (_worker)
      {
      _worker->shutdown ();
      delete _worker;
      _worker = nullptr;
      }
   delete _source;
   _source = nullptr;
   _path.clear ();
   _sizes.clear ();
   _names.clear ();
   for (int kind = 0; kind < Kind_count; kind++)
      {
      _images [kind].clear ();
      _pending [kind].clear ();
      }
   _generation++;
   clearFind ();
   }


QSizeF Viewerdoc::pageSize (int page) const
   {
   return page >= 0 && page < _sizes.size () ? _sizes [page] : QSizeF ();
   }


QString Viewerdoc::pageName (int page) const
   {
   return page >= 0 && page < _names.size () ? _names [page] : QString ();
   }


void Viewerdoc::request (int page, int width, e_kind kind)
   {
   if (!_source || page < 0 || page >= pageCount () || width <= 0)
      return;
   if (_pending [kind].value (page) == width)
      return;

   const QImage &have = _images [kind].value (page);
   if (!have.isNull () && have.width () == width)
      return;

   Viewersource *source = _source;
   int generation = _generation;
   QString key = QString ("%1:%2").arg (kind).arg (page);

   _pending [kind].insert (page, width);
   _worker->add (key, [this, source, page, width, kind, generation] () {
      QImage image = kind == Kind_thumb ? source->thumbnail (page, width)
                                        : source->render (page, width);

      QMetaObject::invokeMethod (this,
                                 [this, page, kind, width, image,
                                  generation] () {
         imageReady (page, kind, width, image, generation);
         }, Qt::QueuedConnection);
      });
   }


void Viewerdoc::dropRequests (e_kind kind)
   {
   if (!_worker)
      return;
   _worker->drop (QString ("%1:").arg (kind));
   _pending [kind].clear ();
   }


void Viewerdoc::imageReady (int page, int kind, int width,
                            const QImage &image, int generation)
   {
   if (generation != _generation)
      return;
   if (_pending [kind].value (page) == width)
      _pending [kind].remove (page);
   if (image.isNull ())
      return;
   _images [kind].insert (page, image);
   emit rendered (page, kind);
   }


QImage Viewerdoc::image (int page, e_kind kind) const
   {
   return _images [kind].value (page);
   }


void Viewerdoc::forgetImagesExcept (const QList<int> &keep)
   {
   QHash<int, QImage> &images = _images [Kind_page];

   if (images.size () <= keep.size () + keep_pages)
      return;
   for (auto it = images.begin (); it != images.end (); )
      {
      if (keep.contains (it.key ()))
         ++it;
      else
         it = images.erase (it);
      }
   }


QImage Viewerdoc::renderNow (int page, int width)
   {
   QImage image;
   Viewersource *source = _source;

   if (!source || page < 0 || page >= pageCount ())
      return image;
   _worker->runNow ([&image, source, page, width] () {
      image = source->render (page, width);
      });
   return image;
   }


void Viewerdoc::find (const QString &text)
   {
   clearFind ();
   _find_text = text.simplified ();
   if (_find_text.isEmpty () || !_source)
      return;

   Viewersource *source = _source;
   int generation = _find_generation;
   QString want = _find_text;

   _finding = true;
   _find_left = pageCount ();
   _searched.fill (false, pageCount ());

   // the newest job goes first, so the last page is added first
   for (int page = pageCount () - 1; page >= 0; page--)
      _worker->add (QString ("f:%1").arg (page),
                    [this, source, page, want, generation] () {
         QList<Viewerhit> hits;

         for (const QList<QRectF> &boxes : match (source->wordsOf (page),
                                                  want))
            hits << Viewerhit {page, boxes};
         QMetaObject::invokeMethod (this, [this, page, hits, generation] () {
            pageSearched (page, hits, generation);
            }, Qt::QueuedConnection);
         });
   }


void Viewerdoc::clearFind ()
   {
   if (_worker)
      _worker->drop ("f:");
   _find_generation++;
   _find_text.clear ();
   _hits.clear ();
   _finding = false;
   _find_left = 0;
   _searched.clear ();
   }


void Viewerdoc::pageSearched (int page, const QList<Viewerhit> &hits,
                              int generation)
   {
   if (generation != _find_generation)
      return;
   if (page >= 0 && page < _searched.size ())
      _searched.setBit (page);
   if (!hits.isEmpty ())
      {
      // keep them in page order, whichever page is looked at first
      auto at = std::upper_bound (_hits.begin (), _hits.end (), page,
                                  [] (int pg, const Viewerhit &hit) {
         return pg < hit.page;
         });
      int pos = at - _hits.begin ();

      for (const Viewerhit &hit : hits)
         _hits.insert (pos++, hit);
      }
   if (--_find_left <= 0)
      _finding = false;
   emit found ();
   if (!_finding)
      emit findDone (_hits.size ());
   }


QList<QPair<QString, QString>> Viewerdoc::properties ()
   {
   QList<QPair<QString, QString>> props;
   Viewersource *source = _source;

   if (source)
      _worker->runNow ([&props, source] () {
         props = source->properties ();
         });
   return props;
   }


bool Viewerdoc::savePdf (const QString &dest, QString &error)
   {
   Viewersource *source = _source;
   bool ok = false;

   if (!source)
      {
      error = tr ("No file is open");
      return false;
      }
   _worker->runNow ([&] () {
      ok = source->savePdf (dest, error);
      });
   return ok;
   }


QList<QList<QRectF>> Viewerdoc::match (const QList<Viewerword> &words,
                                       const QString &text)
   {
   QList<QList<QRectF>> out;
   QString want = text.simplified ().toCaseFolded ();
   QString all;
   QList<int> starts;

   if (want.isEmpty ())
      return out;

   // the words in one string, each after a space, with where each starts
   for (const Viewerword &word : words)
      {
      if (!all.isEmpty ())
         all += ' ';
      starts << all.size ();
      all += word.text.toCaseFolded ();
      }

   for (int pos = all.indexOf (want); pos != -1;
        pos = all.indexOf (want, pos + want.size ()))
      {
      int end = pos + want.size ();
      QList<QRectF> boxes;
      int box_line = -1;

      // the words it touches, with a box for each line they are on
      for (int i = 0; i < words.size (); i++)
         {
         int word_end = starts [i] + words [i].text.size ();

         if (word_end <= pos || starts [i] >= end)
            continue;
         if (words [i].box.isEmpty ())
            continue;
         if (words [i].line == box_line)
            boxes.last () = boxes.last ().united (words [i].box);
         else
            boxes << words [i].box;
         box_line = words [i].line;
         }
      out << boxes;
      }
   return out;
   }


bool Viewerdoc::canView (const QString &path)
   {
   QString ext = QFileInfo (path).suffix ().toLower ();

   if (ext == "max")
      return true;
#ifdef CONFIG_use_poppler
   if (ext == "pdf")
      return true;
#endif
   return QImageReader::supportedImageFormats ().contains (ext.toLatin1 ());
   }


QString Viewerdoc::fileFilter ()
   {
   QStringList pats {"*.max"};
   QStringList images;

#ifdef CONFIG_use_poppler
   pats << "*.pdf";
#endif
   for (const QByteArray &fmt : QImageReader::supportedImageFormats ())
      images << "*." + QString::fromLatin1 (fmt);
   pats << images;
   return tr ("Pages (%1)").arg (pats.join (' ')) + ";;"
      + tr ("Paperman stacks (*.max)") + ";;"
#ifdef CONFIG_use_poppler
      + tr ("PDFs (*.pdf)") + ";;"
#endif
      + tr ("Images (%1)").arg (images.join (' ')) + ";;"
      + tr ("All files (*)");
   }
