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

#include <QDate>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

#include "docfacts.h"

struct FactsQuery;

/** Where the answer to a question is looked for: a repository, which can be
    searched and read. The only thing which can be added to a stack is the
    facts about it, and only where it has none.

    Stacks and folders are named by their paths below the top of the
    repository. Each call gives its answer by calling a function, which may
    be before it returns, and which is not called once @p context has gone */
class AskSource
   {
public:
   //! what to look for
   struct Search
      {
      QString words;       //!< words, whatever their case
      QString folder;      //!< the folder to look in and below, empty for all
      QDate from, to;      //!< the first and last date the file may have,
                           //!< each invalid for no limit
      int max = 30;        //!< the most stacks to give
      };

   //! a stack found by a search
   struct Hit
      {
      QString stack;
      QList<int> pages;    //!< the pages found, from 0, best first; empty
                           //!< if it was found by name
      QString about;       //!< its date, or the words around those found
      QString facts;       //!< what is kept about its document, if anything
      };

   //! what a search found
   struct Results
      {
      QList<Hit> hits;
      bool more = false;   //!< there are more than are given
      bool some = false;   //!< none has all the words, so these have some
      QStringList likes;   //!< words looked for in place of ones which are
                           //!< nowhere, as they may be misread
      QString error;       //!< why it could not be done, if so
      };

   typedef std::function<void (const Results &results)> Found;

   /** \p text has what each page asked for says, by page number from 0,
       and @p pagecount how many pages the stack has */
   typedef std::function<void (const QHash<int, QString> &text,
                               int pagecount, const QString &error)> Read;

   /** \p kept is true if facts were kept, and false with no error if the
       stack was left alone, as it has some already or cannot keep them */
   typedef std::function<void (bool kept, const QString &error)> Kept;

   //! called once something is done, with why not if it could not be
   typedef std::function<void (const QString &error)> Finished;

   virtual ~AskSource () {}

   /** bring up to date what the calls which answer at once go by, such as
       folders() and stacks(). This is for a repository which can only be
       asked about them with a wait, and has to be done before each question.
       Otherwise there is nothing to do, and \p done is called at once */
   virtual void refresh (QObject *context, Finished done);

   //! the folders in the repository, the ones nearest the top first
   virtual QStringList folders () = 0;

   //! whether there is a folder at a path, which is empty for the top
   virtual bool isFolder (const QString &path);

   //! every stack in the repository
   virtual QStringList stacks () { return QStringList (); }

   /** check that there is a stack at a path, whatever that may be: anything
       which is not a stack in the repository, or is hidden, is refused

      \returns the path of the stack itself, which is another if there is a
         link on the way to it, or empty if there is none */
   virtual QString realStack (const QString &path);

   /** find stacks by name: those with every word in their paths, or if
       there are none, those with the most */
   virtual void findNames (const Search &search, QObject *context,
                           Found found) = 0;

   /** find stacks by the text on their pages: those with every word on a
       page, or if there are none, those with some */
   virtual void findText (const Search &search, QObject *context,
                          Found found) = 0;

   /** get the text of some of a stack's pages

      \param stack  the stack
      \param pages  the pages wanted, from 0; those it lacks are ignored */
   virtual void readPages (const QString &stack, const QList<int> &pages,
                           QObject *context, Read read) = 0;

   /** find stacks by the facts kept about their documents, the latest
       documents first

      \param query  what to look for, with the folder in place of the full
                    path of a directory
      \param max    the most stacks to give */
   virtual void findFacts (const FactsQuery &query, int max, QObject *context,
                           Found found);

   /** keep facts about a stack's document with the stack, unless it has
       some, leaving its date as it is */
   virtual void keepFacts (const QString &stack, const Docfacts &facts,
                           QObject *context, Kept kept);

   //! what the user should know about how much can be found, if anything
   virtual QString warning () { return QString (); }

   //! what the user has written about how the papers are filed, if anything
   virtual QString guide () { return QString (); }

   //! keep that with the papers; empty for none
   virtual void setGuide (const QString &text, QObject *context,
                          Finished done);

   /** a stack has moved, or has another name, so look for it at its new
       path. These are both paths below the top of the repository, though
       either may be hidden, such as in the trash */
   virtual void stackMoved (const QString &from, const QString &to);

   //! a stack has other pages now, or has come or gone
   virtual void stackChanged (const QString &) {}

   /** some of the stacks in the repository, by their paths, chosen to show
       what is in each folder */
   virtual QStringList examples () { return QStringList (); }
   };


