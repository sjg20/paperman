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
/*
   Project:    Paperman
   File:       searchserver.h
   Started:    2025

   This file implements a simple HTTP server that provides search functionality
   for the paper repository. It exposes REST endpoints to search for files/stacks.
*/

#ifndef __searchserver_h
#define __searchserver_h

#include "activitylog.h"
#include "asktools.h"
#include "backend.h"
#include "cachedfile.h"
#include "localbackend.h"
#include "repoindex.h"
#include "reporeader.h"
#include "tokenstore.h"
#include "userstore.h"

#include <atomic>
#include <memory>

#include <QSet>
#include <QPointer>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThreadPool>
#include <QString>
#include <QStringList>
#include <QBitArray>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QDateTime>
#include <QFileInfo>
#include <QProcess>

#include "serverlog.h"

/**
 * Tracks an in-flight Ghostscript page extraction.
 *
 * When a client requests a single page from a multi-page PDF,
 * the server spawns a Ghostscript process to extract it.  A
 * PendingExtraction records everything needed to deliver the
 * result once the process finishes.
 *
 * Multiple clients may request the same page while an
 * extraction is already running.  Rather than spawning a
 * duplicate process, subsequent clients are appended to
 * @c waiters so they all receive the response when the single
 * extraction completes.  If a client disconnects while
 * waiting, it is removed from @c waiters (the extraction
 * itself continues so the result is cached).
 *
 * Instances are stored in SearchServer::_pendingExtractions,
 * keyed by the cache path (@c outputPath) of the extracted
 * page.
 */
struct PendingExtraction {
    QProcess *process;          //!< Ghostscript process extracting the page
    QString outputPath;         //!< Dest path for extracted single-page PDF
    QString filePath;           //!< Source document (for logging)
    int page;                   //!< 1-based page number (for logging)
    QList<QTcpSocket *> waiters; //!< Clients waiting
};

/**
 * Versioned HTTP API: clients should check /v1/status to see what the
 * server supports before relying on any v1 endpoint. Bump this when the
 * wire format changes.
 */
#define PAPERMAN_API_VERSION "1"

/**
 * Simple HTTP server for searching paper repository
 */
class SearchServer : public QTcpServer
{
    Q_OBJECT
    friend class TestSearchServer;

public:
    /** How thumbnails are made, raised when they change, so that one made
     *  before is not given out, nor kept by a client */
    static constexpr int kThumbnailVersion = 2;

    /**
     * Constructor
     * @param rootPath   Root path of the paper repository (single path)
     * @param port       Port to listen on (default 8080)
     * @param parent     Parent QObject
     * @param skipCache  Skip building file cache at startup
     */
    explicit SearchServer(const QString &rootPath, quint16 port = 8080,
                         QObject *parent = nullptr,
                         bool skipCache = false);

    /**
     * Constructor for multiple repositories
     *
     * A repository may be a folder within another, so that a user can be
     * given that folder alone (see UserStore::setRepos()). Its papers are
     * then in both, and a change made through either is told to the
     * clients of both
     *
     * @param rootPaths List of root paths to paper repositories
     * @param port      Port to listen on (default 8080)
     * @param parent    Parent QObject
     * @param skipCache Skip building file cache at startup
     */
    explicit SearchServer(const QStringList &rootPaths, quint16 port = 8080,
                         QObject *parent = nullptr, bool skipCache = false);

    virtual ~SearchServer();

    /**
     * Start the server
     * @return true if started successfully, false otherwise
     */
    bool start();

    /** Get ready to serve, as start() does once it is listening: read the
     *  page counts, start the text index and the page readers, list the
     *  folders and walk the stacks.  A server given its connections by
     *  another, through takeConnection(), calls this instead of start() */
    void prepare();

    /** Serve a connection which another server accepted
     *  @param socketDescriptor  the connection, which this now owns */
    void takeConnection(qintptr socketDescriptor)
        { incomingConnection(socketDescriptor); }

    //! the number of connections open, including event streams
    int clientCount() const { return _clients.size(); }

    /** the time since the server was last asked for anything but an
     *  event stream, or since it was made, in milliseconds */
    qint64 msSinceRequest() const { return _lastRequest.elapsed(); }

    /** Refuse an upload which would take a repository over @p bytes in
     *  all; 0, at first, sets no limit */
    void setMaxRepoBytes(qint64 bytes) { _maxRepoBytes = bytes; }

    //! what GET /v1/status answers
    QJsonObject statusObject() const;

    /**
     * Load the persistent server ID (a UUID) from disk, or create one on
     * first run. The ID lives in ~/.config/paperman-server/server-id and is
     * returned to clients via /v1/status so they can key their local caches
     * on it.
     */
    static QString loadOrCreateServerId();

    /** What a client can rely on beyond the base API, as /v1/status
     *  lists it, for a server with the web build, a text index and a page
     *  reader, or not */
    static QJsonArray features(bool web, bool textSearch, bool readPages);

    /** Keep users and logins in these files rather than the usual ones,
     *  as a server does which serves one customer's papers.  Call it
     *  before the server starts */
    void useAccounts(const QString &usersPath, const QString &tokensPath);

    //! the size of the files in @p dir and below, in bytes
    static qint64 folderBytes(const QString &dir);

