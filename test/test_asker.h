#ifndef __test_asker_h
#define __test_asker_h

#include <functional>

#include "../asker.h"
#include "suite.h"

/** Stands in for the model, with a reply lined up for each time it is
    asked, so that nothing leaves the computer */
class ScriptedBackend : public AssistantBackend
{
public:
   void ask(const QString &, const QString &prompt, const QJsonObject &,
            QObject *context, Done done) override;

   QStringList *_prompts = nullptr;   //!< each question asked
   QList<QJsonObject> _replies;       //!< what to reply to each
   QString _error;                    //!< fail with this instead
   bool _later = false;               //!< reply once the caller has returned
};

/** Tests for asking questions about papers, with a stand-in for the model */
class TestAsker : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! The model searches, reads and answers, and is told what was found
   void testRounds();

   //! The words of a question are looked for first, and dates understood
   void testWords();

   //! It cannot read a stack which no search has found
   void testOnlyFound();

   //! Folders left out are not searched, read, named or listed
   void testExcluded();

   //! It is told what is on the screen, and can read what is selected
   void testView();

   //! It can say which papers to show, which a later question can be about
   void testShow();

   //! It can suggest names and folders, which are checked, and is told what
   //! came of them
   void testChanges();

   //! It can suggest folders to make, stacks to split or put together, and
   //! what to throw away
   void testArrange();

   //! It has only so many turns, and is told when it is the last
   void testLimits();

   //! Quotes which are not on the page, and unknown stacks, are dropped
   void testSources();

   //! A question can follow on, be given up on, or fail
   void testFollowOn();
   void testStop();

   //! Something to do to many papers is done a batch at a time
   void testJob();

   //! A job goes on past whatever happens to its papers, or to a batch
   void testJobChanges();

   //! Names and text are found in a real folder, and pages read
   void testLocalSource();

   //! Papers are found by facts about them, which each answer adds to
   void testFacts();

   //! Facts are kept in a real stack's file, which is otherwise as it was
   void testKeepFacts();

   //! Notes on the filing go with each question, and can be drafted
   void testGuide();

   //! a question waits for a source which has to ask a server
   void testSlowSource();

   //! notes about the filing cannot be lost while they are fetched
   void testSlowGuide();

   //! The pane shows the answer, with links to its pages
   void testPane();

   //! It keeps up to date what it says of how much can be found
   void testPaneWarning();

   //! It shows papers which were asked for, and brings them back
   void testPaneShows();

   //! It lists changes suggested, and makes only those the user agrees to
   void testPaneChanges();

   //! It says what is to be split, put together, made or thrown away
   void testPaneArrange();

   //! It goes through a job a batch at a time, as the user agrees to each
   void testPaneJob();
};

#endif
