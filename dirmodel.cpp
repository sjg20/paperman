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

#include <algorithm>

#include <QCoreApplication>
#include <QDate>
#include <QDebug>
#include <QDir>
#include <QPointer>
#include <QEventLoop>
#include <QFile>
#include <QMessageBox>
#include <QStandardPaths>

#include "dirmodel.h"
#include "backend.h"
#include "backendstats.h"
#include "blockwatch.h"
#include "clientconf.h"
#include "desklayout.h"
#include "localbackend.h"
#include "remotebackend.h"
#include "qmimedata.h"
#include "qurl.h"

#include "err.h"

#include "mainwindow.h"
#include "maxview.h"
#include "utils.h"
#include <memory>

//#define TRACE_INDEX


Diritem::Diritem ()
   {
   _recent = false;
   _dir_cache = 0;
   _node = nullptr;
   }


Diritem::~Diritem ()
   {
   }


void Diritem::setBackend(Backend *backend)
   {
   _backend.reset(backend);
   }

#if 0 //p
void Diritem::setRecent(QModelIndex index)
{
   _recent = true;
   _index = index;
   _dir = "/_recent";
}
#endif

bool Diritem::setDir(QString &dir)
   {
   QDir qd (dir);

   // Try to get the canonical path, but if not, use the one supplied
   _dir = qd.canonicalPath ();
   if (_dir.isEmpty()) {
      /* canonicalPath returns empty for paths that don't resolve on
       * disk.  That's expected for synthetic IDs (e.g. the
       * "http://host/repo" form used by addRemoteRepository) and for
       * QSettings-remembered repos whose mount went away; callers
       * use the bool return to decide whether to warn. */
      if (dir.endsWith ("/"))
         dir.chop (1);
      _dir = dir;
      return false;
      }

   return true;
   }


QString Diritem::dirCacheFilename() const
{
   QString user = utilUserName();

   if (!user.isEmpty())
      user.prepend(".");

   return _dir + "/.papertree" + user;
}

bool Diritem::readCache()
{
   _dir_cache = utilReadTree(dirCacheFilename(), "root");

   return _dir_cache != nullptr;
}

void Diritem::dropCache()
{
   if (_dir_cache) {
      TreeItem::freeTree(_dir_cache);
      _dir_cache = nullptr;
   }
}

TreeItem *Diritem::buildCache(Operation *op)
{
   _dir_cache = utilScanDir(_dir, op);
   if (!_dir_cache) {
      qInfo() << "Failed to scan directory";
      return nullptr;
   }

   if (!utilWriteTree(dirCacheFilename(), _dir_cache)) {
      qInfo() << "Failed to write cache";
      return nullptr;
   }

   return _dir_cache;
}

TreeItem *Diritem::ensureCache(Operation *op)
{
   // a server's folders come from the server, by fetchFolders()
   if (_dir_cache || dynamic_cast<RemoteBackend *>(backend()))
      return _dir_cache;
   if (readCache())
      return _dir_cache;

   return buildCache(op);
}

bool Diritem::readYearFolders(const QStringList &paths, Operation *op)
{
   const int YEAR_READ_MS = 60 * 1000;
   bool changed = false;

   if (!_dir_cache || dynamic_cast<RemoteBackend *>(backend()))
      return false;

   foreach (const QString &rel, paths) {
      QElapsedTimer &read = _year_read[rel];

      if (read.isValid() && read.elapsed() < YEAR_READ_MS)
         continue;
      read.start();

      const QString path = _dir + "/" + rel;
      const TreeItem *item = _dir_cache->findItem(rel);

      if (item && QFileInfo::exists(path)
          && !item->sameDirs(utilListDirs(path))
          && refreshCache(path, op))
         changed = true;
   }

   return changed;
}

void Diritem::syncCache(const QString &dirPath)
{
   // with the repository out of reach, everything in it seems to have gone
   if (!_dir_cache || dynamic_cast<RemoteBackend *>(backend())
       || !QFileInfo::exists(_dir))
      return;

   QString path = dirPath;
   TreeItem *item = _dir_cache->findItemW(dirPath.mid(_dir.size() + 1));

   // a new folder is not there yet, and turns up in the one it is in
   if (!item) {
      path = _dir;
      item = _dir_cache;
   }

   // it is right for this session even if it cannot be kept for the next
   if (utilSyncTree(path, item)
       && !utilWriteTree(dirCacheFilename(), _dir_cache))
      qInfo() << "Failed to write cache";
}

bool Diritem::fetchFolders(QObject *context,
                           std::function<void(const QString &error)> done)
{
   RemoteBackend *remote = dynamic_cast<RemoteBackend *>(backend());

   if (!remote)
      return false;

   remote->listFolders(QFileInfo(_dir).fileName(), context,
                       [this, done](const QString &error,
                                    const QStringList &folders) {
      if (!error.isEmpty()) {
         done(error);
         return;
      }

      // a tree of the folders, as a scan of them would give
      TreeItem *root = new TreeItem({_dir});

      for (const QString &folder : folders) {
         TreeItem *parent = root;

         for (const QString &name : folder.split('/', Qt::SkipEmptyParts)) {
            TreeItem *child = parent->child(name);

            if (!child) {
               child = new TreeItem({name}, parent);
               child->setDir(true);
               parent->appendChild(child);
            }
            parent = child;
         }
      }
      dropCache();
      _dir_cache = root;
      done(QString());
   });
   return true;
}

bool Diritem::refreshCache(const QString dirPath, Operation *op)
{
   // a server's tree of folders is fetched afresh when it is wanted
   if (dynamic_cast<RemoteBackend *>(backend()))
      return true;
   if (!_dir_cache && !readCache()) {
      if (!buildCache(op))
         return false;

      // No need to refresh as we just build it
      return true;
   }

    TreeItem *top;

    QString rel = dirPath.mid(_dir.size() + 1);

    Q_ASSERT(_dir_cache);
    top = _dir_cache->findItemW(rel);

    if (!top) {
        // Directory is not in the cache, e.g. it was created outside the
        // app since the cache was last built. Rebuild from scratch.
        dropCache();
        if (!buildCache(op))
            return false;
        return true;
    }

    TreeItem *updated = utilScanDir(dirPath, op);

    top->freeChildren();
    top->adopt(updated);
    top->setMtime(updated->mtime());
    delete updated;

    if (!utilWriteTree(dirCacheFilename(), _dir_cache)) {
        qInfo() << "Failed to write cache";
        return false;
    }
    return true;
}

