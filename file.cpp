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


#include <QBuffer>
#include <QDebug>

#include <csetjmp>
#include "jpeglib.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QDataStream>
#include <QTransform>
#include <QPixmap>
#include <QTextStream>
#include <QtConcurrent>

#include "config.h"
#ifndef QT_NO_WIDGETS
#include "desk.h"
#endif
#include "err.h"
#include "file.h"
#include "ocrpage.h"
#include "pagecover.h"
#include "filejpeg.h"
#include "imageadjust.h"
#include "filemax.h"
#include "fileother.h"
#ifndef CONFIG_no_pdf
#include "filepdf.h"
#endif
#ifndef QT_NO_WIDGETS
#include "mainwindow.h"
#include "maxview.h"
#endif
#include "mem.h"
#include "op.h"
#include "utils.h"


#if QT_VERSION >= 0x040400
#define USE_24BPP
#endif


/** encode a QImage as a greyscale JPEG using libjpeg directly
 *
 * Qt's JPEG encoder always produces RGB output even for greyscale data.
 * This function computes luminance from the RGB32 pixels and feeds
 * single-channel rows to libjpeg for a compact greyscale JPEG.
 *
 * @param image     source image (must be Format_RGB32 or Format_ARGB32)
 * @param quality   JPEG quality 1-100
 * @return          JPEG data, or empty on failure
 */
static QByteArray encodeGreyJpeg (const QImage &image, int quality)
   {
   QImage rgb = image;
   if (rgb.format () != QImage::Format_RGB32 &&
       rgb.format () != QImage::Format_ARGB32)
      rgb = rgb.convertToFormat (QImage::Format_RGB32);
   int w = rgb.width ();
   int h = rgb.height ();

   struct jpeg_compress_struct cinfo;
   struct jpeg_error_mgr jerr;
   unsigned char *buf = nullptr;
   unsigned long buf_size = 0;

   cinfo.err = jpeg_std_error (&jerr);
   jpeg_create_compress (&cinfo);
   jpeg_mem_dest (&cinfo, &buf, &buf_size);

   cinfo.image_width = w;
   cinfo.image_height = h;
   cinfo.input_components = 1;
   cinfo.in_color_space = JCS_GRAYSCALE;
   jpeg_set_defaults (&cinfo);
   jpeg_set_quality (&cinfo, quality, TRUE);
   jpeg_start_compress (&cinfo, TRUE);

   QByteArray row_buf (w, 0);
   while (cinfo.next_scanline < (unsigned)h)
      {
      const QRgb *line = (const QRgb *)rgb.constScanLine (cinfo.next_scanline);
      uchar *grey = (uchar *)row_buf.data ();
      for (int x = 0; x < w; x++)
         grey[x] = (uchar)((qRed (line[x]) * 299 + qGreen (line[x]) * 587
                             + qBlue (line[x]) * 114) / 1000);
      JSAMPROW row_ptr = grey;
      jpeg_write_scanlines (&cinfo, &row_ptr, 1);
      }

   jpeg_finish_compress (&cinfo);
   QByteArray result ((const char *)buf, buf_size);
   free (buf);
   jpeg_destroy_compress (&cinfo);
   return result;
   }



static QPixmap *unknown = 0;


File::File (const QString &dir, const QString &fname, Desk *desk, e_type type)
      : QObject (0)
   {
   setup ();
   _dir = dir;    // must have trailing /
   updateFilename (fname);

   _desk = desk;
   _type = type;
   }


File::~File ()
   {
//    if (_max)
//       max_close (_max);
//    if (_pixmap)
//       delete _pixmap;
   }


File::File (File *orig, Desk *new_desk)
   {
   setup ();
   _desk = new_desk;
   _ref_to = orig;
   _type = orig->_type;
   _pixmap = orig->_pixmap;
   _filename = orig->_filename;
   _basename = orig->_basename;
   _leaf = orig->_leaf;
   _ext = orig->_ext;
   _pathname = orig->_pathname;
   _pagenum = orig->_pagenum;
   _listedPagecount = orig->_listedPagecount;
   _listedTitles = orig->_listedTitles;
   _titlesListed = orig->_titlesListed;
   _size = orig->_size;
   _preview_maxsize = orig->_preview_maxsize;
   _title_maxsize = orig->_title_maxsize;
   _pagename_maxsize = orig->_pagename_maxsize;
   _cover_state = orig->_cover_state;
   _cover_page = orig->_cover_page;
   _cover_text = orig->_cover_text;
   _cover_size = orig->_cover_size;
   _cover_mtime = orig->_cover_mtime;
   _cover_bytes = orig->_cover_bytes;
   _disk_mtime = orig->_disk_mtime;
   _disk_bytes = orig->_disk_bytes;
   _valid = orig->_valid;
   }


void File::setup (void)
   {
   _pagenum = 0;
   _size = 0;
   _timestamp = QDateTime::currentDateTime ();
   _order = 0;
   _err = 0;
   _valid = false;
   _preview_maxsize = QSize (-1, -1);
   _title_maxsize = QSize (-1, -1);
   _pagename_maxsize = QSize (-1, -1);
   _order = -1;
   _annot_loaded = false;
   _env_loaded = false;
   _ref_to = 0;
   }


/* This is made when first wanted, not when a File is: the server makes
   Files on worker threads, where under Qt 5 even a null pixmap cannot be
   made without a GUI application */
QPixmap File::unknownPixmap (void)
   {
   if (!unknown)
      {
#ifndef QT_NO_WIDGETS
      unknown = new QPixmap (utilIconPixmap ("unknown", 64));
      Q_ASSERT (!unknown->isNull ());
#else
      /* the server has no icons and never shows this.  It runs with a
         QCoreApplication, which can hold a null pixmap but not draw
         one: a pixmap with a size aborts with "QGuiApplication
         required" */
      unknown = new QPixmap ();
#endif
      }
   return *unknown;
   }


Desk *File::desk (void)
   {
   return _desk;
   }


void File::setDesk (Desk *desk)
   {
   _desk = desk;
   }


File::e_type File::type (void)
   {
   return _type;
   }


void File::updateFilename (const QString &fname)
   {
   _filename = fname;
   _leaf = removeExtension (_filename, _ext);
   _pathname = _dir + _filename;
   if (_ext == ".max")
      _basename = _leaf;
   else
      _basename = _filename;
   }


void File::movedTo (const QString &dir, const QString &fname)
   {
   _dir = dir;
   updateFilename (fname);
   }


QString File::typeName (e_type type)
   {
   return QString ("Other,Max,PDF,JPEG").section (',', type, type);
   }


QString File::typeName (void)
   {
   return typeName (_type);
   }

QString File::typeExt (e_type type)
   {
   return QString (",.max,.pdf,.jpg").section (',', type, type);
   }

QString File::newStackName (const QString &base, e_type type)
   {
   if (type == Type_jpeg)
      return base + UTIL_PAGE_PREFIX "1" + typeExt (type);
   return base + typeExt (type);
   }

QString File::stackLeaf (void)
   {
   QString base, ext;
   int pagenum;

   if (_type == Type_jpeg && decodePageNumber (_filename, base, pagenum, ext))
      return base;
   return _leaf;
   }

File::e_type extToType (const QString &in_ext)
{
   QString ext = in_ext.toLower ();

   //FIXME: there should be an associate config for doing this
   if (ext == "max")
      return File::Type_max;
   else if (ext == "pdf")
      return File::Type_pdf;
   else if (ext == "jpg" || ext == "jpeg")
      return File::Type_jpeg;
   else
      return File::Type_other;
}

bool File::extMatchesType (const QString &ext)
{
   return type () == extToType (ext);
}

File::e_type File::typeFromName (const QString &fname)
   {
   QFileInfo fi (fname);
   QString ext = fi.suffix ();

   return extToType (ext);
   }


bool File::canJoin (const QString &dest, const QString &fname)
   {
   e_type type = typeFromName (dest);

   return type == Type_max || type == Type_pdf || type == typeFromName (fname);
   }


