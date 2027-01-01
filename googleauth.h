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

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkRequest;
class QTcpServer;
class QTcpSocket;

/** Signs in to a Google account, so that its mail can be read.

    The user does this in their own web browser, on Google's pages, so
    Paperman never sees the password. Google then sends the browser back to
    an address on this computer, which is listened to for as long as that
    takes, with a code. Google changes the code for two tokens: one which
    lets Paperman read the mail for an hour, and one which gets another of
    those. Only reading is asked for.

    Google wants to know which program is asking. This is the 'client',
    which comes in a file the user gets from Google's console.

    The client and the lasting token are kept in a file which only the user
    can read, as the tokens of paperman-servers are. The token for an hour
    is only held in memory */
class GoogleAuth : public QObject
   {
   Q_OBJECT

public:
   //! Google's addresses, which a test replaces with its own
   struct Urls
      {
      QUrl auth;      //!< the page to sign in on
      QUrl token;     //!< gives a token
      QUrl revoke;    //!< takes one back
      QUrl mail;      //!< the mail itself, for Gmail
      };

   //! called with why something failed, or an empty string if it did not
   typedef std::function<void (const QString &error)> Done;

   /**
      \param path  the file to keep things in; empty for defaultPath() */
   explicit GoogleAuth (const QString &path = QString (),
                        QObject *parent = nullptr);
   ~GoogleAuth () override;

   //! the file things are kept in, beside the servers' tokens
   static QString defaultPath ();

   static Urls urls ();

   //! use these addresses from now on, for testing; empty ones go back
   static void setUrls (const Urls &urls);

   //! opens the page to sign in on, for a test to do so itself
   void setOpener (std::function<bool (const QUrl &url)> opener)
      { _opener = std::move (opener); }

   /** take the client from the file which Google's console gives

      \param path  the file
      \returns why it is no use, or an empty string if it is kept */
   QString useClientFile (const QString &path);

   //! whether there is a client to sign in with
   bool hasClient () const { return !_client_id.isEmpty (); }

   //! whether someone has signed in, as far as is known here
   bool signedIn () const { return !_refresh.isEmpty (); }

   //! the address of the account, once setAccount() has given it
   QString account () const { return _account; }
   void setAccount (const QString &account);

   /** sign in: open the page in the browser and wait for the user

      \param done  called once they have, or with why not. If cancel() is
                   called first, it is not called */
   void signIn (Done done);

   //! whether the user is being waited for
   bool signingIn () const { return _server != nullptr; }

   //! give up waiting for the user
   void cancel ();

   /** forget who signed in, and tell Google that the token is no longer
       wanted. The client is kept */
   void signOut ();

   /** get a token to make a request with

      \param context  nothing is called once this has gone
      \param done     called with the token, or with why there is none */
   void token (QObject *context,
               std::function<void (const QString &token,
                                   const QString &error)> done);

   //! the token was refused, so get another the next time
   void dropToken () { _access.clear (); }

   //! how long to wait for the user to sign in
   static constexpr int sign_in_ms = 10 * 60 * 1000;

   //! the only thing asked for: to read the mail
   static const char *scope;

   /** the value for a form, or the query of an address, so that it
       arrives as it is

      \param items  each name, followed by its value */
   static QByteArray formData (const QStringList &items);

   /** set what every request to Google needs: how long to wait, and not
       to follow it elsewhere, as it holds a token */
   static void prepare (QNetworkRequest &req);

private:
   void load ();
   bool save () const;

   //! the browser has connected
   void connected ();

   //! the browser has asked for a page: see if it brings the code
   void answer (QTcpSocket *sock, const QByteArray &request);

   //! change the code for the tokens
   void exchange (const QString &code);

   //! stop listening
   void stopListening ();

   //! finish signing in
   void finish (const QString &error);

   /** ask for tokens

      \param form  what to send
      \param done  called with the reply, or with why there is none and
                   Google's word for that, if it gave one */
   void askToken (const QByteArray &form,
                  std::function<void (const QJsonObject &reply,
                                      const QString &error,
                                      const QString &word)> done);

   //! keep the token for an hour from a reply
   void takeAccess (const QJsonObject &reply);

   QNetworkAccessManager *_net;
   QString _path;
   QString _client_id, _client_secret;
   QString _refresh;       //!< the lasting token
   QString _account;
   QString _access;        //!< the token for an hour
   QDateTime _expires;     //!< when that ends
   std::function<bool (const QUrl &url)> _opener;

   // while signing in
   QTcpServer *_server = nullptr;
   QString _redirect;      //!< the address the browser is to come back to
   QString _state;         //!< shows that it is our page coming back
   QString _verifier;      //!< shows that it is us asking for the token
   int _attempt = 0;       //!< which time of asking this is
   Done _done;
   };
