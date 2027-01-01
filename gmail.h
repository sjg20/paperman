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

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

class GoogleAuth;
class QNetworkAccessManager;

/** Looks through the mail of a Google account for papers which are
    attached to it, and fetches them.

    Google does the searching. What is asked for about each message is who
    it is from, its subject, its date and what is attached, not what it
    says, and nothing in the account is changed: a message which has not
    been read stays so.

    Mail comes from anyone, so nothing in it is trusted. Only files which
    can be stacks are taken, and only if they are what they claim to be,
    with names which are made safe */
class Gmail : public QObject
   {
   Q_OBJECT

public:
   //! which papers to look for
   enum e_kind
      {
      k_bills,       //!< PDFs whose mail reads like a bill or statement
      k_any,         //!< anything attached, pictures too

      k_count
      };

   //! what to look for
   struct Look
      {
      e_kind kind = k_bills;
      int months = 3;      //!< how far back to go; 0 for all of it
      QString words;       //!< what else to ask for, as in Gmail's own box
      };

   //! a paper attached to a message
   struct Paper
      {
      QString message;     //!< Google's ID for the message
      QString part;        //!< which part of it this is
      QString attachment;  //!< what to ask for; differs each time it is seen
      QString name;        //!< a safe name for the file
      QString from;        //!< who sent it, as the message gives it
      QString subject;
      QDateTime date;
      qint64 size = 0;     //!< in bytes

      //! names this paper for good, within the account
      QString key () const { return message + "/" + part; }
      };

   //! what came of fetching a paper
   struct Fetched
      {
      Paper paper;
      QString path;        //!< where it is, or empty if it could not be had
      QString error;       //!< why not
      };

   //! called with the reply, or with why there is none
   typedef std::function<void (const QJsonObject &reply,
                               const QString &error)> Got;

   explicit Gmail (GoogleAuth *auth, QObject *parent = nullptr);

   /** what to put in Gmail's search box to find what is wanted */
   static QString query (const Look &look);

   /** the papers attached to a message

      \param msg   the message, as Google gives it
      \param kind  which are wanted: bills do not come as pictures */
   static QList<Paper> papersIn (const QJsonObject &msg,
                                 e_kind kind = k_any);

   /** make a name from a message safe for a file, on any system

      \param name  the name, which can be anything at all
      \param type  the type which the message says the file is
      \returns the name, or an empty string if it is not a file which can
               be a stack */
   static QString safeName (const QString &name, const QString &type);

   /** check that a file is what its name says it is

      \param name  the name, from safeName()
      \param data  what is in it */
   static bool looksRight (const QString &name, const QByteArray &data);

   //! get the address of the account
   void findAccount (std::function<void (const QString &address,
                                         const QString &error)> done);

   /** look for papers, the newest first. found() tells of them as they
       come and finished() when there are no more for now. What was being
       looked for before is given up */
   void find (const Look &look);

   //! look further back, if finished() said there may be more
   void findMore ();

   //! give up looking and fetching
   void stop ();

   //! whether it is looking or fetching
   bool busy () const { return _busy; }

   /** fetch papers, in turn, each into a folder of its own as two can
       have the same name

      \param papers  which ones
      \param dir     where to put them
      \param step    called with how many are done, as each is
      \param done    called with what came of each, unless stop() is */
   void fetch (const QList<Paper> &papers, const QString &dir,
               std::function<void (int count)> step,
               std::function<void (const QList<Fetched> &fetched)> done);

   //! how many messages to look at in one go
   static constexpr int page_messages = 50;

   //! a picture smaller than this is a logo or the like, not a paper
   static constexpr int min_picture = 40 * 1024;

   //! for testing: wait this long, in ms, before asking again when busy
   void setRetryWait (int ms) { _retry_ms = ms; }

signals:
   /** papers have been found

      \param papers  the next of them, in order */
   void found (const QList<Gmail::Paper> &papers);

   /** it has finished looking, for now

      \param more   whether there is more mail to look at
      \param error  why it could not go on, or empty */
   void finished (bool more, const QString &error);

private:
   //! a lot of messages being looked at
   struct Batch;

   //! what is needed to put one paper after another
   struct Fetching;

   /** ask Google for something

      \param path   what, below the address of the mail
      \param items  names and values for the query
      \param got    called with the reply, unless stop() is called first
      \param tries  how many times it has been asked for already */
   void get (const QString &path, const QStringList &items, Got got,
             int tries = 0);

   //! ask for the next message of a batch, or finish it
   void nextMessage (std::shared_ptr<Batch> batch);

   //! fetch the next paper, or finish
   void nextPaper (std::shared_ptr<Fetching> job);

   //! why a request failed, in words
   static QString reason (const QJsonObject &reply, const QString &other);

   GoogleAuth *_auth;
   QNetworkAccessManager *_net;
   QString _query;         //!< what is being looked for
   e_kind _kind = k_any;   //!< and which papers in what is found
   QString _page;          //!< Google's word for where to go on from
   bool _busy = false;
   int _job = 0;           //!< changes when what was going on is given up
   int _retry_ms = 1000;
   };

Q_DECLARE_METATYPE (QList<Gmail::Paper>)
