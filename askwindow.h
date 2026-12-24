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

#include <QDialog>

#include "asker.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QUrl;

/** Asks questions about the papers in a repository and shows the answers.

    The questions and answers run down the window, with the box for the next
    question below. Under each answer are the pages it comes from, each a
    link which opens that page, then any facts which were kept with the papers
    read for it, and a link which lists what was looked for and read to find
    it, so that the user can see what the model was told.

    The window stays open while the rest of Paperman is used */
class AskWindow : public QDialog
   {
   Q_OBJECT

public:
   /** \param asker  answers the questions, which this takes over
       \param where  the name of the repository asked about */
   AskWindow (Asker *asker, const QString &where, QWidget *parent = nullptr);

   Asker *asker () const { return _asker; }

   //! ask a question, as if typed
   void ask (const QString &question);

   //! show the window, ready for a question to be typed
   void present ();

   /** let the user change the notes about how the papers are filed, which
       the model is given with each question */
   void editGuide ();

   //! what has been asked and answered, as text
   QString transcript () const;

signals:
   //! the user wants to see a page of a stack, given by its path below the
   //! top of the repository, with the page from 0
   void openPage (const QString &stack, int page);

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
      QStringList steps;       //!< what was looked for and read
      bool show_steps = false; //!< they are listed, not only counted
      int number = 0;          //!< the answer's number, 0 if there is none
      QStringList kept;        //!< facts kept with the papers read for it
      };

   /** show all the entries

      \param scroll  bring the last question to the top, so that its answer
                     is in view; else stay at the same place */
   void showEntries (bool scroll);

   //! a question is being answered, or no longer
   void setBusy (bool busy);

   //! the question being answered now has an answer, or will have none
   void finished (const QString &html);

   Asker *_asker;
   QTextBrowser *_log;
   QLabel *_status;
   QLineEdit *_question;
   QPushButton *_button;
   QList<Asker::Source> _links;   //!< what the links open, by number
   QList<Entry> _entries;         //!< the questions asked, in order
   };
