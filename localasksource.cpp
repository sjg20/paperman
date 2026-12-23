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

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLocale>
#include <QMap>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QtConcurrent>

#include <algorithm>

#include "err.h"
#include "file.h"
#include "localasksource.h"
#include "ocrpage.h"
#include "ocrtess.h"
#include "repoindex.h"
#include "utils.h"

//! stacks are only put in order of date when there are no more than this,
//! since it takes a look at each
static const int max_by_date = 500;


LocalAskSource::LocalAskSource (const QString &root, const Files &files,
                                const QString &indexPath)
      : _root (QDir (root).absolutePath ()), _files (files),
        _index (new RepoIndex (root, indexPath))
   {
   _pool.setMaxThreadCount (4);
   if (!_index->start (&_index_error))
      _index.reset ();
   }


LocalAskSource::~LocalAskSource ()
   {
   // anything still being read is not wanted, but uses the engine
   _pool.waitForDone ();
   }


QString LocalAskSource::indexPathFor (const QString &root)
   {
   /* the path is part of the name, so that two repositories with the same
      name do not share an index */
   QString path = QDir (root).absolutePath ();
   QString hash = QString::fromLatin1 (QCryptographicHash::hash (
         path.toUtf8 (), QCryptographicHash::Sha256).toHex ().left (8));

   return QStandardPaths::writableLocation (
             QStandardPaths::GenericDataLocation)
          + QString ("/paperman/ask-%1-%2.db").arg (QFileInfo (path)
                                                       .fileName (), hash);
   }


QStringList LocalAskSource::stacks () const
   {
   QStringList list;

   for (const QString &path : _files ())
      if (!path.startsWith ('.') && !path.contains ("/."))
         list << path;
   return list;
   }


QStringList LocalAskSource::folders ()
   {
   QSet<QString> seen;
   QStringList list;

   for (const QString &path : stacks ())
      {
      QString folder = path;
      int slash;

      // each folder above it, as far as one which is there already
      while ((slash = folder.lastIndexOf ('/')) > 0)
         {
         folder.truncate (slash);
         if (seen.contains (folder))
            break;
         seen << folder;
         list << folder;
         }
      }
   std::sort (list.begin (), list.end (),
              [] (const QString &a, const QString &b) {
      int depth_a = a.count ('/'), depth_b = b.count ('/');

      return depth_a != depth_b ? depth_a < depth_b : a < b;
   });
   return list;
   }


void LocalAskSource::findNames (const Search &search, QObject *,
                                Found found)
   {
   QString prefix = search.folder.isEmpty () ? QString ()
                                             : search.folder + "/";
   const QStringList wanted = search.words.split (' ', Qt::SkipEmptyParts);
   const bool dated = search.from.isValid () || search.to.isValid ();
   QList<QPair<QDateTime, QString> > match;
   int most = 0;

   // those with the most words, which is all of them if any stack has
   for (const QString &path : stacks ())
      {
      int count = 0;

      if (!path.startsWith (prefix))
         continue;
      for (const QString &word : wanted)
         count += path.contains (word, Qt::CaseInsensitive);
      if (!count || count < most)
         continue;

      QDateTime date;

      if (dated)
         {
         date = QFileInfo (_root + "/" + path).lastModified ();
         if ((search.from.isValid () && date.date () < search.from)
             || (search.to.isValid () && date.date () > search.to))
            continue;
         }
      if (count > most)
         match.clear ();
      most = count;
      match << qMakePair (date, path);
      }

   // the newest first, as those are the likeliest to be wanted
   if (dated || match.size () <= max_by_date)
      {
      for (auto &item : match)
         if (!item.first.isValid ())
            item.first = QFileInfo (_root + "/" + item.second)
                            .lastModified ();
      std::stable_sort (match.begin (), match.end (),
                        [] (const QPair<QDateTime, QString> &a,
                            const QPair<QDateTime, QString> &b) {
         return a.first > b.first;
      });
      }

   Results results;

   for (const auto &item : match.mid (0, search.max))
      {
      Hit hit;

      hit.stack = item.second;
      if (item.first.isValid ())
         hit.about = "file dated " + QLocale::c ().toString (
                                        item.first.date (), "d MMM yyyy");
      results.hits << hit;
      }
   results.more = match.size () > search.max;
   results.some = most < wanted.size ();
   found (results);
   }