static QStringList env_names = QString ("from,to,subject,notes").split (',');


File::e_env File::envFromName (const QString &name)
   {
   for (int i = 0; i < File::Env_count; i++)
      if (name == env_names [i])
         return (File::e_env)i;
   return File::Env_count;
   }


QString File::envToName (File::e_env env)
   {
   return env_names [env];
   }


File *File::createFile (const QString &dir, const QString fname, Desk *desk, e_type type)
   {
//    QFileInfo fi (dir, fname);
//    QString ext = fi.suffix ();
   File *f;

   switch (type)
      {
      case Type_max :
         f = new Filemax (dir, fname, desk);
         break;

      case Type_pdf :
#ifdef CONFIG_no_pdf
         /* Built with no PDF libraries, as the browser's is, which shows
            only stacks on a server. The server draws each page of a PDF
            into a max stack of its own, so it is read as a max stack
            whose pages come one at a time */
         f = new Filemax (dir, fname, desk);
#else
         f = new Filepdf (dir, fname, desk);
#endif
         break;

      case Type_jpeg :
         f = new Filejpeg (dir, fname, desk);
         break;

      case Type_other :
         f = new Fileother (dir, fname, desk);
         break;

      default :
#ifndef QT_NO_WIDGETS
         Mainwidget::singleton()->complain(err_make(ERRFN,
                                                    ERR_file_type_unsupported1,
                                                    qPrintable(typeName (type))));
#else
         qWarning() << "Unsupported file type:" << typeName(type);
#endif
         f = new Fileother (dir, fname, desk);
      }
   return f;
   }


Filepage *File::createPage (e_type type)
   {
   Filepage *fp;

   switch (type)
      {
      case Type_max :
         fp = new Filemaxpage ();
         break;

      case Type_jpeg :
         fp = new Filejpegpage ();
         break;

      case Type_pdf :
      case Type_other :
      default :
         fp = new Filepage ();
         break;
      }
   return fp;
   }


void File::setPos (QPoint pos)
   {
   /* QT crashes when any position is -ve because its
      int QDynamicListViewBase::itemIndex(const QListViewItem &item) const

      function returns -1 for an index. We then return QModelIndex() for its
      model index and then there is an assertion failure
      */
   if (pos.x () < 0)
      pos.setX (0);
   if (pos.y () < 0)
      pos.setY (0);
   _pos = pos;
   }


err_info *File::putPageTitles (const QMap<int, QString> &titles)
   {
   for (auto it = titles.cbegin (); it != titles.cend (); ++it)
      {
      QString title = it.value ();

      CALL (renamePage (it.key (), title));
      }
   return NULL;
   }


err_info *File::getPageTime (int, QDateTime &)
   {
   return not_impl ();
   }


err_info *File::putPageTimes (const QMap<int, QDateTime> &)
   {
   return not_impl ();
   }


QString File::getAnnotName (e_annot type)
   {
   return QString ("Author,Title,Keywords,Notes").section (',', type, type);
   }


void File::setPagenum (int pagenum)
   {
   _pagenum = pagenum;
   }


void File::setPreviewMaxsize (QSize size)
   {
//    qDebug () << "setPreviewMaxsize" << size;
   _preview_maxsize = size;
   }


void File::setTitleMaxsize (QSize size)
   {
   _title_maxsize = size;
   }


void File::setPagenameMaxsize (QSize size)
   {
   _pagename_maxsize = size;
   }


QSize File::previewMaxsize (void)
   {
   return _preview_maxsize;
   }


QSize File::titleMaxsize (void)
   {
   return _title_maxsize;
   }


QSize File::pagenameMaxsize (void)
   {
   return _pagename_maxsize;
   }


void File::decodeFile (QString &line, bool read_sizes)
   {
   QStringList args = line.split (',');
   setPos (QPoint (args [0].toInt (), args [1].toInt ()));

   setPagenum (args [2].toInt ());
   if (args.size () >= 9 && read_sizes)
      {
      /* we can additionally store the pixmap maxsize, and text maxsize */
      setPreviewMaxsize (QSize (args [3].toInt (), args [4].toInt ()));
      setTitleMaxsize (QSize (args [5].toInt (), args [6].toInt ()));
      setPagenameMaxsize (QSize (args [7].toInt (), args [8].toInt ()));
      decodeCover (args.mid (9));
      }
   }


void File::decodeCover (const QStringList &args)
   {
   // the cover's page, then the stack's time and size when it was found
   if (args.size () < 3)
      return;

   bool ok_page, ok_mtime, ok_bytes;
   int pagenum = args [0].toInt (&ok_page);
   qint64 mtime = args [1].toLongLong (&ok_mtime);
   qint64 bytes = args [2].toLongLong (&ok_bytes);

   if (!ok_page || !ok_mtime || !ok_bytes || pagenum < -1 || mtime <= 0)
      return;

   // then, for a cover, how big it is shown and the cover itself
   QSize size;
   Pagecover cover;

   if (pagenum >= 0)
      {
      if (args.size () < 6)
         return;
      size = QSize (args [3].toInt (), args [4].toInt ());
      if (size.isEmpty ()
          || !Pagecover::parse (QStringList (args.mid (5)).join (','),
                                cover))
         return;
      }
   _cover_state = Cover_noted;
   _cover_page = pagenum;
   _cover_text = cover.toString ();
   _cover_size = size;
   _cover_mtime = mtime;
   _cover_bytes = bytes;
   }


void File::encodeFile (QTextStream &stream)
   {
   stream << _filename << '=' << _pos.x () << ',' << _pos.y () << "," << _pagenum << ",";
   stream << _preview_maxsize.width () << ',' << _preview_maxsize.height () << ',';
   stream << _title_maxsize.width () << ',' << _title_maxsize.height () << ',';
   stream << _pagename_maxsize.width () << ',' << _pagename_maxsize.height ();

   /* the cover, as found in the pages, with the stack's time and size
      then, so that it is looked for again only once the stack changes */
   if ((_cover_state == Cover_known || _cover_state == Cover_noted)
       && _cover_mtime)
      {
      stream << ',' << _cover_page << ',' << _cover_mtime << ','
             << _cover_bytes;
      if (_cover_page >= 0)
         stream << ',' << _cover_size.width () << ','
                << _cover_size.height () << ',' << _cover_text;
      }
   stream << '\n';
   }


QString File::filename (void) const
   {
   return _filename;
   }


QString &File::basename (void)
   {
   return _basename;
   }


QString &File::leaf (void)
{
   return _leaf;
}


QString &File::ext (void)
{
return _ext;
}


bool File::intersects (QRect &base)
   {
   QRect rect (_pos.x (), _pos.y (), base.width (), base.height ());

   return base.intersects (rect);
   }


QPoint &File::pos (void)
   {
   return _pos;
   }


QString File::pathname (void)
   {
   return _pathname;
   }


int File::order (void) const
   {
   return _order;
   }


void File::setOrder (int order)
   {
   _order = order;
   }


void File::setTime (QDateTime dt)
   {
   _timestamp = dt;
   }


QDateTime File::time (void) const
   {
   return _timestamp;
   }


err_info *File::reorderPages (const QVector<int> &)
   {
   return not_impl ();
   }


err_info *File::checkOrder (const QVector<int> &order)
   {
   QVector<bool> seen (pagecount ());

   if (order.size () != pagecount ())
      return err_make (ERRFN, ERR_page_number_out_of_range2,
                       order.size (), pagecount ());
   for (int pagenum : order)
      {
      if (pagenum < 0 || pagenum >= seen.size () || seen [pagenum])
         return err_make (ERRFN, ERR_page_number_out_of_range2, pagenum,
                          pagecount () - 1);
      seen [pagenum] = true;
      }
   return NULL;
   }


QString File::pageTitle (int pagenum)
   {
   err_info *err;
   QString title;

   if (!_valid)
      return ""; //tr ("<error: no maxdesk>");
   if (pagenum == -1)
      pagenum = _pagenum;
   err = getPageTitle (pagenum, title);

   // a stack not read yet may have its titles from the server's listing
   if ((err || title.isEmpty ()) && !pagecount ())
      title = _listedTitles.value (pagenum);
   if (title.isEmpty ())
      title = QString (tr ("Page %1")).arg (pagenum + 1);
   return title;
   }