bool Diritem::addFileToCache(const QString &dirPath,
                             const QString &filename)
{
   // a server's tree of folders is fetched afresh when it is wanted
   if (dynamic_cast<RemoteBackend *>(backend()))
      return true;
   if (!_dir_cache && !readCache())
      return false;

   QString rel = dirPath.mid(_dir.size() + 1);

   Q_ASSERT(_dir_cache);
   TreeItem *top = _dir_cache->findItemW(rel);
   if (!top)
      return false;

   QVector<QVariant> columnData = {filename};
   TreeItem *child = new TreeItem(columnData, top);

   top->appendChild(child);
   if (!utilWriteTree(dirCacheFilename(), _dir_cache)) {
      qInfo() << "Failed to write cache";
      return false;
   }

   return true;
}

void Diritem::noteFolder(const QString &path, bool there)
{
   if (!_dir_cache || dynamic_cast<RemoteBackend *>(backend()))
      return;

   const QFileInfo fi(path);
   const QString name = fi.fileName();
   TreeItem *above = fi.path() == _dir ? _dir_cache
         : _dir_cache->findItemW(fi.path().mid(_dir.size() + 1));

   if (!above || (above->child(name) != nullptr) == there)
      return;
   if (there) {
      TreeItem *child = new TreeItem({name}, above);

      child->setDir(true);
      above->appendChild(child);
   } else {
      foreach (TreeItem *child, above->takeChildren()) {
         if (child->dirName() == name)
            delete child;
         else
            above->appendChild(child);
      }
   }
   if (!utilWriteTree(dirCacheFilename(), _dir_cache))
      qInfo() << "Failed to write cache";
}

Dirmodel::Dirmodel (QObject * parent)
      : QAbstractItemModel (parent)
   {
   _invisibleRoot = new DirNode;
   _invisibleRoot->populated = true;  // children managed by addDir()
   }


DirNode *Dirmodel::nodeFromIndex(const QModelIndex &index) const
{
   if (!index.isValid())
      return _invisibleRoot;
   return static_cast<DirNode *>(index.internalPointer());
}


QModelIndex Dirmodel::indexForNode(DirNode *node) const
{
   if (!node || node == _invisibleRoot)
      return QModelIndex();
   return createIndex(node->row, 0, node);
}


void Dirmodel::populateNode(DirNode *node) const
{
   if (node->populated || node->loading)
      return;

   /* Subdirectories come from the Backend.  Each Diritem owns a
    * Backend (set in addDir); top-level DirNodes carry a non-owning
    * pointer to it and we propagate that to every child as we
    * populate, so deeper nodes don't need a walk-up. */
   if (!node->backend) {
      node->populated = true;
      return;
   }

   /* The path passed to browseFolders is relative to the repo
    * root.  Walk up to the root to compute it; the root is the
    * DirNode whose parent is the invisible root. */
   DirNode *root = node;
   while (root->parent && root->parent != _invisibleRoot)
      root = root->parent;
   QString relPath = (node == root)
                         ? QString()
                         : node->fullPath.mid(root->fullPath.length() + 1);

   /* RemoteBackend goes via the async path: insert a "Loading…"
    * placeholder child so the disclosure arrow stays visible, and
    * kick off the request.  onBrowseAsyncReady() will swap the
    * placeholder for real children when the server responds. */
   /* Backend is not a QObject, so we can't use qobject_cast; the
    * Backend hierarchy has RTTI thanks to its virtual functions. */
   auto *remote = dynamic_cast<RemoteBackend *>(node->backend);
   if (remote) {
      Dirmodel *self = const_cast<Dirmodel *>(this);

      /* We're inside the view's rowCount() call, so just append the
       * placeholder directly — the count we return below includes
       * it.  beginInsertRows/endInsertRows is reserved for the
       * later async swap. */
      DirNode *placeholder = new DirNode;
      placeholder->name      = QStringLiteral("Loading…");
      placeholder->parent    = node;
      placeholder->populated = true;
      placeholder->row       = 0;
      node->children.append(placeholder);

      node->loading = true;
      quint64 token = remote->browseDirectoryAsync(root->repoName, relPath);
      self->_pendingBrowses.insert(token, node);
      return;
   }

   /* Sync path for LocalBackend: populate directly so the rowCount
    * probe that triggered us sees the right answer.  The view does
    * not need begin/endInsertRows because it is currently asking
    * for the row count.  The view asks about every folder it lays out,
    * so this must not look at the stacks in them. */
   DirectoryListing listing =
       node->backend->browseFolders(root->repoName, relPath);

   /* Mark populated unconditionally so a failed call doesn't get
    * re-issued by every rowCount() probe.  refresh() clears both
    * populated and loadFailed, so users can retry by triggering a
    * refresh on the failed branch. */
   node->populated = true;

   if (!listing.ok) {
      node->loadFailed = true;
      node->loadError  = listing.error.isEmpty()
                             ? QStringLiteral("backend error")
                             : listing.error;
      emit const_cast<Dirmodel *>(this)->backendError(node->fullPath,
                                                      node->loadError);
      return;
   }

   node->loadFailed = false;
   node->loadError.clear();

   for (const DirectoryEntry &entry : listing.entries) {
      if (!entry.isDir)
         continue;
      DirNode *child = new DirNode;
      child->name      = entry.name;
      child->fullPath  = root->fullPath + "/" + entry.path;
      child->parent    = node;
      /* one which the backend says has no folders in it is listed
         already, so shows no arrow to open it */
      child->populated = entry.subfolders == 0;
      child->row       = node->children.size();
      child->backend   = node->backend;
      child->repoName  = root->repoName;
      node->children.append(child);
   }
}


void Dirmodel::deleteChildren(DirNode *node) const
{
   /* a listing still on its way for any of them would otherwise come
      back to a node which is gone */
   std::function<void (DirNode *)> forget = [&](DirNode *n) {
      for (auto it = _pendingBrowses.begin(); it != _pendingBrowses.end();) {
         if (it.value() == n)
            it = _pendingBrowses.erase(it);
         else
            ++it;
      }
      for (DirNode *child : n->children)
         forget(child);
   };
   for (DirNode *child : node->children)
      forget(child);

   qDeleteAll(node->children);
   node->children.clear();
}