void LocalAskSource::findText (const Search &search, QObject *, Found found)
   {
   Results results;

   if (!_index)
      {
      results.error = _index_error;
      found (results);
      return;
      }

   RepoIndex::Query query;

   query.words = search.words.split (' ', Qt::SkipEmptyParts);
   query.underDir = search.folder;
   query.from = search.from;
   query.to = search.to;
   query.maxHits = search.max;

   RepoIndex::Found pages = _index->searchPages (query);

   for (const RepoIndex::Found::Stack &stack : pages.stacks)
      {
      Hit hit;

      hit.stack = stack.path;
      hit.pages = stack.pages;
      hit.about = stack.snippet;
      hit.about.remove ("<b>").remove ("</b>");
      results.hits << hit;
      }
   results.more = pages.more;
   results.some = pages.some;
   results.likes = pages.likes;
   results.error = pages.error;
   found (results);
   }


namespace {

//! what was read from a stack's pages
struct PagesRead
   {
   QHash<int, QString> text;
   int pagecount = 0;
   QString error;
   };

}


static PagesRead readStack (const QString &path, const QList<int> &pages,
                            const LocalAskSource::Engine &engine)
   {
   PagesRead result;
   QFileInfo fi (path);
   std::unique_ptr<File> file (File::createFile (fi.absolutePath () + "/",
         fi.fileName (), nullptr, File::typeFromName (fi.fileName ())));
   err_info *err = file ? file->load () : nullptr;

   if (!file || err)
      {
      result.error = err ? QString (err->errstr)
                         : QObject::tr ("it is not a stack");
      return result;
      }
   result.pagecount = file->pagecount ();
   for (int page : pages)
      {
      if (page < 0 || page >= result.pagecount)
         continue;

      QString text = file->textOfPage (page);

      if (text.isEmpty ())
         {
         QImage image;
         QSize size, true_size;
         OcrPage ocr;
         int bpp;

         if (!file->getImage (page, false, image, size, true_size, bpp, false)
             && !image.isNull () && engine (image, ocr).isEmpty ())
            text = ocr.text ();
         }
      result.text [page] = text;
      }
   return result;
   }


void LocalAskSource::readPages (const QString &stack,
                                const QList<int> &pages, QObject *context,
                                Read read)
   {
   Engine engine = _engine;
   QString path = _root + "/" + stack;

   if (!engine)
      engine = [] (QImage &image, OcrPage &page) {
         Ocrtess tesseract;
         err_info *err = tesseract.imageToPage (image, page);

         return err ? QString (err->errstr) : QString ();
      };

   auto *watcher = new QFutureWatcher<PagesRead> (context);

   QObject::connect (watcher, &QFutureWatcher<PagesRead>::finished, context,
                     [watcher, read] () {
      PagesRead result = watcher->result ();

      watcher->deleteLater ();
      read (result.text, result.pagecount, result.error);
   });
   watcher->setFuture (QtConcurrent::run (&_pool, [path, pages, engine] () {
      return readStack (path, pages, engine);
   }));
   }


QString LocalAskSource::warning ()
   {
   if (!_index)
      return QObject::tr ("The text on the pages cannot be searched: %1")
            .arg (_index_error);

   RepoIndex::Status status = _index->status ();

   if (status.ready || !status.syncing)
      return QString ();
   if (!status.total)
      return QObject::tr ("Getting ready to search the text on the pages");

   QLocale locale;

   return QObject::tr ("Still going through the text on the pages (%1 of %2 "
                       "stacks), so some may be missed")
         .arg (locale.toString (status.done), locale.toString (status.total));
   }


QString LocalAskSource::guidePath () const
   {
   return _root + "/.paperguide";
   }


QString LocalAskSource::guide ()
   {
   QFile file (guidePath ());

   if (!file.open (QIODevice::ReadOnly))
      return QString ();
   return QString::fromUtf8 (file.readAll ());
   }


QString LocalAskSource::setGuide (const QString &text)
   {
   if (text.trimmed ().isEmpty ())
      {
      QFile file (guidePath ());

      return !file.exists () || file.remove () ? QString ()
                                               : file.errorString ();
      }

   // in one step, so that what was there is not lost if this fails
   QSaveFile file (guidePath ());

   if (!file.open (QIODevice::WriteOnly)
       || file.write (text.toUtf8 ()) < 0 || !file.commit ())
      return file.errorString ();
   utilSetGroup (guidePath ());
   return QString ();
   }


QStringList LocalAskSource::examples ()
   {
   /* a few from each folder: with every folder's first stack, then every
      folder's second and so on, there is something from each however soon
      the caller stops */
   const int each = 5;
   QMap<QString, QStringList> by_folder;
   QStringList list;

   for (const QString &path : stacks ())
      {
      QStringList &there = by_folder [path.section ('/', 0, -2)];

      if (there.size () < each)
         there << path;
      }
   for (int i = 0; i < each; i++)
      for (const QStringList &there : by_folder)
         if (i < there.size ())
            list << there [i];
   return list;
   }
