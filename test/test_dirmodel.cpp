#include <QSignalSpy>
#include <QtTest/QtTest>

#include "activitylog.h"
#include "test.h"
#include "utils.h"

#include "dirmodel.h"
#include "localbackend.h"
#include "remotebackend.h"
#include "searchserver.h"
#include "test_dirmodel.h"
#include "../userstore.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QTreeView>
#include <QStandardPaths>

void TestDirmodel::testBase()
{
   Dirmodel *model;

   model = setupModel();
   checkModel(model, model, nullptr);
}

void TestDirmodel::testProxy()
{
   Dirmodel *model;

   model = setupModel();

   auto proxy = new Dirproxy();
   proxy->setSourceModel(model);
   checkModel(proxy, nullptr, proxy);
}

void TestDirmodel::testModel()
{
   Dirmodel *model;

   model = setupModel();
   QAbstractItemModelTester modelTester(model); // Default Fatal mode
}

QString TestDirmodel::getPaperTree(QString &path)
{
    QFile file(cacheFile(path));
    Q_ASSERT(file.open(QIODevice::ReadOnly));

    QString lines;
    QTextStream inf(&file);

    // leave out the times of the directories, which are different each time
    inf.readLine();
    while (!inf.atEnd())
        lines.append(inf.readLine() + "|");
    lines.replace(QRegularExpression(" \\+\\d+ "), " + ");

    return lines;
}

void TestDirmodel::testAddDir()
{
   Dirmodel *model;

   model = setupModel();

   QString main_path = _tempDir->path() + "/main";

   QModelIndex main = model->index(main_path);
   model->buildCache(main, 0);

   QCOMPARE(getPaperTree(main_path), " + one|  + a|  + b| + two|");

   Q_ASSERT(main.isValid());

   QDir dira(_tempDir->path() + "/main/one/new-dira");
   QModelIndex dir_one = model->index(_tempDir->path() + "/main/one");
   Q_ASSERT(dir_one.isValid());
   Q_ASSERT(!dira.exists());

   QModelIndex new_a = model->mkdir(dir_one, "new-dira", 0);
   Q_ASSERT(new_a.isValid());
   Q_ASSERT(dira.exists());
   QCOMPARE(model->data(new_a, Qt::DisplayRole).toString(), "new-dira");

   QCOMPARE(getPaperTree(main_path), " + one|  + a|  + b|  + new-dira| + two|");

   QDir dirb(_tempDir->path() + "/main/one/new-dirb");
   QModelIndex new_b = model->mkdir(dir_one, "new-dirb", 0);
   Q_ASSERT(new_b.isValid());
   Q_ASSERT(dirb.exists());

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  + new-dira|  + new-dirb| + two|");

   // Since we added something to the model, the old index isn't valid, so get
   // a new one
   QModelIndex chk_a = model->index(_tempDir->path() + "/main/one/new-dira");
   QCOMPARE(model->data(chk_a, Qt::DisplayRole).toString(), "new-dira");
   QCOMPARE(model->data(new_b, Qt::DisplayRole).toString(), "new-dirb");
}

/* Making a folder, and moving or renaming one, goes in the record of
   activity of the repository it is in, with paths below the top */