void Dirmodel::onBrowseAsyncReady(quint64 token,
                                  const DirectoryListing &listing)
{
   auto it = _pendingBrowses.find(token);
   if (it == _pendingBrowses.end())
      return;  // stale (refresh raced, or model was reset)
   DirNode *node = it.value();
   _pendingBrowses.erase(it);

   if (!node->loading)
      return;  // refresh cancelled us
   node->loading = false;

   QModelIndex idx = indexForNode(node);

   /* Remove the "Loading…" placeholder we inserted in populateNode. */
   if (!node->children.isEmpty()) {
      beginRemoveRows(idx, 0, node->children.size() - 1);
      deleteChildren(node);
      endRemoveRows();
   }

   node->populated = true;

   if (!listing.ok) {
      node->loadFailed = true;
      node->loadError  = listing.error.isEmpty()
                             ? QStringLiteral("backend error")
                             : listing.error;
      emit backendError(node->fullPath, node->loadError);
      return;
   }

   node->loadFailed = false;
   node->loadError.clear();

   /* Find the repo root for this branch so child fullPaths carry
    * the same root prefix populateNode would have built. */
   DirNode *root = node;
   while (root->parent && root->parent != _invisibleRoot)
      root = root->parent;

   int realCount = 0;
   for (const DirectoryEntry &e : listing.entries)
      if (e.isDir)
         realCount++;
   if (realCount == 0)
      return;

   beginInsertRows(idx, 0, realCount - 1);
   for (const DirectoryEntry &entry : listing.entries) {
      if (!entry.isDir)
         continue;
      DirNode *child = new DirNode;
      child->name      = entry.name;
      child->fullPath  = root->fullPath + "/" + entry.path;
      child->parent    = node;
      /* one which the backend says has no folders in it is listed
         already, so shows no arrow to open it */
      child->populated = entry.subfolders == 0;
      child->row       = node->children.size();
      child->backend   = node->backend;
      child->repoName  = root->repoName;
      node->children.append(child);
   }
   endInsertRows();
}


Dirmodel::~Dirmodel ()
   {
   while (!_item.empty ())
      delete _item.takeFirst ();
   delete _invisibleRoot;
   }

//     inline bool indexValid(const QModelIndex &index) const {
//          return (index.row() >= 0) && (index.column() >= 0) && (index.model() == q_func());
//     }


err_info *Dirmodel::checkOverlap (QString &dirname, QString &user_dirname)
   {
   foreach (const Diritem *item, _item)
      {
      const QString dir = item->dir ();

      if (dir.startsWith (dirname) ||
          dirname.startsWith (dir))
         return err_make (ERRFN, ERR_directories_and_overlap3,
                          qPrintable (dir), qPrintable(dirname),
                          qPrintable (user_dirname));
      }
   return NULL;
   }


void Dirmodel::addToRecent (QModelIndex &index __attribute__((unused)))
{
#if 0 //p
   if (!_recent.contains(index))
      {
      QModelIndex parent = _item[0]->index ();

      beginInsertRows(parent, _recent.size(), _recent.size());
      _recent.append(index);
      endInsertRows();
      }
#endif
}


int Dirmodel::count_files (QString path, int count, int max)
   {
   QDir dir (path);

   dir.setFilter((QDir::Filters)(QDir::Dirs | QDir::Files | QDir::NoSymLinks));

   const QFileInfoList list = dir.entryInfoList();
   if (!list.size ())
      return count;

   for (int i = 0; count < max && i < list.size (); i++)
      {
      QFileInfo fi = list.at (i);

      /* leave out what is hidden, such as the trash; only Unix hides a
         name which starts with a dot itself */
      if (fi.fileName ().startsWith ('.'))
         continue;
      if (fi.isDir ())
         count += count_files (path + "/" + fi.fileName (), count, max);
      else
         count++;
      }
   return count;
   }


QString Dirmodel::countFiles(const QModelIndex &parent, int max)
   {
   int count = count_files (filePath (parent), 0, max);

   if (count == 0)
      return "no files";
   else if (count == 1)
      return "1 file";
   else if (count >= max)
      return QString ("more than %1 files").arg (count);
   return QString ("%1 files").arg (count);
   }


bool Dirmodel::rmdir(const QModelIndex &index)
{
   QString path = filePath(index);
   if (path.isEmpty())
      return false;

   QDir dir;
   return dir.rmdir(path);
}


Diritem *Dirmodel::localItem(const QString &path) const
{
   const QString root = rootForPath(path);

   for (Diritem *item : _item)
      if (!root.isEmpty() && item->dir() == root
          && !dynamic_cast<RemoteBackend *>(item->backend()))
         return item;
   return nullptr;
}


DirNode *Dirmodel::listedNode(const QString &path) const
{
   const Diritem *item = localItem(path);
   DirNode *node = item ? item->node() : nullptr;

   if (!node)
      return nullptr;
   foreach (const QString &name, path.mid(item->dir().size())
                                    .split('/', Qt::SkipEmptyParts)) {
      DirNode *found = nullptr;

      for (DirNode *child : node->children)
         if (child->name == name)
            found = child;
      if (!found)
         return nullptr;
      node = found;
   }
   return node;
}


bool Dirmodel::makeFolder(const QString &path)
{
   const QFileInfo fi(path);
   Diritem *item = localItem(path);

   if (!item || !QFileInfo(fi.path()).isDir() || !QDir().mkdir(path))
      return false;
   utilSetDirGroup(path);
   item->noteFolder(path, true);

   // one which has not been listed finds it when it is
   DirNode *node = listedNode(fi.path());

   if (!node || !node->populated || listedNode(path))
      return true;

   // the folders are in order of name, as populateNode() has them
   int row = 0;

   while (row < node->children.size()
          && node->children[row]->name < fi.fileName())
      row++;

   DirNode *child = new DirNode;

   child->name = fi.fileName();
   child->fullPath = path;
   child->parent = node;
   child->populated = true;      // there is nothing in it
   child->backend = node->backend;
   child->repoName = node->repoName;
   beginInsertRows(indexForNode(node), row, row);
   node->children.insert(row, child);
   for (int i = row; i < node->children.size(); i++)
      node->children[i]->row = i;
   node->loadFailed = false;
   endInsertRows();
   return true;
}


bool Dirmodel::removeFolder(const QString &path)
{
   QDir dir(path);
   Diritem *item = localItem(path);
   const QStringList left = dir.entryList(QDir::AllEntries | QDir::Hidden
                                          | QDir::System
                                          | QDir::NoDotAndDotDot);

   if (!item || !dir.exists() || item->dir() == path)
      return false;
   for (const QString &name : left)
      if (name != DeskLayout::fileName())
         return false;
   if (!left.isEmpty() && !dir.remove(DeskLayout::fileName()))
      return false;
   if (!QDir().rmdir(path))
      return false;
   item->noteFolder(path, false);

   DirNode *node = listedNode(path);

   if (!node)
      return true;

   DirNode *above = node->parent;

   beginRemoveRows(indexForNode(above), node->row, node->row);
   above->children.remove(node->row);
   for (int i = node->row; i < above->children.size(); i++)
      above->children[i]->row = i;
   deleteChildren(node);
   delete node;
   endRemoveRows();
   return true;
}


