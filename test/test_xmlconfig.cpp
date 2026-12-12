#include <QtTest/QtTest>
#include <QDomDocument>
#include <QTemporaryDir>

#include "../xmlconfig.h"
#include "test_xmlconfig.h"

static QTemporaryDir *tmp_dir;

void TestXmlConfig::init()
{
   // other suites may have made the program's own; keep it out of the way
   _saved = xmlConfig;
   xmlConfig = nullptr;
   tmp_dir = new QTemporaryDir;
   QVERIFY(tmp_dir->isValid());
   _dir = tmp_dir->path();
}

void TestXmlConfig::cleanup()
{
   delete xmlConfig;
   xmlConfig = _saved;
   delete tmp_dir;
   tmp_dir = nullptr;
}

XmlConfig *TestXmlConfig::make(const QString &name)
{
   XmlConfig *config = new XmlConfig;

   config->setFilePath(_dir + "/" + name);
   config->setCreator("MaxView");
   config->setVersion("0.3");
   return config;
}

void TestXmlConfig::testValues()
{
   XmlConfig *config = make("values.xml");

   config->setStringValue("NAME", "fi-8950");
   config->setIntValue("COUNT", -42);
   config->setBoolValue("ON", true);
   QCOMPARE(config->stringValue("NAME"), QString("fi-8950"));
   QCOMPARE(config->intValue("COUNT"), -42);
   QCOMPARE(config->boolValue("ON"), true);

   // a default is kept, so asking again with another gives the first
   QCOMPARE(config->intValue("UNSET", 7), 7);
   QCOMPARE(config->intValue("UNSET", 3), 7);
   QCOMPARE(config->boolValue("UNSET_FLAG", true), true);
   QCOMPARE(config->boolValue("UNSET_FLAG"), true);
   QCOMPARE(config->stringValue("UNSET_TEXT", "a"), QString("a"));
   QCOMPARE(config->stringValue("UNSET_TEXT"), QString("a"));
   QCOMPARE(config->stringValue("UNSET_EMPTY"), QString());

   // text which is not a number gives 0, and anything but "true" is false
   config->setStringValue("COUNT", "many");
   QCOMPARE(config->intValue("COUNT", 5), 0);
   config->setStringValue("ON", "yes");
   QCOMPARE(config->boolValue("ON", true), false);

   QCOMPARE(config->filepath(), _dir + "/values.xml");
   QCOMPARE(config->absConfDirPath(), _dir + "/");
}

void TestXmlConfig::testRoundTrip()
{
   XmlConfig *config = make("trip.xml");

   config->setStringValue("TEXT", "a \"quoted\" <tag> & more");
   config->setIntValue("NUM", 123456);
   config->setBoolValue("FLAG", false);
   config->setStringValue("", "");
   config->writeConfigFile();
   delete config;
   QVERIFY(!xmlConfig);

   config = make("trip.xml");
   config->readConfigFile();
   QCOMPARE(config->stringValue("TEXT"), QString("a \"quoted\" <tag> & more"));
   QCOMPARE(config->intValue("NUM"), 123456);
   QCOMPARE(config->boolValue("FLAG", true), false);

   /* the file keeps the form the earlier code wrote; the order of the
      attributes is not fixed, so look at the parsed form */
   QFile file(_dir + "/trip.xml");

   QVERIFY(file.open(QIODevice::ReadOnly));
   QByteArray text = file.readAll();

   QVERIFY(text.startsWith("<!DOCTYPE QXmlConfig>\n"));

   QDomDocument doc;

   QVERIFY(doc.setContent(text));
   QDomElement root = doc.documentElement();

   QCOMPARE(root.tagName(), QString("QXmlConfig"));
   QCOMPARE(root.attribute("version"), QString("0.3"));
   QCOMPARE(root.attribute("creator"), QString("MaxView"));

   QMap<QString, QString> items;

   for (QDomElement item = root.firstChildElement(); !item.isNull();
        item = item.nextSiblingElement()) {
      QCOMPARE(item.tagName(), QString("config_item"));
      items[item.attribute("key")] = item.attribute("value");
   }
   QCOMPARE(items.size(), 4);
   QCOMPARE(items["NUM"], QString("123456"));
   QCOMPARE(items["FLAG"], QString("false"));
}

