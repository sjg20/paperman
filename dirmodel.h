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

#pragma once

#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QHash>
#include <QSortFilterProxyModel>

#include <functional>
#include <memory>

#include "activitylog.h"
#include "backend.h"

class Operation;
class TreeItem;

struct err_info;

/**
 * @brief A node in the directory tree
 *
 * Each node represents a directory. The invisible root has children
 * that are the top-level repositories. Below that are subdirectories
 * scanned lazily with QDir.
 */
struct DirNode
   {
   QString name;           //!< display name (leaf directory name)
   QString fullPath;       //!< absolute path on disk
   DirNode *parent;        //!< parent node, nullptr for invisible root
   QVector<DirNode *> children;
   bool populated;         //!< true if children have been scanned
   int row;                //!< position among siblings

   /** Data source used to list this node's children.  Non-owning;
    *  the Backend lives on the owning Diritem.  Propagated from
    *  parent to child during populateNode(); the top-level node for
    *  each Diritem is seeded in addDir(). */
   Backend *backend;
   /** Repository name (basename of the Diritem's root) used as the
    *  key when calling backend->browseDirectory(). */
   QString repoName;

   /** True if the last populateNode() against this node failed (e.g.
    *  the backend was unreachable).  Surfaced via the tooltip role
    *  so the user can see why a folder appears empty.  Cleared by
    *  Dirmodel::refresh() so re-clicking a failed branch retries. */
   bool loadFailed;
   QString loadError;

   /** True while an async backend call is in flight for this node.
    *  Used by Dirmodel::populateNode() to avoid issuing duplicate
    *  requests and to display a "Loading…" placeholder child. */
   bool loading;

   DirNode() : parent(nullptr), populated(false), row(0),
               backend(nullptr), loadFailed(false), loading(false) {}
   ~DirNode() { qDeleteAll(children); }
   };


/**
 * @brief An item in the list of top-level paper repositories
 *
 * This contains information about a paper repository, including the top-level
 * directory containing it. A list of these is contained in Dirmodel, which
 * handles all the repositories visible to paperman.
 */
