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

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>

#include <functional>
#include <memory>

#include "asktools.h"

/** Lets another program's AI model search and read the papers in a
    repository, using the Model Context Protocol (MCP), which AI apps have
    for this.

    The app starts Paperman, sends it requests and gets the answers, each a
    line of JSON. It can search, list folders and read pages, all through
    AskTools, so the folders which the user does not want looked in are left
    out. There is no request which changes anything.

    There are two ways to talk. From the 2026-07-28 version of the protocol
    each request says which version it uses and stands alone. Before that
    there is a greeting first, 'initialize', which settles it for the rest.
    This does either, going by what it is sent */
class McpServer : public QObject
   {
   Q_OBJECT

public:
   typedef std::function<std::unique_ptr<AskSource> ()> Open;

   //! the version in which each request stands alone
   static const char *const version;

   //! the most text given of each page, when it has more than a page should
   static constexpr int max_page_chars = 20000;

   /** \param open  makes what to look in. As an app starts this whether or
                   not it is to be used, that waits until it is */
   explicit McpServer (const Open &open, QObject *parent = nullptr);
   ~McpServer () override;

   //! folders to leave out: see AskTools
   void setExcluded (const QStringList &folders);

   //! take in a line from the app: a request, which reply() answers, or not
   void receive (const QByteArray &line);

   //! whether there are requests still to be answered
   bool busy () const { return !_waiting.isEmpty (); }

   //! give up on any requests, and stop looking in the repository
   void close ();

   AskSource *source () const { return _source.get (); }

   /** keep standard output for the app alone: anything else which this
       program or its libraries print goes to standard error instead. Call
       this before anything can print

      \returns the file descriptor to write to the app with */
   static int takeStdout ();

   /** serve a repository on standard input and output, until the app closes
       them

      \param dir  the repository, or empty for the first one set up
      \param out  the file descriptor from takeStdout()
      \returns the exit code of the program */
   static int serve (const QString &dir, int out);

signals:
   //! a line to send to the app, with no newline
   void reply (const QByteArray &line);

   //! a tool is about to look in the repository
   void used ();

private:
   /** how the answer to a request is written, which depends on the version
       of the protocol */
   struct Request
      {
      QJsonValue id;
      bool modern = false;    //!< it says which version it uses
      };

   //! something the model can do
   struct Tool
      {
      const char *name;
      const char *title;
      const char *about;      //!< for the model, to know when to use it
      QJsonObject takes;      //!< what it can be given, by name
      QStringList needs;      //!< those of them it must be given
      };

   static QList<Tool> tools ();

   void request (const QString &method, const QJsonObject &params,
                 const Request &req);
   QJsonArray toolList () const;
   void call (const QJsonObject &params, const Request &req);

   /** check what a tool has been given

      \returns what is wrong, for the model to put right, or empty if ok */
   static QString check (const Tool &tool, const QJsonObject &args);

   //! get ready to look in the repository, the first time
   void openSource ();

   void send (const Request &req, QJsonObject result);
   void sendText (const Request &req, const QString &text, bool failed);
   void sendError (const QJsonValue &id, int code, const QString &message,
                   const QJsonObject &data = QJsonObject ());

   //! what a request is known by while it is being answered
   static QByteArray keyFor (const QJsonValue &id);

   Open _make_source;
   std::unique_ptr<AskSource> _source;
   std::unique_ptr<AskTools> _tools;
   QStringList _excluded;
   bool _greeted = false;     //!< the app has used the older greeting

   /* what each request is being answered on behalf of, by its key: deleted
      to give up on it */
   QHash<QByteArray, QPointer<QObject> > _waiting;
   };
