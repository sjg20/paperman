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
#include <QRegularExpression>

#include "asktools.h"
#include "searchindex.h"


QString AskSource::setGuide (const QString &)
   {
   return QObject::tr ("Notes cannot be kept here");
   }


void AskSource::findFacts (const FactsQuery &, int, QObject *, Found found)
   {
   found (Results ());
   }


void AskSource::keepFacts (const QString &, const Docfacts &, QObject *,
                           Kept kept)
   {
   kept (false, QString ());
   }


AskTools::AskTools (AskSource *source)
      : _source (source), _told (new Told)
   {
   }


QString AskTools::tidyPath (const QString &path)
   {
   return path.split ('/', Qt::SkipEmptyParts).join ('/');
   }


void AskTools::setExcluded (const QStringList &folders)
   {
   _excluded.clear ();
   for (const QString &folder : folders)
      {
      QString path = tidyPath (folder.trimmed ());

      if (!path.isEmpty ())
         _excluded << path;
      }
   }


bool AskTools::isExcluded (const QString &path) const
   {
   /* whatever the case: some filesystems take a name in any, and to leave
      out too much is the better mistake */
   for (const QString &folder : _excluded)
      if (!path.compare (folder, Qt::CaseInsensitive)
          || path.startsWith (folder + "/", Qt::CaseInsensitive))
         return true;
   return false;
   }


void AskTools::clear ()
   {
   _told = std::make_shared<Told> ();
   }


bool AskTools::isKnown (const QString &stack) const
   {
   return _told->stacks.contains (stack);
   }


void AskTools::readDates (const QString &text, QDate &first, QDate &last)
   {
   static const QRegularExpression form (
      "^\\s*(\\d{4})(?:-(\\d{1,2})(?:-(\\d{1,2}))?)?\\s*$");
   QRegularExpressionMatch match = form.match (text);

   first = last = QDate ();
   if (!match.hasMatch ())
      return;

   int year = match.captured (1).toInt ();
   int month = match.captured (2).toInt ();
   int day = match.captured (3).toInt ();

   first = QDate (year, month ? month : 1, day ? day : 1);
   if (!first.isValid () || day)
      last = first;
   else
      last = first.addMonths (month ? 1 : 12).addDays (-1);
   }


/** something for the model alone, when nothing was done */
static AskTools::Result justSay (const QString &text)
   {
   AskTools::Result result;

   result.text = text;
   return result;
   }


AskSource::Found AskTools::gotFound (const QString &title,
                                      const QString &what, Done done)
   {
   std::shared_ptr<Told> told = _told;

   return [this, told, what, title, done] (
             const AskSource::Results &results) {
      QString text = title;
      int count = 0, hidden = 0;

      if (!results.likes.isEmpty ())
         text += "(looking for words which may be misread: "
                 + results.likes.join (", ") + ")\n";
      if (results.some && !results.hits.isEmpty ())
         text += "(none has all the words; these have some of them)\n";
      for (const AskSource::Hit &hit : results.hits)
         {
         if (isExcluded (hit.stack))
            {
            hidden++;
            continue;
            }
         if (count >= max_hits)
            continue;
         told->stacks << hit.stack;
         count++;
         text += "- " + hit.stack;

         QStringList pages;

         for (int page : hit.pages)
            pages << QString::number (page + 1);
         if (!pages.isEmpty ())
            text += (pages.size () == 1 ? ", page " : ", pages ")
                    + pages.join (", ");
         if (!hit.about.isEmpty ())
            text += ": " + hit.about.simplified ();
         if (!hit.facts.isEmpty () && !told->facts.contains (hit.stack))
            {
            told->facts << hit.stack;
            text += " [" + hit.facts.simplified () + "]";
            }
         text += "\n";
         }

      bool more = results.more || count + hidden < results.hits.size ();
      QString says;

      if (!results.error.isEmpty ())
         text += "(this search failed)\n";
      else if (!count)
         text += "(nothing found)\n";
      else if (more)
         text += QString ("(these are the first %1; there are more)\n")
               .arg (count);
      if (!results.error.isEmpty ())
         says = results.error;
      else if (results.some && count)
         says = more ? QObject::tr ("over %1 found with some of the words")
                     : QObject::tr ("%1 found with some of the words");
      else
         says = more ? QObject::tr ("over %1 found") : QObject::tr ("%1 found");
      if (results.error.isEmpty ())
         says = says.arg (count);

      Result result;

      result.text = text;
      result.step = QObject::tr ("%1: %2").arg (what, says);
      result.error = results.error;
      done (result);
   };
   }


