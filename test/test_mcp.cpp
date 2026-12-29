#include <QtTest/QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "../filemax.h"
#include "../localasksource.h"
#include "../mcpserver.h"
#include "../ocrpage.h"
#include "../repoindex.h"
#include "test_mcp.h"


namespace {

const QString meta_prefix = "io.modelcontextprotocol/";

//! a few papers, whose pages can be made to wait
class FewPapers : public AskSource
{
public:
   QStringList folders() override { return {"home", "medical"}; }
   QStringList stacks() override { return _stacks; }
   QString guide() override { return "Bills are by month"; }
   QString warning() override { return _warning; }

   void findNames(const Search &search, QObject *, Found found) override
   {
      Results results;

      _asked << search.words;
      for (const QString &stack : _stacks)
         results.hits << Hit {stack, {}, "", "bill, Warm Homes"};
      results.error = _error;
      found(results);
   }

   void findText(const Search &search, QObject *context,
                 Found found) override
   {
      findNames(search, context, found);
   }

   void readPages(const QString &, const QList<int> &pages, QObject *context,
                  Read read) override
   {
      QHash<int, QString> text;

      for (int page : pages)
         text[page] = _text;
      if (_later)
         QTimer::singleShot(50, context, [read, text] {
            read(text, 9, QString());
         });
      else
         read(text, 9, QString());
   }

   QStringList _asked;
   QStringList _stacks {"home/boiler.max", "medical/blood.max", "top.max"};
   QString _text = "Serviced in May";
   QString _warning, _error;
   bool _later = false;
};


//! a server with those papers, and what it answers
struct Setup
{
   Setup() : server([this] {
      opened++;
      source = new FewPapers;
      return std::unique_ptr<AskSource>(source);
   })
   {
      QObject::connect(&server, &McpServer::reply, &server,
                       [this](const QByteArray &line) {
         lines << line;
      });
   }

   //! say hello as an app does, for those tests which are not about that
   void greet()
   {
      ask("initialize", {{"protocolVersion", "2025-11-25"}});
   }

   //! make a request, returning the whole answer, if there is one yet
   QJsonObject ask(const QString &method, const QJsonObject &params)
   {
      QJsonObject obj {{"jsonrpc", "2.0"}, {"id", ++id}, {"method", method},
                       {"params", params}};

      return give(QJsonDocument(obj).toJson(QJsonDocument::Compact));
   }

   //! send a line
   QJsonObject give(const QByteArray &line)
   {
      lines.clear();
      server.receive(line);
      return answer();
   }

   QJsonObject answer()
   {
      return lines.isEmpty() ? QJsonObject()
                             : QJsonDocument::fromJson(lines.last()).object();
   }

   //! call a tool, returning what the model is told, with '!' if it failed
   QString call(const QString &name, const QJsonObject &args)
   {
      return textOf(ask("tools/call", {{"name", name}, {"arguments", args}}));
   }

   static QString textOf(const QJsonObject &answer)
   {
      QJsonObject result = answer["result"].toObject();

      return QString(result["isError"].toBool() ? "!" : "")
             + result["content"].toArray().at(0).toObject()["text"].toString();
   }

   static int errorOf(const QJsonObject &answer)
   {
      return answer["error"].toObject()["code"].toInt();
   }

   FewPapers *source = nullptr;
   QList<QByteArray> lines;
   int opened = 0, id = 0;
   McpServer server;
};


//! what a request which stands alone says about itself
QJsonObject about(const QString &version = "2026-07-28")
{
   return {{"_meta", QJsonObject {
      {meta_prefix + "protocolVersion", version},
      {meta_prefix + "clientCapabilities", QJsonObject()}}}};
}


//! make a stack with some words on its first page
void makeStack(const QString &path, const QString &says)
{
   QFileInfo fi(path);
   OcrPage page;

   QVERIFY(QDir().mkpath(fi.absolutePath()));
   QVERIFY(QFile::copy(Suite::testSrc + "/testfile.max", path));

   Filemax max(fi.absolutePath() + "/", fi.fileName(), nullptr);

   QVERIFY(!max.load());
   for (const QString &word : says.split(' '))
      page.words << OcrWord {QRect(100, 100, 400, 60), word, 90, 0, 0};
   QVERIFY(!max.putPageOcr(0, page));
   QVERIFY(!max.flush());
}

} // namespace