void File::setListedTitles (const QMap<int, QString> &titles)
   {
   if (_titlesListed && titles == _listedTitles)
      return;
   _listedTitles = titles;
   _titlesListed = true;
   _pagename_maxsize = QSize (-1, -1);
   }


bool File::valid (void)
   {
   return _valid;
   }


void File::setValid (bool valid)
   {
   _valid = valid;
   }


QPixmap File::pixmap (bool)
   {
   return *unknown;
   }


int File::pagenum (void)
   {
   return _pagenum;
   }


err_info *File::err (void)
   {
   return _err;
   }

err_info *File::setErr (err_info *err)
   {
   if (!err)
      _err = err;
   else
      {
      if (!_err)
         _err = &_serr;
      *_err = *err;
      }
   return err;
   }

/*
QString File::getAnnot (e_annot type)
   {
   return tr ("(not available for this file type)");
   }


err_info *File::getPageText (int pagenum, QString &str)
   {
   str = tr ("(not available for this file type)");
   return err_make (ERRFN, ERR_no_available_for_this_file_type);
   }
*/

void File::colour_image_for_blank (QImage &image)
   {
   QRgb *rgb, col;
   int i;

   Q_ASSERT (image.depth () == 32);
   for (i = 0; i < image.height (); i++)
      {
      rgb = (QRgb *)image.scanLine (i);
      for (int x = 0; x < image.width (); x++, rgb++)
         {
         col = *rgb;
         *rgb = qRgb (qRed (col) * CONFIG_preview_col_mult,
                       qGreen (col) * CONFIG_preview_col_mult,
                       qBlue (col));
         }
      }
   }


#define BUFF_SIZE 65536

err_info *File::copyFile (QString from, QString to)
   {
   QFile in (from);
   QFile out (to);
   char *buff;
   int len;

   if (!in.open (QIODevice::ReadOnly))
      return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (from));
   if (!out.open (QIODevice::WriteOnly))
      return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (to));
   CALL (mem_alloc (CV &buff, BUFF_SIZE, "Desk::copyFile"));
   while (!in.atEnd ())
      {
      len = in.read (buff, BUFF_SIZE);
      if (len < 0)
         return err_make (ERRFN, ERR_failed_to_read_bytes1, BUFF_SIZE);
      if (out.write (buff, len) != len)
         return err_make (ERRFN, ERR_failed_to_write_bytes1, len);
      }
   mem_free (CV &buff);
   return NULL;
   }


#ifndef QT_NO_WIDGETS
QString File::nextFilename (const QString &name, const QString &ext) const
   {
   return _desk->findNextFilename (name, _desk->isResults () ? _dir
                                                             : QString (), ext);
   }


err_info *File::rename (QString &fname, bool auto_rename)
   {
   QString oldname, newname, name, ext;
   int err;

   if (auto_rename && _desk)
      {
      QFileInfo fi (fname);

      ext = fi.suffix ();

      // the name is all of it but the extension, dots included
      name = nextFilename (fi.completeBaseName (), "." + ext);
      if (name.isNull ())
         return err_make (ERRFN, ERR_no_unique_filename1, qPrintable (fname));
      name += "." + ext;
      }
   else
      name = fname;

   oldname = _dir + _filename;
   newname = _dir + name;
   if (oldname == newname)    // nothing changed?
      return NULL;

//   printf ("rename %s to %s\n", oldname.latin1 (), newname.latin1 ());

   QFile file (newname);

   if (file.exists ())
      return err_make (ERRFN, ERR_file_already_exists1,qPrintable (name));
   CALL (release ());
   err = ::rename (qPrintable (oldname), qPrintable (newname));
   if (err)
      return err_make (ERRFN, ERR_could_not_execute1, "rename");
   updateFilename (name);
   fname = name;
   return NULL;
   }
#endif


#if 0
err_info *File::moveToTrash (QString &trashname)
   {
   if (_trash_dir.isEmpty ())
      return err_make (ERRFN, ERR_no_trash_directory_is_defined);

   // move to trash
   return move (_trash_dir, trashname);
   }
#endif


QStringList File::files (void)
   {
   return QStringList (_filename);
   }


void File::gatherPages (void)
   {
   }


err_info *File::moveFiles (const QStringList &names, const QString &fromDir,
                           const QString &toDir, const QString &base,
                           bool copy, QStringList &moved)
   {
   QStringList done;
   err_info *err = NULL;

   moved.clear ();
   for (const QString &name : names)
      {
      QString to = name;

      /* a JPEG stack's files keep their page numbers, and any other file
         its extension */
      if (!base.isEmpty ())
         {
         QString stem, ext;
         int pagenum;

         if (typeFromName (name) == Type_jpeg
             && decodePageNumber (name, stem, pagenum, ext))
            to = QString ("%1" UTIL_PAGE_PREFIX "%2.%3").arg (base)
                  .arg (pagenum + 1).arg (ext);
         else
            {
            removeExtension (name, ext);
            to = base + ext;
            }
         }

      QString from = fromDir + "/" + name;
      QString path = toDir + "/" + to;
      QString error;

      if (copy && !QFile::copy (from, path))
         err = err_make (ERRFN, ERR_could_not_copy_file2, qPrintable (from),
                         qPrintable (path));
      else if (!copy && !utilRenameFile (from, path, &error))
         err = err_make (ERRFN, ERR_could_not_rename_file2, qPrintable (from),
                         qPrintable (path + ": " + error));
      if (err)
         break;
      utilSetGroup (path);
      done << name;
      moved << to;
      }

   // leave the stack as it was, rather than in two pieces
   if (err)
      {
      for (int i = 0; i < done.size (); i++)
         {
         QString path = toDir + "/" + moved [i];

         if (copy)
            QFile::remove (path);
         else
            utilRenameFile (path, fromDir + "/" + done [i], nullptr);
         }
      moved.clear ();
      }
   return err;
   }


#ifndef QT_NO_WIDGETS
err_info *File::move (QString &newDir, QString &newName, bool copy)
   {
   QStringList names = files ();
   QString base;

   /* if any of its files has a name which the destination directory has
      already, the stack takes a new name */
   for (const QString &name : names)
      if (QFile::exists (newDir + "/" + name) && _desk)
         {
         base = _desk->findNextFilename (stackLeaf () + "_move",
                                         newDir + "/", _ext);
         break;
         }

   if (!copy)
      CALL (release ());

   QStringList moved;

   CALL (moveFiles (names, _dir, newDir, base, copy, moved));
   newName = moved.first ();

   return NULL;
   }
#endif


err_info *File::stackItem (File *src)
   {
   if (src->type () != _type)
      return err_make (ERRFN, ERR_cannot_stack_type_onto_type2,
         qPrintable (typeName (src->_type)), qPrintable (typeName (_type)));
   load ();
   src->load ();
   return stackStack (src);
   }


#ifndef QT_NO_WIDGETS
/** whether a stack in a directory has a name, given without its extension */
static bool nameTaken (const QString &dir, const QString &name,
                       File::e_type type)
   {
   if (type != File::Type_jpeg)
      return QFileInfo::exists (dir + name + File::typeExt (type));

   // each file of a JPEG stack has the number of its page too
   for (const QString &file : QDir (dir).entryList (QDir::Files))
      {
      QString base, ext;
      int page;

      if (File::typeFromName (file) != File::Type_jpeg)
         continue;
      if (!File::decodePageNumber (file, base, page, ext))
         base = removeExtension (file, ext);
      if (base == name)
         return true;
      }
   return false;
   }


