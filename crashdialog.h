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
#include <QStringList>

class QCheckBox;
class QLabel;
class QObject;
class QPlainTextEdit;
class QPushButton;

class CrashSend;

/** Offers to send the reports of crashes since the user was last asked.

    The window shows each report exactly as it would be sent. Only the
    text is sent unless the user ticks the box to send the minidumps too,
    since those hold the threads' stacks, which may have small pieces of
    what Paperman was working on, such as file names. Either way the
    reports are not offered again, unless they could not be sent */
class CrashDialog : public QDialog
   {
   Q_OBJECT

public:
   /** a window for some reports

      \param reports  their paths, the newest first */
   explicit CrashDialog (const QStringList &reports,
                         QWidget *parent = nullptr);

   /** show a window for any reports not yet dealt with, if the user
       has not turned this off

      \returns the window, which is deleted when closed, or nullptr if
               there is nothing to offer */
   static CrashDialog *offer (QWidget *parent);

   /** what to do about reports, in the order of the choices in the
       options window */
   enum e_mode
      {
      Ask,     //!< show them and ask whether to send them (the default)
      Send,    //!< send their text without asking
      Never    //!< do nothing with them
      };

   //! what to do about reports
   static e_mode mode ();

   //! set what to do about reports, for Paperman and its viewer
   static void setMode (e_mode mode);

   //! whether reports sent without asking include their minidumps
   static bool sendDump ();

   //! set whether reports sent without asking include their minidumps
   static void setSendDump (bool send);

   /** send the text of any reports not yet dealt with, without asking,
       and say how it went in the status bar if \p parent is a main
       window. The minidumps go too only if sendDump() says so

      \returns what sends them, which is deleted once done, or nullptr if
               there is nothing to send */
   static CrashSend *sendQuietly (QWidget *parent);

   //! what sends the reports, so that a test can point it elsewhere
   CrashSend *crashSend () const { return _send; }

   //! what the window says about sending, for testing
   QString status () const;

   //! whether the box to send the minidumps is shown
   bool offersDump () const;

   //! tick the box to send the minidumps, or untick it
   void tickDump (bool send);

   //! send the reports, as the Send button does
   void sendReports ();

   //! deal with the reports without sending them, as Don't send does
   void dontSend ();

signals:
   //! sending has finished, whatever the outcome
   void sendDone (bool ok);

private:
   //! sending has finished
   void sent (bool ok, const QString &error);

   QStringList _reports;
   CrashSend *_send;
   QPlainTextEdit *_text;
   QCheckBox *_dump;       //!< send the minidumps too
   QCheckBox *_same;       //!< do the same next time, without asking
   QLabel *_status;
   QPushButton *_send_button;
   QPushButton *_skip_button;
   };
