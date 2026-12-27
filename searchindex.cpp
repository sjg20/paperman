/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2025 Simon Glass, chch-kiwi@users.sourceforge.net
*/

#include <atomic>
#include <limits>

#include <QDateTime>
#include <QRegularExpression>
#include <QDir>
#include <QElapsedTimer>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#include <QVector>
#include <QDebug>

#include "searchindex.h"
#include "err.h"
#include "file.h"
#include "ocrpage.h"

/* The version of what the index holds, kept as the database's
   user_version.  Raise it when stackText() finds text it did not before,
   so that an index built before then is built again:

   1  each page's words, or a file's own text (an index with no version)
   2  also the stack's OCR annotation, on the first page
   3  also the stack's title, author, keywords and notes, on the first page

   The facts about each stack came later, in a table of their own.  No
   stack has any until something writes them, which changes the stack so
   that it is read again, so the version stays as it is */
#define INDEX_VERSION   3

/* how many changed stacks sync() reads before it writes them to the index,
   and how long it goes on reading, in ms. The index is only held for the
   writing, so that another program is not kept waiting */
#define SYNC_BATCH      200
#define SYNC_BATCH_MS   1000

SearchIndex::SearchIndex()
   {
   }

SearchIndex::~SearchIndex()
   {
   close();
   }

err_info *SearchIndex::init(const QString &dirPath)
   {
   return init(dirPath, QString());
   }

err_info *SearchIndex::init(const QString &dirPath, const QString &indexPath)
   {
   _dirPath = dirPath;

   // Ensure directory path ends with /
   QString dir = dirPath;
   if (!dir.endsWith('/'))
      dir += '/';

   _indexPath = indexPath.isEmpty() ? dir + ".paperindex" : indexPath;

   // Open/create SQLite database, on a connection of our own, which may
   // be on any thread
   static std::atomic<int> count;

   _connection = QString("paperindex-%1").arg(++count);
   _db = QSqlDatabase::addDatabase("QSQLITE", _connection);
   _db.setDatabaseName(_indexPath);

   if (!_db.open())
      {
      return err_make(ERRFN, ERR_cannot_open_file1,
                     qPrintable(_indexPath));
      }

   /* An index on this computer's own disk can be searched while another
      connection brings it up to date: with a write-ahead log, readers
      see what was last committed and do not wait for the writer.  This
      needs memory shared between the connections, so it is not for an
      index kept next to the stacks, which may be on a network
      filesystem */
   if (!indexPath.isEmpty())
      {
      QSqlQuery query(_db);

      if (!query.exec("PRAGMA journal_mode = WAL")
          || !query.exec("PRAGMA busy_timeout = 10000"))
         return err_make(ERRFN, ERR_sql_error1,
                         qPrintable(query.lastError().text()));
      }

   // Create FTS5 table if it doesn't exist
   return createTable();
   }

err_info *SearchIndex::createTable()
   {
   QSqlQuery query(_db);

   // Create FTS5 virtual table for full-text search
   // Store: filepath, filename, page number, and text content
   QString sql =
      "CREATE VIRTUAL TABLE IF NOT EXISTS ocr_index USING fts5("
      "  filepath UNINDEXED, "
      "  filename, "
      "  pagenum UNINDEXED, "
      "  text, "
      "  tokenize='porter unicode61 remove_diacritics 1'"
      ")";

   if (!query.exec(sql))
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   // the stacks indexed, so that sync() can tell which have changed
   if (!query.exec("CREATE TABLE IF NOT EXISTS files ("
                   "  filepath TEXT PRIMARY KEY, "
                   "  mtime INTEGER, "
                   "  size INTEGER)"))
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   /* the facts each stack keeps about its document, copied from its file
      so that they can be asked about together.  The sender's column is
      not named 'from', which SQL has a use for */
   if (!query.exec("CREATE TABLE IF NOT EXISTS facts ("
                   "  filepath TEXT PRIMARY KEY, "
                   "  type TEXT, "
                   "  sender TEXT, "
                   "  date TEXT, "
                   "  period TEXT, "
                   "  amount TEXT, "
                   "  currency TEXT, "
                   "  summary TEXT)"))
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   // what is known of the index itself: see isComplete()
   if (!query.exec("CREATE TABLE IF NOT EXISTS state ("
                   "  name TEXT PRIMARY KEY, "
                   "  value INTEGER)"))
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));

   /* An index built by an older version lacks text which stackText() now
      finds, but sync() only looks again at a stack which changes.  Forget
      everything, so that the next sync() reads every stack again */
   if (!query.exec("PRAGMA user_version") || !query.next())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   if (query.value(0).toInt() < INDEX_VERSION)
      {
      if (!query.exec("DELETE FROM ocr_index")
          || !query.exec("DELETE FROM files")
          || !query.exec("DELETE FROM facts")
          || !query.exec("DELETE FROM state")
          || !query.exec(QString("PRAGMA user_version = %1")
                         .arg(INDEX_VERSION)))
         return err_make(ERRFN, ERR_sql_error1,
                         qPrintable(query.lastError().text()));
      }

   return nullptr;
   }

