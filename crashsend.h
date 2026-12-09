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

#include <QObject>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

/** Sends crash reports to the Paperman website, one request for each.

    Each request carries the report's text and, if the user agreed, its
    minidump, and nothing else: no identifier for the user or the
    machine. The website answers with a reference for each report, which
    the user can quote when asking about the crash */
class CrashSend : public QObject
   {
   Q_OBJECT

public:
   explicit CrashSend (QObject *parent = nullptr);

   /** send reports, in turn

      \param reports    their paths
      \param with_dump  send each one's minidump too, if it has one */
   void send (const QStringList &reports, bool with_dump);

   //! send to this address instead of the website's, for testing
   void setUrl (const QUrl &url) { _url = url; }

   //! the website's address for reports
   static QUrl defaultUrl ();

   /** send reports to this address from now on, for testing; an empty
       one goes back to the website */
   static void setDefaultUrl (const QUrl &url);

   //! the references the website gave for the reports sent so far
   const QStringList &refs () const { return _refs; }

signals:
   /** every report has been sent, or one could not be

      \param ok     true if all were sent
      \param error  what went wrong, if one could not be */
   void done (bool ok, const QString &error);

private:
   //! send the next report, or finish
   void next ();

   //! the reply for a report has come
   void finished (QNetworkReply *reply);

   QNetworkAccessManager *_net;
   QUrl _url;
   QStringList _todo;      //!< the reports still to send
   QString _current;       //!< the report being sent
   bool _with_dump = false;
   QStringList _refs;
   };
