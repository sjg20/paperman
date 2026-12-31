#include <QDialog>
#include <QLabel>
#include <QtTest/QtTest>
#include <QJsonArray>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBrowser>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "../askpane.h"
#include "../filemax.h"
#include "../localasksource.h"
#include "../ocrpage.h"
#include "../repoindex.h"
#include "../searchindex.h"
#include "../stackedit.h"
#include "../utils.h"
#include "test_asker.h"


void ScriptedBackend::ask(const QString &, const QString &prompt,
                          const QJsonObject &, QObject *context, Done done)
{
   QJsonObject reply = _replies.isEmpty() ? QJsonObject()
                                          : _replies.takeFirst();
   QString error = _error;

   if (_prompts)
      *_prompts << prompt;
   if (_later)
      QTimer::singleShot(0, context, [done, reply, error] {
         done(reply, error);
      });
   else
      done(reply, error);
}


namespace {

//! a few papers, which notes what is asked of it
class PaperSource : public AskSource
{
public:
   QStringList folders() override { return _folders; }

   void findNames(const Search &search, QObject *, Found found) override
   {
      Results results;

      note("names", search);
      for (const QString &stack : _pages.keys())
         if (stack.contains(search.words, Qt::CaseInsensitive))
            results.hits << Hit {stack, {}, "file dated 1 Mar 2024", ""};
      results.hits = results.hits.mid(0, search.max);
      found(results);
   }

   void findText(const Search &search, QObject *, Found found) override
   {
      Results results;

      note("text", search);
      for (auto it = _pages.begin(); it != _pages.end(); ++it) {
         Hit hit {it.key(), {}, "", ""};

         for (int i = 0; i < it->size(); i++)
            if (it->at(i).contains(search.words, Qt::CaseInsensitive)) {
               hit.pages << i;
               hit.about = it->at(i);
            }
         if (!hit.pages.isEmpty())
            results.hits << hit;
      }
      found(results);
   }

   //! note what is looked for: the words, the folder and the dates, if any
   void note(const QString &what, const Search &search)
   {
      QString line = what + " " + search.words + "|" + search.folder;

      if (search.from.isValid() || search.to.isValid())
         line += "|" + search.from.toString(Qt::ISODate) + "|"
                 + search.to.toString(Qt::ISODate);
      *_log << line;
   }

   void readPages(const QString &stack, const QList<int> &pages, QObject *,
                  Read read) override
   {
      QHash<int, QString> text;

      *_log << "read " + stack;
      for (int page : pages)
         if (page < _pages[stack].size())
            text[page] = _pages[stack][page];
      read(text, _pages[stack].size(), QString());
   }

   void findFacts(const FactsQuery &query, int, QObject *,
                  Found found) override
   {
      Results results;

      *_log << "facts " + QStringList {query.type, query.from, query.text,
                  query.underDir, query.dateFrom, query.dateTo,
                  query.minAmount, query.maxAmount}.join('|');
      for (const QString &stack : _pages.keys())
         results.hits << Hit {stack, {}, "", "bill, Warm Homes"};
      found(results);
   }

   void keepFacts(const QString &stack, const Docfacts &facts, QObject *,
                  Kept kept) override
   {
      *_log << "keep " + stack + "|" + facts.toLine();
      kept(_keep, _keep_error);
   }

   QString warning() override { return _warning; }

   QStringList stacks() override { return _pages.keys(); }

   void stackMoved(const QString &from, const QString &to) override
   {
      *_log << "moved " + from + "|" + to;
      _pages[to] = _pages.take(from);
   }

   void refresh(QObject *context, Finished done) override
   {
      if (!_slow) {
         done(_refresh_error);
         return;
      }
      *_log << "refresh";

      // as a server does, say nothing once no one wants to know
      QPointer<QObject> want(context);
      _ready = [this, want, done] {
         if (want)
            done(_refresh_error);
      };
   }

   void setGuide(const QString &text, QObject *, Finished done) override
   {
      _guide = text;
      done(QString());
   }

   QString guide() override { return _guide; }

   bool _slow = false;               //!< have refresh() wait for _ready()
   std::function<void()> _ready;
   QString _refresh_error;
   QString _guide;
   QStringList _folders {"home", "medical", "home/old"};
   QString _warning;
   QStringList *_log = nullptr;
   bool _keep = true;
   QString _keep_error;
   QMap<QString, QStringList> _pages {
      {"home/boiler service.max", {"Cover", "Boiler serviced on 3 May 2024. "
                                            "Total  $180"}},
      {"medical/blood test.max", {"Results of the boiler room incident"}}};
};


//! an asker with the papers above, and what goes on in it
struct Setup
{
   Setup(const QList<QJsonObject> &replies)
   {
      backend = new ScriptedBackend;
      source = new PaperSource;
      backend->_replies = replies;
      backend->_prompts = &prompts;
      source->_log = &log;
      asker = new Asker(std::unique_ptr<AssistantBackend>(backend),
                        std::unique_ptr<AskSource>(source));
      QObject::connect(asker, &Asker::answered, asker,
                       [this](const Asker::Answer &a) {
         answer = a;
         answers++;
      });
      QObject::connect(asker, &Asker::failed, asker,
                       [this](const QString &e) { error = e; });
   }
   ~Setup() { delete asker; }

   ScriptedBackend *backend;
   PaperSource *source;
   QPointer<Asker> asker;
   QStringList prompts, log;
   Asker::Answer answer;
   QString error;
   int answers = 0;
};

QJsonObject find(const QString &names, const QString &text,
                 const QString &folder = QString())
{
   QJsonObject obj;

   if (!names.isEmpty())
      obj["find_names"] = QJsonArray {
         QJsonObject {{"words", names}, {"folder", folder}}};
   if (!text.isEmpty())
      obj["find_text"] = QJsonArray {
         QJsonObject {{"words", text}, {"folder", folder}}};
   return obj;
}

QJsonObject read(const QString &stack, const QJsonArray &pages)
{
   return {{"read", QJsonArray {QJsonObject {{"stack", stack},
                                             {"pages", pages}}}}};
}

QJsonObject say(const QString &answer, const QString &stack = QString(),
                int page = 1, const QString &quote = QString())
{
   QJsonObject obj {{"answer", answer}};

   if (!stack.isEmpty())
      obj["sources"] = QJsonArray {QJsonObject {{"stack", stack},
                                   {"page", page}, {"quote", quote}}};
   return obj;
}

} // namespace


/* What makes changes for a pane at once, as on this computer.  @change is
   given what to do, and leaves what was done; it returns any error */
static AskPane::Changer atOnce(
   const std::function<QString (QList<Asker::Change> &)> &change)
{
   return [change](const QList<Asker::Change> &changes,
                   AskPane::Changed changed) {
      QList<Asker::Change> done = changes;
      const QString error = change(done);

      changed(done, error);
   };
}


void TestAsker::testRounds()
{
   const QString stack = "home/boiler service.max";
   Setup s({find("boiler", "serviced"), read(stack, {2, 9}),
            say("On 3 May 2024, for $180", stack, 2, "Total $180")});
   const QStringList first {"names boiler serviced|", "text boiler serviced|"};

   s.asker->ask("When was the boiler serviced?");
   QCOMPARE(s.answers, 1);
   QVERIFY(!s.asker->busy());
   QCOMPARE(s.log, first + QStringList({"names boiler|", "text serviced|",
                                        "read " + stack}));

   /* it starts with the question and the folders, and what its own words
      find, which is one page and nothing by name */
   QCOMPARE(s.prompts.size(), 3);
   QVERIFY(s.prompts[0].contains("Question: When was the boiler serviced?"));
   QVERIFY(s.prompts[0].contains("- home/old\n"));
   QVERIFY(s.prompts[0].contains("=== find_names: boiler serviced ===\n"
                                 "(nothing found)"));
   QVERIFY(s.prompts[0].contains("- " + stack + ", page 2: Boiler"));

   // then it is told what was found, by name and on a page, from page 1
   QVERIFY(s.prompts[1].contains("- " + stack + ": file dated 1 Mar 2024"));
   QVERIFY(s.prompts[1].contains("- " + stack + ", page 2: Boiler"));

   // and then what the page says, with those found before; it has no page 9
   QVERIFY(s.prompts[2].contains("file dated 1 Mar 2024"));
   QVERIFY(s.prompts[2].contains("--- page 2 ---\nBoiler serviced"));
   QVERIFY(!s.prompts[2].contains("--- page 9"));

   // a quote is found whatever the spaces in it
   QCOMPARE(s.answer.text, QString("On 3 May 2024, for $180"));
   QCOMPARE(s.answer.sources.size(), 1);
   QCOMPARE(s.answer.sources[0].stack, stack);
   QCOMPARE(s.answer.sources[0].page, 1);
   QCOMPARE(s.answer.sources[0].quote, QString("Total $180"));
   QCOMPARE(s.answer.read, QStringList(stack));
}


void TestAsker::testWords()
{
   // what any question may have is left out, and what is left is kept as is
   QCOMPARE(Asker::wordsToFind("When was the boiler last serviced, and what "
                               "did it cost?"),
            QStringList({"boiler", "serviced"}));
   QCOMPARE(Asker::wordsToFind("Laura's NHS statement for 2024-25"),
            QStringList({"Laura", "NHS", "statement", "2024-25"}));
   QCOMPARE(Asker::wordsToFind("Where is my GP's letter about flat 7?"),
            QStringList({"GP", "letter", "flat", "7"}));
   QCOMPARE(Asker::wordsToFind("And before that?"), QStringList());

   QDate first, last;

   AskTools::readDates("2025", first, last);
   QCOMPARE(first, QDate(2025, 1, 1));
   QCOMPARE(last, QDate(2025, 12, 31));
   AskTools::readDates("2024-02", first, last);
   QCOMPARE(first, QDate(2024, 2, 1));
   QCOMPARE(last, QDate(2024, 2, 29));
   AskTools::readDates("2025-03-14", first, last);
   QCOMPARE(first, QDate(2025, 3, 14));
   QCOMPARE(last, first);
   for (const char *text : {"", "last year", "2025-13", "2025-02-30"}) {
      AskTools::readDates(text, first, last);
      QVERIFY2(!first.isValid() && !last.isValid(), text);
   }

   // a search has the dates and folder which the model gives
   QJsonObject search {{"words", "boiler"}, {"folder", "/home/"},
                       {"from", "2023"}, {"to", "2024-06"}};
   Setup s({QJsonObject {{"find_text", QJsonArray {search}}}, say("Yes")});

   s.asker->ask("Is it there?");
   QCOMPARE(s.log, QStringList("text boiler|home|2023-01-01|2024-06-30"));
   QVERIFY(s.prompts[1].contains("find_text: boiler in home from 2023 to "
                                 "2024-06"));
}


void TestAsker::testOnlyFound()
{
   Setup s({read("home/boiler service.max", {1}),
            read("../../etc/passwd", {1}), say("I cannot tell")});

   // it exists, but no search has found it, and nor is any other path read
   s.asker->ask("What is there?");
   QCOMPARE(s.answers, 1);
   QCOMPARE(s.log, QStringList());
   QVERIFY(s.prompts[1].contains("no search has found"));
   QVERIFY(s.answer.read.isEmpty());
}


