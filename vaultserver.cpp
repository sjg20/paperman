/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTcpSocket>
#include <QTimer>

#include "config.h"
#include "keywrap.h"
#include "searchserver.h"
#include "vaultserver.h"

//! how long a login lasts, in days, as SearchServer's do
static const int kTokenDays = 30;

//! a password must be at least this long
static const int kMinPassword = 8;

//! what the key is wrapped for: a user's password, a token, the recovery
static QString userPurpose (const QString &user)
   {
   return "user " + user;
   }

static QString tokenPurpose (const QString &user)
   {
   return "token " + user;
   }

static const char kRecoveryPurpose[] = "recovery";


VaultServer::VaultServer (const QString &dir, quint16 port, QObject *parent)
   : FrontServer (parent),
     _dir (QDir (dir).absolutePath ()),
     _vault (_dir + "/cipher", _dir + "/open"),
     _users (usersPath (_dir)),
     _tokens (tokensPath (_dir)),
     _port (port)
   {
   _idle = new QTimer (this);
   _idle->setInterval (30000);
   connect (_idle, &QTimer::timeout, this, &VaultServer::checkIdle);
   }


VaultServer::~VaultServer ()
   {
   lock ();
   }


QString VaultServer::usersPath (const QString &dir)
   {
   return dir + "/users.json";
   }


QString VaultServer::tokensPath (const QString &dir)
   {
   return dir + "/tokens.json";
   }


QString VaultServer::recoveryPath (const QString &dir)
   {
   return dir + "/vault.json";
   }


bool VaultServer::start (QString &error)
   {
#ifndef Q_OS_LINUX
   error = "encrypted papers need Linux";
   return false;
#else
   if (!Vault::available (&error))
      return false;
   if (!QDir ().mkpath (_dir))
      {
      error = QString ("cannot make %1").arg (_dir);
      return false;
      }

   // left unlocked by a server which stopped without locking them
   if (_vault.isUnlocked () && !_vault.lock (error))
      return false;

   if (!listen (QHostAddress::LocalHost, _port))
      {
      error = errorString ();
      return false;
      }
   _idle->start ();
   return true;
#endif
   }


bool VaultServer::tokenUser (const QByteArray &token, QString &user)
   {
   QString stamp;

   _users.reloadIfChanged ();
   user = _tokens.lookup (QString::fromLatin1 (token), &stamp);

   /* a password changed or reset, or a user deleted, since the token was
      made ends it, as SearchServer does */
   if (!user.isEmpty () && stamp != _users.stamp (user))
      {
      _tokens.revoke (QString::fromLatin1 (token));
      user.clear ();
      }
   return !user.isEmpty ();
   }


void VaultServer::dispatch (qintptr fd, const QByteArray &header)
   {
   Request req = parse (header);
   QString user;

   if (req.method == "POST" && req.path == "/v1/auth/login")
      login (fd);
   else if (req.method == "POST" && req.path == "/v1/auth/invite")
      acceptInvite (fd);
   else if (req.method == "POST" && req.path == "/v1/auth/recover")
      recover (fd);
   else if (req.method == "POST" && req.path == "/v1/auth/password")
      changePassword (fd, req.token);
   else if (req.path == "/v1/status")
      reply (fd, 200, QJsonDocument (status ())
                         .toJson (QJsonDocument::Compact));
   else if (!_opts.webDir.isEmpty () && req.method == "GET"
            && (req.path == "/app" || req.path.startsWith ("/app/")))
      /* the desktop built for a browser holds nothing of the papers, and
         must load before anyone can log in, so it is served while locked */
      send (fd, SearchServer::webReply (_opts.webDir,
                                        QString::fromUtf8 (req.path),
                                        req.gzip));
   else if (req.path == "/" || req.path == "/status")
      reply (fd, 200, QString ("{\"status\":\"running\",\"version\":\"%1\"}")
                         .arg (CONFIG_version_str).toUtf8 ());
   else if (!req.token.isEmpty () && tokenUser (req.token, user))
      {
      if (!_server)
         {
         /* a desktop left open keeps asking to hear of changes, which is
            no reason to unlock the papers */
         if (req.path.endsWith ("/events"))
            {
            park (fd);
            return;
            }

         QByteArray key = KeyWrap::unwrap (_tokens.wrapped (
                                              QString::fromLatin1 (req.token)),
                                           req.token, tokenPurpose (user));
         QString err;

         if (key.isEmpty ())
            {
            reply (fd, 401, error ("Please log in again"));
            return;
            }
         if (!unlockWith (key, err))
            {
            qWarning () << "VaultServer: cannot unlock:" << err;
            reply (fd, 503, error ("The papers cannot be opened just now"));
            return;
            }
         }
      _server->takeConnection (fd);
      }
   else
      /* the same words as SearchServer's, which a client takes as a sign
         to log in */
      reply (fd, 401, error ("Invalid or missing credentials"));
   }