void TestDirmodel::testFolderActivity()
{
   Dirmodel *model = setupModel();
   QString top = _tempDir->path() + "/main";
   ActivityLog log(top);
   QList<Activity> acts;
   QSignalSpy grown(model, &Dirmodel::activityRecorded);

   QModelIndex one = model->index(top + "/one");
   QVERIFY(one.isValid());
   QVERIFY(model->mkdir(one, "new", 0).isValid());
   QVERIFY(!log.read(acts));
   QCOMPARE(int(acts.size()), 1);
   QCOMPARE(acts[0].action, Activity::A_folder_new);
   QCOMPARE(acts[0].path, QString("one/new"));
   QCOMPARE(acts[0].from, QString());
   QCOMPARE(int(grown.size()), 1);
   QCOMPARE(QDir(grown[0][0].toString()), QDir(top));

   // moved into another folder, it is recorded with where it was
   QVERIFY(!model->moveDir(top + "/one/new", top + "/two"));
   QVERIFY(QDir(top + "/two/new").exists());
   QVERIFY(!log.read(acts));
   QCOMPARE(int(acts.size()), 2);
   QCOMPARE(acts[1].action, Activity::A_folder_move);
   QCOMPARE(acts[1].from, QString("one/new"));
   QCOMPARE(acts[1].path, QString("two/new"));
   QCOMPARE(acts[1].describe(),
            QString("Moved the folder one/new to two/new"));
   QCOMPARE(int(grown.size()), 2);

   // the first entry still leads to the folder
   bool gone;
   QCOMPARE(ActivityLog::whereNow(acts, 0, gone), QString("two/new"));

   // a move which fails is not recorded
   QVERIFY(model->moveDir(top + "/one/missing", top + "/two"));
   QVERIFY(!log.read(acts));
   QCOMPARE(int(acts.size()), 2);

   // nor is a folder which is in no repository
   model->recordFolder(Activity::A_folder_new, _tempDir->path() + "/x/y");
   QVERIFY(!log.read(acts));
   QCOMPARE(int(acts.size()), 2);
   QCOMPARE(int(grown.size()), 2);

#ifndef Q_OS_WIN
   /* a folder reached through a link is still known to be in its
      repository, as a temporary folder is on some systems */
   QString link = _tempDir->path() + "/by-link";

   QVERIFY(QFile::link(top, link));

   // the tests' own clearing up cannot take a link away
   auto unlink = qScopeGuard([&link] { QFile::remove(link); });
   QVERIFY(!model->moveDir(link + "/two/new", link + "/one"));
   QVERIFY(QDir(top + "/one/new").exists());
   QVERIFY(!log.read(acts));
   QCOMPARE(int(acts.size()), 3);
   QCOMPARE(acts[2].from, QString("two/new"));
   QCOMPARE(acts[2].path, QString("one/new"));
   QCOMPARE(int(grown.size()), 3);
   QCOMPARE(QDir(grown[2][0].toString()), QDir(top));
#endif
}

void TestDirmodel::testCacheFiles()
{
   Dirmodel *model;

   model = setupModel(true);

   QString main_path = _tempDir->path() + "/main";

   QModelIndex main = model->index(main_path);
   model->buildCache(main, 0);

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  - ofile|  - ofile2| + two|");
}

void TestDirmodel::testRefreshKeepsSubdirs()
{
   Dirmodel *model = setupModel();

   // Trigger population of main/one
   QString one_path = _tempDir->path() + "/main/one";
   QModelIndex one = model->index(one_path);
   QVERIFY(one.isValid());
   QCOMPARE(model->rowCount(one), 2);   // "a" and "b" exist on disk

   // Capture child names so we can compare after refresh
   QStringList before;
   for (int i = 0; i < model->rowCount(one); i++)
      before << model->data(model->index(i, 0, one), Qt::DisplayRole).toString();
   before.sort();
   QCOMPARE(before, QStringList({"a", "b"}));

   // refresh() must not silently drop the existing subdirectories.
   // After a refresh the view should still report the same children.
   model->refresh(one);

   QModelIndex one_after = model->index(one_path);
   QVERIFY(one_after.isValid());
   QCOMPARE(model->rowCount(one_after), 2);

   QStringList after;
   for (int i = 0; i < model->rowCount(one_after); i++)
      after << model->data(model->index(i, 0, one_after), Qt::DisplayRole).toString();
   after.sort();
   QCOMPARE(after, QStringList({"a", "b"}));
}

static QString monthFolder(const QDate &date)
{
   return date.toString("yyyy/MM") + date.toString("MMM").toLower().left(3);
}

void TestDirmodel::testFindFoldersNewMonth()
{
   Dirmodel *model = setupModel();
   QString main_path = _tempDir->path() + "/main";
   QModelIndex main = model->index(main_path);
   QDate date = QDate::currentDate();
   QDate last = date.addMonths(-1);
   QStringList missing;

   QVERIFY(QDir(main_path).mkpath("bills/" + last.toString("yyyy")));
   model->buildCache(main, nullptr);

   // last month's folder is made after the cache, by something else
   QVERIFY(QDir(main_path).mkdir("bills/" + monthFolder(last)));

   model->findFolders("bil", main_path, main, missing, nullptr);
   QCOMPARE(missing, QStringList({"bills/" + monthFolder(date)}));

   // and it is remembered
   QVERIFY(getPaperTree(main_path).contains(last.toString("MM")
           + last.toString("MMM").toLower().left(3)));
}