void TestAsker::testExcluded()
{
   Setup s({find("", "boiler"), find("blood", "results", "medical"),
            read("medical/blood test.max", {1}),
            say("Nothing", "medical/blood test.max")});

   s.asker->setExcluded({" /Medical/ ", ""});
   s.asker->ask("What about the boiler?");
   QCOMPARE(s.answers, 1);

   /* the searches of everything are made, with the question's own word and
      then the model's, but not the ones in that folder */
   QCOMPARE(s.log, QStringList({"names boiler|", "text boiler|",
                                "text boiler|"}));
   for (const QString &prompt : s.prompts)
      {
      QVERIFY2(!prompt.contains("- medical"), qPrintable(prompt));
      QVERIFY2(!prompt.contains("incident"), qPrintable(prompt));
      }
   QVERIFY(s.prompts[1].contains("home/boiler service.max"));
   QVERIFY(s.answer.sources.isEmpty());

   // a folder whose name only starts the same is not left out
   Setup other({find("", "boiler"), say("Yes")});

   other.asker->setExcluded({"med"});
   other.asker->ask("What about the boiler?");
   QVERIFY(other.prompts[1].contains("medical/blood test.max"));
}


void TestAsker::testLimits()
{
   // a model which only ever searches is asked so many times and no more
   QList<QJsonObject> replies;

   for (int i = 0; i < 20; i++)
      replies << find("boiler", "");

   Setup s(replies);

   s.asker->ask("Where is it?");
   QCOMPARE(s.answers, 0);
   QVERIFY(!s.error.isEmpty());
   QVERIFY(!s.asker->busy());
   QCOMPARE(s.prompts.size(), int(Asker::max_turns));
   QVERIFY(!s.prompts[Asker::max_turns - 2].contains("last time"));
   QVERIFY(s.prompts.last().contains("last time"));

   // nor does it get any number of searches at once
   QJsonArray many;

   for (int i = 0; i < 50; i++)
      many << QJsonObject {{"words", "boiler"}, {"folder", ""}};

   Setup t({QJsonObject {{"find_names", many}, {"find_text", many}},
            say("Here")});

   t.asker->ask("Where is it?");
   QCOMPARE(t.answers, 1);
   QCOMPARE(t.log.size(), int(Asker::max_searches));

   // and only so much of a page is sent, and so much in all
   Setup u({find("long", ""), read("home/long.max", {1, 2}), say("Long")});

   u.source->_pages["home/long.max"] = QStringList {
      QString(AskTools::max_page_chars, 'a') + "ZZZ", "second"};
   u.asker->ask("What is long?");
   QVERIFY(!u.prompts[2].contains("ZZZ"));
   QVERIFY(u.prompts[2].contains("second"));

   // a reply which asks for nothing and says nothing is no answer
   Setup v({QJsonObject()});

   v.asker->ask("Well?");
   QVERIFY(!v.error.isEmpty());
   QVERIFY(!v.asker->busy());
}


void TestAsker::testSources()
{
   const QString stack = "home/boiler service.max";
   QJsonObject answer = say("It cost $180");

   answer["sources"] = QJsonArray {
      QJsonObject {{"stack", stack}, {"page", 2}, {"quote", "only $20"}},
      QJsonObject {{"stack", stack}, {"page", 2}, {"quote", "$180"}},
      QJsonObject {{"stack", "made/up.max"}, {"page", 1}, {"quote", ""}}};

   Setup s({find("boiler", ""), read(stack, {2}), answer});

   s.asker->ask("What did it cost?");
   QCOMPARE(s.answer.sources.size(), 1);
   QCOMPARE(s.answer.sources[0].stack, stack);
   QCOMPARE(s.answer.sources[0].quote, QString());
}


void TestAsker::testView()
{
   const QString stack = "home/boiler service.max";
   Setup s({read(stack, {2}), say("It is for the boiler"), say("Yes"),
            say("No"), say("None"), say("Two")});
   Asker::View view;

   view.folder = "home";
   view.selected = QStringList(stack);
   view.page = 1;
   s.asker->setView(view);

   // it can be read at once, without a search
   s.asker->ask("What is this?");
   QCOMPARE(s.log, QStringList("read " + stack));
   QCOMPARE(s.answer.text, QString("It is for the boiler"));
   QVERIFY(s.prompts[0].contains("looking at the folder home, and has "
                                 "selected these stacks:\n- " + stack
                                 + "\nThey can see page 2 of it.\n"));

   // the top folder, or papers found, with nothing selected
   s.asker->setView(Asker::View {"", false, {}, -1});
   s.asker->ask("What is here?");
   QVERIFY(s.prompts.last().contains("looking at the top folder, with "
                                     "nothing selected"));
   s.asker->setView(Asker::View {"home", true, {}, -1});
   s.asker->ask("What are these?");
   QVERIFY(s.prompts.last().contains("looking at papers which were found"));
   QVERIFY(!s.prompts.last().contains("the folder home"));

   // what is left out is not mentioned, nor how much of it there is
   s.asker->setExcluded({"medical"});
   s.asker->setView(Asker::View {"medical", false,
                                 {"medical/blood test.max"}, 0});
   s.asker->ask("What is this?");
   QVERIFY(!s.prompts.last().contains("medical"));
   QVERIFY(!s.prompts.last().contains("selected these"));

   // only so many are named
   QStringList many;

   for (int i = 0; i < Asker::max_selected + 5; i++)
      many << QString("home/letter %1.max").arg(i);
   s.asker->setView(Asker::View {"home", false, many, 0});
   s.asker->ask("What are these?");
   QVERIFY(s.prompts.last().contains("- home/letter 99.max\nand 5 more\n"));
   QVERIFY(!s.prompts.last().contains("letter 100"));
   QVERIFY(!s.prompts.last().contains("They can see page"));
}


void TestAsker::testShow()
{
   const QString stack = "home/boiler service.max";
   QJsonObject reply = say("The boiler's papers");

   reply["show"] = QJsonArray {stack, "/" + stack, "home/no such.max"};

   Setup s({find("boiler", ""), reply, read(stack, {2}), say("$180"),
            read(stack, {2}), say("None")});

   // each is shown once, and only if a search found it
   s.asker->ask("Find papers about the boiler");
   QCOMPARE(s.answer.show, QStringList(stack));

   // it is told what it showed, and can read those
   s.asker->ask("What did these cost?");
   QVERIFY(s.prompts[2].contains("Your answer: The boiler's papers\n"
                                 "You showed them:\n- " + stack + "\n"));
   QCOMPARE(s.answer.text, QString("$180"));
   QCOMPARE(s.answer.read, QStringList(stack));
   QVERIFY(s.answer.show.isEmpty());

   // though they are not named or read once they have been left out
   s.asker->setExcluded({"home"});
   s.asker->ask("And these?");
   QCOMPARE(s.prompts.size(), 6);
   QVERIFY(!s.prompts[4].contains(stack));
   QVERIFY(!s.prompts[4].contains("Asked before"));
   QVERIFY(s.answer.read.isEmpty());
}


//! an answer which suggests changes, each a stack, a name and a folder
static QJsonObject suggest(const QString &answer,
                           const QList<QStringList> &changes)
{
   QJsonObject obj = say(answer);
   QJsonArray list;

   for (const QStringList &change : changes)
      list << QJsonObject {{"stack", change[0]}, {"name", change[1]},
                           {"folder", change[2]}};
   obj["changes"] = list;
   return obj;
}


//! changes as text, each with why it cannot be made, if so
static QStringList listed(const QList<Asker::Change> &changes)
{
   QStringList list;

   for (const Asker::Change &change : changes)
      list << change.stack + ">" + change.to
                 + (change.problem.isEmpty() ? "" : "!");
   return list;
}


void TestAsker::testChanges()
{
   const QString boiler = "home/boiler service.max";
   const QString scan = "home/scan1.max", photo = "home/photo_p1.jpg";
   const QStringList all {boiler, scan, photo};
   const QList<QJsonObject> replies {suggest("By what each is", {
               {boiler, "Service: 2024.max", ""}, {scan, "", "home/old/"},
               {photo, "Boiler", "/"}, {scan, "Twice", ""}})};
   Setup s(replies);

   s.source->_pages[scan] = QStringList("A letter");
   s.source->_pages[photo] = QStringList("");
   s.asker->setView(Asker::View {"home", false, all, -1});

   // not unless there is something to do it
   s.asker->ask("Tidy these up");
   QVERIFY(s.answer.changes.isEmpty());
   s.asker->setSuggest(true);
   s.backend->_replies << replies;
   s.prompts.clear();
   s.answers = 0;

   // a name is made fit for a file, and keeps its extension
   s.asker->ask("Tidy these up");
   QCOMPARE(s.prompts.size(), 1);
   QCOMPARE(s.answers, 1);
   QCOMPARE(listed(s.answer.changes),
            QStringList({boiler + ">home/Service 2024.max",
                         scan + ">home/old/scan1.max",
                         photo + ">Boiler.jpg"}));

   // it knows what it suggested, though not what they think of it
   s.backend->_replies << say("Yes");
   s.asker->ask("Are you sure?");
   QVERIFY(s.prompts.last().contains(
      "Your answer: By what each is\nYou suggested these changes:\n- "
      + boiler + " -> home/Service 2024.max\n- "));
   QVERIFY(s.prompts.last().contains("have not said yet"));

   // then what was done, and it can go on to what they are called now
   const QString now = "home/Service 2024.max";

   s.asker->changesDone(2, {{boiler, now, ""}});
   s.asker->stackMoved(boiler, now);
   QCOMPARE(s.log.last(), "moved " + boiler + "|" + now);
   s.asker->setView(Asker::View {"home", false, {}, -1});
   s.backend->_replies << suggest("Moved on", {{now, "", "medical"}});
   s.asker->ask("Put it in medical");
   QVERIFY(!s.prompts.last().contains("have not said yet"));
   QVERIFY(s.prompts.last().contains("They agreed, and these stacks are "
                "now:\n- " + boiler + " -> " + now + "\n\n"));
   QCOMPARE(listed(s.answer.changes),
            QStringList(now + ">medical/Service 2024.max"));
   s.asker->changesDone(s.answer.number, {});
   s.backend->_replies << say("Fine");
   s.asker->ask("No, leave it");
   QVERIFY(s.prompts.last().contains("They did not want these changes"));

   // it knows if they have been undone since
   s.asker->stackMoved(now, boiler);
   s.backend->_replies << say("Yes");
   s.asker->ask("Is it as it was?");
   QVERIFY(!s.prompts.last().contains(" -> " + now + "\n\n"));
   QVERIFY(s.prompts.last().contains("have undone them since, so each is "
                                     "where it was:\n- " + boiler + "\n\n"));
   s.asker->stackMoved(boiler, now);

   /* it is told once what is wrong with its changes, and the user sees only
      what it then says */
   const int asked = s.prompts.size(), answers = s.answers;
   const QList<QStringList> wrong {
      {scan, "", "nowhere"}, {photo, "", ""}, {now, "scan1", ""},
      {"home/no such.max", "a", ""}, {"medical/blood test.max", "", "home"}};

   s.asker->setView(Asker::View {"home", false, {scan, photo, now}, -1});
   s.backend->_replies << suggest("One", wrong) << suggest("Two", wrong);
   s.asker->ask("Tidy these up");
   QCOMPARE(s.prompts.size(), asked + 2);
   QCOMPARE(s.answers, answers + 1);
   QCOMPARE(s.answer.text, QString("Two"));

   const QString told = s.prompts.last();

   QVERIFY(told.contains("- " + scan + ": there is no folder nowhere\n"));
   QVERIFY(told.contains("- " + now + ": there is a stack called " + scan
                         + " already\n"));
   QVERIFY(told.contains("- home/no such.max: no search has found"));
   QVERIFY(told.contains("- medical/blood test.max: no search has found"));
   QCOMPARE(listed(s.answer.changes), QStringList({scan + ">nowhere/scan1.max!",
                                                   now + ">" + scan + "!"}));

   // two cannot have one name, nor can one go to a folder which is left out
   s.asker->setExcluded({"medical"});
   s.backend->_replies << suggest("One", {{scan, "same", ""},
                                          {now, "same", ""},
                                          {scan, "other", ""}})
                       << suggest("Two", {{scan, "", "medical"}});
   s.asker->ask("Tidy these up");
   QVERIFY(s.prompts.last().contains("called home/same.max already"));
   QCOMPARE(listed(s.answer.changes),
            QStringList(scan + ">medical/scan1.max!"));

   // it can look in a folder, and change what is there
   s.asker->setView(Asker::View {"home", false, {}, -1});
   s.asker->setExcluded({"medical", "home/old"});
   s.source->_folders << "empty";
   s.backend->_replies << QJsonObject {{"list", QJsonArray {
                                "home", "medical", "empty", "nowhere"}}}
                       << suggest("", {{scan, "Letter", ""}});
   s.asker->ask("Name what is in home");
   QVERIFY(s.prompts.last().contains("=== list: home ===\nStacks:\n- "));
   QVERIFY(s.prompts.last().contains("=== list: medical ===\n(there is no"));

   // one with nothing in it is there all the same
   QVERIFY(s.prompts.last().contains("=== list: empty ===\n(nothing"));
   QVERIFY(s.prompts.last().contains("=== list: nowhere ===\n(there is no"));
   QVERIFY(!s.prompts.last().contains("blood"));
   QCOMPARE(listed(s.answer.changes),
            QStringList(scan + ">home/Letter.max"));
   QVERIFY(!s.answer.text.isEmpty());
}


