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

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#include "gmail.h"
#include "googleauth.h"

// how many messages to ask about at once
static constexpr int at_once = 5;

// how many times to ask again when Google is too busy to answer
static constexpr int max_tries = 4;

// the longest name to give a file, without its extension
static constexpr int max_name = 120;

/* Words which the mail has if what is attached is likely to be a paper to
   keep. Gmail looks for them in the subject, in what the message says and
   in the names of the files */
static const char *bill_words =
   "{invoice bill statement receipt \"amount due\" \"payment due\" "
   "remittance \"tax return\" renewal}";


struct Gmail::Batch
   {
   QStringList messages;            //!< their IDs, newest first
   QList<QList<Paper> > papers;     //!< what each has
   int next = 0;                    //!< the next to ask about
   int left = 0;                    //!< how many have not been answered
   };


struct Gmail::Fetching
   {
   QList<Paper> papers;
   QString dir;
   std::function<void (int count)> step;
   std::function<void (const QList<Fetched> &fetched)> done;
   QList<Fetched> fetched;
   };


Gmail::Gmail (GoogleAuth *auth, QObject *parent)
   : QObject (parent),
     _auth (auth),
     _net (new QNetworkAccessManager (this))
   {
   }


QString Gmail::query (const Look &look)
   {
   QStringList parts;

   /* the files which can be stacks; not those the user sent or is writing.
      A message which talks of an invoice may have photos of the work with
      it, but the invoice is hardly ever one of them */
   parts << "has:attachment"
         << (look.kind == k_bills
                ? "filename:pdf"
                : "{filename:pdf filename:jpg filename:jpeg}")
         << "-in:sent" << "-in:drafts";
   if (look.kind == k_bills)
      parts << bill_words;
   if (look.months > 0)
      parts << QString ("newer_than:%1m").arg (look.months);

   // kept together, so that an OR among them is only between them
   QString words = look.words.simplified ();

   if (!words.isEmpty ())
      parts << "(" + words + ")";
   return parts.join (' ');
   }


QString Gmail::safeName (const QString &name, const QString &type)
   {
   static const QRegularExpression bad ("[\\\\/:*?\"<>|]");
   static const QRegularExpression extension ("\\.(pdf|jpe?g)$",
         QRegularExpression::CaseInsensitiveOption);
   static const QRegularExpression device ("^(con|prn|aux|nul|com\\d|lpt\\d)"
         "(\\.|$)", QRegularExpression::CaseInsensitiveOption);
   QString clean;

   /* nothing which cannot be seen, which includes the marks that have a
      name read backwards to hide what it ends with */
   for (const QChar &ch : name)
      if (ch.isSpace ())
         clean += ' ';
      else if (ch.category () != QChar::Other_Control
               && ch.category () != QChar::Other_Format)
         clean += ch;
   clean.replace (bad, "_");
   clean = clean.simplified ();

   // the name says what the file is, and if not, the message may
   QString ext = extension.match (clean).captured (1).toLower ();

   if (!ext.isEmpty ())
      clean.chop (ext.size () + 1);
   else if (type.compare ("application/pdf", Qt::CaseInsensitive) == 0)
      ext = "pdf";
   else if (type.compare ("image/jpeg", Qt::CaseInsensitive) == 0)
      ext = "jpg";
   else
      return QString ();

   while (clean.startsWith ('.') || clean.startsWith (' '))
      clean.remove (0, 1);

   // do not leave half of a character which takes two
   clean.truncate (max_name);
   if (!clean.isEmpty () && clean.at (clean.size () - 1).isHighSurrogate ())
      clean.chop (1);
   while (clean.endsWith ('.') || clean.endsWith (' '))
      clean.chop (1);
   if (clean.isEmpty ())
      clean = "paper";
   if (device.match (clean).hasMatch ())
      clean.prepend ('_');
   return clean + "." + ext;
   }


bool Gmail::looksRight (const QString &name, const QByteArray &data)
   {
   // a PDF can have something before it starts, though not much
   if (name.endsWith (".pdf"))
      return data.left (1024).contains ("%PDF-");
   return data.startsWith ("\xff\xd8\xff");
   }


//! what a message says in one of its headers
static QString header (const QJsonObject &payload, const char *name)
   {
   for (const QJsonValue &val : payload.value ("headers").toArray ())
      {
      QJsonObject head = val.toObject ();

      if (!head.value ("name").toString ().compare (QLatin1String (name),
                                                    Qt::CaseInsensitive))
         return head.value ("value").toString ().simplified ();
      }
   return QString ();
   }