void TestDirmodel::testFindFoldersMadeNotMatched()
{
   Dirmodel *model = setupModel();
   QString main_path = _tempDir->path() + "/main";
   QModelIndex main = model->index(main_path);
   QDate date = QDate::currentDate();
   QDate last = date.addMonths(-1);
   QStringList missing;

   QVERIFY(QDir(main_path).mkpath("bills/" + monthFolder(last)));
   QVERIFY(QDir(main_path).mkpath("bills/" + monthFolder(date)));
   model->buildCache(main, nullptr);

   /* typing last month's name finds its folder, which suggests this
      month's, but that is there already, so is not offered */
   QStringList found = model->findFolders(
      last.toString("MMM").toLower().left(3), main_path, main, missing,
      nullptr);

   QVERIFY(found.contains("bills/" + monthFolder(last)));
   QCOMPARE(missing, QStringList());
}

void TestDirmodel::testFindFoldersReadsOnce()
{
   Dirmodel *model = setupModel();
   QString main_path = _tempDir->path() + "/main";
   QModelIndex main = model->index(main_path);
   QDate date = QDate::currentDate();
   QString year = "bills/" + date.toString("yyyy");
   QStringList missing;

   QVERIFY(QDir(main_path).mkpath(year));
   model->buildCache(main, nullptr);

   // the cache is the same as the disk, so has no need of being written
   QVERIFY(QFile::remove(cacheFile(main_path)));
   model->findFolders("bil", main_path, main, missing, nullptr);
   QVERIFY(!QFile::exists(cacheFile(main_path)));

   // the next key typed does not look at the disk again
   QVERIFY(QDir(main_path).mkdir(year + "/later"));
   QStringList found = model->findFolders("bil", main_path, main, missing,
                                          nullptr);
   QVERIFY(!found.contains(year + "/later"));
}

/* A local backend which notes what it is asked for */
class CountingBackend : public LocalBackend
{
public:
   using LocalBackend::LocalBackend;

   DirectoryListing browseDirectory(const QString &repo,
                                    const QString &dir) override
   {
      whole++;
      return LocalBackend::browseDirectory(repo, dir);
   }

   DirectoryListing browseFolders(const QString &repo,
                                  const QString &dir) override
   {
      folders++;
      return LocalBackend::browseFolders(repo, dir);
   }

   int whole = 0;
   int folders = 0;
};


void TestDirmodel::testTreeListsOnlyFolders()
{
   QTemporaryDir tmp;

   QVERIFY(tmp.isValid());
   QVERIFY(QDir().mkpath(tmp.path() + "/bills"));
   QVERIFY(QDir().mkpath(tmp.path() + "/tax"));
   QFile stack(tmp.path() + "/bills.max");
   QVERIFY(stack.open(QIODevice::WriteOnly));
   stack.close();

   Dirmodel model;
   QString path = tmp.path();

   QVERIFY(model.addDir(path, false));

   QModelIndex root = model.index(0, 0, QModelIndex());
   DirNode *node = static_cast<DirNode *>(root.internalPointer());
   CountingBackend backend{QStringList{tmp.path()}};

   node->backend = &backend;
   model.refresh(root);

   /* the view asks for this about each folder it lays out, so a request
      for every stack in each one would hold up the window */
   QCOMPARE(model.rowCount(root), 2);
   QCOMPARE(backend.folders, 1);
   QCOMPARE(backend.whole, 0);
}