void Dirmodel::refresh(const QModelIndex &parent)
{
   DirNode *node = nodeFromIndex(parent);
   if (!node)
      return;
   /* A previously-failed populate leaves populated=true with
    * loadFailed=true, so don't gate the refresh on populated alone.
    * A node mid-async (loading=true with a placeholder child) also
    * counts as worth resetting. */
   if (!node->populated && !node->loadFailed && !node->loading)
      return;

   // beginRemoveRows/endRemoveRows alone is not enough: proxy models
   // (QSortFilterProxyModel) cache the post-remove state and won't
   // re-query the source when we lazily re-populate via rowCount(). Use
   // beginResetModel/endResetModel so the proxy invalidates and the view
   // re-asks for the up-to-date row list.
   beginResetModel();
   deleteChildren(node);
   node->populated  = false;
   node->loadFailed = false;
   node->loading    = false;
   node->loadError.clear();
   endResetModel();
}


/** Simon took this from QT as is doesn't work for some reason, and fixed it. Quite unable
to figure out what is wrong - seems to just always return an invalid index */

QModelIndex Dirmodel::mkdir(const QModelIndex &par, const QString &name,
                            Operation *op)
{
    Diritem *item = findItem(par);

    QString path = filePath(par);

    QDir newDir(name);
    QDir dir(path);
    if (newDir.isRelative())
        newDir = QDir(path + QLatin1Char('/') + name);
    QString childName = newDir.dirName(); // Get the singular name of the directory
    newDir.cdUp();

    if (newDir.absolutePath() != dir.absolutePath() || !dir.mkdir(name))
        return QModelIndex(); // nothing happened

    utilSetDirGroup(dir.filePath(name));
    recordFolder(Activity::A_folder_new, dir.filePath(name));
    item->refreshCache(path, op);

    // Invalidate this node's children so they get re-scanned
    DirNode *parentNode = nodeFromIndex(par);
    if (parentNode && parentNode->populated) {
       beginResetModel();
       deleteChildren(parentNode);
       parentNode->populated = false;
       endResetModel();
    }

    QModelIndex i = index (path + QLatin1Char('/') + childName);

    return i;
}


void Dirmodel::folderMade(const QString &path)
{
   for (Diritem *item : _item) {
      const QString top = item->dir();

      if (!path.startsWith(top + "/"))
         continue;

      /* those above it may be new too, or not listed yet, so find the
         first which the tree has */
      QString dir = path;
      QModelIndex ind;

      while (!ind.isValid() && dir.size() > top.size()) {
         dir.truncate(dir.lastIndexOf('/'));
         ind = index(dir);
      }
      if (ind.isValid())
         refresh(ind);
      return;
   }
}


bool Dirmodel::mkdirLater(const QString &path, QObject *context,
                          std::function<void(const QString &error)> done)
{
   for (Diritem *item : _item) {
      QString dir = item->dir();
      RemoteBackend *remote = dynamic_cast<RemoteBackend *>(item->backend());

      if (!path.startsWith(dir + "/"))
         continue;
      if (!remote)
         return false;

      QPointer<Dirmodel> self(this);

      remote->makeFolder(QFileInfo(dir).fileName(),
                         path.mid(dir.size() + 1), context,
                         [self, path, done](const QString &error) {
         if (self && error.isEmpty())
            self->folderMade(path);
         done(error);
      });
      return true;
   }
   return false;
}


void Dirmodel::recordFolder (Activity::e_action action, const QString &path,
                             const QString &from)
{
   /* The same folder can be reached by more than one path, through a
      link, so paths are compared as they really are. A folder which has
      just been moved is no longer at the path it had, so it is the folder
      above it which is looked up */
   auto real = [] (const QString &pathname) {
      QFileInfo fi (QDir::cleanPath (pathname));
      QString above = QFileInfo (fi.path ()).canonicalFilePath ();

      return above.isEmpty () ? fi.filePath ()
                              : above + "/" + fi.fileName ();
   };

   /* the repository is the one whose top the folder is under. For a move
      it is the one the folder came from: a folder moved to another
      repository is recorded where it left */
   QString where = real (from.isEmpty () ? path : from);

   for (const QString &root : localRoots ()) {
      QString top = QFileInfo (root).canonicalFilePath ();

      if (top.isEmpty () || !where.startsWith (top + "/"))
         continue;

      QDir dir (top);
      Activity act;

      act.action = action;
      act.path = dir.relativeFilePath (real (path));
      if (!from.isEmpty ())
         act.from = dir.relativeFilePath (where);

      // said with the top as the repository is known, for those listening
      if (!ActivityLog (top).add (act))
         emit activityRecorded (QDir::cleanPath (root));
      return;
   }
}


err_info *Dirmodel::moveDir (QString src, QString dst)
{
   QString leaf;
   int pos;

   pos = src.lastIndexOf('/');
   if (pos == (int)src.length () - 1)
      // remove trailing /
      src.truncate (src.length () - 1);
   pos = src.lastIndexOf ('/');

   if (dst.right (1) != "/")
      dst.append ("/");

   leaf = src.mid (pos + 1);
   if (!leaf.length ())
      return err_make (ERRFN, ERR_directory_not_found1, src.toLatin1 ().constData());

   dst += leaf;

   QDir dir;

   if (!dir.rename (src, dst))
      return err_make (ERRFN, ERR_could_not_rename_dir1, dst.toLatin1 ().constData());
   recordFolder (Activity::A_folder_move, dst, src);
   return NULL;
}


bool Dirmodel::dropMimeData(const QMimeData *data, Qt::DropAction,
                             int /* row */, int /* column */, const QModelIndex &parent)
{
    bool success = true;
    QString to = filePath(parent) + QDir::separator();
    QModelIndex _parent = parent;
    err_info *err;

    QList<QUrl> urls = data->urls();
    QList<QUrl>::const_iterator it = urls.constBegin();

    if (urls.size ()) {
      bool ok;

      ok = QMessageBox::question(
         0,
         tr("Confirmation -- Paperman"),
         tr("Do you want to move %n directory(s)?", "", urls.size ()),
         QMessageBox::Ok, QMessageBox::Cancel) == QMessageBox::Ok;
      if (!ok)
         return false;

      for (; it != urls.constEnd(); ++it) {
         QString path = (*it).toLocalFile();
         err = moveDir (path, to);
         Mainwidget::singleton()->complain(err);
         if (!err) {
               _parent = index(to);
         } else {
               success = false;
         }
      }
    } else {
      QString path = filePath (parent);

      emit droppedOnFolder (data, path);
    }

    if (success)
       _parent = index(to);
    return success;
}


Qt::DropActions Dirmodel::supportedDropActions () const
   {
   return Qt::MoveAction | Qt::CopyAction;
   }


