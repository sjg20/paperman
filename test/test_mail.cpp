#include <QtTest/QtTest>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTableWidget>
#include <QUrlQuery>

#include "../desktopmodel.h"
#include "../desktopundo.h"
#include "../desktopview.h"
#include "../desktopwidget.h"
#include "../gmail.h"
#include "../googleauth.h"
#include "../maildialog.h"
#include "../mailrecord.h"
#include "../mainwindow.h"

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


static QByteArray testFile(const QString &name)
{
   QFile file(Test::testSrc + "/" + name);

   return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}


void TestMail::init()
{
   QStandardPaths::setTestModeEnabled(true);
   QFile::remove(GoogleAuth::defaultPath());
   QFile::remove(Mailrecord::defaultPath());
   QSettings().remove("mail");
}


void TestMail::cleanup()
{
   QFile::remove(GoogleAuth::defaultPath());
   QFile::remove(Mailrecord::defaultPath());
   QSettings().remove("mail");
   QStandardPaths::setTestModeEnabled(false);
}


void TestMail::testQuery()
{
   Gmail::Look look;

   look.kind = Gmail::k_any;
   look.months = 0;
   QCOMPARE(Gmail::query(look),
            QString("has:attachment {filename:pdf filename:jpg "
                    "filename:jpeg} -in:sent -in:drafts"));
   look.months = 12;
   look.words = "  from:bank OR  from:power ";
   QVERIFY(Gmail::query(look).endsWith(
         " newer_than:12m (from:bank OR from:power)"));
   look.kind = Gmail::k_bills;
   QVERIFY(Gmail::query(look).contains(" {invoice bill "));
   QVERIFY(Gmail::query(look).startsWith("has:attachment filename:pdf -in"));
}


void TestMail::testSafeName_data()
{
   QTest::addColumn<QString>("name");
   QTest::addColumn<QString>("type");
   QTest::addColumn<QString>("safe");

   QTest::newRow("plain") << "bill.pdf" << "" << "bill.pdf";
   QTest::newRow("capitals") << "BILL.PDF" << "" << "BILL.pdf";
   QTest::newRow("picture") << "scan 1.JPEG" << "" << "scan 1.jpeg";
   QTest::newRow("accents") << QString::fromUtf8("re\u00e7u.pdf") << ""
                            << QString::fromUtf8("re\u00e7u.pdf");
   QTest::newRow("by type") << "bill" << "application/pdf" << "bill.pdf";
   QTest::newRow("type of picture") << "scan" << "image/jpeg" << "scan.jpg";
   QTest::newRow("up") << "../../etc/bill.pdf" << "" << "_.._etc_bill.pdf";
   QTest::newRow("drive") << "c:\\bill.pdf" << "" << "c__bill.pdf";
   QTest::newRow("hidden") << ".paperdesk.pdf" << "" << "paperdesk.pdf";
   QTest::newRow("only extension") << ".pdf" << "" << "paper.pdf";
   QTest::newRow("lines") << "a\r\nb\tc.pdf" << "" << "a b c.pdf";
   QTest::newRow("backwards") << QString::fromUtf8("bill\u202Efdp.pdf")
                              << "" << "billfdp.pdf";
   QTest::newRow("device") << "con.pdf" << "" << "_con.pdf";
   QTest::newRow("dots") << "bill...pdf" << "" << "bill.pdf";
   QTest::newRow("long") << QString(300, 'x') + ".pdf" << ""
                         << QString(120, 'x') + ".pdf";
   QTest::newRow("program") << "bill.pdf.exe" << "" << "";
   QTest::newRow("stack") << "bill.max" << "" << "";
   QTest::newRow("none") << "" << "text/plain" << "";
}


void TestMail::testSafeName()
{
   QFETCH(QString, name);
   QFETCH(QString, type);
   QFETCH(QString, safe);

   QCOMPARE(Gmail::safeName(name, type), safe);
}