void TestAsker::testArrange()
{
   const QString batch = "home/batch.max", a = "home/a.max", b = "home/b.max";
   const QString print = "home/print.pdf", photo = "home/photo.jpg";
   auto part = [](int page, const char *name, const char *folder) {
      return QJsonObject {{"page", page}, {"name", name}, {"folder", folder}};
   };
   auto split = [&](const QJsonArray &parts) {
      return QJsonArray {QJsonObject {{"stack", batch}, {"parts", parts}}};
   };
   auto join = [](const QStringList &stacks, const char *name,
                  const char *folder) {
      return QJsonArray {QJsonObject {
         {"stacks", QJsonArray::fromStringList(stacks)}, {"name", name},
         {"folder", folder}}};
   };

   // all of it at once, though it has to read what it splits
   QJsonObject all {
      {"answer", "By what each is"},
      {"new_folders", QJsonArray {"tax/2026/", "home", "tax/20:27.", "tax"}},
      {"splits", split({part(1, "", ""), part(3, "Letter", "tax/2026"),
                        part(4, "", "tax/20:27.")})},
      {"joins", join({a, print}, "print", "")},
      {"changes", QJsonArray {QJsonObject {{"stack", photo}, {"name", "Me"},
                                           {"folder", "tax"}}}},
      {"trash", QJsonArray {b}}};
   Setup s({all});

   s.source->_pages[batch] = QStringList {"One", "Two", "Three", "Four"};
   for (const QString &stack : {a, b, print, photo})
      s.source->_pages[stack] = QStringList("Text");
   s.asker->setView(Asker::View {"home", false, s.source->_pages.keys(), -1});

   // nothing is suggested to something which cannot do it
   s.asker->ask("Tidy up");
   QCOMPARE(s.answers, 1);
   QVERIFY(s.answer.changes.isEmpty());
   s.asker->setSuggest(true);
   s.prompts.clear();
   s.backend->_replies << all << read(batch, {1, 2, 3, 4}) << all;
   s.asker->ask("Tidy up");
   QCOMPARE(s.answers, 2);
   QCOMPARE(s.prompts.size(), 3);
   QVERIFY(s.prompts[1].contains("- " + batch + ": read it before you split "
                                 "it\n"));

   // folders come first and the trash last, with names fit to be used
   QList<Asker::Change> changes = s.answer.changes;

   QCOMPARE(changes.size(), 6);
   for (const Asker::Change &change : changes)
      QCOMPARE(change.problem, QString());
   QCOMPARE(changes[0].kind, Asker::C_folder);
   QCOMPARE(changes[0].to, QString("tax/2026"));
   QCOMPARE(changes[1].to, QString("tax/2027"));
   QCOMPARE(changes[2].kind, Asker::C_join);
   QCOMPARE(changes[2].stack, a);
   QCOMPARE(changes[2].others, QStringList(print));
   QCOMPARE(changes[2].to, QString("home/print.max"));
   QCOMPARE(changes[3].kind, Asker::C_split);
   QCOMPARE(changes[3].to, batch);
   QCOMPARE(changes[3].pages, 4);
   QCOMPARE(changes[3].parts.size(), 2);
   QCOMPARE(changes[3].parts[0].page, 2);
   QCOMPARE(changes[3].parts[0].to, QString("tax/2026/Letter.max"));
   QCOMPARE(changes[3].parts[1].to, QString("tax/2027/batch page 4.max"));
   QCOMPARE(changes[4].kind, Asker::C_move);
   QCOMPARE(changes[4].to, QString("tax/Me.jpg"));
   QCOMPARE(changes[5].kind, Asker::C_trash);
   QCOMPARE(changes[5].stack, b);

   // it hears what was done
   changes[5].to = ".trash/b.max";
   s.source->_pages.remove(print);
   s.source->_folders << "tax" << "tax/2026" << "tax/2027";
   s.source->_pages["tax/2026/Letter.max"] = QStringList("Three");
   s.source->_pages["tax/2027/batch page 4.max"] = QStringList("Four");
   s.asker->changesDone(2, changes);
   s.asker->setView(Asker::View());
   s.backend->_replies << read("tax/2026/Letter.max", {1}) << say("Three");
   s.asker->ask("What does the letter say?");
   QVERIFY2(s.prompts.last().contains("--- page 1 ---\nThree"),
            qPrintable(s.prompts.last()));
   QVERIFY(s.prompts.last().contains(
      "these stacks are now:\n- a new folder, tax/2026\n"
      "- a new folder, tax/2027\n- " + a + ", with the pages of " + print
      + " added -> home/print.max\n- " + batch + ", split: from page 1 -> "
      + batch + "; from page 3 -> tax/2026/Letter.max; from page 4 -> "
      "tax/2027/batch page 4.max\n- " + photo + " -> tax/Me.jpg\n- " + b
      + " -> the trash\n"));

   // and what has been undone since, in the order that happens
   s.asker->stackMoved(".trash/b.max", b);
   s.source->_pages[print] = QStringList("Text");
   s.source->_folders.removeAll("tax/2027");
   s.source->_pages.remove("tax/2027/batch page 4.max");
   s.backend->_replies << say("Yes");
   s.asker->ask("Is it all there?");

   QString told = s.prompts.last().section("have undone them since", 1);

   QVERIFY(told.contains("- a new folder, tax/2027\n"));
   QVERIFY(told.contains("- " + a + ", with the pages of"));
   QVERIFY(told.contains("- " + b + " -> the trash\n"));
   QVERIFY(!told.contains("tax/2026\n"));

   // the letter is still there, so not all of the split has gone
   QVERIFY(!told.contains(", split: "));

   // one which has changed has to be read again before it is split
   s.asker->stackChanged(batch);
   s.asker->setView(Asker::View {"home", false, {batch}, -1});
   s.backend->_replies = {all, say("I cannot")};
   s.asker->ask("Split it");
   QVERIFY(s.prompts.last().contains("read it before you split it"));

   // what is wrong with one is said, and shown if it is not put right
   auto check = [&](QJsonObject bad, const QString &says, int count,
                    bool fine = false) {
      bad["answer"] = "Here";
      s.asker->setView(Asker::View {"home", false, {batch, a, b, print, photo},
                                    -1});
      s.backend->_replies = {read(batch, {1}), bad, bad};
      s.asker->ask("Tidy up");
      QVERIFY2(s.prompts.last().contains("- " + says),
               qPrintable(s.prompts.last()));
      QCOMPARE(s.answer.changes.size(), count);
      if (count)
         QCOMPARE(s.answer.changes.last().problem.isEmpty(), fine);
   };

   check({{"splits", split({part(1, "", ""), part(5, "x", "")})}},
         batch + ": this has 4 pages", 1);
   check({{"splits", split({part(2, "", ""), part(3, "x", "")})}},
         batch + ": this has 4 pages", 1);
   check({{"splits", split({part(1, "", ""), part(2, "x", ""),
                            part(3, "x", "")})}},
         batch + ": there is a stack called home/x.max already", 1);
   check({{"splits", split({part(1, "", ""), part(2, "x", "nowhere")})}},
         batch + ": there is no folder nowhere", 1);
   check({{"joins", join({photo, a}, "", "")}},
         photo + ": " + a + " is another type of file", 1);
   check({{"joins", join({a}, "", "")}}, a + ": a join needs two", 0);
   check({{"joins", join({a, b}, "", "")}, {"trash", QJsonArray {b}}},
         b + ": only one thing can be done to it", 1, true);
   check({{"trash", QJsonArray {"home/gone.max"}}},
         "home/gone.max: no search has found", 0);
   check({{"new_folders", QJsonArray {".."}}},
         "..: this folder cannot be made", 0);
   s.asker->setExcluded({"medical"});
   check({{"new_folders", QJsonArray {"medical/new"}}},
         "medical/new: this folder cannot be made", 0);
}


//! something to do to all the stacks in some folders, and to some others
static QJsonObject job(const QString &task, const QJsonArray &folders,
                       const QJsonArray &stacks = QJsonArray(),
                       bool selected = false)
{
   return {{"answer", ""}, {"job", QJsonObject {
      {"task", task}, {"folders", folders}, {"stacks", stacks},
      {"selected", selected}}}};
}


//! put some scans in an inbox, which are in order as 'scan 2', 'scan 10'
static void fillInbox(PaperSource *source, int count)
{
   source->_folders << "inbox";
   for (int i = 1; i <= count; i++)
      source->_pages[QString("inbox/scan %1.max").arg(i)]
            = QStringList {QString("Letter %1").arg(i), "Page two", "Three",
                           "Four"};
}


