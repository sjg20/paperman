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

#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>

#include <algorithm>
#include <memory>

#include "askfiles.h"
#include "remoteasksource.h"
#include "searchindex.h"


RemoteAskSource::RemoteAskSource (const Server &server, const QString &repo)
      : _server (server), _repo (repo)
   {
   // so that it is known by the time of the first question
   refresh (&_own, [] (const QString &) {});
   }


QString RemoteAskSource::goneText ()
   {
   return QObject::tr ("The server is not connected any more");
   }


void RemoteAskSource::refresh (QObject *context, Finished done)
   {
   RemoteBackend *server = _server ();

   if (!server)
      {
      _error = goneText ();
      done (_error);
      return;
      }

   // each is asked for at once, and the first thing to go wrong is the error
   struct Asked
      {
      int left = 4;
      QString error;
      };
   auto asked = std::make_shared<Asked> ();
   auto got = [this, asked, done] (const QString &error) {
      if (asked->error.isEmpty ())
         asked->error = error;
      if (--asked->left)
         return;
      _error = asked->error;
      done (_error);
   };

   server->askAbout (_repo, "stacks", {}, _etag, context,
                     [this, got] (const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      if (error.isEmpty () && result.status != 304)
         {
         setStacks (result.json ().value ("stacks").toVariant ()
                       .toStringList ());
         _etag = result.etag;
         }
      got (error);
   });
   server->askAbout (_repo, "folders", {}, QString (), context,
                     [this, got] (const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      if (error.isEmpty ())
         setFolders (result.json ().value ("folders").toVariant ()
                        .toStringList ());
      got (error);
   });
   server->askAbout (_repo, "guide", {}, QString (), context,
                     [this, got] (const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      if (error.isEmpty ())
         _guide = result.json ().value ("guide").toString ();
      got (error);
   });
   _status_age.start ();
   server->fetchStatus (context,
                        [this, got] (const RemoteBackend::Result &result) {
      if (result.ok)
         takeStatus (result.json ());
      got (result.error);
   });
   }


void RemoteAskSource::takeStatus (const QJsonObject &status)
   {
   const QJsonObject index = status.value ("indexing").toObject ()
                                .value (_repo).toObject ();

   _index = index.isEmpty () ? I_none
      : index.value ("ready").toBool () ? I_ready : I_filling;
   _done = index.value ("done").toInt ();
   _total = index.value ("total").toInt ();
   }


void RemoteAskSource::setFolders (const QStringList &folders)
   {
   _folders = folders;
   std::sort (_folders.begin (), _folders.end (),
              [] (const QString &a, const QString &b) {
      const int depth_a = a.count ('/'), depth_b = b.count ('/');

      return depth_a != depth_b ? depth_a < depth_b : a < b;
   });
   _folder_set = QSet<QString> (_folders.begin (), _folders.end ());
   }


void RemoteAskSource::setStacks (const QStringList &stacks)
   {
   _stacks = stacks;
   _stack_set = QSet<QString> (_stacks.begin (), _stacks.end ());
   }


bool RemoteAskSource::isFolder (const QString &path)
   {
   return path.isEmpty () || _folder_set.contains (path);
   }


QString RemoteAskSource::realStack (const QString &path)
   {
   return _stack_set.contains (path) ? path : QString ();
   }


void RemoteAskSource::stackMoved (const QString &from, const QString &to)
   {
   QStringList stacks = _stacks;

   stacks.removeAll (from);

   // one in a hidden folder, such as the trash, is not there to be found
   if (!to.startsWith ('.') && !to.contains ("/.") && !stacks.contains (to))
      stacks << to;
   setStacks (stacks);

   // these are not the ones which the server sent
   _etag.clear ();
   }


RemoteBackend::Query RemoteAskSource::queryFor (const Search &search)
   {
   return {{"text", search.words}, {"path", search.folder},
           {"date_from", search.from.toString (Qt::ISODate)},
           {"date_to", search.to.toString (Qt::ISODate)},
           {"max", QString::number (search.max)}};
   }


