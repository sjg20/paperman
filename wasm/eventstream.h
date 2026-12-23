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
*/

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPair>
#include <QUrl>

/** A reply which is read as it arrives, in a browser

   Qt's network code gives a page in a browser nothing of a reply until all
   of it has come, so a reply which never ends, such as a server's stream
   of events, brings nothing at all. This asks for one with the browser's
   own fetch(), which hands over each piece as it comes.

   Make and use it on the main thread. Deleting it ends the request, with
   no more signals */
class EventStream : public QObject
   {
   Q_OBJECT
public:
   typedef QList<QPair<QByteArray, QByteArray> > Headers;

   /** Ask for @p url, sending @p headers with the request */
   EventStream (const QUrl &url, const Headers &headers, QObject *parent);
   ~EventStream () override;

signals:
   //! the server has answered, with the HTTP @p status
   void answered (int status);

   //! the next piece of the reply is here
   void received (const QByteArray &data);

   //! the reply has ended or failed; nothing follows this
   void finished ();

private:
   int _id;    //!< what the browser's side knows this one by
   };