void TestAsker::testJob()
{
   const int batch = Asker::max_batch, count = batch * 2 + 3;
   const QString first = "inbox/scan 1.max", home = "home/boiler service.max";
   Setup s({job("File each by sender", {"inbox/"}),
            suggest("By sender", {{first, "Letter", "home"}})});
   QStringList steps;

   QObject::connect(s.asker, &Asker::step, s.asker,
                    [&](const QString &what) { steps << what; });
   fillInbox(s.source, count);
   s.source->_pages["inbox/old/deep.max"] = QStringList("Below");
   s.source->_pages[first][0] = QString(9000, 'x');
   s.asker->setSuggest(true);
   QCOMPARE(s.asker->nextOfJob().count, 0);

   // the first batch comes at once, with the start of each of its stacks
   s.asker->ask("Sort my inbox");
   QCOMPARE(s.answers, 1);
   QCOMPARE(s.prompts.size(), 2);
   QCOMPARE(s.answer.batch.first, 0);
   QCOMPARE(s.answer.batch.count, batch);
   QCOMPARE(s.answer.batch.total, count);
   QCOMPARE(s.answer.batch.left(), count - batch);
   QCOMPARE(listed(s.answer.changes),
            QStringList(first + ">home/Letter.max"));
   QVERIFY(steps.contains(QString("Looking at 1 to %1 of %2 stacks")
                             .arg(batch).arg(count)));

   QString prompt = s.prompts[1];

   QVERIFY(prompt.contains("The person asked: Sort my inbox\n"
                           "What you are to do: File each by sender\n"));
   QVERIFY(prompt.contains("\n- inbox/scan 2.max\n- inbox/scan 3.max\n"));
   QVERIFY(prompt.contains("=== read: inbox/scan 2.max (4 pages) ==="));
   QVERIFY(prompt.contains("Letter 2\n--- page 2 ---\nPage two\n"));
   QVERIFY(!prompt.contains("Four"));
   QVERIFY(!prompt.contains(QString("scan %1.max").arg(batch + 1)));
   QVERIFY(prompt.contains(QString(Asker::batch_page_chars, 'x')));
   QVERIFY(!prompt.contains(QString(Asker::batch_page_chars + 1, 'x')));

   // nothing more happens until it is wanted
   QCOMPARE(s.asker->nextOfJob().first, batch);
   QCOMPARE(s.asker->nextOfJob().count, batch);

   /* what is said meanwhile is for the rest too. It is a question like any
      other, which can be about what was just suggested */
   s.backend->_replies << suggest("Year first", {{first, "2024 Letter",
                                                  "home"}});
   s.asker->ask("Put the year first");
   QCOMPARE(s.answers, 2);
   QCOMPARE(s.answer.batch.count, 0);
   QCOMPARE(listed(s.answer.changes),
            QStringList(first + ">home/2024 Letter.max"));
   QVERIFY(s.prompts.last().contains(
      QString("Asked before: Sort my inbox (stacks 1 to %1 of %2)")
         .arg(batch).arg(count)));

   // it knows that there is more to come, so as not to start again
   QVERIFY(s.prompts.last().contains(QString("a job for them, with %1 of %2 "
      "stacks done: Sort my inbox").arg(batch).arg(count)));
   QVERIFY(s.prompts.last().contains("The last lot was:\n- " + first
                                     + "\n- inbox/scan 2.max\n"));
   QCOMPARE(s.asker->nextOfJob().first, batch);
   s.asker->changesDone(s.answer.number, s.answer.changes);

   // the next batch knows of that, and of what came of it
   s.backend->_replies << say("Nothing to do");
   s.asker->nextBatch();
   QCOMPARE(s.answers, 3);
   QCOMPARE(s.answer.batch.first, batch);
   prompt = s.prompts.last();
   QVERIFY(prompt.contains("What they have said since, the last of which "
                           "goes before the rest:\n- Put the year first\n"));
   QVERIFY(prompt.contains("They agreed"));
   QVERIFY(!prompt.contains("=== read: inbox/scan 2.max"));
   QVERIFY(prompt.contains(QString("=== read: inbox/scan %1.max")
                              .arg(batch + 1)));

   // the last has what is left, and none of the folder below
   s.backend->_replies << say("Nor here");
   s.asker->nextBatch();
   QCOMPARE(s.answer.batch.count, 3);
   QCOMPARE(s.answer.batch.left(), 0);
   QCOMPARE(s.asker->nextOfJob().count, 0);
   QVERIFY(!s.prompts.join(' ').contains("=== read: inbox/old"));

   // and then there is no more to do
   const int asked = s.prompts.size();

   s.asker->nextBatch();
   QCOMPARE(int(s.prompts.size()), asked);

   // it can be for those selected and others it knows of, each of them once
   s.asker->setView(Asker::View {"home", false, {home}, -1});
   s.backend->_replies << job("Name them", {}, {home, "medical/none.max"},
                              true)
                       << say("They are fine");
   s.asker->ask("Name these");
   QCOMPARE(s.answer.batch.count, 1);
   QCOMPARE(s.answer.batch.total, 1);
   QVERIFY(s.prompts.last().contains("- " + home + "\n\n"));

   // it is told if there are none, and that is not a job
   s.backend->_replies << job("Sort it", {"empty"}) << say("It is empty");
   s.asker->ask("Sort the empty folder");
   QVERIFY(!s.prompts.last().contains("a job for them"));
   QCOMPARE(s.answer.text, QString("It is empty"));
   QVERIFY(s.prompts.last().contains("there are no stacks there"));
   QCOMPARE(s.answer.batch.count, 0);
}


void TestAsker::testJobChanges()
{
   const int batch = Asker::max_batch, count = batch * 2;
   auto scan = [](int num) { return QString("inbox/scan %1.max").arg(num); };
   Setup s({job("Sort", {"inbox"}), say("Fine")});

   // without a way to change anything there is no job
   fillInbox(s.source, count);
   s.asker->ask("Sort my inbox");
   QCOMPARE(s.asker->nextOfJob().count, 0);
   s.asker->setSuggest(true);
   s.backend->_replies = {job("Sort", {"inbox"}), say("Fine")};
   s.asker->ask("Sort my inbox");
   QCOMPARE(s.asker->nextOfJob().first, batch);

   // a batch which fails is still the next one
   s.backend->_error = "No network";
   s.error.clear();
   s.asker->nextBatch();
   QCOMPARE(s.error, QString("No network"));
   QCOMPARE(s.asker->nextOfJob().first, batch);
   s.backend->_error.clear();

   // as is one which is given up on
   s.backend->_later = true;
   s.backend->_replies = {say("Too late")};
   s.asker->nextBatch();
   QVERIFY(s.asker->busy());
   s.asker->stop();
   QTest::qWait(10);
   QCOMPARE(s.asker->nextOfJob().first, batch);
   s.backend->_later = false;

   // one which is moved is still wanted, and one which has gone is not
   s.asker->stackMoved(scan(batch + 1), "home/moved.max");
   s.source->_pages.remove(scan(batch + 2));
   s.backend->_replies = {say("Fine")};
   s.asker->nextBatch();
   QCOMPARE(s.answer.batch.count, batch - 1);
   QCOMPARE(s.answer.batch.total, count - 1);
   QVERIFY(s.prompts.last().contains("- home/moved.max\n- "
                                     + scan(batch + 3)));
   QVERIFY(!s.prompts.last().contains("=== read: " + scan(batch + 2)));
   QCOMPARE(s.asker->nextOfJob().count, 0);

   // the rest may all go
   s.source->_pages.remove("home/moved.max");
   fillInbox(s.source, batch + 1);
   s.backend->_replies = {job("Sort", {"inbox"}), say("Fine")};
   s.asker->ask("Sort my inbox");
   const int more = s.asker->nextOfJob().count;
   QVERIFY(more > 0);
   for (const QString &stack : s.source->_pages.keys())
      if (stack.startsWith("inbox/"))
         s.source->_pages.remove(stack);
   s.error.clear();
   s.asker->nextBatch();
   QVERIFY(!s.error.isEmpty());
   QCOMPARE(s.asker->nextOfJob().count, 0);

   // it can be given up, and is if some of it may now be left out
   for (bool left_out : {false, true}) {
      fillInbox(s.source, count);
      s.backend->_replies = {job("Sort", {"inbox"}), say("Fine")};
      s.asker->ask("Sort my inbox");
      QCOMPARE(s.asker->nextOfJob().count, batch);
      if (left_out)
         s.asker->setExcluded({"inbox"});
      else
         s.asker->endJob();
      QCOMPARE(s.asker->nextOfJob().count, 0);
   }

   // nothing left out is looked at
   s.backend->_replies = {job("Sort", {"inbox"}), say("Nothing there")};
   s.asker->ask("Sort my inbox");
   QCOMPARE(s.answer.batch.count, 0);
   QVERIFY(!s.prompts.last().contains("inbox/scan"));
}


void TestAsker::testFollowOn()
{
   Setup s({say("In May 2024"), find("boiler", ""), say("In 2022")});

   s.asker->ask("When was it serviced?");
   s.asker->ask("  And before that? ");
   QCOMPARE(s.answers, 2);
   QVERIFY(s.prompts[1].contains("Asked before: When was it serviced?\n"
                                 "Your answer: In May 2024"));
   QVERIFY(s.prompts[1].contains("Question: And before that?\n"));
   QCOMPARE(s.answer.text, QString("In 2022"));

   // a blank question is not asked
   s.asker->ask("  ");
   QCOMPARE(s.prompts.size(), 3);
   QVERIFY(!s.asker->busy());

   // the reason for having no answer is given
   s.backend->_error = "not logged in";
   s.asker->ask("And now?");
   QCOMPARE(s.error, QString("not logged in"));
   QVERIFY(!s.asker->busy());
}


void TestAsker::testStop()
{
   Setup s({find("boiler", ""), say("The first"), say("The second")});

   // given up on while waiting for the model, whose reply is not used
   s.backend->_later = true;
   s.asker->ask("One?");
   QVERIFY(s.asker->busy());
   s.asker->stop();
   QVERIFY(!s.asker->busy());
   QTest::qWait(20);
   QCOMPARE(s.prompts.size(), 1);
   QCOMPARE(s.log, QStringList());

   // given up on by something which hears of a step
   Setup t({find("boiler", "boiler"), say("No")});

   connect(t.asker.data(), &Asker::step, t.asker.data(), &Asker::stop);
   t.asker->ask("Two?");
   QCOMPARE(t.answers, 0);
   QCOMPARE(t.log.size(), 1);
   QVERIFY(!t.asker->busy());

   // another can be asked at once
   t.asker->disconnect(SIGNAL(step(QString)));
   t.asker->ask("Three?");
   QCOMPARE(t.answers, 1);
}