void RemoteAskSource::search (const QString &what,
                              const RemoteBackend::Query &query,
                              QObject *context, Found found)
   {
   RemoteBackend *server = _server ();

   if (!server)
      {
      Results results;

      results.error = goneText ();
      found (results);
      return;
      }
   server->askAbout (_repo, what, query, QString (), context,
                     [found] (const RemoteBackend::Result &result) {
      const QJsonObject obj = result.json ();
      Results results;

      results.error = result.fault ();
      results.more = obj.value ("more").toBool ();
      results.some = obj.value ("some").toBool ();
      results.likes = obj.value ("likes").toVariant ().toStringList ();
      for (const QJsonValue &val : obj.value ("results").toArray ())
         {
         const QJsonObject item = val.toObject ();
         Hit hit;

         hit.stack = item.value ("path").toString ();
         for (const QJsonValue &page : item.value ("pages").toArray ())
            hit.pages << page.toInt () - 1;   // the server's are 1-based
         hit.about = item.contains ("snippet")
            ? item.value ("snippet").toString ().remove ("<b>")
                 .remove ("</b>")
            : askfiles::aboutDate (QDateTime::fromString (
                 item.value ("modified").toString (), Qt::ISODate));
         hit.facts = Docfacts::fromJson (item.value ("facts").toObject ())
                        .toLine ();
         results.hits << hit;
         }
      found (results);
   });
   }


void RemoteAskSource::findNames (const Search &search, QObject *context,
                                 Found found)
   {
   this->search ("names", queryFor (search), context, found);
   }


void RemoteAskSource::findText (const Search &search, QObject *context,
                                Found found)
   {
   this->search ("search",
                 RemoteBackend::Query {{"loose", "1"}} + queryFor (search),
                 context, found);
   }


void RemoteAskSource::findFacts (const FactsQuery &query, int max,
                                 QObject *context, Found found)
   {
   // it is only when there is an index that a search can fail
   if (_index == I_none)
      {
      found (Results ());
      return;
      }
   search ("facts", {{"type", query.type}, {"from", query.from},
                     {"currency", query.currency},
                     {"date_from", query.dateFrom},
                     {"date_to", query.dateTo},
                     {"min_amount", query.minAmount},
                     {"max_amount", query.maxAmount},
                     {"text", query.text}, {"path", query.underDir},
                     {"max", QString::number (max)}}, context, found);
   }


void RemoteAskSource::readPages (const QString &stack,
                                 const QList<int> &pages, QObject *context,
                                 Read read)
   {
   RemoteBackend *server = _server ();

   if (!server)
      {
      read ({}, 0, goneText ());
      return;
      }
   server->fetchText (_repo, stack, pages, context,
                      [read] (const RemoteBackend::Result &result) {
      const QJsonObject obj = result.json ();
      QHash<int, QString> text;

      for (const QJsonValue &val : obj.value ("pages").toArray ())
         text [val.toObject ().value ("page").toInt () - 1]
            = val.toObject ().value ("text").toString ();
      read (text, obj.value ("pagecount").toInt (), result.fault ());
   });
   }


void RemoteAskSource::setGuide (const QString &text, QObject *context,
                                Finished done)
   {
   RemoteBackend *server = _server ();

   if (!server)
      {
      done (goneText ());
      return;
      }
   server->setGuide (_repo, text, context,
                     [this, text, done] (const RemoteBackend::Result &result) {
      const QString error = result.fault ();

      if (error.isEmpty ())
         _guide = text;
      done (error);
   });
   }


QString RemoteAskSource::warning ()
   {
   if (!_error.isEmpty ())
      return QObject::tr ("The server cannot be asked: %1").arg (_error);

   RemoteBackend *server = _server ();

   // the caller asks this again and again while there is something to say
   if (server && _index == I_filling && _status_age.hasExpired (status_ms))
      {
      _status_age.start ();
      server->fetchStatus (&_own,
                           [this] (const RemoteBackend::Result &result) {
         if (result.ok)
            takeStatus (result.json ());
      });
      }

   QLocale locale;

   switch (_index)
      {
      case I_unknown :
         return QObject::tr ("Asking the server about its papers");
      case I_none :
         return QObject::tr ("This server does not search the text on the "
                             "pages, so papers are only found by name");
      case I_filling :
         return !_total
            ? QObject::tr ("The server is getting ready to search the text on "
                           "the pages")
            : QObject::tr ("The server is still going through the text on the "
                           "pages (%1 of %2 stacks), so some may be missed")
                 .arg (locale.toString (_done), locale.toString (_total));
      case I_ready :
         break;
      }
   return QString ();
   }


QStringList RemoteAskSource::examples ()
   {
   return askfiles::examples (_stacks);
   }
