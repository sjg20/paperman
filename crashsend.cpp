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

#include <QFile>
#include <QHttpMultiPart>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "config.h"
#include "crashreport.h"
#include "crashsend.h"

CrashSend::CrashSend (QObject *parent)
   : QObject (parent),
     _net (new QNetworkAccessManager (this)),
     _url (defaultUrl ())
   {
   connect (_net, &QNetworkAccessManager::finished,
            this, &CrashSend::finished);
   }


// the address set by a test, if any
static QUrl test_url;

QUrl CrashSend::defaultUrl ()
   {
   if (!test_url.isEmpty ())
      return test_url;
   return QUrl ("https://getpaperman.com/crash-report");
   }


void CrashSend::setDefaultUrl (const QUrl &url)
   {
   test_url = url;
   }


void CrashSend::send (const QStringList &reports, bool with_dump)
   {
   _todo = reports;
   _with_dump = with_dump;
   _refs.clear ();
   next ();
   }


//! a part of a request, holding a file
static QHttpPart filePart (const char *name, const QString &fname,
                           const char *type, const QByteArray &data)
   {
   QHttpPart part;

   part.setHeader (QNetworkRequest::ContentTypeHeader, type);
   part.setHeader (QNetworkRequest::ContentDispositionHeader,
                   QString ("form-data; name=\"%1\"; filename=\"%2\"")
                      .arg (name, fname));
   part.setBody (data);
   return part;
   }


void CrashSend::next ()
   {
   if (_todo.isEmpty ())
      {
      emit done (true, QString ());
      return;
      }
   _current = _todo.takeFirst ();

   QFile report (_current);

   if (!report.open (QIODevice::ReadOnly))
      {
      emit done (false, tr ("Cannot read %1").arg (_current));
      return;
      }

   QHttpMultiPart *multi = new QHttpMultiPart (QHttpMultiPart::FormDataType);

   multi->append (filePart ("report", "report.txt", "text/plain",
                            report.readAll ()));

   QString dump = CrashReport::dumpFor (_current);
   QFile dfile (dump);

   if (_with_dump && !dump.isEmpty () && dfile.open (QIODevice::ReadOnly))
      multi->append (filePart ("dump", "report.dmp",
                               "application/octet-stream", dfile.readAll ()));

   QNetworkRequest req (_url);

   req.setHeader (QNetworkRequest::UserAgentHeader,
                  QString ("Paperman/%1").arg (CONFIG_version_str));
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
   req.setTransferTimeout (120000);
#endif
   QNetworkReply *reply = _net->post (req, multi);

   multi->setParent (reply);
   }


void CrashSend::finished (QNetworkReply *reply)
   {
   QByteArray body = reply->readAll ().trimmed ();

   reply->deleteLater ();

   // the website answers "ok <reference>"
   if (reply->error () != QNetworkReply::NoError || !body.startsWith ("ok "))
      {
      QString why = reply->error () != QNetworkReply::NoError
            ? reply->errorString () : QString::fromUtf8 (body.left (200));

      emit done (false, why);
      return;
      }
   _refs << QString::fromUtf8 (body.mid (3));
   CrashReport::done (_current);
   next ();
   }
