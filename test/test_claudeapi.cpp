#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QtTest/QtTest>

#include "../backgroundwork.h"
#include "../claudeapi.h"
#include "../secrets.h"
#include "fakeclaude.h"
#include "test_claudeapi.h"

/* asks a question and keeps what comes of it */
struct Asked
{
   explicit Asked(ClaudeApiBackend &backend, QObject *context)
   {
      QJsonObject schema {{"type", "object"}};

      backend.ask("You name things", "Name this", schema, context,
                  [this](const QJsonObject &ans, const QString &err) {
         answer = ans;
         error = err;
         calls++;
      });
   }

   QJsonObject answer;
   QString error;
   int calls = 0;
};

//! keep a key, which the test's file takes at once
static QString keepKey(const QString &key, QObject *context)
{
   QString error = "not called";

   ClaudeApiBackend::setKey(key, context,
                            [&](const QString &err) { error = err; });
   return error;
}

void TestClaudeApi::init()
{
   QSettings().remove("assistant");
}

void TestClaudeApi::cleanup()
{
   keepKey("", this);
   QSettings().remove("assistant");
}

void TestClaudeApi::testAsk()
{
   FakeClaude claude;
   ClaudeApiBackend backend("some-model", " right\n");
   int before = Backgroundwork::instance()->jobs().size();
   Asked asked(backend, this);

   // nothing comes back before ask() is done, and it is listed meanwhile
   QCOMPARE(asked.calls, 0);
   QCOMPARE(int(Backgroundwork::instance()->jobs().size()), before + 1);
   QTRY_COMPARE(asked.calls, 1);
   QCOMPARE(asked.error, QString());
   QCOMPARE(asked.answer.value("name").toString(), QString("A bill"));
   QTRY_COMPARE(int(Backgroundwork::instance()->jobs().size()), before);

   QCOMPARE(claude.headers["authorization"], QByteArray("Bearer right"));
   QCOMPARE(claude.headers["anthropic-version"], QByteArray("2026-10-21"));
   QCOMPARE(claude.headers["content-type"], QByteArray("application/json"));

   QJsonObject sent = claude.question;

   QCOMPARE(sent.value("model").toString(), QString("some-model"));
   QCOMPARE(sent.value("system").toString(), QString("You name things"));
   QVERIFY(sent.value("max_tokens").toInt() > 0);

   QJsonArray messages = sent.value("messages").toArray();

   QCOMPARE(int(messages.size()), 1);
   QCOMPARE(messages[0].toObject().value("role").toString(), QString("user"));
   QCOMPARE(messages[0].toObject().value("content").toString(),
            QString("Name this"));

   QJsonObject format = sent.value("output_config").toObject()
                           .value("format").toObject();

   QCOMPARE(format.value("type").toString(), QString("json_schema"));
   QCOMPARE(format.value("schema").toObject(),
            QJsonObject({{"type", "object"}}));
}

void TestClaudeApi::testParse_data()
{
   QTest::addColumn<int>("status");
   QTest::addColumn<QByteArray>("body");
   QTest::addColumn<QString>("error");   // part of it, or empty if ok

   QByteArray good = "{\"name\": \"A bill\"}";

   QTest::newRow("good") << 200 << FakeClaude::reply(good) << "";
   QTest::newRow("refused")
      << 200 << FakeClaude::reply(good, "refusal") << "declined";
   QTest::newRow("cut off")
      << 200 << FakeClaude::reply("{\"name\": \"A b", "max_tokens")
      << "too long";
   QTest::newRow("no answer")
      << 200 << FakeClaude::reply("a bill") << "no answer";
   QTest::newRow("not JSON") << 200 << QByteArray("<html>") << "cannot be read";
   QTest::newRow("bad key")
      << 401 << FakeClaude::problem("invalid x-api-key") << "API key";

   // these give Anthropic's own words, which say what to do
   QTest::newRow("no credit")
      << 400 << FakeClaude::problem("Your credit balance is too low")
      << "credit balance";
   QTest::newRow("no such model")
      << 404 << FakeClaude::problem("model: some-model") << "some-model";
   QTest::newRow("no words") << 403 << QByteArray() << "403";
   QTest::newRow("busy") << 529 << QByteArray("oh dear") << "busy";
   QTest::newRow("limit")
      << 429 << FakeClaude::problem("over your rate limit") << "rate limit";
}

