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

#include <QElapsedTimer>
#include <QObject>
#include <QSet>

#include <functional>

#include "asktools.h"
#include "remotebackend.h"

/** Looks for the answer to a question in a repository on a server.

    The server does the searching and reading, with its own index, and this
    asks it to. What has to be known at once, which is the folders, the
    stacks and the notes about the filing, is kept here and brought up to
    date by refresh(). The list of stacks can be long, so it is only sent
    when it has changed.

    The server is only given what to look for. It is not told the question,
    nor anything the model says */
class RemoteAskSource : public AskSource
   {
public:
   //! gives the server, or nullptr if it is not connected any more
   typedef std::function<RemoteBackend * ()> Server;

   /** \param server  gives the server, which is asked for each time
       \param repo    the name of the repository there */
   RemoteAskSource (const Server &server, const QString &repo);

   void refresh (QObject *context, Finished done) override;

   QStringList folders () override { return _folders; }
   QStringList stacks () override { return _stacks; }
   bool isFolder (const QString &path) override;
   QString realStack (const QString &path) override;
   void stackMoved (const QString &from, const QString &to) override;
   void findNames (const Search &search, QObject *context,
                   Found found) override;
   void findText (const Search &search, QObject *context,
                  Found found) override;
   void readPages (const QString &stack, const QList<int> &pages,
                   QObject *context, Read read) override;
   void findFacts (const FactsQuery &query, int max, QObject *context,
                   Found found) override;
   QString warning () override;
   QString guide () override { return _guide; }
   void setGuide (const QString &text, QObject *context,
                  Finished done) override;
   QStringList examples () override;

   //! how often to ask how far the server's index has got, in milliseconds
   static constexpr int status_ms = 5000;

private:
   //! what the server says of its index
   enum e_index
      {
      I_unknown,        //!< nothing yet
      I_none,           //!< it has none
      I_filling,        //!< it is going through the stacks for the first time
      I_ready
      };

   /** ask the server for the results of a search

      \param what   the search, for RemoteBackend::askAbout()
      \param query  what to look for */
   void search (const QString &what, const RemoteBackend::Query &query,
                QObject *context, Found found);

   //! what to look for, as the server takes it
   static RemoteBackend::Query queryFor (const Search &search);

   //! note how far the server's index has got, from its status
   void takeStatus (const QJsonObject &status);

   void setFolders (const QStringList &folders);
   void setStacks (const QStringList &stacks);

   //! what to say if the server is not connected
   static QString goneText ();

   Server _server;
   QString _repo;
   QStringList _folders;         //!< the ones nearest the top first
   QSet<QString> _folder_set;
   QStringList _stacks;
   QSet<QString> _stack_set;
   QString _etag;                //!< the version of the list of stacks
   QString _guide;
   e_index _index = I_unknown;
   int _done = 0, _total = 0;    //!< the stacks which the index has, of all
   QElapsedTimer _status_age;    //!< since the status was asked for
   QString _error;               //!< why the server could not be asked
   QObject _own;                 //!< what this asks for itself goes with this
   };