void TestDirmodel::testViewListsOpenFolders()
{
   QTemporaryDir tmp;

   QVERIFY(tmp.isValid());
   QVERIFY(QDir().mkpath(tmp.path() + "/bills/gas"));
   QVERIFY(QDir().mkpath(tmp.path() + "/tax"));

   Dirmodel model;
   Dirproxy proxy;
   QString path = tmp.path();

   QVERIFY(model.addDir(path, false));

   QModelIndex src = model.index(0, 0, QModelIndex());
   DirNode *node = static_cast<DirNode *>(src.internalPointer());
   CountingBackend backend{QStringList{tmp.path()}};

   node->backend = &backend;
   model.refresh(src);
   proxy.setActive(false);
   proxy.setSourceModel(&model);

   QTreeView view;

   view.setModel(&proxy);
   view.show();

   // opening the repository lists it, but not the folders shown in it
   QModelIndex root = proxy.index(0, 0, QModelIndex());

   view.setExpanded(root, true);
   view.scrollTo(root);
   QCOMPARE(backend.folders, 1);
   QCOMPARE(proxy.rowCount(root), 2);
   QCOMPARE(backend.folders, 1);

   // opening one lists that one alone, once
   QModelIndex bills = proxy.index(0, 0, root);

   QCOMPARE(bills.data().toString(), QString("bills"));
   QVERIFY(proxy.hasChildren(bills));
   view.setExpanded(bills, true);
   view.scrollTo(bills);
   QCOMPARE(backend.folders, 2);
   QCOMPARE(proxy.rowCount(bills), 1);
   view.setExpanded(bills, false);
   view.setExpanded(bills, true);
   QCOMPARE(backend.folders, 2);
   QVERIFY(proxy.hasChildren(bills));

   /* a folder with no subfolders has an arrow only until it is opened,
      which is when that is found out */
   QModelIndex tax = proxy.index(1, 0, root);

   QCOMPARE(tax.data().toString(), QString("tax"));
   QVERIFY(proxy.hasChildren(tax));
   view.setExpanded(tax, true);
   QCOMPARE(backend.folders, 3);
   QVERIFY(!proxy.hasChildren(tax));
   QVERIFY(!model.hasChildren(proxy.mapToSource(tax)));
}


void TestDirmodel::testBackendErrorSurfacing()
{
   /* Point the model at a directory that doesn't exist on disk; the
    * Backend should reject the populate, Dirmodel should mark the
    * node as failed (without trapping itself in a populated-with-no-
    * children state), and emit backendError. */
   Dirmodel *model = new Dirmodel();
   QString bogus = _tempDir->path() + "/never-existed";
   /* addDir returns false for an invalid path even with ignore_error=true,
    * but the Diritem is still appended.  That's the scenario we want. */
   model->addDir(bogus, /*ignore_error=*/true);
   QCOMPARE(model->rowCount(QModelIndex()), 1);

   QSignalSpy spy(model, &Dirmodel::backendError);

   QModelIndex root = model->index(0, 0, QModelIndex());
   QVERIFY(root.isValid());

   /* rowCount triggers populateNode(); the underlying call fails. */
   QCOMPARE(model->rowCount(root), 0);

   /* The failure was surfaced as a signal and a tooltip. */
   QCOMPARE(spy.count(), 1);
   QString tooltip = model->data(root, Qt::ToolTipRole).toString();
   QVERIFY2(tooltip.contains("Could not list contents"),
            qPrintable(tooltip));

   /* A second rowCount() does NOT trigger a retry — the failure
    * state is sticky until refresh().  Use spy.count() to verify
    * no additional signal was emitted. */
   (void)model->rowCount(root);
   QCOMPARE(spy.count(), 1);

   /* refresh() clears the failure so a subsequent populate retries. */
   model->refresh(root);
   QCOMPARE(model->rowCount(root), 0);
   QCOMPARE(spy.count(), 2);

   delete model;
}

void TestDirmodel::testRemoteRepository()
{
   /* Spin up a real SearchServer pointing at a freshly seeded
    * repository, then ask a fresh Dirmodel to consume it remotely.
    * The model's only knowledge of the data is the HTTP URL. */
   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/photos";
   QVERIFY(QDir().mkpath(repoRoot));
   QVERIFY(QDir().mkpath(repoRoot + "/2025"));
   QVERIFY(QDir().mkpath(repoRoot + "/2026"));

   const quint16 port = 9877;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));

   /* The server has one repository — "photos" — and it should now
    * appear as a top-level node.  Remote roots carry the server's
    * authority in the display name so they're distinguishable from
    * a same-named local repo (a common case when the same
    * filesystem is also served over HTTP). */
   QCOMPARE(model.rowCount(QModelIndex()), 1);
   QModelIndex root = model.index(0, 0, QModelIndex());
   QString display = model.data(root, Qt::DisplayRole).toString();
   QVERIFY2(display.startsWith("photos ("),
            qPrintable(display));
   QVERIFY2(display.contains(QString::number(port)),
            qPrintable(display));

   /* First rowCount triggers async populate; the placeholder
    * "Loading…" child appears immediately. */
   QCOMPARE(model.rowCount(root), 1);
   QCOMPARE(model.data(model.index(0, 0, root), Qt::DisplayRole).toString(),
            QString("Loading…"));

   /* Spin the event loop until the async response arrives and the
    * placeholder is replaced by the real children. */
   QTRY_COMPARE(model.rowCount(root), 2);
   QStringList names;
   for (int i = 0; i < model.rowCount(root); i++)
      names << model.data(model.index(i, 0, root),
                          Qt::DisplayRole).toString();
   names.sort();
   QCOMPARE(names, QStringList({"2025", "2026"}));

   server.stop();
}