/** What an AI model can do to find something out from a repository: search
    it, and read the pages of its stacks.

    Each thing is asked for with a JSON object, as the model gives it, and
    what was found is given as text for the model to read. Pages are counted
    from 1 in both.

    Folders can be left out, and then nothing in them is searched for, read
    or named, whatever is asked for */
class AskTools
   {
public:
   //! what came of something the model asked for
   struct Result
      {
      QString text;                //!< what was found, for the model
      QString step;                //!< what was done, for the user to
                                   //!< follow; empty if nothing was
      QString error;               //!< why it could not be done, if so
      QString stack;               //!< the stack read, if it was one
      int pagecount = 0;           //!< how many pages that has
      QHash<int, QString> pages;   //!< the text given of each page read of
                                   //!< it, by page number from 0
      };

   typedef std::function<void (const Result &result)> Done;

   //! the most pages read of a stack at a time, and of each page's text
   static constexpr int max_pages = 8;
   static constexpr int max_page_chars = 5000;

   //! the most stacks given from each search
   static constexpr int max_hits = 30;

   //! the most given of what the user has written about the filing
   static constexpr int max_guide_chars = 8000;

   //! the most folders, and stacks in one, which are listed
   static constexpr int max_listed = 300;

   //! \param source  where to look, which must outlive this
   AskTools (AskSource *source);

   /** whether to go by what the model has been told, as at first: it can
       then only read a stack which a search has found, and is given the
       facts about each just once. Otherwise each request stands alone, and
       it can read any stack which is not left out */
   void setRemember (bool remember) { _remember = remember; }

   //! the most text to give of each page, at first max_page_chars
   void setPageChars (int chars) { _page_chars = chars; }

   /** folders to leave out, with everything below them, as paths below the
       top of the repository */
   void setExcluded (const QStringList &folders);
   QStringList excluded () const { return _excluded; }

   //! whether a stack or folder is in one of those left out
   bool isExcluded (const QString &path) const;

   /** forget what has been found, for another question. What is still being
       looked for is not remembered either */
   void clear ();

   //! whether the model has been told of a stack
   bool isKnown (const QString &stack) const;

   /** note that the model is told of a stack other than by a search, so that
       it can read it. One which is left out is ignored */
   void addKnown (const QString &stack);

   /** look for stacks

      \param request  has 'words' and may have 'folder', 'from' and 'to'
      \param names    look at the names of stacks, not the text on pages
      \param context  @p done is not called once this has gone
      \param done     called with what was found, perhaps before this
                      returns */
   void find (const QJsonObject &request, bool names, QObject *context,
              Done done);

   /** look for stacks by the facts kept about them

      \param request  has some of 'type', 'from', 'words', 'date_from',
                      'date_to', 'min_amount' and 'max_amount', and may have
                      'folder' */
   void findFacts (const QJsonObject &request, QObject *context, Done done);

   /** say what is in a folder: the folders below it, however far down, and
       the stacks in it, which can then be read. For the top of the repository
       this starts with what the user has written about the filing

      \param request  may have 'folder' */
   Result list (const QJsonObject &request);

   /** read some pages of a stack, which a search must have found (see
       setRemember()), so that no other path is ever opened

      \param request  has 'stack', and 'pages' if not just the first */
   void read (const QJsonObject &request, QObject *context, Done done);

   //! a path with no slash at either end, nor any spare within
   static QString tidyPath (const QString &path);

   /** the days which a year, a month or a day stand for, such as "2025",
       "2025-03" or "2025-03-14"

      \param text   what to read
      \param first  returns the first day, invalid if it is none of these
      \param last   returns the last */
   static void readDates (const QString &text, QDate &first, QDate &last);

private:
   //! what the model has been told
   struct Told
      {
      QSet<QString> stacks;
      QSet<QString> facts;    //!< the stacks whose facts it has been given
      };

   /** turn what a search found into what the model and the user are told

      \param title  what was looked for, for the model
      \param what   the same, for the user */
   AskSource::Found gotFound (const QString &title, const QString &what,
                              Done done);

   AskSource *_source;
   QStringList _excluded;
   bool _remember = true;
   int _page_chars = max_page_chars;

   /* each search keeps hold of this, so that one which finishes after
      clear() does not add to what comes after */
   std::shared_ptr<Told> _told;
   };
