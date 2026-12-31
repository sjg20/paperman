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

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLocale>
#include <QMap>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <memory>

#include "askfiles.h"
#include "err.h"
#include "file.h"
#include "ocrpage.h"
#include "ocrtess.h"
#include "utils.h"

//! stacks are only put in order of date when there are no more than this,
//! since it takes a look at each
static const int max_by_date = 500;


askfiles::Names askfiles::findNames (const QStringList &stacks,
                                     const AskSource::Search &search,
                                     const DateOf &date_of)
   {
   const QString prefix = search.folder.isEmpty () ? QString ()
                                                   : search.folder + "/";
   const QStringList wanted = search.words.split (' ', Qt::SkipEmptyParts);
   const bool dated = search.from.isValid () || search.to.isValid ();
   Names names;
   int most = 0;

   // those with the most words, which is all of them if any stack has
   for (const QString &path : stacks)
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
         date = date_of (path);
         if ((search.from.isValid () && date.date () < search.from)
             || (search.to.isValid () && date.date () > search.to))
            continue;
         }
      if (count > most)
         names.stacks.clear ();
      most = count;
      names.stacks << qMakePair (path, date);
      }

   // the newest first, as those are the likeliest to be wanted
   if (dated || names.stacks.size () <= max_by_date)
      {
      for (auto &item : names.stacks)
         if (!item.second.isValid ())
            item.second = date_of (item.first);
      std::stable_sort (names.stacks.begin (), names.stacks.end (),
                        [] (const QPair<QString, QDateTime> &a,
                            const QPair<QString, QDateTime> &b) {
         return a.second > b.second;
      });
      }
   names.more = names.stacks.size () > search.max;
   names.some = most < wanted.size ();
   names.stacks = names.stacks.mid (0, search.max);
   return names;
   }


QString askfiles::aboutDate (const QDateTime &date)
   {
   return date.isValid ()
      ? "file dated " + QLocale::c ().toString (date.date (), "d MMM yyyy")
      : QString ();
   }


QString askfiles::tesseract (QImage &image, OcrPage &page)
   {
   err_info *err = Ocrtess ().imageToPage (image, page);

   return err ? QString (err->errstr) : QString ();
   }


askfiles::Pages askfiles::readPages (const QString &path,
                                     const QList<int> &pages,
                                     const Engine &engine)
   {
   Pages result;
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


QStringList askfiles::examples (const QStringList &stacks)
   {
   /* a few from each folder: with every folder's first stack, then every
      folder's second and so on, there is something from each however soon
      the caller stops */
   const int each = 5;
   QMap<QString, QStringList> by_folder;
   QStringList list;

   for (const QString &path : stacks)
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


//! where the user's notes about the filing are kept
static QString guidePath (const QString &root)
   {
   return root + "/.paperguide";
   }


QString askfiles::guide (const QString &root)
   {
   QFile file (guidePath (root));

   if (!file.open (QIODevice::ReadOnly))
      return QString ();
   return QString::fromUtf8 (file.readAll ());
   }


QString askfiles::setGuide (const QString &root, const QString &text)
   {
   const QString path = guidePath (root);

   if (text.trimmed ().isEmpty ())
      {
      QFile file (path);

      return !file.exists () || file.remove () ? QString ()
                                               : file.errorString ();
      }

   // in one step, so that what was there is not lost if this fails
   QSaveFile file (path);

   if (!file.open (QIODevice::WriteOnly)
       || file.write (text.toUtf8 ()) < 0 || !file.commit ())
      return file.errorString ();
   utilSetGroup (path);
   return QString ();
   }
