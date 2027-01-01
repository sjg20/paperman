#ifndef FAKEGOOGLE_H
#define FAKEGOOGLE_H

#include <functional>
#include <memory>

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include "../googleauth.h"

/** Google, as far as Paperman uses it: it gives tokens and answers
    questions about the mail it has been given */
class FakeGoogle : public QTcpServer
{
public:
   FakeGoogle()
   {
      listen(QHostAddress::LocalHost);
      connect(this, &QTcpServer::newConnection, this, &FakeGoogle::take);

      QString at = QString("http://127.0.0.1:%1").arg(serverPort());

      GoogleAuth::setUrls({QUrl(at + "/signin"), QUrl(at + "/token"),
                           QUrl(at + "/revoke"), QUrl(at + "/mail/")});
   }

   ~FakeGoogle() override { GoogleAuth::setUrls({}); }

   /** add a message with a file attached, newer than those before it

      \param size  what it says its size is, or -1 for what it is
      \returns its ID */
   QString addMessage(const QString &subject, const QString &name,
                      const QByteArray &data, qint64 size = -1,
                      const QString &from
                         = "\"City Power\" <bills@example.com>",
                      const QDateTime &when = QDateTime())
   {
      QString id = QString("m%1").arg(messages.size() + 1);
      QJsonObject body {{"attachmentId", "a-" + id},
                        {"size", size < 0 ? qint64(data.size()) : size}};
      QJsonObject text {{"partId", "0"}, {"filename", ""},
                        {"mimeType", "text/plain"}};
      QJsonObject file {{"partId", "1"}, {"filename", name},
                        {"mimeType", "application/octet-stream"},
                        {"body", body}};
      QJsonArray headers {
         QJsonObject {{"name", "From"},
                      {"value", from}},
         QJsonObject {{"name", "Subject"}, {"value", subject}}};

      bodies["a-" + id] = data;
      messages.prepend(QJsonObject {
         {"id", id},
         {"internalDate", QString::number(
               when.isValid() ? when.toMSecsSinceEpoch()
                              : 1790000000000LL + messages.size())},
         {"payload", QJsonObject {{"partId", ""}, {"filename", ""},
                                  {"mimeType", "multipart/mixed"},
                                  {"headers", headers},
                                  {"parts", QJsonArray {text, file}}}}});
      return id;
   }

   QString account = "someone@example.com";   //!< whose mail it is

   //! the values sent in the form of the last request for a token
   QUrlQuery form;

   QStringList asked;             //!< the path of each request
   QList<QJsonObject> messages;   //!< the mail, newest first
   QHash<QString, QByteArray> bodies;   //!< each attachment
   int perPage = 50;              //!< how many messages to list at a time
   QString search;                //!< what was last searched for
   int tokens = 0;                //!< how many tokens have been given
   QString gives = GoogleAuth::scope;   //!< what the user allows

   //! replies to give before any others, each a status and some JSON
   QList<QPair<int, QByteArray> > first;

   //! the same, for requests for a token
   QList<QPair<int, QByteArray> > firstToken;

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

         int length = 0;
         QByteArray bearer;
         QList<QByteArray> lines = got->left(end).split('\n');

         for (const QByteArray &line : lines) {
            QByteArray value = line.mid(line.indexOf(':') + 1).trimmed();

            if (line.toLower().startsWith("content-length:"))
               length = value.toInt();
            if (line.toLower().startsWith("authorization:"))
               bearer = value;
         }
         if (got->size() < end + 4 + length)
            return;

         QPair<int, QByteArray> reply = answer(
               QUrl::fromEncoded(lines[0].split(' ').value(1)),
               got->mid(end + 4), bearer);

         got->clear();
         sock->write("HTTP/1.1 " + QByteArray::number(reply.first)
                     + " Reply\r\nContent-Type: application/json\r\n"
                       "Content-Length: "
                     + QByteArray::number(reply.second.size())
                     + "\r\nConnection: close\r\n\r\n" + reply.second);
         sock->disconnectFromHost();
      });
   }

   static QPair<int, QByteArray> json(const QJsonObject &obj)
   {
      return {200, QJsonDocument(obj).toJson()};
   }

   QPair<int, QByteArray> answer(const QUrl &url, const QByteArray &body,
                                 const QByteArray &bearer)
   {
      QString path = url.path();
      QUrlQuery query(url);

      asked << path;
      if (path == "/token") {
         form = QUrlQuery(QString::fromLatin1(body));
         if (!firstToken.isEmpty())
            return firstToken.takeFirst();

         QJsonObject obj {{"access_token", QString("t%1").arg(++tokens)},
                          {"expires_in", 3600}, {"scope", gives}};

         if (form.queryItemValue("grant_type") == "authorization_code")
            obj["refresh_token"] = "lasting";
         return json(obj);
      }
      if (path == "/revoke") {
         form = QUrlQuery(QString::fromLatin1(body));
         return {200, "{}"};
      }

      // the rest needs the latest token
      if (bearer != QString("Bearer t%1").arg(tokens).toLatin1())
         return {401, "{\"error\": {\"message\": \"bad token\"}}"};
      if (!first.isEmpty())
         return first.takeFirst();
      if (path == "/mail/profile")
         return json({{"emailAddress", account}});
      if (path == "/mail/messages") {
         int start = query.queryItemValue("pageToken").toInt();
         QJsonArray list;
         QJsonObject obj;

         search = query.queryItemValue("q", QUrl::FullyDecoded);
         for (int i = start; i < messages.size() && i < start + perPage; i++)
            list << QJsonObject {{"id", messages[i].value("id")}};
         if (!list.isEmpty())
            obj["messages"] = list;
         if (start + perPage < messages.size())
            obj["nextPageToken"] = QString::number(start + perPage);
         return json(obj);
      }

      QString id = path.section('/', 3, 3);

      if (path.section('/', 4, 4) == "attachments")
         return json({{"data", QString::fromLatin1(
               bodies.value(path.section('/', 5)).toBase64(
                     QByteArray::Base64UrlEncoding))}});
      for (const QJsonObject &msg : messages)
         if (msg.value("id").toString() == id)
            return json(msg);
      return {404, "{\"error\": {\"message\": \"no such message\"}}"};
   }
};

#endif
