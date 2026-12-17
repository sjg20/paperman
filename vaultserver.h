/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include "frontserver.h"
#include "tokenstore.h"
#include "userstore.h"
#include "vault.h"

class QTcpSocket;
class QTimer;
class SearchServer;

/** A server for one customer, whose papers are kept encrypted at rest.

    Everything is kept in one folder:

      users.json   the customer's users, each with the key to the papers
                   wrapped by their password, or an invite
      tokens.json  logins, each with the key wrapped by its token
      vault.json   the key wrapped by the recovery code
      cipher/      the papers, encrypted (see Vault)
      open/        where they are seen while unlocked: a folder for each
                   repository, and .paperman-server/ with the server's
                   indexes, caches and temporary files (see
                   SearchServer::setDataDir())

    The key is never stored except wrapped, so the folder at rest gives
    nothing away, to whoever runs the server or anyone else.

    While locked it answers logins and the status itself, and serves the
    desktop built for a browser if given one. Logging in, or any request
    with the token of a saved login, unwraps the key, unlocks the papers
    and starts a SearchServer over them, which is handed each request with
    a token from then on (see FrontServer). So a desktop or phone which
    has logged in once carries on as before after a restart, with no
    password asked for. Once nothing has been asked for a while (the event
    streams aside) the SearchServer is stopped and the papers locked
    again. An event stream which comes while they are locked is held open,
    quietly, without unlocking them, so that a desktop left open does not
    keep them unlocked; it is closed when they are unlocked, so that the
    client joins the server's own.

    A customer starts with an invite code, made by 'paperman-server
    useradd --vault', and chooses a password with it. The first to do so
    makes the key and is given the recovery code, which can reset any
    user's password. Others invited later join while someone is logged
    in, since the key is needed to wrap it for them.

    It listens only on the loopback address, as it is meant to sit behind
    a web server which gives it HTTPS. It needs Linux, for FUSE */
class VaultServer : public FrontServer
   {
   Q_OBJECT

public:
   //! what the SearchServer does with the papers
   struct Options
      {
      bool textIndex = false;          //!< see SearchServer::setTextIndex()
      int readWorkers = 0;             //!< see SearchServer::setReadPages()
      qint64 lockMs = 60 * 60000;      //!< quiet time before locking
      QString webDir;                  //!< see SearchServer::setWebDir()
      };

   /** Prepare a server for the customer whose things are in @p dir
      \param dir     the customer's folder
      \param port    the port to listen on, on the loopback address
      \param parent  the parent object */
   VaultServer (const QString &dir, quint16 port, QObject *parent = nullptr);
   ~VaultServer () override;

   //! set the options, before start()
   void setOptions (const Options &opts) { _opts = opts; }

   /** Check that the papers can be kept encrypted here, lock them if they
       were left unlocked, and start listening
      \param error  returns what went wrong
      \returns true if listening */
   bool start (QString &error);

   //! whether the papers are unlocked, with a server running over them
   bool isUnlocked () const { return _server; }

   //! stop the server and lock the papers, whether they are in use or not
   void lock ();

   //! the files in the customer's folder
   static QString usersPath (const QString &dir);
   static QString tokensPath (const QString &dir);
   static QString recoveryPath (const QString &dir);

   //! the repository made for a new customer
   static const char *firstRepo () { return "Papers"; }

protected:
   void dispatch (qintptr fd, const QByteArray &header) override;

private:
   //! answer a login with a name and password
   void login (qintptr fd);

   //! answer a first login with an invite code, which chooses a password
   void acceptInvite (qintptr fd);

   //! answer a login with the recovery code, which sets a new password
   void recover (qintptr fd);

   //! answer a change of password by someone logged in
   void changePassword (qintptr fd, const QByteArray &token);

   /** Unlock the papers with @p key and start a server over them, if
       that has not been done
      \param error  returns what went wrong
      \returns true if unlocked */
   bool unlockWith (const QByteArray &key, QString &error);

   /** Make a login for @p user, keeping the key with its token
      \returns what to reply: the token, user and expiry */
   QJsonObject newLogin (const QString &user, const QByteArray &key);

   //! the status, as /v1/status gives it
   QJsonObject status () const;

   //! hold an event stream open on @p fd while the papers are locked
   void park (qintptr fd);

   //! lock the papers if nothing has been asked of them for a while
   void checkIdle ();

   /** Whether @p token is a login which may be used now
      \param user  returns whose it is */
   bool tokenUser (const QByteArray &token, QString &user);

   QString _dir;
   Vault _vault;
   UserStore _users;
   TokenStore _tokens;
   quint16 _port;
   Options _opts;
   QByteArray _key;                   //!< while unlocked
   SearchServer *_server = nullptr;   //!< while unlocked
   QList<QTcpSocket *> _parked;       //!< event streams, while locked
   QTimer *_idle;
   };
