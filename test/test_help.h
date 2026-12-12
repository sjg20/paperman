#ifndef TEST_HELP_H
#define TEST_HELP_H

#include <QObject>
#include <QUrl>

#include "suite.h"

/** Tests for opening the user guide at the part which describes what the
    user is looking at */
class TestHelp : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

public slots:
   //! takes the place of the web browser, noting each address opened
   void openUrl(const QUrl &url);

private slots:
   void init();
   void cleanup();

   //! Addresses are made from a page and a section of the guide
   void testUrl();

   //! Section titles become anchors as Sphinx makes them
   void testAnchor();

   //! Every part of the guide which Paperman opens is in doc/
   void testTopicsInGuide();

   //! The Help button and F1 in a dialog open the topic it gives
   void testButton();

   //! The Options dialog's Help opens the part for the tab shown
   void testOptions();

   //! The Help menu opens the guide
   void testMenu();

   //! Paperman Viewer's menu opens its page of the guide
   void testViewer();

private:
   QList<QUrl> _opened;
};

#endif // TEST_HELP_H
