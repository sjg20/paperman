#include <QtTest/QtTest>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "../help.h"
#include "../mainwindow.h"
#include "../options.h"
#include "../xmlconfig.h"
#include "../viewerwindow.h"
#include "test_help.h"


void TestHelp::openUrl(const QUrl &url)
{
   _opened << url;
}

void TestHelp::init()
{
   _opened.clear();

   // nothing is opened in a real web browser
   QDesktopServices::setUrlHandler("https", this, "openUrl");
}

void TestHelp::cleanup()
{
   QDesktopServices::unsetUrlHandler("https");
}

void TestHelp::testUrl()
{
   const QString base = "https://paperman.readthedocs.io/en/latest/";

   QCOMPARE(Help::base().toString(), base);
   QCOMPARE(Help::url({}).toString(), base);
   QCOMPARE(Help::url({"keys", ""}).toString(), base + "keys.html");
   QCOMPARE(Help::url({"options", "updates-and-reports"}).toString(),
            base + "options.html#updates-and-reports");

   QCOMPARE(Help::topic(Help::Count).page, QString());
   QVERIFY(Help::show(Help::OptionsLook));
   QCOMPARE(_opened, QList<QUrl>{QUrl(base + "options.html#look")});
}

void TestHelp::testAnchor()
{
   QCOMPARE(Help::anchor("The scan panel"), QString("the-scan-panel"));
   QCOMPARE(Help::anchor("Updates and reports"),
            QString("updates-and-reports"));
   QCOMPARE(Help::anchor("  What's new?  "), QString("what-s-new"));
   QCOMPARE(Help::anchor("ADF and Duplex"), QString("adf-and-duplex"));
   QCOMPARE(Help::anchor("--"), QString());
}

/* Each page of the guide which Paperman opens must be in doc/, and each
   section must be the title of a section there, as an anchor */
void TestHelp::testTopicsInGuide()
{
   // a title is a line with a line of =, -, ~ or ^ under it
   QRegularExpression underline("^([=~^-])\\1{2,}$");

   for (int id = 0; id < Help::Count; id++) {
      Help::Topic topic = Help::topic(Help::Id(id));
      QString page = topic.page.isEmpty() ? "index" : topic.page;
      QFile file("doc/" + page + ".rst");

      QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text),
               qPrintable(QString("Topic %1: no %2").arg(id)
                          .arg(file.fileName())));
      if (topic.section.isEmpty())
         continue;

      QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
      QStringList anchors;

      for (int i = 1; i < lines.size(); i++)
         if (underline.match(lines[i]).hasMatch() && !lines[i - 1].isEmpty())
            anchors << Help::anchor(lines[i - 1]);
      QVERIFY2(anchors.contains(topic.section),
               qPrintable(QString("Topic %1: no section '%2' in %3")
                          .arg(id).arg(topic.section, file.fileName())));
   }
}

void TestHelp::testButton()
{
   QDialog dialog;
   QVBoxLayout *layout = new QVBoxLayout(&dialog);
   QPushButton *other = new QPushButton("Other", &dialog);
   QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Close,
                                                &dialog);
   int closed = 0;

   layout->addWidget(other);
   layout->addWidget(box);
   connect(box, &QDialogButtonBox::rejected, &dialog,
           [&closed] { closed++; });

   QPushButton *help = Help::addButton(box, Help::Names);
   QCOMPARE(help->objectName(), QString("help"));
   QCOMPARE(box->buttonRole(help), QDialogButtonBox::HelpRole);

   // pressing it opens the topic and leaves the dialog open
   help->click();
   QCOMPARE(_opened, QList<QUrl>{Help::url(Help::topic(Help::Names))});
   QCOMPARE(closed, 0);

   // so does F1 anywhere in the dialog
   dialog.show();
   QVERIFY(QTest::qWaitForWindowExposed(&dialog));
   dialog.activateWindow();
   QVERIFY(QTest::qWaitForWindowActive(&dialog));
   other->setFocus();
   QTest::keyClick(other, Qt::Key_F1);
   QCOMPARE(_opened.size(), 2);
   QCOMPARE(_opened[1], Help::url(Help::topic(Help::Names)));

   // a dialog without a button box has a button of its own
   QDialog plain;
   QPushButton *own = Help::makeButton(&plain, Help::Activity);
   QCOMPARE(own->parent(), &plain);
   own->click();
   QCOMPARE(_opened.size(), 3);
   QCOMPARE(_opened[2], Help::url(Help::topic(Help::Activity)));
}

void TestHelp::testOptions()
{
   if (!xmlConfig)
      new XmlConfig ();

   Options opt(nullptr, nullptr);
   const QList<QPair<QWidget *, Help::Id>> tabs = {
      {opt.scan, Help::OptionsScan},
      {opt.look, Help::OptionsLook},
      {opt.files, Help::OptionsFiles},
      {opt.updates, Help::OptionsUpdates},
      {opt.assistantTab, Help::OptionsAssistant},
   };

   QCOMPARE(opt.tabWidget->count(), tabs.size());
   for (const auto &tab : tabs) {
      opt.tabWidget->setCurrentWidget(tab.first);
      opt.help->click();
      QCOMPARE(_opened.last(), Help::url(Help::topic(tab.second)));
   }
   QCOMPARE(_opened.size(), tabs.size());

   // while the pattern for new stacks is being typed, its own section
   opt.show();
   QVERIFY(QTest::qWaitForWindowActive(&opt));
   opt.tabWidget->setCurrentWidget(opt.files);
   opt.stackPattern->setFocus();
   QTRY_VERIFY(opt.stackPattern->hasFocus());
   opt.help->click();
   QCOMPARE(_opened.last(), Help::url(Help::topic(Help::StackNames)));
}

void TestHelp::testMenu()
{
   Mainwindow me;
   const QList<QPair<QString, Help::Id>> items = {
      {"actionGuide", Help::Guide},
      {"actionKeys", Help::Keys},
      {"actionTroubleshooting", Help::Troubleshooting},
   };

   for (const auto &item : items) {
      QAction *act = me.findChild<QAction *>(item.first);

      QVERIFY2(act, qPrintable(item.first));
      act->trigger();
      QCOMPARE(_opened.last(), Help::url(Help::topic(item.second)));
   }
   QCOMPARE(me.findChild<QAction *>("actionGuide")->shortcut(),
            QKeySequence(Qt::Key_F1));
}

void TestHelp::testViewer()
{
   Viewerwindow win;
   QAction *act = win.findChild<QAction *>("guide");

   QVERIFY(act);
   QCOMPARE(act->shortcut(), QKeySequence(QKeySequence::HelpContents));
   act->trigger();
   QCOMPARE(_opened, QList<QUrl>{Help::url(Help::topic(Help::Viewer))});
}
