#ifndef FAKECLAUDE_H
#define FAKECLAUDE_H

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include "../claudeapi.h"
#include "fakehttp.h"

/** Anthropic's service, as far as Paperman uses it: it answers each
    question with what it is told to */
class FakeClaude : public FakeHttp
{
public:
   FakeClaude() { ClaudeApiBackend::setUrl(QUrl(address() + "/v1/messages")); }
   ~FakeClaude() override { ClaudeApiBackend::setUrl(QUrl()); }

   //! a reply with some text, after what the model thought
   static QByteArray reply(const QByteArray &text,
                           const QString &stop = "end_turn")
   {
      QJsonArray content {
         QJsonObject {{"type", "thinking"}, {"thinking", "{}"}},
         QJsonObject {{"type", "text"}, {"text", QString::fromUtf8(text)}}};

      return QJsonDocument(QJsonObject {
         {"type", "message"}, {"role", "assistant"}, {"content", content},
         {"stop_reason", stop}}).toJson();
   }

   //! a reply which says what is wrong
   static QByteArray problem(const QString &message)
   {
      return QJsonDocument(QJsonObject {
         {"type", "error"},
         {"error", QJsonObject {{"type", "some_error"},
                                {"message", message}}}}).toJson();
   }

   QByteArray says = "{\"name\": \"A bill\"}";   //!< what it answers
   QString key = "right";        //!< the key which it accepts
   QList<Reply> first;           //!< replies to give before any others

   int asked = 0;                //!< how many questions there have been
   QJsonObject question;         //!< the last one
   Headers headers;              //!< and its headers

protected:
   Reply answer(const QUrl &, const QByteArray &body,
                const Headers &with) override
   {
      asked++;
      question = QJsonDocument::fromJson(body).object();
      headers = with;
      if (!first.isEmpty())
         return first.takeFirst();
      if (with["authorization"] != "Bearer " + key.toUtf8())
         return {401, problem("invalid x-api-key")};
      return {200, reply(says)};
   }
};

#endif
