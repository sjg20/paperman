#include <QFile>
#include <QHash>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "../secrets.h"
#include "test_secrets.h"

/* a password store which does as it is told */
class FakeStore : public SecretStore
{
public:
   void read(const QString &name, Done done) override
   {
      QString value = result == R_ok ? kept.value(name) : QString();

      reply([this, done, value] { done(result, value, "words"); });
   }

   void write(const QString &name, const QString &value, Done done) override
   {
      if (result == R_ok && value.isEmpty())
         kept.remove(name);
      else if (result == R_ok)
         kept[name] = value;
      reply([this, done] { done(result, QString(), "words"); });
   }

   //! give the answers held back
   void release()
   {
      QList<std::function<void ()> > all = held;

      held.clear();
      for (const auto &answer : all)
         answer();
   }

   e_result result = R_ok;          //!< how everything goes
   QHash<QString, QString> kept;    //!< what it holds
   bool hold = false;               //!< hold answers back until release()
   QList<std::function<void ()> > held;

private:
   void reply(const std::function<void ()> &answer)
   {
      if (hold)
         held << answer;
      else
         answer();
   }
};

static QTemporaryDir *tmp;
static QString old_path;

void TestSecrets::init()
{
   tmp = new QTemporaryDir;
   QVERIFY(tmp->isValid());
   old_path = Secrets::filePath();
}

void TestSecrets::cleanup()
{
   Secrets::setForTest(old_path);
   delete tmp;
   tmp = nullptr;
}

//! read a secret, which has to come at once
static QString get(const QString &name, QObject *context,
                   QString *error = nullptr)
{
   QString value = "not called";

   Secrets::read(name, context, [&](const QString &val, const QString &err) {
      value = val;
      if (error)
         *error = err;
   });
   return value;
}

//! keep a secret, and return what went wrong
static QString put(const QString &name, const QString &value,
                   QObject *context)
{
   QString error = "not called";

   Secrets::write(name, value, context, [&](const QString &err) {
      error = err;
   });
   return error;
}

void TestSecrets::testFile()
{
   QString path = tmp->path() + "/sub/secrets.json";

   Secrets::setForTest(path);
   QCOMPARE(get("one", this), QString());

   // taking out what is not there makes no file
   QCOMPARE(put("one", "", this), QString());
   QVERIFY(!QFile::exists(path));

   QCOMPARE(put("one", "first", this), QString());
   QCOMPARE(put("two", "second", this), QString());
   QCOMPARE(get("one", this), QString("first"));
   QCOMPARE(get("two", this), QString("second"));
   QVERIFY(Secrets::inFile("one"));
#ifndef Q_OS_WIN
   QCOMPARE(QFile::permissions(path)
               & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther
                  | QFile::WriteOther),
            QFile::Permissions());
#endif

   // one can be replaced or removed without touching the other
   QCOMPARE(put("one", "changed", this), QString());
   QCOMPARE(get("one", this), QString("changed"));
   QCOMPARE(put("one", "", this), QString());
   QCOMPARE(get("one", this), QString());
   QVERIFY(!Secrets::inFile("one"));
   QCOMPARE(get("two", this), QString("second"));

   // somewhere which cannot be written to is reported
   Secrets::setForTest(path + "/below/secrets.json");
   QVERIFY(put("one", "first", this).contains("below"));
}

void TestSecrets::testStore()
{
   FakeStore store;
   QString path = tmp->path() + "/secrets.json";

   Secrets::setForTest(path, &store);
   QCOMPARE(put("one", "first", this), QString());
   QCOMPARE(store.kept.value("one"), QString("first"));
   QVERIFY(!QFile::exists(path));
   QVERIFY(!Secrets::inFile("one"));
   QCOMPARE(get("one", this), QString("first"));

   // there is no fuss about one which is not there
   QString error = "none";

   QCOMPARE(get("two", this, &error), QString());
   QCOMPARE(error, QString());

   QCOMPARE(put("one", "", this), QString());
   QVERIFY(store.kept.isEmpty());
}

void TestSecrets::testFallBack()
{
   FakeStore store;
   QString error;

   Secrets::setForTest(tmp->path() + "/secrets.json", &store);
   for (auto result : {SecretStore::R_missing, SecretStore::R_failed}) {
      store.result = result;
      QCOMPARE(put("one", "first", this), QString());
      QVERIFY(Secrets::inFile("one"));
      QCOMPARE(get("one", this), QString("first"));
   }

   // once the store works, the secret goes there and leaves the file
   store.result = SecretStore::R_ok;
   QCOMPARE(put("one", "second", this), QString());
   QVERIFY(!Secrets::inFile("one"));
   QCOMPARE(get("one", this), QString("second"));

   // having no store is not an error, but one which goes wrong is
   store.result = SecretStore::R_missing;
   QCOMPARE(get("one", this, &error), QString());
   QCOMPARE(error, QString());
   store.result = SecretStore::R_failed;
   QCOMPARE(get("one", this, &error), QString());
   QVERIFY(error.contains("words"));
}

void TestSecrets::testRefused()
{
   FakeStore store;
   QString path = tmp->path() + "/secrets.json";
   QString error;

   Secrets::setForTest(path, &store);
   store.result = SecretStore::R_refused;
   QVERIFY(put("one", "first", this).contains("words"));
   QVERIFY(!QFile::exists(path));
   QCOMPARE(get("one", this, &error), QString());
   QVERIFY(error.contains("words"));
}

void TestSecrets::testGone()
{
   FakeStore store;
   int calls = 0;

   Secrets::setForTest(tmp->path() + "/secrets.json", &store);
   store.hold = true;
   {
      QObject context;

      Secrets::write("one", "first", &context,
                     [&](const QString &) { calls++; });
      Secrets::read("one", &context,
                    [&](const QString &, const QString &) { calls++; });
   }
   store.release();
   QCOMPARE(calls, 0);

   // it is kept all the same
   QCOMPARE(store.kept.value("one"), QString("first"));
}
