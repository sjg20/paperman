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

#include <functional>
#include <memory>

#include <QDialog>
#include <QTemporaryDir>

#include "gmail.h"
#include "mailrecord.h"

class GoogleAuth;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;

/** Finds papers in the user's Gmail and adds those they tick.

    There are three pages. The first is there until Paperman has a client
    to sign in to Google with, the next until the user has signed in, and
    the last has the papers which were found. The window can stay open
    while Paperman is used. Nothing is fetched until the user asks for it */
class Maildialog : public QDialog
   {
   Q_OBJECT

public:
   //! called with how many of the papers were added and what went wrong
   typedef std::function<void (int count, const QString &error)> Added;

   /** adds papers to the repository

      \param paths   the files, which stay there until Paperman closes
      \param from    where each came from, in words
      \param folder  the folder they go in, below the top of the
                     repository; empty for the one which is shown
      \param done    called when they have been added */
   typedef std::function<void (const QStringList &paths,
                               const QStringList &from,
                               const QString &folder, Added done)> Adder;

   explicit Maildialog (Adder adder, QWidget *parent = nullptr);

   //! the pages
   enum
      {
      page_client,
      page_sign_in,
      page_papers
      };

   //! the columns of the table
   enum
      {
      col_paper,     //!< the name of the file, with the tick
      col_from,
      col_subject,
      col_date,
      col_size,

      col_count
      };

   GoogleAuth *auth () { return _auth; }
   Gmail *mail () { return _mail; }

   //! take the client from a file, saying so if it is no use
   void useClientFile (const QString &path);

   //! the folder papers go in unless the user wants them elsewhere
   static const char *inbox;

public slots:
   //! sign in, or give up doing so
   void signIn ();
   void signOut ();

   //! look for papers, from the newest
   void look ();

   //! add the papers which are ticked
   void addPapers ();

   void done (int result) override;

private:
   //! a paper which was found, which has the same row in the table
   struct Row
      {
      Gmail::Paper paper;
      Mailrecord::e_state state;    //!< what it was when it was found
      };

   QWidget *makeClientPage ();
   QWidget *makeSignInPage ();
   QWidget *makePapersPage ();

   //! choose the file with the client
   void chooseClient ();

   //! show the page which suits
   void showPage ();

   //! papers have been found, or there are no more for now
   void found (const QList<Gmail::Paper> &papers);
   void finished (bool more, const QString &error);

   //! the papers which were ticked have been fetched
   void fetched (const QList<Gmail::Fetched> &list);

   //! show in the row of a paper what has become of it
   void showState (int row);

   //! bring the buttons and the count into step with what is ticked
   void refresh ();

   bool ticked (int row) const;
   int countTicked () const;

   //! tick all which are shown, or none
   void tickAll (bool tick);

   //! say how things are, below the papers
   void say (const QString &text);

   Adder _adder;
   GoogleAuth *_auth;
   Gmail *_mail;
   Mailrecord _record;

   //! where papers are fetched to; what was added can be undone and done
   //! again, which needs the files
   std::unique_ptr<QTemporaryDir> _dir;
   int _fetches = 0;       //!< how many times papers have been fetched

   QList<Row> _rows;
   bool _more = false;     //!< there is more mail to look at
   bool _adding = false;   //!< papers are being fetched or added

   QStackedWidget *_pages;
   QLabel *_client_error;
   QLabel *_sign_in_text;
   QPushButton *_sign_in;
   QLabel *_account;
   QPushButton *_sign_out;
   QComboBox *_kind, *_period, *_folder;
   QLineEdit *_words;
   QPushButton *_look, *_look_more, *_tick, *_add;
   QTableWidget *_table;
   QCheckBox *_show_added;
   QLabel *_status;
   };
