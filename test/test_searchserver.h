#ifndef TEST_SEARCHSERVER_H
#define TEST_SEARCHSERVER_H

#include <QObject>

#include "suite.h"
#include "../serverlog.h"

class SearchServer;

class TestSearchServer: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

    static constexpr quint16 PORT = 9876;

    struct Response {
        QString header;
        QByteArray body;

        bool ok() const { return header.contains("200 OK"); }
    };

private slots:
   void testServerStartStop();
   void testStatusEndpoint();

   //! /v1/status returns apiVersion + a stable serverId
   void testV1StatusEndpoint();

   //! POST /v1/auth/login + Authorization: Bearer flow
   void testV1AuthLogin();

   //! POST body that arrives in a separate TCP segment is still parsed
   void testPostBodySplitAcrossReads();

   //! a connection carries one request after another, until closed
   void testKeepAlive();

   //! /repos hides repos the bearer-authed user is not allowed to see
   void testReposFilteredByUser();

   //! a user who may not see the first repository cannot reach it by
   //! leaving out ?repo=
   void testFirstRepoNeedsAccess();

   //! a folder served as a repository of its own gives a user that folder
   //! alone, with changes told to the clients of both
   void testNestedRepo();

   //! users.json is written privately and whole, and a file which
   //! cannot be read leaves the users as they were
   void testUserStoreFile();

   //! A running server follows useradd, passwd and a broken users.json
   //! without a restart
   void testUsersFollowFile();

   //! A login survives a restart of the server, but not a change of
   //! password or the user being deleted; the token file holds no tokens
   void testLoginsSurviveRestart();

   //! A server told to read pages reads its repository's stacks in the
   //! background, says how far it has got, and reads a stack uploaded to
   //! it straight away
   void testServerReadsPages();

   //! the server records what is done to its stacks, and serves the record
   void testServerActivity();

   //! the server serves the desktop built for a browser, at /app/
   void testServesWebApp();

   //! the server keeps an index of the text on the pages of its stacks,
   //! up to date as they change, and clients can search it
   void testServerSearchesText();

   //! with a data folder the server keeps its indexes, caches and
   //! temporary files there, and nowhere else
   void testServerDataDir();

   //! a search's desk holds a remote repository's stacks, from several
   //! folders, and they work as in their own folders
   void testRemoteSearchDesk();

   //! a search for a stack's name on the server follows renames
   void testSearchNames();

   //! it finds what is on the disk, not in a .papertree, and finds a stack
   //! put there behind its back once it walks the repository again
   void testSearchNamesWalks();

   //! a repository, folder or stack can have any character in its name
   void testOddNames();

   //! the server lists a repository's folders, as a scan of them would
   void testListFolders();

   //! only to a user who may see the repository
   void testListFoldersNeedsAccess();

   //! the folders are kept, and listed again once old
   void testFolderListKept();

   //! a folder made while the folders are walked stays in the list
   void testFolderMadeWhileListing();

   //! the server makes a folder, but nothing hidden nor outside the repo
   void testMakeFolder();

   //! the server lists every stack, and says when they are the same
   void testStackList();

   //! a server which has not looked for its stacks says so, and looks
   void testStackListNotKnown();

   //! stacks are found by the words in their names, or by the most of them
   void testFindNames();

   //! a loose search gives each page, and makes the best of the words
   void testLooseSearch();

   //! stacks are found by the facts kept about them
   void testFindFacts();

   //! the server gives the text of some pages, reading any not read yet
   void testStackText();

   //! reading a page does not hold up others, nor the server stopping
   void testStackTextLater();

   //! the notes about the filing are kept with the papers
   void testGuide();

   //! a desktop answers questions from a server as it does from its own disk
   void testRemoteAskSource();

   //! it says what the server cannot do, and when it has gone
   void testRemoteAskSourceLimits();

   //! several changes are made to stacks on a server, and undone
   void testServerChanges();

   //! what cannot be done is left out, with the rest still done and undone
   void testServerChangesFail();

   //! all that is only for a user who may see the repository
   void testAskNeedsAccess();

   //! the desktop searches the text of a remote repository's stacks
   void testRemoteTextSearch();

   //! a remote stack can be converted, have some of its pages copied,
   //! be unfolded as a booklet, and be copied to the clipboard
   void testRemoteConvert();

   //! the desktop can ask a server to read a stack's pages next
   void testRemoteReadStack();

   //! the desktop refuses a server too old or too new for it, saying why
   void testServerTooOldOrNew();

   //! the server lists how many pages each stack has
   void testBrowsePageCount();
   //! a listing gives the titles of a stack's pages, once it is read
   void testBrowsePageTitles();
   void testDeskLayout();
   void testServerKeepsLayout();
   void testLayoutMoves();

   //! a remote stack shows its page controls, and the page it is turned
   //! to, before any of it is fetched
   void testRemotePageControls();

   //! the preview leaves remote pages to arrive rather than spinning
   void testRemotePagesAwaited();

   //! a server named by its host and port is found by asking it
   void testProbe();

   //! End-to-end: RemoteBackend login + listRepositories + browseDirectory
   void testRemoteBackendEndToEnd();

   //! Dead server surfaces an error within the request timeout
   void testRemoteBackendTimeout();

   //! RemoteBackend::fetchThumbnail round-trips a JPEG from the server
   void testRemoteBackendThumbnail();

   //! BackendStats accumulates bytes across requests
   void testBackendStatsAccumulates();

   //! a thumbnail which cannot go in the cache still comes, and says why
   void testCacheWriteFails();

   //! a thumbnail still being written to the cache is had from it
   void testCacheWhileWriting();

   //! BackendStats follows each request, the event streams and failures
   void testBackendStatsTracks();

   //! Thumbnail rendered locally via File::getImage matches the JPEG
   //! the server returns from /thumbnail — pinned so the remote
   //! display can't silently diverge from the local one.
   void testThumbnailMatchesLocalRender();
   void testChangeWaitsForThumbnail();
   void testRepoKnowsThumbnails();


   void testSearchEndpoint();
   void testListEndpoint();
   void testInvalidEndpoint();
   void testMissingSearchParameter();
   void testReposEndpoint();
   void testSearchWithRepo();
   void testFileEndpoint();

   //! Whole-file downloads carry an ETag; If-None-Match revalidates
   void testFileEtag();

   //! RemoteBackend caches whole files on disk and revalidates them
   void testRemoteFileCache();
   void testFilePageCount();
   void testFilePageExtract();
   void testLargePdfProgressive();
   void testLargeMaxProgressive();
   void testMaxPageJpegCompression();

   //! a .max page kept as a JPEG goes into the server's PDFs as it is
   void testMaxPageJpegKept();
   void testTransformEndpoint();
   void testCropEndpoint();
   void testCropEndpointErrors();
   //! with "whole", /crop shows a part of the whole page, more than
   //! before or all of it, and the status lists "recrop"
   void testCropEndpointWhole();
   void testDesktopRemoteCrop();
   void testDesktopRemoteCover();
   void testTransformEndpointErrors();
   void testRemoteBackendTransform();
   void testDesktopRemoteTransform();

   //! Opening a remote stack fetches the file and renders real pages
   void testDesktopRemoteOpenStack();

   //! Rename/move/delete/page-rename endpoints mutate server files
   //! a stack is moved though something has it open for a moment
   void testMoveWhileOpen();
   void testMutationEndpoints();

   //! Desktop rename/trash/delete of remote stacks, with undo
   void testDesktopRemoteSimpleOps();

   //! Annotation updates on a remote stack reach the server, with undo
   void testDesktopRemoteAnnotations();

   //! Page delete/unstack/duplicate of remote stacks, with undo
   void testDesktopRemoteStructuralOps();

   //! Scanning into a remote desk uploads the stack on confirm
   void testDesktopRemoteScan();

   //! Another client's change arrives on the event stream
   void testRemoteEvents();

   //! Stack positions are shared through the server's desk file
   void testDesktopRemoteSharedPositions();
   void testDesktopsShareLayout();

   //! OCR of a remote stack runs on the server and stores the text
   void testRemoteOcr();

   //! The text with a stack's details has the words read from each page
   void testInfoTextHasWords();

   //! A stack can be fetched a page at a time: /info into info.json
   //! and /pages/N into page-N.max, which a sparse Filemax then reads
   void testRemotePageFetch();

   //! A PDF comes a page at a time too, each page drawn by the server
   void testRemotePdfPages();

   //! The desktop fetches a remote stack's structure first and each
   //! page only when the view asks for it; the whole file never comes
   void testDesktopRemotePages();

   //! OCR of a remote .max stack keeps the page's words with the page
   void testRemoteOcrMax();

   //! the PDFs the server makes have the pages' words as searchable text
   void testPdfTextLayer();

private:
   // HTTP GET returning split header and body
   Response get(const QString &path, int timeoutMs = 5000);

   // HTTP GET with an Authorization: Bearer header
   Response getWithBearer(const QString &path, const QString &token,
                          int timeoutMs = 5000);

   // HTTP POST with a JSON body
   Response postJson(const QString &path, const QByteArray &body,
                     int timeoutMs = 5000);

   // Helper to create test files
   void createTestFiles(const QString& path);

   // Clear all on-disk caches so results are deterministic
   void clearCaches();

   // Copy a test file into a directory and return its size
   qint64 copyTestFile(const QString &fileName, const QString &destDir);

   // Fetch a page, verify 200/PDF response, and check the log
   void verifyPageFetch(ServerLog &slog, const QString &fileName,
                        int page, ServerLog::Action expectedAction,
                        qint64 *bodySize = nullptr,
                        int timeoutMs = 10000);
};

#endif // TEST_SEARCHSERVER_H
