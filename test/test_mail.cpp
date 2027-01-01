#include <QtTest/QtTest>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>

#include "../googleauth.h"

#include "fakegoogle.h"
#include "test_mail.h"

static const QString address = "someone@example.com";

/** A user at their web browser, who does as they are asked when the page to
    sign in on is opened */
struct Browser
{
   QNetworkAccessManager net;
   QUrlQuery page;            //!< what the page was asked for
   QString says = "code=abc%2F1";   //!< what Google tells Paperman
   QString state;             //!< what to give back, if not what was given
   int opened = 0;

   void visit(const QString &path)
   {
      QNetworkReply *reply = net.get(QNetworkRequest(QUrl(
            page.queryItemValue("redirect_uri", QUrl::FullyDecoded)
            + path)));

      QObject::connect(reply, &QNetworkReply::finished, reply,
                       &QObject::deleteLater);
   }

   std::function<bool (const QUrl &)> opener()
   {
      return [this](const QUrl &url) {
         page = QUrlQuery(url);
         opened++;
         if (says.isEmpty())
            return true;
         visit("/?" + says + "&state="
               + (state.isEmpty() ? page.queryItemValue("state") : state));
         return true;
      };
   }
};


//! the file which Google's console gives for a client
static QString clientFile(const QTemporaryDir &dir,
                          const QByteArray &type = "installed",
                          const QByteArray &id = "client-1")
{
   QFile file(dir.filePath("client_" + type + "_" + id + ".json"));

   if (file.open(QIODevice::WriteOnly))
      file.write("{\"" + type + "\": {\"client_id\": \"" + id + "\", "
                 "\"client_secret\": \"not really\"}}");
   return file.fileName();
}


/** sign in

   \returns the error, or an empty string */
static QString signIn(GoogleAuth &auth, Browser &browser)
{
   QString result = "no answer";
   bool done = false;

   auth.setOpener(browser.opener());
   auth.signIn([&](const QString &error) {
      result = error;
      done = true;
   });
   if (!QTest::qWaitFor([&]() { return done; }, 10000))
      auth.cancel();
   return result;
}


//! get a token, or the error with "error: " before it
static QString token(GoogleAuth &auth)
{
   QString result;
   bool done = false;

   auth.token(&auth, [&](const QString &token, const QString &error) {
      result = error.isEmpty() ? token : "error: " + error;
      done = true;
   });
   if (!QTest::qWaitFor([&]() { return done; }, 10000))
      qWarning() << "no token";
   return result;
}


void TestMail::init()
{
   QStandardPaths::setTestModeEnabled(true);
   QFile::remove(GoogleAuth::defaultPath());
   QSettings().remove("mail");
}


void TestMail::cleanup()
{
   QFile::remove(GoogleAuth::defaultPath());
   QSettings().remove("mail");
   QStandardPaths::setTestModeEnabled(false);
}






void TestMail::testClientFile()
{
   QTemporaryDir dir;
   GoogleAuth auth(dir.filePath("kept.json"));

   QVERIFY(!auth.hasClient());
   QVERIFY(!auth.useClientFile(dir.filePath("none.json")).isEmpty());
   QVERIFY(auth.useClientFile(clientFile(dir, "web"))
              .contains("Desktop app"));
   QVERIFY(!auth.useClientFile(testSrc + "/testpdf.pdf").isEmpty());
   QVERIFY(!auth.hasClient());

   QCOMPARE(auth.useClientFile(clientFile(dir)), QString());
   QVERIFY(auth.hasClient());
   QVERIFY(GoogleAuth(dir.filePath("kept.json")).hasClient());

   // nobody can sign in without one
   GoogleAuth other(dir.filePath("other.json"));
   Browser browser;

   QVERIFY(!signIn(other, browser).isEmpty());
   QCOMPARE(browser.opened, 0);
}