err_info *File::unstackItems (int pagenum, int pagecount, bool remove,
               QString fname, File *&dest, int &itemnum, int seq)
   {
   QString uniq, str;

   load ();

   // work out new name for file
   QString ext;

   /* the name may come as a filename, as when this is done again after
      an undo, or as a name alone, which may hold dots of its own: take
      off only what is the extension of a stack */
   if (fname.isEmpty ())
      fname = pageTitle (pagenum);
   else if (typeFromName (fname) != Type_other)
      {
      QString base;
      int page;

      // the name of a JPEG stack has the number of its first page
      if (_type == Type_jpeg && decodePageNumber (fname, base, page, ext))
         fname = base;
      else
         fname = removeExtension (fname, ext);
      }
   if (fname.isEmpty ())
      fname = pagecount == 1
         ? QString ("%1_page_%2").arg (stackLeaf ()).arg (pagenum + 1)
         : QString ("%1_pages_%2_to_%3").arg (stackLeaf ()).arg (pagenum + 1).arg (pagenum + pagecount);

   /* findNextFilename() takes any stack which starts with the name to have
      it, so use the name as it is if none does */
   QString pagename = fname;

   if (_desk->isRemote () || nameTaken (_dir, fname, _type))
      pagename = nextFilename (fname);

   if (pagename.isNull ())
      return err_make (ERRFN, ERR_no_unique_filename1,
                       qPrintable (fname));

   // get unique filename
   uniq = newStackName (pagename, _type);

   // create a new file of the correct type
   dest = createFile (_dir, uniq, _desk, _type);
   CALL (dest->create ());

   // unstack and remove the pages
   CALL (unstackPages (pagenum, pagecount, remove, dest));

   // add the newly created file to the desk
   itemnum = _desk->newFile (dest, this, seq);
   return NULL;
   }
#endif


File::e_transform File::transformInverse (e_transform op)
   {
   switch (op)
      {
      case Transform_rotate90 :
         return Transform_rotate270;
      case Transform_rotate270 :
         return Transform_rotate90;
      default :
         return op;   // the others undo themselves
      }
   }


QString File::transformName (e_transform op)
   {
   switch (op)
      {
      case Transform_rotate90 :  return "rotate90";
      case Transform_rotate180 : return "rotate180";
      case Transform_rotate270 : return "rotate270";
      case Transform_hflip :     return "hflip";
      case Transform_vflip :     return "vflip";
      }
   return "";
   }


bool File::transformFromName (const QString &name, e_transform &op)
   {
   if (name == "rotate90")  { op = Transform_rotate90;  return true; }
   if (name == "rotate180") { op = Transform_rotate180; return true; }
   if (name == "rotate270") { op = Transform_rotate270; return true; }
   if (name == "hflip")     { op = Transform_hflip;     return true; }
   if (name == "vflip")     { op = Transform_vflip;     return true; }
   return false;
   }


QString File::annotWireName (e_annot type)
   {
   switch (type)
      {
      case Annot_author :   return "author";
      case Annot_title :    return "title";
      case Annot_keywords : return "keywords";
      case Annot_notes :    return "notes";
      case Annot_ocr :      return "ocr";
      default :             break;
      }
   return "";
   }


bool File::annotFromWireName (const QString &name, e_annot &type)
   {
   if (name == "author")   { type = Annot_author;   return true; }
   if (name == "title")    { type = Annot_title;    return true; }
   if (name == "keywords") { type = Annot_keywords; return true; }
   if (name == "notes")    { type = Annot_notes;    return true; }
   if (name == "ocr")      { type = Annot_ocr;      return true; }
   return false;
   }


err_info *File::cropPage (int, const QRectF &, QByteArray &)
   {
   return not_impl ();
   }


err_info *File::uncropPage (int, const QByteArray &)
   {
   return not_impl ();
   }


err_info *File::recropPage (int, const QRectF &, QByteArray &undo)
   {
   undo.clear ();
   return not_impl ();
   }


err_info *File::cropPages (int pagenum, const QRectF &area, QByteArray &undo,
                           bool whole)
   {
   int first = pagenum < 0 ? 0 : pagenum;
   int last = pagenum < 0 ? pagecount () - 1 : pagenum;

   undo.clear ();

   QDataStream out (&undo, QIODevice::WriteOnly);

   for (int page = first; page <= last; page++)
      {
      QByteArray one;
      err_info *err = whole ? recropPage (page, area, one)
                            : cropPage (page, area, one);

      if (err)
         {
         (void)uncropPages (undo);
         undo.clear ();
         return err;
         }
      if (!one.isEmpty ())
         out << page << one;
      }
   return NULL;
   }


err_info *File::uncropPages (const QByteArray &undo)
   {
   QDataStream in (undo);

   while (!in.atEnd ())
      {
      int page;
      QByteArray one;

      in >> page >> one;
      if (in.status () != QDataStream::Ok)
         break;
      CALL (uncropPage (page, one));
      }
   return NULL;
   }


QImage File::transformImage (const QImage &image, e_transform op)
   {
   switch (op)
      {
      case Transform_rotate90 :
         return image.transformed (QTransform ().rotate (90));
      case Transform_rotate180 :
         return image.transformed (QTransform ().rotate (180));
      case Transform_rotate270 :
         return image.transformed (QTransform ().rotate (270));
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
      case Transform_hflip :
         return image.flipped (Qt::Horizontal);
      case Transform_vflip :
         return image.flipped (Qt::Vertical);
#else
      case Transform_hflip :
         return image.mirrored (true, false);
      case Transform_vflip :
         return image.mirrored (false, true);
#endif
      }
   return image;
   }


err_info *File::not_impl (void)
   {
   return err_make (ERRFN, ERR_no_available_for_this_file_type);
   }


QByteArray File::propsToBytes (const QMap<QString, QString> &props)
   {
   QString text;

   for (auto it = props.constBegin (); it != props.constEnd (); ++it)
      text += it.key () + '=' + it.value () + '\n';
   return text.toUtf8 ();
   }


void File::propsFromBytes (const QByteArray &data,
                           QMap<QString, QString> &props)
   {
   const QStringList lines = QString::fromUtf8 (data).split ('\n',
                                                Qt::SkipEmptyParts);

   props.clear ();
   for (const QString &line : lines)
      {
      int eq = line.indexOf ('=');

      if (eq > 0)
         props.insert (line.left (eq), line.mid (eq + 1));
      }
   }


//! true if 'str' would break a 'key=value' line
static bool props_breaks_line (const QString &str)
   {
   return str.contains ('\n') || str.contains ('\r');
   }


err_info *File::propsCheck (const QMap<QString, QString> &props)
   {
   for (auto it = props.constBegin (); it != props.constEnd (); ++it)
      if (it.key ().isEmpty () || it.key ().contains ('=')
          || props_breaks_line (it.key ()) || props_breaks_line (it.value ()))
         return err_make (ERRFN, ERR_invalid_page_property1,
                          qPrintable (it.key ()));
   return NULL;
   }


err_info *File::getPageOcr (int, OcrPage &)
   {
   return not_impl ();
   }


QString File::textOfPage (int pagenum)
   {
   OcrPage ocr;
   QString text;

   if (!getPageOcr (pagenum, ocr) && !ocr.isEmpty ())
      text = ocr.text ();
   else if (getPageText (pagenum, text))
      text.clear ();
   return text.trimmed ();
   }


err_info *File::putPageOcr (int, const OcrPage &)
   {
   return not_impl ();
   }


err_info *File::getPageCrop (int, QRect &rect)
   {
   rect = QRect ();
   return not_impl ();
   }


err_info *File::getWholeImage (int, QImage &, QSize &, QSize &, int &)
   {
   return not_impl ();
   }


err_info *File::getPageProps (int, QMap<QString, QString> &)
   {
   return not_impl ();
   }


err_info *File::putPageProps (int, const QMap<QString, QString> &)
   {
   return not_impl ();
   }


err_info *File::getStackProps (QMap<QString, QString> &)
   {
   return not_impl ();
   }


err_info *File::putStackProps (const QMap<QString, QString> &)
   {
   return not_impl ();
   }


err_info *File::findCover (int &pagenum, QString &text)
   {
   pagenum = -1;
   text.clear ();
   return not_impl ();
   }


