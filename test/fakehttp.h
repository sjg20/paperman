#ifndef FAKEHTTP_H
#define FAKEHTTP_H

#include <memory>

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPair>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

/** A small web server on this computer, to stand in for one elsewhere.
    Something derived from it answers the requests */
class FakeHttp : public QTcpServer
{
public:
   FakeHttp()
   {
      listen(QHostAddress::LocalHost);
      connect(this, &QTcpServer::newConnection, this, &FakeHttp::take);
   }

   //! its address, with no slash at the end
   QString address() const
   {
      return QString("http://127.0.0.1:%1").arg(serverPort());
   }

protected:
   typedef QPair<int, QByteArray> Reply;   //!< a status and the content

   //! headers of a request, by name in lower case
   typedef QHash<QByteArray, QByteArray> Headers;

   /** answer a request

      \param url      the path asked for, and the query
      \param body     what was sent with it
      \param headers  its headers */
   virtual Reply answer(const QUrl &url, const QByteArray &body,
                        const Headers &headers) = 0;

   static Reply json(const QJsonObject &obj)
   {
      return {200, QJsonDocument(obj).toJson()};
   }

private:
   void take()
   {
      QTcpSocket *sock = nextPendingConnection();
      auto got = std::make_shared<QByteArray>();

      connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
      connect(sock, &QTcpSocket::readyRead, sock, [this, sock, got]() {
         *got += sock->readAll();

         int end = got->indexOf("\r\n\r\n");

         if (end < 0)
            return;

         Headers headers;
         QList<QByteArray> lines = got->left(end).split('\n');

         for (int i = 1; i < lines.size(); i++) {
            int colon = lines[i].indexOf(':');

            headers[lines[i].left(colon).toLower()]
                  = lines[i].mid(colon + 1).trimmed();
         }
         if (got->size() < end + 4 + headers["content-length"].toInt())
            return;

         Reply reply = answer(
               QUrl::fromEncoded(lines[0].split(' ').value(1)),
               got->mid(end + 4), headers);

         got->clear();
         sock->write("HTTP/1.1 " + QByteArray::number(reply.first)
                     + " Reply\r\nContent-Type: application/json\r\n"
                       "Content-Length: "
                     + QByteArray::number(reply.second.size())
                     + "\r\nConnection: close\r\n\r\n" + reply.second);
         sock->disconnectFromHost();
      });
   }
};

#endif