void TestMcp::testGreeting()
{
   Setup s;

   // it has to come first, though the app can check that this is alive
   QCOMPARE(Setup::errorOf(s.ask("tools/list", {})), -32602);
   QVERIFY(s.ask("ping", {})["result"].isObject());

   QJsonObject got = s.ask("initialize", {{"protocolVersion", "2025-06-18"}});
   QJsonObject result = got["result"].toObject();

   QCOMPARE(got["id"].toInt(), s.id);
   QCOMPARE(got["jsonrpc"].toString(), QString("2.0"));
   QCOMPARE(result["protocolVersion"].toString(), QString("2025-06-18"));
   QCOMPARE(result["serverInfo"].toObject()["name"].toString(),
            QString("paperman"));
   QVERIFY(result["capabilities"].toObject().contains("tools"));

   // some apps only pass on this much of it
   QVERIFY(!result["instructions"].toString().isEmpty());
   QVERIFY(result["instructions"].toString().size() < 2000);

   // one which this does not know is offered the latest it does
   result = s.ask("initialize", {{"protocolVersion", "1999-01-01"}})
      ["result"].toObject();
   QCOMPARE(result["protocolVersion"].toString(), QString("2025-11-25"));

   // then there are the tools, none of which changes anything
   result = s.ask("tools/list", {})["result"].toObject();
   QVERIFY(!result.contains("resultType"));

   QStringList names;
   for (const QJsonValue &val : result["tools"].toArray()) {
      QJsonObject tool = val.toObject();

      names << tool["name"].toString();
      QVERIFY(!tool["description"].toString().isEmpty());
      QCOMPARE(tool["inputSchema"].toObject()["type"].toString(),
               QString("object"));
      QVERIFY(tool["annotations"].toObject()["readOnlyHint"].toBool());
   }
   QCOMPARE(names, QStringList({"find_text", "find_names", "find_facts",
                                "read_pages", "list_folder"}));

   // nothing is looked at until it is needed
   QCOMPARE(s.opened, 0);
   QVERIFY(s.call("find_names", {{"words", "boiler"}})
              .contains("- home/boiler.max"));
   QCOMPARE(s.opened, 1);
   s.call("find_names", {{"words", "boiler"}});
   QCOMPARE(s.opened, 1);
}


void TestMcp::testStandalone()
{
   Setup s;
   QJsonObject result = s.ask("server/discover", about())["result"]
      .toObject();

   QCOMPARE(result["supportedVersions"].toArray(),
            QJsonArray({"2026-07-28"}));
   QCOMPARE(result["resultType"].toString(), QString("complete"));
   QVERIFY(result.contains("ttlMs"));
   QCOMPARE(result["cacheScope"].toString(), QString("private"));
   QCOMPARE(result["_meta"].toObject()[meta_prefix + "serverInfo"].toObject()
               ["name"].toString(), QString("paperman"));

   result = s.ask("tools/list", about())["result"].toObject();
   QCOMPARE(result["tools"].toArray().size(), 5);
   QVERIFY(result.contains("ttlMs"));

   QJsonObject params = about();
   params["name"] = "find_names";
   params["arguments"] = QJsonObject {{"words", "boiler"}};
   result = s.ask("tools/call", params)["result"].toObject();
   QCOMPARE(result["resultType"].toString(), QString("complete"));
   QVERIFY(!result["isError"].toBool());

   // each has to say, whatever came before
   QCOMPARE(Setup::errorOf(s.ask("tools/list", {})), -32602);

   QJsonObject got = s.ask("tools/list", about("1900-01-01"));
   QCOMPARE(Setup::errorOf(got), -32022);
   QCOMPARE(got["error"].toObject()["data"].toObject()["supported"]
               .toArray(), QJsonArray({"2026-07-28"}));

   QJsonObject less {{"_meta", QJsonObject {
      {meta_prefix + "protocolVersion", "2026-07-28"}}}};
   QCOMPARE(Setup::errorOf(s.ask("tools/list", less)), -32602);
}


