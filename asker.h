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
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

#include "assistant.h"
#include "docfacts.h"

struct FactsQuery;

/** Where Asker looks for the answer to a question: a repository, which it
    can search and read. The only thing it can add to a stack is the facts
    about it, and only where it has none.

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

   virtual ~AskSource () {}

   //! the folders in the repository, the ones nearest the top first
   virtual QStringList folders () = 0;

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

   /** keep that with the papers; empty for none

      \returns why it cannot be kept, or empty if ok */
   virtual QString setGuide (const QString &text);

   /** some of the stacks in the repository, by their paths, chosen to show
       what is in each folder */
   virtual QStringList examples () { return QStringList (); }
   };


/** Answers a question about the papers in a repository, with an AI model.

    The model is not given the repository. It is asked what to look for,
    Paperman looks, and the model is asked again with what was found, until
    it can answer or has had enough turns. All it can do is ask for a
    search or for the text of pages of a stack which a search has found, so
    nothing written on a page can make it do more than that.

    With its answer the model also says what each paper it read is: who it
    is from, its date and so on. These facts are kept with those stacks which
    have none, so that a later question can find them by it.

    What is sent is the question and those before it, the names of folders,
    the names of the stacks found, and the text of the pages read. Folders
    can be left out, and then nothing in them is searched for, read or
    named */
class Asker : public QObject
   {
   Q_OBJECT

public:
   //! a page which an answer comes from
   struct Source
      {
      QString stack;    //!< the stack, by its path in the repository
      int page = 0;     //!< the page, from 0
      QString quote;    //!< words on the page which show it, if any do
      };

   struct Answer
      {
      QString text;
      QList<Source> sources;
      QStringList read;    //!< each stack whose pages were sent
      int number = 0;      //!< which answer this is, counting from 1
      };

   //! the most times the model is asked for each question
   static constexpr int max_turns = 6;

   //! the most searches, and stacks read, for each time it is asked
   static constexpr int max_searches = 8;
   static constexpr int max_stacks = 8;

   //! the most pages read of a stack at a time, and of each page's text
   static constexpr int max_pages = 8;
   static constexpr int max_page_chars = 5000;

   //! the most stacks given from each search
   static constexpr int max_hits = 30;

   //! the most text sent of what was found, after which it has to answer
   static constexpr int max_found_chars = 150000;

   //! the most sent of what the user has written about the filing
   static constexpr int max_guide_chars = 8000;

   //! the most stacks named to draft that from
   static constexpr int max_examples = 600;

   //! the most stacks which facts are kept about after each question
   static constexpr int max_kept = 20;

   //! the most folders named, and questions before this one
   static constexpr int max_folders = 300;
   static constexpr int max_history = 5;

   /** \param backend  what answers, which this takes over
       \param source   where to look, which this takes over */
   Asker (std::unique_ptr<AssistantBackend> backend,
          std::unique_ptr<AskSource> source, QObject *parent = nullptr);
   ~Asker () override;

   /** folders to leave out, with everything below them, as paths below the
       top of the repository */
   void setExcluded (const QStringList &folders);
   QStringList excluded () const { return _excluded; }

   //! folders to leave out, from the settings
   static QStringList excludedSetting ();
   static void setExcludedSetting (const QStringList &folders);

   //! whether to keep facts about the papers read, which it does at first
   void setKeepFacts (bool keep) { _keep_facts = keep; }

   //! the same, from the settings
   static bool keepFactsSetting ();
   static void setKeepFactsSetting (bool keep);

   /** ask a question, which may follow on from those before. Nothing
       happens if one is being answered */
   void ask (const QString &question);

   /** ask the model to draft some notes about how the papers are filed,
       from the names of folders and of some of the stacks in them, for the
       user to correct

      \param context  @p done is not called once this has gone
      \param done     called with the notes, or with why there are none */
   void draftGuide (QObject *context,
                    std::function<void (const QString &guide,
                                        const QString &error)> done);

   //! give up on the question being answered, if any
   void stop ();

   bool busy () const { return _context != nullptr; }

   /** the words of a question which are worth looking for: not those which
       any question might have, nor any under three letters unless they are
       numbers or in capitals */
   static QStringList wordsToFind (const QString &question);

   /** the days which a year, a month or a day stand for, such as "2025",
       "2025-03" or "2025-03-14"

      \param text   what to read
      \param first  returns the first day, invalid if it is none of these
      \param last   returns the last */
   static void readDates (const QString &text, QDate &first, QDate &last);

   AskSource *source () const { return _source.get (); }

signals:
   //! something was done to answer the question, for the user to follow
   void step (const QString &what);

   //! here is the answer
   void answered (const Asker::Answer &answer);

   /** facts about a paper read for an answer were kept with it, or could
       not be. This comes after the answer, perhaps after another question

      \param number  the number of the answer
      \param stack   the stack
      \param facts   what was kept
      \param error   why it could not be kept, or empty if it was */
   void factsKept (int number, const QString &stack, const Docfacts &facts,
                   const QString &error);

   //! there is no answer, and why
   void failed (const QString &error);

private:
   //! whether a stack or folder is in one of those left out
   bool isExcluded (const QString &path) const;

   /** whether something done for @p context is still of use: it may have
       been given up on, or be for an earlier question */
   bool wanted (const QObject *context) const;

   /** look for the words of the question before the model is asked, so
       that it has something to go on the first time */
   void lookFirst ();

   //! get ready for \p count things to be done, each with a slot
   void expect (int count);

   //! ask the model what to do next, or for its answer
   void nextTurn ();
   QString prompt () const;
   QJsonObject schema () const;

   /** do what the model asked for, then ask it again. Each thing asked for
       has a slot, which keeps what was found in the order it was asked */
   void act (const QJsonObject &reply);
   void search (const QJsonObject &request, bool names, int slot);
   void searchFacts (const QJsonObject &request, int slot);
   void read (const QJsonObject &request, int slot);

   /** make a search, giving what it found to the function it is passed, and
       tell the model and the user

      \param slot   the slot it has
      \param title  what was looked for, for the model
      \param what   the same, for the user */
   AskSource::Found gotFound (int slot, const QString &title,
                              const QString &what);

   /** keep the facts which the model gives with its answer

      \param given   what it gave
      \param number  the number of the answer
      \param sent    the pages it was sent of each stack */
   void keepFacts (const QJsonArray &given, int number,
                   const QHash<QString, QHash<int, QString> > &sent);

   //! what was asked for in @p slot is done, and @p text says what it found
   void done (int slot, const QString &text);

   void finish (const QJsonObject &reply);
   void fail (const QString &error);

   std::unique_ptr<AssistantBackend> _backend;
   std::unique_ptr<AskSource> _source;
   QStringList _excluded;
   QList<QPair<QString, QString> > _history;   //!< questions and answers

   QString _question;
   bool _keep_facts = true;
   int _answers = 0;             //!< how many answers there have been
   int _turn = 0;                //!< how many times the model has been asked
   QString _found;               //!< what has been found so far
   QStringList _results;         //!< what this turn finds, in order
   int _waiting = 0;             //!< how many of those are still to come
   QSet<QString> _known;         //!< the stacks the model has been told of
   QSet<QString> _facts_given;   //!< those whose facts it has been given
   QHash<QString, QHash<int, QString> > _sent;    //!< pages sent, by stack

   /* what a request is made on behalf of: deleted to give up on it, so
      that an answer which comes later is not used */
   QObject *_context = nullptr;
   };