class Diritem
   {
public:
   Diritem ();
   ~Diritem ();

//   void setRecent(QModelIndex index);
   bool isRecent(void) { return _recent; }

   QString dir (void) const { return _dir; }
//   bool valid (void) { return _valid; }

   /**
    * @brief Sets the directory, returning true if ok
    * @param dir   directory to set, updated to canonical path
    * @return true if valid, false if directory is invalid
    */
   bool setDir(QString& dir);

   //!< Read or create a cache
   TreeItem *ensureCache(Operation *op);

   //!< Build a cache
   TreeItem *buildCache(Operation *op);

   // Drop the cache and free memory
   void dropCache();

   /**
    * @brief Refresh the cache from the given path
    * @param Root path to refresh. Set this to the parent of anything that has
    *        changed
    * Return: true if OK, false on failure to write cache to file
    */
   bool refreshCache(const QString path, Operation *op);

   /**
    * @brief Add a single file to the cache
    * @param dirPath  Full path to the directory containing the file
    * @param filename Leaf filename to add
    * @return true if OK, false on failure
    */
   bool addFileToCache(const QString &dirPath, const QString &filename);

   /**
    * @brief Note in the cache that an empty folder was made or removed
    * @param path   Full path of the folder
    * @param there  true if it was made, false if it was removed
    *
    * This does nothing if the cache has not been read, since the folder is
    * found when it is
    */
   void noteFolder(const QString &path, bool there);

   /**
    * @brief Bring the cache up to date with what is on disk
    * @param dirPath  Full path of the folder to look in
    *
    * This finds what has been added, renamed, moved or deleted since the cache
    * was written, whether by this program or not, by listing the folders which
    * have changed; see utilSyncTree(). A repository on a server is left alone,
    * as is one which cannot be reached
    */
   void syncCache(const QString &dirPath);

   /**
    * @brief Bring folders in the cache up to date with what is on disk
    * @param paths  Folders to look in, relative to this directory
    * @return true if the cache has changed
    *
    * Folders made outside this program are not in the cache until it is
    * refreshed. This lists each folder and only scans it if its
    * subdirectories differ. A folder is looked in at most once in
    * YEAR_READ_MS, as this is called for each key typed. A repository on a
    * server is left alone, since its tree comes from the server each time
    */
   bool readYearFolders(const QStringList &paths, Operation *op);

   DirNode *node() const { return _node; }
   void setNode(DirNode *node) { _node = node; }

   /** Transfer ownership of @p backend to this Diritem.  Replaces any
    *  prior backend.  Called by Dirmodel::addDir() to bind the item
    *  to a concrete data source. */
   void setBackend(Backend *backend);

   /** Non-owning pointer to the backend (or nullptr if not set). */
   Backend *backend() const { return _backend.get(); }

   /** Fetch the tree of folders from the server, for a repository on
    *  one, to use as the cache; @p done is called with an empty string,
    *  or why it failed.  The cache of a repository on a server is only
    *  had this way, since its folders cannot be scanned here
    *
    *  @return false if the repository is not on a server */
   bool fetchFolders(QObject *context,
                     std::function<void(const QString &error)> done);

private:
   // Get the filename for the dir cache
   QString dirCacheFilename() const;

   // Read any available cache of the directory tree
   bool readCache();

private:
   QString _dir;      //!< the directory
   bool _recent;     //!< true if this item displays a 'recent' list
   TreeItem *_dir_cache;  //!< Cache of the directory tree, or 0
   QHash<QString, QElapsedTimer> _year_read;  //!< When each folder was read
   DirNode *_node;   //!< The associated DirNode in the model tree
   std::unique_ptr<Backend> _backend;  //!< Data source for this repo
   };


/** this model is like a QAbstractItemModel, but adds the facility to create
some top level 'mounts'. At the top level, only these mounts are present, and
each points to a directory somewhere in the tree. Therefore once in the
tree somewhere it is only possible to rise up to the top level mount for
that position

For example we might have top level directories like this:

/pub/paper
   finance
   marketing
   projects
/pub/starmpaper


So the root parent will indicate that there are two rows, and asking for
either of these will return one of our special indexes (corresponding to
a Diritem). Going below (for example) /pub/paper you will see whatever
is in that directory. In this case that is the three items finance,
marketing and projects. Asking for the parent of one of these three will
return our special Diritem parent for /pub/paper, not the normal
QAbstractItemModel node. Asking for the parent again (of /pub/paper) will
return QModelIndex()

*/