void TestMcp::testBadLines()
{
   Setup s;

   s.greet();
   QCOMPARE(Setup::errorOf(s.give("what?")), -32700);
   QVERIFY(!s.answer().contains("id"));
   QCOMPARE(Setup::errorOf(s.give("[]")), -32600);
   QCOMPARE(Setup::errorOf(s.give("{\"id\": 3}")), -32600);
   QCOMPARE(s.answer()["id"].toInt(), 3);
   QCOMPARE(Setup::errorOf(s.give("{\"id\": null, \"method\": \"ping\"}")),
            -32600);
   QCOMPARE(Setup::errorOf(s.give("{\"id\": 1, \"method\": \"ping\", "
                                  "\"params\": [1]}")), -32600);
   QCOMPARE(Setup::errorOf(s.ask("resources/list", {})), -32601);
   QCOMPARE(Setup::errorOf(s.ask("tools/call", {{"name", "delete"}})),
            -32602);
   QCOMPARE(Setup::errorOf(s.ask("tools/call", {{"name", "find_text"},
                                                {"arguments", 3}})), -32602);

   // an ID can be text, and comes back as it was
   s.give("{\"id\": \"7\", \"method\": \"ping\"}");
   QVERIFY(s.answer()["id"].isString());

   // these have no answer
   for (const char *line : {"", " \r", "{\"method\": \"what\"}",
                            "{\"method\": \"notifications/initialized\"}",
                            "{\"method\": \"notifications/cancelled\"}"}) {
      s.give(line);
      QVERIFY2(s.lines.isEmpty(), line);
   }

   // an answer is on one line, whatever is in it
   s.source = nullptr;
   s.call("list_folder", {});
   s.source->_text = "two\nlines\r\n";
   s.call("read_pages", {{"stack", "top.max"}});
   QCOMPARE(s.lines.size(), 1);
   QVERIFY(!s.lines[0].contains('\n'));
}


void TestMcp::testChecks()
{
   Setup s;

   s.greet();
   QCOMPARE(s.call("find_text", {}), QString("!Error: 'words' is needed"));
   QCOMPARE(s.call("find_text", {{"words", "  "}}),
            QString("!Error: 'words' is needed"));
   QCOMPARE(s.call("find_text", {{"words", 3}}),
            QString("!Error: 'words' is needed"));
   QVERIFY(s.call("find_text", {{"words", "tax"}, {"year", "2025"}})
              .startsWith("!Error: there is no 'year' here"));
   for (const char *date : {"last year", "2025-13", "2025-3"})
      QVERIFY2(s.call("find_text", {{"words", "tax"}, {"from", date}})
                  .startsWith("!Error: 'from' must be a year"), date);
   QVERIFY(s.call("find_facts", {{"date_to", "soon"}})
              .startsWith("!Error: 'date_to' must be a year"));
   QVERIFY(s.call("find_facts", {{"max_amount", "lots"}})
              .startsWith("!Error: 'max_amount' must be a number"));
   for (const QJsonValue &pages : QJsonArray {
           "1", QJsonArray {0}, QJsonArray {"1"}, QJsonArray {1.5},
           QJsonArray {1, 2, 3, 4, 5, 6, 7, 8, 9}})
      QVERIFY(s.call("read_pages", {{"stack", "top.max"}, {"pages", pages}})
                 .startsWith("!Error: 'pages' must be a list"));

   // none of that got as far as the papers
   QCOMPARE(s.opened, 0);

   // in the facts 'from' is who a paper is from, and an empty value is none
   QVERIFY(!s.call("find_facts", {{"from", "Warm Homes"}}).startsWith("!"));
   QVERIFY(!s.call("find_text", {{"words", "tax"}, {"from", ""}})
               .startsWith("!"));

   // a search which cannot be done says why, and one which may be short too
   s.source->_error = "the index is broken";
   s.source->_warning = "Still going";
   QString text = s.call("find_text", {{"words", "tax"}});
   QVERIFY(text.startsWith("!"));
   QVERIFY(text.contains("Error: the index is broken\n"));
   QVERIFY(text.contains("Note: Still going"));
}


