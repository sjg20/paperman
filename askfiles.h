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

#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <functional>

#include "asktools.h"

class OcrPage;
class QImage;

/** Finds things out from a repository's files, for what looks for the answer
    to a question: LocalAskSource for a repository on this computer, and a
    server for one of its own. None of it needs a window or an index */
namespace askfiles
   {
   /** reads an image; returns an error message, or an empty string if ok */
   typedef std::function<QString (QImage &image, OcrPage &page)> Engine;

   //! reads an image with tesseract, as an Engine does
   QString tesseract (QImage &image, OcrPage &page);

   //! says when a stack last changed
   typedef std::function<QDateTime (const QString &stack)> DateOf;

   //! the stacks which findNames() finds
   struct Names
      {
      /** each stack, the newest first if they are in order of date, with
          when it last changed, which is invalid if they are not */
      QList<QPair<QString, QDateTime>> stacks;
      bool more = false;   //!< there are more than are given
      bool some = false;   //!< none has all the words, so these have some
      };

   /** find stacks by name: those with every word in their paths, or if there
       are none, those with the most

      \param stacks   the path of every stack
      \param search   what to look for
      \param date_of  says when a stack last changed. This is not called when
                      there is no need, as it may take a look at the file */
   Names findNames (const QStringList &stacks,
                    const AskSource::Search &search, const DateOf &date_of);

   /** what a stack found by name is said to be: the date of its file, or
       nothing if that is not known */
   QString aboutDate (const QDateTime &date);

   //! what was read from a stack's pages
   struct Pages
      {
      QHash<int, QString> text;    //!< what each says, by number from 0
      int pagecount = 0;           //!< how many pages the stack has
      QString error;               //!< why it could not be read, if so
      };

   /** get the text of some of a stack's pages. One whose text has not been
       read has it read now, which can take seconds, and is not kept, so call
       this on a thread of its own

      \param path    the full path of the stack
      \param pages   the pages wanted, from 0; those it lacks are ignored
      \param engine  what reads a page */
   Pages readPages (const QString &path, const QList<int> &pages,
                    const Engine &engine);

   /** some of the stacks in a repository, chosen to show what is in each
       folder

      \param stacks  the path of every stack */
   QStringList examples (const QStringList &stacks);

   /** what the user has written about how the papers in a repository are
       filed, if anything

      \param root  the repository's top directory */
   QString guide (const QString &root);

   /** keep that in a repository

      \param root  the repository's top directory
      \param text  what to keep; empty for none
      \returns why it cannot be kept, or empty if ok */
   QString setGuide (const QString &root, const QString &text);
   }
