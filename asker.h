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
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

#include "asktools.h"
#include "assistant.h"
#include "docfacts.h"

/** Answers a question about the papers in a repository, with an AI model.

    The model is not given the repository. It is asked what to look for,
    Paperman looks, and the model is asked again with what was found, until
    it can answer or has had enough turns. All it can do is ask for a
    search or for the text of pages of a stack which a search has found, so
    nothing written on a page can make it do more than that.

    If the user asks for papers to be named, filed, split, put together or
    thrown away, or for a folder, the model can suggest
    this too, if whoever uses this can do it (see setSuggest()). It is no more
    than a list which goes with the answer: whoever shows it asks the user,
    does what they agree to, and says so with changesDone(). Each change is
    checked first. If there is something wrong with one then the model is
    told, once, so that it can put it right.

    When there is something to do to more papers than it can read at once,
    such as sorting a folder, it says which they are, and this goes through
    them as a job, a batch at a time. It is given the first pages of each
    stack in the batch and suggests what to do with those, as an answer of
    its own. The next batch waits for nextBatch(), so that the user can
    check each one, or say something to be borne in mind for the rest.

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

   //! a run of pages which is to be a stack of its own
   struct Part
      {
      int page;         //!< its first page, from 0
      QString to;       //!< the path it is to have
      };

   //! what is suggested for a stack
   enum e_change
      {
      C_move,           //!< a new name, a new folder, or both
      C_folder,         //!< a new folder, with no stack
      C_split,          //!< divide it into several
      C_join,           //!< put others into it, after its own pages
      C_trash           //!< move it to the trash
      };

   /** something which is suggested. The paths are below the top of the
       repository */
   struct Change
      {
      QString stack;    //!< the stack
      QString to;       //!< the path it is to have. For the trash this is
                        //!< empty until it is done
      QString problem;  //!< why it cannot be done, empty if it can
      e_change kind = C_move;
      QList<Part> parts = {};    //!< for a split, what is taken out of it
      int pages = 0;             //!< and how many pages it has at first
      QStringList others = {};   //!< for a join, what goes into it, in order
      };

   //! how far through a job something is
   struct Batch
      {
      int first = 0;       //!< the first stack in it, from 0
      int count = 0;       //!< how many it has, 0 if it is not of a job
      int total = 0;       //!< how many the job has

      //! how many are left after it
      int left () const { return total - first - count; }
      };

   struct Answer
      {
      QString text;
      QList<Source> sources;
      QStringList show;    //!< the stacks to show, if some were asked for
      QList<Change> changes;  //!< what is suggested, if that was asked for
      QStringList read;    //!< each stack whose pages were sent
      int number = 0;      //!< which answer this is, counting from 1
      Batch batch = {};    //!< the part of a job which it is about, if any
      };

   /** what is on the user's screen, so that a question can be about "these"
       or "this folder". The paths are below the top of the repository */
   struct View
      {
      QString folder;         //!< the folder shown; "" for the top
      bool results = false;   //!< papers found are shown, not a folder
      QStringList selected;   //!< the stacks selected
      int page = -1;          //!< the page seen, from 0, if one is selected
      };

   //! the most stacks named of those selected, and of those shown before
   static constexpr int max_selected = 100;

   //! the most times the model is asked for each question
   static constexpr int max_turns = 6;

   //! the most searches, and stacks read, for each time it is asked
   static constexpr int max_searches = 8;
   static constexpr int max_stacks = 8;

   //! the most stacks which it can suggest changes to
   static constexpr int max_changes = 100;

   //! the most stacks in each batch of a job
   static constexpr int max_batch = 12;

   //! how many pages of each it is given at first, and the most text of each
   static constexpr int batch_pages = 3;
   static constexpr int batch_page_chars = 2500;

   //! the most things said during a job which are borne in mind for the rest
   static constexpr int max_remarks = 10;

   //! the most stacks which it can divide one into
   static constexpr int max_parts = 100;

   //! the most text sent of what was found, after which it has to answer
   static constexpr int max_found_chars = 150000;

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

   //! change what answers, when no question is being answered
   void setBackend (std::unique_ptr<AssistantBackend> backend);

   /** folders to leave out, with everything below them, as paths below the
       top of the repository. If this changes them, earlier questions are
       forgotten, as what was said may name what is now left out */
   void setExcluded (const QStringList &folders);
   QStringList excluded () const { return _tools.excluded (); }

   //! folders to leave out, from the settings
   static QStringList excludedSetting ();
   static void setExcludedSetting (const QStringList &folders);

   //! whether to keep facts about the papers read, which it does at first
   void setKeepFacts (bool keep) { _keep_facts = keep; }

   //! the same, from the settings
   static bool keepFactsSetting ();
   static void setKeepFactsSetting (bool keep);

   //! whether it can suggest changes to stacks, which it cannot at first
   void setSuggest (bool suggest) { _suggest = suggest; }

   /** say what the user is looking at, which goes with each question asked
       from now on. What is in a folder left out is not mentioned */
   void setView (const View &view) { _view = view; }

   /** ask a question, which may follow on from those before. Nothing
       happens if one is being answered */
   void ask (const QString &question);

   /** the next batch of the job which was started, if there is any more of
       it. Its count is 0 if not */
   Batch nextOfJob () const;

   /** go on with the job. This gives an answer, as a question does, and if
       it fails then the same batch is next again. Nothing happens if there
       is no more of it, or a question is being answered */
   void nextBatch ();

   //! do no more of the job
   void endJob ();

   /** ask the model to draft some notes about how the papers are filed,
       from the names of folders and of some of the stacks in them, for the
       user to correct

      \param context  @p done is not called once this has gone
      \param done     called with the notes, or with why there are none */
   void draftGuide (QObject *context,
                    std::function<void (const QString &guide,
                                        const QString &error)> done);

   /** say what the user decided about the changes suggested in an answer, so
       that the next question can follow on from it

      \param number  the number of the answer
      \param done    what was done, with the path each stack got; empty if
                     the user did not want them */
   void changesDone (int number, const QList<Change> &done);

   /** a stack has moved, or has another name, whoever did it. The paths are
       below the top of the repository */
   void stackMoved (const QString &from, const QString &to);

   //! a stack has other pages now, or has come or gone, whoever did it
   void stackChanged (const QString &stack);

   //! give up on the question being answered, if any
   void stop ();

   bool busy () const { return _context != nullptr; }

   /** the words of a question which are worth looking for: not those which
       any question might have, nor any under three letters unless they are
       numbers or in capitals */
   static QStringList wordsToFind (const QString &question);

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
   /** whether something done for @p context is still of use: it may have
       been given up on, or be for an earlier question */
   bool wanted (const QObject *context) const;

   /** look for the words of the question before the model is asked, so
       that it has something to go on the first time */
   void lookFirst ();

   /** go on once the source is up to date, or give up if it cannot be

      \param context  what it is for: nothing happens if this is given up on
      \param go       what to do */
   void whenReady (QObject *context, std::function<void ()> go);

   /** get ready to answer something, with nothing found yet

      \returns what is done on behalf of it, which is over once this has
               gone */
   QObject *begin ();

   /** start a job which the model asks for

      \param job  has 'task', 'folders', 'stacks' and 'selected'
      \returns false if there are no stacks to do it to */
   bool startJob (const QJsonObject &job);

   //! read the first pages of each stack in the batch, then ask the model
   void readBatch ();

   //! say which batch this is and what to do, for the model
   QString batchText () const;

   //! say what job there is more of, for the model
   QString jobText () const;

   //! get ready for \p count things to be done, each with a slot
   void expect (int count);

   //! ask the model what to do next, or for its answer
   void nextTurn ();
   QString prompt () const;

   //! say what the user is looking at, for the model
   QString viewText () const;
   QJsonObject schema () const;

   /** do what the model asked for, then ask it again. Each thing asked for
       has a slot, which keeps what was found in the order it was asked */
   void act (const QJsonObject &reply);

   /** something to be called with what is found for @p slot, which tells
       the user and then the model */
   AskTools::Done gotResult (int slot);

   /** keep the facts which the model gives with its answer

      \param given   what it gave
      \param number  the number of the answer
      \param sent    the pages it was sent of each stack */
   void keepFacts (const QJsonArray &given, int number,
                   const QHash<QString, QHash<int, QString> > &sent);

   //! the changes in a reply while they are checked
   struct Checking;

   /** check the changes which the model suggests

      \param reply  its reply
      \param wrong  returns what is wrong with them, for the model, with a
                    line for each
      \returns the changes, in the order they are to be done, without any
               which would do nothing, or are to a stack which it has not
               been told of */
   QList<Change> checkChanges (const QJsonObject &reply, QString &wrong);

   //! check the folders it wants made, which come first
   void checkFolders (const QJsonArray &given, Checking &check);

   /** check that a stack is one which can be changed

      \returns true if so, and that nothing else is to be done to it */
   bool checkStack (const QString &stack, Checking &check);

   /** work out where a stack goes

      \param change   what is suggested, with its stack. If it cannot go
                      there, this gets the problem
      \param obj      has the 'name' and 'folder' which it is to have, either
                      of them empty to keep what it has
      \param base     the name to use if none is given, empty for its own
      \returns the path which it is to have */
   QString placeFor (Change &change, const QJsonObject &obj,
                     const QString &base, Checking &check);

   void checkSplit (const QJsonObject &obj, Checking &check);
   void checkJoin (const QJsonObject &obj, Checking &check);

   //! whether a reply suggests anything to be done
   static bool hasChanges (const QJsonObject &reply);

   //! what was asked for in @p slot is done, and @p text says what it found
   void done (int slot, const QString &text);

   void finish (const QJsonObject &reply, const QList<Change> &changes);
   void fail (const QString &error);

   std::unique_ptr<AssistantBackend> _backend;
   std::unique_ptr<AskSource> _source;
   AskTools _tools;

   //! a question which has been answered
   struct Asked
      {
      QString question;
      QString answer;       //!< what was said and shown
      int number;           //!< the number of the answer
      bool pending;         //!< it suggests changes which are not settled
      bool settled;         //!< it did, and the user has decided
      QList<Change> done;   //!< those which were made, with where each stack
                            //!< is now, as they may be undone
      };

   //! say what came of the changes suggested in an answer, for the model
   QString outcomeText (const Asked &before) const;

   //! whether a change which was made has been undone since
   bool isUndone (const Change &change) const;

   //! something to do to many stacks, a batch at a time
   struct Job
      {
      QString question;     //!< what the user asked for
      QString task;         //!< the same, as the model put it
      QStringList stacks;   //!< the stacks, in order
      int done = 0;         //!< how many of those have been dealt with
      int last = 0;         //!< how many of these were in the last batch
      QStringList remarks;  //!< what the user has said since it started
      };

   QList<Asked> _history;
   Job _job;
   Batch _batch;                 //!< the part of it being done now, if any

   QString _question;
   View _view;                   //!< what the user is looking at
   QStringList _shown;           //!< the stacks last shown to them, or
                                 //!< last changed
   bool _corrected = false;      //!< told what is wrong with its changes
   bool _keep_facts = true;
   bool _suggest = false;
   int _answers = 0;             //!< how many answers there have been
   int _turn = 0;                //!< how many times the model has been asked
   QString _found;               //!< what has been found so far
   QStringList _results;         //!< what this turn finds, in order
   int _waiting = 0;             //!< how many of those are still to come
   QHash<QString, QHash<int, QString> > _sent;    //!< pages sent, by stack
   QHash<QString, int> _pagecounts;    //!< of the stacks read so far

   /* what a request is made on behalf of: deleted to give up on it, so
      that an answer which comes later is not used */
   QObject *_context = nullptr;
   };