void TestDirmodel::testRemoteRepositoryExpandChild()
{
   /* The reported bug: expanding a top-level remote repo fires
    * /browse, but expanding a child sub-folder doesn't fire a
    * second /browse — counters stay flat.  Recreate the scenario
    * end-to-end: seed nested directories on the server, walk down
    * one level at a time, and confirm a /browse request fires at
    * every level. */
   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/photos";
   QVERIFY(QDir().mkpath(repoRoot + "/2025/a"));
   QVERIFY(QDir().mkpath(repoRoot + "/2025/b"));
   QVERIFY(QDir().mkpath(repoRoot + "/2026"));

   const quint16 port = 9878;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));

   /* Level 0: repo. */
   QModelIndex repo = model.index(0, 0, QModelIndex());
   QVERIFY(repo.isValid());

   /* Level 1: expand the repo.  The first rowCount inserts a
    * "Loading…" placeholder while the async /browse runs. */
   QCOMPARE(model.rowCount(repo), 1);
   QTRY_COMPARE(model.rowCount(repo), 2);  // 2025 + 2026

   /* Find the "2025" child. */
   QModelIndex y2025;
   for (int i = 0; i < model.rowCount(repo); i++) {
      QModelIndex idx = model.index(i, 0, repo);
      if (model.data(idx, Qt::DisplayRole).toString() == "2025") {
         y2025 = idx;
         break;
      }
   }
   QVERIFY(y2025.isValid());

   /* Level 2: expand "2025".  This is the case the user reports
    * silently producing no traffic.  Same pattern: first rowCount
    * is the placeholder, then async fills in the real two children
    * ("a" and "b"). */
   QCOMPARE(model.rowCount(y2025), 1);   // placeholder
   QTRY_COMPARE(model.rowCount(y2025), 2);  // a + b

   QStringList names;
   for (int i = 0; i < model.rowCount(y2025); i++)
      names << model.data(model.index(i, 0, y2025),
                          Qt::DisplayRole).toString();
   names.sort();
   QCOMPARE(names, QStringList({"a", "b"}));

   server.stop();
}


void TestDirmodel::testRemoteSubfolders()
{
   /* The server says which folders have folders in them, so one with
      none shows no arrow to open it without being listed. A folder
      whose name starts with a dot is not shown, so does not count */
   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/photos";
   QVERIFY(QDir().mkpath(repoRoot + "/2025/a"));
   QVERIFY(QDir().mkpath(repoRoot + "/2026/.hidden"));

   const quint16 port = 9877;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));

   QModelIndex root = model.index(0, 0, QModelIndex());

   QCOMPARE(model.rowCount(root), 1);    // the placeholder
   QTRY_COMPARE(model.rowCount(root), 2);

   QModelIndex full, empty;

   for (int i = 0; i < 2; i++) {
      QModelIndex ind = model.index(i, 0, root);

      if (model.data(ind, Qt::DisplayRole).toString() == "2025")
         full = ind;
      else
         empty = ind;
   }
   QVERIFY(full.isValid() && empty.isValid());
   QVERIFY(model.hasChildren(full));
   QVERIFY(model.canFetchMore(full));
   QVERIFY(!model.hasChildren(empty));
   QVERIFY(!model.canFetchMore(empty));
   QCOMPARE(model.rowCount(empty), 0);

   server.stop();
}


