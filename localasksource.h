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

#include <QImage>
#include <QThreadPool>

#include <functional>
#include <memory>

#include "asker.h"

class OcrPage;
class RepoIndex;

/** Looks for the answer to a question in a repository on this computer.

    Names are looked for in the list of files which the caller has, and
    text in an index which this keeps up to date in the background, on this
    computer's own disk rather than in the repository. The first time, the
    index takes a while to fill, and what is in it so far is searched
    meanwhile.

    A page whose text has not been read has it read when the page is asked
    for, so that a stack found by its name is of use too. What is read then
    is not kept */
class LocalAskSource : public AskSource
   {
public:
   //! gives each stack in the repository, by its path below the top
   typedef std::function<QStringList ()> Files;

   /** reads an image, on another thread; returns an error message, or an
       empty string if ok */
   typedef std::function<QString (QImage &image, OcrPage &page)> Engine;

   /** \param root       the repository's top directory
       \param files      gives the files in it, on this thread
       \param indexPath  where to keep the index */
   LocalAskSource (const QString &root, const Files &files,
                   const QString &indexPath);
   ~LocalAskSource () override;

   //! where the index for a repository is kept
   static QString indexPathFor (const QString &root);

   //! use this to read pages rather than tesseract, such as for testing
   void setEngine (const Engine &engine) { _engine = engine; }

   //! the index of what is on the pages
   RepoIndex *index () const { return _index.get (); }

   QStringList folders () override;
   void findNames (const QString &words, const QString &folder, int max,
                   QObject *context, Found found) override;
   void findText (const QString &words, const QString &folder, int max,
                  QObject *context, Found found) override;
   void readPages (const QString &stack, const QList<int> &pages,
                   QObject *context, Read read) override;
   QString warning () override;
   QString guide () override;
   QString setGuide (const QString &text) override;
   QStringList examples () override;

private:
   //! where the user's notes about the filing are kept
   QString guidePath () const;

   //! the files, leaving out those in hidden folders, such as the trash
   QStringList stacks () const;

   QString _root;
   Files _files;
   Engine _engine;
   std::unique_ptr<RepoIndex> _index;
   QString _index_error;      //!< why there is no index, if there is none
   QThreadPool _pool;         //!< reads pages
   };