void TestMcp::testTools()
{
   Setup s;

   s.greet();

   // the top gives the notes on the filing, and every folder
   QCOMPARE(s.call("list_folder", {}),
            QString("=== list: all ===\n"
                    "What the person has written about how their papers are "
                    "filed:\nBills are by month\n\n"
                    "Folders:\n- home\n- medical\nStacks:\n- top.max\n"));
   QCOMPARE(s.call("list_folder", {{"folder", "/home/"}}),
            QString("=== list: home ===\nStacks:\n- home/boiler.max\n"));
   QVERIFY(s.call("list_folder", {{"folder", "hom"}}).startsWith("!"));

   /* a stack can be read without looking for it first, since the app may
      have found it in some earlier conversation */
   QCOMPARE(s.call("read_pages", {{"stack", "home/boiler.max"},
                                  {"pages", QJsonArray {2, 1}}}),
            QString("=== read: home/boiler.max (9 pages) ===\n"
                    "--- page 2 ---\nServiced in May\n"
                    "--- page 1 ---\nServiced in May\n"));
   QVERIFY(s.call("read_pages", {{"stack", "home/other.max"}})
              .contains("there is no stack with this path"));

   // more is given of each page than when a question is asked in the window
   s.source->_text = QString(McpServer::max_page_chars, 'a') + "ZZZ";
   QString text = s.call("read_pages", {{"stack", "top.max"}});
   QVERIFY(text.contains(QString(McpServer::max_page_chars, 'a')));
   QVERIFY(!text.contains("ZZZ"));
   QVERIFY(text.contains("the rest of this page is left out"));

   // facts are given each time, as there is no saying who heard them before
   for (int i = 0; i < 2; i++)
      QVERIFY(s.call("find_names", {{"words", "boiler"}})
                 .contains("- home/boiler.max [bill, Warm Homes]"));
}


void TestMcp::testExcluded()
{
   QTemporaryDir tmp, local;
   QString root = QDir(tmp.path()).canonicalPath();

   makeStack(root + "/home/boiler.max", "boiler serviced");
   makeStack(root + "/Private/diary.max", "boiler secrets");
   makeStack(root + "/.hidden/gone.max", "boiler thrown out");
   makeStack(local.path() + "/outside.max", "elsewhere");

   McpServer server([root, &local] {
      return std::unique_ptr<AskSource>(new LocalAskSource(
         root, [] {
            return QStringList {"home/boiler.max", "Private/diary.max",
                                ".hidden/gone.max"};
         }, local.path() + "/index.db"));
   });
   QList<QByteArray> lines;

   connect(&server, &McpServer::reply, this,
           [&lines](const QByteArray &line) { lines << line; });

   auto call = [&server, &lines](const QString &name,
                                 const QJsonObject &args) {
      QJsonObject obj {{"id", 1}, {"method", "tools/call"},
                       {"params", QJsonObject {{"name", name},
                                               {"arguments", args}}}};

      lines.clear();
      server.receive(QJsonDocument(obj).toJson(QJsonDocument::Compact));
      if (!QTest::qWaitFor([&lines] { return !lines.isEmpty(); }, 20000))
         return QString("no answer");
      return Setup::textOf(
         QJsonDocument::fromJson(lines.last()).object());
   };
   auto read = [&call](const QString &stack) {
      return call("read_pages", {{"stack", stack}});
   };

   server.receive("{\"id\": 1, \"method\": \"initialize\"}");
   server.setExcluded({"private"});

   // a real stack can be read, and what is found in it
   QVERIFY(read("home/boiler.max").contains("boiler serviced"));

   auto *index = static_cast<LocalAskSource *>(server.source())->index();
   QTRY_VERIFY(index->isComplete());

   QString text = call("find_text", {{"words", "boiler"}});
   QVERIFY(text.contains("- home/boiler.max, page 1"));
   QVERIFY(!text.contains("diary"));
   QVERIFY(!text.contains("thrown"));
   QVERIFY(!text.contains("Note:"));
   QVERIFY(!call("find_names", {{"words", "diary"}}).contains("Private"));
   QVERIFY(call("find_text", {{"words", "boiler"}, {"folder", "Private"}})
              .contains("nothing found"));

   // its name is not given away
   QCOMPARE(call("list_folder", {}),
            QString("=== list: all ===\nFolders:\n- home\n"));
   QCOMPARE(call("list_folder", {{"folder", "Private"}}),
            call("list_folder", {{"folder", "Nowhere"}})
               .replace("Nowhere", "Private"));

   // nor can it be read, however its path is written, nor what is not a
   // stack in the repository
   for (const QString &path : {
           QString("Private/diary.max"), QString("private/diary.max"),
           QString("home/../Private/diary.max"),
           QString("./Private/diary.max"), QString("Private//diary.max"),
           QString("home\\..\\Private\\diary.max"),
           QString("Private\\diary.max"), root + "/Private/diary.max",
           QString(".hidden/gone.max"), local.path() + "/outside.max",
           "../" + QFileInfo(local.path()).fileName() + "/outside.max",
           "..\\" + QFileInfo(local.path()).fileName() + "\\outside.max",
           QString("home"), QString("home/nothing.max")}) {
      text = read(path);
      QVERIFY2(text.startsWith("!") && !text.contains("---"),
               qPrintable(path + ": " + text));
   }

#ifndef _WIN32
   // a link to it, or out of the repository, does not help
   QVERIFY(QFile::link(root + "/Private", root + "/home/open"));
   QVERIFY(QFile::link(local.path(), root + "/home/away"));
   QVERIFY(QFile::link(root + "/home/boiler.max", root + "/home/again.max"));
   QVERIFY(read("home/open/diary.max").startsWith("!"));
   QVERIFY(read("home/away/outside.max").startsWith("!"));
   QVERIFY(read("home/again.max").contains("boiler serviced"));
#endif

   // without that it can be, so it was not something else which stopped it
   server.setExcluded({});
   QVERIFY(read("Private/diary.max").contains("boiler secrets"));
}


