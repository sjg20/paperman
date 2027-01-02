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


#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QTimer>

#include "backgroundwork.h"
#include "claudeapi.h"
#include "config.h"
#include "secrets.h"

const char *ClaudeApiBackend::secret_name = "anthropic-api-key";
const char *ClaudeApiBackend::key_page =
   "https://platform.claude.com/keys/api-keys";

// the version of the API which this is written for
static const char *const api_version = "2026-10-21";

// the address set by a test, if any
static QUrl test_url;


/** One question on its way to Anthropic. It belongs to whatever is asking,
    so that it is given up if that goes */
class ApiQuestion : public QObject
   {
public:
   ApiQuestion (const QJsonObject &request, AssistantBackend::Done done,
                QObject *parent)
      : QObject (parent),
        _net (new QNetworkAccessManager (this)),
        _body (QJsonDocument (request).toJson (QJsonDocument::Compact)),
        _done (std::move (done))
      {
      _since.start ();

      // it is listed with the other work going on, where it can be stopped
      Backgroundjob *job = new Backgroundjob (QObject::tr ("Asking the "
                                                         "assistant"), this);

      job->setStoppable (true);
      connect (job, &Backgroundjob::stopAsked, this, [this] () {
         report (QJsonObject (), QObject::tr ("Stopped asking the "
                                              "assistant"));
      });
      QTimer::singleShot (ClaudeApiBackend::timeout_ms, this, [this] () {
         report (QJsonObject (), QObject::tr ("The assistant took too long"));
      });
      }

   void setKey (const QString &key) { _key = key; }

   //! send the question
   void send ()
      {
      QNetworkRequest req (test_url.isEmpty ()
                           ? QUrl ("https://api.anthropic.com/v1/messages")
                           : test_url);

      req.setHeader (QNetworkRequest::ContentTypeHeader, "application/json");
      req.setHeader (QNetworkRequest::UserAgentHeader,
                     QString ("Paperman/%1").arg (CONFIG_version_str));
      req.setRawHeader ("Authorization", "Bearer " + _key.toUtf8 ());
      req.setRawHeader ("anthropic-version", api_version);

      // the key is not to follow a reply which points elsewhere
      req.setAttribute (QNetworkRequest::RedirectPolicyAttribute,
                        QNetworkRequest::ManualRedirectPolicy);

      QNetworkReply *reply = _net->post (req, _body);

      _tries++;
      connect (reply, &QNetworkReply::finished, this, [this, reply] () {
         reply->deleteLater ();
         if (!_finished)
            take (reply);
      });
      }

   //! finish, with whichever comes first
   void report (const QJsonObject &answer, const QString &error)
      {
      if (_finished)
         return;
      _finished = true;
      deleteLater ();
      _done (answer, error);
      }

private:
   void take (QNetworkReply *reply)
      {
      int status = reply->attribute (
            QNetworkRequest::HttpStatusCodeAttribute).toInt ();

      if (!status)
         {
         report (QJsonObject (), QObject::tr ("Cannot reach Anthropic: %1")
                                    .arg (reply->errorString ()));
         return;
         }

      bool given;
      double secs = reply->rawHeader ("retry-after").toDouble (&given);

      if (!given)
         secs = 1 << (_tries - 1);

      // there is no point in waiting for longer than the user is to
      if (ClaudeApiBackend::isBusy (status)
          && _tries < ClaudeApiBackend::max_tries
          && reply->rawHeader ("x-should-retry") != "false"
          && secs * 1000 < ClaudeApiBackend::timeout_ms - _since.elapsed ())
         {
         QTimer::singleShot (int (qMax (0.0, secs) * 1000), this, [this] () {
            if (!_finished)
               send ();
         });
         return;
         }

      QJsonObject answer;
      QString error = ClaudeApiBackend::parse (status, reply->readAll (),
                                               answer);

      report (answer, error);
      }

   QNetworkAccessManager *_net;
   QByteArray _body;
   QString _key;
   AssistantBackend::Done _done;
   QElapsedTimer _since;   //!< when it was asked
   int _tries = 0;
   bool _finished = false;
   };


ClaudeApiBackend::ClaudeApiBackend (const QString &model, const QString &key)
   : _model (model), _key (key.trimmed ())
   {
   }