void TestDirmodel::testRemoteRepositoryExpandChildThroughProxy()
{
   /* Same shape as testRemoteRepositoryExpandChild but every model
    * access goes through a Dirproxy, since that's the path the GUI
    * uses.  Use folder names that don't trip Dirproxy's year/month
    * filter (it's on by default) so the test exercises the
    * expansion mechanics rather than the filtering rules. */
   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/papers";
   QVERIFY(QDir().mkpath(repoRoot + "/banks/Bank-Direct"));
   QVERIFY(QDir().mkpath(repoRoot + "/banks/Bradley"));

   const quint16 port = 9879;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));

   Dirproxy proxy;
   proxy.setSourceModel(&model);

   /* Level 0: the proxy sees the single repo. */
   QCOMPARE(proxy.rowCount(QModelIndex()), 1);
   QModelIndex repo = proxy.index(0, 0, QModelIndex());
   QVERIFY(repo.isValid());

   /* Level 1: expand the repo via the proxy.  Wait for the async
    * to swap the placeholder for the real "banks" child. */
   QCOMPARE(proxy.rowCount(repo), 1);   // placeholder
   QTRY_COMPARE(proxy.data(proxy.index(0, 0, repo),
                           Qt::DisplayRole).toString(),
                QString("banks"));

   QModelIndex banks = proxy.index(0, 0, repo);
   QVERIFY(banks.isValid());

   /* Level 2: expand "banks" via the proxy.  If the proxy short-
    * circuits and doesn't ask the source, this never reaches
    * populateNode and no /browse fires — the bug.  Wait for the
    * real children to swap in. */
   QCOMPARE(proxy.rowCount(banks), 1);   // placeholder
   QTRY_VERIFY(proxy.data(proxy.index(0, 0, banks),
                          Qt::DisplayRole).toString() != "Loading…");
   QCOMPARE(proxy.rowCount(banks), 2);  // Bank-Direct + Bradley

   server.stop();
}


void TestDirmodel::testLocalRoots()
{
   QTemporaryDir serverDir, localDir;
   QVERIFY(serverDir.isValid());
   QVERIFY(localDir.isValid());
   QString repoRoot = serverDir.path() + "/papers";
   QVERIFY(QDir().mkpath(repoRoot + "/banks"));

   const quint16 port = 9882;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QString local = localDir.path();
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));
   QVERIFY(model.addDir(local));
   QCOMPARE(model.rowCount(QModelIndex()), 2);

   // The server's repository is not one to remember
   QCOMPARE(model.localRoots(),
            QStringList() << QDir(localDir.path()).canonicalPath());

   // Nor is its address taken for a folder if it was saved all the same
   QModelIndex root = model.index(0, 0, QModelIndex());
   QString rootPath = model.data(root, Dirmodel::FilePathRole).toString();

   QVERIFY(Dirmodel::isServerPath(rootPath));
   QVERIFY(Dirmodel::isServerPath("HTTPS://example.com/papers"));
   QVERIFY(!Dirmodel::isServerPath(local));
   QVERIFY(!Dirmodel::isServerPath("/srv/http://odd"));

   server.stop();
}


void TestDirmodel::testHasServer()
{
   QTemporaryDir serverDir, localDir;
   QVERIFY(serverDir.isValid());
   QVERIFY(localDir.isValid());
   QString repoRoot = serverDir.path() + "/papers";
   QVERIFY(QDir().mkpath(repoRoot + "/banks"));

   const quint16 port = 9883;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QString base = QString("http://localhost:%1").arg(port);
   QString local = localDir.path();

   QVERIFY(model.addDir(local));
   QVERIFY(!model.hasServer(QUrl(base)));

   QVERIFY2(model.addRemoteRepository(QUrl(base), &err), qPrintable(err));

   // The server is known however its address is written
   QVERIFY(model.hasServer(QUrl(base)));
   QVERIFY(model.hasServer(QUrl(base + "/")));
   QVERIFY(model.hasServer(
              QUrl(QString("http://LOCALHOST:%1").arg(port))));

   // Another server is not, even on the same machine
   QVERIFY(!model.hasServer(
              QUrl(QString("http://localhost:%1").arg(port + 1))));

   server.stop();
}


