/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QTcpServer>

#include <functional>

class QTcpSocket;
class QTimer;

/** A server which looks at each request before deciding who serves it:
    itself, or a SearchServer it hands the connection to.

    Each connection is looked at before it is handed on: the request's
    headers are peeked at, without being read, then dispatch() decides
    what to do with it. A SearchServer given the connection reads the
    request as if it had accepted the connection itself.

    It needs Unix, for peeking at a connection */
class FrontServer : public QTcpServer
   {
   Q_OBJECT

public:
   explicit FrontServer (QObject *parent = nullptr);
   ~FrontServer () override;

   //! what a request's headers say about where it goes
   struct Request
      {
      QByteArray method;
      QByteArray path;     //!< without the query
      QByteArray token;    //!< from "Authorization: Bearer", or empty
      bool gzip = false;   //!< "Accept-Encoding" takes gzip
      };

   //! pick out where a request goes, from its headers
   static Request parse (const QByteArray &header);

   //! a reply's body which says that something went wrong
   static QByteArray error (const QString &message);

protected:
   void incomingConnection (qintptr socketDescriptor) override;

   /** Act on a connection whose request headers have come in
      \param fd      the connection
      \param header  its request line and headers, still unread */
   virtual void dispatch (qintptr fd, const QByteArray &header) = 0;

   /** Read the request on @p fd, which carries a JSON object, then call
       @p handle with the connection and the object (empty if the body is
       not one), which must reply on the connection */
   void readJson (qintptr fd,
                  std::function<void (QTcpSocket *, const QJsonObject &)>
                  handle);

   //! answer on @p fd and close it, the connection not having been read
   void reply (qintptr fd, int code, const QByteArray &body);

   /** Send @p response, a whole HTTP response, on @p fd and close it, the
       connection not having been read */
   void send (qintptr fd, const QByteArray &response);

   //! answer on a socket and close it
   static void reply (QTcpSocket *sock, int code, const QByteArray &body);

private:
   //! a connection whose request has not yet come in full
   struct Pending
      {
      qintptr fd;
      QElapsedTimer age;
      };

   //! look at each pending connection, handing on those with a request
   void poll ();

   //! a socket on @p fd, ready for a reply, or nullptr if it is gone
   QTcpSocket *take (qintptr fd);

   QList<Pending> _pending;
   QTimer *_poll;
   };
