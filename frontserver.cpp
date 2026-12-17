/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#include <QJsonDocument>
#include <QTcpSocket>
#include <QTimer>

#include "frontserver.h"

#ifdef Q_OS_UNIX
#include <cerrno>
#include <sys/socket.h>
#include <unistd.h>
#endif

//! a request whose headers take longer than this to come in is dropped
static const qint64 kHeaderMs = 10000;

//! a request's headers, at most
static const int kHeaderBytes = 16384;

//! a request's body, at most, for those answered here
static const qint64 kBodyBytes = 65536;


FrontServer::FrontServer (QObject *parent)
   : QTcpServer (parent)
   {
   _poll = new QTimer (this);
   _poll->setInterval (20);
   connect (_poll, &QTimer::timeout, this, &FrontServer::poll);
   }


FrontServer::~FrontServer ()
   {
#ifdef Q_OS_UNIX
   for (int i = 0; i < _pending.size (); i++)
      ::close (_pending[i].fd);
#endif
   }


FrontServer::Request FrontServer::parse (const QByteArray &header)
   {
   const QList<QByteArray> lines = header.split ('\n');
   const QList<QByteArray> request = lines.value (0).trimmed ().split (' ');
   Request req;

   req.method = request.value (0);
   req.path = request.value (1);
   if (req.path.indexOf ('?') >= 0)
      req.path = req.path.left (req.path.indexOf ('?'));
   for (const QByteArray &line : lines)
      {
      int colon = line.indexOf (':');

      if (colon <= 0)
         continue;

      QByteArray name = line.left (colon).trimmed ().toLower ();
      QByteArray value = line.mid (colon + 1).trimmed ();

      if (name == "authorization" && value.toLower ().startsWith ("bearer "))
         req.token = value.mid (7).trimmed ();
      else if (name == "accept-encoding")
         req.gzip = value.toLower ().contains ("gzip");
      }
   return req;
   }


QByteArray FrontServer::error (const QString &message)
   {
   return QJsonDocument (QJsonObject {{"success", false},
                                      {"error", message}})
             .toJson (QJsonDocument::Compact);
   }


void FrontServer::incomingConnection (qintptr socketDescriptor)
   {
   Pending pend;

   pend.fd = socketDescriptor;
   pend.age.start ();
   _pending.append (pend);
   if (!_poll->isActive ())
      _poll->start ();
   }


void FrontServer::poll ()
   {
#ifdef Q_OS_UNIX
   static char buf[kHeaderBytes];

   for (int i = _pending.size () - 1; i >= 0; i--)
      {
      Pending pend = _pending[i];

      /* look at what has come, leaving it to be read by whoever serves
         the request */
      ssize_t len = ::recv (pend.fd, buf, sizeof (buf),
                            MSG_PEEK | MSG_DONTWAIT);
      bool waiting = len < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
      QByteArray data = len > 0 ? QByteArray (buf, len) : QByteArray ();
      int end = data.indexOf ("\r\n\r\n");

      if (end >= 0)
         {
         _pending.removeAt (i);
         dispatch (pend.fd, data.left (end));
         }
      else if (len == sizeof (buf))
         {
         _pending.removeAt (i);
         reply (pend.fd, 431, error ("Request header too large"));
         }
      else if ((!waiting && len <= 0) || pend.age.elapsed () > kHeaderMs)
         {
         // closed before the request, or too slow with it
         _pending.removeAt (i);
         ::close (pend.fd);
         }
      }
   if (_pending.isEmpty ())
      _poll->stop ();
#endif
   }


void FrontServer::readJson (qintptr fd,
                            std::function<void (QTcpSocket *,
                                                const QJsonObject &)> handle)
   {
   QTcpSocket *sock = new QTcpSocket (this);
   QByteArray *got = new QByteArray;
   QTimer *limit = new QTimer (sock);

   if (!sock->setSocketDescriptor (fd))
      {
      delete got;
      delete sock;
      return;
      }
   limit->setSingleShot (true);
   connect (limit, &QTimer::timeout, sock, &QTcpSocket::abort);
   connect (sock, &QTcpSocket::disconnected, sock, [sock, got] () {
      delete got;
      sock->deleteLater ();
   });

   auto read = [sock, got, handle] () {
      if (sock->property ("answered").toBool ())
         return;
      got->append (sock->readAll ());

      int end = got->indexOf ("\r\n\r\n");

      if (end < 0)
         return;

      // wait for the body
      qint64 want = 0;

      for (const QByteArray &line : got->left (end).split ('\n'))
         if (line.toLower ().startsWith ("content-length:"))
            want = line.mid (15).trimmed ().toLongLong ();
      if (want < 0 || want > kBodyBytes)
         {
         sock->setProperty ("answered", true);
         reply (sock, 413, error ("Request too large"));
         return;
         }
      if (got->size () < end + 4 + want)
         return;

      sock->setProperty ("answered", true);
      handle (sock, QJsonDocument::fromJson (got->mid (end + 4, want))
                       .object ());
   };

   connect (sock, &QTcpSocket::readyRead, this, read);
   limit->start (kHeaderMs);
   read ();
   }


void FrontServer::reply (qintptr fd, int code, const QByteArray &body)
   {
   QTcpSocket *sock = take (fd);

   if (sock)
      reply (sock, code, body);
   }


void FrontServer::send (qintptr fd, const QByteArray &response)
   {
   QTcpSocket *sock = take (fd);

   if (sock)
      {
      sock->write (response);
      sock->disconnectFromHost ();
      }
   }


QTcpSocket *FrontServer::take (qintptr fd)
   {
   QTcpSocket *sock = new QTcpSocket (this);

   if (!sock->setSocketDescriptor (fd))
      {
      delete sock;
      return nullptr;
      }

   /* read what has come of the request, so that closing the connection
      does not reset it before the reply is read */
   sock->readAll ();
   connect (sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
   return sock;
   }


void FrontServer::reply (QTcpSocket *sock, int code, const QByteArray &body)
   {
   const char *reason = code == 200 ? "OK"
                      : code == 400 ? "Bad Request"
                      : code == 401 ? "Unauthorized"
                      : code == 403 ? "Forbidden"
                      : code == 404 ? "Not Found"
                      : code == 409 ? "Conflict"
                      : code == 413 ? "Payload Too Large"
                      : code == 431 ? "Request Header Fields Too Large"
                      : code == 500 ? "Internal Server Error"
                      : code == 503 ? "Service Unavailable" : "Error";
   QByteArray out = QString ("HTTP/1.1 %1 %2\r\n"
                             "Content-Type: application/json\r\n"
                             "Content-Length: %3\r\n"
                             "Connection: close\r\n\r\n")
                       .arg (code).arg (reason).arg (body.size ()).toLatin1 ();

   sock->write (out + body);
   sock->disconnectFromHost ();
   }