void TestDirmodel::testRemoteRootBackendLookup()
{
   /* Regression test for "dir not found" on remote folder selection:
    *
    * Desktopmodel::showDir uses the rootPath it receives (which
    * originates as the FilePathRole of the top-level repo index)
    * to look the backend up via Dirmodel::backendForRoot.  That
    * lookup matches against Diritem::dir().  If addRemoteRepository
    * stores the two as different strings, the lookup returns null,
    * Desk runs without a backend, and falls through to a QDir scan
    * on a path that doesn't exist locally. */
   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/papers";
   QVERIFY(QDir().mkpath(repoRoot + "/banks"));

   const quint16 port = 9880;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   Dirmodel model;
   QString err;
   QVERIFY2(model.addRemoteRepository(
                QUrl(QString("http://localhost:%1").arg(port)), &err),
            qPrintable(err));

   /* The string the model returns for the root index's FilePathRole
    * is what Desktopmodel will turn around and pass to
    * backendForRoot.  They have to agree. */
   QModelIndex root = model.index(0, 0, QModelIndex());
   QVERIFY(root.isValid());
   QString rootPath = model.data(root, Dirmodel::FilePathRole)
                          .toString();
   QVERIFY2(!rootPath.isEmpty(), "FilePathRole returned empty string");

   Backend *backend = model.backendForRoot(rootPath);
   QVERIFY2(backend != nullptr,
            qPrintable(QString("no backend found for rootPath=%1")
                           .arg(rootPath)));
   QVERIFY(dynamic_cast<RemoteBackend *>(backend) != nullptr);

   server.stop();
}


void TestDirmodel::testLoginToServerCachesToken()
{
   /* End-to-end check that the GUI's login-on-401 flow has all the
    * pieces: an auth-required server rejects an unauthenticated
    * addRemoteRepository, loginToServer with the right credentials
    * caches the token, and a follow-up addRemoteRepository
    * succeeds because the cached token is picked up. */
   QStandardPaths::setTestModeEnabled(true);
   auto restoreStdPaths = qScopeGuard([] {
      QStandardPaths::setTestModeEnabled(false);
   });
   QString cfgRoot = QStandardPaths::writableLocation(
                         QStandardPaths::GenericConfigLocation);
   QFile::remove(cfgRoot + "/paperman-server/users.json");
   /* Also wipe any token left over from another test run. */
   QDir(cfgRoot + "/paperman").removeRecursively();

   {
      UserStore store;
      QVERIFY(store.addUser("alice", "letmein"));
   }

   QTemporaryDir serverDir;
   QVERIFY(serverDir.isValid());
   QString repoRoot = serverDir.path() + "/papers";
   QVERIFY(QDir().mkpath(repoRoot + "/banks"));

   const quint16 port = 9881;
   SearchServer server(repoRoot, port);
   QVERIFY(server.start());
   QTest::qWait(100);

   QUrl url(QString("http://localhost:%1").arg(port));

   /* Step 1: unauthenticated addRemoteRepository fails with an
    * error that the auth-detector recognises. */
   {
      Dirmodel m1;
      QString err;
      QVERIFY(!m1.addRemoteRepository(url, &err));
      QVERIFY2(err.contains("401")
                   || err.contains("authentication", Qt::CaseInsensitive)
                   || err.contains("credentials", Qt::CaseInsensitive),
               qPrintable(err));
   }

   /* Step 2: loginToServer with correct credentials succeeds and
    * caches the token. */
   {
      Dirmodel m2;
      QString err;
      QVERIFY2(m2.loginToServer(url, "alice", "letmein", &err),
               qPrintable(err));
   }

   /* Step 3: follow-up addRemoteRepository on a fresh Dirmodel
    * picks up the cached token and succeeds. */
   {
      Dirmodel m3;
      QString err;
      QVERIFY2(m3.addRemoteRepository(url, &err), qPrintable(err));
      QCOMPARE(m3.rowCount(QModelIndex()), 1);
   }

   /* Bad credentials are rejected. */
   {
      Dirmodel m4;
      QString err;
      QVERIFY(!m4.loginToServer(url, "alice", "wrong", &err));
      QVERIFY(!err.isEmpty());
   }

   server.stop();
}