void TestAsker::testLocalSource()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString root = tmp.path() + "/papers";
   QVERIFY(QDir().mkpath(root + "/home/old") && QDir().mkpath(root + "/.x"));
   QStringList files {"home/Boiler Service.max", "home/old/notes.max",
                      ".x/boiler gone.max"};

   for (const QString &file : files)
      QVERIFY(QFile::copy(testSrc + "/testfile.max", root + "/" + file));

   // the first has a word on two pages, and the second, which is old, another
   auto write = [&](const QString &dir, const QString &name, int page,
                    const QString &word) {
      Filemax max(root + dir, name, nullptr);
      OcrPage ocr;

      ocr.size = QSize(2000, 3000);
      ocr.words << OcrWord {QRect(100, 100, 400, 60), word, 90, 0, 0};
      return !max.load() && !max.putPageOcr(page, ocr) && !max.flush();
   };

   QVERIFY(write("/home/", "Boiler Service.max", 1, "carburettor"));
   QVERIFY(write("/home/", "Boiler Service.max", 2, "carburettor"));
   QVERIFY(write("/home/old/", "notes.max", 0, "invoice"));
   {
      QFile old(root + "/" + files[1]);

      QVERIFY(old.open(QIODevice::ReadWrite));
      QVERIFY(old.setFileTime(QDateTime(QDate(2009, 5, 17), QTime(9, 0)),
                              QFileDevice::FileModificationTime));
   }

   LocalAskSource source(root, [files] { return files; },
                         tmp.path() + "/ask.db");
   int engine_calls = 0;

   source.setEngine([&engine_calls](QImage &, OcrPage &page) {
      page.words << OcrWord {QRect(0, 0, 10, 10), "fresh", 90, 0, 0};
      engine_calls++;
      return QString();
   });
   if (!source.warning().isEmpty())
      {
      QSignalSpy synced(source.index(), &RepoIndex::synced);

      QVERIFY(synced.count() || synced.wait());
      }
   QCOMPARE(source.warning(), QString());
   QCOMPARE(source.folders(), QStringList({"home", "home/old"}));

   AskSource::Results results;
   auto found = [&results](const AskSource::Results &got) {
      QVERIFY2(got.error.isEmpty(), qPrintable(got.error));
      results = got;
   };
   QObject context;
   AskSource::Search search;

   // every word is wanted, in the name or its folders; the trash is not
   search.words = "home boiler";
   source.findNames(search, &context, found);
   QCOMPARE(results.hits.size(), 1);
   QCOMPARE(results.hits[0].stack, files[0]);
   QVERIFY(results.hits[0].about.contains("dated"));
   QVERIFY(!results.some);

   // failing that, those with the most words
   search.words = "home boiler nowhere";
   source.findNames(search, &context, found);
   QCOMPARE(results.hits.size(), 1);
   QCOMPARE(results.hits[0].stack, files[0]);
   QVERIFY(results.some);
   search.words = "boiler";
   search.folder = "home/old";
   source.findNames(search, &context, found);
   QCOMPARE(results.hits.size(), 0);
   search.folder.clear();

   // only files of the dates wanted
   search.words = "home";
   search.to = QDate(2020, 12, 31);
   source.findNames(search, &context, found);
   QCOMPARE(results.hits.size(), 1);
   QCOMPARE(results.hits[0].stack, files[1]);
   search.from = QDate(2021, 1, 1);
   search.to = QDate();
   source.findNames(search, &context, found);
   QCOMPARE(results.hits.size(), 1);
   QCOMPARE(results.hits[0].stack, files[0]);
   search.from = QDate();

   // the text on the pages, which may be on several
   auto text = [&](const QString &words) {
      search.words = words;
      source.findText(search, &context, found);
      return results.hits.size();
   };

   QCOMPARE(text("carburettor"), 1);
   QCOMPARE(results.hits[0].stack, files[0]);
   QCOMPARE(results.hits[0].pages.size(), 2);
   QVERIFY(results.hits[0].pages.contains(1));
   QVERIFY(results.hits[0].pages.contains(2));
   QVERIFY(!results.some && results.likes.isEmpty() && !results.more);
   search.to = QDate(2020, 12, 31);
   QCOMPARE(text("carburettor"), 0);
   search.to = QDate();

   // no page has both words, so each with one will do
   QCOMPARE(text("carburettor invoice"), 2);
   QVERIFY(results.some);

   // a word which is on no page may have been misread
   QCOMPARE(text("carbnrettor"), 1);
   QVERIFY(!results.some);
   QCOMPARE(results.likes.size(), 1);
   QCOMPARE(text("zeppelin"), 0);
   QVERIFY(results.likes.isEmpty());

   // a page with words is not read again, and one with none is
   QHash<int, QString> pages;
   int pagecount = -1;
   auto read = [&](const QHash<int, QString> &got, int count,
                   const QString &error) {
      QVERIFY2(error.isEmpty(), qPrintable(error));
      pages = got;
      pagecount = count;
   };

   source.readPages(files[0], {0, 1, 999}, &context, read);
   QTRY_VERIFY(pagecount >= 0);
   QVERIFY(pagecount > 1);
   QCOMPARE(pages.size(), 2);
   QCOMPARE(pages[0], QString("fresh"));
   QCOMPARE(pages[1], QString("carburettor"));
   QCOMPARE(engine_calls, 1);

   // the stack itself is left as it was
   Filemax max(root + "/home/", "Boiler Service.max", nullptr);
   OcrPage ocr;

   QVERIFY(!max.load());
   QVERIFY(!max.getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());

   // a folder need not have anything in it, but must be in the repository
   QVERIFY(QDir().mkpath(root + "/empty"));
   for (const char *folder : {"", "home", "home/old", "empty"})
      QVERIFY2(source.isFolder(folder), folder);
   for (const char *folder : {"..", ".x", "home/..", "/etc", "nowhere",
                              "home/Boiler Service.max"})
      QVERIFY2(!source.isFolder(folder), folder);

   // a stack which moves is soon found by its text where it now is
   QVERIFY(QFile::rename(root + "/" + files[1], root + "/empty/bill.max"));
   QCOMPARE(text("invoice"), 0);
   source.stackMoved(files[1], "empty/bill.max");
   QTRY_VERIFY(text("invoice") == 1
               && results.hits[0].stack == "empty/bill.max");
}


void TestAsker::testFacts()
{
   const QString stack = "home/boiler service.max";
   const QString secret = "medical/blood test.max";
   auto facts = [](const QString &which, const QString &amount) {
      return QJsonObject {{"stack", which}, {"type", "bill"},
                          {"from", "Warm Homes"}, {"date", "2024-05-03"},
                          {"period", ""}, {"amount", amount},
                          {"currency", "NZD"}, {"summary", "Yearly service"}};
   };
   QJsonObject look {{"find_facts", QJsonArray {
      QJsonObject {{"type", "bill"}, {"from", " Warm  Homes"},
                   {"words", ""}, {"folder", "/home/"},
                   {"date_from", "2024"}, {"date_to", "2024-5"},
                   {"min_amount", "100"}, {"max_amount", "lots"}},
      QJsonObject {{"folder", "home"}},
      QJsonObject {{"type", "bill"}, {"folder", "medical/old"}}}}};
   QJsonObject answer = say("It cost $180", stack, 2);

   answer["facts"] = QJsonArray {facts(stack, "180"), facts(stack, "180"),
                                 facts(secret, "1")};

   Setup s({look, look, read(stack, {1, 2}), answer});
   QStringList steps, kept;

   s.asker->setExcluded({"medical"});
   connect(s.asker.data(), &Asker::step, this,
           [&steps](const QString &what) { steps << what; });
   connect(s.asker.data(), &Asker::factsKept, this,
           [&](int number, const QString &which, const Docfacts &what,
               const QString &error) {
      QCOMPARE(number, s.answer.number);
      kept << which + "|" + what.toLine() + "|" + error;
   });
   s.asker->ask("How much?");
   QCOMPARE(s.error, QString());
   QCOMPARE(s.answers, 1);

   /* what makes no sense is dropped, and nothing is looked for if nothing is
      left, nor in a folder which is left out */
   QStringList looked = s.log.filter("facts ");
   QCOMPARE(looked.size(), 2);
   QCOMPARE(looked[0], QString("facts bill|Warm Homes||home|2024||100|"));
   QCOMPARE(steps[0], QString("Looked for papers of type 'bill', from 'Warm "
                              "Homes', dated 2024 or later, for 100 or more, "
                              "in home: 1 found"));
   QVERIFY(s.prompts[1].contains("- " + stack + " [bill, Warm Homes]\n"));
   QCOMPARE(s.prompts.last().count("[bill, Warm Homes]"), 1);
   QVERIFY(!s.prompts.join("").contains(secret));

   // facts are kept once, and only about a stack it was sent
   const QString line = "bill, Warm Homes, 2024-05-03, 180 NZD: Yearly "
                        "service";
   QCOMPARE(s.log.filter("keep "), QStringList("keep " + stack + "|" + line));
   QCOMPARE(kept, QStringList(stack + "|" + line + "|"));

   // an amount which is not on its pages is dropped, however it is written
   auto amount = [&](const QString &page, const QString &given) {
      Setup t({find("boiler", ""), read(stack, {1})});
      QJsonObject reply = say("Yes");

      reply["facts"] = QJsonArray {facts(stack, given)};
      t.backend->_replies << reply;
      t.source->_pages[stack] = QStringList(page);
      t.asker->ask("Boiler?");
      return t.log.last().contains(given + " NZD");
   };

   QVERIFY(amount("Total $1,184.20 due", "1184.20"));
   QVERIFY(amount("Total 1.184,20 due", "1184.2"));
   QVERIFY(amount("Total 1 184.20 due", "1184.20"));
   QVERIFY(amount("4 May 20 184.20 due", "184.20"));
   QVERIFY(amount("Total $184.00 due", "184"));
   QVERIFY(amount("Total $184 due", "184.00"));
   QVERIFY(amount("Refund -$184.20", "-184.20"));
   QVERIFY(!amount("Total $1,184.20 due", "184.20"));
   QVERIFY(!amount("Total $184.20 due", "184.26"));

   // nor are any kept about a stack whose first page was not read
   Setup u({find("boiler", ""), read(stack, {2}), answer});
   u.asker->ask("Boiler?");
   QCOMPARE(u.answers, 1);
   QCOMPARE(u.log.filter("keep "), QStringList());

   // or if the user does not want them, when it is not asked for them
   Setup v({find("boiler", ""), read(stack, {1}), answer});
   v.asker->setKeepFacts(false);
   v.asker->ask("Boiler?");
   QCOMPARE(v.answers, 1);
   QCOMPARE(v.log.filter("keep "), QStringList());

   // the details list what was kept, and why something could not be
   QJsonObject whole = read(stack, {1, 2});
   Setup w({whole, answer, whole, answer, whole, answer});
   AskPane window([&] { return w.asker.data(); }, "papers");

   auto details = [&](int num) {
      emit window.findChild<QTextBrowser *>("askLog")
         ->anchorClicked(QUrl(QString("details:%1").arg(num)));
   };

   window.ask("What about the boiler?");
   QVERIFY(!window.transcript().contains("Kept with the papers"));
   details(0);
   QVERIFY(window.transcript().contains("Kept with the papers"));
   QVERIFY(window.transcript().contains(stack + ": " + line));

   int before = window.transcript().count("Kept with the papers");
   w.source->_keep = false;
   window.ask("And the boiler?");
   details(1);
   QCOMPARE(window.transcript().count("Kept with the papers"), before);
   QCOMPARE(w.log.filter("keep ").size(), 2);
   w.source->_keep_error = "disk full";
   window.ask("Is that the boiler?");
   details(2);
   QCOMPARE(window.transcript().count("Kept with the papers"), before);
   QVERIFY(window.transcript().contains("Cannot keep facts with " + stack
                                        + ": disk full"));

   // it is on until turned off in the settings
   QSettings().remove("assistant");
   QVERIFY(Asker::keepFactsSetting());
   Asker::setKeepFactsSetting(false);
   QVERIFY(!Asker::keepFactsSetting());
   QSettings().remove("assistant");
}