err_info *SearchIndex::addPage(const QString &filepath, const QString &filename,
                                int pagenum, const QString &text)
   {
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QSqlQuery query(_db);

   // First, remove any existing entry for this file/page
   query.prepare("DELETE FROM ocr_index WHERE filepath = ? AND pagenum = ?");
   query.addBindValue(filepath);
   query.addBindValue(pagenum);

   if (!query.exec())
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   // Insert the new text
   query.prepare("INSERT INTO ocr_index (filepath, filename, pagenum, text) "
                 "VALUES (?, ?, ?, ?)");
   query.addBindValue(filepath);
   query.addBindValue(filename);
   query.addBindValue(pagenum);
   query.addBindValue(text);

   if (!query.exec())
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   return nullptr;
   }

err_info *SearchIndex::removeFile(const QString &filepath)
   {
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QSqlQuery query(_db);

   for (const char *table : {"ocr_index", "facts"})
      {
      query.prepare(QString("DELETE FROM %1 WHERE filepath = ?").arg(table));
      query.addBindValue(filepath);
      if (!query.exec())
         {
         QString error = query.lastError().text();
         return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
         }
      }

   return nullptr;
   }

err_info *SearchIndex::putFacts(const QString &filepath, const Docfacts &facts)
   {
   QSqlQuery query(_db);

   if (facts.isEmpty())
      {
      query.prepare("DELETE FROM facts WHERE filepath = ?");
      query.addBindValue(filepath);
      if (!query.exec())
         return err_make(ERRFN, ERR_sql_error1,
                         qPrintable(query.lastError().text()));
      return nullptr;
      }
   query.prepare("INSERT OR REPLACE INTO facts (filepath, type, sender, date, "
                 "period, amount, currency, summary) "
                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
   query.addBindValue(filepath);

   // an empty string, not a null one, which would be NULL to SQLite
   for (const QString &fact : {facts.type, facts.from, facts.date,
                               facts.period, facts.amount, facts.currency,
                               facts.summary})
      query.addBindValue(fact.isEmpty() ? QString("") : fact);
   if (!query.exec())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   return nullptr;
   }

//! the columns of the facts table which hold a stack's facts, in order
#define FACTS_COLUMNS \
   "type, sender, date, period, amount, currency, summary"

//! the facts in a row, whose columns from 'first' are FACTS_COLUMNS
static Docfacts factsFromRow(const QSqlQuery &query, int first)
   {
   Docfacts facts;

   facts.type = query.value(first).toString();
   facts.from = query.value(first + 1).toString();
   facts.date = query.value(first + 2).toString();
   facts.period = query.value(first + 3).toString();
   facts.amount = query.value(first + 4).toString();
   facts.currency = query.value(first + 5).toString();
   facts.summary = query.value(first + 6).toString();
   return facts;
   }

err_info *SearchIndex::getFacts(const QString &filepath, Docfacts &facts)
   {
   facts = Docfacts();
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QSqlQuery query(_db);

   query.prepare("SELECT " FACTS_COLUMNS " FROM facts WHERE filepath = ?");
   query.addBindValue(filepath);
   if (!query.exec())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   if (query.next())
      facts = factsFromRow(query, 0);
   return nullptr;
   }

//! text as a pattern for LIKE which finds it anywhere, with '\' to escape
static QString likeAnywhere(QString text)
   {
   text.replace('\\', "\\\\").replace('%', "\\%").replace('_', "\\_");
   return '%' + text + '%';
   }

err_info *SearchIndex::findFacts(const FactsQuery &find,
                                 QList<FactsResult> &results, int maxResults)
   {
   results.clear();
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QStringList where;
   QVariantList values;

   if (!find.type.isEmpty())
      {
      where << "type = ? COLLATE NOCASE";
      values << find.type.trimmed();
      }
   if (!find.from.isEmpty())
      {
      where << "sender LIKE ? ESCAPE '\\'";
      values << likeAnywhere(find.from.trimmed());
      }
   if (!find.currency.isEmpty())
      {
      where << "currency = ? COLLATE NOCASE";
      values << find.currency.trimmed();
      }

   /* A date is a year, a year and month, or a day, which sort as text in
      the order of time; '~' sorts after anything a date holds, so a year
      as the latest takes in every date within it */
   if (!find.dateFrom.isEmpty())
      {
      where << "date != '' AND date >= ?";
      values << find.dateFrom.trimmed();
      }
   if (!find.dateTo.isEmpty())
      {
      where << "date != '' AND date <= ?";
      values << find.dateTo.trimmed() + '~';
      }
   if (!find.minAmount.isEmpty())
      {
      where << "amount != '' AND CAST(amount AS REAL) >= ?";
      values << find.minAmount.toDouble();
      }
   if (!find.maxAmount.isEmpty())
      {
      where << "amount != '' AND CAST(amount AS REAL) <= ?";
      values << find.maxAmount.toDouble();
      }
   for (const QString &word : find.text.split(QRegularExpression("\\s+"),
                                              Qt::SkipEmptyParts))
      {
      where << "(type || ' ' || sender || ' ' || period || ' ' || summary) "
               "LIKE ? ESCAPE '\\'";
      values << likeAnywhere(word);
      }
   if (!find.underDir.isEmpty())
      {
      QString dir = QDir(find.underDir).absolutePath() + "/";

      where << "substr(filepath, 1, length(?)) = ?";
      values << dir << dir;
      }

   QString sql = "SELECT filepath, " FACTS_COLUMNS " FROM facts";

   if (!where.isEmpty())
      sql += " WHERE " + where.join(" AND ");

   // the latest first, and those with no date after all which have one
   sql += " ORDER BY date = '', date DESC, filepath LIMIT ?";

   QSqlQuery query(_db);

   query.prepare(sql);
   for (const QVariant &value : values)
      query.addBindValue(value);
   query.addBindValue(maxResults);
   if (!query.exec())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   while (query.next())
      {
      FactsResult result;

      result.filepath = query.value(0).toString();
      result.facts = factsFromRow(query, 1);
      results.append(result);
      }
   return nullptr;
   }

QString SearchIndex::matchQuery(const QString &text)
   {
   QStringList words;

   for (QString word : text.split(QRegularExpression("\\s+"),
                                  Qt::SkipEmptyParts))
      {
      // a word is a string to FTS5, where a double quote is doubled
      word.replace('"', "\"\"");
      words << '"' + word + '"';
      }
   if (!words.isEmpty())
      words.last() += '*';
   return words.join(' ');
   }


/* the text of a stack's pages: what OCR read from each, or else the
   text the file itself has, such as a PDF's.  Text which belongs to the
   whole stack, such as the OCR annotation, goes with the first page.
   The facts the stack keeps about its document are read too, while it
   is open */
static err_info *stackText(const QString &pathname, QStringList &pages,
                           Docfacts &facts)
   {
   QFileInfo fi(pathname);
   QString dir = fi.absolutePath() + "/";
   File *file = File::createFile(dir, fi.fileName(), nullptr,
                                 File::typeFromName(fi.fileName()));
   err_info *err = file->load();

   pages.clear();
   for (int i = 0; !err && i < file->pagecount(); i++)
      pages << file->textOfPage(i);

   /* Before pages kept their own words, OCR put what it read into the
      stack's OCR annotation, and that is still where text typed into the
      OCR box goes for a page not read.  It does not say which page it
      came from, so it is found on the first, which is where the stack
      opens */
   /* The stack's title, author, keywords and notes say what it is, so
      they are found too, with the first page as that annotation is */
   for (File::e_annot type : {File::Annot_ocr, File::Annot_title,
                              File::Annot_author, File::Annot_keywords,
                              File::Annot_notes})
      {
      QString annot;

      if (err || pages.isEmpty() || file->getAnnot(type, annot))
         continue;
      annot = annot.trimmed();
      if (!annot.isEmpty() && !pages[0].contains(annot))
         pages[0] = pages[0].isEmpty() ? annot : pages[0] + "\n" + annot;
      }

   // a stack which cannot keep facts, or has none, gives none
   if (err || Docfacts::read(file, facts))
      facts = Docfacts();
   delete file;
   return err;
   }


SearchIndex::Change SearchIndex::readChange(const QString &path, qint64 mtime,
                                            qint64 size)
   {
   Change change;

   change.path = path;
   change.mtime = mtime;
   change.size = size;

   // a stack which cannot be read is not looked at again until it changes
   if (stackText(path, change.pages, change.facts))
      {
      change.pages.clear();
      change.facts = Docfacts();
      }
   return change;
   }


err_info *SearchIndex::run(const char *sql)
   {
   QSqlQuery query(_db);

   if (!query.exec(sql))
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   return nullptr;
   }


err_info *SearchIndex::putChange(const Change &change)
   {
   QSqlQuery query(_db);

   CALL(removeFile(change.path));
   if (change.gone)
      {
      query.prepare("DELETE FROM files WHERE filepath = ?");
      query.addBindValue(change.path);
      }
   else
      {
      QString name = QFileInfo(change.path).fileName();

      for (int i = 0; i < change.pages.size(); i++)
         if (!change.pages[i].isEmpty())
            CALL(addPage(change.path, name, i, change.pages[i]));
      CALL(putFacts(change.path, change.facts));
      query.prepare("INSERT OR REPLACE INTO files (filepath, mtime, size) "
                    "VALUES (?, ?, ?)");
      query.addBindValue(change.path);
      query.addBindValue(change.mtime);
      query.addBindValue(change.size);
      }
   if (!query.exec())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   return nullptr;
   }


err_info *SearchIndex::putChanges(const QList<Change> &changes)
   {
   if (changes.isEmpty())
      return nullptr;

   /* say that this is to write from the start. A transaction which reads
      first and then wants to write is refused at once if another program is
      writing, rather than being made to wait */
   CALL(run("BEGIN IMMEDIATE"));

   err_info *err = nullptr;

   for (const Change &change : changes)
      if (!err)
         err = putChange(change);
   if (!err)
      err = run("COMMIT");
   if (err)
      run("ROLLBACK");
   return err;
   }


err_info *SearchIndex::syncStack(const QString &path)
   {
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QFileInfo fi(path);
   QString pathname = fi.absoluteFilePath();
   qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
   bool known, same;

      {
      QSqlQuery query(_db);

      query.prepare("SELECT mtime, size FROM files WHERE filepath = ?");
      query.addBindValue(pathname);
      if (!query.exec())
         return err_make(ERRFN, ERR_sql_error1,
                         qPrintable(query.lastError().text()));
      known = query.next();
      same = known && query.value(0).toLongLong() == mtime
             && query.value(1).toLongLong() == fi.size();
      }

   if (fi.isFile())
      return same ? nullptr
                  : putChanges({readChange(pathname, mtime, fi.size())});
   if (!known)
      return nullptr;

   Change change;

   change.path = pathname;
   change.gone = true;
   return putChanges({change});
   }


err_info *SearchIndex::sync(const QString &dirPath, const Progress &progress)
   {
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   QString dir = QDir(dirPath).absolutePath() + "/";
   QHash<QString, QPair<qint64, qint64>> known;
   QSqlQuery query(_db);

   query.prepare("SELECT filepath, mtime, size FROM files "
                 "WHERE substr(filepath, 1, length(?)) = ?");
   query.addBindValue(dir);
   query.addBindValue(dir);
   if (!query.exec())
      return err_make(ERRFN, ERR_sql_error1,
                      qPrintable(query.lastError().text()));
   while (query.next())
      known.insert(query.value(0).toString(),
                   qMakePair(query.value(1).toLongLong(),
                             query.value(2).toLongLong()));

   QStringList paths;
   QDirIterator it(dir, QStringList() << "*.max" << "*.pdf", QDir::Files,
                   QDirIterator::Subdirectories);

   /* leave out the trash and anything else hidden; the iterator does not
      do it everywhere, since a name starting with a dot is not hidden on
      Windows */
   while (it.hasNext())
      {
      QString path = it.next();
      bool hidden = false;

      for (const QString &part : path.mid (dir.size ()).split ('/'))
         hidden |= part.startsWith ('.');
      if (!hidden)
         paths << path;
      }

   QList<Change> changes;
   QElapsedTimer since;
   int done = 0;

   since.start();
   for (const QString &path : paths)
      {
      QFileInfo fi(path);
      QPair<qint64, qint64> stamp(fi.lastModified().toMSecsSinceEpoch(),
                                  fi.size());
      auto found = known.find(path);

      if (found != known.end() && found.value() == stamp)
         {
         known.erase(found);
         }
      else
         {
         known.remove(path);
         changes << readChange(path, stamp.first, stamp.second);
         }
      if (progress && !progress(done + 1, paths.size()))
         break;
      done++;

      /* write now and then, so that what is done is kept if this is
         stopped, and can be searched by another connection meanwhile */
      if (changes.size() >= SYNC_BATCH || since.hasExpired(SYNC_BATCH_MS))
         {
         CALL(putChanges(changes));
         changes.clear();
         since.start();
         }
      }

   // drop the stacks which have gone
   if (done == paths.size())
      for (auto it = known.cbegin(); it != known.cend(); ++it)
         {
         Change change;

         change.path = it.key();
         change.gone = true;
         changes << change;
         }
   CALL(putChanges(changes));
   if (done == paths.size() && !isComplete())
      CALL(run("INSERT OR REPLACE INTO state (name, value) "
               "VALUES ('complete', 1)"));
   return nullptr;
   }


bool SearchIndex::isComplete()
   {
   if (!_db.isOpen())
      return false;

   QSqlQuery query(_db);

   return query.exec("SELECT value FROM state WHERE name = 'complete'")
          && query.next() && query.value(0).toInt();
   }


QString SearchIndex::anyQuery(const QStringList &words)
   {
   QStringList parts;

   for (QString word : words)
      {
      word.replace('"', "\"\"");
      if (!word.trimmed().isEmpty())
         parts << '"' + word + '"';
      }
   return parts.join(" OR ");
   }


/* how many letters must be changed, added or left out to make a word into
   a term of the index, which may be without an ending such as -s or -ing,
   so up to three letters at the end of the word cost nothing if enough is
   left without them */
static int lettersApart(const QString &term, const QString &word)
   {
   const int min_left = 4, max_ending = 3;
   QVector<int> row(word.size() + 1);

   for (int j = 0; j <= word.size(); j++)
      row[j] = j;
   for (int i = 1; i <= term.size(); i++)
      {
      int diagonal = row[0];

      row[0] = i;
      for (int j = 1; j <= word.size(); j++)
         {
         int above = row[j];

         row[j] = qMin(qMin(above, row[j - 1]) + 1,
                       diagonal + (term[i - 1] != word[j - 1]));
         diagonal = above;
         }
      }

   int apart = row[word.size()];

   for (int j = qMax(min_left, int(word.size()) - max_ending);
        j < word.size() && term.size() >= min_left; j++)
      apart = qMin(apart, row[j]);
   return apart;
   }


QStringList SearchIndex::likeWords(const QString &word, int max)
   {
   const QString want = word.toLower();
   QStringList like, terms;

   if (!_db.isOpen() || want.size() < 5)
      return like;

   QSqlQuery query(_db);

   // is it there itself? This way sees to its ending as well
   query.prepare("SELECT 1 FROM ocr_index WHERE text MATCH ? LIMIT 1");
   query.addBindValue(anyQuery({want}));
   if (!query.exec() || query.next())
      return like;

   // the index's own list of its words, which is kept in order
   if (!query.exec("CREATE VIRTUAL TABLE IF NOT EXISTS temp.ocr_words "
                   "USING fts5vocab(main, ocr_index, row)"))
      return like;

   const QString start = want.left(2);
   const int apart = want.size() < 8 ? 1 : 2;

   query.setForwardOnly(true);
   query.prepare("SELECT term FROM temp.ocr_words "
                 "WHERE term >= ? AND term < ? ORDER BY doc DESC");
   query.addBindValue(start);
   query.addBindValue(start.left(1) + QChar(start[1].unicode() + 1));
   if (!query.exec())
      return like;
   while (terms.size() < max && query.next())
      {
      QString term = query.value(0).toString();

      if (qAbs(term.size() - want.size()) <= apart + 3
          && lettersApart(term, want) <= apart)
         terms << term;
      }

   /* a term cannot be asked for as it is, since its ending is taken off
      again: 'galvanis' becomes 'galvani', which is nowhere. Find an ending
      to put on it which leaves the term when it is taken off */
   query.prepare("SELECT 1 FROM ocr_index WHERE text MATCH ? LIMIT 1");
   for (const QString &term : terms)
      for (const char *ending : {"", "e", "ed", "s", "ing"})
         {
         query.addBindValue(anyQuery({term + ending}));
         if (query.exec() && query.next())
            {
            like << term + ending;
            break;
            }
         }
   return like;
   }


err_info *SearchIndex::search(const QString &searchQuery, QList<SearchResult> &results,
                               int maxResults, const QString &underDir,
                               qint64 from, qint64 to)
   {
   if (!_db.isOpen())
      return err_make(ERRFN, ERR_index_not_open);

   results.clear();

   QSqlQuery query(_db);

   // Use FTS5 MATCH for full-text search with ranking
   // snippet() extracts context around matches
   QString sql =
      "SELECT filepath, filename, pagenum, "
      "       snippet(ocr_index, 3, '<b>', '</b>', '...', 20) as snippet, "
      "       rank "
      "FROM ocr_index "
      "WHERE text MATCH ? "
      "  AND substr(filepath, 1, length(?)) = ? ";

   if (from || to)
      sql += "  AND filepath IN (SELECT filepath FROM files "
             "WHERE mtime >= ? AND mtime < ?) ";
   sql += "ORDER BY rank LIMIT ?";

   // an empty string, not a null one, which would be NULL to SQLite
   QString dir = underDir.isEmpty() ? QString("")
                 : QDir(underDir).absolutePath() + "/";

   query.prepare(sql);
   query.addBindValue(searchQuery);
   query.addBindValue(dir);
   query.addBindValue(dir);
   if (from || to)
      {
      query.addBindValue(from);
      query.addBindValue(to ? to : std::numeric_limits<qint64>::max());
      }
   query.addBindValue(maxResults);

   if (!query.exec())
      {
      QString error = query.lastError().text();
      return err_make(ERRFN, ERR_sql_error1, qPrintable(error));
      }

   while (query.next())
      {
      SearchResult result;
      result.filepath = query.value(0).toString();
      result.filename = query.value(1).toString();
      result.pagenum = query.value(2).toInt();
      result.snippet = query.value(3).toString();
      result.rank = query.value(4).toDouble();
      results.append(result);
      }

   return nullptr;
   }

void SearchIndex::close()
   {
   if (_db.isOpen())
      {
      _db.close();
      _db = QSqlDatabase();
      QSqlDatabase::removeDatabase(_connection);
      }
   }