QJsonObject VaultServer::status () const
   {
   QJsonObject obj;

   if (_server)
      obj = _server->statusObject ();
   else
      {
      obj["status"] = "running";
      obj["apiVersion"] = PAPERMAN_API_VERSION;
      obj["serverId"] = SearchServer::loadOrCreateServerId ();
      obj["version"] = CONFIG_version_str;
      obj["features"] = SearchServer::features (!_opts.webDir.isEmpty (),
                                                _opts.textIndex,
                                                _opts.readWorkers > 0);
      obj["thumbnails"] = SearchServer::kThumbnailVersion;
      }

   QJsonArray features = obj.value ("features").toArray ();

   features << "encrypted" << "invite" << "recover" << "password";
   obj["features"] = features;
   obj["locked"] = !_server;
   return obj;
   }


QJsonObject VaultServer::newLogin (const QString &user,
                                   const QByteArray &key)
   {
   QString token = _tokens.mint (user, kTokenDays, _users.stamp (user));
   QJsonObject out;

   _tokens.setWrapped (token, KeyWrap::wrapWithSecret (key, token.toLatin1 (),
                                                       tokenPurpose (user)));
   out["token"] = token;
   out["user"] = user;
   out["expiry"] = QDateTime::currentDateTime ().addDays (kTokenDays)
                      .toString (Qt::ISODate);
   return out;
   }


static QByteArray json (const QJsonObject &obj)
   {
   return QJsonDocument (obj).toJson (QJsonDocument::Compact);
   }


void VaultServer::login (qintptr fd)
   {
   readJson (fd, [this] (QTcpSocket *sock, const QJsonObject &in) {
      QString user = in.value ("user").toString ();
      QString password = in.value ("password").toString ();
      QByteArray key;
      QString err;

      _users.reloadIfChanged ();
      if (user.isEmpty () || password.isEmpty ()
          || !_users.verify (user, password))
         {
         reply (sock, 401, error ("Invalid credentials"));
         return;
         }

      const UserStore::User *u = _users.lookup (user);

      if (!u->key.isEmpty ())
         key = KeyWrap::unwrap (u->key, password.toUtf8 (),
                                userPurpose (user));
      else if (!_key.isEmpty ())
         {
         // a user with no key yet gets one while the papers are open
         key = _key;
         if (!_users.setPassword (user, password,
                                  KeyWrap::wrapWithPassword (
                                     key, password, userPurpose (user))))
            key.clear ();
         }
      else
         {
         reply (sock, 409, error (
                   "Ask someone who already uses these papers to log in, "
                   "then try again"));
         return;
         }

      if (key.isEmpty ())
         {
         reply (sock, 500, error ("Your key cannot be opened"));
         return;
         }
      if (!unlockWith (key, err))
         {
         qWarning () << "VaultServer: cannot unlock:" << err;
         reply (sock, 503, error ("The papers cannot be opened just now"));
         return;
         }
      reply (sock, 200, json (newLogin (user, key)));
   });
   }