bool Dirmodel::addDir(QString& dir, bool ignore_error)
   {
   Diritem *item = new Diritem ();

   bool ok = item->setDir(dir);
   if (ok || ignore_error)
      {
      /* Each Diritem owns a LocalBackend bound to its single root
       * path; the repo name (the directory's basename) is the key
       * we use when calling browseDirectory.  A future addRemoteDir()
       * would hand the item a RemoteBackend instead. */
      item->setBackend(new LocalBackend(QStringList{item->dir()}));

      DirNode *node = new DirNode;
      node->name = QDir(item->dir()).dirName();
      node->fullPath = item->dir();
      node->parent = _invisibleRoot;
      node->row = _invisibleRoot->children.size();
      node->populated = false;
      node->backend = item->backend();
      node->repoName = node->name;

      item->setNode(node);

      beginInsertRows(QModelIndex (), _item.size(), _item.size());
      _invisibleRoot->children.append(node);
      _item.append (item);
      endInsertRows();
      }
   else
      delete item;
   return ok;
   }


/* Load a token previously saved by paperman-client (or any other
 * tool) so opening the GUI against a known server doesn't require
 * re-entering credentials.  Empty if no token is cached. */
/* Mirror of paperman-client's saveToken: write the bearer token
 * for `serverId` so subsequent paperman runs (and CLI invocations)
 * pick it up without re-prompting.  0600 perms so the token file
 * isn't world-readable. */
static bool saveCachedToken(const QString &serverId, const QString &token)
{
   if (serverId.isEmpty())
      return false;
   QString d = QStandardPaths::writableLocation(
                   QStandardPaths::GenericConfigLocation)
               + "/paperman";
   QDir().mkpath(d);
   QString path = d + "/" + serverId + ".token";
   QFile f(path);
   if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
      return false;
   f.write(token.toUtf8());
   f.write("\n");
   f.close();
   QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
   return true;
}


static QString loadCachedToken(const QString &serverId)
{
   if (serverId.isEmpty())
      return QString();
   QString path = QStandardPaths::writableLocation(
                      QStandardPaths::GenericConfigLocation)
                  + "/paperman/" + serverId + ".token";
   QFile f(path);
   if (!f.open(QIODevice::ReadOnly))
      return QString();
   return QString::fromUtf8(f.readAll()).trimmed();
}


bool Dirmodel::serverUsable(const RemoteBackend &probe, const QUrl &baseUrl,
                            QString *errorOut)
{
   /* A server from before 1.4.0 has no /v1 routes, which the desktop
      uses for everything but listing; one with a newer major version of
      the API may expect something else of a client */
   if (probe.lacksV1Api()) {
      if (errorOut)
         *errorOut = tr("the server at %1 is too old for this version of "
                        "Paperman, which needs paperman-server 1.4.0 or "
                        "later").arg(baseUrl.toString());
      return false;
   }
   if (probe.apiVersion().section('.', 0, 0).toInt()
       > RemoteBackend::kApiVersion) {
      if (errorOut)
         *errorOut = tr("the server at %1 is newer than this version of "
                        "Paperman can use (it speaks version %2 of the "
                        "protocol); please update Paperman")
                        .arg(baseUrl.toString(), probe.apiVersion());
      return false;
   }
   return true;
}


/* Wait for an asynchronous request to the server to finish, for a
   caller which cannot carry on until it has */
static QString waitFor(const QString &what,
                       const std::function<void (Dirmodel::Finished)> &start)
{
   QString error;
   bool finished = false;
   QEventLoop loop;

   start([&](const QString &err) {
      error = err;
      finished = true;
      loop.quit();
   });
   if (!finished) {
      BlockWatch::note(what);
      loop.exec();
   }
   return error;
}


bool Dirmodel::addRemoteRepository(const QUrl &baseUrl, QString *errorOut)
{
   QString error = waitFor("connect to " + baseUrl.toString(),
                           [&](Finished done) {
      addRemoteRepository(baseUrl, done);
   });

   if (errorOut)
      *errorOut = error;
   return error.isEmpty();
}


void Dirmodel::addRemoteRepository(const QUrl &baseUrl, Finished done)
{
   /* Tag the stats object with this server's URL so the toolbar
    * widget has something to display.  Last writer wins if the
    * user attaches multiple servers — minor UX wrinkle worth
    * accepting in exchange for one-line setup. */
   stats()->setUrl(baseUrl.toString());

   /* One probe RemoteBackend, used to discover the server's
    * repository list.  Each repo we add then gets its own
    * RemoteBackend instance (with the same token) so each Diritem
    * keeps the simple unique_ptr ownership invariant. */
   RemoteBackend *probe = new RemoteBackend(baseUrl, this);
   probe->setStats(stats());
   auto finish = [probe, done](const QString &error) {
      probe->deleteLater();
      done(error);
   };

   probe->fetchStatus(this, [this, probe, baseUrl, finish](
                               const RemoteBackend::Result &status) {
      QString error;
      if (!serverUsable(*probe, baseUrl, &error)) {
         finish(error);
         return;
      }
      if (!status.ok) {
         finish(status.error);
         return;
      }

      QString serverId = probe->knownServerId();
      QString token = loadCachedToken(serverId);
      if (!token.isEmpty())
         probe->setBearerToken(token);

      probe->fetchRepositories(this, [this, probe, baseUrl, token, finish](
                                         const RemoteBackend::Result &result) {
         QList<RepositoryInfo> repos
               = RemoteBackend::parseRepositories(result.body);
         if (repos.isEmpty()) {
            finish(result.error.isEmpty()
                       ? QStringLiteral("no repositories returned")
                       : result.error);
            return;
         }
         addRemoteRepos(baseUrl, *probe, token, repos);
         finish(QString());
      });
   });
}


void Dirmodel::addRemoteRepos(const QUrl &baseUrl, const RemoteBackend &probe,
                              const QString &token,
                              const QList<RepositoryInfo> &repos)
{
   for (const RepositoryInfo &r : repos) {
      Diritem *item = new Diritem();
      /* _dir gets a synthetic identifier (URL + repo name) so the
       * existing setDir() canonicalisation logic doesn't try to look
       * it up on disk.  setDir() returns false for non-existent paths
       * but still records the value, which is exactly what we want.
       *
       * The same string also becomes the root DirNode's fullPath
       * below — Desktopmodel passes that back through dirSelected /
       * showDir, and showDir looks the backend up via
       * backendForRoot(rootKey).  Aligning the two means the lookup
       * actually succeeds for remote roots. */
      QString synthPath = baseUrl.toString() + "/" + r.name;
      item->setDir(synthPath);

      RemoteBackend *rb = new RemoteBackend(baseUrl);
      rb->setStats(stats());
      /* Hand on what the probe already learnt of the server, so this
         backend never has to block on /v1/status to work out its cache
         directory, knows whether stacks come a page at a time, and keeps
         the thumbnails the server now makes apart from older ones */
      rb->takeServerInfo(probe);
      if (!token.isEmpty())
         rb->setBearerToken(token);
      connect(rb, &RemoteBackend::browseDirectoryReady,
              this, &Dirmodel::onBrowseAsyncReady);
      item->setBackend(rb);

      DirNode *node = new DirNode;
      /* Show the server's authority in the display name so a remote
       * repo isn't visually indistinguishable from a local one with
       * the same basename (a common case when the same NFS mount is
       * served over HTTP as well).  repoName below stays unadorned
       * since it's used as the wire-protocol key. */
      node->name      = QString("%1 (%2)")
                            .arg(r.name, baseUrl.authority());
      /* fullPath matches Diritem._dir (set via item->setDir(synthPath)
       * above) so showDir's backendForRoot lookup against
       * Dirmodel::backendForRoot works.  Child nodes append "/sub" and
       * populateNode computes relPath by stripping the root prefix. */
      node->fullPath  = synthPath;
      node->parent    = _invisibleRoot;
      node->row       = _invisibleRoot->children.size();
      node->populated = false;
      node->backend   = item->backend();
      node->repoName  = r.name;

      item->setNode(node);

      beginInsertRows(QModelIndex(), _item.size(), _item.size());
      _invisibleRoot->children.append(node);
      _item.append(item);
      endInsertRows();
   }
}


