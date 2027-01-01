/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
 .
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/

#include "asker.h"
#include "askpane.h"
#include "serverchanges.h"
#include "docfacts.h"

class Assistant;
class OcrPage;
class QCheckBox;
class QFrame;
class QKeyEventTransition;
class QLineEdit;
class QSplitter;
class QTimer;
class QToolBar;
class QToolButton;
class QTreeView;

class QListWidgetItem;

class Desktopdelegate;
class Desktopdetails;
class Desktopitem;
class Desktopmodel;
class Desktopmodelconv;
class Desktopproxy;
class Desktopview;
class QListView;
class QStackedWidget;
class Dirmodel;
class Dirproxy;
class Dirview;
class Folderlist;
class Foldersel;
class Mainwidget;
class Paperstack;
class Pagewidget;
struct file_info;
class Desk;
class Operation;
class Toolbar;
class TreeItem;

struct err_info;
struct file_info;


#include <QHash>
#include <QAbstractItemModel>
#include <QDialog>
#include <QLabel>
#include <QUrl>

#include <QSet>
#include <functional>
#include <memory>

#include "qsplitter.h"
#include "qstring.h"
#include "qwidget.h"
#include "desk.h"
#include "dirmodel.h"
#include "ui_toolbar.h"
#include "ui_move.h"


/** a DesktopWidget is a splitter with a directory tree on the left and a
Desktopview on the right (containing thumbnails). Users can navigate the
directory tree, and click on a directory, which then becomes the current
directory. This class will then display that directory and allow the user
to work with the thumbnails in it. The parent is a Mainwidget

All QModelIndex parameters here refer to the proxy model _dir_proxy
*/