/* Check a new password, returning what is wrong with it */
static QString checkPassword (const QString &password)
   {
   if (password.size () < kMinPassword)
      return QString ("A password needs at least %1 characters")
                .arg (kMinPassword);
   return QString ();
   }


void VaultServer::acceptInvite (qintptr fd)
   {
   readJson (fd, [this] (QTcpSocket *sock, const QJsonObject &in) {
      QString user = in.value ("user").toString ();
      QString code = in.value ("invite").toString ();
      QString password = in.value ("password").toString ();
      QString recovery, err = checkPassword (password);
      QByteArray key;

      _users.reloadIfChanged ();
      if (!_users.verifyInvite (user, code))
         {
         reply (sock, 401, error ("That name and invite code do not match"));
         return;
         }
      if (!err.isEmpty ())
         {
         reply (sock, 400, error (err));
         return;
         }

      if (!_vault.exists ())
         {
         // the first to come makes the key, and the recovery code
         QByteArray secret;

         key = KeyWrap::randomKey ();
         recovery = KeyWrap::makeRecoveryCode (secret);

         QSaveFile file (recoveryPath (_dir));
         QJsonObject rec {{"recovery", KeyWrap::wrapWithSecret (
                                          key, secret, kRecoveryPurpose)},
                          {"created", QDateTime::currentDateTimeUtc ()
                                         .toString (Qt::ISODate)}};

         if (key.isEmpty () || recovery.isEmpty ()
             || !file.open (QIODevice::WriteOnly))
            {
            reply (sock, 500, error ("The key cannot be made"));
            return;
            }
         file.setPermissions (QFile::ReadOwner | QFile::WriteOwner);
         file.write (QJsonDocument (rec).toJson ());
         if (!file.commit () || !_vault.create (key, err))
            {
            qWarning () << "VaultServer: cannot make the papers:" << err;
            QFile::remove (recoveryPath (_dir));
            reply (sock, 500, error ("The papers cannot be made"));
            return;
            }
         }
      else if (!_key.isEmpty ())
         key = _key;
      else
         {
         reply (sock, 409, error (
                   "Ask someone who already uses these papers to log in, "
                   "then try again"));
         return;
         }

      if (!_users.setPassword (user, password, KeyWrap::wrapWithPassword (
                                  key, password, userPurpose (user))))
         {
         reply (sock, 500, error ("The password cannot be kept"));
         return;
         }
      if (!unlockWith (key, err))
         {
         qWarning () << "VaultServer: cannot unlock:" << err;
         reply (sock, 503, error ("The papers cannot be opened just now"));
         return;
         }

      QJsonObject out = newLogin (user, key);

      if (!recovery.isEmpty ())
         out["recoveryCode"] = recovery;
      reply (sock, 200, json (out));
   });
   }


void VaultServer::recover (qintptr fd)
   {
   readJson (fd, [this] (QTcpSocket *sock, const QJsonObject &in) {
      QString user = in.value ("user").toString ();
      QString code = in.value ("recoveryCode").toString ();
      QString password = in.value ("password").toString ();
      QString err = checkPassword (password);
      QByteArray secret, key;
      QFile file (recoveryPath (_dir));

      _users.reloadIfChanged ();
      if (_users.hasUser (user) && KeyWrap::readRecoveryCode (code, secret)
          && file.open (QIODevice::ReadOnly))
         key = KeyWrap::unwrap (QJsonDocument::fromJson (file.readAll ())
                                   .object ().value ("recovery").toString (),
                                secret, kRecoveryPurpose);
      if (key.isEmpty ())
         {
         reply (sock, 401, error ("That name and recovery code do not "
                                  "match"));
         return;
         }
      if (!err.isEmpty ())
         {
         reply (sock, 400, error (err));
         return;
         }

      /* the old password may be known to someone else, so the logins made
         with it end, and the keys kept with them go */
      if (!_users.setPassword (user, password, KeyWrap::wrapWithPassword (
                                  key, password, userPurpose (user))))
         {
         reply (sock, 500, error ("The password cannot be kept"));
         return;
         }
      _tokens.revokeUser (user);
      if (!unlockWith (key, err))
         {
         qWarning () << "VaultServer: cannot unlock:" << err;
         reply (sock, 503, error ("The papers cannot be opened just now"));
         return;
         }
      reply (sock, 200, json (newLogin (user, key)));
   });
   }


