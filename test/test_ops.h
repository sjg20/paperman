#ifndef TEST_OPS_H
#define TEST_OPS_H

#include <QObject>

#include "suite.h"

class QTemporaryDir;

class Desktopmodel;
class Mainwindow;
class TreeItem;

class TestOps: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

private slots:
   void testStartup();
   void testAddRepos();

   // Test duplicating a stack
   void testDuplicate();

   // Test duplicating a stack and then undoing it
   void testDuplicateUndo();

   // Test duplicating a stack, combining the two and then undoing it
   void testDuplicateStackUndo();
   void testUnstackPage();

   //! Duplicate a PDF as a Max file and then that as a PDF
   void testDuplicateMax();

   //! Test duplication of odd and even pages
   void testDuplicateEvenOdd();

   //! Test the booklet reading-order calculation
   void testBookletOrder();

   //! Test unfolding a booklet stack into sequential pages, with undo
   void testUnfoldBooklet();

   //! Test deleting of one or more stacks
   void testDeleteStacks();

   //! Deleting a JPEG stack, and undoing it, takes each of its pages
   void testDeleteJpegStack();

   //! Deleting pages of a PDF stack, and undoing it
   void testDeletePdfPages();

   //! Test unstacking stacks
   void testUnstackStacks();

   //! Test renaming stacks
   void testRenameStack();

   //! A stack's extension, left in its new name, is not added again
   void testRenameStackExt();

   //! Test renaming a page
   void testRenamePage();

   //! a stack's pages can be put in a new order, and back with undo
   void testReorderPages();

   //! Test creating a dir
   void testCreateDir();

   //! Somewhere to keep papers is offered once, when there is nowhere
   void testOfferRepository();

   //! Test creating a dir in a repository reached through a symlink
   void testCreateDirThroughSymlink();

   //! Test creating a dir inside a directory not in the cache
   void testCreateDirInNewParent();

   //! The model says where a stack went when it moves
   void testStackMoved();

   //! Test moving a file to a different directory
   void testMoveToDir();
   void testStackConverts();
   void testStackOnPdf();
   void testStackAtPage();

   //! A page which is turned loses its words and is read again
   void testTurnedPageReadAgain();

   //! What is done to stacks is written in the record of activity
   void testActivityRecorded();
   void testActivityDetail();

   //! Reversing the pages of several stacks, as one step to undo
   void testReversePages();
   void testRemoveAlternatePages();

   //! Dividing a stack into several, with names, as one step to undo
   void testSplitStack();
   void testPagesLeaveSize();
   void testMoveToShownDir();

   //! Test changing to a different directory
   void testChangeDir();

   //! Test deleting an empty directory
   void testDeleteDir();

   //! Test renaming a directory
   void testRenameDir();

   //! Test that findFolders suggests the next month directory
   void testFindFoldersSuggestsMonth();

   //! Test that findFolders via the desktop path suggests the next month
   void testFindFoldersSuggestsMonthViaDesktop();

   //! Test that findFolders works after a cache refresh
   void testFindFoldersSuggestsMonthAfterRefresh();

   //! Test that findFolders finds folders for other years by name
   void testFindFoldersOtherYear();

   //! the trash is not offered as a folder, nor its stacks found
   void testFindHidesTrash();

   //! Test finding stacks which have been added, renamed, moved or deleted
   void testFindChangedFiles();

   //! Test that the print options count pages correctly
   void testPrintCountPages();

   //! Test printing the selected stacks to a PDF file
   void testPrintToPdf();

   //! Test the options dialog loads and saves scan settings
   //! a stack's name may hold dots, and keeps them when it is renamed
   void testNameWithDots();

   //! facts are kept in a stack, with undo, and go with a new name
   void testStackFacts();

   //! several stacks renamed together are one step to undo
   void testRenameStacks();

   //! a conversion stopped part-way leaves nothing behind
   void testConvertStopped();

   void testOptionsDialog();

   //! The Options dialog shows, explains and keeps the stack-name pattern
   void testOptionsStackName();

private:
   //! Setup the test repo and return its model and root index
   void getTestRepo(Mainwindow *me, Desktopmodel*& model,
                     QModelIndex& repo_ind);

   void duplicate(Mainwindow *me, QModelIndex &repo_ind);

   /**
    * @brief Get ready to duplicate a stack
    * @param me       Mainwindow
    * @param repo_ind Returns index of the repo being used
    * @param max_ind  Returns index of the max file
    */
   void prepareDuplicate(Mainwindow *me, QModelIndex &repo_ind,
                         QModelIndex &max_ind);

};

#endif // TEST_OPS_H
