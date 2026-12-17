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
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>

#include "config.h"
#include "demoserver.h"
#include "searchserver.h"


DemoServer::DemoServer (const QString &templateDir,
                        const QString &sessionDir, const QString &password,
                        quint16 port, QObject *parent)
   : FrontServer (parent),
     _template (QDir (templateDir).absolutePath ()),
     _sessionDir (QDir (sessionDir).absolutePath ()),
     _password (password),
     _port (port)
   {
   _status = new SearchServer (QStringList {_template}, 0, this);
   _status->setTextIndex (true);

   _reap = new QTimer (this);
   _reap->setInterval (30000);
   connect (_reap, &QTimer::timeout, this, &DemoServer::reap);
   }


DemoServer::~DemoServer ()
   {
   const QStringList keys = _sessions.keys ();

   for (const QString &key : keys)
      endSession (key);
   }


bool DemoServer::start (QString &error)
   {
#ifndef Q_OS_UNIX
   error = "the demo server needs Unix";
   return false;
#else
   QFileInfo tmpl (_template);

   if (!tmpl.isDir ())
      {
      error = QString ("%1 is not a folder").arg (_template);
      return false;
      }
   if (_sessionDir == _template
       || _sessionDir.startsWith (_template + "/")
       || _template.startsWith (_sessionDir + "/"))
      {
      error = "the session folder and the papers must be apart";
      return false;
      }

   // anything left from before is no one's now
   QDir (_sessionDir).removeRecursively ();
   if (!QDir ().mkpath (_sessionDir))
      {
      error = QString ("cannot make %1").arg (_sessionDir);
      return false;
      }

   _status->prepare ();
   if (!listen (QHostAddress::LocalHost, _port))
      {
      error = errorString ();
      return false;
      }
   _reap->start ();
   return true;
#endif
   }


QString DemoServer::sessionDir (const QString &token) const
   {
   auto it = _sessions.constFind (_tokens.value (token));

   return it == _sessions.constEnd () ? QString () : it->dir;
   }


void DemoServer::dispatch (qintptr fd, const QByteArray &header)
   {
   Request req = parse (header);
   QByteArray method = req.method;
   QByteArray path = req.path;
   auto it = _sessions.find (_tokens.value (QString::fromLatin1 (req.token)));

   if (method == "POST" && path == "/v1/auth/login")
      login (fd);
   else if (it != _sessions.end ())
      it->server->takeConnection (fd);
   else if (path == "/v1/status")
      reply (fd, 200, QJsonDocument (_status->statusObject ())
                         .toJson (QJsonDocument::Compact));
   else if (path == "/" || path == "/status")
      reply (fd, 200, QString ("{\"status\":\"running\",\"version\":\"%1\"}")
                         .arg (CONFIG_version_str).toUtf8 ());
   else
      /* the same words as SearchServer's, which a client takes as a
         sign to log in */
      reply (fd, 401, "{\"success\":false,\"error\":\"Invalid or missing "
             "credentials. Log in to start a session, or to join one with "
             "its name and password\"}");
   }


void DemoServer::login (qintptr fd)
   {
   readJson (fd, [this] (QTcpSocket *sock, const QJsonObject &in) {
      QString user = in.value ("user").toString ();
      QString password = in.value ("password").toString ();
      QString token;

      if (user.isEmpty () || password.isEmpty ()
          || (!_password.isEmpty () && password != _password))
         {
         reply (sock, 401, error ("Invalid credentials"));
         return;
         }

      QString err = joinSession (user, password, token);

      if (!err.isEmpty ())
         {
         reply (sock, 503, error (err));
         return;
         }

      QJsonObject out;

      out["token"] = token;
      out["user"] = user;
      out["expiry"] = QDateTime::currentDateTime ().addDays (1)
                         .toString (Qt::ISODate);
      reply (sock, 200, QJsonDocument (out).toJson (QJsonDocument::Compact));
   });
   }