void VaultServer::changePassword (qintptr fd, const QByteArray &token)
   {
   QString user;

   if (!tokenUser (token, user))
      {
      reply (fd, 401, error ("Invalid or missing credentials"));
      return;
      }
   readJson (fd, [this, user] (QTcpSocket *sock, const QJsonObject &in) {
      QString password = in.value ("password").toString ();
      QString newPassword = in.value ("newPassword").toString ();
      QString err = checkPassword (newPassword);
      QByteArray key;

      if (_users.verify (user, password))
         key = KeyWrap::unwrap (_users.lookup (user)->key,
                                password.toUtf8 (), userPurpose (user));
      if (key.isEmpty ())
         {
         reply (sock, 401, error ("That password is not right"));
         return;
         }
      if (!err.isEmpty ())
         {
         reply (sock, 400, error (err));
         return;
         }
      if (!_users.setPassword (user, newPassword, KeyWrap::wrapWithPassword (
                                  key, newPassword, userPurpose (user))))
         {
         reply (sock, 500, error ("The password cannot be kept"));
         return;
         }

      // every other login of theirs ends, with the key kept with it
      _tokens.revokeUser (user);
      reply (sock, 200, json (newLogin (user, key)));
   });
   }


bool VaultServer::unlockWith (const QByteArray &key, QString &error)
   {
   if (_server)
      return true;
   if (!_vault.unlock (key, error))
      return false;

   QString open = _vault.mountPoint ();
   QStringList repos;

   if (QDir (open).entryList (QDir::Dirs | QDir::NoDotAndDotDot).isEmpty ())
      QDir (open).mkdir (firstRepo ());
   for (const QString &name : QDir (open).entryList (
           QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
      repos << open + "/" + name;

   SearchServer::setDataDir (open + "/.paperman-server");
   _server = new SearchServer (repos, 0, this);
   _server->useAccounts (usersPath (_dir), tokensPath (_dir));
   _server->setTextIndex (_opts.textIndex);
   _server->setWebDir (_opts.webDir);
   if (_opts.readWorkers > 0)
      _server->setReadPages (_opts.readWorkers);
   _server->prepare ();
   _key = key;
   qInfo () << "VaultServer: unlocked the papers";

   // event streams held while locked join the server's own
   for (QTcpSocket *sock : std::as_const (_parked))
      sock->disconnectFromHost ();
   return true;
   }


void VaultServer::lock ()
   {
   QString err;

   if (_server)
      {
      // its connections are its children, so close with it
      delete _server;
      _server = nullptr;
      SearchServer::setDataDir (QString ());
      _key.fill (0);
      _key.clear ();
      qInfo () << "VaultServer: locked the papers";
      }

   // tried again by checkIdle() if something still has a file open
   if (!_vault.lock (err))
      qWarning () << "VaultServer: cannot lock:" << err;
   }


void VaultServer::checkIdle ()
   {
   if (_server && _server->msSinceRequest () > _opts.lockMs)
      lock ();
   else if (!_server && _vault.isUnlocked ())
      lock ();
   }


void VaultServer::park (qintptr fd)
   {
   QTcpSocket *sock = new QTcpSocket (this);

   if (!sock->setSocketDescriptor (fd))
      {
      delete sock;
      return;
      }
   sock->readAll ();
   connect (sock, &QTcpSocket::disconnected, this, [this, sock] () {
      _parked.removeOne (sock);
      sock->deleteLater ();
   });
   _parked << sock;

   // as SearchServer starts an event stream, with nothing to follow
   sock->write ("HTTP/1.1 200 OK\r\n"
                "Content-Type: text/event-stream\r\n"
                "Cache-Control: no-cache\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Connection: close\r\n"
                "\r\n"
                ": connected\n\n");
   }