void TestAsker::testKeepFacts()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString root = tmp.path() + "/papers";
   QVERIFY(QDir().mkpath(root + "/home"));
   QStringList files {"home/a.max", "home/b.max", "home/c.pdf"};

   // what is in the PDF does not matter, as it is not to be opened
   for (const QString &file : files)
      QVERIFY(QFile::copy(testSrc + "/testfile.max", root + "/" + file));

   const QDateTime old(QDate(2009, 5, 17), QTime(9, 0));
   QString error;

   for (const QString &file : files)
      {
      QVERIFY(QFile::setPermissions(root + "/" + file,
         QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup));
      QVERIFY(utilSetFileDate(root + "/" + file, old, &error));
      }

   auto read = [&root](const QString &file) {
      QFileInfo fi(root + "/" + file);
      Filemax max(fi.path() + "/", fi.fileName(), nullptr);
      Docfacts facts;

      if (max.load() || Docfacts::read(&max, facts))
         facts.summary = "cannot be read";
      return facts;
   };
   auto contents = [&root](const QString &file) {
      QFile f(root + "/" + file);

      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
   };

   LocalAskSource source(root, [files] { return files; },
                         tmp.path() + "/ask.db");
   if (!source.warning().isEmpty())
      {
      QSignalSpy synced(source.index(), &RepoIndex::synced);

      QVERIFY(synced.count() || synced.wait());
      }

   QStringList told, results;
   QObject context;
   Docfacts facts;

   facts.type = "bill";
   facts.from = "Warm Homes";
   facts.date = "2024-05-03";
   facts.amount = "180.00";
   source.setOnKept([&told](const QString &stack, const Docfacts &) {
      told << stack;
   });

   auto keep = [&](const QString &stack, const Docfacts &what) {
      int before = results.size();

      source.keepFacts(stack, what, &context,
                       [&](bool kept, const QString &error) {
         results << (kept ? "kept" : "left") + error;
      });
      return QTest::qWaitFor([&] { return results.size() > before; })
             ? results.last() : QString("no reply");
   };

   // the facts go in the file, which keeps its date and permissions
   QFileInfo was(root + "/" + files[0]);
   qint64 size = was.size();
   QFile::Permissions perms = was.permissions();

   QCOMPARE(keep(files[0], facts), QString("kept"));
   QCOMPARE(told, QStringList(files[0]));
   QCOMPARE(read(files[0]).toLine(), facts.toLine());

   QFileInfo now(root + "/" + files[0]);
   QCOMPARE(now.lastModified(), old);
   QCOMPARE(now.permissions(), perms);
   QVERIFY(now.size() != size);

   // and is found by them
   AskSource::Results found;
   FactsQuery query;

   query.from = "warm";
   query.dateTo = "2024";
   query.underDir = "home";
   auto look = [&] {
      source.findFacts(query, 5, &context,
                       [&found](const AskSource::Results &got) {
         found = got;
      });
      return found.hits.size();
   };
   QTRY_COMPARE(look(), 1);
   QCOMPARE(found.hits[0].stack, files[0]);
   QCOMPARE(found.hits[0].facts, facts.toLine());
   QVERIFY(!found.more && found.error.isEmpty());
   query.underDir = "elsewhere";
   QCOMPARE(look(), 0);

   // they are given with it however it is found
   AskSource::Search search;

   search.words = "home";
   source.findNames(search, &context,
                    [&found](const AskSource::Results &got) { found = got; });
   QCOMPARE(found.hits.size(), 3);
   for (const AskSource::Hit &hit : found.hits)
      QCOMPARE(hit.facts, hit.stack == files[0] ? facts.toLine() : QString());

   // facts which are there are not replaced
   QByteArray data = contents(files[0]);
   Docfacts other = facts;

   other.from = "Someone Else";
   QCOMPARE(keep(files[0], other), QString("left"));
   QCOMPARE(contents(files[0]), data);

   // a PDF is left alone, as is one which has gone
   data = contents(files[2]);
   QCOMPARE(keep(files[2], facts), QString("left"));
   QCOMPARE(contents(files[2]), data);
   QCOMPARE(keep("home/gone.max", facts), QString("left"));

   // one which is damaged is not touched, and there is a reason
   QFile bad(root + "/home/bad.max");

   QVERIFY(bad.open(QIODevice::WriteOnly) && bad.write("nonsense") == 8);
   bad.close();
   QVERIFY(keep("home/bad.max", facts).size() > 4);
   QCOMPARE(contents("home/bad.max"), QByteArray("nonsense"));

   /* where the copy cannot have the stack's group, the stack itself is
      changed, so that it is still the same file */
   auto inode = [&root](const QString &file) {
#ifdef _WIN32
      return QFileInfo::exists(root + "/" + file);
#else
      struct stat st;

      return ::stat(QFile::encodeName(root + "/" + file).constData(), &st)
             ? 0 : st.st_ino;
#endif
   };
   const QString shared = "home/shared.max";

   QVERIFY(QFile::copy(testSrc + "/testfile.max", root + "/" + shared));
   QVERIFY(utilSetFileDate(root + "/" + shared, old, &error));

   auto node = inode(shared);

   StackEdit::setGroupFails(true);

   QString shared_result = keep(shared, facts);

   StackEdit::setGroupFails(false);
   QCOMPARE(shared_result, QString("kept"));
   QCOMPARE(inode(shared), node);
   QCOMPARE(read(shared).toLine(), facts.toLine());
   QCOMPARE(QFileInfo(root + "/" + shared).lastModified(), old);

   // nothing is left behind
   QCOMPARE(QDir(root + "/home").entryList(QDir::Files | QDir::Hidden,
                                           QDir::Name),
            QStringList({"a.max", "b.max", "bad.max", "c.pdf",
                         "shared.max"}));

   // one which is open here is only changed by what has it open
   bool open = false;
   QStringList asked;

   source.setKeeper([&](const QString &path, const Docfacts &, bool &kept,
                        QString &) {
      asked << path;
      kept = open;
      return open;
   });
   data = contents(files[1]);
   open = true;
   QCOMPARE(keep(files[1], facts), QString("kept"));
   QCOMPARE(asked, QStringList(root + "/" + files[1]));
   QCOMPARE(contents(files[1]), data);

   // even if it is opened while the change is made ready
   int before = results.size();

   open = false;
   source.keepFacts(files[1], facts, &context,
                    [&](bool kept, const QString &) {
      results << (kept ? "kept" : "left");
   });
   open = true;
   QTRY_COMPARE(results.size(), before + 1);
   QCOMPARE(results.last(), QString("kept"));
   QCOMPARE(contents(files[1]), data);

   // a stack which changes meanwhile is left as it now is
   StackEdit edit(root + "/" + files[1], "test",
                  StackEdit::stampOf(root + "/" + files[1]));
   bool changed = false;

   QVERIFY2(edit.prepare([&facts](Filemax &max) {
               return Docfacts::write(&max, facts);
            }, &error), qPrintable(error));
   QVERIFY(utilSetFileDate(root + "/" + files[1], old.addDays(1), &error));
   QVERIFY(!edit.commit(&changed, &error));
   QVERIFY(changed);
   QCOMPARE(contents(files[1]), data);
}


void TestAsker::testGuide()
{
   QTemporaryDir tmp;
   QVERIFY(tmp.isValid());
   QString root = tmp.path() + "/papers";
   QVERIFY(QDir().mkpath(root));
   QStringList files {"bills/a.max", "bills/b.max", "bills/c.max",
                      "bills/d.max", "bills/e.max", "bills/f.max",
                      "medical/x.max", "top.max", ".trash/gone.max"};
   auto *source = new LocalAskSource(root, [files] { return files; },
                                     tmp.path() + "/ask.db");
   auto *backend = new ScriptedBackend;
   QStringList prompts;
   auto *asker = new Asker(std::unique_ptr<AssistantBackend>(backend),
                           std::unique_ptr<AskSource>(source));
   AskPane window([asker] { return asker; }, "papers");

   backend->_prompts = &prompts;
   asker->setExcluded({"medical"});

   // something from each folder comes first, and only so much of any
   QStringList examples = source->examples();
   QCOMPARE(examples.size(), 7);
   QVERIFY(examples.mid(0, 3).contains("bills/a.max"));
   QVERIFY(examples.mid(0, 3).contains("top.max"));
   QVERIFY(!examples.contains("bills/f.max"));

   // there are none to start with
   QVERIFY(source->guide().isEmpty());
   backend->_replies << say("Yes");
   window.ask("Well?");
   QVERIFY(!prompts.last().contains("has written about"));

   // ask for some, which leaves out the folder which is never looked in
   window.findChild<QPushButton *>("askGuide")->click();
   auto *dialog = window.findChild<QDialog *>("askGuideEdit");
   QVERIFY(dialog && dialog->isVisible());
   auto *edit = dialog->findChild<QPlainTextEdit *>("guideText");
   auto *draft = dialog->findChild<QPushButton *>("guideDraft");
   QVERIFY(edit && draft);
   edit->setPlainText("My own");
   backend->_replies << QJsonObject {{"notes", "Bills are by letter?"}};
   draft->click();
   QVERIFY(prompts.last().contains("- bills\n"));
   QVERIFY(prompts.last().contains("- bills/a.max\n"));
   QVERIFY(!prompts.last().contains("medical"));

   // it goes after what is there, and is kept only once saved
   QCOMPARE(edit->toPlainText(), QString("My own\n\nBills are by letter?"));
   QVERIFY(source->guide().isEmpty());
   dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)
      ->click();
   QVERIFY(!dialog->isVisible());
   QCOMPARE(source->guide(), QString("My own\n\nBills are by letter?"));

   // it goes with each question from then on
   backend->_replies << say("Yes");
   window.ask("And now?");
   QVERIFY(prompts.last().contains("has written about how their papers are "
                                   "filed:\nMy own\n\nBills are by letter?"));

   // and nothing is left behind once it is cleared
   QString error = "none";
   source->setGuide(" ", this, [&error](const QString &why) { error = why; });
   QCOMPARE(error, QString());
   QCOMPARE(QDir(root).entryList(QDir::Files | QDir::Hidden), QStringList());
}


void TestAsker::testSlowSource()
{
   const QString stack = "home/boiler service.max";
   Setup s({say("It cost $180", stack, 1, "")});
   QSignalSpy answered(s.asker.data(), &Asker::answered);
   QSignalSpy failed(s.asker.data(), &Asker::failed);

   // nothing is looked for, nor the model asked, until the source is ready
   s.source->_slow = true;
   s.asker->ask("What did the boiler cost?");
   QCOMPARE(s.log, QStringList("refresh"));
   QVERIFY(s.asker->busy());
   QVERIFY(s.prompts.isEmpty());
   s.source->_ready();
   QCOMPARE(answered.count(), 1);
   QVERIFY(s.log.contains("names boiler|"));

   // a question which is given up on goes no further
   s.log.clear();
   s.asker->ask("And the roof?");
   s.asker->stop();
   QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
   s.source->_ready();
   QCOMPARE(s.log, QStringList("refresh"));

   // if it cannot be asked, that is why there is no answer
   s.source->_refresh_error = "no route to it";
   s.asker->ask("And the roof?");
   s.source->_ready();
   QCOMPARE(failed.count(), 1);
   QCOMPARE(failed.last().first().toString(), QString("no route to it"));
   QVERIFY(!s.asker->busy());
   QCOMPARE(answered.count(), 1);
}


void TestAsker::testSlowGuide()
{
   Setup s({});
   AskPane pane([&] { return s.asker.data(); }, "papers");

   s.source->_guide = "Bills are by year";
   s.source->_slow = true;
   pane.editGuide();

   auto *dialog = pane.findChild<QDialog *>("askGuideEdit");
   QVERIFY(dialog);
   auto *edit = dialog->findChild<QPlainTextEdit *>("guideText");
   auto *save = dialog->findChild<QDialogButtonBox *>()
                   ->button(QDialogButtonBox::Save);

   // what is there cannot be lost by saving before it has come
   QVERIFY(!edit->isEnabled());
   QVERIFY(!save->isEnabled());
   s.source->_ready();
   QVERIFY(edit->isEnabled());
   QCOMPARE(edit->toPlainText(), QString("Bills are by year"));
   edit->appendPlainText("Letters are by sender");
   save->click();
   QVERIFY(!dialog->isVisible());
   QCOMPARE(s.source->_guide,
            QString("Bills are by year\nLetters are by sender"));

   // nor if it does not come at all
   QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
   s.source->_refresh_error = "gone";
   pane.editGuide();
   dialog = pane.findChild<QDialog *>("askGuideEdit");
   QVERIFY(dialog);
   s.source->_ready();
   QVERIFY(!dialog->findChild<QDialogButtonBox *>()
               ->button(QDialogButtonBox::Save)->isEnabled());
}