void TestClaudeApi::testParse()
{
   QFETCH(int, status);
   QFETCH(QByteArray, body);
   QFETCH(QString, error);

   QJsonObject answer {{"left", "over"}};
   QString got = ClaudeApiBackend::parse(status, body, answer);

   if (error.isEmpty()) {
      QCOMPARE(got, QString());
      QCOMPARE(answer.value("name").toString(), QString("A bill"));
   } else {
      QVERIFY2(got.contains(error), qPrintable(got));
      QVERIFY(answer.isEmpty());
   }
}

void TestClaudeApi::testKey()
{
   FakeClaude claude;
   ClaudeApiBackend backend("some-model");

   QVERIFY(!ClaudeApiBackend::hasKey());
   QCOMPARE(keepKey(" right ", this), QString());
   QVERIFY(ClaudeApiBackend::hasKey());

   Asked asked(backend, this);

   QTRY_COMPARE(asked.calls, 1);
   QCOMPARE(asked.error, QString());
   QCOMPARE(claude.headers["authorization"], QByteArray("Bearer right"));

   // the settings say that there is one, and not what it is
   QSettings qs;

   for (const QString &name : qs.allKeys())
      QVERIFY(!qs.value(name).toString().contains("right"));

   QCOMPARE(keepKey("", this), QString());
   QVERIFY(!ClaudeApiBackend::hasKey());
   QVERIFY(!Secrets::inFile(ClaudeApiBackend::secret_name));
}

void TestClaudeApi::testNoKey()
{
   FakeClaude claude;
   ClaudeApiBackend none("some-model"), wrong("some-model", "wrong");
   Asked first(none, this), second(wrong, this);

   QCOMPARE(first.calls, 0);
   QTRY_COMPARE(first.calls, 1);
   QVERIFY(first.error.contains("options"));
   QTRY_COMPARE(second.calls, 1);
   QVERIFY(second.error.contains("does not accept"));
   QCOMPARE(claude.asked, 1);

   // one which something else has removed
   QCOMPARE(keepKey("right", this), QString());
   Secrets::write(ClaudeApiBackend::secret_name, "", this,
                  [](const QString &) {});
   Asked third(none, this);

   QTRY_COMPARE(third.calls, 1);
   QVERIFY(third.error.contains("any more"));
   QCOMPARE(claude.asked, 1);
}

void TestClaudeApi::testBusy()
{
   FakeClaude claude;
   ClaudeApiBackend backend("some-model", "right");

   claude.first << qMakePair(529, FakeClaude::problem("overloaded"));
   {
      Asked asked(backend, this);

      QTRY_COMPARE(asked.calls, 1);
      QCOMPARE(asked.error, QString());
      QCOMPARE(claude.asked, 2);
   }

   claude.asked = 0;
   for (int i = 0; i < 5; i++)
      claude.first << qMakePair(500, FakeClaude::problem("overloaded"));

   Asked asked(backend, this);

   QTRY_COMPARE_WITH_TIMEOUT(asked.calls, 1, 15000);
   QVERIFY(asked.error.contains("busy"));
   QCOMPARE(claude.asked, int(ClaudeApiBackend::max_tries));
}

void TestClaudeApi::testStopped()
{
   FakeClaude claude;
   ClaudeApiBackend backend("some-model", "right");
   Backgroundwork *work = Backgroundwork::instance();
   int before = work->jobs().size();
   Asked asked(backend, this);

   work->jobs().last()->requestStop();
   QCOMPARE(asked.calls, 1);
   QCOMPARE(asked.error, QString("Stopped asking the assistant"));
   QTRY_COMPARE(int(work->jobs().size()), before);

   auto *context = new QObject;
   Asked gone(backend, context);

   delete context;
   QCOMPARE(int(work->jobs().size()), before);
   QTest::qWait(200);
   QCOMPARE(gone.calls, 0);
   QCOMPARE(asked.calls, 1);
}

void TestClaudeApi::testNoNetwork()
{
   // a port which was listened to a moment ago, and is not now
   QUrl url;
   {
      FakeClaude claude;

      url = QUrl(claude.address() + "/v1/messages");
   }
   ClaudeApiBackend::setUrl(url);

   ClaudeApiBackend backend("some-model", "right");
   Asked asked(backend, this);

   QTRY_COMPARE_WITH_TIMEOUT(asked.calls, 1, 20000);
   QVERIFY(asked.error.contains("Cannot reach"));
   ClaudeApiBackend::setUrl(QUrl());
}