void File::noteCover (int pagenum, const QString &text, const QSize &size,
                      bool keep)
   {
   _cover_state = Cover_known;
   _cover_page = pagenum < 0 ? -1 : pagenum;
   _cover_text = _cover_page < 0 ? QString () : text;
   _cover_size = _cover_page < 0 ? QSize () : size;
   _cover_mtime = 0;
   _cover_bytes = -1;
   if (keep)
      {
      QFileInfo info (_pathname);

      if (info.exists ())
         {
         _cover_mtime = info.lastModified ().toSecsSinceEpoch ();
         _cover_bytes = info.size ();
         }
      }
   }


void File::coverChanged (void)
   {
   if (_cover_state == Cover_known || _cover_state == Cover_noted)
      _cover_state = Cover_stale;
   }


bool File::coverNoteCurrent (void) const
   {
   return _cover_state == Cover_noted && _cover_mtime
      && _cover_mtime == _disk_mtime && _cover_bytes == _disk_bytes;
   }


void File::confirmCover (void)
   {
   if (_cover_state == Cover_noted)
      _cover_state = Cover_known;
   }


err_info *File::changeCover (int pagenum,
      const std::function<QString (const QString &)> &change)
   {
   QMap<QString, QString> props;
   err_info *err = getPageProps (pagenum, props);

   if (err)
      return err->errnum == ERR_no_available_for_this_file_type ? NULL : err;

   QString was = props.value (Pagecover::key);
   QString now = change (was);

   if (now == was)
      return NULL;
   if (now.isEmpty ())
      props.remove (Pagecover::key);
   else
      props.insert (Pagecover::key, now);

   // a stack held a page at a time is not written to
   err = putPageProps (pagenum, props);
   if (err && err->errnum != ERR_no_available_for_this_file_type)
      return err;
   return NULL;
   }


err_info *File::addPageJpeg (const QByteArray &, int, int, bool,
                             const QSize &)
   {
   return not_impl ();
   }


err_info *File::getDpi (int, QSize &)
   {
   return not_impl ();
   }


err_info *File::getPageJpeg (int, QByteArray &)
   {
   return not_impl ();
   }


namespace {

/* libjpeg's own handler ends the program on an error, so jump back to the
   caller instead */
struct JpegError
   {
   struct jpeg_error_mgr mgr;
   jmp_buf jump;
   };

void jpegErrorExit (j_common_ptr cinfo)
   {
   longjmp (((JpegError *)cinfo->err)->jump, 1);
   }

void jpegQuiet (j_common_ptr, int)
   {
   }

}


bool File::jpegInfo (const QByteArray &jpeg, QSize &size, bool &colour)
   {
   struct jpeg_decompress_struct cinfo;
   JpegError jerr;
   volatile bool ok = false;   // kept across the longjmp()

   cinfo.err = jpeg_std_error (&jerr.mgr);
   jerr.mgr.error_exit = jpegErrorExit;
   jerr.mgr.emit_message = jpegQuiet;
   jpeg_create_decompress (&cinfo);
   if (!setjmp (jerr.jump))
      {
      // older libjpeg takes a pointer which is not const
      jpeg_mem_src (&cinfo, (unsigned char *)jpeg.constData (),
                    jpeg.size ());
      if (jpeg_read_header (&cinfo, TRUE) == JPEG_HEADER_OK
          && cinfo.data_precision == 8
          && (cinfo.num_components == 1 || cinfo.num_components == 3))
         {
         size = QSize (cinfo.image_width, cinfo.image_height);
         colour = cinfo.num_components == 3;
         ok = true;
         }
      }
   jpeg_destroy_decompress (&cinfo);
   return ok;
   }


bool File::pageAsJpeg (int pagenum, QByteArray &jpeg, QSize &size,
                       bool &colour)
   {
   QSize page_size, true_size;
   int bpp, image_size, compressed_size;
   QDateTime timestamp;

   /* a JPEG is made of 8x8 blocks, so one whose size was rounded up to fit
      them holds more than the page shows */
   return !getPageJpeg (pagenum, jpeg) && jpegInfo (jpeg, size, colour)
          && !getImageInfo (pagenum, page_size, true_size, bpp, image_size,
                            compressed_size, timestamp)
          && size == page_size;
   }