class Dirmodel : public QAbstractItemModel
   {
   Q_OBJECT

   friend class TestDirmodel;

public:
   enum Roles {
      FilePathRole = Qt::UserRole + 1,
      FileNameRole = Qt::UserRole + 2
   };

   Dirmodel (QObject * parent = 0);
   ~Dirmodel ();

   bool dropMimeData(const QMimeData *data, Qt::DropAction action,
                     int row, int column, const QModelIndex &parent) override;
   /**
    * @brief add a new repository directory to the list
    * @param dir           directory add (updated to canonical path)
    * @param ignore_error  add the dir even if it doesn't exist
    * @return true on success, else false
    */
   bool addDir(QString& dir, bool ignore_error = false);

   /**
    * @brief Add every repository served by a remote paperman-server
    *        as a top-level item.  Each repo becomes its own Diritem
    *        backed by RemoteBackend.
    * @param baseUrl   Server base URL, e.g. http://ohau:8081
    * @param errorOut  If non-null, populated with the failure
    *                  reason when the call returns false
    * @return true if at least one repository was added
    */
   bool addRemoteRepository(const QUrl &baseUrl, QString *errorOut = nullptr);

   //! called once a request to a server is done, with why it failed
   using Finished = std::function<void (const QString &error)>;

   /** Add every repository served by a server, as the other
    *  addRemoteRepository() does, but without waiting for it: each
    *  appears once the server has listed them, and @p done is then
    *  called, with an empty error if it worked */
   void addRemoteRepository(const QUrl &baseUrl, Finished done);

   /** whether the desktop can use a server, saying why not in
    *  @p errorOut: one from before the /v1 API, or with a newer major
    *  version of it, cannot be used.  @p probe has fetched /v1/status */
   static bool serverUsable(const class RemoteBackend &probe,
                            const QUrl &baseUrl, QString *errorOut);


   /**
    * @brief Return the Backend that owns @p rootPath, or nullptr if
    *        no top-level repository matches.  Non-owning pointer.
    */
   Backend *backendForRoot(const QString &rootPath) const;

   /**
    * @brief Return the top-level repository which holds @p path, or an
    *        empty string if none does.
    */
   QString rootForPath(const QString &path) const;

   /**
    * @brief Return the top-level repositories which are folders on this
    *        machine, in order, leaving out those on a server.
    *
    * These are the ones to remember between runs: a server's are found
    * again by asking the server.
    */
   QStringList localRoots() const;

   /**
    * @brief Return true if a repository of the server at @p url is in
    *        the model, however the address is written
    */
   bool hasServer(const QUrl &url) const;

   /**
    * @brief Return true if @p path is the address of a repository on a
    *        server (http://host/repo) and not a folder on this machine.
    */
   static bool isServerPath(const QString &path);

   /**
    * @brief Log in to a paperman-server with credentials and cache
    *        the resulting bearer token under the server's UUID so
    *        a subsequent addRemoteRepository call (or another tool)
    *        picks it up automatically.
    * @param baseUrl    Server URL
    * @param user       Username
    * @param password   Password
    * @param errorOut   If non-null, set to the failure reason
    * @return true on success
    */
   bool loginToServer(const QUrl &baseUrl, const QString &user,
                      const QString &password,
                      QString *errorOut = nullptr);

   /** Log in to a server, as the other loginToServer() does, but
    *  without waiting for it: @p done is called once it is done, with
    *  an empty error if it worked */
   void loginToServer(const QUrl &baseUrl, const QString &user,
                      const QString &password, Finished done);

   //! how to log in to a server
   enum class LoginKind
      {
      Password,      //!< with a name and password
      Invite,        //!< the first time, with an invite code, choosing a
                     //!< password
      Recover,       //!< with the recovery code, setting a new password
      };

   /** Log in to a server as loginToServer() does, in one of the ways a
    *  server which keeps the papers encrypted allows.  @p done is also
    *  given the recovery code, if the server made one, which the person
    *  must be shown, as it is the only time they see it */
   void loginToServer(const QUrl &baseUrl, LoginKind kind,
                      const QString &user, const QString &code,
                      const QString &password,
                      std::function<void (const QString &error,
                                          const QString &recoveryCode)> done);

   /** Aggregate network-activity stats shared across every
    *  RemoteBackend the model owns.  Lazily created on the first
    *  remote add.  Non-owning pointer; the model owns the
    *  underlying QObject. */
   class BackendStats *stats();

   /** Remove a repository directory from the list

     \param index    model index of directory to remove */
   bool removeDirFromList (const QModelIndex &index);

   /**
    * @brief Make a folder in a repository on a server, without waiting;
    * once it is made, the folder tree shows it, if its parent is listed
    * @param path     Full path of the folder to make
    * @param context  What the reply is tied to
    * @param done     Called with an empty string, or why it failed
    * @return false if the folder is not in a repository on a server, so
    *         that nothing is done; mkdir() makes one locally
    */
   bool mkdirLater(const QString &path, QObject *context,
                   std::function<void(const QString &error)> done);

   /**
    * @brief Show a folder which has been made on a server, by listing
    * again the nearest one above it which the tree has
    * @param path  Full path of the folder
    */
   void folderMade(const QString &path);

   /**
    * @brief mkdir
    * @param parent  parent directory to create it in
    * @param name    name of directory to create
    * @param op      operation to track progress (nullptr if none)
    * @return Index of the created dir, or QModelIndex() on error
    */
   QModelIndex mkdir(const QModelIndex &parent, const QString &name,
                     Operation *op);

   /** count the number of files in a directory, upto the given maximum. Then
       return a string like '45 files', or 'no files' */
   QString countFiles(const QModelIndex &parent, int max);

   /**
    * @brief Remove a directory from disk
    * @param index  Model index of directory to remove
    * @return true on success, false on failure
    */
   bool rmdir(const QModelIndex &index);

   /**
    * @brief Make a folder, in one which is there, showing it in the tree
    * @param path  Full path of the folder
    * @return true if it was made
    *
    * Nothing else in the tree changes, so whatever is open or selected stays
    * so. This is for a repository on this computer. It does not record the
    * change, unlike mkdir(), since that is for whatever does it
    */
   bool makeFolder(const QString &path);

   /**
    * @brief Remove a folder which has nothing in it but Paperman's record of
    *        its layout, taking it out of the tree
    * @param path  Full path of the folder
    * @return true if it was removed
    */
   bool removeFolder(const QString &path);

   /**
    * @brief Invalidate cached directory contents so they are re-scanned
    * @param parent  Model index of directory to refresh
    */
   void refresh(const QModelIndex &parent);

   QModelIndex index(const QString & path, int column = 0) const;
   int rowCount(const QModelIndex &parent) const override;
   int columnCount(const QModelIndex &parent) const override;
   QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const
      override;
   QModelIndex parent(const QModelIndex &index) const override;
   QModelIndex index(int row, int column, const QModelIndex &parent)
      const override;
   QVariant headerData(int section, Qt::Orientation orientation, int role)
      const override;
   Qt::ItemFlags flags(const QModelIndex &index) const override;

   /** returns the string for the given role for the 'recent' node */
   QString getRecent(int role) const;

   /** finds the index which corresponds to the 'root' for this index. This
       root index is in our _items list, and has a null parent

       \param index  index whose root is to be found
       \returns the index of the root, or QModelIndex() if not found */
   QModelIndex findRoot(const QModelIndex &index) const;

   // Diritem * findItem(QModelIndex index) const;

   /** move a directory from to inside the given destination directory */
   struct err_info *moveDir (QString src, QString dst);

   Qt::DropActions supportedDropActions () const override;

   /** finds the given index in our list of indices, if present, and returns the sequence
      number of it

      \returns  sequence number if found, else -1 */
   int findIndex (const QModelIndex &index) const;

   /** checks if the index given is one of our special root indices

     These are the top level repositories which appear in the dir tree.

      \returns true if this index is a root index */
   int isRoot (const QModelIndex &index) const;

   /** given a directory path within an item, this finds the model index for that
      path

      \param item   item to check within
      \param path   path to find (relative to the item's root path)

      \returns  the model index if found, or empty index if not */
   QModelIndex findPath (int i, Diritem *item, QString path) const;

   QString filePath (const QModelIndex &index) const;

   /** Return the filename (leaf name) of the given index */
   QString fileName (const QModelIndex &index) const;

   /** displays the filename of this index and all its parents up to the root */
   void traceIndex (const QModelIndex &index) const;

   QStringList mimeTypes() const override;

   bool hasChildren(const QModelIndex &parent) const override;

   /** True if @p parent has not been listed yet.  This also keeps a
    *  proxy model from counting its rows, so that a folder is only
    *  listed when it is opened and not each time its row is laid out */
   bool canFetchMore(const QModelIndex &parent) const override;

   /** List @p parent, as it is being opened */
   void fetchMore(const QModelIndex &parent) override;

   /** add a new index to the recent list

      \param index    index to add */
   void addToRecent (QModelIndex &index);

   /** check that a dirname does not overlap any existing top-level dirnames.
     This means that it must not contain or be contained by any of them

     \param dirname  Dir to check
     \param user_dirname   Dir name as supplied by user (not canonical)
     \returns NULL if ok, else error */
   err_info *checkOverlap (QString &dirname, QString &user_dirname);

   /**
    * @brief Ensure that a cache is available
    * @param root_ind  Indirect of the top-level item the cache is for
    * @param op        Operation to update
    * @return cache pointer
    *
    * This reads a cache file in, if not already done. If there is no cache, one
    * is created and a cache file is written.
    */
   TreeItem *ensureCache(const QModelIndex& root_ind, Operation *op);

   /**
    * @brief  Find folders in the current repo which match a text string
    * @param  text    Text to match
    * @param  dirPath Full path of the directory to search
    * @param  root    Index of a top-level repository to search
    * @param  missing Suggestions for directories to create
    * @param  op      Operation to update
    * @return list of matching paths
    *
    * This looks for 4-digit years and 3-character months to try to guess
    * which folders to put at the top of the list
    */
   QStringList findFolders(const QString& text, const QString& dirPath,
                           const QModelIndex& root, QStringList& missing,
                           Operation *op);

   /**
    * @brief Fetch the folders of a repository on a server, so that
    * findFolders() can find them; see Diritem::fetchFolders()
    * @param  root    Index of a top-level repository
    * @param  context What the reply is tied to
    * @param  done    Called with an empty string, or why it failed
    * @return false if the repository is not on a server
    */
   bool fetchFolders(const QModelIndex& root, QObject *context,
                     std::function<void(const QString &error)> done);

   /**
    * @brief Find files matching a substring
    * @param text     Text to search for
    * @param dirPath  Full path to search, without trailing /
    * @param root     Index of the repository
    * @param op       Operation to updates
    * @return List of matches, as paths relative to dirPath
    *
    * The names come from the cache, which is brought up to date first
    */
   QStringList findFiles(const QString& text, const QString& dirPath,
                         const QModelIndex& root, Operation *op);

   //! Refresh the cache for a given repository
   void refreshCache(const QModelIndex& root_ind, Operation *op);

   /**
    * @brief Refresh a part of the cache
    * @param parent  Parent index to refresh
    * @param op      Operation to report to user
    *
    * All children of ind are regenerated but ind itself remains the same
    */
   void refreshCacheFrom(const QModelIndex& parent, Operation *op);

   /**
    * @brief Add a single file to the cache
    * @param parent    Parent index of the directory containing the file
    * @param filename  Leaf filename to add
    */
   void addFileToCache(const QModelIndex &parent, const QString &filename);

private:
   /** counts the number of files in 'path', adds it to count and returns it.
       Stops if count > max

      \param path    path to check
      \param count   initial file count
      \param max     maximum count (to stop at)
      \return number of files found */
   int count_files (QString path, int count, int max);

   /**
    * @brief Add folder-name matches to a list
    * @param matches  List to update
    * @param baseLen  String length of the base directory path
    * @param dirPath  Full directory patch to search
    * @param parent   Cache node for dirPath
    * @param match    Search string to use
    *
    * Any matches found are added to matches - this function is recursive
    */
   void addMatches(QStringList& matches, const uint baseLen,
                   const QString &dirPath, const TreeItem *parent,
                   const QString &match);

   /**
    * @brief Add filename matches to a list
    * @param matches  List to update
    * @param baseLen  String length of the base directory path
    * @param dirPath  Full directory patch to search
    * @param parent   Cache node for dirPath
    * @param match    Search string to use
    *
    * Any matches found are added to matches as paths relative to dirPath
    * This function is recursive
    */
   void addFileMatches(QStringList& matches, uint baseLen,
                       const QString &dirPath, const TreeItem *parent,
                       const QString& text);

   /**
    * @brief Find the a directory path in a tree
    * @param parent  Root of tree
    * @param path   Path to search for
    * @return Node representing the path
    *
    * Given a path like "a/b/c" and a tree, this finds the assocated node for
    * the path. In this case it would expect a child "a" of parent, then a
    * grandchild "b", then a great grandchild "c", returning that node
    */
   const TreeItem *findDir(const TreeItem *parent, QString path);

   // Drop the cache for a repository
   void dropCache(const QModelIndex& root_ind);

   // Build a new cache
   void buildCache(const QModelIndex& root_ind, Operation *op);

   // Diritem *lookupItem(QModelIndex ind, QModelIndex& item_ind) const;

   /**
    * @brief Find an item
    * @param ind
    * @return
    */
   Diritem * findItem(QModelIndex ind) const;

   /**
    * @brief Scan a directory and populate a DirNode's children
    * @param node  Node to populate
    */
   void populateNode(DirNode *node) const;

   /**
    * @brief Get the DirNode from a QModelIndex
    * @param index  Model index
    * @return DirNode pointer, or _invisibleRoot if invalid index
    */
   DirNode *nodeFromIndex(const QModelIndex &index) const;

   //! the repository on this computer which a path is in, nullptr if none
   Diritem *localItem(const QString &path) const;

   /** the node for a folder in a repository on this computer, or nullptr if
       the tree has not listed the one it is in, which this does not do */
   DirNode *listedNode(const QString &path) const;

   /**
    * @brief Get a model index for a DirNode
    * @param node  DirNode (must be in this model's tree)
    * @return Model index, or QModelIndex() for _invisibleRoot
    */
   QModelIndex indexForNode(DirNode *node) const;

private slots:
   /** Called by RemoteBackend when an async browseDirectory finishes. */
   void onBrowseAsyncReady(quint64 token,
                           const DirectoryListing &listing);

public:
   /** put something done to a folder in the record of activity of its
       repository. Nothing is recorded for a folder on a server, which
       keeps no record yet, or one outside every repository

      \param action  what was done
      \param path    the folder's full path, as it now is
      \param from    its full path before, if it was renamed or moved */
   void recordFolder (Activity::e_action action, const QString &path,
                      const QString &from = QString ());

signals:
   void droppedOnFolder (const QMimeData *data, QString &path);

   /** emitted when something has been added to a repository's record of
       activity

      \param root  the top of the repository */
   void activityRecorded (const QString &root);

   /** Emitted when a backend call fails while expanding a folder.
    *  @c path is the absolute path of the folder we tried to expand;
    *  @c error is the backend's diagnostic. */
   void backendError(const QString &path, const QString &error);

private:
   /** Put each of a server's repositories in the tree, with a backend
    *  of its own sharing the server's id, features and token */
   /** Delete the children of @p node, and everything below them,
    *  forgetting any listing of them still on its way */
   void deleteChildren(DirNode *node) const;

   void addRemoteRepos(const QUrl &baseUrl, const class RemoteBackend &probe,
                       const QString &token,
                       const QList<RepositoryInfo> &repos);

   QList<Diritem *> _item;   //!< a list of items to display
   QModelIndexList _recent;   //!< list of recent directories
   DirNode *_invisibleRoot;   //!< invisible root of the directory tree
   //! In-flight async browses; mutable as a lookup may re-scan a node
   mutable QHash<quint64, DirNode *> _pendingBrowses;
   class BackendStats *_stats = nullptr;  //!< Lazily created on first remote add
   };


class Dirproxy : public QSortFilterProxyModel
{
public:
   Dirproxy(QObject *parent = nullptr);
   ~Dirproxy();
   void setActive(bool active);

protected:
   virtual bool filterAcceptsRow(int source_row,
                                 const QModelIndex &source_parent) const;

   // true if the proxy is filtering, false if it is just a pass-through
   bool _active;
};

void dirmodel_tests (void);