void TestMcp::testCancel()
{
   Setup s;

   s.greet();
   s.call("list_folder", {});
   s.source->_later = true;

   // two at once are each answered, in whichever order they are ready
   s.call("read_pages", {{"stack", "top.max"}});
   int first = s.id;
   QVERIFY(s.lines.isEmpty());
   QVERIFY(s.server.busy());
   s.call("read_pages", {{"stack", "home/boiler.max"}});
   QTRY_COMPARE(s.lines.size(), 2);
   QVERIFY(!s.server.busy());

   QSet<int> ids;

   for (const auto &line : s.lines)
      ids << QJsonDocument::fromJson(line).object()["id"].toInt();
   QCOMPARE(ids, QSet<int>({first, s.id}));

   // one which is given up on is not
   s.call("read_pages", {{"stack", "top.max"}});
   s.give(QString("{\"method\": \"notifications/cancelled\", \"params\": "
                  "{\"requestId\": %1}}").arg(s.id).toUtf8());
   QVERIFY(!s.server.busy());
   QTest::qWait(150);
   QVERIFY(s.lines.isEmpty());

   // nor does it matter if that comes too late, or never was
   s.source->_later = false;
   s.call("read_pages", {{"stack", "top.max"}});
   s.give("{\"method\": \"notifications/cancelled\", \"params\": "
          "{\"requestId\": 1000}}");
   QVERIFY(s.lines.isEmpty());

   // closing with one still going is fine
   s.source->_later = true;
   s.call("read_pages", {{"stack", "top.max"}});
   s.server.close();
   QTest::qWait(150);
   QVERIFY(s.lines.isEmpty());
}


//! run this program to serve a repository
static void startServer(QProcess &app, const QStringList &args)
{
   app.start(QCoreApplication::applicationFilePath(),
             QStringList {"--mcp"} + args);
}