void TestXmlConfig::testOldFile()
{
   QFile file(_dir + "/old.xml");

   QVERIFY(file.open(QIODevice::WriteOnly));
   file.write("<!DOCTYPE QXmlConfig>\n"
              "<QXmlConfig version=\"0.3\" creator=\"MaxView\">\n"
              "<config_item key=\"\" value=\"\"/>\n"
              "<config_item key=\"LAST_DEVICE\" value=\"fujitsu:fi-8950:1\"/>\n"
              "<config_item key=\"SCAN_BLANK_THRESHOLD\" value=\"500\"/>\n"
              "<config_item key=\"SCAN_USE_JPEG\" value=\"true\"/>\n"
              "<config_item key=\"NO_VALUE\"/>\n"
              "</QXmlConfig>\n");
   file.close();

   XmlConfig *config = make("old.xml");

   // what is read goes over what is set already
   config->setIntValue("SCAN_BLANK_THRESHOLD", 100);
   config->setIntValue("SCAN_SINGLE", 3);
   config->readConfigFile();
   QCOMPARE(config->stringValue("LAST_DEVICE"),
            QString("fujitsu:fi-8950:1"));
   QCOMPARE(config->intValue("SCAN_BLANK_THRESHOLD"), 500);
   QCOMPARE(config->intValue("SCAN_SINGLE"), 3);
   QCOMPARE(config->boolValue("SCAN_USE_JPEG"), true);

   // an item with no value is skipped
   QCOMPARE(config->stringValue("NO_VALUE", "unset"), QString("unset"));
}

void TestXmlConfig::testMissingAndForeign()
{
   XmlConfig *config = make("new.xml");

   config->setIntValue("SCAN_SINGLE", 2);
   config->readConfigFile();
   QVERIFY(QFile::exists(_dir + "/new.xml"));
   QCOMPARE(config->intValue("SCAN_SINGLE"), 2);
   delete config;

   config = make("new.xml");
   config->readConfigFile();
   QCOMPARE(config->intValue("SCAN_SINGLE"), 2);

   // another creator's file is left alone
   config->setCreator("Other");
   config->setIntValue("SCAN_SINGLE", 9);
   config->readConfigFile();
   QCOMPARE(config->intValue("SCAN_SINGLE"), 9);

   // as is one which is not this kind of file, or not XML at all
   QFile file(_dir + "/bad.xml");

   QVERIFY(file.open(QIODevice::WriteOnly));
   file.write("<!DOCTYPE Other>\n<Other creator=\"MaxView\">\n"
              "<config_item key=\"SCAN_SINGLE\" value=\"4\"/>\n</Other>\n");
   file.close();
   config->setCreator("MaxView");
   config->setFilePath(_dir + "/bad.xml");
   config->readConfigFile();
   QCOMPARE(config->intValue("SCAN_SINGLE"), 9);

   QVERIFY(file.open(QIODevice::WriteOnly));
   file.write("not xml <");
   file.close();
   config->readConfigFile();
   QCOMPARE(config->intValue("SCAN_SINGLE"), 9);
}

void TestXmlConfig::testGlobal()
{
   XmlConfig *config = new XmlConfig;

   QCOMPARE(xmlConfig, config);

   // a second takes over, and deleting the first leaves it in place
   QTest::ignoreMessage(QtWarningMsg, "XmlConfig: there is one already");
   XmlConfig *second = new XmlConfig;

   QCOMPARE(xmlConfig, second);
   delete config;
   QCOMPARE(xmlConfig, second);
   delete second;
   QVERIFY(!xmlConfig);
}