void ClaudeApiBackend::setUrl (const QUrl &url)
   {
   test_url = url;
   }


bool ClaudeApiBackend::hasKey ()
   {
   return QSettings ().value ("assistant/hasKey", false).toBool ();
   }


void ClaudeApiBackend::setKey (const QString &key, QObject *context,
                               std::function<void (const QString &error)> done)
   {
   QString value = key.trimmed ();

   Secrets::write (secret_name, value, context,
                   [value, done] (const QString &error) {
      /* note that there is one, so that it need not be asked for just to
         find out, since the user may have to unlock the password store */
      if (error.isEmpty ())
         QSettings ().setValue ("assistant/hasKey", !value.isEmpty ());
      done (error);
   });
   }


QJsonObject ClaudeApiBackend::request (const QString &model,
                                       const QString &system,
                                       const QString &prompt,
                                       const QJsonObject &schema)
   {
   QJsonObject format {{"type", "json_schema"}, {"schema", schema}};
   QJsonObject message {{"role", "user"}, {"content", prompt}};

   return QJsonObject {{"model", model},
                       {"max_tokens", max_tokens},
                       {"system", system},
                       {"messages", QJsonArray {message}},
                       {"output_config", QJsonObject {{"format", format}}}};
   }


bool ClaudeApiBackend::isBusy (int status)
   {
   return status == 429 || status >= 500;
   }


QString ClaudeApiBackend::parse (int status, const QByteArray &body,
                                 QJsonObject &answer)
   {
   QJsonParseError err;
   QJsonObject reply = QJsonDocument::fromJson (body, &err).object ();
   QString said = reply.value ("error").toObject ().value ("message")
                     .toString ();

   answer = QJsonObject ();
   if (status == 401)
      return QObject::tr ("Anthropic does not accept this API key: it may "
                          "have been mistyped, or have expired");
   if (isBusy (status))
      return said.isEmpty ()
         ? QObject::tr ("Anthropic is busy: try again in a while")
         : QObject::tr ("Anthropic is busy: try again in a while (%1)")
              .arg (said);
   if (status != 200)
      return QObject::tr ("The assistant could not answer: %1")
            .arg (said.isEmpty () ? QObject::tr ("error %1").arg (status)
                                  : said);
   if (err.error != QJsonParseError::NoError)
      return QObject::tr ("The assistant gave an answer which cannot be "
                          "read: %1").arg (err.errorString ());

   // either of these can leave part of an answer, which is not to be used
   QString stop = reply.value ("stop_reason").toString ();

   if (stop == "refusal")
      return QObject::tr ("The assistant declined to answer");
   if (stop == "max_tokens" || stop == "model_context_window_exceeded")
      return QObject::tr ("The answer was too long: ask for less at once");

   // what it thought comes before what it says
   QString text;

   for (const QJsonValue &val : reply.value ("content").toArray ())
      if (val.toObject ().value ("type").toString () == "text")
         text += val.toObject ().value ("text").toString ();

   QJsonDocument doc = QJsonDocument::fromJson (text.toUtf8 (), &err);

   if (!doc.isObject ())
      return QObject::tr ("The assistant gave no answer");
   answer = doc.object ();
   return QString ();
   }


void ClaudeApiBackend::ask (const QString &system, const QString &prompt,
                            const QJsonObject &schema, QObject *context,
                            Done done)
   {
   if (_key.isEmpty () && !hasKey ())
      {
      // as with any other answer, this is not to come before ask() is done
      QTimer::singleShot (0, context, [done] () {
         done (QJsonObject (),
               QObject::tr ("There is no API key for Claude: add one in the "
                            "options, under Assistant"));
      });
      return;
      }

   auto *question = new ApiQuestion (request (_model, system, prompt, schema),
                                     done, context);

   if (!_key.isEmpty ())
      {
      question->setKey (_key);
      question->send ();
      return;
      }
   Secrets::read (secret_name, question,
                  [question] (const QString &key, const QString &error) {
      if (key.isEmpty ())
         {
         // it was there, so has been taken away by something else
         question->report (QJsonObject (), error.isEmpty ()
            ? QObject::tr ("The API key for Claude is not in the password "
                           "store any more: add it again in the options")
            : error);
         return;
         }
      question->setKey (key);
      question->send ();
   });
   }