QList<Gmail::Paper> Gmail::papersIn (const QJsonObject &msg, e_kind kind)
   {
   QList<Paper> papers;
   QJsonObject payload = msg.value ("payload").toObject ();
   Paper about;

   about.message = msg.value ("id").toString ();
   about.from = header (payload, "From");
   about.subject = header (payload, "Subject");

   // Google sends big numbers as text
   about.date = QDateTime::fromMSecsSinceEpoch (
                  msg.value ("internalDate").toString ().toLongLong ());

   // a message is made of parts, some of which have parts of their own
   QList<QJsonObject> parts {payload};

   while (!parts.isEmpty ())
      {
      QJsonObject part = parts.takeFirst ();
      QJsonObject body = part.value ("body").toObject ();
      QJsonArray inner = part.value ("parts").toArray ();
      Paper paper = about;

      for (int i = inner.size () - 1; i >= 0; i--)
         parts.prepend (inner.at (i).toObject ());

      // what the message itself says has no filename
      if (part.value ("filename").toString ().isEmpty ())
         continue;
      paper.part = part.value ("partId").toString ();
      paper.attachment = body.value ("attachmentId").toString ();
      paper.size = qint64 (body.value ("size").toDouble ());
      paper.name = safeName (part.value ("filename").toString (),
                             part.value ("mimeType").toString ());
      if (paper.name.isEmpty () || paper.attachment.isEmpty ()
          || (!paper.name.endsWith (".pdf")
              && (kind == k_bills || paper.size < min_picture)))
         continue;
      papers << paper;
      }
   return papers;
   }


QString Gmail::reason (const QJsonObject &reply, const QString &other)
   {
   QString why = reply.value ("error").toObject ().value ("message")
                    .toString ();

   return tr ("Google says: %1").arg (why.isEmpty () ? other : why);
   }


void Gmail::get (const QString &path, const QStringList &items, Got got,
                 int tries)
   {
   int job = _job;

   _auth->token (this, [this, path, items, got, tries, job] (
                          const QString &token, const QString &error) {
      if (job != _job)
         return;
      if (!error.isEmpty ())
         {
         got (QJsonObject (), error);
         return;
         }

      QUrl url (GoogleAuth::urls ().mail.toString () + path);

      url.setQuery (QString::fromLatin1 (GoogleAuth::formData (items)),
                    QUrl::StrictMode);

      QNetworkRequest req (url);

      GoogleAuth::prepare (req);
      req.setRawHeader ("Authorization", "Bearer " + token.toUtf8 ());

      QNetworkReply *reply = _net->get (req);

      connect (reply, &QNetworkReply::finished, this,
               [this, reply, path, items, got, tries, job] () {
         QJsonObject obj = QJsonDocument::fromJson (reply->readAll ())
                              .object ();
         int code = reply->attribute (
                  QNetworkRequest::HttpStatusCodeAttribute).toInt ();

         reply->deleteLater ();
         if (job != _job)
            return;
         if (code == 200)
            {
            got (obj, QString ());
            return;
            }

         // a message can be deleted after it was listed: it has no papers
         if (code == 404 && path.startsWith ("messages/")
             && !path.contains ("/attachments/"))
            {
            got (QJsonObject (), QString ());
            return;
            }

         // a token can end early, so get another, once
         if (code == 401 && !tries)
            {
            _auth->dropToken ();
            get (path, items, got, tries + 1);
            return;
            }

         /* too much was asked for at once, or Google has some trouble, so
            wait, for longer each time */
         QString word = obj.value ("error").toObject ().value ("errors")
            .toArray ().at (0).toObject ().value ("reason").toString ();

         if ((code == 429 || code >= 500
              || (code == 403 && word.endsWith ("ateLimitExceeded")))
             && tries < max_tries)
            {
            QTimer::singleShot (_retry_ms << tries, this,
                                [this, path, items, got, tries, job] () {
               if (job == _job)
                  get (path, items, got, tries + 1);
            });
            return;
            }
         got (QJsonObject (), reason (obj, reply->errorString ()));
      });
   });
   }


void Gmail::findAccount (std::function<void (const QString &address,
                                             const QString &error)> done)
   {
   get ("profile", {"fields", "emailAddress"},
        [done] (const QJsonObject &reply, const QString &error) {
      done (reply.value ("emailAddress").toString (), error);
   });
   }


void Gmail::stop ()
   {
   _job++;
   _busy = false;
   }