bool Dirmodel::loginToServer(const QUrl &baseUrl, const QString &user,
                             const QString &password, QString *errorOut)
{
   QString error = waitFor("log in to " + baseUrl.toString(),
                           [&](Finished done) {
      loginToServer(baseUrl, user, password, done);
   });

   if (errorOut)
      *errorOut = error;
   return error.isEmpty();
}


void Dirmodel::loginToServer(const QUrl &baseUrl, const QString &user,
                             const QString &password, Finished done)
{
   loginToServer(baseUrl, LoginKind::Password, user, QString(), password,
                 [done](const QString &error, const QString &) {
      done(error);
   });
}


void Dirmodel::loginToServer(const QUrl &baseUrl, LoginKind kind,
                             const QString &user, const QString &code,
                             const QString &password,
                             std::function<void (const QString &error,
                                                 const QString &recovery)>
                             done)
{
   RemoteBackend *probe = new RemoteBackend(baseUrl, this);
   auto recovery = std::make_shared<QString>();
   auto finish = [probe, done, recovery](const QString &error) {
      probe->deleteLater();
      done(error, error.isEmpty() ? *recovery : QString());
   };

   probe->fetchStatus(this, [this, probe, baseUrl, kind, user, code,
                             password, finish, recovery](
                               const RemoteBackend::Result &status) {
      QString error;
      if (!serverUsable(*probe, baseUrl, &error)) {
         finish(error);
         return;
      }
      QString serverId = probe->knownServerId();
      if (serverId.isEmpty()) {
         finish(status.error.isEmpty() ? QStringLiteral("could not reach "
                                                        "server")
                                       : status.error);
         return;
      }
      auto loggedIn = [probe, serverId, finish, recovery](
                         const RemoteBackend::Result &r) {
         if (!r.ok) {
            finish(r.error.isEmpty() ? QStringLiteral("login failed")
                                     : r.error);
            return;
         }
         *recovery = r.json().value("recoveryCode").toString();
         if (!saveCachedToken(serverId, probe->bearerToken())) {
            finish(QStringLiteral("could not write token file"));
            return;
         }
         finish(QString());
      };

      if (kind == LoginKind::Invite)
         probe->acceptInvite(user, code, password, this, loggedIn);
      else if (kind == LoginKind::Recover)
         probe->recover(user, code, password, this, loggedIn);
      else
         probe->login(user, password, this, loggedIn);
   });
}


Backend *Dirmodel::backendForRoot(const QString &rootPath) const
{
   for (Diritem *item : _item) {
      if (item->dir() == rootPath)
         return item->backend();
   }
   return nullptr;
}


QString Dirmodel::rootForPath(const QString &path) const
{
   QString best;
   int bestLen = 0;

   for (Diritem *item : _item) {
      QString root = item->dir();

      while (root.endsWith('/'))
         root.chop(1);
      if (root.isEmpty())
         continue;
      if ((path == root || path.startsWith(root + "/"))
          && root.size() > bestLen) {
         best = item->dir();
         bestLen = root.size();
      }
   }
   return best;
}


QStringList Dirmodel::localRoots() const
{
   QStringList roots;

   for (Diritem *item : _item) {
      if (!dynamic_cast<RemoteBackend *>(item->backend())
          && !isServerPath(item->dir()))
         roots << item->dir();
   }
   return roots;
}


bool Dirmodel::hasServer(const QUrl &url) const
{
   for (Diritem *item : _item) {
      auto remote = dynamic_cast<RemoteBackend *>(item->backend());

      if (remote && ClientConfig::sameServer(remote->baseUrl(), url))
         return true;
   }
   return false;
}


bool Dirmodel::isServerPath(const QString &path)
{
   return path.startsWith("http://", Qt::CaseInsensitive)
      || path.startsWith("https://", Qt::CaseInsensitive);
}


BackendStats *Dirmodel::stats()
{
   if (!_stats)
      _stats = new BackendStats(this);
   return _stats;
}


bool Dirmodel::removeDirFromList (const QModelIndex &index)
   {
   if (!isRoot (index))
      return false;
   int itemnum = findIndex (index);

   beginRemoveRows(QModelIndex (), itemnum, itemnum);
   _invisibleRoot->children.removeAt(itemnum);
   _item.removeAt (itemnum);

   // Update row numbers for remaining items
   for (int i = itemnum; i < _invisibleRoot->children.size(); i++)
      _invisibleRoot->children[i]->row = i;

   endRemoveRows();
   return true;
   }


int Dirmodel::columnCount (const QModelIndex &parent) const
   {
    if (parent.column() > 0)
        return 0;
   return 1;
   }


QString Dirmodel::getRecent(int) const
   {
   return "Recent items";
   }


QVariant Dirmodel::data(const QModelIndex &index, int role) const
   {
   if (!index.isValid())
      return QVariant();

   if (index.column() != 0)
      return QVariant ();

   DirNode *node = nodeFromIndex(index);
   if (!node)
      return QVariant();

   // Handle recent items (currently disabled)
   if (isRoot(index)) {
      int i = findIndex(index);
      if (i >= 0 && _item[i]->isRecent())
         return getRecent(role);
      }

   switch (role)
      {
      case FilePathRole :
         return QVariant (node->fullPath);

      case Qt::DisplayRole :
      case Qt::EditRole :
      case FileNameRole :
         return QVariant (node->name);

      case Qt::ToolTipRole :
         if (node->loadFailed)
            return QVariant(QString("Could not list contents: %1")
                                .arg(node->loadError));
         return QVariant();
      }

   return QVariant();
   }


void Dirmodel::traceIndex (const QModelIndex &index) const
   {
   QString fname;
   bool first = true;

   printf ("trace: ");
   QModelIndex ind = index;
   do
      {
      if (isRoot (ind))
         fname = ind.row () == -1 ? "" : _item [ind.row ()]->dir ();
      else
         fname = fileName (ind);
      printf ("%s%p:%d:%s", first ? "" : ", ", ind.internalPointer (),
              ind.row(), fname.toLatin1 ().constData());
      ind = parent (ind);
      first = false;
      } while (ind != QModelIndex ());
   printf ("\n");
   }