void AskTools::find (const QJsonObject &request, bool names,
                     QObject *context, Done done)
   {
   AskSource::Search search;
   QString from = request.value ("from").toString ().trimmed ();
   QString to = request.value ("to").toString ().trimmed ();
   QDate unused;

   search.words = request.value ("words").toString ().simplified ();
   search.folder = tidyPath (request.value ("folder").toString ());
   readDates (from, search.from, unused);
   readDates (to, unused, search.to);

   QString what = names
      ? QObject::tr ("Looked for stacks named '%1'").arg (search.words)
      : QObject::tr ("Looked for pages with '%1'").arg (search.words);
   QString title = QString ("=== %1: %2").arg (names ? "find_names"
                                                     : "find_text",
                                               search.words);

   if (!search.folder.isEmpty ())
      {
      what += QObject::tr (" in %1").arg (search.folder);
      title += " in " + search.folder;
      }
   if (search.from.isValid ())
      {
      what += QObject::tr (" from %1").arg (from);
      title += " from " + from;
      }
   if (search.to.isValid ())
      {
      what += QObject::tr (" to %1").arg (to);
      title += " to " + to;
      }
   title += " ===\n";
   if (search.words.isEmpty () || isExcluded (search.folder))
      {
      done (justSay (title + "(nothing found)\n"));
      return;
      }

   /* the ones left out are asked for too, since only this knows of them,
      so ask for more than are wanted */
   search.max = _excluded.isEmpty () ? max_hits : max_hits * 4;
   if (names)
      _source->findNames (search, context, gotFound (title, what, done));
   else
      _source->findText (search, context, gotFound (title, what, done));
   }


void AskTools::findFacts (const QJsonObject &request, QObject *context,
                          Done done)
   {
   FactsQuery query;
   QStringList said;
   QString title = "=== find_facts:";

   // each thing which is given, dropping any which makes no sense
   auto take = [&] (const char *key, QString &value, const QString &says,
                    bool (*ok) (const QString &text)) {
      value = request.value (key).toString ().simplified ();
      if (!value.isEmpty () && !ok (value))
         value.clear ();
      if (value.isEmpty ())
         return;
      title += QString (" %1 '%2'").arg (key, value);
      said << says.arg (value);
   };
   auto any = [] (const QString &) { return true; };
   auto date = [] (const QString &text) {
      QDate first, last;

      // these are compared as text, so 2025-3 will not do for 2025-03
      readDates (text, first, last);
      return first.isValid ()
         && (text.size () == 4 || text.size () == 7 || text.size () == 10);
   };
   auto number = [] (const QString &text) {
      bool ok;

      text.toDouble (&ok);
      return ok;
   };

   take ("type", query.type, QObject::tr ("of type '%1'"), any);
   take ("from", query.from, QObject::tr ("from '%1'"), any);
   take ("words", query.text, QObject::tr ("about '%1'"), any);
   take ("date_from", query.dateFrom, QObject::tr ("dated %1 or later"), date);
   take ("date_to", query.dateTo, QObject::tr ("dated %1 or earlier"), date);
   take ("min_amount", query.minAmount, QObject::tr ("for %1 or more"), number);
   take ("max_amount", query.maxAmount, QObject::tr ("for %1 or less"), number);

   bool empty = said.isEmpty ();

   query.underDir = tidyPath (request.value ("folder").toString ());
   if (!query.underDir.isEmpty ())
      {
      title += " in " + query.underDir;
      said << QObject::tr ("in %1").arg (query.underDir);
      }
   title += " ===\n";
   if (empty || isExcluded (query.underDir))
      {
      done (justSay (title + "(nothing found)\n"));
      return;
      }
   _source->findFacts (query, _excluded.isEmpty () ? max_hits : max_hits * 4,
                       context,
                       gotFound (title, QObject::tr ("Looked for papers %1")
                                           .arg (said.join (", ")), done));
   }


void AskTools::read (const QJsonObject &request, QObject *context, Done done)
   {
   QString stack = tidyPath (request.value ("stack").toString ());
   QList<int> pages;

   for (const QJsonValue &val : request.value ("pages").toArray ())
      {
      int page = val.toInt () - 1;

      if (page >= 0 && !pages.contains (page) && pages.size () < max_pages)
         pages << page;
      }
   if (pages.isEmpty ())
      pages << 0;

   // only one which a search found, so that no other path is ever opened
   if (!isKnown (stack) || isExcluded (stack))
      {
      done (justSay (QString ("=== read: %1 ===\n(no search has found a "
                              "stack with this path)\n").arg (stack)));
      return;
      }

   _source->readPages (stack, pages, context,
                       [stack, pages, done] (
                          const QHash<int, QString> &text, int pagecount,
                          const QString &error) {
      QString out = QString ("=== read: %1 (%2 pages) ===\n").arg (stack)
            .arg (pagecount);
      Result result;

      if (!error.isEmpty ())
         out += "(it cannot be read)\n";
      for (int page : pages)
         {
         if (!text.contains (page))
            continue;

         QString says = text [page].trimmed ().left (max_page_chars);

         out += QString ("--- page %1 ---\n%2\n").arg (page + 1)
               .arg (says.isEmpty () ? QString ("(no text)") : says);
         result.pages [page] = says;
         }

      int count = result.pages.size ();

      result.text = out;
      result.error = error;
      result.stack = stack;
      result.step = !error.isEmpty ()
         ? QObject::tr ("Cannot read %1: %2").arg (stack, error)
         : count == 1 ? QObject::tr ("Read 1 page of %1").arg (stack)
         : QObject::tr ("Read %1 pages of %2").arg (count).arg (stack);
      done (result);
   });
   }