void Gmail::find (const Look &look)
   {
   stop ();
   _query = query (look);
   _kind = look.kind;
   _page.clear ();
   findMore ();
   }


void Gmail::findMore ()
   {
   QStringList items {"q", _query,
                      "maxResults", QString::number (page_messages),
                      "fields", "messages/id,nextPageToken"};

   stop ();
   _busy = true;
   if (!_page.isEmpty ())
      items << "pageToken" << _page;
   get ("messages", items,
        [this] (const QJsonObject &reply, const QString &error) {
      if (!error.isEmpty ())
         {
         _busy = false;
         emit finished (false, error);
         return;
         }

      auto batch = std::make_shared<Batch> ();

      _page = reply.value ("nextPageToken").toString ();
      for (const QJsonValue &val : reply.value ("messages").toArray ())
         {
         QString id = val.toObject ().value ("id").toString ();

         batch->messages << id;
         batch->papers << QList<Paper> ();
         }
      batch->left = batch->messages.size ();
      if (!batch->left)
         {
         _busy = false;
         emit finished (!_page.isEmpty (), QString ());
         return;
         }
      for (int i = 0; i < at_once; i++)
         nextMessage (batch);
   });
   }


void Gmail::nextMessage (std::shared_ptr<Batch> batch)
   {
   if (batch->next >= batch->messages.size ())
      return;

   int num = batch->next++;
   int job = _job;

   /* What a message says is in the data of its parts, so leave that out,
      naming the parts within parts as far down as anyone puts them */
   static const QString part =
      "partId,filename,mimeType,body(attachmentId,size)";
   static const QString fields = "id,internalDate,payload(headers," + part
      + ",parts(" + part + ",parts(" + part + ",parts(" + part
      + ",parts(" + part + ")))))";

   get ("messages/" + QString::fromLatin1 (
           QUrl::toPercentEncoding (batch->messages [num])),
        {"format", "full", "fields", fields},
        [this, batch, num, job] (const QJsonObject &reply,
                                 const QString &error) {
      if (!error.isEmpty ())
         {
         // the others are of no use without this one
         stop ();
         emit finished (false, error);
         return;
         }
      batch->papers [num] = papersIn (reply, _kind);
      if (--batch->left)
         {
         nextMessage (batch);
         return;
         }

      QList<Paper> papers;

      for (const QList<Paper> &some : batch->papers)
         papers << some;
      _busy = false;
      if (!papers.isEmpty ())
         emit found (papers);

      // whoever heard of them may have asked for something else
      if (job == _job)
         emit finished (!_page.isEmpty (), QString ());
   });
   }


void Gmail::fetch (const QList<Paper> &papers, const QString &dir,
                   std::function<void (int count)> step,
                   std::function<void (const QList<Fetched> &fetched)> done)
   {
   auto job = std::make_shared<Fetching> ();

   stop ();
   _busy = true;
   job->papers = papers;
   job->dir = dir;
   job->step = std::move (step);
   job->done = std::move (done);
   nextPaper (job);
   }


void Gmail::nextPaper (std::shared_ptr<Fetching> job)
   {
   int num = job->fetched.size ();

   if (num >= job->papers.size ())
      {
      _busy = false;
      job->done (job->fetched);
      return;
      }

   Paper paper = job->papers [num];
   auto enc = [] (const QString &text) {
      return QString::fromLatin1 (QUrl::toPercentEncoding (text));
   };

   get ("messages/" + enc (paper.message) + "/attachments/"
           + enc (paper.attachment), {"fields", "data"},
        [this, job, num, paper] (const QJsonObject &reply,
                                 const QString &error) {
      Fetched got;
      QByteArray data = QByteArray::fromBase64 (
            reply.value ("data").toString ().toLatin1 (),
            QByteArray::Base64UrlEncoding);

      got.paper = paper;
      got.error = error;
      if (error.isEmpty () && !looksRight (paper.name, data))
         got.error = paper.name.endsWith (".pdf")
            ? tr ("it is not really a PDF")
            : tr ("it is not really a JPEG");
      if (got.error.isEmpty ())
         {
         QDir dir (job->dir + "/" + QString::number (num + 1));
         QFile file (dir.filePath (paper.name));

         if (dir.mkpath (".") && file.open (QIODevice::WriteOnly)
             && file.write (data) == data.size () && file.flush ())
            got.path = file.fileName ();
         else
            got.error = tr ("it cannot be written: %1")
               .arg (file.errorString ());
         }
      job->fetched << got;
      if (job->step)
         job->step (job->fetched.size ());
      nextPaper (job);
   });
   }