//! copy the folder @p from to @p to, which must not yet be there
static bool copyTree (const QString &from, const QString &to)
   {
   if (!QDir ().mkpath (to))
      return false;

   QDirIterator it (from, QDir::AllEntries | QDir::Hidden | QDir::System
                    | QDir::NoDotAndDotDot);

   while (it.hasNext ())
      {
      it.next ();

      QFileInfo info = it.fileInfo ();
      QString dest = to + "/" + info.fileName ();

      if (info.isSymLink ())
         continue;
      if (info.isDir () ? !copyTree (info.filePath (), dest)
                        : !QFile::copy (info.filePath (), dest))
         return false;
      }
   return true;
   }


//! a random string of @p bytes bytes, as hex
static QString randomHex (int bytes)
   {
   QByteArray raw (bytes, 0);

   for (char &ch : raw)
      ch = char (QRandomGenerator::system ()->bounded (256));
   return QString::fromLatin1 (raw.toHex ());
   }


//! the tokens a session keeps, as logging in again gives another
static const int kMaxTokens = 20;


QString DemoServer::joinSession (const QString &user,
                                 const QString &password, QString &token)
   {
   /* the name and password choose the session; keep neither, nor what a
      key is made from */
   QString key = QString::fromLatin1 (QCryptographicHash::hash (
                    (user + QChar (0) + password).toUtf8 (),
                    QCryptographicHash::Sha256).toHex ());
   auto it = _sessions.find (key);

   token = randomHex (32);
   if (it != _sessions.end ())
      {
      it->tokens.append (token);
      _tokens.insert (token, key);
      while (it->tokens.size () > kMaxTokens)
         _tokens.remove (it->tokens.takeFirst ());
      return QString ();
      }

   if (_sessions.size () >= _limits.sessions)
      reap ();
   if (_sessions.size () >= _limits.sessions)
      return "The demo is busy: please try again later";

   Session sess;

   sess.dir = _sessionDir + "/" + randomHex (8);
   sess.repo = sess.dir + "/" + QFileInfo (_template).fileName ();
   if (!copyTree (_template, sess.repo))
      {
      QDir (sess.dir).removeRecursively ();
      return "The demo cannot start a session";
      }

   sess.server = new SearchServer (QStringList {sess.repo}, 0, this);
   sess.server->setTextIndex (true);
   sess.server->setMaxRepoBytes (_limits.maxBytes);
   sess.server->prepare ();
   sess.age.start ();
   sess.tokens.append (token);

   _sessions.insert (key, sess);
   _tokens.insert (token, key);
   qInfo () << "DemoServer: started a session in" << sess.dir << "with"
            << _sessions.size () << "under way";
   return QString ();
   }


void DemoServer::endSession (const QString &key)
   {
   Session sess = _sessions.take (key);

   if (!sess.server)
      return;
   for (const QString &token : sess.tokens)
      _tokens.remove (token);

   // the server's connections are its children, so close with it
   delete sess.server;
   SearchServer::removeDataFiles (sess.repo);
   QDir (sess.dir).removeRecursively ();
   qInfo () << "DemoServer: ended the session in" << sess.dir << "with"
            << _sessions.size () << "under way";
   }


void DemoServer::reap ()
   {
   const QStringList keys = _sessions.keys ();

   for (const QString &key : keys)
      {
      Session &sess = _sessions[key];

      /* a client left open keeps asking to hear of changes, so a session
         is in use only while it is asked for other things */
      bool idle = sess.server->msSinceRequest () > _limits.idleMs;
      bool old = sess.age.elapsed () > _limits.lifetimeMs;

      /* uploads are refused beyond the limit, but copying stacks is not:
         a session which grows well past it is ended */
      bool big = SearchServer::folderBytes (sess.dir)
                 > _limits.maxBytes + _limits.maxBytes / 2;

      if (idle || old || big)
         endSession (key);
      }
   }