void TestAsker::testPane()
{
   const QString stack = "home/boiler service.max";
   Setup s({find("boiler", ""), read(stack, {2}),
            say("It cost <$200>\nin all", stack, 2, "total $180"),
            find("boiler", "")});
   int made = 0;
   AskPane pane([&] { made++; return s.asker.data(); }, "papers");
   QSignalSpy open(&pane, &AskPane::openPage);
   auto *log = pane.findChild<QTextBrowser *>("askLog");
   auto *question = pane.findChild<QLineEdit *>("askQuestion");
   auto *button = pane.findChild<QPushButton *>("askButton");

   QVERIFY(log && question && button);

   // it says what is sent, and does not start on the papers until it has to
   QVERIFY(pane.transcript().contains("are sent to the AI model"));
   QVERIFY(!pane.started());
   question->setText("What did the <boiler> cost?");
   button->click();

   QCOMPARE(made, 1);

   /* below the answer is only the name of the page it is from: the rest is
      listed when asked for */
   QVERIFY(pane.transcript().contains("in all\nboiler service, page 2\n"));
   QVERIFY(!pane.transcript().contains("total $180"));
   QVERIFY(!pane.transcript().contains("Read 1 page"));
   emit log->anchorClicked(QUrl("details:0"));

   // the question, the answer, where it is from and what was done, in order
   QString text = pane.transcript();
   int at = 0;

   for (const QString &part : {QString("What did the <boiler> cost?"),
                               QString("It cost <$200>"), QString("in all"),
                               stack + ", page 2: \"total $180\"",
                               QString("'boiler': 1 found"),
                               QString("Read 1 page of ") + stack})
      {
      int found = text.indexOf(part, at);

      QVERIFY2(found >= 0, qPrintable(part + " not in: " + text));
      at = found;
      }
   QVERIFY(question->text().isEmpty());
   emit log->anchorClicked(QUrl("details:0"));
   QVERIFY(!pane.transcript().contains("Read 1 page"));

   // its page opens from the link
   emit log->anchorClicked(QUrl("page:0"));
   QCOMPARE(open.count(), 1);
   QCOMPARE(open[0][0].toString(), stack);
   QCOMPARE(open[0][1].toInt(), 1);
   emit log->anchorClicked(QUrl("page:7"));
   emit log->anchorClicked(QUrl("details:7"));
   emit log->anchorClicked(QUrl("https://example.com/0"));
   QCOMPARE(open.count(), 1);

   // the user is told of what is left out, though the model is not
   QVERIFY(!pane.transcript().contains("Not looked in"));
   s.backend->_replies.prepend(say("There is none"));
   s.asker->setExcluded({"medical"});
   pane.ask("Any blood tests?");
   QVERIFY(pane.transcript().contains("Not looked in: medical"));
   QVERIFY(!s.prompts.last().contains("medical"));

   // the button gives up on a question being answered
   s.backend->_later = true;
   pane.ask("And this?");
   QCOMPARE(button->text(), QString("Stop"));
   button->click();
   QCOMPARE(button->text(), QString("Ask"));
   QVERIFY(pane.transcript().contains("Stopped"));
}


void TestAsker::testPaneWarning()
{
   Setup s({});
   AskPane pane([&] { return s.asker.data(); }, "papers");
   auto *status = pane.findChild<QLabel *>("askStatus");

   // how far it has got is kept up to date, until there is nothing to say
   s.source->_warning = "1 of 3";
   pane.present();
   QCOMPARE(status->text(), QString("1 of 3"));
   s.source->_warning = "2 of 3";
   QTRY_COMPARE(status->text(), QString("2 of 3"));
   s.source->_warning.clear();
   QTRY_COMPARE(status->text(), QString());
}


void TestAsker::testPaneShows()
{
   const QString boiler = "home/boiler service.max";
   const QString blood = "medical/blood test.max";
   QJsonObject found = say("Both papers"), two = say("Two of them", boiler);
   QJsonArray sources = two["sources"].toArray();

   found["show"] = QJsonArray {boiler, blood};
   sources << QJsonObject {{"stack", blood}, {"page", 1}, {"quote", ""}};
   two["sources"] = sources;

   Setup s({find("", "boiler"), found, find("", "boiler"), two});
   AskPane pane([&] { return s.asker.data(); }, "papers");
   QSignalSpy show(&pane, &AskPane::showStacks);
   QSignalSpy left(&pane, &AskPane::left);
   auto *log = pane.findChild<QTextBrowser *>("askLog");
   auto *question = pane.findChild<QLineEdit *>("askQuestion");
   int prepared = 0;

   QVERIFY(log && question);

   // the view goes with the question
   pane.setPrepare([&](Asker *asker) {
      prepared++;
      asker->setView(Asker::View {"medical", false, {}, -1});
   });

   // papers which are asked for are shown at once, and again from the link
   question->setText("Find the boiler's papers");
   QTest::keyClick(question, Qt::Key_Return);
   QCOMPARE(prepared, 1);
   QVERIFY(s.prompts[0].contains("looking at the folder medical"));
   QCOMPARE(show.count(), 1);
   QCOMPARE(show[0][0].toStringList(), QStringList({boiler, blood}));
   QCOMPARE(show[0][1].toString(), QString("Find the boiler's papers"));
   QCOMPARE(show[0][2].toBool(), false);
   QVERIFY(pane.transcript().contains("Show the 2 stacks found"));
   emit log->anchorClicked(QUrl("stacks:0"));
   QCOMPARE(show.count(), 2);
   QCOMPARE(show[1][0], show[0][0]);
   QCOMPARE(show[1][2].toBool(), true);

   // those which an answer comes from are shown only from the link
   pane.ask("How many are there?");
   QCOMPARE(prepared, 2);
   QCOMPARE(show.count(), 2);
   QVERIFY(pane.transcript().contains("Show these stacks"));
   emit log->anchorClicked(QUrl("stacks:1"));
   QCOMPARE(show.count(), 3);
   QCOMPARE(show[2][0].toStringList(), QStringList({boiler, blood}));
   emit log->anchorClicked(QUrl("stacks:9"));
   QCOMPARE(show.count(), 3);

   // only a few pages are named, with the folder where the name is not enough
   QJsonObject many = say("Six");

   sources = QJsonArray();
   for (int i = 1; i <= 6; i++) {
      QString stack = QString("bills/%1/power.max").arg(i);

      s.source->_pages[stack] = QStringList("boiler");
      sources << QJsonObject {{"stack", stack}, {"page", 1}, {"quote", ""}};
   }
   many["sources"] = sources;
   s.backend->_replies << find("", "boiler") << many;
   pane.ask("Which bills are there?");
   QVERIFY2(pane.transcript().contains("1/power, page 1"),
            qPrintable(pane.transcript()));
   QVERIFY(pane.transcript().contains("4/power, page 1 and 2 more"));
   QVERIFY(!pane.transcript().contains("5/power"));

   // Escape goes back to the papers
   QTest::keyClick(question, Qt::Key_Escape);
   QCOMPARE(left.count(), 1);
}


void TestAsker::testPaneChanges()
{
   const QString boiler = "home/boiler service.max";
   const QString scan = "home/scan1.max", other = "home/scan2.max";
   Setup s({suggest("By year", {{boiler, "", "medical"}, {scan, "", "medical"},
                                {other, "", "medical"}})});

   s.source->_pages[scan] = QStringList("A letter");
   s.source->_pages[other] = QStringList("Another");

   AskPane pane([&] { return s.asker.data(); }, "papers");
   auto *offer = pane.findChild<QFrame *>("askChanges");
   auto *list = pane.findChild<QListWidget *>("askChangeList");
   auto *do_it = pane.findChild<QPushButton *>("askDoIt");
   auto *cancel = pane.findChild<QPushButton *>("askCancel");
   auto *log = pane.findChild<QTextBrowser *>("askLog");
   QSignalSpy open(&pane, &AskPane::openPage);
   QSignalSpy show(&pane, &AskPane::showStacks);
   QList<QStringList> made;
   QString error;
   int most = 9;

   QVERIFY(offer && list && do_it && cancel && log);
   pane.setPrepare([&](Asker *asker) {
      asker->setView(Asker::View {"home", false, s.source->_pages.keys(), -1});
   });
   pane.setChanger(atOnce([&](QList<Asker::Change> &changes) {
      changes = changes.mid(0, most);
      made << listed(changes);

      // as the desktop does, while it is at it
      for (const Asker::Change &change : changes)
         pane.stackMoved(change.stack, change.to);
      return error;
   }));
   pane.resize(300, 600);
   pane.show();
   QVERIFY(offer->isHidden());

   // what is the same for all is only said once
   pane.ask("File these");
   QVERIFY(!offer->isHidden());
   QCOMPARE(offer->findChild<QLabel *>()->text(),
            QString("Move to medical?"));
   QCOMPARE(list->count(), 3);
   QCOMPARE(list->item(0)->text(), QString("boiler service"));
   QCOMPARE(do_it->text(), QString("Do it (3)"));
   QVERIFY(made.isEmpty());

   // each can be looked at
   emit list->itemActivated(list->item(1));
   QCOMPARE(open.count(), 1);
   QCOMPARE(open[0][0].toString(), scan);

   // if this is not the time, the list stays
   most = 0;
   error = "Not now";
   do_it->click();
   QVERIFY(!offer->isHidden());
   QCOMPARE(pane.findChild<QLabel *>("askStatus")->text(), error);
   QCOMPARE(list->count(), 3);

   // only what is ticked is done, and it says what was
   most = 9;
   error.clear();
   made.clear();
   list->item(1)->setCheckState(Qt::Unchecked);
   QCOMPARE(do_it->text(), QString("Do it (2)"));
   do_it->click();
   QCOMPARE(made, QList<QStringList>({
      {boiler + ">medical/boiler service.max",
       other + ">medical/scan2.max"}}));
   QVERIFY(offer->isHidden());
   QVERIFY(pane.transcript().contains("By year\nDone for 2 stacks. Edit > "
                                      "Undo puts this back. Show them"));
   emit log->anchorClicked(QUrl("stacks:0"));
   QCOMPARE(show.last()[0].toStringList(),
            QStringList({"medical/boiler service.max", "medical/scan2.max"}));
   QCOMPARE(show.last()[1].toString(), QString("File these"));

   // the links follow if it is undone
   pane.stackMoved("medical/scan2.max", other);
   emit log->anchorClicked(QUrl("stacks:0"));
   QCOMPARE(show.last()[0].toStringList(),
            QStringList({"medical/boiler service.max", other}));

   // the model hears what was done, and what is wrong is not offered
   s.backend->_replies << suggest("One", {{scan, "Letter", ""},
                                          {other, "", "gone"}})
                       << suggest("Two", {{scan, "Letter", ""},
                                          {other, "", "gone"}});
   made.clear();
   pane.ask("Name them");
   QVERIFY(s.prompts.last().contains("stacks are now:\n- " + boiler));
   QCOMPARE(list->item(0)->text(), QString("scan1 \u2192 Letter"));
   QCOMPARE(list->item(1)->text(),
            QString("scan2 \u2192 gone (there is no folder gone)"));
   QVERIFY(!(list->item(1)->flags() & Qt::ItemIsEnabled));
   QCOMPARE(do_it->text(), QString("Do it (1)"));

   // nor is one which has moved since
   pane.stackMoved(scan, "home/mine.max");
   QCOMPARE(list->item(0)->text(),
            QString("scan1 \u2192 Letter (changed since)"));
   QVERIFY(!do_it->isEnabled());
   cancel->click();
   QVERIFY(offer->isHidden());
   QVERIFY(made.isEmpty());
   QVERIFY(pane.transcript().contains("Two\nNothing was changed."));

   // newer changes take the place of older ones; Return does not agree to them
   s.backend->_replies << suggest("Three", {{other, "First", ""}})
                       << suggest("Four", {{other, "Second", "medical"}});
   pane.ask("Name it");
   QCOMPARE(offer->findChild<QLabel *>()->text(), QString("Rename this?"));
   QCOMPARE(do_it->text(), QString("Do it"));
   QTest::keyClick(pane.findChild<QLineEdit *>("askQuestion"),
                   Qt::Key_Return);
   QVERIFY(made.isEmpty());
   pane.ask("Not that");
   QVERIFY(s.prompts.last().contains("have not said yet"));
   QCOMPARE(list->count(), 1);
   QCOMPARE(offer->findChild<QLabel *>()->text(),
            QString("Move to medical with this name?"));
   QCOMPARE(list->item(0)->text(), QString("scan2 \u2192 Second"));
   QVERIFY(pane.transcript().contains("Three\nNothing was changed."));
   do_it->click();
   QCOMPARE(made, QList<QStringList>({{other + ">medical/Second.max"}}));
   QVERIFY(pane.transcript().contains("Four\nDone. Edit > Undo puts this "
                                      "back. Show it"));
}