void TestMail::testSignIn()
{
   FakeGoogle google;
   QTemporaryDir dir;
   QString kept = dir.filePath("kept.json");
   GoogleAuth auth(kept);
   Browser browser;

   QCOMPARE(auth.useClientFile(clientFile(dir)), QString());
   QVERIFY(!auth.signedIn());
   QCOMPARE(signIn(auth, browser), QString());
   QVERIFY(auth.signedIn());
   QVERIFY(!auth.signingIn());

   // Google is asked only to let the mail be read
   QCOMPARE(browser.page.queryItemValue("scope", QUrl::FullyDecoded),
            QString("https://www.googleapis.com/auth/gmail.readonly"));
   QCOMPARE(browser.page.queryItemValue("client_id"), QString("client-1"));
   QCOMPARE(browser.page.queryItemValue("code_challenge_method"),
            QString("S256"));
   QVERIFY(browser.page.queryItemValue("redirect_uri", QUrl::FullyDecoded)
              .startsWith("http://127.0.0.1:"));

   // the token is asked for by whoever opened the page
   QCOMPARE(google.form.queryItemValue("code", QUrl::FullyDecoded),
            QString("abc/1"));
   QByteArray verifier = google.form.queryItemValue("code_verifier")
                            .toLatin1();
   QVERIFY(verifier.size() >= 43);
   QCOMPARE(QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
               .toBase64(QByteArray::Base64UrlEncoding
                         | QByteArray::OmitTrailingEquals),
            browser.page.queryItemValue("code_challenge").toLatin1());

   // it need not be asked for again
   QCOMPARE(token(auth), QString("t1"));
   QCOMPARE(google.tokens, 1);

   // what is kept is for the user alone, without the token for an hour
   QFile file(kept);

   QVERIFY(file.open(QIODevice::ReadOnly));
   QByteArray text = file.readAll();
   QVERIFY(text.contains("lasting"));

   // Windows does not let it be replaced while it is open
   file.close();
   QVERIFY(!text.contains("t1"));
#ifndef Q_OS_WIN
   QVERIFY(!(file.permissions()
             & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther
                | QFile::WriteOther)));
#endif

   // so it is there the next time
   auth.setAccount(address);
   GoogleAuth later(kept);

   QVERIFY(later.signedIn());
   QCOMPARE(later.account(), address);
   QCOMPARE(token(later), QString("t2"));
   QCOMPARE(google.form.queryItemValue("refresh_token"), QString("lasting"));

   // another client cannot use that token
   QCOMPARE(later.useClientFile(clientFile(dir, "installed", "client-2")),
            QString());
   QVERIFY(!later.signedIn());
}


void TestMail::testSignInFails()
{
   FakeGoogle google;
   QTemporaryDir dir;
   GoogleAuth auth(dir.filePath("kept.json"));
   Browser browser;

   QCOMPARE(auth.useClientFile(clientFile(dir)), QString());

   // the user says no
   browser.says = "error=access_denied";
   QVERIFY(signIn(auth, browser).contains("not allowed"));

   // or says yes without letting the mail be read
   browser.says = "code=abc";
   google.gives = "openid";
   QVERIFY(signIn(auth, browser).contains("tick"));
   QVERIFY(!auth.signedIn());
   google.gives = GoogleAuth::scope;

   // Google does not like something
   google.firstToken << qMakePair(400, QByteArray(
      "{\"error\": \"invalid_client\", \"error_description\": \"Who?\"}"));
   QCOMPARE(signIn(auth, browser), QString("Google says: Who?"));

   // anything else which comes to the address is no answer
   QStringList answers;

   browser.state = "guess";
   auth.signIn([&](const QString &error) { answers << error; });
   browser.visit("/favicon.ico");
   browser.visit("/?code=abc");
   int before = google.asked.size();
   QTest::qWait(300);
   QVERIFY(answers.isEmpty());
   QVERIFY(auth.signingIn());
   QCOMPARE(google.asked.size(), before);

   // giving up is the end of it
   auth.cancel();
   QVERIFY(!auth.signingIn());
   QTest::qWait(50);
   QVERIFY(answers.isEmpty());

   // there is no browser
   auth.setOpener([](const QUrl &) { return false; });
   auth.signIn([&](const QString &error) { answers << error; });
   QCOMPARE(answers.size(), 1);
   QVERIFY(!auth.signingIn());
}


void TestMail::testToken()
{
   FakeGoogle google;
   QTemporaryDir dir;
   QString kept = dir.filePath("kept.json");
   GoogleAuth auth(kept);
   Browser browser;

   QVERIFY(token(auth).startsWith("error: "));
   QCOMPARE(auth.useClientFile(clientFile(dir)), QString());
   QCOMPARE(signIn(auth, browser), QString());
   auth.dropToken();
   QCOMPARE(token(auth), QString("t2"));

   // a fault which may pass leaves the user signed in
   auth.dropToken();
   google.firstToken << qMakePair(500, QByteArray("oh dear"));
   QVERIFY(token(auth).startsWith("error: "));
   QVERIFY(auth.signedIn());

   // the user has taken it back, in their account
   google.firstToken << qMakePair(400,
                                  QByteArray("{\"error\": \"invalid_grant\"}"));
   QVERIFY(token(auth).contains("sign in again"));
   QVERIFY(!auth.signedIn());
   QVERIFY(!GoogleAuth(kept).signedIn());

   // signing out tells Google, and keeps the client
   QCOMPARE(signIn(auth, browser), QString());
   auth.signOut();
   QVERIFY(!auth.signedIn());
   QVERIFY(auth.hasClient());
   QTRY_COMPARE(google.asked.last(), QString("/revoke"));
   QCOMPARE(google.form.queryItemValue("token"), QString("lasting"));
}
