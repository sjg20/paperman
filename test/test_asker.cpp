#include <QtTest/QtTest>
#include <QJsonArray>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBrowser>

#include "../askwindow.h"
#include "../filemax.h"
#include "../localasksource.h"
#include "../ocrpage.h"
#include "../repoindex.h"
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
   QStringList folders() override { return {"home", "medical", "home/old"}; }

   void findNames(const QString &words, const QString &folder, int max,
                  QObject *, Found found) override
   {
      QList<Hit> hits;

      *_log << "names " + words + "|" + folder;
      for (const QString &stack : _pages.keys())
         if (stack.contains(words, Qt::CaseInsensitive))
            hits << Hit {stack, -1, "file dated 1 Mar 2024"};
      found(hits.mid(0, max), hits.size(), QString());
   }

   void findText(const QString &words, const QString &folder, int max,
                 QObject *, Found found) override
   {
      QList<Hit> hits;

      *_log << "text " + words + "|" + folder;
      for (auto it = _pages.begin(); it != _pages.end(); ++it)
         for (int i = 0; i < it->size(); i++)
            if (it->at(i).contains(words, Qt::CaseInsensitive))
               hits << Hit {it.key(), i, it->at(i)};
      found(hits.mid(0, max), hits.size(), QString());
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

   QStringList *_log = nullptr;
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


void TestAsker::testRounds()
{
   const QString stack = "home/boiler service.max";
   Setup s({find("boiler", "serviced"), read(stack, {2, 9}),
            say("On 3 May 2024, for $180", stack, 2, "Total $180")});

   s.asker->ask("When was the boiler serviced?");
   QCOMPARE(s.answers, 1);
   QVERIFY(!s.asker->busy());
   QCOMPARE(s.log, QStringList({"names boiler|", "text serviced|",
                                "read " + stack}));

   // it starts with the question and the folders, and nothing found
   QCOMPARE(s.prompts.size(), 3);
   QVERIFY(s.prompts[0].contains("Question: When was the boiler serviced?"));
   QVERIFY(s.prompts[0].contains("- home/old\n"));
   QVERIFY(!s.prompts[0].contains("boiler service.max"));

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

   // the search of everything is made, but not the ones in that folder
   QCOMPARE(s.log, QStringList({"text boiler|"}));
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
      QString(Asker::max_page_chars, 'a') + "ZZZ", "second"};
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

   // the first has words on its second page
   {
      Filemax max(root + "/home/", "Boiler Service.max", nullptr);
      OcrPage ocr;

      QVERIFY(!max.load());
      ocr.size = QSize(2000, 3000);
      ocr.words << OcrWord {QRect(100, 100, 400, 60), "carburettor", 90, 0,
                            0};
      QVERIFY(!max.putPageOcr(1, ocr));
      QVERIFY(!max.flush());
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

   QList<AskSource::Hit> hits;
   auto found = [&hits](const QList<AskSource::Hit> &got, int,
                        const QString &error) {
      QVERIFY2(error.isEmpty(), qPrintable(error));
      hits = got;
   };
   QObject context;

   // every word is wanted, in the name or its folders; the trash is not
   source.findNames("home boiler", "", 10, &context, found);
   QCOMPARE(hits.size(), 1);
   QCOMPARE(hits[0].stack, files[0]);
   QVERIFY(hits[0].about.contains("dated"));
   source.findNames("boiler", "home/old", 10, &context, found);
   QCOMPARE(hits.size(), 0);

   source.findText("carburettor", "", 10, &context, found);
   QCOMPARE(hits.size(), 1);
   QCOMPARE(hits[0].stack, files[0]);
   QCOMPARE(hits[0].page, 1);
   QCOMPARE(hits[0].about, QString("carburettor"));

   // a page with words is not read again, and one with none is
   QHash<int, QString> text;
   int pagecount = -1;
   auto read = [&](const QHash<int, QString> &got, int count,
                   const QString &error) {
      QVERIFY2(error.isEmpty(), qPrintable(error));
      text = got;
      pagecount = count;
   };

   source.readPages(files[0], {0, 1, 999}, &context, read);
   QTRY_VERIFY(pagecount >= 0);
   QVERIFY(pagecount > 1);
   QCOMPARE(text.size(), 2);
   QCOMPARE(text[0], QString("fresh"));
   QCOMPARE(text[1], QString("carburettor"));
   QCOMPARE(engine_calls, 1);

   // the stack itself is left as it was
   Filemax max(root + "/home/", "Boiler Service.max", nullptr);
   OcrPage ocr;

   QVERIFY(!max.load());
   QVERIFY(!max.getPageOcr(0, ocr));
   QVERIFY(ocr.isEmpty());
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
   AskWindow window(asker, "papers");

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
   QCOMPARE(source->setGuide(" "), QString());
   QCOMPARE(QDir(root).entryList(QDir::Files | QDir::Hidden), QStringList());
}


void TestAsker::testWindow()
{
   const QString stack = "home/boiler service.max";
   Setup s({find("boiler", ""), read(stack, {2}),
            say("It cost <$200>\nin all", stack, 2, "total $180"),
            find("boiler", "")});
   AskWindow window(s.asker, "papers");
   QSignalSpy open(&window, &AskWindow::openPage);
   auto *log = window.findChild<QTextBrowser *>("askLog");
   auto *question = window.findChild<QLineEdit *>("askQuestion");
   auto *button = window.findChild<QPushButton *>("askButton");

   QVERIFY(log && question && button);
   question->setText("What did the <boiler> cost?");
   button->click();

   // what was done is listed only when asked for
   QVERIFY(!window.transcript().contains("Read 1 page"));
   emit log->anchorClicked(QUrl("steps:0"));

   // the question, the answer, where it is from and what was done, in order
   QString text = window.transcript();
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
   emit log->anchorClicked(QUrl("steps:0"));
   QVERIFY(!window.transcript().contains("Read 1 page"));

   // its page opens from the link
   emit log->anchorClicked(QUrl("page:0"));
   QCOMPARE(open.count(), 1);
   QCOMPARE(open[0][0].toString(), stack);
   QCOMPARE(open[0][1].toInt(), 1);
   emit log->anchorClicked(QUrl("page:7"));
   emit log->anchorClicked(QUrl("steps:7"));
   emit log->anchorClicked(QUrl("https://example.com/0"));
   QCOMPARE(open.count(), 1);

   // the user is told of what is left out, though the model is not
   QVERIFY(!window.transcript().contains("Not looked in"));
   s.backend->_replies.prepend(say("There is none"));
   s.asker->setExcluded({"medical"});
   window.ask("Any blood tests?");
   QVERIFY(window.transcript().contains("Not looked in: medical"));
   QVERIFY(!s.prompts.last().contains("medical"));

   // the button gives up on a question being answered
   s.backend->_later = true;
   window.ask("And this?");
   QCOMPARE(button->text(), QString("Stop"));
   button->click();
   QCOMPARE(button->text(), QString("Ask"));
   QVERIFY(window.transcript().contains("Stopped"));
}