    /** Keep the server's own files in @p dir rather than in the usual
     *  places: the text indexes and notes of pages read go in index/, the
     *  page, thumbnail and conversion caches in cache/, and every
     *  temporary file in tmp/, by pointing TMPDIR there.  This keeps
     *  everything the server learns about the pages in one folder, which
     *  can be on an encrypted filesystem with the repositories.  Call it
     *  before the server starts; an empty @p dir puts things back */
    static void setDataDir(const QString &dir);

    //! the folder given to setDataDir(), or empty if none
    static QString dataDir();

    /** Remove what the server keeps on this machine about a repository,
     *  its text index and its note of the pages read, once the
     *  repository has gone and no server is serving it */
    static void removeDataFiles(const QString &root);

    /**
     * Stop the server
     */
    void stop();

    /**
     * Get how many clients have an event stream open, so that one can
     * tell when a new stream is in place to hear a change
     */
    int eventClientCount() const { return _eventClients.size(); }

    /**
     * Get the port the server is listening on
     */
    quint16 port() const { return _port; }

    /**
     * Check if server is running
     */
    bool isRunning() const { return isListening(); }

    /**
     * Get list of repository paths
     */
    QStringList repositories() const { return _rootPaths; }

    /** Read the pages of every stack in the repositories in the
     *  background, @p workers stacks at a time, keeping the words with
     *  the pages (see RepoReader).  0, the default, reads nothing.  Call
     *  before start(); @p engine replaces tesseract, for testing. */
    void setReadPages(int workers,
                      const RepoReader::Engine &engine = RepoReader::Engine())
    {
        _readWorkers = workers;
        _readEngine = engine;
    }

    /** Keep an index of the text on the pages of every stack in the
     *  repositories, so that clients can search it (see RepoIndex).
     *  Call before start() */
    void setTextIndex(bool on) { _textIndex = on; }

    /** Serve the desktop built for a browser from a directory, under
     *  /app/, with the headers such a page needs. It can then use this
     *  server as the site it came from. Call before start()
     *
     *  @param dir  the directory holding paperman.html and the files
     *              beside it; empty to serve none */
    void setWebDir(const QString &dir) { _webDir = dir; }

    /** Build the reply to GET /app/...: a file of the desktop built for a
     *  browser, from @p webDir
     *  @param gzip  true if the browser takes a reply compressed by gzip */
    static QByteArray webReply(const QString &webDir, const QString &path,
                               bool gzip);

    /** Close a client's connection once it has been idle for @p ms,
     *  between requests or before the first; 30 seconds by default */
    void setIdleTimeout(int ms) { _idleMs = ms; }

    /** List a repository's folders again, in the background, once the
     *  list is older than @p ms; a minute by default */
    void setFolderListAge(int ms) { _folderListMs = ms; }

    /** Walk the repositories for their stacks every @p ms, in the
     *  background, to find any put there other than through this server;
     *  ten minutes by default, and never if 0.  Call before start() */
    void setStackWalk(int ms) { _stackWalkMs = ms; }

protected:
    /**
     * Handle incoming connections
     */
    void incomingConnection(qintptr socketDescriptor) override;

private slots:
    /**
     * Handle client disconnection
     */
    void onClientDisconnected();

    /**
     * Read data from client
     */
    void onReadyRead();

    /**
     * Handle completion of an async Ghostscript page extraction
     */
    void onExtractionFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    /**
     * Parse HTTP request
     * @param request  Raw HTTP request
     * @param method   Returns HTTP method (GET, POST, etc.)
     * @param path     Returns request path
     * @param params   Returns query parameters
     */
    void parseRequest(const QString &request, QString &method,
                     QString &path, QHash<QString, QString> &params);

    /**
     * Handle a request
     * @param method   HTTP method
     * @param path     Request path
     * @param params   Query parameters
     * @param client   Client socket (needed for async responses)
     * @return HTTP response, or empty QByteArray if the response is deferred
     */
    QByteArray handleRequest(const QString &method, const QString &path,
                            const QHash<QString, QString> &params,
                            QTcpSocket *client = nullptr);

    /**
     * Handle POST /v1/auth/login.  Body is JSON {user, password}.
     * Returns 200 with {token, expiry, user} on success, 401/400
     * otherwise.
     */
    QByteArray handleAuthLogin(const QHash<QString, QString> &params);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/transform
     *
     * Rotates or flips a page (or every page) of a stack on disk by
     * calling File::transformPage().  The body is JSON {page, op} where
     * page is 1-based (a value below 1 means every page) and op is one
     * of rotate90/rotate180/rotate270/hflip/vflip.
     *
     * @param path        The full request path (carries repo and stack)
     * @param params      Parsed request parameters (incl. __body__)
     * @param authedUser  The authenticated user, or empty for API-key auth
     * @return HTTP response, 200 with {success:true} on success
     */
    QByteArray handleTransform(const QString &path,
                               const QHash<QString, QString> &params,
                               const QString &authedUser);

    /** POST /v1/repos/R/stacks/P/crop
     *
     * Body {page, area}.  Crops a page (or every page, if page is
     * absent) to area, which is [left, top, width, height] as
     * proportions of the page; without one, each page is fitted to its
     * content.  Returns {undoId}, an opaque token for uncrop.
     */
    QByteArray handleCrop(const QString &path,
                          const QHash<QString, QString> &params,
                          const QString &authedUser);

