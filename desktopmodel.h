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
#include <QContextMenuEvent>
#include <QHash>
#include <QUrl>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QSet>
#include <QMutex>
#include <QQueue>
#include <QRectF>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QRecursiveMutex>
#endif
#include <QImage>

#include <functional>
#include <memory>


class OcrPage;
class Pagecover;
class QFontMetrics;

class Desk;
class Desktopitem;
class Backgroundjob;

class Desktopmodelconv;
class Desktopundostack;
class Filepage;
class PPage;
class Measure;
class QJsonObject;
class Paperscan;
class QImage;

struct err_info;
struct max_page_info;

#include "qstring.h"
#include "qwidget.h"

#include "desk.h"
#include "activitylog.h"
#include "docfacts.h"
#include "file.h"
#include "iostats.h"
#include "serverchanges.h"

#include "qabstractitemmodel.h"

#include <QSortFilterProxyModel>


class QUndoStack;

#if 0
typedef struct ditem_info
   {
   file_info *file;     //! the file this item refers to
   QPixmap pixmap;     //! the pixmap for this item
   bool valid;          //! true if we have valid info for this item
   } ditem_info;
#endif


/* a directory containing a list of files

typedef struct diritem_info
   {
   QList<File *> _file;
   } diritem_info;
*/


typedef struct pagepos_info
   {
   //! where the stack goes; pos_at_end to leave it where the desk puts a
   //! new stack, after the others
   QPoint pos;
   int pagenum;
   int pagecount;
   QString dir;      //!< the folder it is in, ending with a slash
   } pagepos_info;

//! a position which stands for wherever the desk puts a new stack
static constexpr QPoint pos_at_end = QPoint (-1, -1);


/** a stack to be given another name, another folder, or both. Each is a
    full path, so the folders need not be shown */
struct StackMove
   {
   QString from;      //!< where the stack is
   QString to;        //!< where it is to go, or once done, where it went:
                      //!< the name is changed if there is one there already
   QPoint pos = pos_at_end;   //!< its place on the desk of the folder it goes
                              //!< to, or once done, the place it had
   };


/** implements an item model, which contains a number of thumbnails representing
paper stacks */