void TestAsker::testPaneArrange()
{
   const QString batch = "home/batch.max", a = "home/a.max", b = "home/b.max";
   auto part = [](int page, const char *name, const char *folder) {
      return QJsonObject {{"page", page}, {"name", name}, {"folder", folder}};
   };
   const QJsonObject splits {{"stack", batch}, {"parts", QJsonArray {
      part(1, "", ""), part(3, "Letter", "tax"), part(4, "Card", "")}}};
   const QJsonObject all {
      {"answer", "By what each is"},
      {"new_folders", QJsonArray {"tax", "pets"}},
      {"splits", QJsonArray {splits}},
      {"changes", QJsonArray {QJsonObject {{"stack", a}, {"name", "Vet"},
                                           {"folder", "pets"}}}},
      {"trash", QJsonArray {b}}};
   Setup s({read(batch, {1}), all});

   s.source->_pages[batch] = QStringList {"One", "Two", "Three", "Four"};
   s.source->_pages[a] = s.source->_pages[b] = QStringList("Text");

   AskPane pane([&] { return s.asker.data(); }, "papers");
   auto *offer = pane.findChild<QFrame *>("askChanges");
   auto *list = pane.findChild<QListWidget *>("askChangeList");
   auto *do_it = pane.findChild<QPushButton *>("askDoIt");
   QSignalSpy open(&pane, &AskPane::openPage);
   QSignalSpy show(&pane, &AskPane::showStacks);
   QList<Asker::Change> made;

   pane.setPrepare([&](Asker *asker) {
      asker->setView(Asker::View {"home", false, {batch, a, b}, -1});
   });
   pane.setChanger(atOnce([&](QList<Asker::Change> &changes) {
      made = changes;
      return QString();
   }));
   pane.show();
   pane.ask("Tidy up");
   QVERIFY(!offer->isHidden());
   QCOMPARE(offer->findChild<QLabel *>()->text(),
            QString("Make these changes?"));
   QCOMPARE(list->count(), 5);
   QCOMPARE(list->item(0)->text(), QString("New folder tax"));
   QCOMPARE(list->item(2)->text(),
            QString("batch \u2192 3 stacks\n   pages 1-2: batch\n"
                    "   page 3: Letter, in tax\n   page 4: Card"));
   QCOMPARE(list->item(3)->text(), QString("a \u2192 Vet, in pets"));
   QCOMPARE(list->item(4)->text(), QString("b \u2192 the trash"));
   QCOMPARE(do_it->text(), QString("Do it (5)"));

   // a folder has no page to look at
   emit list->itemActivated(list->item(0));
   QCOMPARE(open.count(), 0);
   emit list->itemActivated(list->item(4));
   QCOMPARE(open[0][0].toString(), b);

   // without its folder a stack has nowhere to go, and the other way about
   auto ticks = [&] {
      QString str;

      for (int i = 0; i < list->count(); i++)
         str += list->item(i)->checkState() == Qt::Checked ? 'x' : '-';
      return str;
   };

   list->item(0)->setCheckState(Qt::Unchecked);
   QCOMPARE(ticks(), QString("-x-xx"));
   list->item(1)->setCheckState(Qt::Unchecked);
   QCOMPARE(ticks(), QString("----x"));
   QCOMPARE(do_it->text(), QString("Do it (1)"));
   list->item(2)->setCheckState(Qt::Checked);
   QCOMPARE(ticks(), QString("x-x-x"));

   // a folder can be made with nothing to go in it
   list->item(1)->setCheckState(Qt::Checked);
   QCOMPARE(ticks(), QString("xxx-x"));
   list->item(3)->setCheckState(Qt::Checked);
   list->item(3)->setCheckState(Qt::Unchecked);
   QCOMPARE(ticks(), QString("xxx-x"));

   // what is shown afterwards is each part, but not what was thrown away
   do_it->click();
   QCOMPARE(made.size(), 4);
   QVERIFY(offer->isHidden());
   QVERIFY(pane.transcript().contains("Done. Edit > Undo puts this back. "
                                      "Show them"));
   emit pane.findChild<QTextBrowser *>("askLog")
      ->anchorClicked(QUrl("stacks:0"));
   QCOMPARE(show.last()[0].toStringList(),
            QStringList({batch, "tax/Letter.max", "home/Card.max"}));

   // the title says what they all are
   auto offered = [&](const QString &title, const QStringList &lines) {
      QStringList got;

      QCOMPARE(offer->findChild<QLabel *>()->text(), title);
      for (int i = 0; i < list->count(); i++)
         got << list->item(i)->text();
      QCOMPARE(got, lines);
   };

   s.backend->_replies = {QJsonObject {{"trash", QJsonArray {a, b}}},
      QJsonObject {{"new_folders", QJsonArray {"tax/2026"}}},
      QJsonObject {{"joins", QJsonArray {QJsonObject {
         {"stacks", QJsonArray {a, b}}, {"name", "Both"},
         {"folder", "medical"}}}}}};
   pane.ask("Delete them");
   offered("Move to the trash?", {"a", "b"});
   pane.ask("Make one for tax");
   offered("Make this folder?", {"tax/2026"});
   do_it->click();

   // there is nothing in it to show
   const QString said = pane.transcript().section("Make one for tax", 1);

   QVERIFY(said.contains("Done. Edit > Undo puts this back."));
   QVERIFY2(!said.contains("Show"), qPrintable(said));
   pane.ask("Put them together");
   offered("Put these together?", {"a + b \u2192 Both, in medical"});

   // either of them may move meanwhile
   pane.stackMoved(b, "medical/b.max");
   QVERIFY(list->item(0)->text().endsWith("(changed since)"));
   QVERIFY(!do_it->isEnabled());
}


void TestAsker::testPaneJob()
{
   const int batch = Asker::max_batch, count = batch * 3 + 1;
   auto scan = [](int num) { return QString("inbox/scan %1.max").arg(num); };
   auto file = [&](int num) {
      return suggest("By sender", {{scan(num), "", "home"},
                                   {scan(num + 1), "", "home"}});
   };
   Setup s({job("Sort", {"inbox"}), file(1)});

   fillInbox(s.source, count);

   AskPane pane([&] { return s.asker.data(); }, "papers");
   auto *bar = pane.findChild<QFrame *>("askJob");
   auto *offer = pane.findChild<QFrame *>("askChanges");
   auto *list = pane.findChild<QListWidget *>("askChangeList");
   auto *do_it = pane.findChild<QPushButton *>("askDoIt");
   auto *cancel = pane.findChild<QPushButton *>("askCancel");
   auto *next = pane.findChild<QPushButton *>("askNext");
   auto *finish = pane.findChild<QPushButton *>("askFinish");
   auto *ask = pane.findChild<QPushButton *>("askButton");
   QList<QStringList> made;
   QStringList excluded;
   QString error;

   QVERIFY(bar && offer && list && do_it && cancel && next && finish && ask);
   pane.setPrepare([&](Asker *asker) { asker->setExcluded(excluded); });
   pane.setChanger(atOnce([&](QList<Asker::Change> &changes) {
      made << listed(changes);
      for (const Asker::Change &change : changes)
         pane.stackMoved(change.stack, change.to);
      return error;
   }));
   pane.resize(300, 600);
   pane.show();
   QVERIFY(bar->isHidden());

   // the first batch is there at once, and nothing goes on by itself
   pane.ask("Sort my inbox");
   QVERIFY(!bar->isHidden());
   QVERIFY(!offer->isHidden());
   QCOMPARE(bar->findChild<QLabel *>()->text(),
            QString("%1 of %2 stacks looked at").arg(batch).arg(count));
   QCOMPARE(next->text(), QString("Next %1").arg(batch));
   QCOMPARE(do_it->text(), QString("Do it and go on (2)"));
   QVERIFY(pane.transcript().contains(QString("Stacks 1 to %1 of %2")
                                         .arg(batch).arg(count)));
   QTest::qWait(10);
   QCOMPARE(s.prompts.size(), 2);

   // doing them goes on to the next, with what is ticked
   s.backend->_replies = {file(batch + 1)};
   list->item(1)->setCheckState(Qt::Unchecked);
   do_it->click();
   QCOMPARE(made.size(), 1);
   QCOMPARE(made[0], QStringList(scan(1) + ">home/scan 1.max"));
   QCOMPARE(s.prompts.size(), 3);
   QVERIFY(!offer->isHidden());
   QVERIFY(list->item(0)->text().startsWith(QString("scan %1")
                                               .arg(batch + 1)));
   QVERIFY(pane.transcript().contains(QString("Stacks %1 to %2 of %3")
                 .arg(batch + 1).arg(batch * 2).arg(count)));

   // without them it waits, for something to be said or to go on
   cancel->click();
   QVERIFY(offer->isHidden());
   QVERIFY(!bar->isHidden());
   QCOMPARE(s.prompts.size(), 3);
   QCOMPARE(made.size(), 1);

   // a batch which fails can be tried again, and stopped
   s.backend->_error = "No network";
   next->click();
   QVERIFY(pane.transcript().contains("No network"));
   QVERIFY(!bar->isHidden());
   s.backend->_error.clear();
   s.backend->_later = true;
   s.backend->_replies = {file(1)};
   next->click();
   QVERIFY(bar->isHidden());
   ask->click();
   QVERIFY(!bar->isHidden());
   QCOMPARE(bar->findChild<QLabel *>()->text(),
            QString("%1 of %2 stacks looked at").arg(batch * 2).arg(count));
   s.backend->_later = false;

   // if something goes wrong with the changes, it does not go on
   s.backend->_replies = {file(batch * 2 + 1)};
   next->click();
   QCOMPARE(next->text(), QString("Next 1"));
   error = "One is locked";
   do_it->click();
   QCOMPARE(made.size(), 2);
   QVERIFY(offer->isHidden());
   QCOMPARE(next->text(), QString("Next 1"));
   error.clear();

   // with the last, it is over
   const int last = count;

   s.backend->_replies = {suggest("Last", {{scan(last), "", "home"}})};
   next->click();
   QVERIFY(bar->isHidden());
   QCOMPARE(do_it->text(), QString("Do it"));
   QVERIFY(pane.transcript().contains(QString("the last of the %1 stacks")
                                         .arg(count)));

   const int asked = s.prompts.size();

   do_it->click();
   QCOMPARE(made.size(), 3);
   QCOMPARE(int(s.prompts.size()), asked);

   // a batch which needs nothing is passed over, but only so many of them
   s.source->_pages.clear();
   fillInbox(s.source, batch * (AskPane::max_passed + 3));
   s.backend->_replies = {job("Name", {"inbox"})};
   for (int i = 0; i < AskPane::max_passed + 3; i++)
      s.backend->_replies << say("These are fine");
   pane.ask("Name those with no name");
   QTRY_COMPARE(int(s.prompts.size()), asked + 1 + AskPane::max_passed);
   QTest::qWait(20);
   QCOMPARE(int(s.prompts.size()), asked + 1 + AskPane::max_passed);
   QVERIFY(!bar->isHidden());

   // the rest can be left, and what is listed can still be done
   s.backend->_replies = {suggest("One", {
      {scan(batch * AskPane::max_passed + 1), "", "home"}})};
   next->click();
   QCOMPARE(do_it->text(), QString("Do it and go on"));
   finish->click();
   QVERIFY(bar->isHidden());
   QVERIFY(!offer->isHidden());
   QCOMPARE(do_it->text(), QString("Do it"));

   // it is over if the settings now leave it out
   s.backend->_replies = {job("Sort", {"inbox"}), file(3)};
   pane.ask("Sort my inbox");
   QVERIFY(!bar->isHidden());
   excluded << "inbox";

   const int before = s.prompts.size();

   next->click();
   QVERIFY(bar->isHidden());
   QCOMPARE(int(s.prompts.size()), before);
}