    /** POST /v1/repos/R/stacks/P/uncrop
     *
     * Body {undoId}.  Puts back the pages changed by the matching crop.
     */
    QByteArray handleUncrop(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /** Target of a per-stack mutation URL. */
    struct StackTarget {
        QString repoName;   //!< repository basename
        QString filePath;   //!< path relative to the repository root
        QString repoPath;   //!< absolute repository root
        QString fullPath;   //!< absolute path of the stack's file
    };

    /**
     * Split a /v1/repos/{repo}/stacks/{path}{verb} URL into repo and
     * stack path.  @p verb is the trailing part including its leading
     * slash (e.g. "/rename").  Returns false if the URL is malformed.
     */
    /** GET /v1/repos/{repo}/stacks/{path}/info - the stack's structure
     *  (page count and per-page size, depth and title) without any
     *  pixels, so a client can lay out the pages before fetching any of
     *  them. */
    QByteArray handleStackInfo(const QString &path,
                               const QHash<QString, QString> &params,
                               const QString &authedUser);

    /** GET /v1/repos/{repo}/stacks/{path}/pages/{n} - one page of a
     *  stack as a max file holding just that page, so the client
     *  fetches only the pages it shows. */
    QByteArray handleStackPage(const QString &path,
                               const QHash<QString, QString> &params,
                               const QString &authedUser);

    /** Write a max file holding just page @p page of the stack at
     *  @p stackPath, returning its pathname (empty on failure).  The
     *  caller removes the file once it has been sent. */
    QString extractPageFile(const QString &stackPath, int page,
                            bool *pastEnd = nullptr);

    static bool splitStackUrl(const QString &path, const QString &verb,
                              QString *repoName, QString *filePath);

    /**
     * Validate a stack target: path traversal, the per-user repo
     * allowlist and repository existence; when @p mustExist is true
     * the file itself must exist too.
     *
     * @return empty QByteArray on success (out filled in), or the
     * HTTP error response to send
     */
    QByteArray resolveStackTarget(const QString &repoName,
                                  const QString &filePath,
                                  const QString &authedUser,
                                  StackTarget &out, bool mustExist = true);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/rename
     *
     * Body {newName, autoRename}.  Renames the file within its
     * directory; with autoRename a colliding name gets _1, _2...
     * appended.  Returns {success, name} with the final name.
     */
    QByteArray handleRename(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/move
     *
     * Body {destDir, copy}.  Moves (or copies) the file to another
     * directory in the same repository; destDir is repo-relative and
     * "" means the root.  The trash directory is created on demand;
     * any other destination must exist.  A name collision appends
     * _move_1 etc.  Returns {success, name} with the final name.
     */
    QByteArray handleMove(const QString &path,
                          const QHash<QString, QString> &params,
                          const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/delete
     *
     * Removes the file outright (no trash).
     */
    QByteArray handleDelete(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/pages/{n}/rename
     *
     * Body {newName}.  Renames a page within the stack via the File
     * classes; n is 1-based.
     */
    QByteArray handleRenamePage(const QString &path,
                                const QHash<QString, QString> &params,
                                const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/pages/{n}/ocr
     *
     * Renders 1-based page n, runs the OCR engine over it, stores the
     * text in the stack's ocr annotation and returns {text}.  501 if
     * no OCR engine is available on the server.
     */
    QByteArray handleOcrPage(const QString &path,
                             const QHash<QString, QString> &params,
                             const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/annotations
     *
     * Body is a JSON object with any subset of author/title/keywords/
     * notes/ocr; the named fields are written into the stack's
     * annotation block via the File classes.
     */
    QByteArray handleUpdateAnnot(const QString &path,
                                 const QHash<QString, QString> &params,
                                 const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/pages/delete
     *
     * Body {pages:[n,...]} with 1-based page numbers.  Removes the
     * pages from the stack and stores the recovery data server-side,
     * returning {undoId} as an opaque token for pages/undelete.
     */
    QByteArray handleDeletePages(const QString &path,
                                 const QHash<QString, QString> &params,
                                 const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/pages/undelete
     *
     * Body {undoId}.  Restores the pages removed by the matching
     * pages/delete call.  An unknown or already-redeemed id is 410
     * Gone; the recovery data does not survive a server restart.
     */
    QByteArray handleUndeletePages(const QString &path,
                                   const QHash<QString, QString> &params,
                                   const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/unstack
     *
     * Body {pagenum, pagecount, remove, newName}.  Copies @c pagecount
     * pages starting at 1-based @c pagenum into a new stack in the
     * same directory (named newName, made unique), removing them from
     * the source when @c remove is set.  Returns {name}.
     */
    QByteArray handleUnstack(const QString &path,
                             const QHash<QString, QString> &params,
                             const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/stack
     *
     * Body {sources:[path,...], insertPage}.  Appends the pages of
     * each source stack into the target at 1-based insertPage (or the
     * end), deleting the source files.  All stacks must be the same
     * type.
     */
    QByteArray handleStack(const QString &path,
                           const QHash<QString, QString> &params,
                           const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/upload
     *
     * The raw request body is the whole file's bytes (e.g. a stack
     * scanned on a client).  Writes it at {path}; a name clash gets a
     * fresh name.  Returns {name, etag} so the caller can label its
     * cached copy as current.
     */
    QByteArray handleUpload(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /** Make a stack of another type, or of some of the pages, from a
     *  stack, beside it, named after it with _copy; for /duplicate */
    QByteArray convertStack(const StackTarget &target,
                            const QString &typeName, int oddEven,
                            const QHash<QString, QString> &params);

    /**
     * POST /v1/repos/{repo}/stacks/{path}/unfold
     *
     * Unfold a booklet into a new .max stack beside it, each page split
     * into two in reading order.  Returns {name}.
     */
    QByteArray handleUnfold(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /**
     * Handle POST /v1/repos/{repo}/stacks/{path}/duplicate
     *
     * Body {} copies the stack's file within its directory under a fresh
     * name; {type, oddEven} makes a stack of that type ("pdf", "max",
     * "jpeg"), of the odd (1), even (2) or all (3) pages, beside it (see
     * convertStack()).  Returns {name}.
     */
    /**
     * POST /v1/repos/{repo}/stacks/{path}/read
     *
     * Ask the background reader to read the pages of a stack which have
     * not been read, before the other stacks.  Returns 202 at once;
     * 501 when the server does not read pages.
     */
    QByteArray handleRead(const QString &path,
                          const QHash<QString, QString> &params,
                          const QString &authedUser);

    QByteArray handleDuplicate(const QString &path,
                               const QHash<QString, QString> &params,
                               const QString &authedUser);

    /** Name of the shared trash directory within a repository. */
    static const char *trashDirName() { return ".maxview-trash"; }

    /** Find a filename not present in @p dir by appending _1, _2...
     *  to @p base.  Returns base+ext unchanged if that is free. */
    static QString uniqueNameIn(const QString &dir, const QString &base,
                                const QString &ext);

    /**
     * Search for files matching a pattern
     * @param repoPath    Repository root path
     * @param searchPath  Directory to search in (relative to root)
     * @param pattern     Search pattern (partial filename match)
     * @param recursive   Search subdirectories
     * @return JSON response with results
     */
    QString searchFiles(const QString &repoPath, const QString &searchPath,
                       const QString &pattern, bool recursive);

    /**
     * Get file list for a directory
     * @param repoPath Repository root path
     * @param dirPath  Directory path (relative to root)
     * @return JSON response with file list
     */
    QString listFiles(const QString &repoPath, const QString &dirPath);

    /**
     * Get list of all repositories.
     *
     * @param user  If non-empty, restrict the list to repositories the
     *              named user is permitted to see (per the UserStore
     *              allowlist).  Empty means "no per-user filter", as
     *              used for API-key callers and pre-auth callers.
     * @return JSON response with repository list
     */
    QString listRepositories(const QString &user = QString());

    /**
     * Get file content
     * @param repoPath       Repository root path
     * @param filePath       File path (relative to repository root)
     * @param type           Output type ("original" or "pdf")
     * @param page           Extract single page (0 = return whole file)
     * @param wantPageCount  Return page count as JSON instead of file data
     * @param client         Client socket (needed for async PDF extraction)
     * @param ifNoneMatch    Client's If-None-Match header; when it matches
     *                       the file's current ETag a whole-file request
     *                       returns 304 with no body
     * @return HTTP response, or empty QByteArray if the response is deferred
     */
    QByteArray getFile(const QString &repoPath, const QString &filePath,
                       const QString &type = "original", int page = 0,
                       bool wantPageCount = false,
                       QTcpSocket *client = nullptr,
                       const QString &ifNoneMatch = QString());

    /** ETag for a file: its size and mtime, quoted.  Any change the
     *  server can observe changes the tag. */
    static QString fileEtag(const QFileInfo &info);

    /**
     * Convert a non-PDF file to PDF, caching the result
     * @param fullPath Absolute path to the source file
     * @param client If non-null, abort when this client disconnects
     * @return Path to cached PDF, or empty string on failure
     */
    QString convertToPdf(const QString &fullPath,
                         QTcpSocket *client = nullptr);

    /**
     * Get page count of a non-PDF file using the File class
     * @param fullPath Absolute path to the source file
     * @return Number of pages, or -1 on failure
     */
    int getFilePageCount(const QString &fullPath);

    /**
     * Convert a single page of a non-PDF file to PDF using the File class
     * @param fullPath  Absolute path to the source file
     * @param page      Page number (1-based)
     * @param fileInfo  QFileInfo for the source file (used for mtime)
     * @return Path to cached single-page PDF, or empty string on failure
     */
    QString convertPageWithFile(const QString &fullPath, int page,
                                const QFileInfo &fileInfo);

    /**
     * Get page count of a PDF file using pdfinfo
     * @param pdfPath Path to PDF file
     * @return Number of pages, or -1 on failure
     */
    int getPdfPageCount(const QString &pdfPath);

    /**
     * Extract a single page from a PDF using pdftocairo (synchronous)
     * @param pdfPath    Path to source PDF file
     * @param page       Page number (1-based)
     * @param outputPath Output path for single-page PDF
     * @return true if successful
     */
    bool extractPdfPage(const QString &pdfPath, int page,
                        const QString &outputPath);

    /**
     * Launch an async Ghostscript extraction for a PDF page
     * @param pdfPath    Absolute path to source PDF
     * @param page       Page number (1-based)
     * @param outputPath Cache path for extracted page
     * @param filePath   Relative file path (for logging)
     * @param client     Client socket awaiting the result
     */
    void startAsyncExtraction(const QString &pdfPath, int page,
                              const QString &outputPath,
                              const QString &filePath,
                              QTcpSocket *client);

    /**
     * Build JSON response
     * @param success  Whether the operation was successful
     * @param data     Data to include in response
     * @param error    Error message (if any)
     * @return JSON string
     */
    QString buildJsonResponse(bool success, const QString &data,
                             const QString &error = QString());

    /**
     * Build HTTP response
     * @param statusCode  HTTP status code
     * @param statusText  HTTP status text
     * @param contentType Content type
     * @param body        Response body
     * @return Full HTTP response (binary safe)
     */
    QByteArray buildHttpResponse(int statusCode, const QString &statusText,
                                const QString &contentType, const QString &body);

    /**
     * Build HTTP response with binary body
     * @param statusCode  HTTP status code
     * @param statusText  HTTP status text
     * @param contentType Content type
     * @param body        Response body (binary)
     * @return Full HTTP response (binary safe)
     */
    QByteArray buildHttpResponse(int statusCode, const QString &statusText,
                                const QString &contentType, const QByteArray &body);

    /**
     * Handle each whole request waiting on a client's connection, one at
     * a time: a request which arrives while the one before is still being
     * answered waits for it
     *
     * @param client  Client socket to read from
     */
    void processRequests(QTcpSocket *client);

    /**
     * Send a whole reply to a client, then keep its connection for the
     * next request, if the request allows that and the reply says how
     * long it is, or close it
     *
     * @param client    Client socket to write to
     * @param response  Whole HTTP response, without a Connection header
     */
    void sendReply(QTcpSocket *client, QByteArray response);

    /**
     * Finish a reply already written to a client: keep its connection for
     * the next request, or close it
     *
     * @param client  Client socket
     * @param keep    true to keep the connection
     */
    void endReply(QTcpSocket *client, bool keep);

    /**
     * Stream a file to a client socket with HTTP headers.
     *
     * Writes headers first, then streams the file in 512 KB chunks
     * to avoid buffering the entire file in memory.
     *
     * @param filePath    Path to the file to send
     * @param contentType MIME type for the Content-Type header
     * @param client      Client socket to write to
     * @param etag        ETag header value to send (omitted if empty)
     */
    void streamFile(const QString &filePath,
                    const QString &contentType,
                    QTcpSocket *client,
                    const QString &etag = QString());

    /**
     * URL decode a string
     */
    QString urlDecode(const QString &str);

    /**
     * Validate API key for authentication
     * @param token API key to validate
     * @return true if valid, false otherwise
     */
    bool validateApiKey(const QString &token);

    /**
     * Check if authentication is enabled
     * @return true if API key is configured
     */
    bool isAuthEnabled();

    /** Where the thumbnail of @p page of the file @p filePath, within the
     *  repository at @p repoPath, of @p size is kept once made */
    QString thumbnailPath(const QString &repoPath, const QString &filePath,
                          int page, const QString &size);

    /**
     * Make a thumbnail of a page of a file.  This touches nothing of the
     * server, so can be done on another thread
     * @param fullPath the file
     * @param page Page number, from 1
     * @param size Thumbnail size (small, medium, large, or pixels)
     * @param outPath where to write the thumbnail
     * @return true if it was made
     */
    static bool makeThumbnail(const QString &fullPath, int page,
                              const QString &size, const QString &outPath);

    /** Make a thumbnail, as makeThumbnail(), in the background, then send
     *  it to @p client, along with any other client which asks for it
     *  meanwhile */
    void makeThumbnailLater(const QString &fullPath, const QString &filePath,
                            int page, const QString &size,
                            const QString &thumbPath, QTcpSocket *client);

    /** The reply giving the thumbnail made at @p thumbPath */
    QByteArray thumbnailReply(const QString &thumbPath);

    /** True if the request for @p path changes a stack from which a
     *  thumbnail is being made, so must wait until it is made */
    bool waitsForThumbnail(const QString &path);

    /** Handle the requests which were waiting for thumbnails, as far as
     *  those are made */
    void runWaitingForThumbnails();

    /**
     * Get thumbnail pixel size from size string
     * @param size Size string (small, medium, large)
     * @return Pixel dimension for thumbnail
     */
    static int getThumbnailSize(const QString &size);

    /**
     * Extract thumbnail from PDF using pdftocairo
     * @param pdfPath Path to PDF file
     * @param page Page number
     * @param size Pixel size for thumbnail
     * @param outputPath Output path for thumbnail
     * @return true if successful
     */
    static bool extractPdfThumbnail(const QString &pdfPath, int page,
                                    int size, const QString &outputPath);

    /**
     * Clean old thumbnails from cache
     */
    void cleanThumbnailCache();

public:
    ServerLog _log;         //!< Request log

private:

    QString _rootPath;      //!< Root path of paper repository (deprecated, use _rootPaths)
    QStringList _rootPaths; //!< List of root paths of paper repositories
    quint16 _port;          //!< Port to listen on
    QString _serverId;      //!< Stable per-server UUID, persisted across runs
    QList<QTcpSocket*> _clients;  //!< Connected clients
    QString _apiKey;        //!< API key for authentication (from PAPERMAN_API_KEY env var)
    UserStore _users;       //!< Per-user account store
    int _readWorkers = 0;            //!< see setReadPages()
    RepoReader::Engine _readEngine;
    QHash<QString, RepoReader *> _readers;  //!< by repository name

    bool _textIndex = false;         //!< see setTextIndex()
    QString _webDir;                 //!< see setWebDir()
    qint64 _maxRepoBytes = 0;        //!< see setMaxRepoBytes()
    QElapsedTimer _lastRequest;      //!< see msSinceRequest()
    //! whose doing the request being handled is, for the record of activity
    Activity::e_who _who = Activity::W_user;
    int _idleMs = 30000;             //!< see setIdleTimeout()
    int _folderListMs = 60000;       //!< see setFolderListAge()
    int _stackWalkMs = 600000;       //!< see setStackWalk()
    QSet<QString> _walking;          //!< repositories being walked
    //! stacks changed through this server during each repository's walk
    QHash<QString, QSet<QString>> _touchedWhileWalking;

    /** Walk the repository at @p root for its stacks on a worker thread,
     *  and take what it finds as the stacks to search */
    void walkStacksLater(const QString &root);

    //! the folders of a repository, for GET /v1/repos/{repo}/folders
    struct FolderList {
        QJsonArray folders;
        QElapsedTimer age;           //!< since listed; invalid until then
        bool listing = false;        //!< a listing is under way
        QList<QPointer<QTcpSocket>> waiters;  //!< clients waiting for one
        /** folders made while a listing is under way, which it may have
            missed */
        QStringList madeWhileListing;
    };

    /** Keep the folders a listing of @p repoName found, with those made
        while it was under way, and answer the clients waiting for them */
    void foldersListed(const QString &repoName, const QJsonArray &folders);
    QHash<QString, FolderList> _folderLists;  //!< by repository name

    //! clients waiting for each thumbnail being made, by where it goes
    QHash<QString, QList<QPointer<QTcpSocket>>> _thumbnailWaiters;

    //! how many thumbnails are being made from each file, by its path
    QHash<QString, int> _thumbnailFiles;

    //! a request waiting for a thumbnail to be made before it is handled
    struct Waiting {
        QPointer<QTcpSocket> client;
        QString method;
        QString path;
        QHash<QString, QString> params;
    };
    QList<Waiting> _waitingForThumbnails;

    /** List the folders of @p repoName, at @p root, on a worker thread,
     *  since walking them can take a while; then answer any waiting */
    void listFoldersLater(const QString &repoName, const QString &root);

    QHash<QString, RepoIndex *> _indexes;   //!< by repository name
    QThreadPool _textPool;           //!< reads pages, for handleStackText()
    //! set to have it stop at the page it is on
    std::shared_ptr<std::atomic_bool> _textStop
        = std::make_shared<std::atomic_bool>(false);

    /** Start a reader for each repository, if asked to */
    void startReaders();

    /** Start an index for each repository, if asked to */
    void startIndexes();

    /** Path to a file of the server's own about a repository, on this
     *  computer's disk, e.g. "read" gives read-<name>-<hash>.db */
    static QString dataFile(const QString &kind, const QString &root);

    /** A stack (repo-relative path) has changed, arrived or gone: have
     *  it read and indexed again */
    void touchStack(const QString &repoName, const QString &relPath);

    /** A stack (repo-relative path) has arrived or gone: place it after
     *  the others in its folder's layout, or drop it from there */
    void layoutStack(const QString &repoName, const QString &relPath);

    /** A stack (repo-relative path) is renamed to @p name in the same
     *  folder: keep it where it is in the folder's layout */
    void layoutRename(const QString &repoName, const QString &relPath,
                      const QString &name);

    /** POST /v1/repos/{repo}/layout: put the stacks a client names where
     *  it says in a folder's layout, leaving the others where they are */
    QByteArray handleLayout(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /** Send @p frame to each client following changes to @p repoName */
    void sendEvent(const QString &repoName, const QByteArray &frame);

    /** The other repositories which one is within, or which are within
     *  it, so that a change in one is a change in each of them */
    QStringList nestedWith(const QString &repoName) const;

    /** True if the repository at @p root is within another, so that it is
     *  only listed to a user given it by name */
    bool isNested(const QString &root) const;

    /** A path in one repository as a path in another, e.g.
     *  "letters/a.max" in "acme" is "work/acme/letters/a.max"
     *  in the repository holding it
     *
     *  @param from     Name of the repository @p relPath is in
     *  @param to       Name of the repository wanted
     *  @param relPath  Path within @p from, empty for its top
     *  @param inside   Returns false if it is not within @p to
     *  @return the path within @p to, empty for its top */
    QString pathIn(const QString &from, const QString &to,
                   const QString &relPath, bool *inside) const;

    /** Tell the clients of the repositories nested with @p repoName of a
     *  change to a stack, as notifyStackEvent() does for its own: one
     *  moved into or out of another is arriving or going there */
    void relayStackEvent(const QString &repoName, const QString &op,
                         const QString &path, const QString &newPath,
                         const QString &name, const QString &clientId);

    /** Send a stackChanged event to the clients of @p repoName */
    void sendStackEvent(const QString &repoName, const QString &op,
                        const QString &path, const QString &name,
                        const QString &clientId);

    /** GET /v1/repos/{repo}/folders: every folder in the repository, by
     *  its path within it, for a client to find one by name */
    QByteArray handleFolders(const QString &path, const QString &authedUser,
                             QTcpSocket *client);

    /** POST /v1/repos/{repo}/folders: make a folder, with any above it
     *  which are missing, from JSON {path} */
    QByteArray handleMakeFolder(const QString &path,
                                const QHash<QString, QString> &params,
                                const QString &authedUser);

    /** GET /v1/repos/{repo}/search: the stacks with some text on a page */
    QByteArray handleTextSearch(const QString &path,
                                const QHash<QString, QString> &params,
                                const QString &authedUser);

    /** Find the repository which a request is about
     *
     *  @param path        The path asked for, /v1/repos/{repo}{verb}
     *  @param verb        What comes after the repository's name
     *  @param authedUser  Who is asking, empty if anyone may
     *  @param repoName    Returns the repository's name
     *  @param root        Returns its top directory
     *  @param fail        Returns the reply if it cannot be used
     *  @return true if it is there and the user may use it */
    bool resolveRepo(const QString &path, const QString &verb,
                     const QString &authedUser, QString *repoName,
                     QString *root, QByteArray *fail);

    //! the reply to a request which makes no sense
    QByteArray badRequest(const QString &error);

    //! the reply to a request which has done what was asked
    QByteArray jsonReply(const QJsonObject &obj);

    /** Read what to look for from a request: 'text', 'path', 'date_from',
     *  'date_to' and 'max'
     *
     *  @return false if some of it makes no sense, with why in @p error */
    static bool readSearch(const QHash<QString, QString> &params,
                           AskSource::Search &search, QString *error);

    /** Add the facts kept about a stack's document to @p obj, if there are
     *  any and there is an index */
    static void addFacts(RepoIndex *index, const QString &relPath,
                         QJsonObject &obj);

    /** The index of a repository, or nullptr if it has none, with the reply
     *  to that in @p fail */
    RepoIndex *indexFor(const QString &repoName, QByteArray *fail);

    //! the most pages whose text can be asked for at a time
    static constexpr int kMaxTextPages = 20;

    //! the most characters of notes about the filing which are kept
    static constexpr int kMaxGuideChars = 65536;

    /** Whether the repository at @p root has been walked for its stacks. If
     *  not, this starts to and gives the reply which says so in @p fail */
    bool hasStacks(const QString &root, QByteArray *fail);

    /** GET /v1/repos/{repo}/stacks: the path of every stack */
    QByteArray handleStacks(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser);

    /** GET /v1/repos/{repo}/names: the stacks with some words in their
     *  paths, or as many of them as any has */
    QByteArray handleNames(const QString &path,
                           const QHash<QString, QString> &params,
                           const QString &authedUser);

    /** GET /v1/repos/{repo}/search?loose=1: the stacks with some text on
     *  their pages, making the best of words which do not all match */
    QByteArray handleLooseSearch(const QString &path,
                                 const QHash<QString, QString> &params,
                                 const QString &authedUser);

    /** GET /v1/repos/{repo}/facts: the stacks with some facts kept about
     *  their documents */
    QByteArray handleFacts(const QString &path,
                           const QHash<QString, QString> &params,
                           const QString &authedUser);

    /** GET .../stacks/{path}/text: what some of a stack's pages say. This
     *  is answered later, from a thread, as it may have to read them */
    QByteArray handleStackText(const QString &path,
                               const QHash<QString, QString> &params,
                               const QString &authedUser,
                               QTcpSocket *client);

    /** GET /v1/repos/{repo}/guide: what the user has written about how the
     *  papers are filed */
    QByteArray handleGuide(const QString &path, const QString &authedUser);

    /** POST /v1/repos/{repo}/guide: keep that, from JSON {guide} */
    QByteArray handleSetGuide(const QString &path,
                              const QHash<QString, QString> &params,
                              const QString &authedUser);

    /** Handle GET /v1/repos/{repo}/activity: the newest entries of the
     *  repository's record of activity, oldest first, as they are kept.
     *  @c max is how many (100 if not given, 5000 at most) */
    QByteArray handleActivity(const QString &path,
                              const QHash<QString, QString> &params,
                              const QString &authedUser);

    /** Handle GET /app/...: a file of the desktop built for a browser.
     *  The files are public, as the page has to load before anyone can
     *  log in */
    QByteArray handleWeb(const QString &path,
                         const QHash<QString, QString> &params);

    TokenStore _tokens{TokenStore::defaultPath()};  //!< Bearer tokens, kept
                            //!< across restarts

    /** What ties a token to the password a user had when it was issued:
     *  a fingerprint of the stored hash, which a new password (with its
     *  fresh salt) changes.  Empty for a user who does not exist. */
    QString loginStamp(const QString &user) const;
    std::unique_ptr<LocalBackend> _backend;  //!< Data-source (owns the file cache)
    QMap<QString, PendingExtraction> _pendingExtractions;  //!< In-flight gs extractions keyed by cache path

    /** Tracks progress of an in-flight PDF conversion */
    struct ConvertProgress {
        int currentPage;  //!< Last completed page (0 = not started)
        int totalPages;   //!< Total pages in the source file
    };
    QHash<QString, ConvertProgress> _convertProgress;  //!< Keyed by source path

    /** How many pages a stack has, and their titles, as last read from
        it */
    struct PageCount {
        qint64 size;        //!< the file's size when it was read
        QDateTime modified; //!< and its modification time
        int pages;
        QMap<int, QString> titles;  //!< each page's title, by page from 0
        /** false if the titles were not noted, as by a server before
            this one kept them, so the stack is to be read again */
        bool titlesKnown = true;
    };
    QHash<QString, PageCount> _pageCounts;  //!< Keyed by full path

    QSet<QString> _toCount;          //!< stacks to count, by full path
    bool _counting = false;          //!< a batch is being counted

    /**
     * Find how many pages the stack at @p fullPath has, as known from
     * when it was last read, if it has not changed since; otherwise have
     * it counted in the background, for the next to ask
     *
     * @param known  if not null, set to what is known of the stack, such
     *               as its pages' titles, or to null if nothing is
     * @return the page count, 0 if the file is not a stack, or -1 if it
     *         is not known yet
     */
    int knownPageCount(const QString &fullPath,
                       const PageCount **known = nullptr);

    //! count the pages of the next stacks waiting, on a worker thread
    void countPagesLater();

    bool _countsDirty = false;       //!< page counts not yet kept
    QTimer *_saveCountsTimer = nullptr;  //!< keeps them a while after

    /** Read the page counts kept at the top of each repository, so that
     *  after a restart only stacks new or changed since are counted */
    void loadPageCounts();

    //! keep the page counts, if they have changed, for loadPageCounts()
    void savePageCounts();

    /**
     * Handle GET /v1/repos/{repo}/events
     *
     * Registers the client for server-sent events and writes the SSE
     * response header; the socket then stays open and receives a
     * `stackChanged` frame for every successful mutation in the
     * repository.  Returns an empty QByteArray (async response).
     */
    QByteArray handleEvents(const QString &path,
                            const QHash<QString, QString> &params,
                            const QString &authedUser, QTcpSocket *client);

    /**
     * Send a stackChanged event to every subscriber of @p repoName.
     *
     * @param repoName  Repository the change happened in
     * @param op        Operation name (rename, move, delete, ...)
     * @param path      Repo-relative path of the affected stack
     * @param name      New name, for ops that produce one (else empty)
     * @param clientId  X-Client-Id of the originating request, echoed
     *                  so that client can ignore its own change
     */
    /** more about a change to a stack than notifyStackEvent()'s clients
     *  need, for the record of activity */
    struct StackDetail {
        int page = -1;      //!< the page it was done to, from 0; -1 if none
        int count = 0;      //!< how many pages it covers, 0 if not said
        QStringList from;   //!< what it was made from: stacks put into it
        QString note;       //!< anything more, such as a page's new name
        //! who did it, when it was not a client
        Activity::e_who who = Activity::W_user;
        //! what it was, where the event's name does not say
        Activity::e_action action = Activity::A_none;
        //! more about it, as Activity::more holds
        QJsonObject more;
    };

    /** put a change to a stack in its repository's record of activity
     *
     *  @param repoName  the repository
     *  @param op        the change, as notifyStackEvent() names it
     *  @param path      the stack's path in the repository
     *  @param newPath   its new path, or that of the stack made from it
     *  @param detail    more about it */
    void recordActivity(const QString &repoName, const QString &op,
                        const QString &path, const QString &newPath,
                        const StackDetail &detail);

    void notifyStackEvent(const QString &repoName, const QString &op,
                          const QString &path, const QString &name,
                          const QString &clientId);

    //! the same, with more about the change for the record of activity
    void notifyStackEvent(const QString &repoName, const QString &op,
                          const QString &path, const QString &name,
                          const QString &clientId,
                          const StackDetail &detail);

    /** One SSE subscriber */
    struct EventClient {
        QTcpSocket *socket;
        QString repoName;
    };
    QList<EventClient> _eventClients;

    /** Recovery data held for a pages/delete call until its undoId is
     *  redeemed (or the server restarts) */
    struct PageUndo {
        QString fullPath;   //!< Absolute path of the mutated file
        QBitArray pages;    //!< Which pages were removed
        QByteArray delInfo; //!< Opaque recovery blob from removePages()
        int count;          //!< Number of removed pages
    };
    QHash<QString, PageUndo> _pageUndos;  //!< Keyed by undoId

    /** Recovery data held for a crop call until its undoId is redeemed
     *  (or the server restarts) */
    struct CropUndo {
        QString fullPath;   //!< Absolute path of the mutated file
        QByteArray data;    //!< Opaque recovery blob from cropPages()
    };
    QHash<QString, CropUndo> _cropUndos;  //!< Keyed by undoId
};

#endif // __searchserver_h
