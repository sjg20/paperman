#ifndef TEST_DIRMODEL_H
#define TEST_DIRMODEL_H

class QAbstractItemModel;
class QAbstractProxyModel;

#include <QObject>

#include "suite.h"

class Dirmodel;

class TestDirmodel: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

private slots:
   void testBase();
   void testProxy();
   void testModel();
   void testAddDir();
   void testFolderActivity();
   void testAddFiles();

   //! Check that the cache has files in it
   void testCacheFiles();

   //! A month folder made outside the program still leads to the next
   void testFindFoldersNewMonth();

   //! Typing reads a year folder once, and writes nothing if it is the same
   void testFindFoldersReadsOnce();

   //! a month's folder which is there is not offered, matching or not
   void testFindFoldersMadeNotMatched();

   //! refresh() must not lose the directory's existing subdirectories
   void testRefreshKeepsSubdirs();

   //! Backend failure during populate is surfaced and can be retried
   void testTreeListsOnlyFolders();
   void testViewListsOpenFolders();
   void testBackendErrorSurfacing();

   //! addRemoteRepository wires a Dirmodel to a live paperman-server
   void testRemoteRepository();

   //! Expanding a child node (not just the root) fires another /browse
   void testRemoteRepositoryExpandChild();

   //! Same as testRemoteRepositoryExpandChild but accessed through
   //! the Dirproxy the GUI uses, to catch any proxy-caching surprises.
   void testRemoteRepositoryExpandChildThroughProxy();

   //! A folder on a server with no folders in it shows no arrow
   void testRemoteSubfolders();

   //! The FilePathRole exposed for a remote root must match the key
   //! Dirmodel::backendForRoot uses (i.e. Diritem::dir()).  If they
   //! diverge, Desktopmodel::showDir can't find the backend and Desk
   //! falls back to QDir, producing "dir not found" on selection.
   void testRemoteRootBackendLookup();

   //! Only the folders on this machine are given as those to remember
   void testLocalRoots();
   void testHasServer();

   //! Dirmodel::loginToServer caches a usable token: a follow-up
   //! addRemoteRepository against an auth-required server succeeds
   //! without further credentials.
   void testLoginToServerCachesToken();

private:
   /**
    * @brief  Set up a new Dirmodel with test data
    * @param  add_files  true to add some files, false for just directories
    * @return Dirmodel, ready for tests
    */
   Dirmodel *setupModel(bool add_file = false);

   /**
    * @brief Run checks on a Dirmodel
    * @param model     Model to check
    * @param dirmodel  Dirmodel object, if available, else nullptr
    * @param proxy     Dirproxy object, if available, else nullptr
    */
   void checkModel(const QAbstractItemModel *model, const Dirmodel *dirmodel,
                   const QAbstractProxyModel *proxy);

   // Read the .papertree file from a path and return it as a string
   QString getPaperTree(QString &path);
};

#endif // TEST_DIRMODEL_H
