#ifndef TEST_CLAUDEAPI_H
#define TEST_CLAUDEAPI_H

#include <QObject>

#include "suite.h"

/** Tests for asking Claude with an API key. Something on this computer
    stands in for Anthropic, so nothing leaves it */
class TestClaudeApi : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   void init();
   void cleanup();

   //! The question is sent as Anthropic wants it, with the key
   void testAsk();

   //! Replies are read, and what is wrong with them is said
   void testParse_data();
   void testParse();

   //! The key is kept apart from the settings, and can be forgotten
   void testKey();

   //! With no key, or the wrong one, it says so
   void testNoKey();

   //! It asks again when Anthropic is busy, but not for ever
   void testBusy();

   //! It can be stopped, and is given up when what asked has gone
   void testStopped();

   //! The assistant is reached in the way which is chosen
   void testVia();

   //! The options take a key, try it, and can forget it
   void testOptions();

   //! It says when Anthropic cannot be reached
   void testNoNetwork();
};

#endif