void TestMcp::testProgram()
{
   QTemporaryDir tmp;

   makeStack(tmp.path() + "/home/boiler.max", "boiler serviced");

   QProcess app;
   startServer(app, {tmp.path()});
   QVERIFY(app.waitForStarted(20000));

   auto ask = [&app](const QByteArray &line) {
      app.write(line + "\n");
      while (!app.canReadLine() && app.waitForReadyRead(60000))
         ;
      return QJsonDocument::fromJson(app.readLine()).object();
   };
   auto call = [&ask](const QString &name, const QJsonObject &args) {
      QJsonObject obj {{"id", 2}, {"method", "tools/call"},
                       {"params", QJsonObject {{"name", name},
                                               {"arguments", args}}}};

      return Setup::textOf(
         ask(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
   };

   // a line may end in the way that Windows does it
   QCOMPARE(ask("{\"id\": 1, \"method\": \"initialize\"}\r")["id"].toInt(),
            1);
   QVERIFY2(call("list_folder", {}).contains("- home\n"),
            app.readAllStandardError().constData());
   QVERIFY(call("find_names", {{"words", "boiler"}})
              .contains("- home/boiler.max"));
   QVERIFY(call("read_pages", {{"stack", "home/boiler.max"}})
              .contains("boiler serviced"));

   // the text can be searched once it has been through it
   QString text;
   QTRY_VERIFY((text = call("find_text", {{"words", "boiler"}}))
                  .contains("page 1"));

   // it stops when the app has finished, having said nothing else
   app.closeWriteChannel();
   QVERIFY(app.waitForFinished(20000));
   QCOMPARE(app.exitStatus(), QProcess::NormalExit);
   QCOMPARE(app.exitCode(), 0);
   QCOMPARE(app.readAllStandardOutput(), QByteArray());

   // what is asked just before that is still answered
   QProcess quick;
   startServer(quick, {tmp.path()});
   quick.write("{\"id\": 1, \"method\": \"initialize\"}\n"
               "{\"id\": 2, \"method\": \"tools/call\", \"params\": {\"name\": "
               "\"read_pages\", \"arguments\": {\"stack\": "
               "\"home/boiler.max\"}}}\n");
   quick.closeWriteChannel();
   QVERIFY(quick.waitForFinished(60000));
   QVERIFY(quick.readAllStandardOutput().contains("boiler serviced"));
}


void TestMcp::testRepository()
{
   QTemporaryDir tmp, config;
   QProcessEnvironment env = QProcessEnvironment::systemEnvironment();

   env.insert("XDG_CONFIG_HOME", config.path());

   auto run = [env](const QStringList &args, QByteArray &out,
                    QByteArray &err) {
      QProcess app;

      app.setProcessEnvironment(env);
      startServer(app, args);
      app.write("{\"id\": 1, \"method\": \"initialize\"}\n"
                "{\"id\": 2, \"method\": \"tools/call\", \"params\": "
                "{\"name\": \"list_folder\"}}\n");
      app.closeWriteChannel();
      if (!app.waitForFinished(60000))
         return -1;
      out = app.readAllStandardOutput();
      err = app.readAllStandardError();
      return app.exitCode();
   };
   QByteArray out, err;

   makeStack(tmp.path() + "/home/boiler.max", "boiler serviced");
   QCOMPARE(run({tmp.path() + "/nowhere"}, out, err), 1);
   QCOMPARE(out, QByteArray());
   QVERIFY2(err.contains("There is no directory"), err.constData());

#ifdef Q_OS_LINUX
   // only here can the settings which it reads be kept apart from the user's
   QCOMPARE(run({}, out, err), 1);
   QCOMPARE(out, QByteArray());
   QVERIFY2(err.contains("No repository is set up"), err.constData());

   // one on a server is passed over, as it cannot be searched here
   {
      QSettings qs(config.path() + "/paperman/paperman.conf",
                   QSettings::IniFormat);

      qs.beginWriteArray("repository");
      qs.setArrayIndex(0);
      qs.setValue("path", "http://papers.example.com/main");
      qs.setArrayIndex(1);
      qs.setValue("path", tmp.path());
      qs.endArray();

      // nor is a folder which the user has left out given
      qs.setValue("assistant/excluded", QStringList("Private"));
   }
   makeStack(tmp.path() + "/Private/diary.max", "secrets");
   QCOMPARE(run({}, out, err), 0);
   QVERIFY2(out.contains("- home"), out.constData());
   QVERIFY2(!out.contains("Private"), out.constData());
#endif
}
