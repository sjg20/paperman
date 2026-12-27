#ifndef __test_mcp_h
#define __test_mcp_h

#include "suite.h"

/** Tests for letting an AI app search and read papers */
class TestMcp : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! An app which starts with a greeting is served, in the version it uses
   void testGreeting();

   //! One whose requests stand alone is too, if each has what it should
   void testStandalone();

   //! Lines which are not requests are refused, or need no answer
   void testBadLines();

   //! What the model gets wrong is explained to it
   void testChecks();

   //! Papers are found and read, and folders listed
   void testTools();

   //! Folders left out cannot be reached, whatever they are called
   void testExcluded();

   //! A request can be given up on
   void testCancel();

   //! The program itself serves a repository until the app has finished
   void testProgram();

   //! It uses the first repository set up, and says if there is none
   void testRepository();
};

#endif