class Desktopmodel : public QAbstractItemModel
   {
   Q_OBJECT

   // allow the undo classes to access our state and in particular the opXXX functions
   friend class UCTrashStacks;
   friend class UCRestoreStack;
   friend class UCMakeFolders;
   friend class UCFileStacks;
   friend class UCMove;
   friend class UCDuplicate;
   friend class UCAddFiles;
   friend class UCUnfoldBooklet;
   friend class UCUnstackStacks;
   friend class UCUnstackPage;
   friend class UCSplitStack;
   friend class UCStackStacks;
   friend class UCChangeDir;
   friend class UCRenameStack;
   friend class UCRenamePage;
   friend class UCTransformPage;
   friend class UCCropPage;
   friend class UCSetCover;
   friend class UCDeletePages;
   friend class UCUpdateAnnot;
   friend class UCAddRepository;
   friend class UCRemoveRepository;

   // the remote-operation tests drive opXxx directly
   friend class TestSearchServer;
   friend class TestDesktopUi;

public:
   //! called once an operation has finished, with any error
   using OpDone = std::function<void (err_info *err)>;

   Desktopmodel(QObject *parent);
   ~Desktopmodel();

   /** Inject the Dirmodel that owns the repository list.  We use it
    *  to look up the Backend associated with a root path when
    *  opening a folder, so remote roots can populate their desks
    *  via Backend::browseDirectory instead of QDir. */
   void setDirmodel(class Dirmodel *dirmodel) { _dirmodel = dirmodel; }

   // debug output
   QDebug debug (void) const;

   enum e_role
      {
/* roles available in this model:

   Qt::DisplayRole         QString  stack name
   Qt::EditRole            QString  stack name (same as display)
   Qt::DecorationRole      QIcon    a QIcon of the pixmap

*/
      Role_position   = Qt::UserRole,  // QPoint   position
      Role_pixmap,            // QPixmap  pixmap
      Role_pagenum,           // Int      page number
      Role_pagecount,         // Int      page count
      Role_pagename,          // QString  page name

      Role_preview_maxsize,   // QSize    max preview size for file (this is the preview pixmap)
      Role_title_maxsize,     // QSize    title size
      Role_pagename_maxsize,  // QSize    max page name size
      Role_maxsize,           // QSize    max size including all features

      Role_pagename_list,     // QStringList list of page names
      Role_valid,             // bool     item has been built
      Role_droptarget,        // bool     true if this item is the drop target
      Role_message,           // QString  error or descriptive message
      Role_filename,          // QString  the file's filename (excluding directory)
      Role_pathname,          // QString  the file's full path

      Role_author,            // QString  the author
      Role_title,             // QString  the title (filename with perhaps some special characters like /)
      Role_keywords,          // QString  the keywords
      Role_notes,             // QString  the notes
      Role_ocr,               // QString  the OCR text
      Role_error,             // QString  an error message, if available
      Role_size,              // qint64   the file's size in bytes
      Role_modified,          // QDateTime when the file last changed

      Role_count
      };

   /** returns a pointer to the undo stack for this model

      \return pointer to model's undo stack */
   Desktopundostack *getUndoStack (void);

   /** sets the model converter to use when needed for accessing the
       source model (as opposed to any proxy which might be in the way

       This class should only use this for assertion purposes

      \param modelconv  new model converter to use */
   void setModelConv (Desktopmodelconv *modelconv);

   /** return the total number of pages of all stacks in the list */
   int listPagecount (const QModelIndexList &list);

   /************************ MODEL ACCESS FUNCTIONS *******************/
   /** retrieve data from the model

      \param index   index to retrieve
      \param role    role required

      \returns data from the model */
   QVariant data (const QModelIndex &index, int role = Qt::DisplayRole) const;

   /** set data in the model and update the view

      \param index   index to update
      \param value   data value
      \param role    role required */
   bool setData (const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);

   /** returns flags for a given model index

      \param index   index to check

      \returns flags for the given index */
   Qt::ItemFlags flags (const QModelIndex &index) const;

   /** returns the number of rows under a given parent

      \param parent     the parent index to check

      \returns number of rows under the parent */
   int rowCount (const QModelIndex &parent) const;

   /** returns the number of columns under a given parent

      \param parent     the parent index to check

      \returns number of columns under the parent */
   int columnCount (const QModelIndex &parent) const;

   /** returns the drop actions supported by this model

      \returns drop actions */
   Qt::DropActions supportedDropActions() const;

   /** returns an index given the parent, row and column

      \param row     row to retrieve
      \param column  column to retrieve
      \param parent  parent index

      \returns the index of the item, or QModelIndex() if none was found */
   QModelIndex index (int row, int col, const QModelIndex& parent) const;

   /** looks up a filename and returns its index

      \param fname   filename to look up
      \param parent  parent index (must be an index of a desk)
      \returns the model index for that filename, which is null if not found */
   QModelIndex index (const QString &fname, QModelIndex parent) const;

   /** returns the parent of a given index

      \param index   index to check

      \returns the parent of the item */
   QModelIndex parent (const QModelIndex& index) const;

   /** remove a Desk and all its children and File objects

     This only updates our internal data - it does not delete any files on disk.

     \param index    Index of Desk to delete (must be a top-level item)
      \returns true on success, false on failure (which would be bad) */
   bool removeDesk (const QString &pathname);

   //* returns a list of mime types that we can generate */
   QStringList mimeTypes() const;

   QMimeData *mimeData (const QModelIndexList &list) const;

   /** given a parent index which points to a desk, get the desk's directory
       name. It is safe to store this (instead of a model index) as it
       shouldn't change

       \param parent    parent to look up
       \returns full directory path for parent */
   QString deskToDirname (QModelIndex parent);

   /** given a directory name, return an index to the desk for this directory.
       If not found then an invalid model index will be returned

       \param dir    directory path to look up, with or without a slash at
                     its end
       \returns the model index for that directory */
   QModelIndex deskFromDirname (const QString &dir);

   /** find the repository which keeps the record of activity for a folder

      \param dir  the folder, with or without a slash
      \returns the top of its repository; empty if it is on a server, which
               keeps no record yet, or it is not a folder being shown */
   QString activityRoot (const QString &dir);

   /** find the server which keeps the record of activity for a folder

      \param dir   the folder, with or without a slash
      \param root  returns the top of its repository, as the folder tree
                   names it
      \param repo  returns the repository's name on the server
      \returns the server, or nullptr if the folder is not on one */
   class RemoteBackend *activityServer (const QString &dir, QString &root,
                                        QString &repo);

   /** put something which was done, other than by an undo command, in the
       record of activity: a scan, or the reading of a stack's text

      \param whole  what was done, with the full path of its stack
      \param parts  entries to go under it, such as a scan's pages, each
                    with the full path too */
   void recordActivity (Activity whole,
                        QList<Activity> parts = QList<Activity> ());

   /** builds a filename list from the given model index list. This list
       is a string containing each filename (not full pathname) separated
       by a space. Where the filename includes a space, the filename is
       enclosed in double quotes

      \param list    list of model indexes to include in the list
      \returns the list of filenames */
   QStringList listToFilenames (const QModelIndexList &list);

   /** builds a list of model indexes given a list of filenames. If any one
       filename is not found, then a null model index will be inserted in
       that position

       \param slist     list of filenames to look up
       \returns a list of model indexes, one for each filename */
   QModelIndexList listFromFilenames (const QStringList &slist,
         QModelIndex parent);

   /** gets the file info for a given model index

      \param index   the model index to look up
      \returns a pointer to the file information */
   File *getFile (const QModelIndex &index) const;

   /** gets the desk info for a given model index

      \param index   the model index to look up
      \returns a pointer to the file information, or 0 if not valid */
   Desk *getDesk (const QModelIndex &index) const;

   /** finds the File which the model has for a stack, given where the
       stack is. Only folders which have been shown are looked in

      \param pathname  the stack's full path
      \returns the File, preferring the one in the stack's own folder to
               one among the results of a search; nullptr if none */
   File *fileForPath (const QString &pathname) const;

   QString &deskRootDir (QModelIndex index);

   pagepos_info getPosData (const QModelIndex &index) const;

   /************************ OTHER FUNCTIONS *******************/

   /** sort a model index list in the way that delete operations require
       it. This is by order of row number, highest first. This allows
       a delete to proceed through the list from the start, deleting
       as it goes, without having to worry about row numbers later in
       the list changing underneath it.

       \param list      list to sort */
   void sortForDelete (QModelIndexList &list);

   /** sort a model index list so that items appear from top to bottom,
       left to right */
   void sortByPosition (QModelIndexList &list);

   /** the order of stacks on the desk, read like a page: true if a stack
       at @p a comes before one at @p b. Stacks at about the same height
       are in a row, and go from left to right */
   static bool positionBefore (const QPoint &a, const QPoint &b);

   /** print some progress information in the status bar */
   void progress (const char *fmt, ...);

   /** cancel a background refresh operation */
   void stopUpdate (void);

#if 0
   /** update the pixmap of an item item (which depends on its page number)

      \param di         item information
      \param pagename   returns page name of current page */
   void updatePixmap (ditem_info &di, QString &pagename);
#endif

   /** resize all items in the model by measuring them. This ignores all
       previously-held information about size and starts again. It scans
       each page of each stack to obtain the maximum preview size and
       pagename size. Then it updates the model, which causes the view
       to update

       \param parent    parent desk */
   void resizeAll (QModelIndex parent);

   void setDropTarget (const QModelIndex &index);
   const QPersistentModelIndex *dropTarget (void);

   bool isMinorChange (void) const { return _minor_change; }

   /** \returns true if the last dataChanged() was a deliberate change of
       the stack's current page (navigation), as opposed to a change of
       the page content such as a rotation */
   bool isPagenumChange (void) const { return _pagenum_change; }

   /* a list of filenames has been added to a directory. If the directory
      has been loaded into a desk, this desk needs to be notified. This
      function handle that. It simply adds the files to the desk

      \param dir        directory which now contains the new files
      \param fnamelist  list of filenames added */
   void addFilesToDesk (QString dir, QStringList &fnamelist);

   /* a list of filenames has been removed from a directory. If the directory
      has been loaded into a desk, this desk needs to be notified. This
      function handle that. It simply removes the files from the desk */
   void removeFilesFromDesk (QString dir, QStringList &fnamelist);

   /** show a stack in its new folder, if that is loaded

      \param path     the full path of the stack
      \param pos      where to put it, or pos_at_end
      \param pagenum  the page to show */
   void showMoved (const QString &path, const QPoint &pos, int pagenum);

   /** look at a stack afresh, in the same place on its desk

      \param desk     the desk
      \param row      the row of the stack
      \param dir      the directory it is in now, ending in a slash
      \param name     its filename now
      \param pagenum  the page to show */
   void renewFile (Desk *desk, int row, const QString &dir,
                   const QString &name, int pagenum);

   /** some stacks have more pages, or fewer, or have gone. Wherever else they
       are shown than on the desk of their folder, which is in the results of
       a search, look at them afresh

      \param dir    the folder they are in
      \param names  their filenames */
   void renewCopies (const QString &dir, const QStringList &names);

   /** get the desk for a folder in a repository on this computer, loading it
       if need be. This does not show it

      \param dir  the folder
      \returns its desk, or an invalid index if it cannot have one */
   QModelIndex loadDesk (const QString &dir);

   /** find the desk for a folder, as deskFromDirname() does

      \param dir  the folder
      \returns its desk, or an invalid index if it has none or if @p dir is
               empty, which is not to be taken for the results of a search */
   QModelIndex folderDesk (const QString &dir);

   /** release any open handles on files in a desk, if it is loaded, so
       that they can be renamed (see File::release())

      \param dir        directory of the desk
      \param fnamelist  files to release */
   void releaseFilesInDesk (QString dir, QStringList &fnamelist);

   /** clear all files in a desk */
   void clearAll (QModelIndex &parent);

   /****************** operations which support undo / redo ***************/
   /** add a number of stacks to a given stack. Stacks are added in order
       and are inserted before the destination stack's current page, or
       the page given. Supports undo

       Note: src MUST BE SORTED from highest row number to lowest, otherwise
       this algorithm will crash!

      \param dest    destination stack to add to
      \param src     list of source stacks, ordered from high row number to low
      \param poslist the position each stack came from, if not where it is
      \param pagenum the page they go in before, the number of pages to go
                     after the last, or -1 for the page the stack shows
      \returns       error, or NULL if none */
   err_info *stackItems (QModelIndex dest, QModelIndexList &src,
         QList<QPoint> *poslist, int pagenum = -1);

   bool checkerr (struct err_info *err);

   /** duplicate a list of stacks. The new stacks will be added to the end
       of the model. Supports undo

       Commits any pending scan.

      \param list    the list of stacks to duplicate
      \param parent  parent stack
      \returns       error, or NULL if none */
   err_info *duplicate (QModelIndexList &list, QModelIndex parent);

   void duplicatePdf (QModelIndexList &list, QModelIndex parent);

   /** check whether a file can be added to a desk as a stack

      \param path    path of the file
      \returns true if it is of a type which is shown as a stack */
   static bool canAddFile (const QString &path);

   /** add copies of files to a desk, as stacks, leaving the files where
       they are. Files which cannot be shown as stacks are left out, and
       nothing is added to a desk which is being scanned into

      \param paths   the files to add
      \param parent  desk to add them to
      \param pos     where the first goes on the desk; the others follow
                     it, each a little further on
      \param dest    stack to put their pages into, if valid and it can
                     take them (see canStackOnto()): they go in as stacks
                     put onto it do
      \param pagenum the page of @p dest they go in before, the number of
                     pages to go after the last, or -1 for the page it
                     shows */
   void addFiles (const QStringList &paths, QModelIndex parent, QPoint pos,
                  QModelIndex dest = QModelIndex (), int pagenum = -1);

   //! a position which stands for the next free place on a desk
   static constexpr QPoint next_free = QPoint (-1, -1);

   /** called once files have been added as stacks

      \param names  the names of the stacks made, in the order of the files
      \param error  why not all of them were added, or an empty string */
   typedef std::function<void (const QStringList &names,
                               const QString &error)> FilesAdded;

   /** add copies of files to a desk, as stacks, as addFiles() does, each in
       the next free place, and say when it is done

      \param paths   the files to add, which must stay there for as long as
                     this can be undone and done again
      \param from    where each came from, for the record of activity
      \param parent  desk to add them to
      \param added   called when they have been added, which is later on a
                     server, and again if it is done again after an undo */
   void addFilesFrom (const QStringList &paths, const QStringList &from,
                      QModelIndex parent, FilesAdded added);

   /** check whether files added to a desk can go into a stack as pages

      \param dest    the stack
      \returns true if it is of a type which takes the pages of others */
   bool canStackOnto (const QModelIndex &dest);

   void duplicateJpeg (QModelIndexList &list, QModelIndex parent);

   /** duplicate a file as a .max file

      \param item       item to duplicate (NULL means the current item in the viewer)
      \param parent  parent stack
      \param odd_even   which pages to duplicate: 1 = even, 2 = odd, 3 = both */
   void duplicateMax (QModelIndexList &list, QModelIndex parent, int odd_even = 3);

   /** unfold a list of saddle-stitched booklet stacks into sequential pages.
       Each selected stack is taken as a booklet whose scanned pages each hold
       two pages side by side; a new stack is created with the pages split and
       put into reading order. Supports undo

      \param list    list of booklet stacks to unfold
      \param parent  parent stack */
   void unfoldBooklet (QModelIndexList &list, QModelIndex parent);

   /** delete a list of stacks by moving them to the trash. The list may
       contain null model indexes, which are ignored. Supports undo

       Commits any pending scan

      \param list    list of stacks to delete, ordered from high row number to low
      \param parent  parent desk
      \returns      error, or NULL if none */
   void trashStacks (QModelIndexList &list, QModelIndex parent);

   /** bring a stack back from the trash to a folder. Supports undo

      \param parent     the folder it is to go to, in the repository whose
                        trash it is in
      \param trashname  the name it has in the trash
      \param filename   the name it is to have
      \param deleted    the entry in the record of activity which deleted
                        it, 0 if not known
      \returns the name it has, empty if it could not be brought back */
   QString restoreStack (const QModelIndex &parent, const QString &trashname,
                         const QString &filename, qint64 deleted);

   /** conveniece function similar to the above

      Commits any pending scan

      \param index  stack to delete */
   void trashStack (QModelIndex &ind);

   /** unstack a list of stacks. Every page in the stack will get its own
       separate stack containing a single page. Supports undo

      Commits any pending scan

      \param list    list of stacks to unstack
      \param parent  parent desk
      \returns      error, or NULL if none */
   err_info *unstackStacks (QModelIndexList &list, QModelIndex parent);

   /** unstack a single page from a stack, to create a new stack containing
       only that page. Supports undo

      Commits any pending scan

      \param ind     the index of the stack to process
      \param pagenum the page number to unstack (-1 for current page)
      \param remove  true to remove the page from the stack also */
   void unstackPage (QModelIndex &ind, int pagenum, bool remove);

#if 0
// maybe implement this later
   /** unstack a list of pages from a stack, to create a new stack containing
       those pages. Supports undo.

       It is also possible to just mark the pages as deleted. They will still
       disappear but in this case a new stack is not created. A markOnly
       operation can be undone simply by reversing the marking, whereas
       otherwise the pages must be restacked into the original stack (assuming
       they were removed).

       Commits any pending scan

      \param ind     the index of the stack to process
      \param pages   the page numbers to unstack
      \param remove  true to remove the pages from the stack also
      \param markOnly    true to just mark them deleted and not create the new stack
                     false to create the new stack */
   void unstackPages (QModelIndex &ind, QBitArray &pages, bool remove, bool markOnly);
#endif
   /** delete a list of pages from a stack. Supports undo.

      Commits any pending scan

      \param ind     the index of the stack to process
      \param pages   the page numbers to unstack, bit n is true to unstack page n */
   void deletePages (QModelIndex &ind, QBitArray &pages);

   /** put a stack's pages in a new order. Supports undo.

      Commits any pending scan

      \param ind    the index of the stack
      \param order  the old number of each page, in its new place */
   void reorderPages (QModelIndex &ind, const QVector<int> &order);

   /** true if a stack's pages can be put in a new order: it has more than
       one, in a type of file which can, and is not on a server, which
       has no way to do it yet */
   bool canReorderPages (const QModelIndex &ind);

   /** divide a stack into several: the pages from each page given, up to
       the next, come out as a stack of their own, placed after the others
       in the folder, and those before the first stay. Supports undo, as
       one step

      Commits any pending scan

      \param ind     the index of the stack
      \param firsts  the first page of each new stack, from 0, in order;
                     each after the one before it, and none at page 0
      \param names   the name for each new stack, without an extension;
                     one which is empty is named after the stack and its
                     pages
      \param name    a new name for the stack itself, which keeps the
                     pages before the first; empty to leave its name
      \param facts   facts to keep with each stack, if not empty: first
                     those for the stack itself, then for each new stack.
                     A stack which cannot keep facts gets none
      \param made    if not nullptr, returns the filename of each new stack,
                     which one on a server does not have yet
      \returns true if the stack is divided, false if it cannot be: the
                pages given are not as above */
   bool splitStack (QModelIndex &ind, const QList<int> &firsts,
                    const QStringList &names, const QString &name,
                    const QList<Docfacts> &facts = {},
                    QStringList *made = nullptr);

   /** reverse the order of the pages of each stack given, as one step to
       undo. Supports undo

      Commits any pending scan. A stack which cannot have its pages
      reordered, as canReorderPages() says, is left as it is

      \param list    the stacks
      \param parent  parent desk
      \returns how many stacks had their pages reversed */
   int reversePages (QModelIndexList &list, QModelIndex parent);

   /** delete every other page of each stack given, as one step to undo,
       such as the backs of a pile scanned on both sides. Supports undo

      Commits any pending scan. A stack of one page is left as it is,
      since it has no even page, and would have nothing left without its
      odd one

      \param list    the stacks
      \param parent  parent desk
      \param even    true to delete the even pages (2, 4, ...), false to
                     delete the odd ones (1, 3, ...)
      \returns how many stacks had pages deleted */
   int deleteAlternatePages (QModelIndexList &list, QModelIndex parent,
                             bool even);

   /** create and execute a new undo record to move stacks to a new position.
       Supports undo

      \param list       list of stacks to move
      \param parent     parent desk
      \param oldplist   oldp osition for each stack
      \param plist      new position for each stack
      \param nudge      true for one of a run of small moves made with the
                        keys, which are undone together */
   void move (QModelIndexList &list, QModelIndex parent, QList<QPoint> &oldplist, QList<QPoint> &plist,
              bool nudge = false);

   /** move a list of files to the given directory. Supports undo

      Commits any pending scan

      \param list    list of stacks to move
      \param parent  desk containing stacks
      \param dir     destination directory
      \param translist  returns list of resulting filenames
      \param copy    true to copy, false to move */
   void moveToDir (QModelIndexList &list, QModelIndex parent, QString &dir, 
         QStringList &trashlist, bool copy = false);

   /** give stacks other names, folders, or both, as one step. Supports undo

      This goes by the path of each stack, so that it can be in any folder
      in a repository on this computer, whatever is being shown. Whatever
      shows the stack goes on doing so, under its new name.

      \param moves  what to do. Returns what was done, leaving out any which
                    could not be
      \param error  returns why something could not be done, if so
      \returns the number of stacks changed */
   int fileStacks (QList<StackMove> &moves, QString *error);

   /** move stacks to the trash of the repository they are in, as one step.
       This goes by the path of each, as fileStacks() does. Supports undo

      \param moves  has the path of each as its 'from'. Returns what was done,
                    with the path which each has in the trash
      \param error  returns why something could not be done, if so
      \returns the number of stacks moved */
   int trashFiles (QList<StackMove> &moves, QString *error);

   /** divide a stack into several, as splitStack() does, given its path. The
       new stacks are in the same folder. Supports undo

      \param path    the full path of the stack
      \param firsts  the first page of each new stack, from 0, in order
      \param names   the name for each, without an extension
      \param made    returns the full path of each
      \returns why it could not be done, or empty if it was */
   QString splitFile (const QString &path, const QList<int> &firsts,
                      const QStringList &names, QStringList &made);

   /** put stacks together into the first of them, after its own pages and in
       the order given. Any in another folder is moved into that of the first
       to do this, as another step. Supports undo

      \param paths  the full path of each stack
      \returns why it could not be done, or empty if it was */
   QString joinFiles (const QStringList &paths);

   /** make some folders in a repository on this computer, as one step, with
       any which are missing on the way to them. Supports undo

      \param paths  the full path of each. One which is there already is left
                    as it is
      \param error  returns why one could not be made, if so
      \returns true if they are all there now */
   bool makeFolders (const QStringList &paths, QString *error);

   /** change some stacks on a server, one step after another, and show what
       came of it wherever they are on a desk

      \param root   the top of the repository on the server
      \param steps  what to do
      \param who    whose doing it is
      \param done   called with what was done */
   void opServerSteps (const QString &root,
                       const QList<serverchanges::Step> &steps,
                       Activity::e_who who, serverchanges::Done done);

   /** the full path of a stack. One on a server is within its address, as
       in 'http://host:8080/papers/bills/water.max', rather than where its
       copy is kept here

      \param index  the stack, by its source model index
      \returns its path, or empty if there is no such stack */
   QString fullPath (const QModelIndex &index) const;

   /** change directory. Supports undo

      The root directory is used to set up a trash directory for the model.

      We allow an option to not use the undo stack - this is for the first
      first directory change on startup, since undoing that would put us back
      into not having a current directory. We don't want to user to be able
      to undo this first directory change.

      Commits any pending scan

      \param dirpath    directory to search
      \param rootpath   root directory for this branch of the model
      \param allow_undo use the undo else (else we just do the operation now) */
   void changeDir (QString dirPath, QString rootPath, bool allow_undo);

   /** rename a stack. Supports undo.

      \param index   stack to rename
      \param newname new name for stack, excluding .max extension */
   void renameStack (const QModelIndex &index, QString newname);

   /** rename several stacks, and keep facts about them, as one step which
       can be undone

      \param list    the stacks
      \param names   the new name for each, without its extension; a stack
                     which has that name already, or is given none, keeps
                     the name it has
      \param facts   the facts to keep about each, if any are given: a
                     stack given none, or which cannot keep them, is left
                     with those it has
      \returns how many stacks were changed */
   int renameStacks (const QModelIndexList &list, const QStringList &names,
                     const QList<Docfacts> &facts = QList<Docfacts> ());

   /** whether a stack keeps facts about its document: one on this computer,
       of a type which holds them in its own file. Those of a stack on a
       server are for the server to keep */
   bool keepsFacts (File *f) const;

   /** get the facts kept about a stack

      \param index   the stack
      \returns its facts, empty if it has none or cannot keep any */
   Docfacts facts (const QModelIndex &index) const;

   /** keep facts about a stack, in place of any it has. Supports undo

      \param index   the stack
      \param facts   the facts, empty to remove them
      \returns true if the stack keeps facts and these differ from those it
               has */
   bool setFacts (const QModelIndex &index, const Docfacts &facts);

   /** keep facts with a stack which has none, given where the stack is. It
       keeps its date, and this is not a step which can be undone

      \param path   the stack's full path
      \param facts  the facts
      \param kept   returns whether they were kept
      \param error  returns why they could not be, if so
      \returns true if the model has a File for the stack; if not, nothing
               is done */
   bool keepFacts (const QString &path, const Docfacts &facts, bool &kept,
                   QString &error);

   /** put an entry in the record of what has been done to the papers in a
       repository

      \param root  the top of the repository
      \param act   the entry */
   void recordActivity (const QString &root, Activity act);

   /** offer facts to go with the next name a stack is given, as when a
       name suggested with them is put in the name box. Renaming that
       stack then keeps them too, as one step, even if the name it is given
       is the one it has. Offering again, to any stack or to none, forgets
       those offered before

      \param index   the stack, or an invalid index for none
      \param facts   the facts */
   void offerFacts (const QModelIndex &index, const Docfacts &facts);

   /** write a stack's facts to its file, for the undo command

      \param index   the stack
      \param facts   the facts
      \returns error, or NULL if ok */
   err_info *opSetFacts (const QModelIndex &index, const Docfacts &facts);

   /** rename a stack's current page. Supports undo.

      \param index   stack containing page to rename
      \param newname new name for page */
   void renamePage (const QModelIndex &index, QString newname);

   /** transform (rotate or mirror) a page of a stack, with undo

      \param index    source model index of stack
      \param pagenum  page to transform, or -1 for every page
      \param op       transform to apply */
   void transformPage (const QModelIndex &index, int pagenum,
         File::e_transform op);

   /** crop a page of a stack, with undo

      \param index    index of stack
      \param pagenum  page to crop, or -1 for every page
      \param area     the part to keep, as proportions of the page, or a
                      null rectangle to fit each page to its content
      \param whole    true to crop each page afresh, as
                      File::recropPage() does: @p area is then of the
                      whole page, and a null one shows all of it */
   void cropPage (const QModelIndex &index, int pagenum, const QRectF &area,
                  bool whole = false);

   /** the part of a page which is shown, when it is kept whole

      \param index    source model index of the stack
      \param pagenum  the page, from 0
      \param rect     returns the part shown, in the pixels of the whole
                      page, or a null rectangle if it is shown whole
      \returns error, or NULL if ok; a page which cannot be cropped
               afresh, such as one in a PDF, or one on a server which
               cannot do it, gives an error */
   err_info *getPageCrop (const QModelIndex &index, int pagenum,
                          QRect &rect) const;

   /** read a page's image whole, without the crop getPageCrop() gives

      \param index    source model index of the stack
      \param pagenum  the page, from 0
      \param image    returns the image
      \param size     returns the size of the page, which a mono image
                      may be a little wider than
      \returns error, or NULL if ok */
   err_info *getWholeImage (const QModelIndex &index, int pagenum,
                            QImage &image, QSize &size) const;

   /** make a page the stack's cover, or stop it being the cover, with
       undo. A stack has one cover, so any other page which is the cover
       stops being it

      \param index    source model index of the stack
      \param pagenum  the page, from 0
      \param cover    the part of the page which is the cover, or no
                      cover to stop it being one */
   void setCover (const QModelIndex &index, int pagenum,
                  const Pagecover &cover);

   /** the cover a page has, from its properties

      \param index    source model index of the stack
      \param pagenum  the page, from 0
      \param cover    returns the cover, or no cover if the page is not
                      the cover
      \returns error, or NULL if ok; a stack which cannot keep
               properties, such as one on a server, gives an error */
   err_info *getPageCover (const QModelIndex &index, int pagenum,
                           Pagecover &cover) const;

   /** whether a stack's pages can keep properties, such as a cover

      \param index    source model index of the stack
      \param why      if not NULL, returns why not, for the user
      \returns true if they can */
   bool canKeepPageProps (const QModelIndex &index,
                          QString *why = nullptr) const;

   //! the properties of some of a stack's pages, by page number
   using PagePropsMap = QMap<int, QMap<QString, QString>>;

   /** add a new repository to the list. Supports undo.

     \param dirPath  path to repository */
   void addRepository (QString dir_path);

   /** remove a repository from the list. Supports undo.

     \param dirPath  path to repository */
   void removeRepository (QString dir_path);

   /** arrange the selected items in the given order. Supports undo

      Commits any pending scan

      \param type    order type (t_arrangeBy)
      \param list    list of items to arrange
      \param parent  parent desk
      \param oldplist   current (original) position of items */
   void arrangeBy (int type, QModelIndexList &list, QModelIndex parent, QList<QPoint> &oldplist);

   /** update the annotation text on a stack. Supports undo

      Does not affect a pending scan

      \param ind     index to update
      \param updates updates to apply, indexed by MAXA_... */
   void updateAnnot (QModelIndex &ind, QHash<int, QString> &updates);

   /** returns an annotation text item on a stack

     If an error occurs then this will be stored with the file and available
     through the Role_error role.

      \param ind     index to check
      \param type    annotation type to return (File::e_annot)
      \returns returns text for annotation, if no error and it is available
   */
   QString getAnnot (QModelIndex ind, File::e_annot type) const;

   QModelIndex showFilesIn(const QString& dirPath, const QString &rootPath,
                           Measure *meas);

   /*********************** UNDO / REDO operations **********************/
protected:
   /* these 'op' functions are used by the undo / redo stack to actually
      perform operations on the model */


   /** delete a list of stacks by moving them to the trash or another
       directory. The list may contain null model indexes, which are ignored

      \param list    list of stacks to delete, ordered from high row number to low
      \param trashlist  returns a list of filenames of the files that were placed in
                        the trash. These will normally be the same as the original
                        filenames, except when a file of the same name already
                        exists in the trash, in which case we rename this new one
      \param dest   use this directory instead of the trash
      \param copy   true to copy instead of move
      \returns      error, or NULL if none */
   err_info *opTrashStacks (QModelIndexList &list, QModelIndex parent,
         QStringList &trashlist, QString &dest, bool copy);

   /** undelete a list of files by moving them from the trash or another
       directory. Each file is renamed as it is moved according to the
       supplied name in filenames. You must have one 'filenames' entry for
       each 'trashlist' entry.

      \param trashlist  list of stacks to undelete (filename only, no path)
      \param filenames  list of filenames to use, one for each trash file
                        (note this may be updated if the filenames have to change)
      \param pagepos    if non-NULL, this is a list of pagepos_info records,
                        one for each of the files to be undelete. This provides
                        the position and page number for each undeleted file
      \param src    use this directory instead of the trash
      \param copy   true to copy instead of move
      \returns      error, or NULL if none */
   err_info *opUntrashStacks (QStringList &trashlist, QModelIndex parent, QStringList &filenames,
         QList<pagepos_info> *pagepos, QString &src, bool copy);

   /** give a stack another name, folder, or both

      \param move  what to do. This returns the path which the stack gets, and
                   the place it had on its desk
      \returns     error, or NULL if none */
   err_info *opFileStack (StackMove &move);

   /** make a folder in a repository on this computer

      \param path  its full path
      \returns true if it was made, false if it cannot be or is there */
   bool opMakeFolder (const QString &path);

   /** remove a folder, unless there is something in it or it is shown

      \returns true if it was removed */
   bool opRemoveFolder (const QString &path);

   /** move a list of stacks to the given positions

      \param list    list of stacks to move
      \param newpos  new position for each stack */
   void opMoveStacks (QModelIndexList &list, QModelIndex parent, QList<QPoint> &newpos);

   /** duplicate a list of stacks, recording its name in namelist (which
       should be empty when this function is called.

      \param list       list of stacks to duplicate
      \param parent     parent desk
      \param namelist   returns list of filenames used
      \param type       type to duplicate as e_type (e.g. max, pdf)
      \param odd_even   only supported for type = Type_max
                        normally 3
                           - bit 0 set means duplicate even pages
                           - bit 1 set means duplicate odd pages
      \returns      error, or NULL if none */
   err_info *opDuplicateStacks (QModelIndexList &list, QModelIndex parent, QStringList &namelist,
         File::e_type type, int odd_even = 3);

   /** unfold a list of booklet stacks into new sequential-page stacks

      \param list       list of booklet stacks to unfold
      \param parent     parent stack
      \param namelist   returns the filenames of the new stacks
      \returns      error, or NULL if none */
   err_info *opUnfoldBooklets (QModelIndexList &list, QModelIndex parent,
         QStringList &namelist);

   /** delete a single stack without moving it to the trash

      \param index   stack to delete
      \returns      error, or NULL if none */
   err_info *opDeleteStack (QModelIndex &index);

   /** delete a list of stacks without moving them to the trash. The list may
       contain null model indexes, which are ignored

      \param list    list of stacks to delete, ordered from high row number to low
      \returns      error, or NULL if none */
   err_info *opDeleteStacks (QModelIndexList &list, QModelIndex parent);

   /** unstack a list of stacks. For each stackm this produces a number of new
       separate stacks. We record the names of these in _newnames. Each item
       of _newnames is a string list, containing one filename for each page
       of that stack that was unstacked

       \param list      list of stacks to unstack
       \param newnames  list of name lists for each stack
       \returns      error, or NULL if none */
   err_info *opUnstackStacks (QModelIndexList &list, QModelIndex parent,
         QList<QStringList> &newnames);

   /** given a list of stacks, this function restacks pages onto them. The
       pages to be restacked are in pagenames which is a list of stringlists,
       one for each stack. The contents of each stringlist are scanned and
       each filename is stacked back onto the original stack, in order

       \param list      list of stacks to replenish
       \param pagenames list of stringlists, each containing a list of page
                        names to restack
       \param destpage  destination page in each destination stack to insert
                        the new stacks into (-1 for the current page in each
                        stack, in which case it returns the actual dest page
                        of the first stack)
       \returns      error, or NULL if none */
   err_info *opRestackStacks (QModelIndexList &list, QModelIndex parent,
         QList<QModelIndexList> &pages_list, int &destpage);

   /** unstack a single page from a stack, creating a new stack for it
       containing just that page

       \param index     index of stack to find page
       \param pagenum   page number to unstack (-1 for current). Returns page
                        actually unstacked
       \param remove    true to remove the page from the source stack, false
                        to just copy it (leaving the original page intact)
       \param newname   returns the name given to the new single-page stack
       \returns         error, or NULL if none */
   err_info *opUnstackPage (QModelIndex &index, int &pagenum,
      bool remove, QString &newname);

   /** stack a list of stacks into a stack at page 'pagenum'

      \param index      index of destination stack
      \param list       list of stacks to stack
      \param pagenum    destination page number (stacks will be inserted here).
                        If this is -1, the current page in the destination
                        stack is used (and returns this number)
      \returns      error, or NULL if none */
   err_info *opStackStacks (QModelIndex &index, QModelIndexList &list, int &pagenum);

   /** unstack a number of groups of pages from a source stack, putting each
      group into its own new stack. The pages are removed from the source
      stack.

      The first page to be unstacked is srcpagenum. The files list gives
      information about each file to be unstacked - in particular it gives
      the position and the number of pages in each new stack

      The total number of pages, n, to be unstacked is therefore the number of
      items in the files list (and also namelist). After this operation, pages
      'srcpagenum' to 'srcpagenum + n - 1' will have been removed from the stack

      This operation is really used for undoing a stack operation, where a
      number of stacks were stacked into another stack.

      \param src    source stack from which to unstack
      \param newnames   the name of each new stack; returns the name each
                        is given, which differs where the one asked for
                        is taken or is empty
      \param srcpagenum the first source stack page number to unstack
      \param pagepos    information about each new stack
                           ->pagecount   number of pages to unstack
                           ->pos         position to unstack to
      \returns      error, or NULL if none */
   err_info *opUnstackFromStack (QModelIndex &pagepos, QStringList &_newnames,
      int srcpagenum, QList<pagepos_info> &files);

   /** Change directory operation

      The root directory is used to set up a trash directory for the model.

      \param dirpath    directory to search
      \param rootpath   root directory for this branch of the model */
   void opChangeDir (QString &dirPath, QString &rootPath);

   /** rename a stack

      \param index   the stack to rename
      \param newname the new name to be given (this will auto-rename and
                     return what is actually assigned
      \returns       error, or NULL if none */
   err_info *opRenameStack (const QModelIndex &index, QString &newname);


public:
   /* Forms of operations which call @p done once finished, rather than
      waiting for a server.  They act on the stack's state as it is when
      the server answers */

   //! rename a stack, as the other opRenameStack() does
   void opRenameStack (const QModelIndex &index, const QString &newname,
                       OpDone done);

   //! rename a page, as the other opRenamePage() does
   void opRenamePage (const QModelIndex &index, int pagenum,
                      const QString &newname, OpDone done);

   /** crop a page, or every page

      \param index    index of stack
      \param pagenum  page to crop, or -1 for every page
      \param area     as for cropPage()
      \param whole    as for cropPage()
      \param undo     returns what opUncropPage() needs
      \param done     called when finished */
   void opCropPage (const QModelIndex &index, int pagenum, const QRectF &area,
                    bool whole, std::shared_ptr<QByteArray> undo,
                    OpDone done);

   //! put back the pages changed by opCropPage()
   void opUncropPage (const QModelIndex &index, int pagenum,
                      std::shared_ptr<QByteArray> undo, OpDone done);

   //! transform a page, as the other opTransformPage() does
   void opTransformPage (const QModelIndex &index, int pagenum,
                         File::e_transform op, OpDone done);

   /** make a page the stack's cover, as setCover() does

      \param index    index of stack
      \param pagenum  the page, from 0
      \param cover    the cover's text, as Pagecover::toString() gives,
                      or empty for no cover
      \param old      returns the properties each page changed had
                      before, for opPutPageProps() to put back
      \param done     called when finished */
   void opSetCover (const QModelIndex &index, int pagenum,
                    const QString &cover, std::shared_ptr<PagePropsMap> old,
                    OpDone done);

   /** give pages of a stack the properties they had, as opSetCover()
       returned them

      \param index    index of stack
      \param props    the properties for each page
      \param done     called when finished */
   void opPutPageProps (const QModelIndex &index,
                        std::shared_ptr<PagePropsMap> props, OpDone done);

   //! update a stack's annotations, as the other opUpdateAnnot() does
   void opUpdateAnnot (const QModelIndex &ind,
                       const QHash<int, QString> &updates, OpDone done);

   /** move stacks to the trash or another directory, as the other
       opTrashStacks() does, putting the names they get in @p trashlist */
   void opTrashStacks (const QModelIndexList &list, const QModelIndex &parent,
                       std::shared_ptr<QStringList> trashlist,
                       const QString &dest, bool copy, OpDone done);

   /** send stacks on this machine to the folder @p dest on a server,
       putting the names they get there in @p sent. Unless @p copy, each
       which went is then put in this folder's trash, with the name it gets
       there in @p kept, so that it can come back */
   void opSendStacks (const QModelIndexList &list, const QModelIndex &parent,
                      std::shared_ptr<QStringList> sent,
                      std::shared_ptr<QStringList> kept,
                      const QString &dest, bool copy, OpDone done);

   /** take back what opSendStacks() did: delete the stacks @p sent from
       the folder @p dest on the server and, unless @p copy, bring those
       @p kept in this folder's trash back as @p filenames, where
       @p pagepos says */
   void opUnsendStacks (const QStringList &sent, const QStringList &kept,
                        const QModelIndex &parent,
                        std::shared_ptr<QStringList> filenames,
                        const QList<pagepos_info> &pagepos,
                        const QString &dest, bool copy, OpDone done);

   /** delete pages, as the other opDeletePages() does, filling in
       @p del_info and @p count for the undelete */
   void opDeletePages (const QModelIndex &ind, const QBitArray &pages,
                       std::shared_ptr<QByteArray> del_info,
                       std::shared_ptr<int> count, OpDone done);

   //! undelete pages, as the other opUndeletePages() does
   void opUndeletePages (const QModelIndex &ind, const QBitArray &pages,
                         std::shared_ptr<QByteArray> del_info, int count,
                         OpDone done);

   /** put a stack's pages in a new order (see File::reorderPages()); the
       page shown stays shown. A stack on a server cannot be reordered yet */
   void opReorderPages (const QModelIndex &ind, const QVector<int> &order,
                        OpDone done);

   /** take stacks back out of a stack, as the other opUnstackFromStack()
       does, updating @p newnames with the name each is given */
   void opUnstackFromStack (const QModelIndex &src,
                            std::shared_ptr<QStringList> newnames,
                            int srcpagenum,
                            const QList<pagepos_info> &pagepos, OpDone done);

   //! delete stacks, as the other opDeleteStacks() does
   void opDeleteStacks (const QModelIndexList &list, const QModelIndex &parent,
                        OpDone done);

   /** stack pages into stacks, as the other opRestackStacks() does,
       setting @p destpage */
   void opRestackStacks (const QModelIndexList &list, const QModelIndex &parent,
                         const QList<QModelIndexList> &pages_list,
                         std::shared_ptr<int> destpage, OpDone done);

   /** unstack a page, as the other opUnstackPage() does, setting
       @p pagenum and @p newname */
   void opUnstackPage (const QModelIndex &ind, std::shared_ptr<int> pagenum,
                       bool remove, std::shared_ptr<QString> newname,
                       OpDone done);

   //! unstack stacks, as the other opUnstackStacks() does
   void opUnstackStacks (const QModelIndexList &list,
                         const QModelIndex &parent,
                         std::shared_ptr<QList<QStringList> > newnames,
                         OpDone done);

   /** add copies of files to a desk as stacks. Those added to a folder on
       a server are uploaded, and the server names them

      \param paths      the files to add
      \param parent     desk to add them to
      \param pos        where the first goes on the desk, or next_free for
                        each to go in the next free place
      \param namelist   returns the name of each stack made
      \param done       called with any error once all are added, or one
                        fails */
   void opAddFiles (const QStringList &paths, const QModelIndex &parent,
                    const QPoint &pos, std::shared_ptr<QStringList> namelist,
                    OpDone done);

   //! duplicate or convert stacks, as the other opDuplicateStacks() does
   void opDuplicateStacks (const QModelIndexList &list,
                           const QModelIndex &parent,
                           std::shared_ptr<QStringList> namelist,
                           File::e_type type, int odd_even, OpDone done);

   /** read a page's text, as the other ocrPage() does, but without
       waiting for a server: @p done is called with any error and the
       text once it is read.  It is queued behind changes to the stack */
   void ocrPageLater (const QModelIndex &ind, int pagenum,
                      std::function<void (err_info *err,
                                          const QString &text)> done);

   /** ask a server to read a stack's pages next, as askServerToRead()
       does, but without waiting; @p report is called with any error */
   void askServerToReadLater (const QModelIndex &ind, OpDone report);

   //! unfold booklets, as the other opUnfoldBooklets() does
   void opUnfoldBooklets (const QModelIndexList &list,
                          const QModelIndex &parent,
                          std::shared_ptr<QStringList> namelist, OpDone done);

   /** move stacks back from the trash or another directory, as the other
       opUntrashStacks() does, updating @p filenames */
   void opUntrashStacks (const QStringList &trashlist,
                         const QModelIndex &parent,
                         std::shared_ptr<QStringList> filenames,
                         const QList<pagepos_info> &pagepos, bool havePagepos,
                         const QString &src, bool copy, OpDone done);

protected:

   /** rename a page and move to show that page

      \param index   the stack containing the page to rename
      \param pagenum the page number to rename
      \param newname the new name to be given
      \returns       error, or NULL if none */
   err_info *opRenamePage (const QModelIndex &index, int pagenum, QString &newname);

   /** transform (rotate or mirror) a page of a stack

      \param index    index of stack
      \param pagenum  page to transform, or -1 for every page
      \param op       transform to apply */
   err_info *opTransformPage (const QModelIndex &index, int pagenum,
         File::e_transform op);

   /** delete a list of pages from a stack.

      \param ind     the index of the stack to process
      \param pages   the page numbers to delete, bit n is true to delete page n
      \param del_info information about deleted pages, used for undo
      \param count    returns number of pages deleted */
   err_info *opDeletePages (QModelIndex &ind, QBitArray &pages,
         QByteArray &del_info, int &count);

   /** undelete a list of pages from a stack.

      This works by restoring the supplied page info into the stack and marking
      those pages as undeleted again.

      The pages array is the one passed to opDeletePages() so needs to be
      processed in forward order. For example, if in a delete bits 2 and 4 were
      set we might have:

         0  fred
         1  john
         2  mary   x
         3  bert
         4  mark   x
         5  anne
         6  joan

      where x marks a page to be deleted. Afterwards we get:

         0  fred
         1  john
         2  bert
         3  anne
         4  joan

      For the undelete, we also get bits 2 and 4 set. These bits mark where
      pages should be inserted. The first is before page 2:

         0  fred
         1  john
         2  mary   x
         3  bert
         4  anne
         5  joan

      and the second before page 4 to give the original stack

         0  fred
         1  john
         2  mary   x
         3  bert
         4  mark   x
         5  anne
         6  joan

      \param ind     the index of the stack to process
      \param pages   the page numbers to undelete, bit n is true to undelete page n
      \param del_info information about deleted pages, previously stored
      \param count   number of pages to restore */
   err_info *opUndeletePages (QModelIndex &ind, QBitArray &pages,
         QByteArray &del_info, int count);

   /** update the annotation strings of a stack

      \param ind     index of stack to update
      \param updates updates to make, indexed by type (MAXA_...) */
   err_info *opUpdateAnnot (QModelIndex &ind, QHash<int, QString> &updates);

   /** update the list of repositories by adding/removing a dir

     \param dirpath        Directory to add / delete
     \param add_not_delete true to add, false to delete */
   void opUpdateRepositoryList (QString &dirpath, bool add_not_delete);

public:
   // this is public since it is called from outside the undo system
   
   /** email a set of files as attachments, optionally converting them first.
       Puts the (single) file on the clipboard as a text/uri-list and opens
       Gmail's compose URL in the browser; the user pastes the attachment
       with Ctrl+V.  If more than one file is sent they are packed into a
       zip archive first.

      \param parent  desk containing the files
      \param slist   list of files to send
      \param type    type to convert to (or Type_other to leave as is)
      \returns error or NULL if ok */
   err_info *opEmailFiles (QModelIndex parent, QModelIndexList &slist,
         File::e_type type);

   /** copy files to the clipboard, ready to paste elsewhere

       The selected files are converted to the requested type (if any)
       and put on the clipboard as a text/uri-list, so they can be
       pasted into another application, such as a Gmail compose window,
       as an attachment.  If more than one file is copied they are
       packed into a zip archive first.

      \param parent  desk containing the files
      \param slist   list of files to copy
      \param type    type to convert to (or Type_other to leave as is)
      \returns error or NULL if ok */
   err_info *opCopyFiles (QModelIndex parent, QModelIndexList &slist,
         File::e_type type);

   /** email files, or copy them to the clipboard, as opEmailFiles() and
       opCopyFiles() do, but without waiting for a server: a copy of each
       remote stack is fetched first, and @p done is called once the
       files are sent, with any error

      \param slist      the files
      \param type       type to convert to (or Type_other to leave as is)
      \param clipboard  true to copy them to the clipboard, false to email
                        them */
   void sendFilesLater (const QModelIndexList &slist, File::e_type type,
                        bool clipboard, OpDone done);

#if 0 //p
   Desktopitem *itemFind (const QPoint & opos, int &which);
   Desk *getDesk () { return _desk; }
   void repaintItem( Desktopitem *item );
#endif

   /****************************** scanning operations **********************/

   /*
       beginScan() is called when we start scanning into a new stack
         - it creates the stack and emits beginningScan() for the benefit
             of Pagewidget

       pageStarting() is called when a new page is starting to be scanned.
          - we simply remember this in case we are asked to create a preview
               for Pagewidget
          - we also emit beginningPage() for the benefit of Pagewidget
               (this will likely call Desktopmodel::registerScaledImageSize() to
                 tell Desktopmodel what scale is required for previews)

       pageProgress() is called regularly as the page is scanned in
          - we record the data that we are given in case we are asked to
               create a preview later on
          - we also emit dataAddedToPage() for the benefit of Pagewidget
               (which might call Desktopmodel::getScaledImage())
          - if we were told about a required scaled image size
               by a call to Desktopmodel::setScaledImageSize (see above)
               then we emit newScaledImage() for the benefit of Pagewidget.
               It will draw it on the screen

       addPageToScan() is called after every page is scanned to add a new
         page to the stack. It adds the page and emits newScannedPage()
         for the benefit of Pagewidget. At this point all page progress
         is irrelevant as the page has been committed

       confirmScan() is called at the end to finalise the stack

       or:

       cancelScan() is called at the end to cancel the stack
            - it deleted it as if the scan had never taken place
    */


   /** add a new paper stack to the model for scanning into. Later, you
       must call either confirmScan() to save it or cancelScan() to
       remove it.

      \param parent  parent desk to scan into
      \param stack   stack to add
      \returns       error, or NULL if none */
   err_info *beginScan (QModelIndex parent, const QString &stack_name);

   /** confirm and save the pending scan.  A stack scanned into a folder
    *  on a server is uploaded without waiting, behind any other change
    *
    *  \param fname     if non-null, returns the filename of the scanned
    *                   stack
    *  \param filep     if non-null, returns the scanned stack
    *  \param uploaded  if set, called with any error once a stack scanned
    *                   into a folder on a server has been uploaded */
   err_info *confirmScan (QString *fname = nullptr, File **filep = nullptr,
                          OpDone uploaded = nullptr);

   /** cancel and remove the pending scan */
   err_info *cancelScan (void);

   /** add a newly scanned page to the current scan file

      \param max_page_info    info about the page
      \param coverageStr      page coverage info */
   err_info *addPageToScan (const Filepage *mp, const QString &coverageStr);

   /** returns the size of the stack currently being scanned. It will grow
       as more pages are added */
   int getScanSize (void);

   /** \returns the stack being scanned into, NULL if there is none */
   File *scanFile (void) const { return _scan_file; }

   /** A scan is made as a .max, so that its pages can be shown as they
       arrive. One to be kept as a PDF waits, once confirmed, until the
       user has finished with its pages, such as by deciding which blank
       pages go, and is then turned into a PDF of the same name, which
       takes its place on the desk

      \returns true if the stack waits to be turned into a PDF */
   bool scanWaitsForPdf (const QModelIndex &ind) const;

   /** turns a scanned stack which waits to be kept as a PDF into one, and
       does nothing to any other stack

      \param ind     the stack
      \param newind  if non-null, returns the stack's index afterwards
      \returns error, or NULL if ok; on an error the stack is left as it
               is and no longer waits */
   err_info *convertScan (const QModelIndex &ind,
                          QModelIndex *newind = nullptr);

   /** turns each scanned stack which waits to be kept as a PDF into one,
       except perhaps one

      \param except  a stack to leave waiting, such as one whose pages
                     the user is still deciding about */
   err_info *convertScans (const QModelIndex &except = QModelIndex ());

   /** a new page is starting to be scanned */
   void pageStarting (Paperscan &scan, const PPage *page);

   /** a new page is about to be added to the stack being scanned, by
       something other than a scanner, which has no progress to show */
   void pageStarting (void);

   /** new data has arrived for the current page */
   void pageProgress (Paperscan &scan, const PPage *page);

   /** tell Desktopmodel what size we want the scaled images to be */
   void registerScaledImageSize (const QSize &size);

   /** this is a bit of a monster... it commits changes to a stack, but this
       is not always simple. There are three cases:

          1 we are doing it from a pagemodel, where we want to support undo
          2 we are doing it from a pagemodel, but undo cannot be supported
               because the user has clicked elsewhere - conceptually we can
               imagine that the scan can commit become a single operation
          3 the pagemodel has lost everything, because another directory
               has been selected

       For 1 we use the normal 'undo' functions
       For 2 we use the direct 'op' functions
       For 3 we use maxdesk directly (yukk!)

       In order to simplify this we would need Desktopmodel to be more
       aware of directories, perhaps unifying Desktopmodel and Dirmodel.
       But for the moment that seems a bridge to far, with other uncertain
       implications, so we are left with this function

       \param ind    index of stack to commit (will be ignored if the directory
                     has changed
       \param del_count number of pages to delete
       \param page   bit n means delete page n
       \param allow_undo  true to allow the user to undo this */
   err_info *scanCommitPages (QModelIndex &ind, int del_count,
         QBitArray &page, bool allow_undo);

signals:
   /** emitted when a folder on a server has been listed into its desk,
       the first time it is shown

       \param deskind   the desk */
   void deskListed (const QModelIndex &deskind);

   //! emitted with what requestPagePreview() asked for
   void pagePreviewReady (const QModelIndex &stack, int pagenum,
                          const QImage &image);

   //! emitted with what requestPageView() asked for
   void pageViewReady (const QModelIndex &stack, int pagenum,
                       const QImage &image);

   /** emitted when the image of a page has changed (e.g. it has been
       rotated), so views showing it can redisplay

      \param index    source model index of the stack
      \param pagenum  page whose image changed, or -1 for every page */
   void pageContentChanged (const QModelIndex &index, int pagenum);

   /** emitted when the properties of a page have changed, such as which
       page is the cover, so views showing them can refresh

      \param index    source model index of the stack
      \param pagenum  the page whose properties changed */
   void pagePropsChanged (const QModelIndex &index, int pagenum);

   /** emitted when stacks or files have become pages of a stack, so that
       a view can show that stack, with its new pages

      \param index    source model index of the stack they went into */
   void stackJoined (const QModelIndex &index);

   /** emitted when a stack's structure or a page asked for with
       requestContent() or requestPage() has come, or failed to */
   void contentFetched ();

   /** emitted when a stack has been moved to another folder, or to or from
       the trash, which gives it another File. One on a server may have been
       renamed instead, and by anyone

      \param from  the full path it had, as fullPath() gives it
      \param to    the full path it has now */
   void stackMoved (const QString &from, const QString &to);

   /** emitted when a stack has been split, or put together with others, or
       one of these undone. One on a server may have been changed in some
       other way, and by anyone

      \param path  the full path of a stack which has other pages now, or
                   which has come or gone */
   void stackChanged (const QString &path);

   /** emitted when some stacks on a server have been changed at once

      \param root   the top of the repository on the server
      \param steps  what was done */
   void serverStepsDone (const QString &root,
                         const QList<serverchanges::Step> &steps);

   /** a scanned stack has been turned into a PDF, which takes its place

      \param from  the full path the stack had
      \param to    the PDF's index */
   void scanConverted (const QString &from, const QModelIndex &to);
   /** indicate that we are about to start scanning into an item

      \index   item we are scanning into */
   void beginningScan (const QModelIndex &index);

   /** indicate that we are about to scan a new page */
   void beginningPage (void);

   /** indicate that a scan is about to end

      \param cancel true if scan was cancelled (so stack is about to be deleted) */
   void endingScan (bool cancel);

   /** indicate that a new scaled image is available for the page currently
       being scanned

      \param image            the new part of the image
      \param scaled_linenum   destination start line number for this image
      \param pagenum          which page in the active scan this is (0 =
                              front; 1 = back during progressive duplex)
      \param surface          size of the whole scaled page the image is
                              part of */
   void newScaledImage (const QImage &image, int scaled_linenum, int pagenum,
                        const QSize &surface);

   /** request that the scan stack be commited, because we are about to
       operate on it */
   void commitScanStack (void);

   /** a stack's pages have been put in a new order

      \param stack  the stack
      \param order  the old number of each page, in its new place */
   void pagesReordered (const QModelIndex &stack, const QVector<int> &order);

   /** request an update to the repository list

     \param dirpath        Directory to add to / delete from list
     \param add_not_delete true to add, false to delete
     */
   void updateRepositoryList (QString &dirpath, bool add_not_delete);

private slots:
   /** Slot invoked when a previously-issued fetchThumbnailAsync()
    *  finishes.  Looks up the File via the token map, decodes the
    *  JPEG into a QPixmap, and emits dataChanged() so the view
    *  repaints. */
   void onThumbnailReady(quint64 token, const QByteArray &jpegBytes);
   void onCachedFileReady(quint64 token, const QString &cachePath,
                          bool refreshed);
   void onStackInfoReady(quint64 token, const QString &pageDir);
   void onPageReady(quint64 token, const QString &pagePath);

   /** Another client changed a stack in a remote repository: drop
    *  the suspect cached copy and refresh any desk showing the
    *  affected directory. */
   void onRemoteStackEvent(const QString &repo, const QString &op,
                           const QString &path, const QString &name);

   /** Another client moved stacks on the desk of the folder @p dir in a
    *  remote repository: move them on any desk showing it */
   void onRemoteLayoutEvent(const QString &repo, const QString &dir,
                            const QHash<QString, QPoint> &stacks);

private:
   /** whether an index's internal ID is a desk's, which is a small
       number, rather than a stack's, which is the address of its File.
       The whole ID counts: a 64-bit address may have a small lower half

      \param id  the index's internalId()
      \returns true for a desk */
   static bool isDeskId (quintptr id);

   /** Issue async thumbnail fetches for every file in @p desk via
    *  the provided RemoteBackend.  No-op if @p backend is null.
    *  @p dirInRepo is the file's parent path relative to the repo
    *  root (no trailing slash; empty for the repo root itself). */
   /** give a search's desk the backend of the repository searched, if
       it is remote, or none */
   void useRootBackend(Desk *desk);

   /** fetch the thumbnails of a remote desk's stacks, of their first
       page, or with @p atPage, of the page each is turned to */
   /** List a folder on a server into its desk without waiting: the
    *  listing and the desk file are fetched together, and the files
    *  added as rows once both have come
    *
    *  @param desk     the desk, already in the model
    *  @param remote   its backend
    *  @param meas     measures each file, or nullptr
    *  @param replace  take out the desk's files first, once the listing
    *                  has come, as a refresh does
    *  @param wait     wait until the files are in */
   void listRemoteDesk(Desk *desk, class RemoteBackend *remote, Measure *meas,
                       bool replace, bool wait);

   /** Ask a server again, a little later, for the page counts which its
    *  listing of a folder left out. A server which has not yet counted
    *  the pages of a folder's stacks lists them without, and counts them
    *  for the next to ask: without this, a stack has no page controls
    *  until it is clicked or the folder is listed again
    *
    *  @param desk     the desk, already in the model
    *  @param remote   its backend
    *  @param attempt  which time of asking this is, from 0 */
   void askPageCountsLater(Desk *desk, class RemoteBackend *remote,
                           int attempt);

   /** Take the page counts from a later listing of a folder for the
    *  stacks which lack them
    *
    *  @param desk     the desk
    *  @param listing  the listing
    *  @returns how many stacks still have no count */
   int takePageCounts(Desk *desk, const struct DirectoryListing &listing);

   //! desks of folders on a server still being listed
   QSet<Desk *> _listing;

public:
   /** how long to wait before each time of asking a server again for
    *  page counts, in milliseconds: as many times as there are entries.
    *  A test makes these short */
   static QList<int> page_count_delays;

   //! true if @p deskind is a folder on a server still being listed
   bool isListing (const QModelIndex &deskind) const;

   /** Run @p op once the operations queued before it have finished, or at
       once if none is.  An operation on a server finishes only once the
       server has answered, so the undo commands queue their operations:
       each then starts from what the one before it left, in the order the
       user asked for them, however long the server takes

      \param op      the operation, which calls the function it is given
                     once it has finished
      \param report  called then, with any error
      \param remote  true if the operation is on a server; one which is
                     not runs at once, as it finishes at once */
   void queueOp (std::function<void (OpDone done)> op, OpDone report,
                 bool remote);

   //! true if the desk for @p dir is a folder on a server
   bool isRemoteDir (const QString &dir);

   /** the server which holds the folder @p dir, if it is on one, setting
       @p repo to the name of its repository and @p rel to the folder
       within that, else nullptr */
   class RemoteBackend *serverForDir (const QString &dir, QString &repo,
                                      QString &rel) const;

   /** true if stacks moved from the folder @p from to the folder @p to
       must go up to a server: @p from is on this machine and @p to is on
       a server */
   bool sendsToServer (const QString &from, const QString &to);

   //! true while operations are queued or running
   bool opsPending (void) const { return _opBusy || !_ops.isEmpty (); }

   /** wait until every queued change has reached its server, or
       @p timeoutMs has passed, as the window closes */
   void finishOps (int timeoutMs);

   /** bring every page of some stacks here from their server without
       waiting, so that they can be read at once, as for printing.  A
       stack which has gone meanwhile is skipped.

      \param list  the stacks
      \param done  called once they are here, or with why not */
   void fetchStacksLater (const QModelIndexList &list, OpDone done);

   /** true if page @p pagenum of the stack @p ind can be read without
       asking a server for anything: always for a local stack, and for a
       remote one once its content, or that page of it, is here */
   bool pageHere (const QModelIndex &ind, int pagenum);

private:

   void scheduleRemoteThumbnails(Desk *desk, class RemoteBackend *backend,
                                 const QString &repoName,
                                 const QString &dirInRepo,
                                 bool atPage = false);

   /** Return the QModelIndex for an arbitrary File*; QModelIndex()
    *  if the file isn't in any of our desks. */
   QModelIndex indexForFile(File *file) const;

   /** true if @p file has no image yet, but one is on its way from the
       server */
   bool waitingForImage(File *file) const;

   /** a hatched stand-in, @p size or the size of a usual thumbnail, for
       an image which is on its way */
   QPixmap waitingPixmap(QSize size) const;

   /** The path of a stack relative to its repository root, with no
    *  leading slash (e.g. "sub/dir/stack.max"), used as the {path} in
    *  the server's per-stack URLs. */
   QString remoteStackPath(Desk *desk, File *file) const;

   /** where @p file is, for the user: its path, or for a stack on a
       server, its path in the repository and the server's name */
   QString stackLocation(File *file) const;

   /** The RemoteBackend behind a file's desk, or nullptr when the
    *  file is local (or detached).  Ops use this to decide whether to
    *  route a mutation to the server. */
   class RemoteBackend *remoteForFile(File *file) const;

   /** give pages of a stack the properties listed, telling the views

      \param f      the stack
      \param index  its source model index
      \param props  the properties for each page
      \returns error, or NULL if ok */
   err_info *putPageProps (File *f, const QModelIndex &index,
                           const PagePropsMap &props);

   /** whether the desk shows a stack by its cover: it has one, and is
       not on a server, whose stacks cannot have one yet */
   bool coverShown (File *f) const;

   /** the size a stack's preview is given on the desk: its cover's, if it
       is shown by its cover, else the largest of its pages seen */
   QSize previewSize (File *f) const;

   /** make sure what is known of a stack's cover is up to date, looking
       through its pages if not

      Looking through all the pages of a stack reads each one's record,
      so a stack which had no cover, or whose cover is not known, is
      looked through after the stacks waiting to be read, unless @p now.
      One which had a cover is looked through at once, which mostly
      reads only up to its cover page, so that it does not change size
      in between

      \param index  source model index of the stack
      \param f      the stack
      \param now    true to look through it now if need be */
   void checkCover (const QModelIndex &index, File *f, bool now);

   /** look through a stack's pages for its cover, noting it and how big
       it is shown

      \param f  the stack */
   void findCover (File *f);

   /** look through a stack for its cover after the stacks waiting to be
       read, as checkCover() put it off, showing the cover if found

      \param index  source model index of the stack */
   void laterCover (const QModelIndex &index);

   /** make a stack's preview of the page it shows: for a stack shown by
       its cover, the cover on the cover page and each other page shrunk
       to fit the cover's size

      \param f  the stack */
   void updatePixmap (File *f);

   /** A directory path relative to a remote desk's repository root:
    *  desk->rootDir() and any surrounding slashes are stripped, so
    *  the repo root itself comes back as "". */
   QString remoteRelDir(Desk *desk, QString dir) const;

   //! delete a stack made from a copy, or the copy itself, and its file
   static void dropWorkCopy(File *copy);

   /** Push a freshly-scanned stack's cached file to the server.  On a
    *  name clash the server picks a new name and the file object is
    *  renamed to match.  The server's validator is recorded so the
    *  next open revalidates instead of downloading.  It is queued
    *  behind other changes and @p done is called once it is uploaded.
    *  It waits for its folder's listing, should that not have come yet,
    *  so that it has a name of its own if the folder has one like it */
   void uploadScanStack(File *f, OpDone done);

   //! the longest an upload of a scan waits for its folder's listing
   static constexpr int kListingWaitMs = 30000;

   /** Take the server's reply to the upload of @p stack: why it failed,
    *  unless @p ok, else the name it gave it and its validator */
   void uploadedScanStack(QPointer<File> stack, bool ok,
                          const QString &error, const QJsonObject &reply,
                          OpDone opDone);

   /** Re-fetch a single stack's thumbnail from the server after its
    *  content changed (e.g. a rotation) and refresh the view. */
   /** Fetch the server's thumbnail of the page a remote stack is turned
    *  to, when that page is not here to draw it from
    *
    *  @param file   the stack
    *  @return true if the thumbnail is being fetched, false if the
    *          stack is local or has the page */
   bool fetchRemoteThumbnail (File *file);

   void refreshRemoteThumbnail(Desk *desk, class RemoteBackend *backend,
                               File *file);

   /** Crop a page of a remote stack by asking the server to do it, then
    *  keep any copy here in step.  See opCropPage() */
   void opCropPageRemote (File *file, Desk *desk, RemoteBackend *backend,
                          int pagenum, const QRectF &area, bool whole,
                          std::shared_ptr<QByteArray> undo, OpDone done);

   //! put back pages cropped by opCropPageRemote()
   void opUncropPageRemote (File *file, Desk *desk, RemoteBackend *backend,
                            int pagenum, std::shared_ptr<QByteArray> undo,
                            OpDone done);

   /** Transform a page of a remote stack by asking the server to do
    *  it, then refresh the thumbnail.  See opTransformPage(). */
   void opTransformPageRemote(File *file, Desk *desk,
                              class RemoteBackend *backend, int pagenum,
                              File::e_transform op, OpDone done);

   //! start the next queued operation, if none is running
   void runOps (void);

   /** Run an operation and wait for it to finish, for the forms of the
    *  operations which return their error.  An operation on a server
    *  waits in an event loop, which is reported to BlockWatch as
    *  @p what */
   err_info *waitForOp (const QString &what,
                        std::function<void (OpDone done)> op);

   /** the stack named @p fname in the desk for @p dir, which an operation
    *  finds again once the server has answered; invalid if it has gone */
   QModelIndex stackFor (const QString &dir, const QString &fname);

   /** A remote stack held a page at a time has been changed on the
    *  server: as remoteStackChanged(), but asking for the structure
    *  rather than waiting for it */
   void stackChangedLater (const QModelIndex &ind, const QList<int> &pages);

   /** requests to a server for one operation, made one after another;
       see runSteps() */
   struct Steps;

   /** Make the next request of @p steps, once the one before has been
       answered, or finish them; any failure finishes them at once */
   void runSteps (std::shared_ptr<Steps> steps);

   /** The server has changed the stack @p ind: have it fetched afresh,
       with its thumbnail */
   void stackChangedOnServer (const QModelIndex &ind);

   /**
    * Forget the size kept for a stack's preview, as pages have left it
    *
    * The stack is drawn as large as the largest of its pages seen so
    * far. Call this when pages leave, since that page may be among them.
    *
    * \param f   stack which pages have left (nullptr to do nothing)
    */
   void pagesLeft (File *f);

   /** Put the stacks a server made from @p sources, one each, beside them
       in the desk for @p dir, adding their names to @p namelist, then
       report @p err through @p done */
   void addMadeStacks (const QString &dir, const QStringList &sources,
                       const QStringList &made,
                       std::shared_ptr<QStringList> namelist, err_info *err,
                       OpDone done);

   //! a move of stacks to or from the trash, going one at a time
   struct TrashJob;

   /** state for fetchStacksLater(), shared with its callbacks */
   struct FetchJob;

   //! fetch what the next stack lacks, or finish once none does
   void fetchNext (std::shared_ptr<FetchJob> job);

   //! a fetch is waiting for @p f: show it with the work going on
   void fetchWaiting (std::shared_ptr<FetchJob> job, File *f);

   //! move the next stack of @p job, or finish it
   void trashNext (std::shared_ptr<TrashJob> job);

   //! bring the desks into line with what @p job moved, and report @p err
   void finishTrash (std::shared_ptr<TrashJob> job, err_info *err);

   //! operations waiting their turn; see queueOp()
   QQueue<std::function<void ()> > _ops;

   //! show how many changes are on their way to a server, if any
   void showOps (void);

   //! the changes on their way to a server, as the user sees them
   Backgroundjob *_opsJob = nullptr;

   //! the stack which facts have been offered to, and the facts
   QPersistentModelIndex _offered_stack;
   Docfacts _offered_facts;

   //! true while an operation is running
   bool _opBusy = false;

   bool getNewScaledImage (Paperscan &scan, const PPage *page, const char *data,
         int nbytes, QImage &image, int &scaled_linenum, QSize &surface);

   /** check if the list contains the scan stack - if so commit it

      returns false if we are scanning and so the operation is not permitted */
   bool checkScanStack (QModelIndexList &list, QModelIndex parent);

   /** check that stacks can be told apart by their names, which is how each
       change is recorded so that it can be undone. This fails only among
       the results of a search, where stacks from different folders can have
       the same name

      \param list  the stacks to be changed
      \param say   true to tell the user what to do instead, once however
                   many are checked at a time
      \returns true if they can be changed */
   bool canTellApart (const QModelIndexList &list, bool say = true);

   /***********************************************************************/
public:
#if 0 //p
   Q3DragObject *dragObject(void);

   /** confirm the addition of a paper stack to a maxdesk */
   struct err_info *confirmPaperstack (Desk *maxdesk, file_info *f);

   struct err_info *cancelPaperstack (Desk *maxdesk, file_info *f);

   err_info *operation (Desk::operation_t type, int ival);

   /** sets the debug level to use for newly created max files */
   void setDebugLevel (int level);

   /** returns true if the user is busy scrolling through pages */
   bool userBusy (void);

   void updatePage (Desktopitem *item);
   void pageLeft (Desktopitem *item = 0);
   void pageRight (Desktopitem *item = 0);
#endif

   //! record that no items have been added
   void resetAdded (void);

   /** record that items are about to be added

      \param parent  parent (desk) which will contain new items */
   void aboutToAdd (QModelIndex parent);

   /** request information on items added by a recent operation

      \param parent  parent containing new items
      \param start   returns row of first item added
      \param count   returns number of items added
      \returns true if any items added */
   bool itemsAdded (QModelIndex parent, int &start, int &count);

   //! returns the current directory path being displayed
   QString &getDirPath (void);

   //! what opening the folder shown has read and written so far
   const IoMeasure &folderIo () const { return _ioFolder; }

   /** clear the current directory path */
   void resetDirPath (void);

   /** read an image for page 'pagenum' of the file

      \param ind      model index to read
      \param pagenum  page number to read
      \param do_scale always false, not used (TODO: remove?)
      \param *imagep  returns pointer to allocated image (must be deleted by caller)
      \param Size     returns original size of image (image may be slightly
                           larger to accomodate padding margins)
      \param trueSize returns actual size of image (including padding margins)
      \param bpp      returns number of bits per pixel in orginal image

      \returns error, or NULL if none */
//    err_info *getImage (const QModelIndex &ind, int pagenum, bool do_scale,
//                   QImage **imagep, QSize &Size, QSize &trueSize, int &bpp);

   /** get image, updating the existing reference */
   err_info *getImage (const QModelIndex &ind, int pnum, bool do_scale,
                  QImage &imagep, QSize &Size, QSize &trueSize, int &bpp, bool blank = false) const;

   /** OCR one page of a stack and return the text.  A remote stack
       is OCRed by the server (which stores the text in the stack's
       ocr annotation); a local one uses the local OCR engine.

      \param ind      model index of stack
      \param pagenum  0-based page number
      \param text     returns the recognised text
      \returns error, or NULL if ok */
   err_info *ocrPage (const QModelIndex &ind, int pagenum, QString &text);

   /** OCR one page of a local stack with the local OCR engine, as
       ocrPage() does, keeping the words with the page where the stack
       can */
   err_info *ocrLocalPage (const QModelIndex &ind, int pagenum,
                           QString &text);

   /** whether a stack keeps what OCR reads from its pages, so that the
       background reader can read it: a local .max stack. A remote
       stack's pages are for its server to read */
   bool keepsOcr (File *f) const;

   /** ask the server holding a remote stack to read its pages which have
       not been read, before its other stacks

      \param ind  model index of the stack
      \returns error, or NULL if ok: an error if the stack is not remote,
               or its server does not read pages */
   err_info *askServerToRead (const QModelIndex &ind);

   /** show a stack turned to a page, reading it first if it has not been,
       so that its preview is made, as for a stack found by a search

      \param ind      model index of stack
      \param pagenum  0-based page number */
   void showAtPage (const QModelIndex &ind, int pagenum);

   /** what OCR has read from a page of a stack

      \param ind      model index of stack
      \param pagenum  0-based page number
      \param page     returns what was read, empty if the page has not
                      been read or the stack cannot keep it */
   void getPageOcr (const QModelIndex &ind, int pagenum, OcrPage &page);

   /** Make sure a stack's page content is available locally.  For a
       local desk this is a no-op (buildItem() already loads files as
       they are shown).  For a remote desk it downloads the stack's
       file into the backend's disk cache (revalidating a cached copy
       cheaply) and parses it, so pagecount(), getImage() and friends
       work just as they do locally.  Call before reading pages.

      \param ind    model index of stack
      \returns error, or NULL if the content is ready */
   err_info *ensureContent (const QModelIndex &ind);

   /** Fetch one page of a remote stack held a page at a time, if its
    *  file is not here yet.  Blocks; GUI thread only, like
    *  ensureContent().  A no-op for any other stack. */
   err_info *ensurePage (const QModelIndex &ind, int pagenum);

   /** A remote stack held a page at a time has been changed on the
    *  server.  Drop the page files now stale (@p pages, 0-based; an
    *  empty list means every page, as after anything that renumbers
    *  them), fetch the structure again and rebuild the item, so what
    *  is shown follows the server rather than a mirrored guess.  A
    *  no-op for any other stack. */
   err_info *remoteStackChanged (const QModelIndex &ind,
                                 const QList<int> &pages);

   /** Start fetching a remote stack's bytes if they are not cached yet.
    *  Call from the GUI thread only.  Returns at once; true means the
    *  bytes are still on their way, so the caller should show whatever
    *  placeholder it has and wait to be asked again. */
   bool requestContent (const QModelIndex &ind);

   /** Start fetching one page of a remote stack held a page at a time,
    *  if its file is not here yet.  GUI thread only; returns at once.
    *  True means the page is on its way, so show the placeholder.
    *  False for a local stack, a stack fetched whole, or a page that is
    *  already here. */
   bool requestPage (const QModelIndex &ind, int pagenum);

   /** Ask the server for a small image of a page of a remote stack which
    *  is not here, for a list of the stack's pages to show rather than
    *  fetching the whole page; pagePreviewReady() brings it, or a null
    *  image if it cannot be had.  GUI thread only; returns at once.
    *
    *  @param size  how big the list draws a page
    *  @return true if it is on its way, false for a local stack, or one
    *          whose structure is not here yet */
   bool requestPagePreview (const QModelIndex &ind, int pagenum,
                            const QSize &size);

   /** Whether an image of a page of a remote stack to show at @p pixels
    *  along its longest side is worth asking for rather than the page
    *  itself: the page is not here, and is big enough that such an
    *  image saves much, as a colour page is, while a black-and-white
    *  page is small already.  False if the image would be nearly as big
    *  as the page */
   bool pageViewWorthwhile (const QModelIndex &ind, int pagenum, int pixels);

   /** Ask the server for an image of a page of a remote stack to show at
    *  @p pixels along its longest side, as pageViewWorthwhile() says is
    *  worth it; pageViewReady() brings it, or a null image if it cannot
    *  be had.  GUI thread only; returns at once.
    *
    *  @return true if it is on its way */
   bool requestPageView (const QModelIndex &ind, int pagenum, int pixels);

   //! the size of a page as its stack has it, even if the page is not here
   QSize pageTrueSize (const QModelIndex &ind, int pagenum);

   /** gets an image of a page scaled to the exact requested size, using
       either the preview or full image. Returns a pixmap which is first freed
       if non-null.

       In the case of an error, this function returns an error pixmap, and
       does not report the error. It can presumably be recreated and is
       probably logged against the file anyone, so the the user can later
       click on the file to obtain the error message.

       \param ind       stack index
       \param pagenum   page number
       \param size      desired size in pixels
       \param pixmap    on entry, the old pixmap (or 0), on exit the new pixmap
       \param blank     modified the pixmap to indicate that this page is blank

       A page of a remote stack which is not here is asked for, leaving the
       pixmap as it is, rather than waited for */
   void getScaledImage (const QModelIndex &ind, int pagenum, QSize &size,
         QPixmap &pixmap, bool blank) const;

   /** reads the OCR text from a page

      \param ind     index of stack to read
      \param pagenum page number to read
      \param str     returns string containing OCR text */
   err_info *getPageText (const QModelIndex &ind, int pagenum, QString &str);

   QString getPageName (const QModelIndex &ind, int pnum) const;

   /** works through a list of indexes, counting the pages in each stack.
       Returns the total number of pages

      \param list    list to count
      \param sepSheets true to put each stack on a separate sheet (i.e. with
                       a blank page afterwards if it is an odd number of pages.
                       This helps with duplex printers.
      \returns total number of pages */
   int countPages (QModelIndexList &list, bool sepSheets);

   /** returns a string with information on the given page in the format

      aMP, bxc d ebpp, fMB of gMB

      where:
         a is Megapixels
         b is width in pixels
         c is height in pixels
         d is 'Mono/Grey/Colour'
         e is size in bytes
         f is size of stack in bytes

     \returns image information string */
   QString imageInfo (const QModelIndex &ind, int pagenum, bool extra) const;

   /** returns the stack size in bytes

      \param ind           model index of stack */
   int imageSize (const QModelIndex &ind) const;

   /** returns information about the image and preview sizes

      \param ind           model index of stack
      \param pagenum       page number within stack
      \param preview_size  returns pixel size of preview
      \param image_size    returns true pixel size of image (including padding margins) */
   err_info *getImagePreviewSizes (const QModelIndex &ind, int pagenum,
      QSize &preview_size, QSize &image_size) const;

   /** returns the preview image for a particular page. If there is an
       error it returns an error pixmap

      \param ind        model index of stack
      \param pagenum    page number within stack
      \param *pixmapp   returns pixmap
      \param blank         true to show image as 'blank'
      \returns error, or NULL if none */
   err_info *getImagePreview (const QModelIndex &ind, int pagenum,
         QPixmap &pixmap, bool blank = false) const;

   /** True if showing a page at the given size needs a full decode
       rather than the small stored preview (i.e. it is worth doing on
       the render thread) */
   bool imageNeedsDecode (const QModelIndex &ind, int pagenum,
         const QSize &size) const;

   /** Decode and scale a page to a QImage, for the background render
       thread (which cannot make a QPixmap). Serialised with all other
       file access. */
   err_info *getScaledImageData (const QModelIndex &ind, int pagenum,
         const QSize &size, bool blank, QImage &image) const;

   /** Serialises access to the .max files, which are not thread-safe, so
       the render thread and the GUI thread never decode at once */
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
   mutable QRecursiveMutex _imageMutex;
#else
   mutable QMutex _imageMutex {QMutex::Recursive};
#endif

   /** deletes a pixmap if non-null, and not one of our internal ones. Sets
       *pixmapp to 0

       \param *pixmapp  pixmap pointer to delete */
   void deletePixmap (QPixmap **pixmapp) const;

   /** returns the timestamp for the given image

      \returns string containing timestamp */
   QString imageTimestamp (const QModelIndex &ind, int pagenum);

signals:
   void newContents (const char *str);

   /** emitted when something has been added to a repository's record of
       activity

      \param root  the top of the repository */
   void activityRecorded (const QString &root);

   /** emitted when the current directory has changed

      \param dirPath    the directory we changed to
      \param index      index of the new desk in Desktopmodel */
   void dirChanged (QString &dirPath, QModelIndex &index);

   //! signal emitted when we have finished updating the viewer
   void updateDone ();

   //! signal emitted when we have changed the model. We recheck item positions
   void modelChanged ();

   /** signal emitted when we have changed directory and finished adding
       to the model */
   void viewRefreshed ();

   void canRedoChanged (bool canUndo);
   void canUndoChanged (bool canUndo);
   void redoTextChanged (const QString &redoText);
   void undoTextChanged (const QString &undoText);
   void undoChanged (void);

#if 0//p
   void signalStackItem (Desktopitem *dest, Desktopitem *src);
   void signalStackItems (Desktopitem *dest, Q3PtrList<Desktopitem> &items);
   void showPage (Desk *maxdesk, file_info *f);
   void signalItemMoved (Desktopitem *item);
   void selectFolder (const QString &dir);

   /** signal emitted when a new item is selected

      \param item    item selected
      \param user_busy  true if the user is busy doing things, so we should hurry */
   void itemSelected (Desktopitem *item, bool user_busy);
#endif
   /** emitted when a new page is scanned

      \param coverageStr      coverage string for user
      \param mark_blank       true if page should be marked blank */
   void newScannedPage (const QString &coverageStr, bool mark_blank,
                        int rotate);

public:
   /** clone a model

      \param contents      parent model
      \param slist         list of indexes to add from parent model */
   void cloneModel (Desktopmodel *contents, QModelIndex parent);

   /**
    * @brief Select a new directory to display
      @param dirpath    full path directory to show
      @param rootpath   root directory for this branch of the model
      @param meas       measurer for text
      @param wait       for a folder on a server, wait until its files
                        are listed; otherwise they appear once they are
      @returns parent model-index for the items
    */
   QModelIndex showDir(QString dirPath, QString rootPath, Measure *meas,
                       bool wait = false);

   /**
    * @brief Refresh the current directory contents
      @param dirpath    full path of directory to refresh
      @returns parent model-index for the items
    */
   QModelIndex refresh(QString dirPath);

   //! Refresh the given directory
   void refresh(QModelIndex ind);

   /**
    * @brief Add the matches to a desk
    * @param dirPath   Directory path to search (without "/")
    * @param rootPath  Path to top-level repository directory (without ("/")
    * @param matches   List of file paths to add, relative to dirPath
    * @param meas      Measurer for text
    * @param pages     For a remote repository, the page to turn each
    *                  stack to, by its path in the repository
    * @return  Desktopmodel of the desk to display
    */
   QModelIndex finishFileSearch(QString dirPath, QString rootPath,
                                const QStringList& matches, Measure *meas,
                                const QHash<QString, int> &pages = {});

   /** find the stacks in a folder, or its subfolders, with some words
       on their pages, and show them as a search's results, best first,
       each turned to the page which matches best.

       A local repository's index is kept next to its stacks and is
       brought up to date first; a remote one is searched by its server

      \param path      the folder to look in (without "/")
      \param rootPath  the repository's top folder (without "/")
      \param text      the words, as the user typed them
      \param meas      measurer for text
      \param found     returns the desk of the stacks found
      \param count     returns how many were found
      \param op        shows progress as a local index is brought up to
                       date, or nullptr
      \param complete  if non-null, returns false when a server is still
                       building its index, so some stacks may be missing
      \returns error, or NULL if ok */
   err_info *findText (const QString &path, const QString &rootPath,
                       const QString &text, Measure *meas,
                       QModelIndex &found, int &count,
                       Operation *op = nullptr, bool *complete = nullptr);

   /** called when a search for text is done, with any error, the desk of
       the stacks found, how many there are, and whether the server's
       index is complete */
   using Found = std::function<void (err_info *err, const QModelIndex &found,
                                     int count, bool complete)>;

   /** search for text, as findText() does, but without waiting for a
       server: @p done is called once the stacks are found */
   void findTextLater (const QString &path, const QString &rootPath,
                       const QString &text, Measure *meas, Operation *op,
                       Found done);

   /** search the names of the stacks in a folder on a server, and in its
       subfolders, for @p text, without waiting for the server: @p done is
       called once the stacks are found

       \returns false if @p rootPath is not on a server, so nothing is
                done */
   bool findNamesLater (const QString &path, const QString &rootPath,
                        const QString &text, Measure *meas, Found done);

public slots:
   /** advises the model of the current context index (default item for
       operations */
//    void slotNewContextEvent (QModelIndex &index);

#if 0//p
//    void moveDir (QString &src, QString &dst);

#endif //p

protected slots:
   /** add the next item in the maxview to the viewer */
   void nextUpdate (void);

   /** save the maxdesk file */
   void aboutToQuit (void);

#if 0 //p

   void duplicateTiff (Desktopitem *item = 0);
   void deleteStack (void);
   void locateFolder (Desktopitem *item = 0);
   void duplicatePage (Desktopitem *item = 0);

private:
   void doUnstackPage (Desktopitem *item, bool remove);
   void contentsContextMenuEvent ( QContextMenuEvent * );
   Desktopitem *itemFind (struct file_info *file);

#endif // 0
   /** open the file at the given row in the list, get its pixmap and update
       the view */
   void buildItem (QModelIndex index);

   /** flush all desks */
   void flushAllDesks (void);

protected:
   /** search a local repository's index for text, bringing it up to date
       first, as findTextLater() does

      \param path      the folder to search, with its subfolders
      \param root      the repository's top folder, without a trailing "/"
      \param rootPath  the repository's top folder, as given
      \param query     the words to match, from SearchIndex::matchQuery()
      \param meas      measurer for text
      \param op        shows progress as the index is brought up to date,
                       or nullptr
      \param found     returns the desk of the stacks found
      \param count     returns how many were found
      \returns error, or NULL if ok */
   err_info *findLocalText (const QString &path, const QString &root,
                            const QString &rootPath, const QString &query,
                            Measure *meas, Operation *op, QModelIndex &found,
                            int &count);

   /** remove rows from the model. Note this does not change the underlying
      maxdesk information, which is assumed to be done already */
   void internalRemoveRows (int row, int count, const QModelIndex &parent);

   /** forget the thumbnails asked for for @p count files of @p desk from
       @p row, which are going, so that one coming later is dropped
       rather than reaching a file which has gone */
   void forgetThumbnails (Desk *desk, int row, int count);

   /* remove rows from the model. Note this does not change the underlying
      maxdesk information, which is assumed to be done already.

      \param row     the row number to remove
      \param count   number of rows to remove
      \param parent  the parent model index */
   bool removeRows (int row, int count, const QModelIndex &parent);

   /* remove rows from the model. Note this does not change the underlying
      maxdesk information, which is assumed to be done already.

      \param list    list of rows to remove */
   void removeRows (QModelIndexList &list);

   /** insert a new row into the list

      \param row     the row number to insert before
      \param parent  parent model index
      \param di      the item to insert */
   bool insertRow (int row, const QModelIndex &parent);

   /** handles a new item being created in the model. The item must have been
       already added to the Desk

      This function does these things:
         1. Tells the model about the new row
         2. Emits datachanged() so that its pixmap will appear, etc.

      \param row     row number of the item
      \param parent  parent desk
      \param list    a model index list to which the new item is added */
   void newItem (int row, QModelIndex parent, QModelIndexList &list);

   /** adds a number of new items to the model - they will added after all
       other rows

       \param flist  list of files to add */
   void insertRows (QList<File *> &flist, QModelIndex parent);
   using QAbstractItemModel::insertRows;

   /** save persistent model indexes in preparation for a change to the model.
       This function isn't useful yet... */
   void savePersistentIndexes (void);

   /** restore persistent model indexes (some may become invalid) */
   void restorePersistentIndexes (void);

   /** email a set of files
   
      \param fname   filename to use for zip file (if required). The extension 
                     of this is ignored and replaced with .zip
      \param fnameList list of filenames to send (each a full path)
      \param can_delete returns true if the original files can be deleted,
                     false if the email program wants them to stay around
      \returns error or NULL if ok */
   err_info *emailFiles (QString &fname, QStringList &fnamelist, bool &can_delete);

   /** convert the selected files ready for email or copy

       Each file is converted to the requested type into a temporary
       file, or its own path is used when type is Type_other.

      \param slist      list of files to package
      \param type       type to convert to (or Type_other to leave as is)
      \param copies     copies of the remote files, by their pathnames,
                        from workCopiesLater()
      \param op         operation to update with progress
      \param fname      returns a name to use for the zip, if needed
      \param fname_list returns the list of files to put on the clipboard
      \param tmp_list   returns the temporary files which may be deleted
      \returns error or NULL if ok */
   err_info *packageFiles (QModelIndexList &slist, File::e_type type,
         const QHash<QString, QString> &copies, Operation &op,
         QString &fname, QStringList &fname_list, QStringList &tmp_list);

   /** fetch a copy of each remote stack in @p list into the temporary
       folder, a stack at a time, without waiting; @p done is called with
       any error and each copy's path, by its stack's pathname */
   void workCopiesLater (const QModelIndexList &list,
         std::function<void (err_info *err,
                             const QHash<QString, QString> &copies)> done);

   /** package files and email them or put them on the clipboard, with
       copies of the remote ones from workCopiesLater(), deleting what
       is not needed afterwards */
   err_info *sendFiles (QModelIndexList &slist, File::e_type type,
         const QHash<QString, QString> &copies, bool clipboard);

   /** put files on the clipboard as a text/uri-list

       If more than one file is given they are packed into a zip first.

      \param fname     filename to use for the zip file, if needed
      \param fnamelist list of files to put on the clipboard (full paths)
      \param can_delete returns true if the original files can be deleted,
                     false if they must stay around for the paste
      \returns error or NULL if ok */
   err_info *copyFilesToClipboard (QString &fname, QStringList &fnamelist,
         bool &can_delete);

private:
   QList<Desk *> _desks;  //!< the model directories
   QTimer *_updateTimer;  //!< each time this times out we update another item

   //! we update items in the background, this is the next one to be updated
   int _upto;
//    Desk *_desk;
//   Desktopitem *_hit;    //!< desktop item which was clicked on
   int _hitwhich;        //!< which part of desktop item was clicked
//    Desktopitem *_contextItem;
   int _addCount;        //!< number of things added to the maxdesk so far
   Operation *_op;       //!< operation being performed
   int _debug_level;     //!< the debug level to use for max debugging
   bool _subdirs;        //!< true if searched subdirectories
   bool _said_shared = false;  //!< canTellApart() is to tell the user why
   QString _forceVisible;  //!< pathname of item to force to be visible when updating is completed
   bool _stopUpdate;     //!< signal to stop an update which is in progress
   QModelIndex _update_parent;   //!< parent desk for current update operation

   // note that these two change all the time
   QString _dirPath;    //!< current directory path
   QString _rootPath;   //!< root path for current directory

   QPersistentModelIndex *_drop_target;
   QPersistentModelIndex _context_index;
   Desktopundostack *_undo;   //!< the undo stack
   QModelIndex _scan_parent;  //!< index of desk that we are scanning into
   Desk *_scan_desk;          //!< desk that we are scanning into
   File *_scan_file;     //!< file that we are scanning into
   QStringList _to_pdf;  //!< paths of scanned stacks waiting to be PDFs
   bool _scan_err;          //!< true if we hit an error while scanning and should stop
   bool _about_to_add;        //!< true if about to add some items
   int _add_start;            //!< first row of added item
   Desktopmodelconv *_modelconv;  //!< model converter
   class Dirmodel *_dirmodel = nullptr;  //!< Source of backend lookups

   /** Pending async-thumbnail requests: token from
    *  RemoteBackend::fetchThumbnailAsync → File* that wants the
    *  result.  Cleared in the slot. */
   QHash<quint64, File *> _pendingThumbnails;

   //! an image of a page on its way from requestPageImage()
   struct PendingPageImage
      {
      QPersistentModelIndex stack;
      int pagenum = 0;
      bool view = false;      //!< for requestPageView(), not a preview
      };

   //! the images of pages on their way, by token
   QHash<quint64, PendingPageImage> _pendingPagePreviews;

   /** ask for an image of a page, at @p size as the server's thumbnail
       endpoint takes it, for requestPagePreview() or, if @p view,
       requestPageView() */
   bool requestPageImage (const QModelIndex &ind, int pagenum,
                          const QString &size, bool view);

   //! stacks whose bytes are being fetched, by request token
   QHash<quint64, QPersistentModelIndex> _pendingContent;

   //! pages being fetched, by request token
   QHash<quint64, QPair<QPersistentModelIndex, int> > _pendingPages;

   /** true once the model is being destroyed, after which it neither
       asks the server for anything nor acts on what comes back */
   bool _closing = false;

   /** The stack as a page-at-a-time Filemax, if the server serves
    *  pages and the file is a max file: sets its page directory on
    *  first use.  Null otherwise, meaning fetch the whole file. */
   class Filemax *sparseFor (File *file, class RemoteBackend *remote,
                             Desk *desk);

   /** List again each folder which is on a desk, of some in a repository
    *  on a server where stacks have changed */
   void refreshServerDesks (class RemoteBackend *remote, const QString &repo,
                            const QStringList &folders);

   /** Follow a server: its thumbnails, and the changes made on it, whoever
    *  makes them.  This does nothing if it is followed already */
   void connectServerSignals (class RemoteBackend *remote);

   /** Connect a backend's fetch signals to this model, once */
   void connectContentSignals (class RemoteBackend *remote);

   //! backends already connected to cachedFileReady()
   QSet<class RemoteBackend *> _contentBackends;
   /** Set of RemoteBackends we've already connected our slot to,
    *  so we don't connect twice when revisiting the same desk. */
   QSet<class RemoteBackend *> _connectedBackends;
   QFontMetrics *_fm;         //!< metrics for the standard font (used for guessing sizes)

   /** true if we should generate a scaled image when new scan data is
       received */
   bool _need_scaled_image;
   QSize _scaled_image_size;  //!< size of scaled image to generate
   /* progress tracker per page in the active scan (keyed by
      PPage::pagenum()) so a progressive duplex scan can advance front
      and back independently. Reset by pageStarting() / replaced by
      registerScaledImageSize() whenever the size changes. */
   QHash<int, int> _scaled_linenums;
   QHash<int, double> _scaled_factors; //!< scale factor used per page
   QPixmap _unknown;
   QPixmap _no_access;
   mutable QPixmap _waiting;  //!< see waitingPixmap()
   QStringList _persistent_filenames;  //!< list of filename for each persistent model index (used when saving)
   QList<QPersistentModelIndex> _pending_scan_list; //!< list of stacks which need to be scanned

   //! stacks to look through for their cover once those are read
   QList<QPersistentModelIndex> _pending_cover_list;

   //! what opening the folder shown has read and written (see IoStats)
   IoMeasure _ioFolder;

   //! what had been counted when _ioFolder was last logged
   IoStats::Counts _ioLogged;

   //! log what opening the folder has cost so far (PAPERMAN_IOSTATS)
   void logFolderIo (void);

   /** this field should not be required any more. With the previous model
       revision, files were deleted in opDeleteStacks() before they were
       removed from the model. Now, we call File::remove() which only
       deletes the file. The actually delete of the File object happens
       later, properly bracketed by beginRemoveRows() and endRemoveRows() */
   bool _model_invalid;  //!< model is temporarily invalid and cannot be accessed

   bool _minor_change;   //!< true if a dataChanged() signal is only for a minor change (no image data)
   bool _pagenum_change; //!< true if a dataChanged() signal is for a change of the current page, by navigation or by its moving

   QTimer *_flushTimer;    //!< time to indicate when we need to flush the desks
   QModelIndex _subdirs_index;      //!< model index for our subdirectory search desk
   bool _cloned;  //!< true if this model is cloned from another
   QModelIndex _otherdir_index;  //!< model index for import directory
   };



