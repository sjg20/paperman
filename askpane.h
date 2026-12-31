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

#include <QWidget>

#include <functional>

#include "asker.h"

class QFrame;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTextBrowser;
class QTimer;
class QUrl;

/** Asks questions about the papers in a repository and shows the answers,
    in a pane beside the papers.

    The questions and answers run down the pane, with the box for the next
    question below. Under each answer are a few of the pages it comes from,
    each a link which opens that page. Another link shows the details: all of
    the pages, with the words which show it, any facts which were kept with
    the papers read for it, and what was looked for and read to find it, so
    that the user can see what the model was told. If papers were asked for
    they are shown with the other stacks, and a link brings them back.

    If something is suggested, such as new names or folders for some stacks,
    or to split one, this is listed above the question box, each thing with a
    tick. Nothing is changed until the user says to, and then only those which
    are ticked. A folder which is to be made has a tick of its own, which
    goes with those of what is to go in it.

    A job, which is something to do to many stacks, is done a batch at a time.
    Each is an answer with changes like any other. Between them there is a bar
    with how far it has got, and buttons to go on or to finish there. Doing the
    changes goes on as well */
class AskPane : public QWidget
   {
   Q_OBJECT

public:
   //! makes what answers the questions
   typedef std::function<Asker * ()> Maker;

   //! gets it ready for a question
   typedef std::function<void (Asker *asker)> Prepare;

   /** called once stacks have been changed

      \param done   what was done, with the path each stack got; empty if
                    nothing was
      \param error  why something could not be done, or empty if all was */
   typedef std::function<void (const QList<Asker::Change> &done,
                               const QString &error)> Changed;

   /** changes some stacks, as the user has agreed, calling @p changed when
       it has, which may be before it returns */
   typedef std::function<void (const QList<Asker::Change> &changes,
                               Changed changed)> Changer;

   /** \param maker    makes what answers the questions, which this takes
                        over. It starts to go through the papers when made,
                        so this waits until the user turns to the question
                        box
       \param where    the name of the repository asked about */
   AskPane (const Maker &maker, const QString &where,
            QWidget *parent = nullptr);

   //! set what is called just before each question is asked
   void setPrepare (const Prepare &prepare) { _prepare = prepare; }

   //! set what changes stacks; without this, no changes are offered
   void setChanger (const Changer &changer);

   /** a stack has moved, or has another name, whoever did it, so anything
       here which leads to it must follow

      \param from  the path it had, below the top of the repository
      \param to    the path it has now */
   void stackMoved (const QString &from, const QString &to);

   //! a stack has other pages now, or has come or gone, whoever did it
   void stackChanged (const QString &stack);

   //! what answers the questions, made now if it has not been
   Asker *asker ();

   //! whether that has been made
   bool started () const { return _asker != nullptr; }

   //! ask a question, as if typed
   void ask (const QString &question);

   //! get ready for a question to be typed
   void present ();

   QSize sizeHint () const override;

   //! the most pages linked to below an answer; the rest are in the details
   static constexpr int max_links = 4;

   //! the most lines of the list of changes seen at once
   static constexpr int max_lines = 10;

   //! the most batches of a job which suggest nothing before it waits
   static constexpr int max_passed = 5;

   //! how often to bring the warning up to date, in milliseconds
   static constexpr int refresh_ms = 1000;

   /** let the user change the notes about how the papers are filed, which
       the model is given with each question */
   void editGuide ();

   //! what has been asked and answered, as text
   QString transcript () const;

signals:
   //! the user wants to see a page of a stack, given by its path below the
   //! top of the repository, with the page from 0
   void openPage (const QString &stack, int page);

   /** the user wants to see some stacks

      \param stacks    their paths below the top of the repository
      \param question  what they were found for
      \param asked     true if a link was pressed, false if they come with
                       an answer */
   void showStacks (const QStringList &stacks, const QString &question,
                    bool asked);

   //! the user has finished with the pane for now
   void left ();

protected:
   bool event (QEvent *event) override;
   void keyPressEvent (QKeyEvent *event) override;
   bool eventFilter (QObject *watched, QEvent *event) override;

private slots:
   //! ask what is in the box, or give up on what is being asked
   void askPressed ();

   void showStep (const QString &what);
   void showAnswer (const Asker::Answer &answer);
   void showError (const QString &error);
   void showKept (int number, const QString &stack, const Docfacts &facts,
                  const QString &error);
   void followLink (const QUrl &url);

   //! do the changes which are ticked
   void doChanges ();

   //! the user does not want the changes
   void dropChanges ();

   //! go on to the next batch of a job, without the changes offered, if any
   void nextBatch ();

   //! do no more of the job
   void finishJob ();

private:
   //! a question, and what came of it
   struct Entry
      {
      QString question;
      QString answer;          //!< the answer or why there is none, as HTML
      QString stacks_link;     //!< a link which shows its stacks, if any
      QString outcome;         //!< what came of the changes suggested, if any
      QStringList steps;       //!< what was looked for and read
      QList<int> sources;      //!< the pages it comes from, by link number
      bool show_details = false; //!< show those, 'kept' and 'steps'
      int number = 0;          //!< the answer's number, 0 if there is none
      QStringList kept;        //!< facts kept with the papers read for it
      };

   /** show all the entries

      \param scroll  bring the last question to the top, so that its answer
                     is in view; else stay at the same place */
   void showEntries (bool scroll);

   //! say what the user should know about how much can be found, if anything
   void showWarning ();

   //! show what is sent, while nothing has been asked
   void showIntro ();

   //! where an answer is from, what was kept and what was looked for
   QString detailsHtml (const Entry &entry) const;

   /** a link which opens a page, with its path and quote as a tooltip

      \param num   its number in _links
      \param text  what the link says */
   QString pageLink (int num, const QString &text) const;

   /** a link which shows some stacks

      \param stacks    the stacks
      \param question  what they were found for
      \param text      what the link says */
   QString stacksLink (const QStringList &stacks, const QString &question,
                       const QString &text);

   /** something is about to be asked, so make an entry for it and get ready

      \param what  the question, or what is asked about */
   void begin (const QString &what);

   //! go on to the next batch, if there is one and nothing else is going on
   void goOn ();

   //! whether there is more of a job to do
   bool hasJob () const;

   //! say how far the job has got, if there is one which can go on
   void showJob ();

   //! which of a job's stacks are in a batch
   static QString batchName (const Asker::Batch &batch);

   //! a question is being answered, or no longer
   void setBusy (bool busy);

   //! the question being answered now has an answer, or will have none
   void finished (const QString &html);

   //! list some changes for the user to agree to
   void offerChanges (const Asker::Answer &answer);

   /** say what came of the changes which an answer suggested, and put away
       the list of them if it is still there

      \param number   the number of the answer
      \param done     what was done, empty if nothing was
      \param outcome  what to say of it below the answer */
   void closeChanges (int number, const QList<Asker::Change> &done,
                      const QString &outcome);

   /** the changes which the user agreed to have been made, or as many as
       could be

      \param number   the number of the answer which they are from
      \param offered  all those which were listed
      \param wanted   how many of them were wanted
      \param done     those which were done
      \param error    why some could not be, if so */
   void changed (int number, const QList<Asker::Change> &offered, int wanted,
                 const QList<Asker::Change> &done, const QString &error);

   //! say on the button how many changes are ticked
   void countTicks ();

   /** the tick of a change has been set or cleared. If this leaves something
       with no folder to go to, or a folder is needed, do the same for that */
   void tickChanged (QListWidgetItem *item);

   //! whether a change is to a folder which is not there, for others to need
   bool makesFolder (int row, const QString &folder) const;

   //! the most stacks named when several are to be put together
   static constexpr int max_names = 6;

   //! what a list of changes is called, as a question
   QString offerTitle (bool &one_folder) const;

   /** what the user is told of a change

      \param change      the change
      \param one_kind    all in the list are of the same kind, which the title
                         says
      \param one_folder  the title says which folder they go to */
   static QString changeLine (const Asker::Change &change, bool one_kind,
                              bool one_folder);

   //! stacks which a link shows, and what they were found for
   struct Stacks
      {
      QStringList stacks;
      QString question;
      };

   Maker _maker;
   Prepare _prepare;
   Changer _changer;
   Asker *_asker = nullptr;       //!< nullptr until it is needed
   QTextBrowser *_log;
   QLabel *_status;
   QLineEdit *_question;
   QPushButton *_button;
   QFrame *_offer;                //!< shown while there are changes to agree to
   QLabel *_offer_title;
   QListWidget *_offer_list;      //!< a row for each of _changes
   QPushButton *_do_it;
   QFrame *_job;                  //!< shown while there is a job to go on with
   QLabel *_job_text;
   QPushButton *_next;
   int _passed = 0;               //!< batches in a row which suggest nothing
   QList<Asker::Change> _changes; //!< the changes offered
   int _offered = 0;              //!< the number of the answer they are from
   bool _changing = false;        //!< changes are being made now
   QTimer *_refresh;              //!< runs while there is a warning to update
   QList<Asker::Source> _links;   //!< what the links open, by number
   QList<Stacks> _stacks;         //!< what the links show, by number
   QList<Entry> _entries;         //!< the questions asked, in order
   };