#ifndef QT_NO_WIDGETS
err_info *File::processPages (File *fnew, Operation &op, page_func func,
                              int quality)
   {
   int page_count = pagecount ();
   e_type src_type = _type;
   e_type dst_type = fnew->type ();
   QString dir = _dir;
   QString fname = _filename;
   bool use_jpeg = fnew->supportsJpeg ();
   int nthreads = QThread::idealThreadCount ();

   if (nthreads < 1)
      nthreads = 1;
   if (nthreads > 64)
      nthreads = 64;

   QThreadPool pool;
   pool.setMaxThreadCount (nthreads);

   load ();

   // process pages in batches of nthreads to limit memory use
   int out_page_count = 0;

   // the pages copied, as (from, to) page numbers
   QList<QPair<int, int>> copied;
   for (int start = 0; start < page_count; start += nthreads)
      {
      int end = std::min (start + nthreads, page_count);
      int count = end - start;

      QVector<PageResult> results (count);
      for (int i = 0; i < count; i++)
         {
         results[i].fp = nullptr;
         results[i].err = nullptr;
         }

      QList<int> offsets;
      for (int i = 0; i < count; i++)
         offsets.append (i);

      // each thread creates its own File to read independently
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      QtConcurrent::blockingMap (&pool, offsets,
#else
      QtConcurrent::blockingMap (offsets,
#endif
         [&results, dir, fname, src_type, dst_type, &func, start,
          use_jpeg, quality]
         (int i)
         {
         int pagenum = start + i;

         File *reader = createFile (dir, fname, nullptr, src_type);
         if (!reader)
            {
            results[i].err = err_make_new (ERRFN,
                  ERR_could_not_open_file_for_reading1,
                  qPrintable (fname));
            return;
            }

         err_info *err = reader->load ();
         if (err)
            {
            results[i].err = new err_info (*err);
            delete reader;
            return;
            }

         QImage image;
         QSize size, trueSize;
         int bpp;

         err = reader->getImage (pagenum, false, image, size, trueSize,
                                 bpp, false);
         delete reader;
         if (err)
            {
            results[i].err = new err_info (*err);
            return;
            }

         if (image.isNull ())
            return;

         func (image, pagenum);

         if (use_jpeg)
            {
            // JPEG-encode for compact PDF output
            QBuffer buf (&results[i].jpeg);
            buf.open (QIODevice::WriteOnly);
            image.save (&buf, "JPEG", quality);
            results[i].width = image.width ();
            results[i].height = image.height ();
            results[i].colour = image.depth () > 8;
            return;
            }

         int target_depth = utilImageDepth (image);
         if (target_depth < bpp)
            {
            image = utilReduceDepth (image, target_depth);
            bpp = image.depth ();
            }

         Filepage *fp = createPage (dst_type);

         int image_size;
#if QT_VERSION >= 0x050a00
         image_size = image.sizeInBytes ();
#else
         image_size = image.byteCount ();
#endif
         QByteArray ba = QByteArray::fromRawData (
               (const char *)image.bits (), image_size);
         int stride = image.bytesPerLine ();

         QString name = QString ("Page %1").arg (pagenum + 1);
         fp->addData (image.width (), image.height (), image.depth (),
               stride, name, false, false, pagenum, ba, ba.size ());
         fp->compress ();

         results[i].fp = fp;
         results[i].image = image;
         });

      // collect this batch's results
      for (int i = 0; i < count; i++)
         {
         if (results[i].err)
            {
            err_info *ret = results[i].err;
            _serr = *ret;
            delete ret;
            for (int j = i + 1; j < count; j++)
               if (results[j].err)
                  delete results[j].err;
            return &_serr;
            }

         if (use_jpeg)
            {
            if (results[i].jpeg.isEmpty ())
               continue;
            CALL (fnew->addPageJpeg (results[i].jpeg, results[i].width,
                                     results[i].height, results[i].colour));
            }
         else
            {
            if (!results[i].fp)
               continue;
            CALL (fnew->addPage (results[i].fp, false));
            }
         copied << qMakePair (start + i, out_page_count);
         out_page_count++;
         op.incProgress (1);
         }
      }

   fnew->flush ();

   // the adjustments leave the words where they were
   fnew->load ();
   CALL (copyPageDataTo (fnew, copied));
   return copyStackDataTo (fnew);
   }
#endif  // QT_NO_WIDGETS


#ifndef QT_NO_WIDGETS
err_info *File::duplicateToDesk (Desk *desk, File::e_type type, QString &uniq,
            int odd_even, Operation &op, File *&fnew,
            int first_page, int last_page)
   {
   bool supported;

   // try the filetype-specific function first
   CALL (duplicate (fnew, type, uniq, odd_even, op, supported));
   if (supported)
      return NULL;

   // get file extension
   QString ext = typeExt (type);
   if (ext.isEmpty ())
      ext = _ext;

   // and directory (the same one as this file, or the temp dir)
   QString dir = _dir;
   if (!desk)
      dir = QDir::tempPath () + "/";

   // do a plain file copy if allowed to
   if (type == Type_other)
      {
      // handle a whole-file copy

   //   printf ("without ext '%s' (%s), copy '%s'\n", fname.latin1 (), ext.latin1 (), uniq.latin1 ());

      // copy the files the stack is held in, with the new name
      QStringList made;

      CALL (moveFiles (files (), _dir, dir, uniq, true, made));
      uniq = made.first ();

      // create a new max file
      if (desk)
         {
         fnew = desk->createFile (dir, uniq);
         desk->newFile (fnew, this, 1);
         }
      else
         fnew = createFile (dir, uniq, desk, type);
      fnew->gatherPages ();
      uniq = dir + uniq;   // return final file
      return NULL;
      }

   // need to convert from the current file to whatever type is requested
   QString name = newStackName (uniq, type);

   fnew = createFile (dir, name, desk, type);
   if (!fnew)
      return not_impl ();
   CALL (fnew->create ());

   err_info *err = copyTo (fnew, odd_even, op, false, first_page, last_page);

   /* if we got no pages, delete the file; and when the user stops the
      conversion, what there is of it is not wanted */
   bool cancelled = err && err->errnum == ERR_operation_cancelled1;

   if (cancelled || !fnew->valid () || !fnew->pagecount ())
   {
      fnew->remove ();
      delete fnew;
      fnew = 0;
      if (!err)
         return err_make (ERRFN, ERR_cannot_find_any_pages_in_source_document1, qPrintable (_pathname));
   }
   else if (desk)
      desk->newFile (fnew, this, 1);
   uniq = dir + name;   // return final file
   return err;
   }


err_info *File::duplicateAny (File::e_type type, int odd_even, Operation &op, File *&fnew)
   {
   QString uniq;

   // find unique name
   QString ext = typeExt (type);
   if (ext.isEmpty ())
      ext = _ext;
   uniq = nextFilename (stackLeaf () + "_copy", ext);

   return duplicateToDesk (_desk, type, uniq, odd_even, op, fnew);
   }


#ifndef QT_NO_WIDGETS
err_info *File::duplicateAdjusted (ImageAdjust::e_adjust adjust, Operation &op,
                                   File *&fnew)
   {
   QString suffix = ImageAdjust::suffix (adjust);
   QString uniq = nextFilename (stackLeaf () + suffix, _ext);
   QString dir = _desk->isResults () ? _dir : _desk->dir ();
   e_type type = _type;

   fnew = createFile (dir, newStackName (uniq, type), _desk, type);
   if (!fnew)
      return not_impl ();
   CALL (fnew->create ());

   err_info *err = copyToAdjusted (fnew, op, adjust);

   if (!fnew->valid () || !fnew->pagecount ())
      {
      fnew->remove ();
      delete fnew;
      fnew = 0;
      if (!err)
         return err_make (ERRFN, ERR_cannot_find_any_pages_in_source_document1,
                          qPrintable (_pathname));
      return err;
      }
   _desk->newFile (fnew, this, 1);
   return NULL;
   }


err_info *File::copyToAdjusted (File *fnew, Operation &op,
                                ImageAdjust::e_adjust adjust)
   {
   CALL (processPages (fnew, op,
      [adjust] (QImage &image, int) { ImageAdjust::apply (image, adjust); }));
   fnew->load ();
   return NULL;
   }
#endif  // QT_NO_WIDGETS
#endif


err_info *File::copyTo (File *fnew, int odd_even, Operation &op, bool verbose,
                        int first_page, int last_page)
   {
   int pagenum;
   int page_count = pagecount ();

   if (first_page < 0)
      first_page = 0;
   if (last_page < 0 || last_page >= page_count)
      last_page = page_count - 1;

   // we may generate fewer pages than we receive
   int out_page_count = 0;

   // the pages copied, as (from, to) page numbers
   QList<QPair<int, int>> copied;

   load();
   for (pagenum = first_page; pagenum <= last_page; pagenum++)
      {
      if (verbose) {
         printf ("\rpage %d/%d", pagenum + 1, page_count);
         fflush (stdout);
      }

      // are we doing this page?
      int do_this = odd_even & ((pagenum % 2) + 1);
      if (!do_this)
         continue;

      QSize dpi;

      if (getDpi (pagenum, dpi))
         dpi = QSize ();

      /* a page kept as a JPEG goes in as it is, rather than losing more
         of its detail by being encoded again */
      QByteArray jpeg;
      QSize jpeg_size;
      bool colour;

      if (fnew->keepsJpeg ()
          && pageAsJpeg (pagenum, jpeg, jpeg_size, colour))
         CALL (fnew->addPageJpeg (jpeg, jpeg_size.width (),
                                  jpeg_size.height (), colour, dpi));
      else
         {
         QImage image;
         QSize size, trueSize;
         int bpp;

         CALL (getImage (pagenum, false, image, size, trueSize, bpp, false));

         // if no image, do the next page
         if (image.isNull ())
            continue;
         trimPadding (image, size);
         CALL (addImageAsPage (fnew, image, bpp, out_page_count, dpi));
         }
      copied << qMakePair (pagenum, out_page_count);
      out_page_count++;

      // the caller throws away what has been made so far
      if (!op.incProgress (1))
         return err_make (ERRFN, ERR_operation_cancelled1, "convert");
      }
   fnew->flush ();
   fnew->load ();
   CALL (copyPageDataTo (fnew, copied));
   return copyStackDataTo (fnew);
   }


void File::trimPadding (QImage &image, const QSize &size)
   {
   if (size.width () > 0 && size.width () < image.width ())
      image = image.copy (0, 0, size.width (), image.height ());
   }


err_info *File::copyPageDataTo (File *fnew,
                                const QList<QPair<int, int>> &pages)
   {
   /* a page which was not read, or a file which cannot keep what was
      read, is simply left for OCR to read again; likewise a file which
      cannot keep properties or titles goes without them */
   bool kept = false;
   QMap<int, QString> titles;
   QMap<int, QDateTime> times;

   for (const QPair<int, int> &pair : pages)
      {
      QString title;
      QDateTime when;

      if (!getPageTime (pair.first, when) && when.isValid ())
         times.insert (pair.second, when);

      /* a .max gives a page with no title 'Page' and its number, which is
         not a title to keep, since the page may have another number */
      if (!getPageTitle (pair.first, title) && !title.isEmpty ()
          && title != QString ("Page %1").arg (pair.first + 1))
         titles.insert (pair.second, title);

      OcrPage ocr;
      err_info *err;

      if (!getPageOcr (pair.first, ocr) && !ocr.isEmpty ())
         {
         err = fnew->putPageOcr (pair.second, ocr);
         if (err && err->errnum != ERR_no_available_for_this_file_type)
            return err;
         kept |= !err;
         }

      QMap<QString, QString> props;

      if (!getPageProps (pair.first, props) && !props.isEmpty ())
         {
         err = fnew->putPageProps (pair.second, props);
         if (err && err->errnum != ERR_no_available_for_this_file_type)
            return err;
         kept |= !err;
         }
      }
   if (kept)
      CALL (fnew->flush ());
   if (!titles.isEmpty ())
      {
      err_info *err = fnew->putPageTitles (titles);

      if (err && err->errnum != ERR_no_available_for_this_file_type)
         return err;
      }
   if (!times.isEmpty ())
      {
      err_info *err = fnew->putPageTimes (times);

      if (err && err->errnum != ERR_no_available_for_this_file_type)
         return err;
      }
   return NULL;
   }


err_info *File::copyStackDataTo (File *fnew)
   {
   QHash<int, QString> annots;
   QMap<QString, QString> props;
   err_info *err;

   // what is not there, or which the new file cannot keep, is left out
   for (e_annot type : {Annot_author, Annot_title, Annot_keywords,
                        Annot_notes})
      {
      QString text;

      if (!getAnnot (type, text) && !text.isEmpty ())
         annots [type] = text;
      }
   if (!annots.isEmpty ())
      {
      err = fnew->putAnnot (annots);
      if (err && err->errnum != ERR_no_available_for_this_file_type)
         return err;
      }
   if (!getStackProps (props) && !props.isEmpty ())
      {
      err = fnew->putStackProps (props);
      if (err && err->errnum != ERR_no_available_for_this_file_type)
         return err;
      }
   return NULL;
   }


err_info *File::addImageAsPage (File *fnew, QImage &image, int bpp,
                                int out_page_num, const QSize &dpi)
   {
   // use JPEG encoding when the target supports it
   if (fnew->supportsJpeg () && bpp > 1)
      {
      bool colour = utilImageDepth (image) > 8;
      QByteArray jpeg;
      if (colour)
         {
         QBuffer buf (&jpeg);
         buf.open (QIODevice::WriteOnly);
         image.save (&buf, "JPEG", 75);
         }
      else
         jpeg = encodeGreyJpeg (image, 75);
      CALL (fnew->addPageJpeg (jpeg, image.width (), image.height (), colour,
                               dpi));
      }
   else
      {
      Filepage *fp = createPage (fnew->type ());

      // auto-detect optimal depth for this page
      int target_depth = utilImageDepth (image);
      if (target_depth < bpp)
         {
         image = utilReduceDepth (image, target_depth);
         bpp = image.depth ();
         }

      int image_size;
#if QT_VERSION >= 0x050a00
      image_size = image.sizeInBytes ();
#else
      image_size = image.byteCount ();
#endif
      QByteArray ba = QByteArray::fromRawData ((const char *)image.bits (),
                                               image_size);

//          int stride = (trueSize.width () * bpp + 7) / 8;
      int stride = image.bytesPerLine ();
//         mp->stride = (true_size.x * (bpp == 24 ? 32 : bpp) + 7) / 8;
      // changed from above line, since duplicating a normal colour max file created an error

      QString name = QString (tr ("Page %1")).arg (out_page_num + 1);
      fp->addData (image.width (), image.height (), image.depth (), stride,
            name, false, false, out_page_num, ba, ba.size ());
      fp->setDpi (dpi.width (), dpi.height ());

      fp->compress ();
      CALL (fnew->addPage (fp, false));
      }
   return NULL;
   }


QVector<QPair<int, bool> > File::bookletOrder (int numImages)
   {
   int pages = 2 * numImages;
   QVector<QPair<int, bool> > order (pages);

   /* Each scanned page 's' carries two pages. Counting s from the outer sheet
      inwards, the outer side (s even) holds the highest remaining page on its
      left and the lowest on its right; the inner side (s odd) is reversed. The
      page numbers worked out here are 1-based, matching how a reader numbers a
      booklet. */
   for (int s = 0; s < numImages; s++)
      {
      int left_page, right_page;

      if (s % 2 == 0)
         {
         left_page = pages - s;
         right_page = s + 1;
         }
      else
         {
         left_page = s + 1;
         right_page = pages - s;
         }
      order[left_page - 1] = QPair<int, bool> (s, true);
      order[right_page - 1] = QPair<int, bool> (s, false);
      }
   return order;
   }


#ifndef QT_NO_WIDGETS
err_info *File::unfoldBooklet (Operation &op, File *&fnew)
   {
   Desk *desk = _desk;
   e_type type = Type_max;
   QString ext = typeExt (type);
   QString uniq = nextFilename (_leaf + "_unfold", ext);
   QString dir = desk->isResults () ? _dir : desk->dir ();

   CALL (unfoldBookletTo (dir + uniq + ext, op, fnew, desk));
   desk->newFile (fnew, this, 1);
   return NULL;
   }
#endif


err_info *File::unfoldBookletTo (const QString &pathname, Operation &op,
                                 File *&fnew, Desk *desk)
   {
   e_type type = Type_max;
   QFileInfo fi (pathname);

   CALL (load ());
   int numImages = pagecount ();

   fnew = createFile (fi.absolutePath () + "/", fi.fileName (), desk, type);
   if (!fnew)
      return not_impl ();
   CALL (fnew->create ());

   /* Split each scanned page down the middle and write the halves in reading
      order. The order alternates which source page is needed, so each page is
      decoded as its halves come up rather than holding them all in memory. */
   QVector<QPair<int, bool> > order = bookletOrder (numImages);
   err_info *err = NULL;
   int written = 0;

   for (int out = 0; out < order.size (); out++)
      {
      int srcpage = order[out].first;
      bool isLeft = order[out].second;

      QImage image;
      QSize size, trueSize;
      int bpp;

      err = getImage (srcpage, false, image, size, trueSize, bpp, false);
      if (err)
         break;
      if (image.isNull ())
         continue;
      trimPadding (image, size);

      // each half is at the resolution of the whole
      QSize dpi;

      if (getDpi (srcpage, dpi))
         dpi = QSize ();

      int w = image.width ();
      int half = w / 2;
      QImage page = isLeft
         ? image.copy (0, 0, half, image.height ())
         : image.copy (half, 0, w - half, image.height ());

      err = addImageAsPage (fnew, page, bpp, written++, dpi);
      if (err)
         break;
      if (!op.incProgress (1))
         {
         err = err_make (ERRFN, ERR_operation_cancelled1, "unfold");
         break;
         }
      }

   // if we got no pages, delete the file
   if (err || !fnew->valid () || !fnew->pagecount ())
      {
      fnew->remove ();
      delete fnew;
      fnew = 0;
      if (!err)
         return err_make (ERRFN, ERR_cannot_find_any_pages_in_source_document1,
                          qPrintable (_pathname));
      return err;
      }
   fnew->flush ();
   fnew->load ();
   return NULL;
   }

bool File::decodePageNumber (const QString &fname, QString &base, int &pagenum,
                             QString &ext)
{
   int pos;

   base = removeExtension (fname, ext);
   ext = ext.mid (1);   // remove .
   pos = fname.lastIndexOf (UTIL_PAGE_PREFIX);
   if (pos == -1)
      return false;

   pagenum = base.mid (pos + 2).toInt ();
   if (pagenum < 1 || pagenum > 9999)
      return false;

   base = base.left (pos);
   pagenum--;

   return true;
}

QString File::encodePageNumber (const QString &base, int pagenum)
   {
   pagenum++;
   return QString ("%1" UTIL_PAGE_PREFIX "%2%3").arg (base).arg (pagenum).
         arg (typeExt (type ()));
   }

bool File::claimFileAsNewPage (const QString &, QString &, int)
   {
   return false;
   }

#if 0
   QString old, uniq, path;

   old = _pathname;

   // find unique name
   uniq = findNextFilename (_leaf + "_copy");
   uniq += ".max";
   path = _dir + uniq;
   CALL (convertMax (old, path, false, false, false, odd_even));
   printf ("newf=%s\n", path.latin1 ());
   fnew = createFile (_dir, uniq);
   _desk->newFile (fnew, this, 1);
   return NULL;
#endif


/*************************** Filepage *******************************/

Filepage::Filepage ()
   {
   _timestamp = QDateTime::currentDateTime ();
//    mp->stack = NULL;
//    mp->chunk = NULL;
   _width = _height = _depth = _stride = _size = _rotate = 0;
   _jpeg = _mark_blank = false;
   _pagenum = -1;
   _stack = 0;
   }


Filepage::~Filepage ()
   {
   }


void Filepage::setPaperstack (Paperstack *stack)
   {
   _stack = stack;
   }


void Filepage::addData (int width, int height, int depth, int stride,
      QString &name, bool jpeg, bool blank, int pagenum, QByteArray data, int size)
   {
   _width = width;
   _height = height;
   _depth = depth;
   _stride = stride;
   _name = name;
   _jpeg = jpeg;
   _mark_blank = blank;
   _pagenum = pagenum;
   _data = data;
   _size = size == -1 ? _data.size () : size;
   }


bool Filepage::markBlank (void) const
   {
   return _mark_blank;
   }


Paperstack *Filepage::stack (void) const
   {
   return _stack;
   }


int Filepage::pagenum (void) const
   {
   return _pagenum;
   }


void Filepage::getImageFromLines (const char *data, int width, int height, int depth,
      int stride, QImage &image, bool restride32, bool blank)
   {
   QImage::Format format;
   int new_stride;
   bool conv24 = false;

   // work out the format
#ifdef USE_24BPP
   if (depth == 24)
      format = QImage::Format_RGB888;
   else
#endif
      {
      format = depth == 1
         ? QImage::Format_Mono : depth == 8
         ? QImage::Format_Indexed8
         : QImage::Format_RGB32;
      if (depth == 24)
         {
         conv24 = true;   // convert 24bpp to 32bpp
         depth = 32;
         }
      }

   // sort out the stride (bytes per line)
   new_stride = (width * depth + 31) / 32 * 4;
//    qDebug () << "depth" << depth << "stride" << stride << "new_stride" << new_stride;
   if ((conv24 || restride32) && stride != new_stride && data)
      {
      // the stride needs to change, so we must do this manually
      image = QImage (width, height, format);
//       qDebug () << "convert stride" << "new" << new_stride << "old" << stride << "qimage" << image.bytesPerLine ();
      const char *p = data;
      for (int line = 0; line < height; line++, p += stride)
         if (conv24)
            {
            const char *in = p;
            char *out = (char *)image.scanLine (line);
            const char *end = out + new_stride;

            while (out < end)
               {
               out [0] = in [2];
               out [1] = in [1];
               out [2] = in [0];
               out [3] = 0xff;
               in += 3; out += 4;
               }
            }
         else
            memcpy (image.scanLine (line), p, new_stride);
      }
   else if (data)
      image = QImage ((const uchar *)data, width, height, stride, format);
   else if (image.width () != width || image.height () != height
      || format != image.format ())
      image = QImage (width, height, format);

//    if (new_stride != stride)

//    qDebug () << "maxdesk image" << image.width () << image.height ()<< image.format ();
   QVector <QRgb> table;
   switch (depth)
      {
      case 1 :
         // create a B&W palette
         table.resize (2);
         table [1] = qRgb (0, 0, 0);
         table [0] = blank ? qRgb (255 * CONFIG_preview_col_mult,
               255 * CONFIG_preview_col_mult, 255) : qRgb (255, 255, 255);
         break;

      case 8 :
         table.resize (256);
         for (int i = 0; i < 256; i++)
            table [i] = blank ? qRgb (i * CONFIG_preview_col_mult,
                  i * CONFIG_preview_col_mult, i) : qRgb (i, i, i);
         break;

      case 24 :
         if (blank)
            File::colour_image_for_blank (image);
         break;
      }
   if (depth <= 8)
      image.setColorTable (table);
   }



void Filepage::getImageFromLines (char *data, int width, int height, int depth,
      int stride, QImage &image, bool restride32, bool blank, bool invert)
   {
   getImageFromLines (data, width, height, depth, stride, image, restride32, blank);
   if (invert)
      image.invertPixels ();
   }


void Filepage::getImage (QImage &image) const
   {
   getImageFromLines ((const char *)_data.data (), _width ,_height, _depth,
      _stride, image, false);
   }


err_info *Filepage::compress ()
   {
   // we don't need to do anything here
   return NULL;
   }


QByteArray Filepage::copyData (bool invert, bool force_24bpp) const
   {
   QImage image;
   int size = _size;
   unsigned char *data = (unsigned char *)_data.data (), *pend, *p, *q;
   int stride = _stride;
   QByteArray conv;

   int stride8 = (_width * _depth + 7) / 8;
   if (force_24bpp && _depth == 32)
      {
      getImage (image);
      stride8 = _width * 3;
#ifdef USE_24BPP
      image = image.convertToFormat (QImage::Format_RGB888);
      data = image.bits ();
      int image_size;
#if QT_VERSION >= 0x050a00
      image_size = image.sizeInBytes();
#else
      image_size = image.byteCount();
#endif
      size = image_size;
      stride = image.bytesPerLine ();
#else
      stride = stride8;
      conv.resize (stride * image.height ());
      char *out = conv.data ();
      for (int line = 0; line < image.height (); line++, p += stride)
         {
         char *in = (char *)image.scanLine (line);
         const char *end = in + image.bytesPerLine ();

         while (in < end)
            {
            out [0] = in [2];
            out [1] = in [1];
            out [2] = in [0];
            out += 3; in += 4;
            }
         }
      data = (unsigned char *)conv.data ();
      size = conv.size ();
#endif
      }
   pend = data + size;
   if (invert) for (p = data; p < pend; p++)
      *p = 255 - *p;
   QByteArray ba = QByteArray ((const char *)data, size);
   if (stride != stride8)
      {
      qDebug () << "restride from" << stride << "to" << stride8;
      p = (unsigned char *)ba.data ();
      q = (unsigned char *)ba.data ();
      for (int line = 0; line < _height; line++, p += stride8, q += stride)
         memcpy (p, q, stride8);
      ba.resize (stride8 * _height);
      }
   return ba;
   }


QImage Filepage::getThumbnail (bool invert) const
   {
   QImage image;

   Q_ASSERT (!invert); // not supported
   getImage (image);
   QSize size = QSize (_width, _height);
   size /= CONFIG_preview_scale;
   QImage thumb = util_smooth_scale_image (image, size);

   //qDebug () << "f1" << image.format () << thumb.format ();
   //qDebug () << "width" << thumb.width () << "bpl" << thumb.bytesPerLine ();
   QPainter p (&thumb);

   // debugging
//    p.fillRect (QRect (10, 10, 20, 20), Qt::gray);
   p.end ();
   if (image.depth () > 8)
#ifdef USE_24BPP
      thumb = thumb.convertToFormat (QImage::Format_RGB888);
#else
      thumb = thumb.convertToFormat (QImage::Format_RGB32);
#endif
   else
      thumb = utilConvertImageToGrey (thumb);
   return thumb;
   }


QByteArray Filepage::getThumbnailRaw (bool invert, QImage &image,
                  bool word_align) const
   {
   image = getThumbnail (invert);
//    qDebug () << image.width () << image.bytesPerLine ();
//    image.save ("/tmp/1.jpg");
   QByteArray ba;
   int image_size;
#if QT_VERSION >= 0x050a00
   image_size = image.sizeInBytes();
#else
   image_size = image.byteCount();
#endif
   ba.reserve(image_size);
   QBuffer buffer(&ba);
   buffer.open(QIODevice::WriteOnly);
   int stride = image.bytesPerLine ();
   int req_stride = image.width () * image.depth () / 8;
   if (word_align || stride == req_stride)
      buffer.write ((const char *)image.bits (), image_size);
   else
      {
      // we must copy line by line
      for (int y = 0; y < image.height (); y++)
         buffer.write ((const char *)image.scanLine (y), req_stride);
      }
   //qDebug () << "thumbnail" << image_size << ba.size ();
   return ba;
   }