void TestMail::testPapersIn()
{
   auto file = [](const QString &part, const QString &name, int size) {
      return QJsonObject {{"partId", part}, {"filename", name},
         {"body", QJsonObject {{"attachmentId", "a" + part},
                               {"size", size}}}};
   };
   QJsonObject inner {{"partId", "0"}, {"filename", ""},
      {"parts", QJsonArray {file("0.1", "first.pdf", 100),
                            file("0.2", "logo.jpg", 2000)}}};
   QJsonObject payload {{"filename", ""},
      {"headers", QJsonArray {
         QJsonObject {{"name", "from"}, {"value", "A <a@example.com>"}},
         QJsonObject {{"name", "SUBJECT"}, {"value", "Your\r\n bill"}}}},
      {"parts", QJsonArray {inner, file("1", "photo.jpg", 200000),
                            file("2", "notes.doc", 200000)}}};
   QList<Gmail::Paper> papers = Gmail::papersIn(QJsonObject {
      {"id", "m1"}, {"internalDate", "1790000000000"},
      {"payload", payload}});

   // not the little picture, nor what cannot be a stack
   QCOMPARE(papers.size(), 2);
   QCOMPARE(papers[0].name, QString("first.pdf"));
   QCOMPARE(papers[0].key(), QString("m1/0.1"));
   QCOMPARE(papers[0].attachment, QString("a0.1"));
   QCOMPARE(papers[0].from, QString("A <a@example.com>"));
   QCOMPARE(papers[0].subject, QString("Your bill"));
   QCOMPARE(papers[0].date.toMSecsSinceEpoch(), 1790000000000LL);
   QCOMPARE(papers[0].size, 100);
   QCOMPARE(papers[1].name, QString("photo.jpg"));

   // a bill does not come as a photo, though there may be one with it
   papers = Gmail::papersIn(QJsonObject {{"id", "m1"},
                                         {"payload", payload}},
                            Gmail::k_bills);
   QCOMPARE(papers.size(), 1);
   QCOMPARE(papers[0].name, QString("first.pdf"));

   // a message can be nothing but the file, or nothing at all
   QJsonObject alone = file("", "only.pdf", 5);

   papers = Gmail::papersIn(QJsonObject {{"id", "m2"}, {"payload", alone}});
   QCOMPARE(papers.size(), 1);
   QCOMPARE(papers[0].key(), QString("m2/"));
   QVERIFY(Gmail::papersIn(QJsonObject()).isEmpty());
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


//! a client which is signed in, and what it finds
struct Finder
{
   QTemporaryDir dir;
   GoogleAuth auth;
   Gmail mail;
   Browser browser;
   QStringList subjects;     //!< of each paper found
   QList<Gmail::Paper> papers;
   int finishes = 0;
   bool more = false;
   QString error;

   Finder() : auth(dir.filePath("kept.json")), mail(&auth)
   {
      mail.setRetryWait(1);
      auth.useClientFile(clientFile(dir));
      error = signIn(auth, browser);
      QObject::connect(&mail, &Gmail::found, &mail,
                       [this](const QList<Gmail::Paper> &some) {
         papers << some;
         for (const Gmail::Paper &paper : some)
            subjects << paper.subject;
      });
      QObject::connect(&mail, &Gmail::finished, &mail,
                       [this](bool is_more, const QString &why) {
         finishes++;
         more = is_more;
         error = why;
      });
   }

   //! wait for it to finish, for the nth time
   bool wait(int count)
   {
      return QTest::qWaitFor([&]() { return finishes == count; }, 20000);
   }
};


void TestMail::testFind()
{
   FakeGoogle google;
   Finder finder;
   QStringList expect;

   QCOMPARE(finder.error, QString());
   for (int i = 1; i <= 17; i++) {
      google.addMessage(QString("Bill %1").arg(i), "bill.pdf", "%PDF-1.4");
      expect.prepend(QString("Bill %1").arg(i));
   }
   google.perPage = 10;

   Gmail::Look look;

   look.words = "power";
   finder.mail.find(look);
   QVERIFY(finder.mail.busy());
   QVERIFY(finder.wait(1));
   QVERIFY(!finder.mail.busy());
   QCOMPARE(finder.error, QString());
   QVERIFY(finder.more);
   QCOMPARE(finder.subjects, expect.mid(0, 10));
   QCOMPARE(google.search, Gmail::query(look));

   // one which goes before it is looked at does no harm
   google.messages.removeAt(12);
   google.messages.insert(12, QJsonObject {{"id", "gone/away"}});
   expect.removeAt(12);
   finder.mail.findMore();
   QVERIFY(finder.wait(2));
   QCOMPARE(finder.error, QString());
   QVERIFY(!finder.more);
   QCOMPARE(finder.subjects, expect);

   // nothing more comes once it is given up
   finder.mail.find(look);
   finder.mail.stop();
   QTest::qWait(100);
   QCOMPARE(finder.finishes, 2);
   QCOMPARE(finder.subjects, expect);

   // no mail at all
   google.messages.clear();
   finder.mail.find(look);
   QVERIFY(finder.wait(3));
   QVERIFY(!finder.more);
   QCOMPARE(finder.subjects, expect);
}


void TestMail::testFindTrouble()
{
   FakeGoogle google;
   Finder finder;

   google.addMessage("Bill", "bill.pdf", "%PDF-1.4");

   // too busy, twice, and then not
   google.first << qMakePair(429, QByteArray("{}"))
                << qMakePair(403, QByteArray("{\"error\": {\"errors\": "
                       "[{\"reason\": \"userRateLimitExceeded\"}]}}"));
   finder.mail.find(Gmail::Look());
   QVERIFY(finder.wait(1));
   QCOMPARE(finder.error, QString());
   QCOMPARE(finder.subjects, QStringList("Bill"));

   // the token has ended, so another is got
   google.tokens++;
   finder.mail.find(Gmail::Look());
   QVERIFY(finder.wait(2));
   QCOMPARE(finder.error, QString());
   QCOMPARE(finder.subjects.size(), 2);

   // something which the user has to put right is said as Google says it
   google.first << qMakePair(403, QByteArray("{\"error\": {\"message\": "
                       "\"Gmail API is not enabled\", \"errors\": "
                       "[{\"reason\": \"accessNotConfigured\"}]}}"));
   finder.mail.find(Gmail::Look());
   QVERIFY(finder.wait(3));
   QCOMPARE(finder.error, QString("Google says: Gmail API is not enabled"));
   QCOMPARE(finder.subjects.size(), 2);

   // it does not try for ever
   for (int i = 0; i < 20; i++)
      google.first << qMakePair(503, QByteArray("{}"));
   finder.mail.find(Gmail::Look());
   QVERIFY(finder.wait(4));
   QVERIFY(!finder.error.isEmpty());
   QVERIFY(google.first.size() > 10);
}


void TestMail::testFetch()
{
   FakeGoogle google;
   Finder finder;
   QByteArray pdf = testFile("testpdf.pdf");
   QByteArray jpeg = testFile("colour_plasma.jpg");

   QVERIFY(!pdf.isEmpty() && !jpeg.isEmpty());
   google.addMessage("Two", "bill.pdf", pdf);
   google.addMessage("Three", "bill.pdf", "<html>Not a bill</html>");
   google.addMessage("Four", "scan.jpg", jpeg, 100000);
   google.addMessage("Five", "bill.pdf", pdf);
   Gmail::Look look;

   look.kind = Gmail::k_any;
   finder.mail.find(look);
   QVERIFY(finder.wait(1));
   QCOMPARE(finder.papers.size(), 4);

   QTemporaryDir dir;
   QList<Gmail::Fetched> got;
   QList<int> steps;
   bool done = false;

   finder.mail.fetch(finder.papers, dir.path(),
                     [&](int count) { steps << count; },
                     [&](const QList<Gmail::Fetched> &list) {
      got = list;
      done = true;
   });
   QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
   QCOMPARE(steps, QList<int>({1, 2, 3, 4}));
   QCOMPARE(got.size(), 4);

   auto data = [](const QString &path) {
      QFile file(path);

      return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
   };

   // two of the same name are kept apart
   QCOMPARE(QFileInfo(got[0].path).fileName(), QString("bill.pdf"));
   QCOMPARE(QFileInfo(got[3].path).fileName(), QString("bill.pdf"));
   QVERIFY(got[0].path != got[3].path);
   QCOMPARE(data(got[0].path), pdf);
   QCOMPARE(QFileInfo(got[1].path).fileName(), QString("scan.jpg"));
   QCOMPARE(data(got[1].path), jpeg);

   // what is not a PDF is not kept
   QCOMPARE(got[2].path, QString());
   QVERIFY(got[2].error.contains("not really a PDF"));
   QCOMPARE(finder.papers[2].subject, QString("Three"));
}


void TestMail::testRecord()
{
   QTemporaryDir dir;
   QString path = dir.filePath("record.json");

   {
      Mailrecord record(path);

      QCOMPARE(record.state("a", "1"), Mailrecord::s_new);
      QVERIFY(record.set("a", {"1", "2"}, Mailrecord::s_shown));
      QVERIFY(record.set("a", {"2"}, Mailrecord::s_added));

      // it is still added when it is shown again
      QVERIFY(record.set("a", {"1", "2"}, Mailrecord::s_shown));
   }

   Mailrecord record(path);

   QCOMPARE(record.state("a", "1"), Mailrecord::s_shown);
   QCOMPARE(record.state("a", "2"), Mailrecord::s_added);
   QCOMPARE(record.state("a", "3"), Mailrecord::s_new);
   QCOMPARE(record.state("b", "1"), Mailrecord::s_new);
}


void TestMail::testWindow()
{
   FakeGoogle google;
   Browser browser;
   QTemporaryDir files;
   QString path = setupRepo();
   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop();
   Desktopmodel *model = desktop->getModel();

   QVERIFY(!desktop->addDir(path));
   me.resize(1024, 768);
   me.show();
   QVERIFY(QTest::qWaitForWindowExposed(&me));
   desktop->selectDir(desktop->getDirIndex(path));

   google.addMessage("Power <b>March</b>", "bill.pdf",
                     testFile("testpdf.pdf"));
   google.addMessage("Sham", "sham.pdf", "nothing");
   google.addMessage("Water", "bill.pdf", testFile("testpdf.pdf"));

   me.actionGmail->trigger();

   Maildialog *dialog = me.findChild<Maildialog *>();

   QVERIFY(dialog);
   dialog->auth()->setOpener(browser.opener());

   auto pages = dialog->findChild<QStackedWidget *>();
   auto table = dialog->findChild<QTableWidget *>("papers");
   auto add = dialog->findChild<QPushButton *>("add");
   auto sign_in = dialog->findChild<QPushButton *>("signIn");
   auto status = dialog->findChild<QLabel *>("status");
   auto names = [&]() {
      QStringList list;

      for (int row = 0; row < table->rowCount(); row++)
         if (!table->isRowHidden(row))
            list << table->item(row, Maildialog::col_subject)->text();
      return list;
   };

   // first it needs the file from Google
   QCOMPARE(pages->currentIndex(), int(Maildialog::page_client));
   QVERIFY(!add->isVisible());
   dialog->useClientFile(testSrc + "/testpdf.pdf");
   QCOMPARE(pages->currentIndex(), int(Maildialog::page_client));
   QVERIFY(!dialog->findChild<QLabel *>("clientError")->text().isEmpty());
   dialog->useClientFile(clientFile(files));
   QCOMPARE(pages->currentIndex(), int(Maildialog::page_sign_in));

   // signing in can be given up, and tried again
   browser.says.clear();
   sign_in->click();
   QCOMPARE(sign_in->text(), QString("Cancel"));
   sign_in->click();
   QVERIFY(!dialog->auth()->signingIn());
   browser.says = "code=abc";
   sign_in->click();

   // then it looks without being asked
   QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(),
                             int(Maildialog::page_papers), 20000);
   QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 3, 20000);
   QCOMPARE(names(), QStringList({"Water", "Sham", "Power <b>March</b>"}));
   QCOMPARE(dialog->findChild<QLabel *>("account")->text(),
            "Signed in as " + address);
   QCOMPARE(table->item(0, Maildialog::col_from)->text(),
            QString("City Power"));
   QVERIFY(table->item(2, Maildialog::col_subject)->toolTip()
              .contains("&lt;b&gt;"));
   QTRY_VERIFY(status->text().contains("3 of them new"));

   // nothing is fetched until the user says so
   QVERIFY(!add->isEnabled());
   QVERIFY(google.asked.filter("attachments").isEmpty());
   dialog->findChild<QPushButton *>("tickAll")->click();
   QVERIFY(add->isEnabled());
   QCOMPARE(add->text(), QString("Add 3 papers"));
   add->click();

   // what is a paper goes in the inbox, which is made and shown
   QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("2 papers added"),
                            20000);
   QVERIFY(status->text().contains("sham.pdf: it is not really a PDF"));

   QDir inbox(path + "/inbox");
   auto stacks = [&]() {
      return inbox.entryList({"*.pdf"}, QDir::Files, QDir::Name);
   };
   QCOMPARE(stacks().size(), 2);
   QVERIFY(stacks().contains("bill.pdf"));
   QCOMPARE(QDir(model->getDirPath()), inbox);

   QModelIndex parent = desktop->getView()->rootIndexSource();
   QCOMPARE(model->rowCount(parent), 2);
   QVERIFY(model->getFile(model->index(0, 0, parent))->pos()
           != model->getFile(model->index(1, 0, parent))->pos());

   // the record of activity says where they came from
   QFile log(path + "/.paperlog");
   QVERIFY(log.open(QIODevice::ReadOnly));
   QVERIFY(log.readAll().contains("Gmail: "));

   // they are done with, unless the user wants to see them
   QCOMPARE(names(), QStringList("Sham"));
   auto show = dialog->findChild<QCheckBox *>("showAdded");
   show->setChecked(true);
   QCOMPARE(names().size(), 3);
   show->setChecked(false);

   // this can be undone, and done again
   QCOMPARE(model->getUndoStack()->undoText(), QString("Add files (2)"));
   model->getUndoStack()->undo();
   QVERIFY(stacks().isEmpty());
   model->getUndoStack()->redo();
   QCOMPARE(stacks().size(), 2);

   // another look finds the one which was not added, which is not new
   google.addMessage("Gas", "gas.pdf", testFile("testpdf.pdf"));
   dialog->findChild<QLineEdit *>("words")->setFocus();
   QTest::keyClick(dialog->findChild<QLineEdit *>("words"), Qt::Key_Return);
   QTRY_COMPARE_WITH_TIMEOUT(names(), QStringList({"Gas", "Sham"}), 20000);
   QTRY_VERIFY(status->text().contains("1 of them new"));
   QVERIFY(status->text().contains("2 already added"));
   QVERIFY(table->item(0, 0)->font().bold());

   // it goes in the folder shown, if the user would rather
   auto folder = dialog->findChild<QComboBox *>("folder");
   folder->setCurrentIndex(folder->findData(""));
   desktop->selectDir(desktop->getDirIndex(path + "/main"));
   table->item(0, 0)->setCheckState(Qt::Checked);
   add->click();
   QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(path + "/main/gas.pdf"), 20000);
   QTRY_COMPARE(names(), QStringList("Sham"));

   // signing out leaves nothing of the mail to see
   dialog->findChild<QPushButton *>("signOut")->click();
   QCOMPARE(pages->currentIndex(), int(Maildialog::page_sign_in));
   QCOMPARE(table->rowCount(), 0);
   QTRY_VERIFY(google.asked.contains("/revoke"));
}
