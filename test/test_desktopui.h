#ifndef TEST_DESKTOPUI_H
#define TEST_DESKTOPUI_H

#include <QObject>

#include "suite.h"

class Desktopmodel;
class Desktopview;
class File;
class Mainwindow;
class QModelIndex;
class QPixmap;

/** Tests which drive the desktop through real UI events (mouse clicks,
    key presses and QAction triggers) rather than calling the underlying
    operations directly. These check that what the user does with the
    mouse and keyboard produces the behaviour they see on screen */
class TestDesktopUi: public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! pages being dragged are shown small, however many there are
   void testDragImage();

   //! the marker shows where a drop goes, in a column and in rows of pages
   void testDropMarker();

   //! the view mode chosen is the one shown after a restart
   void testViewModeRestored();

   //! each view mode starts with its own layout, not the last one used
   void testViewModeLayout();

   //! what opening a folder reads is measured, stack by stack
   void testFolderIo();

   //! what showing a stack reads is measured, to its page and its strip
   void testStackIo();

   //! a stack with a cover shows the cover on its cover page, takes its
   //! size, and shows its other pages shrunk to fit; clearing the cover
   //! and undo each bring back how it was
   void testDeskCover();

   //! a cover on a page other than the one shown is found after the
   //! stacks are read, and is known again next time without looking
   void testDeskCoverFound();

   //! pages are put in a new order by dragging them in the page list, or
   //! with Ctrl and an arrow key, taking their marks for removal with them
   void testDropIntoPages();
   void testReorderInStrip();

   //! a stack is told from a desk by the whole of its index's ID, which
   //! is a 64-bit address whose lower half may be small
   void testStackIndexId();

   //! a stack's page number is drawn on the desk's own background
   void testPageNumberBackground();

   //! The stacks get a good share of the window on a first run
   void testStacksGetRoom();

   //! Each view of the page pane has its own first-run layout
   void testFirstRunViews();

   //! With no size saved, the window takes most of the screen
   void testFirstWindowFitsScreen();

   //! Test that clicking a stack selects it and clicking space deselects
   void testClickSelectsStack();
   void testFocusSelectsNothing();

   //! Test that ctrl-click adds a second stack to the selection
   void testPressKeepsStackShown();
   void testCtrlClickMultiSelect();
   void testShiftClickSelectsRange();

   //! Test that double-clicking a stack opens it in the page view
   void testDoubleClickOpensStack();

   //! Test the swap-view action returns from page view to the desktop
   void testSwapViewAction();

   //! Test moving between stacks with the toolbar prev/next buttons
   void testToolbarOneScanButton();
   void testToolbarStackNavigation();

   //! Test flipping pages with the toolbar page prev/next buttons
   void testToolbarPageNavigation();

   //! Test stack navigation wraps at either end
   void testStackNavigationWraps();

   //! Test the rotate and flip actions transform the current page
   void testRotateActions();

   //! Test rotating one page in the preview pane keeps the selection
   void testRotatePageKeepsSelection();

   //! Test rotating in the page view does not move the preview pane's page
   void testRotatePageViewKeepsPreviewPage();

   //! Test a rotated page's preview thumbnail is ready at once
   void testRotatePreviewThumbnailReady();

   //! Test rotating a stack which has not been viewed yet
   void testRotateUnloadedStack();

   //! Test a stack selected before it has been read shows its pages later
   void testSelectUnloadedStack();

   //! Test the Edit->Select-all menu action selects every stack
   void testSelectAllAction();

   //! Test combining stacks with the stack action, then menu undo/redo
   void testStackAndMenuUndo();

   //! The stack pane marks the stacks found and draws the rest faintly
   void testViewFind();

   //! Typing in the Find box picks stacks out without hiding any
   void testFindStacks();

   //! The Activity window lists what was done and goes to each stack
   void testActivityWindow();

   //! Put back in the Activity window, and showing one person's doings
   void testActivityPutBack();
   void testActivityPutBackDeleted();
   void testActivityServer();

   //! Test searching folders for a stack and locating its folder
   void testSearchAndLocate();

   //! Ctrl-S opens the folder search, which finds a stack by name
   void testSearchSameName();
   void testUndoDeleteAfterSearch();

   //! stacks in several folders can be named and moved as one step, whatever
   //! is being shown
   void testFileStacks();

   //! pages taken out of a stack get the name asked for, if it is free
   void testUnstackNames();

   //! folders can be made, and undone, with the tree staying as it is
   void testMakeFolders();

   //! stacks anywhere can be split, put together and moved to the trash
   void testArrangeFiles();
   void testSearchKey();

   //! Test searching for text on the stacks' pages
   void testTextSearch();

   //! Test that the Escape key leaves search mode
   void testSearchEscapeReturns();

   //! Test that repeated searches show the right results each time
   void testRepeatedSearch();

   //! Test changing directory by clicking a folder in the tree
   void testDirTreeNavigation();

   //! Test emailing a stack puts it on the clipboard and gives it to the
   //! mail program
   void testEmailSingleStack();

   //! Test emailing with Gmail opens its compose page instead
   void testEmailWithGmail();

   //! Test emailing several stacks packs them into a zip first
   void testEmailMultipleStacksZips();

   //! Test emailing a stack as PDF converts it first
   void testEmailAsPdfConverts();

   //! Test copying a stack puts a PDF on the clipboard without a browser
   void testCopyAsPdf();

   //! Test dragging a stack onto a folder in the tree moves it there
   void testDragDropToFolder();
   void testDropFiles();
   void testDropFilesOnStack();

   //! The stacks can be listed with their details, sorted by any of them
   void testDetailsView();

   //! The stacks picked in the list are those selected on the desktop
   void testDetailsSelection();

   //! The list keeps up with the stacks, and renames them
   void testDetailsChanges();
   void testStackSelectsDest();

   //! Ctrl-M moves the stacks chosen to a folder, or copies them
   void testMoveKey();
   void testGoToFolder();
   void testCopyKey();

   //! Ctrl-M moves a stack found by a search, from its own folder
   void testMoveFoundKey();

   //! Repositioning a stack on the desk moves it, persists and undoes
   //! a stack dragged a little way moves by that much
   void testShortDrag();
   void testDragBesideStack();
   void testBoxFocus();
   void testPageNumberFits();
   void testRemotePageCounts();

   //! Alt with an arrow key nudges the stacks selected
   void testNudge();
   void testKeysScroll();

   void testMoveStackOnDesk();

   //! A multi-selected group dropped on a folder moves together and
   //! one undo brings the whole group back
   void testDragDropGroupToFolder();

   //! The same group drop against a remote repository moves the
   //! files on the server, with undo
   void testRemoteGroupMoveViaUi();

   //! Test importing files from a directory and moving one in
   void testImportFlow();

   //! Test scanning into a new stack with the fake scanner
   void testScanIntoStack();
   void testScanCommandLine();
   void testScanCommandLineBlank();

   //! Test adding and removing a repository, with undo and redo
   void testRepositoryAddRemoveUndo();

   //! Return in the name box finishes the name and goes no further
   void testRenameReturnStaysPut();

   //! Test renaming a stack by typing into the item editor
   void testRenameStackViaEditor();

   //! pages are read in the background through a refresh, and it shows
   void testReadingStatus();

   //! work which takes a while is listed, and stopped, in one window
   void testBackgroundJobs();

   //! the stack menu is short, and every item in it has a shortcut
   void testStackMenu();

   //! the Background work window is opened from the View menu
   void testBackgroundInViewMenu();

   //! Ctrl with an arrow key moves the focus, which is marked
   void testStackFocus();

   //! A name from the assistant is offered in the name editor
   void testSuggestName();

   //! Pages which say nothing are read before a name is asked for
   void testSuggestNameReadsPages();

   //! The window for checking names gives back what is to be renamed
   void testNamesDialog();

   //! Several stacks are named together, and the names checked together
   //! Folders are suggested for stacks, checked, and the stacks moved
   void testSuggestFolder();

   //! questions about the papers have a window, once turned on, whose
   //! links go to the page
   void testAskAboutPapers();
   void testAskPane();

   //! Anything the assistant can suggest is done as one step
   void testAskArrange();
   void testAskPaneReopens();

   //! a stack loaded before it is first drawn gets its preview
   void testLoadedEarly();

   void testSuggestNames();

   //! Names which come after the user has moved on do not get in the way
   void testSuggestNameMovedOn();

   //! The assistant's way of dividing a stack is shown, changed and done
   void testSuggestSplit();

   //! Test the year/month directory filter hides other years
   void testDirFilterHidesOtherYears();

   //! An operation started while another is running must not take the
   //! progress bar away from the one still going
   void testOverlappingOperations();

   //! File > Add server attaches a server and remembers it, once
   void testAddServer();
   void testLoginNeeded();
   void testLoginBox();

   //! a server which keeps the papers encrypted is joined with an invite
   //! code, choosing a password, and the recovery code is shown once
   void testLoginInvite();
   void testBrowserKeys();

private:
   /** Set up a repo in a shown Mainwindow, returning the model and the
       index of the repo root

      \param me        Mainwindow to use
      \param model     Returns the desktop model
      \param repo_ind  Returns the source-model index of the repo root */
   void setupShown(Mainwindow *me, Desktopmodel *&model,
                   QModelIndex &repo_ind);

   //! Get the proxy index of the desktop item in the given row
   QModelIndex itemIndex(Desktopview *view, int row);

   //! Click the centre of the given desktop item
   void clickItem(Desktopview *view, int row,
                  Qt::KeyboardModifiers modifiers = Qt::NoModifier);

   //! the preview the model gives a stack on the desk
   static QPixmap shownPixmap(Desktopmodel *model, const QModelIndex &stack);

   //! a page's preview, as the stack holds it, whatever the desk shows
   static QPixmap pagePreview(File *f, int pagenum);
};

#endif // TEST_DESKTOPUI_H
