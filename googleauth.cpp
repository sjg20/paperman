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

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

#include "config.h"
#include "googleauth.h"

const char *GoogleAuth::scope =
   "https://www.googleapis.com/auth/gmail.readonly";

// how long before its end a token is taken to be of no more use
static constexpr int early_secs = 60;

// the most the browser sends before it is taken for something else
static constexpr int max_request = 16 * 1024;

// the addresses set by a test, if any
static GoogleAuth::Urls test_urls;


GoogleAuth::Urls GoogleAuth::urls ()
   {
   if (!test_urls.token.isEmpty ())
      return test_urls;
   return {QUrl ("https://accounts.google.com/o/oauth2/v2/auth"),
           QUrl ("https://oauth2.googleapis.com/token"),
           QUrl ("https://oauth2.googleapis.com/revoke"),
           QUrl ("https://gmail.googleapis.com/gmail/v1/users/me/")};
   }


void GoogleAuth::setUrls (const Urls &urls)
   {
   test_urls = urls;
   }


QString GoogleAuth::defaultPath ()
   {
   return QStandardPaths::writableLocation (
               QStandardPaths::GenericConfigLocation)
          + "/paperman/gmail.json";
   }


GoogleAuth::GoogleAuth (const QString &path, QObject *parent)
   : QObject (parent),
     _net (new QNetworkAccessManager (this)),
     _path (path.isEmpty () ? defaultPath () : path),
     _opener ([] (const QUrl &url) { return QDesktopServices::openUrl (url); })
   {
   load ();
   }


GoogleAuth::~GoogleAuth ()
   {
   }


void GoogleAuth::load ()
   {
   QFile file (_path);

   if (!file.open (QIODevice::ReadOnly))
      return;

   QJsonObject obj = QJsonDocument::fromJson (file.readAll ()).object ();

   _client_id = obj.value ("client_id").toString ();
   _client_secret = obj.value ("client_secret").toString ();
   _refresh = obj.value ("refresh_token").toString ();
   _account = obj.value ("account").toString ();
   }


bool GoogleAuth::save () const
   {
   QJsonObject obj {{"client_id", _client_id},
                    {"client_secret", _client_secret}};

   if (!_refresh.isEmpty ())
      obj ["refresh_token"] = _refresh;
   if (!_account.isEmpty ())
      obj ["account"] = _account;
   QDir ().mkpath (QFileInfo (_path).path ());

   QSaveFile file (_path);

   // for the user's eyes only, from before there is anything in it
   return file.open (QIODevice::WriteOnly)
          && file.setPermissions (QFile::ReadOwner | QFile::WriteOwner)
          && file.write (QJsonDocument (obj).toJson ()) > 0
          && file.commit ();
   }


QString GoogleAuth::useClientFile (const QString &path)
   {
   QFile file (path);

   if (!file.open (QIODevice::ReadOnly))
      return tr ("Cannot read %1").arg (path);

   // it is a few hundred bytes; do not read whatever else is chosen
   QJsonObject obj = QJsonDocument::fromJson (file.read (max_request))
                        .object ();

   if (obj.contains ("web"))
      return tr ("That is for a website. In Google's console, make a client "
                 "of the type 'Desktop app' instead.");

   QJsonObject client = obj.value ("installed").toObject ();
   QString id = client.value ("client_id").toString ();

   if (id.isEmpty ())
      return tr ("That is not the file which Google's console gives for a "
                 "client.");

   // a token works only with the client it was given to
   if (id != _client_id)
      {
      _refresh.clear ();
      _account.clear ();
      _access.clear ();
      }
   _client_id = id;
   _client_secret = client.value ("client_secret").toString ();
   if (!save ())
      return tr ("Cannot write %1").arg (_path);
   return QString ();
   }


void GoogleAuth::setAccount (const QString &account)
   {
   if (account == _account)
      return;
   _account = account;
   save ();
   }


QByteArray GoogleAuth::formData (const QStringList &items)
   {
   QByteArray data;

   for (int i = 0; i + 1 < items.size (); i += 2)
      {
      if (!data.isEmpty ())
         data += '&';
      data += QUrl::toPercentEncoding (items [i]) + '='
         + QUrl::toPercentEncoding (items [i + 1]);
      }
   return data;
   }


void GoogleAuth::prepare (QNetworkRequest &req)
   {
   req.setHeader (QNetworkRequest::UserAgentHeader,
                  QString ("Paperman/%1").arg (CONFIG_version_str));
   req.setAttribute (QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::ManualRedirectPolicy);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
   req.setTransferTimeout (60000);
#endif
   }


