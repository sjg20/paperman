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

#ifndef _WIN32
#include <unistd.h>
#endif

#include "err.h"
#include "file.h"
#include "filemax.h"
#include "localasksource.h"
#include "ocrpage.h"
#include "ocrtess.h"
#include "repoindex.h"
#include "stackedit.h"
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


QStringList LocalAskSource::stacks ()
   {
   QStringList list;

   for (const QString &path : _files ())
      if (!path.startsWith ('.') && !path.contains ("/."))
         list << path;
   return list;
   }


QString LocalAskSource::realStack (const QString &path)
   {
   for (const QString &part : path.split ('/'))
      if (part.isEmpty () || part.startsWith ('.'))
         return QString ();

   QFileInfo fi (_root + "/" + path);

   if (!fi.isFile () || File::typeFromName (path) == File::Type_other)
      return QString ();

   /* go by where it really is, as there are other ways to write a path than
      with a '/' and '..', depending on the system */
   QString top = QFileInfo (_root).canonicalFilePath () + "/";
   QString real = fi.canonicalFilePath ();

   return real.startsWith (top) ? real.mid (top.size ()) : QString ();
   }


bool LocalAskSource::isThere (const QString &stack) const
   {
   return QFileInfo (_root + "/" + stack).isFile ();
   }


bool LocalAskSource::isFolder (const QString &path)
   {
   if (path.isEmpty ())
      return true;
   for (const QString &part : path.split ('/'))
      if (part.isEmpty () || part.startsWith ('.'))
         return false;

   // it must really be in the repository, as in realStack()
   QFileInfo fi (_root + "/" + path);

   return fi.isDir () && fi.canonicalFilePath ().startsWith (
                            QFileInfo (_root).canonicalFilePath () + "/");
   }


void LocalAskSource::stackMoved (const QString &from, const QString &to)
   {
   stackChanged (from);
   stackChanged (to);
   }


void LocalAskSource::stackChanged (const QString &stack)
   {
   if (_index)
      _index->stackChanged (stack);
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
      if (_index)
         hit.facts = _index->facts (item.second).toLine ();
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

      if (!isThere (stack.path))
         continue;
      hit.stack = stack.path;
      hit.pages = stack.pages;
      hit.about = stack.snippet;
      hit.about.remove ("<b>").remove ("</b>");
      hit.facts = _index->facts (stack.path).toLine ();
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


void LocalAskSource::findFacts (const FactsQuery &query, int max, QObject *,
                                Found found)
   {
   Results results;
   QList<FactsResult> list;

   if (!_index)
      results.error = _index_error;

   // one more than is wanted, to tell whether there are more
   else if (_index->findFacts (query, max + 1, list, &results.error))
      {
      results.more = list.size () > max;
      for (const FactsResult &item : list.mid (0, max))
         {
         Hit hit;

         if (!isThere (item.filepath))
            continue;
         hit.stack = item.filepath;
         hit.facts = item.facts.toLine ();
         results.hits << hit;
         }
      }
   found (results);
   }


namespace {

//! a stack which is ready to have facts kept with it, or why it is not
struct FactsReady
   {
   std::shared_ptr<StackEdit> edit;    //!< none if it is to be left alone
   QString error;
   };

}


static FactsReady readyFacts (const QString &path, const Docfacts &facts)
   {
   FactsReady ready;
   QFileInfo fi (path);
   StackEdit::Stamp stamp = StackEdit::stampOf (path);
   Docfacts old;

   if (!fi.exists ())
      return ready;
#ifndef _WIN32
   if (fi.ownerId () != geteuid ())
      return ready;
#endif

   err_info *err;
      {
      Filemax max (fi.absolutePath () + "/", fi.fileName (), nullptr);

      err = max.load ();
      if (!err)
         err = Docfacts::read (&max, old);
      }
   if (err)
      ready.error = err->errstr;
   if (err || !old.isEmpty ())
      return ready;

   auto edit = std::make_shared<StackEdit> (path, "facts", stamp);

   edit->setKeepGroup (true);
   // this may be done again when it is committed, so needs its own copy
   if (edit->prepare ([facts] (Filemax &max) {
                         return Docfacts::write (&max, facts);
                      }, &ready.error))
      ready.edit = edit;
   return ready;
   }


void LocalAskSource::keptFacts (const QString &stack, const Docfacts &facts,
                                bool kept, const QString &error,
                                const Kept &done)
   {
   if (kept)
      {
      if (_index)
         _index->stackChanged (stack);
      if (_on_kept)
         _on_kept (stack, facts);
      }
   done (kept, error);
   }


void LocalAskSource::keepFacts (const QString &stack, const Docfacts &facts,
                                QObject *context, Kept done)
   {
   QString path = _root + "/" + stack;
   QString error;
   bool kept = false;

   if (!stack.endsWith (".max", Qt::CaseInsensitive))
      {
      done (false, QString ());
      return;
      }
   if (_keeper && _keeper (path, facts, kept, error))
      {
      keptFacts (stack, facts, kept, error, done);
      return;
      }

   auto *watcher = new QFutureWatcher<FactsReady> (context);

   QObject::connect (watcher, &QFutureWatcher<FactsReady>::finished, context,
                     [this, watcher, path, stack, facts, done] () {
      FactsReady ready = watcher->result ();
      QString error = ready.error;
      bool kept = false, changed = false;

      watcher->deleteLater ();

      /* the program may have opened it since, and is then the one to change
         it. As this is the thread it does that on, it cannot do so between
         this and the commit. One which has changed is left for another
         time */
      if (ready.edit && !(_keeper && _keeper (path, facts, kept, error)))
         kept = ready.edit->commit (&changed, &error);
      keptFacts (stack, facts, kept, error, done);
   });
   watcher->setFuture (QtConcurrent::run (&_pool, [path, facts] () {
      return readyFacts (path, facts);
   }));
   }


QString LocalAskSource::warning ()
   {
   if (!_index)
      return QObject::tr ("The text on the pages cannot be searched: %1")
            .arg (_index_error);

   // if it has been through them before, little can have changed since
   if (_index->isComplete ())
      return QString ();

   RepoIndex::Status status = _index->status ();

   if (!status.ready && !status.syncing && status.elsewhere)
      return QObject::tr ("Another program is still going through the text on "
                          "the pages, so some may be missed");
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
