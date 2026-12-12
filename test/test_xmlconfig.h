#ifndef TEST_XMLCONFIG_H
#define TEST_XMLCONFIG_H

#include <QObject>

#include "suite.h"

class XmlConfig;

/** Tests the settings which Paperman keeps in its own XML file */
class TestXmlConfig : public Suite
{
   Q_OBJECT

public:
   using Suite::Suite;

private slots:
   void init();
   void cleanup();

   //! Values set are given back, and a default is kept once asked for
   void testValues();

   //! Settings written to the file are read back by a new object
   void testRoundTrip();

   //! A file in the form the earlier code wrote is read as it was
   void testOldFile();

   //! Reading with no file writes one, and a foreign file is ignored
   void testMissingAndForeign();

   //! The global follows the object, and is cleared when it goes
   void testGlobal();

private:
   //! makes a config for the file @p name in _dir
   XmlConfig *make(const QString &name);

   XmlConfig *_saved;
   QString _dir;
};

#endif // TEST_XMLCONFIG_H