class Desktopwidget : public QSplitter //QWidget
   {
   Q_OBJECT
   friend class TestAsync;
   friend class TestTraffic;
   friend class TestDesktopUi;
   friend class TestOps;
   friend class TestScreenshots;
   friend class TestVideo;

public:
   /** construct a desktop widget */
   Desktopwidget (QWidget *parent = 0);

   /** destroy a desktop widget */
   ~Desktopwidget ();

   /** Choose a folder by typing part of its name, as the pscan dialogue
       does, and open it */
   void goToFolder();

   //! Add the given list of extra repositories
   QList<err_info> addRepositories(const QStringList& dirs);

   /** Add every repository served by a remote paperman-server as
    *  top-level items, without waiting for the server.  If it requires
    *  authentication and no valid cached token is found, prompts for
    *  credentials and retries.  @p done is called once the server's
    *  repositories are in the tree, or with why not. */
   void addRemoteServer(const QUrl &baseUrl,
                        std::function<void (const QString &error)> done);

   /** Tell whether a request failed for want of a login: the server asks
    *  for one and the token kept, if any, was refused. How that is said
    *  depends on where it comes from: "HTTP 401" from the code which
    *  waits for a reply, "Host requires authentication" from Qt, the
    *  server's own "Invalid or missing credentials", or just the
    *  "Unauthorized" of the reply, which is all a browser passes on
    *
    *  @param message  the error
    *  @returns true if it is one of those, so a login should be asked for */
   static bool isAuthError(const QString &message);

   //! what someone gave to log in to a server
   struct Credentials
      {
      Dirmodel::LoginKind kind = Dirmodel::LoginKind::Password;
      QString user;
      QString code;       //!< the invite or recovery code, if any
      QString password;   //!< the password, or the new one chosen
      };

   /** Show a username/password box for @p baseUrl, without waiting for
    *  the answer.  A server which keeps the papers encrypted also lets
    *  someone log in with an invite code, or the recovery code, choosing
    *  a password, and the box offers those if @p features says so
    *
    *  @param baseUrl   the server to log in to
    *  @param features  the server's features, from /v1/status
    *  @param done      called when the box is closed: @c ok is false if
    *                   the user cancels or leaves a field blank */
   void askForCredentials(const QUrl &baseUrl, const QStringList &features,
         std::function<void (bool ok, const Credentials &creds)> done);

   /** Show the recovery code a server has just made, which is the only
    *  time it is shown, and wait for the person to say they have kept it
    *  before calling @p done.  It can be copied or saved to a file */
   void showRecoveryCode(const QUrl &baseUrl, const QString &code,
                         std::function<void ()> done);

   /** Give a box in a window the keyboard once the window is shown, so
    *  that typing goes into it straight away
    *
    *  @param box  the box, in a window about to be shown */
   static void focusWhenShown(QWidget *box);

private slots:
   /** BackendStats::changed handler.  Throttles updates to the
    *  toolbar label to at most one per second: the first change in
    *  a quiet window updates immediately and starts a 1-s window,
    *  later changes within the window set a dirty flag, and the
    *  trailing-edge timer flushes the final state. */
   void scheduleNetStatusUpdate();
   void flushNetStatus();

private:
   /** Rebuild the network-activity label from the latest
    *  BackendStats numbers.  Called via scheduleNetStatusUpdate /
    *  flushNetStatus, never directly from a signal. */
   void updateNetStatus();

   /** Say in full how the connection to a server is going, a line each:
    *  what is waiting, how quickly the server answers, what has failed,
    *  and whether other clients' changes come through */
   static QStringList connectionDetails(class BackendStats *s);

   /** Show the details of the connection in a popup above the indicator,
    *  kept up to date while it is open */
   void showNetDetails();

   //! bring the popup's details up to date, and keep it by the indicator
   void refreshNetPopup();

private slots:

public:

   /** constructor helper functions */
   QWidget *createToolbar(void);
   void createPage(void);
   void addActions(void);

   /** add a new 'root' directory to the tree of directories

     \param dirname        Full path of directory to add
     \param ignore_error   true to add it anyway, even on error
     \returns NULL if ok, else error */
   err_info *addDir (QString dirname, bool ignore_error = false);

   /** returns a pointer to the model, which contains the items being displayed */
   Desktopmodel *getModel (void) { return _contents; }

   /** the indicator of the connection to a server and the data sent each
       way, for the main window to show in its status bar */
   QLabel *netStatus (void) { return _netStatus; }
   
   //! the page pane that shows the current stack and follows a scan
   Pagewidget *getPagewidget (void) { return _page; }

   /** returns a pointer to the view,, which contains the view of the items */
   Desktopview *getView (void) { return _view; }

   //! returns the list of the stacks with their details
   Desktopdetails *getDetails (void) { return _details; }

   //! returns true if the stacks are shown as a list with their details
   bool showingDetails (void) const;

   /** shows the stacks as a list with their details, or as images on the
      desktop, and remembers which for next time */
   void showDetails (bool details);

   /** returns a pointer to the model converter, which allows access to the
       proxy <-> source model conversion features */
   Desktopmodelconv *getModelconv (void) { return _modelconv; }

   /** returns a pointer to the Dirmodel, which contains the directories */
   Dirmodel *getDirmodel (void) { return _model; }

   /** gets the index of the current file (the one selected by the user).

      \param index     returns index of file

      \returns true if there is a current file, false otherwise. If false,
      then index is invalid */
   bool getCurrentFile (QModelIndex &index);
//    bool getCurrentFile (Desk *&maxdesk, file_info *&file);

   void closing (void);

   /**
    * @brief select a directory in the view
    * @param index of directory to select. If this is QModelIndex() then select
    *   the first directory
    * @param forceChange force a change of directory even if this new target
    *   is the same as the old
    */
   void selectDir(const QModelIndex &target, bool forceChange = false);

   /**
    * @brief get the path of the currently selected folder
    * @return path to chosen directory
    */
   QString getSelectedPath();

   /** a convenience function to add a new action */
   void addAction (QAction *&_act, const char *text, const char *slot,
         const QString &shortcut, QWidget *parent = 0, const char *icon = 0);

   /** activate the search feature, which allows looking for stacks by name */
   void activateSearch();

   /**
    * @brief Get the root directory of the currentl selected paper repository
    * @return Directory path
    *
    * The top level of the the Dirmodel contains a number of Diritem objects,
    * each of which is a separate directory in the file system, with no
    * relationship between them. There is always a highlighted directory in the
    * Dirview _dir so this function finds the filesystem path associated with
    * that _dir
    */
   const QString getRootDirectory();

   /** convert a full directory path into a model index in _dir_proxy */
   QModelIndex getDirIndex(const QString dirname);

   /**
    * @brief Find the index of a folder, as getDirIndex() does, without
    * waiting for a server: a folder on one has an index only once each
    * folder above it has been listed, which is done a level at a time
    * @param path     Full path to the folder
    * @param context  What the answer is tied to; nothing is called once
    *                 it has gone
    * @param done     Called with the folder's index, or an invalid one if
    *                 it cannot be found
    */
   void dirIndexLater(const QString &path, QObject *context,
                      std::function<void(const QModelIndex &ind)> done);

   /**
    * @brief Create a new directory
    * @param dir_path   Full path to new directory
    * @param index      Returns the Dirmodel index of the created directory
    * @return true if OK, false on error
    */
   bool newDir(const QString& dir_path, QModelIndex& index);

   /**
    * @brief Find the Dirmodel index for a directory path
    * @param dir_path   Full path to new directory
    * @return Dirmodel index of the directory
    */
   QModelIndex findDir(const QString& dir_path);

   /** go to a stack: show its folder, select it and bring it into view,
       turned to a page if one is given. The keyboard stays where it is,
       so that whatever asked can go on to the next

      \param pathname  the stack's full path
      \param page      the page to turn it to, from 0; -1 to leave it
      \returns true if its folder is one which can be shown */
   bool showStack (const QString &pathname, int page = -1);

   /** go to a stack, as showStack() does, without waiting for a server: a
       folder on one may have to be listed first, with those above it

      \param done  called with true if it is shown */
   void showStackLater (const QString &pathname, int page,
                        std::function<void (bool ok)> done);

   /** get the pane which answers questions about the papers in the
       repository shown, with an AI model. Each has its own, as its questions
       are its own

      \param why  returns why there is none, if so
      \returns the pane, for the caller to put somewhere, or nullptr if
               there can be none for this repository */
   AskPane *askPane (QString &why);

   /** show stacks from anywhere in a repository, in place of the folder, as
       the results of a search are. Those which are not there are left out

      \param root      the top of the repository
      \param stacks    their paths below that
      \param question  what they were found for, which is shown
      \returns how many there are; the view stays as it is if none */
   int showStacks (const QString &root, const QStringList &stacks,
                   const QString &question);

   /** do what the assistant suggested, once the user has agreed: give stacks
       names and folders, make folders, split stacks or put them together, or
       move them to the trash. This is one step to undo

      \param root     the top of the repository, which is on this computer
      \param changes  what to do, with paths below that. Returns what was
                      done, with the path each stack got; for the trash this
                      is its path there
      \returns why something could not be done, or empty if all was */
   QString makeChanges (const QString &root, QList<Asker::Change> &changes);

   /** do the same on a server, without waiting for it

      \param root     the top of the repository on the server
      \param changed  called once it has been done, with what was */
   void makeServerChanges (const QString &root,
                           const QList<Asker::Change> &changes,
                           AskPane::Changed changed);

   /** get what the user is looking at, for a question about it

      \param root  the top of the repository which the question is about */
   Asker::View lookingAt (const QString &root);

   //! put the keyboard in the stacks
   void focusStacks (void);

   /** keep the folders and stacks as wide as they were, taking what is
       needed from the page beside them, or giving it what is left

      \param before  the panes' widths then, as sizes() gives */
   void keepStackWidth (const QList<int> &before);

   /** put stacks back where they were: each is given the name it had and
       moved to the folder it was in, and one which was deleted is brought
       back from the trash, all as one step which can be undone

      \param moves  for each stack, its full path now and the full path
                    it is to have
      \returns empty if all were put back; otherwise why the first which
               could not be was not, with those before it done */
   QString putBack (const QList<struct PutBack> &moves);

   // Set whether the dir filter is active or not
   void setDirFilter(bool active);

   /**
    * @brief  Find folders in the current repo which match a text string
    * @param  text    Text to match
    * @param  dirPath Returns the path to the root directory
    * @param  missing Suggestions for directories to create
    * @return list of matching paths
    *
    * This looks for 4-digit years and 3-character months to try to guess
    * which folders to put at the top of the list
    */
   QStringList findFolders(const QString& text, QString& dirPath,
                           QStringList& missing);

   /**
    * @brief Fetch the folders of the current repository, when it is on a
    * server, so that findFolders() can find them
    * @param  context What the reply is tied to
    * @param  done    Called with an empty string, or why it failed
    * @return false if the repository is not on a server, so its folders
    *         are found without fetching
    */
   bool fetchFolders(QObject *context,
                     std::function<void(const QString &error)> done);

   /**
    * @brief Make a folder in a repository on a server, without waiting
    * @param  path    Full path of the folder
    * @param  context What the reply is tied to
    * @param  done    Called with an empty string, or why it failed
    * @return false if the folder is not on a server, so is to be made
    *         with newDir()
    */
   bool makeFolderLater(const QString &path, QObject *context,
                        std::function<void(const QString &error)> done);

   void showImports(const QString& path);

   /**
    * @brief Add papers which came from somewhere else, such as the user's
    * mail, as stacks, and show the folder they go in
    * @param paths    The files, which are copied. They must stay there, as
    *                 this can be undone and done again
    * @param from     Where each came from, for the record of activity
    * @param folder   Folder below the top of the repository shown, which is
    *                 made if it is not there; empty for the folder shown
    * @param context  What the reply is tied to
    * @param done     Called with how many were added, and why if not all
    */
   void addPapers(const QStringList &paths, const QStringList &from,
                  const QString &folder, QObject *context,
                  std::function<void(int count, const QString &error)> done);

   /**
    * @brief Refresh the dirmode cache
    * @param dirPath Full path to the directory to update
    */
   void refreshDirmodelCache(const QString& dirPath);

   /**
    * @brief Add a single file to the dirmodel cache
    * @param dirPath  Full path to the directory containing the file
    * @param filename Leaf filename to add
    */
   void addFileToDirmodelCache(const QString &dirPath,
                               const QString &filename);
protected:
   //! the keys which move among the stacks found, typed in the Find box
   bool eventFilter (QObject *watched, QEvent *event) override;

   /** On a first run, share the width out between the panes once there
       is one to share */
   void showEvent (QShowEvent *event) override;

   /** Share out the width between the panes as suits a mode which has no
       sizes saved, now or once there is a width

      \param mode   Pagewidget::e_mode */
   void defaultSizes (int mode);

   // Return the cache
   TreeItem *ensureCache();

   // Get the model index of the current repository (top-level directory)
   const QModelIndex getRootIndex();

signals:
   void newContents (QString str);

   /** emitted when we have completed displaying a new directory */
   void updateDone (void);

   /** emitted when the undo stack changes */
   void undoChanged (void);

   /** switch views and show the current page from the selected stack */
   void showPage (const QModelIndex &index);

   /** indicate that a new item has been selected */
   void itemSelected (const QModelIndex &);

public slots:
   /** Ask the user for a directory and add it to the list of repositories.
      Supports undo */
   void slotAddRepository ();

   void slotPopupMenu (QModelIndex &index);

   /** handle an item being clicked

      \param index      item clicked
      \param which      which part of it was clicked */
   void slotItemClicked (const QModelIndex &index, int which);

   /** handle a preview request for an item. This updates the preview
       window with this item's current page image

      \param index      item clicked
      \param which      which part of it was clicked
      \param now        true to display preview now, else wait a bit for user */
   void slotItemPreview (const QModelIndex &index, int which, bool now);

   //! Select the stack to the right of the one currently selected
   void stackRight (void);

   //! Select the stack to the left of the one currently selected
   void stackLeft (void);

   //! Select the page to the left of the one currently selected
   void pageLeft (void);

   //! Select the page to the right of the one currently selected
   void pageRight (void);

   // open a stack (view the current page and swap views)
   void openStack (const QModelIndex &index);

   // indicate that a scan is about to begin
   void slotBeginningScan (const QModelIndex &sind);

   /** stacks or files have become pages of a stack: select it, so that
       it is the one shown

      \param sind   source model index of the stack */
   void slotStackJoined (const QModelIndex &sind);

   /** indicate that a scan is about to end

      \param cancel  true if the scan was cancelled (rather than
               completing normally) and the stack will be deleted */
   void slotEndingScan (bool cancel);

   /** indicate that a scan has ended */
   void scanComplete (void);

   /** turn the scanned stacks which wait to be kept as PDFs into PDFs,
       unless the user is still deciding about the pages of one. The page
       view moves to the PDF of a stack it is showing */
   void convertScans (void);

   /** the text in the Find box has changed: pick out the stacks whose
       names have it in, and select the first, or keep the one selected if
       it is still one of them */
   void matchChange (const QString &);

   /** stop finding, as the Clear button and Esc do: every stack is shown
       as usual, and the one found stays selected and in view */
   void resetFilter();

   /** go to another of the stacks found, or stay on the one selected

      \param by  1 for the next, -1 for the one before, going round at
                 either end; 0 to stay, or to start with the first */
   void findStep (int by);

   //! select every stack found
   void findAll ();

   /** show, beside the Find box, which of the stacks found is selected and
       how many there are */
   void showFindCount ();

private slots:
   /** called when the directory is changed. We refresh the view and move
       down to display the bottom of the directory

      \param dirPath    pathname of directory the user has changed to
      \param deskind    source model index of that directory path */
   void slotDirChanged (QString &dirPath, QModelIndex &deskind);

   /** a folder on a server has been listed: show the item to scroll to
       if it is the folder shown, which was empty when it was opened

      \param deskind    source model index of the folder */
   void slotDeskListed (const QModelIndex &deskind);

   /** select a directory and display its contents

      \param index      index of directory to select
      \param allow_undo true to allow user to undo this change */
   void dirSelected(const QModelIndex &index, bool allow_undo = true,
                    bool force_change = false);

   /** handle a number of objects being dropped onto a folder. This moves
       the corresponding files into the new folder, removing them from their
       old location */
   void slotDroppedOnFolder(const QMimeData *event, QString &dir);

#ifdef USE_CTL
   /** handle a number of objects being dropped onto a folder. This moves
       the corresponding files into the new folder, removing them from their
       old location */
   void slotDroppedOnFolder(const QMimeData *event, QString &dir);

   /** handle the selection of a folder. This displays the thumbnails in the
       new folder */
   void slotTreeFolderSelected(const QString &path);

   /** handle a context menu select on a folder - this brings up a menu to
       allow the user to modify a folder (e.g. rename it) */
   void slotTreeContextMenuRequested(QListWidgetItem *item, const QPoint &pos ,int col);

   /** handle a folder being dropped onto another folder. In this case we
       move the source into the target, so that it becomes a subdirectory
       of the new parent */
   void slotMoveFolder(QDropEvent *event, QString &src, QString &dst);

   void slotSelectFolder(const QString &dir);

#endif

   /** the viewer has finished updating */
   void slotUpdateDone();

   //! rename a directory
   void renameDir ();

   //! create a new subdirectory
   void newDir ();

   //! delete the current directory
   void deleteDir ();

   //! refresh the current directory
   void refreshDir ();

   //! add to the list of recent directories
   void addToRecent (void);

   //! Remove the selected respository. Supported undo.
   void slotRemoveRepository ();

   //! Refresh the cache
   void slotRefreshCache();

   void updatePreview (void);

   /** redisplay a page in the preview pane if its image has changed */
   void slotPageContentChanged (const QModelIndex &index, int pagenum);

   //! duplicate the selected items
   void duplicate (void);

   void duplicateMax (void);

   void duplicatePdf (void);

   void duplicateJpeg (void);

   void duplicateEven (void);

   void duplicateOdd (void);

   //! reverse the order of the pages of each stack selected
   void reversePages (void);

   //! delete the odd pages (1, 3, ...) of each stack selected
   void removeOddPages (void);

   //! delete the even pages (2, 4, ...) of each stack selected, such as
   //! the backs of a pile scanned on both sides
   void removeEvenPages (void);

   /** ask the AI assistant for a name for the stack selected, from the
       text of its first pages, and offer it in the rename editor. Pages
       among them which have not been read are read first.

       With several stacks selected, ask for a name for each and show
       them all to be checked before any is renamed. Only one lot of names
       is asked for at a time */
   void suggestName (void);

   /** ask the AI assistant where the stack selected divides into
       documents, as when a pile of post is scanned in one go, and show
       what it suggests for the user to check. Accepting it divides the
       stack, as one step to undo */
   void suggestSplit (void);

   /** ask the assistant which folder each of the stacks selected belongs
       in, and show what it suggests in a window, to be checked, before
       anything is moved */
   void suggestFolder (void);

   // unfold a saddle-stitched booklet into sequential pages
   void unfoldBooklet (void);

   // email files
   void email (void);

   // email max files as attachments
   void emailMax (void);

   // Move a stack to a folder
   void moveToFolder();

   // convert files to pdf and email as attachments
   void emailPdf (void);

   // copy files to the clipboard as PDF, ready to paste elsewhere
   void copy (void);

   // send files
   void send (void);

   // deliver outgoing files
   void deliverOut (void);

   //! locate and open the folder for the selected item
   void locateFolder (void);

   //! delete selected stacks
   void deleteStacks (void);

   //! read the text of the selected stacks' pages, in the background
   void readText (void);

   //! unstack selected stacks
   void unstackStacks (void);

   //! unstack the current page from the selected stack
   void unstackPage (void);

   //! duplicate the current page from the selected stack
   void duplicatePage (void);

   //! stack the currently selected pages/stacks
   void stackPages (void);

   //! rename the current stack
   void renameStack (void);

   //! rename the current page
   void renamePage (void);

   /** adjust our splitter size according to the new mode */
   void slotModeChanging (int new_mode, int old_mode);

   /** update the list of repositories by adding/removing a dir

     \param dirname        Directory to add / delete
     \param add_not_delete true to add, false to delete */
   void slotUpdateRepositoryList (QString &dirname, bool add_not_delete);

   //! Open the search window to
   void searchInFolders();

   // Exit the folder search and return to the normal view
   void exitSearch();

   //! Update actions to set whether they are enabled/disabled
   void updateActions();

private:
   void emailFiles (QString &fname, QStringList &fnamelist);

   void pageLeft (const QModelIndex &index);

   void pageRight (const QModelIndex &index);

   /** complete an operation which creates items, and report any error. This
       function selects the newly created items in the view and report the
       error, if any

       \param parent    parent of items
       \param err       error to report, or NULL if no error */
   void complete (QModelIndex parent, err_info *err);

   /** Update the respository list in settings */
   void updateSettings ();

   /**
    * @brief start a search for a stack through dirs and subdirs; the
    * stacks in a folder on a server are shown once it has found them
    * @param path    Full path to directory to search
    * @param match   Match string to use
    */
   void startSearch(const QString& path, const QString& match);

   /** Show a folder, unless it is the one shown, leaving the results of a
    *  search or the files to import
    *
    *  @param ind  the folder */
   void openFolder(const QModelIndex &ind);

   /** Wait for the folder shown to be listed, if it is on a server
    *
    *  @param done  called once it is, with the source model index of its
    *               desk, or with an invalid one if it was closed first or
    *               the server does not list it */
   void whenListed(std::function<void(const QModelIndex &desk)> done);

   /**
    * @brief search for a stack by name, as startSearch() does, but
    * without waiting for a server
    * @param path    Full path to directory to search
    * @param match   Match string to use
    * @param done    called once the stacks are shown, with false if the
    *                search failed
    */
   void nameSearchLater(const QString& path, const QString& match,
                        std::function<void(bool ok)> done);

   /**
    * @brief start a search for stacks with some text on their pages,
    *        through dirs and subdirs. Each stack found is turned to the
    *        page which best matches
    * @param path    Full path to directory to search
    * @param text    Words to look for, as the user typed them
    * @param complete  if non-null, returns false when a server is still
    *                  building its index, so some stacks may be missing
    * @return the number of stacks found, or -1 on error
    */
   int startTextSearch(const QString& path, const QString& text,
                       bool *complete = nullptr);

   /**
    * @brief Search for text as startTextSearch() does, but without waiting
    *        for a server
    * @param path  Full path to directory to search
    * @param text  Words to look for, as the user typed them
    * @param done  called once the stacks are shown, with how many there
    *              are, or -1 on error, and whether the server's index is
    *              complete
    */
   void textSearchLater(const QString& path, const QString& text,
                        std::function<void(int count, bool complete)> done);

   //! Update the view to indicate that it is in a search/import mode
   void specialView(const QString& prompt);

   //! Drop the blue colour and other features of the search/import view
   void normalView();

   //! Delete stacks, with or without confirmation
   void doDeleteStacks(bool confirm);

   //! Unstack stacks, with or without confirmation
   void doUnstackStacks(bool confirm);

   /**
    * @brief Create a new directory
    * @param name   Name of directory
    * @param path   Returns full path to directory
    * @return index in _model of the newly created directory, or QModelIndex()
    *    if it failed
    *
    * The directory is created within the currently selected one, in the _dir
    * Dirview.
    */
   QModelIndex doNewDir(const QString& name, QString& path);

private:
   /** select and show the item a locate asked for in the desk
       @p deskind, if any, else scroll to the last item */
   void scrollToChosen (const QModelIndex &deskind);

   /** the mode whose first-run sizes the panes are waiting to be given,
       once there is a width to share, or -1 if none */
   int _default_mode = -1;

   /** this is the model for the directories tree */
   Dirmodel *_model;

   /** proxy model used for the filtering the directory tree */
   Dirproxy *_dir_proxy;

   /** this is the view for the directories tree */
   Dirview *_dir;

   /** this is the model for the desktop viewer (the right pane) which contains the
       files in the current directory */
   Desktopmodel *_contents;

   /** this is the desktop viewer (the right pane) which contains
   thumbnails of the files in the current directory */
   Desktopview *_view;

   /** the stacks shown as a list with their details instead, which follows
      the view */
   Desktopdetails *_details;

   //! holds the view and the list, showing one of them
   QStackedWidget *_views;

   /** this is the item delegate for the view */
   Desktopdelegate *_delegate;

   /** this is the proxy model used for filtering */
   Desktopproxy *_contents_proxy;

   /** this is the page viewer (to the right of desktop viewer which contains a preview of
       the current page */
   Pagewidget *_page;

   /** this is the parent widget, which will be a Mainwidget */
   Mainwidget *_main;

   /** full path of directory being displayed */
   QString _path;

   /** timer to use for updating the preview page */
   QTimer *_timer;

//    Desk *_update_desk;
//    file_info *_update_f;
   QPersistentModelIndex _update_index;

   // actions
   QAction *_act_duplicate, *_act_locate, *_act_delete;
   QAction *_act_unstack_all, *_act_unstack_page, *_act_stack;
   QAction *_act_rename_stack, *_act_rename_page, *_act_duplicate_page;
   QAction *_act_duplicate_max, *_act_duplicate_pdf, *_act_duplicate_tiff;
   QAction *_act_duplicate_odd, *_act_duplicate_even;
   QAction *_act_duplicate_jpeg, *_act_move;
   QAction *_act_read_text;
   QAction *_act_unfold_booklet, *_act_reverse, *_act_suggest_name;
   QAction *_act_remove_odd, *_act_remove_even;
   QAction *_act_suggest_split, *_act_suggest_folder;

   /** ask the assistant how to divide a stack, whose pages are all
       here: see suggestSplit()

      \param sind  the stack, in the source model */
   void askSplit (const QModelIndex &sind);

   /** get what a page says, as OCR read it or as the file holds it

      \param f     the stack, which is loaded
      \param page  the page, from 0
      \returns the text, empty if the page has none */
   static QString pageText (File *f, int page);

   /** the names of the other stacks in a stack's folder, which show how
       the user names things; no more than the assistant uses

      \param f     the stack
      \param skip  stacks to leave out, such as others waiting for a name,
                   whose names show nothing */
   static QStringList nameExamples (File *f,
                                    const QSet<File *> &skip = QSet<File *> ());

   /** look at a stack's first pages for a name, reading any which have
       no text if there is too little to go on

      \param sind  the stack, which is all here
      \param done  called with what each of its first pages says, now or
                   once they have been read */
   void gatherNamePages (const QModelIndex &sind,
                         std::function<void (const QStringList &pages)> done);

   //! the asking for names for several stacks at once
   struct NamesJob;

   //! ask for a name for each of some stacks, and offer the names
   void suggestNames (const QModelIndexList &list);

   //! the asking for names which is going on, if any: one lot at a time
   std::weak_ptr<NamesJob> _naming;

private slots:
   //! the name box has closed: facts offered with a name lapse
   void nameBoxClosed ();

   //! a scanned stack has been turned into a PDF
   void scanConverted (const QString &from, const QModelIndex &to);

private:
   //! the path of a scanned stack shown, whose PDF is to be shown instead
   QString _follow_from;

   //! the PDF to show in its place, once converted
   QPersistentModelIndex _follow_to;

private:

   //! ask about more of the stacks, or show the names once all are in
   void nameNext (std::shared_ptr<NamesJob> job);

   /** offer the names suggested: for one stack which is still the one
       selected, in the box where its name is typed; otherwise in a window
       to check them in, which renames the stacks the user agrees to */
   void showNames (std::shared_ptr<NamesJob> job);

   /** some stacks on a server have been changed at once, so bring what is
       shown up to date

      \param root   the top of the repository on the server
      \param steps  what was done */
   void serverStepsDone (const QString &root,
                         const QList<serverchanges::Step> &steps);

   /** show stacks from anywhere in a repository in place of the folder

      \param stacks  their paths below its top */
   void showFound (const QString &root, const QStringList &stacks);

   //! folders being asked for, for several stacks: see suggestFolder()
   struct FoldersJob;

   //! the folders being asked for, if any are: only one lot at a time
   std::weak_ptr<FoldersJob> _filing;

   //! ask about the next stacks of a job, a few at a time
   void folderNext (std::shared_ptr<FoldersJob> job);

   //! show the folders suggested, once every stack has an answer
   void showFolders (std::shared_ptr<FoldersJob> job);

   /** move stacks to the folders chosen for them, as one step to undo,
       marked in the record of activity as the assistant's

      \param job      the stacks
      \param folders  the folder for each, empty for one which stays */
   void fileStacks (std::shared_ptr<FoldersJob> job,
                    const QStringList &folders);

   //! what answers questions about papers, by the top of their repository
   QHash<QString, QPointer<AskPane> > _asks;

   //! the assistant to ask, or nullptr for one made from the settings
   Assistant *_assistant;

   /** reads a page for suggestName(), returning an error message or an
       empty string, or empty for the usual engine; it is run on another
       thread */
   std::function<QString (QImage &image, OcrPage &page)> _name_engine;
   QAction *_act_email, *_act_email_max, *_act_email_pdf;
   QAction *_act_copy;
//   QAction *_act_send, *_act_deliver_out;

   Toolbar *_toolbar;
   QLabel *_netStatus = nullptr;  //!< Network activity indicator
   QTimer *_netStatusTimer = nullptr;  //!< Trailing-edge throttle for label updates
   bool _netStatusDirty = false;  //!< Changes arrived during the throttle window
   QFrame *_netPopup = nullptr;  //!< The connection's details, on a click
   QLabel *_netPopupText = nullptr;  //!< What _netPopup says
   //QWidget *_toolbar;

   // more actions (toolbar)
   QAction *_actionPprev;

   Desktopmodelconv *_modelconv; //!< proxy <-> source model conversion
   Desktopmodelconv *_modelconv_assert;   //!< same, but only allows assertions

   QString _scroll_to;     //!< filename to scroll to when a new directory is opened
   int _scroll_page = -1;  //!< the page to turn that stack to, from 0; -1 for none

   // Text used for a recursive folder search
   QString _search_text;

   //! the last search looked for text on the pages, not stack names
   bool _search_by_text = false;

   bool _showing_imports;

   Folderlist *_folders;
   };


class Toolbar : public QFrame, public Ui::Toolbar
{
    Q_OBJECT

public:
    Toolbar(QWidget* parent = 0, Qt::WindowFlags fl = Qt::WindowFlags());
    ~Toolbar();

    // Set whether the search butter-bar is shown or not
    void setSearchEnabled(bool enable);

    // Check whether the search butter-bar is shown or not
    bool searchEnabled();

    // Set whether the filter option is available or not
    void setFilterEnabled(bool enable);

public:
    QKeyEventTransition *pressed_esc;
};

/** A small dialogue for choosing a folder to go to by typing part of its
    name, from a list of those which match */
class Gotofolder : public QDialog
{
   Q_OBJECT
public:
   explicit Gotofolder(QWidget *parent);

   Foldersel *folderName;   //!< where the name is typed
   Folderlist *_folders;    //!< the folders which match
   QString _path;           //!< the folder chosen

protected slots:
   void accept() override;
};


class Move : public QDialog, public Ui::Move
{
   Q_OBJECT
public:
   QString _path;       //!< the folder chosen
   Folderlist *_folders;

protected slots:
   void accept();

};
