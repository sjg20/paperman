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

class QKeyEvent;
class QLabel;
class QLineEdit;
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
    they are shown with the other stacks, and a link brings them back */
class AskPane : public QWidget
   {
   Q_OBJECT

public:
   //! makes what answers the questions
   typedef std::function<Asker * ()> Maker;

   //! gets it ready for a question
   typedef std::function<void (Asker *asker)> Prepare;

   /** \param maker    makes what answers the questions, which this takes
                        over. It starts to go through the papers when made,
                        so this waits until the user turns to the question
                        box
       \param where    the name of the repository asked about */
   AskPane (const Maker &maker, const QString &where,
            QWidget *parent = nullptr);

   //! set what is called just before each question is asked
   void setPrepare (const Prepare &prepare) { _prepare = prepare; }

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

private:
   //! a question, and what came of it
   struct Entry
      {
      QString question;
      QString answer;          //!< the answer or why there is none, as HTML
      QString stacks_link;     //!< a link which shows its stacks, if any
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

   //! a question is being answered, or no longer
   void setBusy (bool busy);

   //! the question being answered now has an answer, or will have none
   void finished (const QString &html);

   //! stacks which a link shows, and what they were found for
   struct Stacks
      {
      QStringList stacks;
      QString question;
      };

   Maker _maker;
   Prepare _prepare;
   Asker *_asker = nullptr;       //!< nullptr until it is needed
   QTextBrowser *_log;
   QLabel *_status;
   QLineEdit *_question;
   QPushButton *_button;
   QTimer *_refresh;              //!< runs while there is a warning to update
   QList<Asker::Source> _links;   //!< what the links open, by number
   QList<Stacks> _stacks;         //!< what the links show, by number
   QList<Entry> _entries;         //!< the questions asked, in order
   };