void TestDirmodel::testAddFiles()
{
   Dirmodel *model;

   model = setupModel(true);

   QString main_path = _tempDir->path() + "/main";

   QModelIndex main = model->index(main_path);
   model->buildCache(main, 0);

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  - ofile|  - ofile2| + two|");

   Q_ASSERT(main.isValid());

   QString dst = _tempDir->path();

   touch(dst + "/main/one/newfile");

   // Refreshing 'a' should do nothing
   QModelIndex dir_a = model->index(main_path + "/one/a");
   model->refreshCacheFrom(dir_a, nullptr);

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  - ofile|  - ofile2| + two|");

   // Refreshing 'one' should update
   QModelIndex one = model->index(main_path + "/one");
   model->refreshCacheFrom(one, nullptr);

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  - newfile|  - ofile|  - ofile2| + two|");

   QDir dir;
   Q_ASSERT(dir.remove(dst + "/main/one/newfile"));

   // Refreshing 'two' should do nothing
   QModelIndex two = model->index(main_path + "/two");
   Q_ASSERT(two.isValid());
   model->refreshCacheFrom(two, nullptr);

   // Refreshing 'one' should update
   Q_ASSERT(one.isValid());
   model->refreshCacheFrom(one, nullptr);

   QCOMPARE(getPaperTree(main_path),
            " + one|  + a|  + b|  - ofile|  - ofile2| + two|");
}

void TestDirmodel::checkModel(const QAbstractItemModel *model,
                              const Dirmodel *dirmodel,
                              const QAbstractProxyModel *proxy)
{
   QStringList dirs{"one", "two", "three"};
   QModelIndex parent, ind;

   parent = QModelIndex();
//   qDebug() << model->data(parent, Qt::DisplayRole).toString();
   int rows = model->rowCount(parent);
   QCOMPARE(rows, 2);
   QCOMPARE(model->columnCount(parent), 1);
   QCOMPARE(model->parent(parent), QModelIndex());
   QCOMPARE(model->data(parent, Qt::DisplayRole).toString(), "");

   if (dirmodel) {
      QModelIndex src_ind = dirmodel->index(_tempDir->path() + "/main");
      Q_ASSERT(src_ind.isValid());
      if (proxy) {
         QModelIndex proxy_ind = proxy->mapFromSource(src_ind);
         QModelIndex src_ind2 = proxy->mapToSource(proxy_ind);
         QCOMPARE(src_ind2, src_ind);
      }
   }

   ind = model->index(0, 0, parent);
   QCOMPARE(ind.row(), 0);
   QCOMPARE(ind.column(), 0);
   QCOMPARE(ind.model(), model);
   QCOMPARE(ind.parent(), QModelIndex());

   QCOMPARE(model->data(ind, Qt::DisplayRole).toString(), "main");

   ind = model->index(1, 0, parent);
   QCOMPARE(model->data(ind, Qt::DisplayRole).toString(), "other");
   QCOMPARE(ind.row(), 1);
   QCOMPARE(ind.column(), 0);
   QCOMPARE(ind.model(), model);
/*  Use if needed
   ind = model->index(0, 0, parent);
   QModelIndex ind2 = model->index(0, 0, ind);
   if (dirmodel) {
      QCOMPARE(dirmodel->_map.size(), 1);
      QCOMPARE(dirmodel->_map.value(ind2).first, dirmodel->_item[0]);
   }
*/
   for (int i = 0; i < rows; i++) {
      ind = model->index(i, 0, parent);

      QCOMPARE(model->parent(ind), QModelIndex());
      QCOMPARE(ind.row(), i);
      QCOMPARE(ind.model(), model);
      int rows2 = model->rowCount(ind);
      QCOMPARE(rows2, i ? 1 : 2);
      for (int j = 0; j < rows2; j++) {
         QModelIndex ind2 = model->index(j, 0, ind);

         QString disp = model->data(ind2, Qt::DisplayRole).toString();

         QCOMPARE(disp, dirs[i * 2 + j]);
         QCOMPARE(model->parent(ind2), ind);
         QCOMPARE(ind2.row(), j);
         QCOMPARE(ind2.model(), model);
      }
   }
}

/**
 * @brief Set up a model suiotable for testing
 *
 * Thus creates a model with two top-level Diritems:
 *
 *    main/
 *    other/
 *
 * @return
 */
Dirmodel *TestDirmodel::setupModel(bool add_files)
{
   Dirmodel *model = new Dirmodel();

   auto path = setupRepo(add_files);

   QString newpath = path + "/main";
   model->addDir(newpath);
   newpath = path + "/other";
   model->addDir(newpath);

   return model;
}