QString Dirmodel::filePath (const QModelIndex &index) const
   {
   DirNode *node = nodeFromIndex(index);

   return node ? node->fullPath : QString();
   }


QString Dirmodel::fileName (const QModelIndex &index) const
   {
   DirNode *node = nodeFromIndex(index);

   return node ? node->name : QString();
   }


Qt::ItemFlags Dirmodel::flags(const QModelIndex &index) const
   {
   if (!index.isValid())
      return Qt::NoItemFlags;

   return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
      | Qt::ItemIsDropEnabled;
   }


QVariant Dirmodel::headerData(int, Qt::Orientation orientation,
                                int role) const
   {
   if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
      return QVariant ("name");

   return QVariant();
   }


QModelIndex Dirmodel::index(int row, int column, const QModelIndex &parent)
             const
   {
   DirNode *parentNode = nodeFromIndex(parent);
   populateNode(parentNode);

   // Handle recent items (currently disabled)
   if (parent.isValid() && isRoot(parent))
      {
      int i = findIndex(parent);
      if (i >= 0 && _item[i]->isRecent())
         {
         if (row >= 0 && row < _recent.size ())
            return _recent [row];
         return QModelIndex();
         }
      }

   if (row < 0 || row >= parentNode->children.size())
      return QModelIndex();

   DirNode *child = parentNode->children[row];
   QModelIndex ind = createIndex(row, column, child);

#ifdef TRACE_INDEX
   QVariant v = data (ind, FileNameRole);
   printf ("   index  '%s' row %d: %p %s\n", data (parent).toString ().latin1 (),
      row, ind.internalPointer (), v.toString ().latin1 ());
   traceIndex (ind);
#endif
   return ind;
   }


bool Dirmodel::hasChildren (const QModelIndex &parent) const
   {
   if (!parent.isValid())
      return _item.size () > 0;

   /* A folder might have subfolders until it has been listed, since
      finding out is what lists it; after that, it is known */
   DirNode *node = nodeFromIndex(parent);

   if (node->populated && !node->loading && !node->loadFailed)
      return !node->children.isEmpty();

   return true;
   }


bool Dirmodel::canFetchMore (const QModelIndex &parent) const
   {
   if (!parent.isValid())
      return false;

   DirNode *node = nodeFromIndex(parent);

   return node->backend && !node->populated && !node->loading;
   }


void Dirmodel::fetchMore (const QModelIndex &parent)
   {
   /* There are no rows to announce: until a folder is listed nothing has
      been told how many it has, since asking is what lists it */
   if (!parent.isValid())
      return;

   DirNode *node = nodeFromIndex(parent);

   populateNode(node);

   /* A view remembers which folders have an arrow, and has put one on
      this one. If it turns out to have no subfolders, have the view look
      again, once it has finished opening the folder */
   if (node->populated && !node->loading && node->children.isEmpty())
      {
      QPersistentModelIndex above = parent.parent();

      QMetaObject::invokeMethod(this, [this, above]
         {
         QList<QPersistentModelIndex> parents{above};

         emit layoutAboutToBeChanged(parents);
         emit layoutChanged(parents);
         }, Qt::QueuedConnection);
      }
   }


QModelIndex Dirmodel::findPath (int, Diritem *item, QString path) const
   {
   DirNode *node = item->node();
   QModelIndex ind = createIndex(node->row, 0, node);

   if (path.isEmpty())
      return ind;

   // split the path
   QStringList dirs = path.split ('/');
   for (int i = 0; i < dirs.size (); i++)
      {
      bool found = false;

      int child_count = rowCount (ind);
      for (int j = 0; j < child_count; j++)
         {
         QModelIndex child = index (j, 0, ind);
         if (dirs [i] == fileName (child))
            {
            ind = child;
            found = true;
            break;
            }
         }
      if (!found)
         {
         // The filesystem may have changed; re-scan and try again
         DirNode *parentNode = nodeFromIndex(ind);
         if (parentNode && parentNode->populated)
            {
            deleteChildren(parentNode);
            parentNode->populated = false;

            child_count = rowCount(ind);
            for (int j = 0; j < child_count; j++)
               {
               QModelIndex child = index(j, 0, ind);
               if (dirs[i] == fileName(child))
                  {
                  ind = child;
                  found = true;
                  break;
                  }
               }
            }
         if (!found)
            return QModelIndex ();
         }
      }

   return ind;
   }


QModelIndex Dirmodel::index (const QString &in_path, int) const
   {
   // search all the items for the path which matches
   QString path = in_path;

   if (path.right(1) == "/")
       path.truncate(path.length() - 1);
   for (int i = 0; i < _item.size (); i++)
      {
      QString dir = _item [i]->dir ();

      if (path.startsWith (dir))
         {
         // we found a match, so now we need to search for the model index in this item
         return findPath (i, _item [i], path.mid(dir.length () + 1));
         }
      }

   /* a repository's directory is kept canonical, so a path which goes
      through a symlink, such as one under /var on macOS, only matches once
      it is resolved too */
   QString canon = QFileInfo (path).canonicalFilePath ();

   if (!canon.isEmpty () && canon != path)
      return index (canon);
   return QModelIndex ();
   }


int Dirmodel::findIndex(const QModelIndex &index) const
   {
   if (!index.isValid())
      return -1;
   DirNode *node = nodeFromIndex(index);
   if (node && node->parent == _invisibleRoot)
      {
      int r = node->row;
      if (r >= 0 && r < _item.size())
         return r;
      }
   return -1;
   }


int Dirmodel::isRoot (const QModelIndex &index) const
   {
   return findIndex (index) != -1;
   }


QModelIndex Dirmodel::findRoot(const QModelIndex &index) const
   {
   QModelIndex ind = (QModelIndex)index;

   while (ind.parent () != QModelIndex ())
      ind = ind.parent ();
   return ind;
   }

Diritem * Dirmodel::findItem(QModelIndex ind) const
{
    DirNode *node = nodeFromIndex(ind);
    while (node && node->parent != _invisibleRoot)
        node = node->parent;

    if (!node || node->parent != _invisibleRoot)
        return nullptr;

    int seq = node->row;
    Q_ASSERT(seq >= 0 && seq < _item.size());

    return _item[seq];
}


QModelIndex Dirmodel::parent(const QModelIndex &index) const
   {
   if (!index.isValid())
      return QModelIndex();

   DirNode *node = nodeFromIndex(index);
   if (!node || !node->parent || node->parent == _invisibleRoot)
      return QModelIndex();

   return createIndex(node->parent->row, 0, node->parent);
   }


