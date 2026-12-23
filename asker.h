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

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

#include "assistant.h"

/** Where Asker looks for the answer to a question: a repository, which it
    can search and read but not change.

    Stacks and folders are named by their paths below the top of the
    repository. Each call gives its answer by calling a function, which may
    be before it returns, and which is not called once @p context has gone */
class AskSource
   {
public:
   //! a stack found by a search
   struct Hit
      {
      QString stack;
      int page = -1;    //!< the page found, from 0, or -1 for the stack
      QString about;    //!< its date, or the words around those found
      };

   //! \p total is how many there are, which may be more than are given
   typedef std::function<void (const QList<Hit> &hits, int total,
                               const QString &error)> Found;

   /** \p text has what each page asked for says, by page number from 0,
       and @p pagecount how many pages the stack has */
   typedef std::function<void (const QHash<int, QString> &text,
                               int pagecount, const QString &error)> Read;

   virtual ~AskSource () {}

   //! the folders in the repository, the ones nearest the top first
   virtual QStringList folders () = 0;

   /** find stacks by name

      \param words   words which must each be in the stack's path, whatever
                     their case
      \param folder  the folder to look in and below; empty for all
      \param max     the most to give */
   virtual void findNames (const QString &words, const QString &folder,
                           int max, QObject *context, Found found) = 0;

   /** find stacks by the text on their pages

      \param words   words which must each be on a page
      \param folder  the folder to look in and below; empty for all
      \param max     the most to give */
   virtual void findText (const QString &words, const QString &folder,
                          int max, QObject *context, Found found) = 0;

   /** get the text of some of a stack's pages

      \param stack  the stack
      \param pages  the pages wanted, from 0; those it lacks are ignored */
   virtual void readPages (const QString &stack, const QList<int> &pages,
                           QObject *context, Read read) = 0;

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

   bool busy () const { return _turn > 0; }

   AskSource *source () const { return _source.get (); }

signals:
   //! something was done to answer the question, for the user to follow
   void step (const QString &what);

   //! here is the answer
   void answered (const Asker::Answer &answer);

   //! there is no answer, and why
   void failed (const QString &error);

private:
   //! whether a stack or folder is in one of those left out
   bool isExcluded (const QString &path) const;

   /** whether something done for @p context is still of use: it may have
       been given up on, or be for an earlier question */
   bool wanted (const QObject *context) const;

   //! ask the model what to do next, or for its answer
   void nextTurn ();
   QString prompt () const;
   static QJsonObject schema ();

   /** do what the model asked for, then ask it again. Each thing asked for
       has a slot, which keeps what was found in the order it was asked */
   void act (const QJsonObject &reply);
   void search (const QJsonObject &request, bool names, int slot);
   void read (const QJsonObject &request, int slot);

   //! what was asked for in @p slot is done, and @p text says what it found
   void done (int slot, const QString &text);

   void finish (const QJsonObject &reply);
   void fail (const QString &error);

   std::unique_ptr<AssistantBackend> _backend;
   std::unique_ptr<AskSource> _source;
   QStringList _excluded;
   QList<QPair<QString, QString> > _history;   //!< questions and answers

   QString _question;
   int _turn = 0;                //!< which turn this is, or 0 if none
   QString _found;               //!< what has been found so far
   QStringList _results;         //!< what this turn finds, in order
   int _waiting = 0;             //!< how many of those are still to come
   QSet<QString> _known;         //!< the stacks the model has been told of
   QHash<QString, QHash<int, QString> > _sent;    //!< pages sent, by stack

   /* what a request is made on behalf of: deleted to give up on it, so
      that an answer which comes later is not used */
   QObject *_context = nullptr;
   };