/* we use a proxy class to filter the source model. This allows us to easily
implement the filter feature, where the user can type a few characters and
see only those files which match.

The view uses the proxy model, but most of the underlying operations use
the source model, typically referred to as _content. It is possible to
convert indexes between the two using the class Desktopmodelconv */


class Desktopproxy : public QSortFilterProxyModel
   {
   Q_OBJECT
public:
   Desktopproxy (QObject *parent);
   ~Desktopproxy ();

   // set up the proxy to include only the given rows from the parent
   void setRows (int parent_row, int child_count, QList<int> &rows);

protected:
   bool filterAcceptsRow (int source_row, const QModelIndex& source_parent) const;

private:
   QBitArray _rows;
   int _parent_row;
   bool _subset;
   };


/** a class for converting things between the proxy model and the source
model. This class understands how to do these operations, and can be
provided to other classes that need it */

class Desktopmodelconv : public QObject
   {
   Q_OBJECT
public:
   Desktopmodelconv (Desktopmodel *source, Desktopproxy *proxy, bool canConvert = true);

   /** constructor for a null converter which does nothing */
   Desktopmodelconv (Desktopmodel *source, bool canConvert = true);
   ~Desktopmodelconv ();

   /** given a model, this returns the Desktopmodel equivalent. This might
       normally be the same thing (with just a cast), but where a proxy
       model is in use (for sorting or filtering) then they are completely
       different.

       \param model  base model which the indexes relate to
       \returns Desktopmodel pointer */
   Desktopmodel *getDesktopmodel (const QAbstractItemModel *model);

   /** converts a list of model indexes to those required by Desktopmodel

       \param model  base model which the indexes relate to
       \param list   list to convert */
   void listToSource (const QAbstractItemModel *model, QModelIndexList &list);

   /** converts a model index to one required by Desktopmodel

       \param model  base model which the index relate to
       \param index  index to convert */
   void indexToSource (const QAbstractItemModel *model, QModelIndex &index);

   /** converts a list of model indexes to those required by the proxy

       \param model  base model which the indexes relate to
       \param list   list to convert */
   void listToProxy (const QAbstractItemModel *model, QModelIndexList &list);

   /** converts a model index to one required by the proxy

       \param model  base model which the index relate to
       \param index  index to convert */
   void indexToProxy (const QAbstractItemModel *model, QModelIndex &index);

   void debugList (QString name, QModelIndexList &list);

   /** asserts that everything passed in relates to the source model rather
       than the proxy model

       \param model  base model which the indexes relate to
       \param index  index to check, or 0
       \param list   list to check, or 0 */
   void assertIsSource (const QAbstractItemModel *model,
      const QModelIndex *index, const QModelIndexList *list);

private:
   Desktopmodel *_source;
   Desktopproxy *_proxy;
   bool _can_convert;   //!< true if conversions are allowed
   };