int Dirmodel::rowCount(const QModelIndex &parent) const
   {
   if (parent.column() > 0)
      return 0;

   DirNode *node = nodeFromIndex(parent);

   // Handle recent items (currently disabled)
   if (parent.isValid() && isRoot(parent))
      {
      int item = findIndex(parent);
      if (item >= 0 && _item[item]->isRecent())
         return _recent.size();
      }

   populateNode(node);
   return node->children.size();
   }

TreeItem *Dirmodel::ensureCache(const QModelIndex& root_ind, Operation *op)
{
   if (!isRoot(root_ind))
      return nullptr;

   int index = findIndex(root_ind);

   Diritem *item = _item[index];

   return item->ensureCache(op);
}

void Dirmodel::dropCache(const QModelIndex& root_ind)
{
   Q_ASSERT(isRoot(root_ind));

   int index = findIndex(root_ind);

   Diritem *item = _item[index];

   item->dropCache();;
}

void Dirmodel::buildCache(const QModelIndex& root_ind, Operation *op)
{
   Q_ASSERT(isRoot(root_ind));

   int index = findIndex(root_ind);

   Diritem *item = _item[index];

   item->buildCache(op);
}

QStringList Dirmodel::mimeTypes() const
   {
   QStringList types;
   types << "text/uri-list";
   types << "application/vnd.text.list";
   return types;
   }

Dirproxy::Dirproxy(QObject *parent)
   : QSortFilterProxyModel(parent)
{
   _active = true;
}

Dirproxy::~Dirproxy()
{
}

void Dirproxy::setActive(bool active)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
   beginFilterChange();
   _active = active;
   endFilterChange();
#else
   _active = active;
   invalidateFilter();
#endif
}

bool Dirproxy::filterAcceptsRow(int source_row,
                                const QModelIndex &source_parent) const
{
   if (!_active)
      return true;

   Dirmodel *src = static_cast<Dirmodel *>(sourceModel());
   QModelIndex ind = src->index(source_row, 0, source_parent);
   QString name = ind.data().toString();

   int mpos, ypos;
   int year = utilDetectYear(name, ypos);
   int mon = utilDetectMonth(name, mpos);

   QDate date = QDate::currentDate();
   bool ok = true;

   if (year && year != date.year())
      ok = false;
   if (mon && mon != date.month())
      ok = false;

   return ok;
}

void Dirmodel::addMatches(QStringList& matches, uint baseLen,
                          const QString &dirPath, const TreeItem *parent,
                          const QString &match)
{
   for (int i = 0; i < parent->childCount(); i++) {
      const TreeItem *child = parent->childConst(i);

      if (!child->isDir())
         continue;
      QString leaf = child->dirName();
      QString fname = dirPath + leaf;
      if (match == QString() || fname.contains(match, Qt::CaseInsensitive)) {
         matches << fname.mid(baseLen);
         addMatches(matches, baseLen, fname + "/", child, QString());
      } else {
         addMatches(matches, baseLen, fname + "/", child, match);
      }
   }
}

bool Dirmodel::fetchFolders(const QModelIndex& root, QObject *context,
                            std::function<void(const QString &error)> done)
{
   int index = findIndex(root);

   if (index < 0)
      return false;
   return _item[index]->fetchFolders(context, done);
}

QStringList Dirmodel::findFolders(const QString& text, const QString& dirPath,
                                  const QModelIndex& root, QStringList& missing,
                                  Operation *op)
{
   TreeItem *tree = ensureCache(root, op);

   // there is no tree of a repository which cannot be scanned here
   if (!tree)
      return QStringList();

   QStringList matches;
   addMatches(matches, dirPath.size() + 1, dirPath + "/", tree, text);

   QDate date = QDate::currentDate();

   /* which month to offer next depends on the months there are, so a
      folder made outside this program must not be missed here: without
      last month's folder, this month's is not offered */
   if (_item[findIndex(root)]->readYearFolders(utilYearFolders(date, matches),
                                               op)) {
      tree = ensureCache(root, op);
      matches.clear();
      addMatches(matches, dirPath.size() + 1, dirPath + "/", tree, text);
   }

   /* when the user has typed something, include directories dated with
      another year or month: a search for a folder by name must find it
      even if it is old. With nothing typed the list is a suggestion of
      current folders, so old dates are left out */
   QStringList found = utilDetectMatches(date, matches, missing,
                                         !text.isEmpty());

   /* a folder suggested to be made, from one which matched, may be there
      already, though it does not match what was typed itself */
   missing.erase(std::remove_if(missing.begin(), missing.end(),
                                [tree](const QString &path) {
                                   return tree->findItem(path) != nullptr;
                                }),
                 missing.end());
   return found;
}

const TreeItem *Dirmodel::findDir(const TreeItem *parent, QString path)
{
    return parent->findItem(path);
}

void Dirmodel::addFileMatches(QStringList& matches, const uint baseLen,
                              const QString &dirPath, const TreeItem *parent,
                              const QString& text)
{
   for (int i = 0; i < parent->childCount(); i++) {
      const TreeItem *child = parent->childConst(i);
      const QString& fname = child->dirName();

      if (child->isDir()) {
         addFileMatches(matches, baseLen, dirPath + fname + "/", child, text);
      } else {
         if (fname.contains(text, Qt::CaseInsensitive))
            matches << dirPath.mid(baseLen) + fname;
      }
   }
}

QStringList Dirmodel::findFiles(const QString& text, const QString& dirPath,
                                const QModelIndex& root, Operation *op)
{
   Q_ASSERT(isRoot(root));

   const TreeItem *tree = ensureCache(root, op);
   QString root_path = data(root, Dirmodel::FilePathRole).toString();
   const TreeItem *node;

   // there is no tree of a folder which cannot be scanned here
   if (!tree)
      return QStringList();

   // Remove the root-path prefix
   QString rel = dirPath.mid(root_path.size() + 1);

   _item[findIndex(root)]->syncCache(dirPath);
   node = findDir(tree, rel);
   QStringList matches;
   if (node)
      addFileMatches(matches, dirPath.size() + 1, dirPath + "/", node, text);

   return matches;
}

void Dirmodel::refreshCache(const QModelIndex& root_ind, Operation *op)
{
   dropCache(root_ind);
   buildCache(root_ind, op);
}

void Dirmodel::refreshCacheFrom(const QModelIndex& parent, Operation *op)
{
   QString path = filePath(parent);

   Diritem *item = findItem(parent);

   Q_ASSERT(item);
   item->refreshCache(path, op);
}

void Dirmodel::addFileToCache(const QModelIndex &parent,
                              const QString &filename)
{
   QString path = filePath(parent);

   Diritem *item = findItem(parent);
   if (item)
      item->addFileToCache(path, filename);
}