//! text which nobody can guess, which is safe in an address
static QString randomText ()
   {
   QByteArray bytes (48, 0);

   for (char &ch : bytes)
      ch = char (QRandomGenerator::system ()->bounded (256));
   return QString::fromLatin1 (bytes.toBase64 (
            QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
   }


void GoogleAuth::signIn (Done done)
   {
   cancel ();
   if (!hasClient ())
      {
      done (tr ("There is no client to sign in with"));
      return;
      }

   // only this computer can reach it, on whichever port is free
   _server = new QTcpServer (this);
   if (!_server->listen (QHostAddress::LocalHost))
      {
      QString why = _server->errorString ();

      stopListening ();
      done (tr ("Cannot wait for the browser: %1").arg (why));
      return;
      }
   connect (_server, &QTcpServer::newConnection, this,
            &GoogleAuth::connected);
   _done = std::move (done);
   _redirect = QString ("http://127.0.0.1:%1").arg (_server->serverPort ());
   _state = randomText ();
   _verifier = randomText ();

   int attempt = ++_attempt;

   QTimer::singleShot (sign_in_ms, this, [this, attempt] () {
      if (signingIn () && attempt == _attempt)
         finish (tr ("Nobody signed in"));
   });

   QByteArray challenge = QCryptographicHash::hash (_verifier.toLatin1 (),
                                                    QCryptographicHash::Sha256)
         .toBase64 (QByteArray::Base64UrlEncoding
                    | QByteArray::OmitTrailingEquals);

   // 'consent' has Google give a lasting token every time, not just once
   QUrl url = urls ().auth;

   url.setQuery (QString::fromLatin1 (formData ({
         "client_id", _client_id,
         "redirect_uri", _redirect,
         "response_type", "code",
         "scope", scope,
         "code_challenge", QString::fromLatin1 (challenge),
         "code_challenge_method", "S256",
         "state", _state,
         "access_type", "offline",
         "prompt", "select_account consent"})), QUrl::StrictMode);
   if (!_opener (url))
      finish (tr ("Cannot open the web browser"));
   }


void GoogleAuth::stopListening ()
   {
   if (!_server)
      return;
   _server->close ();
   _server->deleteLater ();
   _server = nullptr;
   }


void GoogleAuth::cancel ()
   {
   stopListening ();
   _attempt++;
   _done = nullptr;
   _state.clear ();
   _verifier.clear ();
   }


void GoogleAuth::finish (const QString &error)
   {
   Done done = std::move (_done);

   cancel ();
   if (done)
      done (error);
   }


void GoogleAuth::connected ()
   {
   while (QTcpSocket *sock = _server ? _server->nextPendingConnection ()
                                     : nullptr)
      {
      // it outlives the server, so that the page gets to the browser
      sock->setParent (this);
      connect (sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);

      auto got = std::make_shared<QByteArray> ();

      auto read = [this, sock, got] () {
         if (got->contains ("\r\n\r\n"))
            return;
         *got += sock->readAll ();
         if (got->contains ("\r\n\r\n"))
            answer (sock, *got);
         else if (got->size () > max_request)
            sock->abort ();
      };

      connect (sock, &QTcpSocket::readyRead, this, read);
      read ();
      }
   }


//! send the browser a page which says something
static void sendPage (QTcpSocket *sock, const char *status,
                      const QString &text)
   {
   QByteArray body = QString (
      "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
      "<title>Paperman</title></head>"
      "<body style=\"font-family: sans-serif; margin: 3em\"><p>%1</p>"
      "</body></html>").arg (text.toHtmlEscaped ()).toUtf8 ();

   sock->write (QByteArray ("HTTP/1.1 ") + status
                + "\r\nContent-Type: text/html; charset=utf-8"
                  "\r\nReferrer-Policy: no-referrer"
                  "\r\nCache-Control: no-store"
                  "\r\nConnection: close"
                  "\r\nContent-Length: " + QByteArray::number (body.size ())
                + "\r\n\r\n" + body);
   sock->disconnectFromHost ();
   }


void GoogleAuth::answer (QTcpSocket *sock, const QByteArray &request)
   {
   QList<QByteArray> words = request.left (request.indexOf ('\r')).split (' ');
   QUrl url = QUrl::fromEncoded (words.value (1));
   QUrlQuery query (url);
   auto item = [&query] (const char *name) {
      return query.queryItemValue (name, QUrl::FullyDecoded);
   };

   /* anything on this computer can come here, and a browser asks for an
      icon too, so go only by what has the word we gave to Google */
   if (!signingIn () || words.value (0) != "GET" || url.path () != "/"
       || _state.isEmpty () || item ("state") != _state)
      {
      sendPage (sock, "404 Not Found", tr ("There is nothing here."));
      return;
      }

   QString code = item ("code");

   if (code.isEmpty ())
      {
      sendPage (sock, "200 OK", tr ("Paperman has not been allowed to read "
                                    "your mail. You can close this page."));

      QString why = item ("error");

      finish (why == "access_denied"
              ? tr ("Paperman was not allowed to read the mail")
              : tr ("Google says: %1").arg (why));
      return;
      }
   sendPage (sock, "200 OK",
             tr ("Thank you. You can close this page and go back to "
                 "Paperman."));

   // the code comes once
   _state.clear ();
   exchange (code);
   }


void GoogleAuth::exchange (const QString &code)
   {
   int attempt = _attempt;

   askToken (formData ({"grant_type", "authorization_code",
                        "code", code,
                        "client_id", _client_id,
                        "client_secret", _client_secret,
                        "redirect_uri", _redirect,
                        "code_verifier", _verifier}),
             [this, attempt] (const QJsonObject &reply, const QString &error,
                              const QString &) {
      // given up since?
      if (attempt != _attempt)
         return;
      if (!error.isEmpty ())
         {
         finish (error);
         return;
         }

      QString refresh = reply.value ("refresh_token").toString ();

      // the user can untick what was asked for, and still go on
      if (!reply.value ("scope").toString ().split (' ').contains (scope))
         {
         finish (tr ("Paperman was not allowed to read the mail. Sign in "
                     "again and tick that it may."));
         return;
         }
      if (refresh.isEmpty ())
         {
         finish (tr ("Google gave no token"));
         return;
         }
      _refresh = refresh;
      _account.clear ();
      takeAccess (reply);
      finish (save () ? QString ()
                      : tr ("Cannot write %1").arg (_path));
   });
   }


void GoogleAuth::takeAccess (const QJsonObject &reply)
   {
   _access = reply.value ("access_token").toString ();
   _expires = QDateTime::currentDateTimeUtc ().addSecs (
                  reply.value ("expires_in").toInt () - early_secs);
   }


void GoogleAuth::askToken (const QByteArray &form,
      std::function<void (const QJsonObject &reply, const QString &error,
                          const QString &word)> done)
   {
   QNetworkRequest req (urls ().token);

   prepare (req);
   req.setHeader (QNetworkRequest::ContentTypeHeader,
                  "application/x-www-form-urlencoded");

   QNetworkReply *reply = _net->post (req, form);

   connect (reply, &QNetworkReply::finished, this, [reply, done] () {
      QJsonObject obj = QJsonDocument::fromJson (reply->readAll ()).object ();
      QString word = obj.value ("error").toString ();

      reply->deleteLater ();
      if (reply->error () == QNetworkReply::NoError
          && !obj.value ("access_token").toString ().isEmpty ())
         {
         done (obj, QString (), QString ());
         return;
         }

      QString why = obj.value ("error_description").toString ();

      if (why.isEmpty ())
         why = word;
      if (why.isEmpty ())
         why = reply->errorString ();
      done (QJsonObject (), tr ("Google says: %1").arg (why), word);
   });
   }


void GoogleAuth::token (QObject *context,
      std::function<void (const QString &token, const QString &error)> done)
   {
   if (!_access.isEmpty () && QDateTime::currentDateTimeUtc () < _expires)
      {
      done (_access, QString ());
      return;
      }
   if (!signedIn ())
      {
      done (QString (), tr ("You need to sign in to Google"));
      return;
      }

   QPointer<QObject> there (context);
   QString refresh = _refresh;

   askToken (formData ({"grant_type", "refresh_token",
                        "refresh_token", refresh,
                        "client_id", _client_id,
                        "client_secret", _client_secret}),
             [this, there, refresh, done] (const QJsonObject &reply,
                                           const QString &error,
                                           const QString &word) {
      QString why = error;

      // someone may have signed out, or in again, meanwhile
      if (_refresh != refresh)
         why = tr ("You need to sign in to Google");
      else if (why.isEmpty ())
         takeAccess (reply);

      // taken back by the user, or too old: only signing in again helps
      else if (word == "invalid_grant")
         {
         _refresh.clear ();
         save ();
         why = tr ("Google wants you to sign in again");
         }
      if (there)
         done (why.isEmpty () ? _access : QString (), why);
   });
   }


void GoogleAuth::signOut ()
   {
   cancel ();
   if (signedIn ())
      {
      QNetworkRequest req (urls ().revoke);

      prepare (req);
      req.setHeader (QNetworkRequest::ContentTypeHeader,
                     "application/x-www-form-urlencoded");

      QNetworkReply *reply = _net->post (req, formData ({"token", _refresh}));

      connect (reply, &QNetworkReply::finished, reply,
               &QObject::deleteLater);
      }
   _refresh.clear ();
   _account.clear ();
   _access.clear ();
   save ();
   }
