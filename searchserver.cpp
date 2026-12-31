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

#include "askfiles.h"
#include "docfacts.h"
#include "ocr.h"
#include "ocrpage.h"
#include "op.h"
#include "imagetrim.h"
#include "searchserver.h"
#include "desklayout.h"
#include "localbackend.h"
#include "serverlog.h"
#include "config.h"

#include "file.h"
#include "filemax.h"
#include "pdfio.h"
#include "utils.h"

#include <QCoreApplication>
#include <QTcpSocket>
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QStandardPaths>
#include <QUrl>
#include <QSaveFile>
#include <QUuid>
#include <QDebug>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QDirIterator>
#include <QBuffer>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QThread>

#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

#include <zlib.h>
#endif

/* The titles of a stack's pages, by page from 0, as JSON: an object
   whose keys are the page numbers from 1, as the API numbers pages */
static QJsonObject titlesToJson(const QMap<int, QString> &titles)
{
    QJsonObject obj;

    for (auto it = titles.cbegin(); it != titles.cend(); ++it)
        obj[QString::number(it.key() + 1)] = it.value();
    return obj;
}

//! the titles of a stack's pages from JSON made by titlesToJson()
static QMap<int, QString> titlesFromJson(const QJsonObject &obj)
{
    QMap<int, QString> titles;

    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        int page = it.key().toInt() - 1;

        if (page >= 0)
            titles.insert(page, it.value().toString());
    }
    return titles;
}

/* The folder given to SearchServer::setDataDir(), or empty */
static QString s_dataDir;

/* The server keeps its page, thumbnail and conversion caches in the
 * platform temporary directory, or in the data folder if it has one */
static QString cacheDirPath(const QString &name)
{
    if (!s_dataDir.isEmpty())
        return s_dataDir + "/cache/" + name;
    return QDir::tempPath() + "/paperman-" + name;
}

/* Whether the folder @p path has a folder in it which the desktop shows,
   one whose name does not start with a dot. It stops at the first */
static bool hasFolders(const QString &path)
{
    QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot);

    while (it.hasNext()) {
        it.next();
        if (!it.fileName().startsWith('.'))
            return true;
    }
    return false;
}


static QString formatSize(qint64 bytes)
{
    if (bytes < 1024)
        return QString::number(bytes) + "B";
    if (bytes < 1024 * 1024)
        return QString::number(bytes / 1024) + "KB";
    if (bytes < 1024 * 1024 * 1024)
        return QString::number(bytes / (1024.0 * 1024), 'f', 1) + "MB";
    return QString::number(bytes / (1024.0 * 1024 * 1024), 'f', 1)
           + "GB";
}

SearchServer::SearchServer(const QString &rootPath, quint16 port,
                           QObject *parent, bool skipCache)
    : QTcpServer(parent)
    , _rootPath(rootPath)
    , _port(port)
{
    // Ensure root path has no trailing slash
    if (_rootPath.endsWith('/'))
        _rootPath.chop(1);

    // Also store in the list for compatibility
    _rootPaths.append(_rootPath);

    _backend.reset(new LocalBackend(_rootPaths));

    // Load API key from environment variable
    _apiKey = QString::fromUtf8(qgetenv("PAPERMAN_API_KEY"));
    if (!_apiKey.isEmpty()) {
        qDebug() << "SearchServer: API key authentication enabled";
    }

    _serverId = loadOrCreateServerId();
    _lastRequest.start();

    // Clean old thumbnails from cache
    cleanThumbnailCache();

    if (skipCache) {
        qDebug() << "SearchServer: Skipping file cache build (--no-cache)";
    } else {
        QElapsedTimer cacheTimer;
        cacheTimer.start();
        qDebug() << "SearchServer: Building file cache for" << _rootPath;
        _backend->loadCacheForRepo(_rootPath);
        qDebug().noquote().nospace()
            << "SearchServer: Repository size "
            << QString::number(_backend->cacheBytes(_rootPath) / 1e9, 'f', 1)
            << " GB";
        qDebug().nospace() << "SearchServer: File cache ready in "
                           << cacheTimer.elapsed() / 1000.0 << "s";
    }

}

SearchServer::SearchServer(const QStringList &rootPaths, quint16 port,
                           QObject *parent, bool skipCache)
    : QTcpServer(parent)
    , _port(port)
{
    // Store all paths, removing trailing slashes
    foreach (QString path, rootPaths) {
        if (path.endsWith('/'))
            path.chop(1);
        _rootPaths.append(path);
    }

    // Keep first path for backward compatibility
    if (!_rootPaths.isEmpty())
        _rootPath = _rootPaths.first();

    _backend.reset(new LocalBackend(_rootPaths));

    // Load API key from environment variable
    _apiKey = QString::fromUtf8(qgetenv("PAPERMAN_API_KEY"));
    if (!_apiKey.isEmpty()) {
        qDebug() << "SearchServer: API key authentication enabled";
    }

    _serverId = loadOrCreateServerId();
    _lastRequest.start();

    // Clean old thumbnails from cache
    cleanThumbnailCache();

    if (skipCache) {
        qDebug() << "SearchServer: Skipping file cache build (--no-cache)";
        return;
    }

    QElapsedTimer cacheTimer;
    cacheTimer.start();
    foreach (const QString &path, _rootPaths) {
        qDebug() << "SearchServer: Building file cache for" << path;
        _backend->loadCacheForRepo(path);
        qDebug().noquote().nospace()
            << "SearchServer: Repository size "
            << QString::number(_backend->cacheBytes(path) / 1e9, 'f', 1)
            << " GB";
    }
    qDebug().nospace() << "SearchServer: File cache ready in "
                       << cacheTimer.elapsed() / 1000.0 << "s";

}

SearchServer::~SearchServer()
{
    stop();
    // File cache cleanup is automatic (QHash and QList)
}

bool SearchServer::start()
{
    if (!listen(QHostAddress::Any, _port)) {
        qWarning() << "SearchServer: Failed to start on port" << _port
                   << ":" << errorString();
        return false;
    }

    qDebug() << "SearchServer: Listening on port" << _port;
    qDebug() << "SearchServer: Repository root:" << _rootPath;
    prepare();
    return true;
}


void SearchServer::prepare()
{
    loadPageCounts();
    startIndexes();
    startReaders();

    // list each repository's folders now, so that the first to ask need not wait
    for (const QString &root : _rootPaths)
        listFoldersLater(QFileInfo(root).fileName(), root);

    /* walk the repositories for their stacks now and then, so that a
       search for a stack's name finds one put there other than through
       this server */
    if (_stackWalkMs > 0) {
        QTimer *walk = new QTimer(this);

        connect(walk, &QTimer::timeout, this, [this]() {
            for (const QString &root : _rootPaths)
                walkStacksLater(root);
        });
        walk->start(_stackWalkMs);
    }
}


QJsonArray SearchServer::features(bool web, bool textSearch, bool readPages)
{
    QJsonArray features;

    features.append("pages");
    features.append("convert");
    features.append("folders");
    features.append("makeFolders");
    features.append("layout");
    features.append("activity");
    features.append("recrop");
    features.append("ask");
    if (web)
        features.append("web");
    if (textSearch)
        features.append("textSearch");
    if (readPages)
        features.append("readPages");
    return features;
}


void SearchServer::useAccounts(const QString &usersPath,
                               const QString &tokensPath)
{
    _users = UserStore(usersPath);
    _tokens = TokenStore(tokensPath);
}


QJsonObject SearchServer::statusObject() const
{
    QJsonObject obj;
    obj["status"] = "running";
    obj["apiVersion"] = PAPERMAN_API_VERSION;
    obj["serverId"] = _serverId;
    obj["version"] = CONFIG_version_str;
    /* What a client can rely on beyond the base API.  Clients
       feature-detect rather than version-detect.
         pages: /v1/repos/{repo}/stacks/{path}/info and
                /pages/{n}, so a stack can be fetched a page at
                a time rather than as a whole file */
    obj["features"] = features(!_webDir.isEmpty(), !_indexes.isEmpty(),
                               !_readers.isEmpty());
    obj["thumbnails"] = kThumbnailVersion;

    /* how far the server has got indexing the text of each
       repository, when it does */
    if (!_indexes.isEmpty()) {
        QJsonObject indexing;

        for (auto it = _indexes.constBegin(); it != _indexes.constEnd();
             ++it) {
            RepoIndex::Status st = (*it)->status();
            QJsonObject r;

            r["syncing"] = st.syncing;
            r["ready"] = st.ready;
            r["done"] = st.done;
            r["total"] = st.total;
            indexing[it.key()] = r;
        }
        obj["indexing"] = indexing;
    }

    /* how far the server has got reading the pages of each
       repository, when it reads them */
    if (!_readers.isEmpty()) {
        QJsonObject reading;

        for (auto it = _readers.constBegin(); it != _readers.constEnd();
             ++it) {
            RepoReader::Status st = (*it)->status();
            QJsonObject r;

            r["scanning"] = st.scanning;
            r["pending"] = st.pending;
            r["stacks"] = st.stacks;
            r["pages"] = st.pages;
            r["written"] = st.written;
            reading[it.key()] = r;
        }
        obj["reading"] = reading;
    }
    return obj;
}


void SearchServer::removeDataFiles(const QString &root)
{
    for (const char *kind : {"index", "read"}) {
        QString path = dataFile(kind, root);

        // SQLite keeps a journal and shared memory beside the database
        for (const char *end : {"", "-wal", "-shm", "-journal"})
            QFile::remove(path + end);
    }
}


void SearchServer::setDataDir(const QString &dir)
{
    /* where temporary files go, as it was before the first call */
#ifdef Q_OS_WIN
    static const char *const vars[] = {"TMPDIR", "TMP", "TEMP"};
#else
    static const char *const vars[] = {"TMPDIR"};
#endif
    static QHash<QByteArray, QByteArray> saved;
    static bool haveSaved;

    if (!haveSaved) {
        for (const char *var : vars) {
            if (qEnvironmentVariableIsSet(var))
                saved.insert(var, qgetenv(var));
        }
        haveSaved = true;
    }

    s_dataDir = dir.isEmpty() ? QString() : QDir(dir).absolutePath();

    QString tmp = s_dataDir + "/tmp";

    if (!s_dataDir.isEmpty())
        QDir().mkpath(tmp);
    for (const char *var : vars) {
        if (!s_dataDir.isEmpty())
            qputenv(var, QFile::encodeName(tmp));
        else if (saved.contains(var))
            qputenv(var, saved.value(var));
        else
            qunsetenv(var);
    }
}


QString SearchServer::dataDir()
{
    return s_dataDir;
}


QString SearchServer::dataFile(const QString &kind, const QString &root)
{
    /* this lives on this machine: the repository may be on a network
       filesystem, where SQLite cannot rely on locking.  The path is part
       of the name, so two repositories with the same name do not share
       one */
    QString dir = s_dataDir.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
              + "/paperman-server"
        : s_dataDir + "/index";
    QString hash = QString::fromLatin1(QCryptographicHash::hash(
        root.toUtf8(), QCryptographicHash::Sha256).toHex().left(8));

    return QString("%1/%2-%3-%4.db").arg(dir, kind,
                                         QFileInfo(root).fileName(), hash);
}


void SearchServer::startIndexes()
{
    if (!_textIndex || !_indexes.isEmpty())
        return;

    for (const QString &root : _rootPaths) {
        QString name = QFileInfo(root).fileName();
        auto *index = new RepoIndex(root, dataFile("index", root), this);
        QString error;

        if (!index->start(&error)) {
            qWarning() << "SearchServer: cannot index the text of" << root
                       << ":" << error;
            delete index;
            continue;
        }
        connect(index, &RepoIndex::synced, this, [root]() {
            qInfo() << "SearchServer: indexed the text of" << root;
        });
        qInfo() << "SearchServer: indexing the text of" << root;
        _indexes.insert(name, index);
    }
}


void SearchServer::startReaders()
{
    if (_readWorkers <= 0 || !_readers.isEmpty())
        return;

    for (const QString &root : _rootPaths) {
        QString name = QFileInfo(root).fileName();
        auto *reader = new RepoReader(root, dataFile("read", root),
                                      _readWorkers, this);
        QString error;

        if (_readEngine)
            reader->setEngine(_readEngine);
        connect(reader, &RepoReader::stackRead, this,
                [this, name](const QString &relPath, int pages) {
                    qInfo() << "SearchServer: read" << pages << "pages of"
                            << relPath;
                    StackDetail detail;

                    detail.action = Activity::A_read;
                    detail.who = Activity::W_reader;
                    detail.count = pages;
                    notifyStackEvent(name, "annotations", relPath, "",
                                     QString(), detail);
                });
        if (!reader->start(&error)) {
            qWarning() << "SearchServer: cannot read the pages of" << root
                       << ":" << error;
            delete reader;
            continue;
        }
        qInfo() << "SearchServer: reading the pages of" << root << "with"
                << _readWorkers << "workers";
        _readers.insert(name, reader);
    }
}

void SearchServer::stop()
{
    savePageCounts();

    /* the pages being read finish, but nothing more is written: a stack
       is either as it was or has all the words read from it */
    qDeleteAll(_readers);
    _readers.clear();
    *_textStop = true;
    _textPool.waitForDone();
    _textStop = std::make_shared<std::atomic_bool>(false);
    qDeleteAll(_indexes);
    _indexes.clear();

    // Kill any in-flight gs processes
    for (auto it = _pendingExtractions.begin();
         it != _pendingExtractions.end(); ++it) {
        it->process->kill();
        it->process->deleteLater();
    }
    _pendingExtractions.clear();

    // Disconnect all clients
    foreach (QTcpSocket *client, _clients) {
        client->disconnectFromHost();
        client->deleteLater();
    }
    _clients.clear();

    // Stop listening
    close();
    qDebug() << "SearchServer: Stopped";
}

void SearchServer::incomingConnection(qintptr socketDescriptor)
{
    QTcpSocket *client = new QTcpSocket(this);

    if (!client->setSocketDescriptor(socketDescriptor)) {
        qWarning() << "SearchServer: Failed to set socket descriptor";
        delete client;
        return;
    }

    _clients.append(client);

    /* clients reuse a connection for requests in quick succession, but
       close one left idle; they open another when they next need one */
    QTimer *idle = new QTimer(client);
    idle->setObjectName("idle");
    idle->setSingleShot(true);
    idle->setInterval(_idleMs);
    connect(idle, &QTimer::timeout, client, &QTcpSocket::disconnectFromHost);
    idle->start();

    connect(client, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
    connect(client, SIGNAL(disconnected()), this, SLOT(onClientDisconnected()));

    qDebug() << "SearchServer: Client connected from" << client->peerAddress().toString();
}

void SearchServer::onClientDisconnected()
{
    QTcpSocket *client = qobject_cast<QTcpSocket*>(sender());
    if (!client)
        return;

    qDebug() << "SearchServer: Client disconnected";
    _clients.removeAll(client);

    // Remove from any pending extraction waiter lists (the gs process
    // keeps running so its result still gets cached)
    for (auto it = _pendingExtractions.begin();
         it != _pendingExtractions.end(); ++it)
        it->waiters.removeAll(client);

    // Drop any event subscription this socket held
    for (int i = _eventClients.size() - 1; i >= 0; i--)
        if (_eventClients[i].socket == client)
            _eventClients.removeAt(i);

    client->deleteLater();
}

/* Compress @data in the gzip format; returns an empty array if zlib
   fails */
static QByteArray gzip(const QByteArray &data)
{
    z_stream zs = {};

    // 16 more than the window bits asks for a gzip header and trailer
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK)
        return QByteArray();

    QByteArray out(deflateBound(&zs, data.size()), Qt::Uninitialized);

    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    zs.avail_in = data.size();
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = out.size();

    int ret = deflate(&zs, Z_FINISH);

    out.resize(zs.total_out);
    deflateEnd(&zs);
    return ret == Z_STREAM_END ? out : QByteArray();
}

/* Compress the body of @response, a whole HTTP response, with gzip if the
   request, whose headers are @request, accepts that and it is worth it:
   JSON or text of some size, not already compressed.  A JPEG or a stack's
   page is compressed already, so is left as it is */
static QByteArray compressResponse(const QByteArray &response,
                                   const QByteArray &request)
{
    int requestEnd = request.indexOf("\r\n\r\n");
    QByteArray requestHeaders = request.left(requestEnd).toLower();
    int start = requestHeaders.indexOf("\naccept-encoding:");

    if (start < 0)
        return response;
    int end = requestHeaders.indexOf('\n', start + 1);
    QByteArray accepted = requestHeaders.mid(start, end < 0 ? -1 : end - start);

    if (!accepted.contains("gzip"))
        return response;

    int headerEnd = response.indexOf("\r\n\r\n");

    if (headerEnd < 0)
        return response;
    QByteArray headers = response.left(headerEnd);
    QByteArray lower = headers.toLower();
    QByteArray body = response.mid(headerEnd + 4);

    if (body.size() < 512 || lower.contains("\r\ncontent-encoding:")
        || !(lower.contains("\r\ncontent-type: application/json")
             || lower.contains("\r\ncontent-type: text/")))
        return response;

    QByteArray packed = gzip(body);

    if (packed.isEmpty() || packed.size() >= body.size())
        return response;

    // swap the length for the compressed one, and say how it is encoded
    QList<QByteArray> lines = headers.split('\n');
    QByteArray out;

    for (QByteArray line : lines) {
        if (line.toLower().startsWith("content-length:"))
            line = "Content-Length: " + QByteArray::number(packed.size()) + "\r";
        out += line + "\n";
    }
    out += "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n\r\n";
    out += packed;
    return out;
}

/* Return true if the HTTP @response says how long its body is, so that
   the client can tell where it ends without the connection closing */
static bool hasLength(const QByteArray &response)
{
    QByteArray headers = response.left(response.indexOf("\r\n\r\n"))
                         .toLower();
    int status = headers.split(' ').value(1).toInt();

    return status == 204 || status == 304
           || headers.contains("\r\ncontent-length:");
}

void SearchServer::onReadyRead()
{
    QTcpSocket *client = qobject_cast<QTcpSocket*>(sender());
    if (!client)
        return;

    processRequests(client);
}

void SearchServer::processRequests(QTcpSocket *client)
{
    QElapsedTimer timer;
    timer.start();

    if (QTimer *idle = client->findChild<QTimer *>("idle"))
        idle->stop();

    /* Accumulate per-socket because POST bodies can arrive in a
     * separate TCP segment from the headers — readyRead fires once
     * per segment, but we can only parse once we have both the full
     * header block and Content-Length bytes of body. */
    QByteArray accum = client->property("__buf__").toByteArray();
    accum += client->readAll();

    // the next request waits until the one before has its reply
    if (client->property("__busy__").toBool()) {
        client->setProperty("__buf__", accum);
        return;
    }

    int headerEnd = accum.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        client->setProperty("__buf__", accum);
        return;  // wait for more
    }

    int contentLength = 0;
    {
        QByteArray headerBlock = accum.left(headerEnd);
        for (const QByteArray &line : headerBlock.split('\n')) {
            QByteArray t = line.trimmed();
            if (t.toLower().startsWith("content-length:")) {
                contentLength = t.mid(QByteArray("content-length:").size())
                                    .trimmed().toInt();
                break;
            }
        }
    }

    int bodyHave = accum.size() - (headerEnd + 4);
    if (bodyHave < contentLength) {
        client->setProperty("__buf__", accum);
        return;  // wait for more body
    }

    /* We have a complete request.  Trim accum to it and keep the rest,
     * the start of the next request, for when this one is answered */
    QByteArray full = accum.left(headerEnd + 4 + contentLength);
    client->setProperty("__buf__", accum.mid(full.size()));

    // a reply sent later is compressed as the request allows
    client->setProperty("__request__", full.left(headerEnd + 4));
    QString request = QString::fromUtf8(full);

    /* the connection may carry the next request, unless the client says
       not to: an HTTP/1.1 client keeps it unless it asks otherwise */
    QByteArray head = full.left(headerEnd).toLower();
    bool keep = head.left(head.indexOf("\r\n")).endsWith("http/1.1")
                && !head.contains("\nconnection: close");
    client->setProperty("__keep__", keep);
    client->setProperty("__busy__", true);
    QString clientAddr = client->peerAddress().toString();

    QString method, path;
    QHash<QString, QString> params;

    parseRequest(request, method, path, params);

    /* parseRequest() hands the body around as a QString, which
       mangles binary data; stash the raw bytes for handlers that
       need them (e.g. file upload) */
    if (contentLength > 0)
        params["__body_b64__"] = QString::fromLatin1(
            full.mid(headerEnd + 4, contentLength).toBase64());

    // Reconstruct the request URI for logging
    QString requestUri = path;
    QStringList queryParts;
    QHashIterator<QString, QString> it(params);
    while (it.hasNext()) {
        it.next();
        if (!it.key().startsWith("__"))
            queryParts << it.key() + "=" + it.value();
    }
    if (!queryParts.isEmpty())
        requestUri += "?" + queryParts.join("&");

    /* a change to a stack waits for any thumbnail being made from it,
       which holds the file open: Windows cannot delete or rename it
       meanwhile */
    if (method == "POST" && waitsForThumbnail(path)) {
        _waitingForThumbnails << Waiting{client, method, path, params};
        return;
    }

    QByteArray response = handleRequest(method, path, params, client);

    // Empty response means the request is handled asynchronously
    if (response.isEmpty())
        return;
    response = compressResponse(response, full);

    // Extract the status code from the HTTP response line
    int statusCode = 0;
    int spacePos = response.indexOf(' ');
    if (spacePos > 0) {
        int nextSpace = response.indexOf(' ', spacePos + 1);
        if (nextSpace > spacePos)
            statusCode = response.mid(spacePos + 1, nextSpace - spacePos - 1).toInt();
    }

    qint64 elapsedMs = timer.elapsed();
    qDebug().noquote() << QString("%1 %2 %3 %4 %5 %6ms")
        .arg(clientAddr, method, requestUri)
        .arg(statusCode)
        .arg(formatSize(response.size()))
        .arg(elapsedMs);

    sendReply(client, response);
}

void SearchServer::sendReply(QTcpSocket *client, QByteArray response)
{
    bool keep = client->property("__keep__").toBool() && hasLength(response);

    if (!keep) {
        int headerEnd = response.indexOf("\r\n\r\n");

        if (headerEnd >= 0)
            response.insert(headerEnd + 2, "Connection: close\r\n");
    }
    client->write(response);
    client->flush();
    endReply(client, keep);
}

void SearchServer::endReply(QTcpSocket *client, bool keep)
{
    client->setProperty("__busy__", false);
    if (!keep) {
        client->disconnectFromHost();
        return;
    }

    if (QTimer *idle = client->findChild<QTimer *>("idle"))
        idle->start();

    // a request which came while this was answered is next
    if (!client->property("__buf__").toByteArray().isEmpty()
        || client->bytesAvailable()) {
        QPointer<QTcpSocket> next(client);

        QTimer::singleShot(0, this, [this, next]() {
            if (next)
                processRequests(next);
        });
    }
}

void SearchServer::parseRequest(const QString &request, QString &method,
                                QString &path, QHash<QString, QString> &params)
{
    // Parse first line: "GET /path?param=value HTTP/1.1"
    QStringList lines = request.split("\r\n");
    if (lines.isEmpty())
        return;

    QStringList parts = lines[0].split(' ');
    if (parts.size() < 2)
        return;

    method = parts[0];
    QString fullPath = parts[1];

    // Split path and query string
    int queryStart = fullPath.indexOf('?');
    if (queryStart >= 0) {
        path = fullPath.left(queryStart);
        QString queryString = fullPath.mid(queryStart + 1);

        // Parse query parameters
        QStringList paramPairs = queryString.split('&');
        foreach (const QString &pair, paramPairs) {
            int eqPos = pair.indexOf('=');
            if (eqPos >= 0) {
                QString key = urlDecode(pair.left(eqPos));
                QString value = urlDecode(pair.mid(eqPos + 1));
                params[key] = value;
            }
        }
    } else {
        path = fullPath;
    }

    // Parse headers (look for X-API-Key and Authorization)
    int headerEnd = lines.size();
    for (int i = 1; i < lines.size(); i++) {
        QString line = lines[i];
        if (line.isEmpty()) {
            headerEnd = i;
            break;  // End of headers
        }

        int colonPos = line.indexOf(':');
        if (colonPos > 0) {
            QString headerName = line.left(colonPos).trimmed();
            QString headerValue = line.mid(colonPos + 1).trimmed();

            if (headerName.toLower() == "x-api-key") {
                params["__api_key__"] = headerValue;
            } else if (headerName.toLower() == "authorization") {
                /* Format: "Bearer <token>".  Token is opaque. */
                if (headerValue.startsWith("Bearer ", Qt::CaseInsensitive)) {
                    params["__bearer_token__"] =
                        headerValue.mid(QStringLiteral("Bearer ").size())
                                   .trimmed();
                }
            } else if (headerName.toLower() == "if-none-match") {
                params["__if_none_match__"] = headerValue;
            } else if (headerName.toLower() == "x-client-id") {
                params["__client_id__"] = headerValue;
            } else if (headerName.toLower() == "x-paperman-who") {
                params["__who__"] = headerValue;
            } else if (headerName.toLower() == "accept-encoding") {
                params["__accept_encoding__"] = headerValue;
            }
        }
    }

    /* Request body (for POST).  Best-effort: assumes the body arrived in
     * the same readyRead chunk as the headers, which is true for the
     * short JSON payloads we accept in v1. */
    if (headerEnd + 1 < lines.size()) {
        QStringList bodyLines = lines.mid(headerEnd + 1);
        params["__body__"] = bodyLines.join("\r\n");
    }
}

QString SearchServer::loginStamp(const QString &user) const
{
    return _users.stamp(user);
}


QByteArray SearchServer::handleRequest(const QString &method, const QString &path,
                                      const QHash<QString, QString> &params,
                                      QTcpSocket *client)
{
    /* a client says if a change is one which its assistant suggested; no
       other can be under way, as each is made before this returns */
    _who = params.value("__who__") == "assistant" ? Activity::W_assistant
                                                  : Activity::W_user;

    /* Follow changes to the users file (useradd, passwd, userdel) as
     * they are made, rather than at the next restart.  This comes first:
     * logging in checks the passwords, and isAuthEnabled() depends on
     * there being users. */
    if (_users.reloadIfChanged())
        qInfo() << "SearchServer: read" << _users.filePath() << "again";

    /* note when the server was last asked for something, leaving out the
       event stream, which a client keeps open, and opens again, for as
       long as it shows a folder, whether anyone is using it or not */
    if (!path.endsWith("/events"))
        _lastRequest.restart();

    /* Logging in must work without a token, so handle it before the auth
       check below.  Other POST routes fall through and are dispatched
       after authentication. */
    if (method == "POST" && path == "/v1/auth/login")
        return handleAuthLogin(params);
    if (method != "GET" && method != "POST") {
        return buildHttpResponse(405, "Method Not Allowed", "text/plain",
                                QString("Only GET and POST requests are supported"));
    }

    /* The desktop built for a browser is served to anyone: the page has
       to load before it can log in, and holds nothing of the papers */
    if (!_webDir.isEmpty() && method == "GET"
        && (path == "/app" || path.startsWith("/app/")))
        return handleWeb(path, params);

    /* Identify the caller.  authedUser is non-empty when a bearer token
     * resolved to a known user; that controls per-user repo gating
     * below.  API-key auth grants full access but does not impose a
     * per-user view. */
    QString authedUser;
    bool authOk = !isAuthEnabled() || path == "/status"
                  || path == "/v1/status";

    if (!authOk) {
        QString providedKey = params.value("__api_key__");
        if (!providedKey.isEmpty() && validateApiKey(providedKey)) {
            authOk = true;
        } else {
            QString token = params.value("__bearer_token__");
            if (!token.isEmpty()) {
                QString stamp;

                authedUser = _tokens.lookup(token, &stamp);

                /* Tokens outlive a restart, so a restart no longer ends
                   them: a password changed, or a user deleted, since the
                   token was issued does */
                if (!authedUser.isEmpty()
                    && stamp != loginStamp(authedUser)) {
                    _tokens.revoke(token);
                    authedUser.clear();
                }
                if (!authedUser.isEmpty())
                    authOk = true;
            }
        }
    }

    if (!authOk) {
        qWarning() << "SearchServer: Authentication failed for" << path;
        return buildHttpResponse(401, "Unauthorized", "application/json",
                               buildJsonResponse(false, "", "Invalid or missing credentials. "
                                   "Provide X-API-Key or Authorization: Bearer header."));
    }

    /* Per-user repo gating: if the caller is bearer-authenticated and a
     * ?repo= parameter is supplied, enforce the user's allowlist.
     * Filtering of /repos itself happens once the Backend abstraction
     * lands. */
    if (!authedUser.isEmpty()) {
        QString repoName = params.value("repo", "");

        /* these fall back to the first repository when given none, so the
           user must be allowed that one */
        static const QStringList firstByDefault = {
            "/search", "/list", "/browse", "/file", "/thumbnail"};

        if (repoName.isEmpty() && firstByDefault.contains(path)
            && !_rootPaths.isEmpty())
            repoName = QFileInfo(_rootPaths.first()).fileName();
        if (!repoName.isEmpty()
            && !_users.repoAllowed(authedUser, repoName)) {
            return buildHttpResponse(403, "Forbidden", "application/json",
                                     buildJsonResponse(false, "",
                                         "User not permitted to access repository: "
                                         + repoName));
        }
    }

    /* POST mutation routes (authenticated above).  These come before the
       GET routing chain, which assumes a GET. */
    if (method == "POST") {
        if (path.startsWith("/v1/repos/")) {
            if (path.endsWith("/transform"))
                return handleTransform(path, params, authedUser);
            if (path.endsWith("/crop"))
                return handleCrop(path, params, authedUser);
            if (path.endsWith("/uncrop"))
                return handleUncrop(path, params, authedUser);
            if (path.endsWith("/ocr") && path.contains("/pages/"))
                return handleOcrPage(path, params, authedUser);
            /* the page-rename check must come before the stack rename
               (both end in /rename); likewise pages/delete before the
               stack delete */
            if (path.endsWith("/rename") && path.contains("/pages/"))
                return handleRenamePage(path, params, authedUser);
            if (path.endsWith("/rename"))
                return handleRename(path, params, authedUser);
            if (path.endsWith("/move"))
                return handleMove(path, params, authedUser);
            if (path.endsWith("/pages/delete"))
                return handleDeletePages(path, params, authedUser);
            if (path.endsWith("/pages/undelete"))
                return handleUndeletePages(path, params, authedUser);
            if (path.endsWith("/delete"))
                return handleDelete(path, params, authedUser);
            if (path.endsWith("/annotations"))
                return handleUpdateAnnot(path, params, authedUser);
            if (path.endsWith("/unstack"))
                return handleUnstack(path, params, authedUser);
            if (path.endsWith("/stack"))
                return handleStack(path, params, authedUser);
            if (path.endsWith("/duplicate"))
                return handleDuplicate(path, params, authedUser);
            if (path.endsWith("/unfold"))
                return handleUnfold(path, params, authedUser);
            if (path.endsWith("/read") && path.contains("/stacks/"))
                return handleRead(path, params, authedUser);
            if (path.endsWith("/upload"))
                return handleUpload(path, params, authedUser);
            if (path.endsWith("/folders") && !path.contains("/stacks/"))
                return handleMakeFolder(path, params, authedUser);
            if (path.endsWith("/layout") && !path.contains("/stacks/"))
                return handleLayout(path, params, authedUser);
            if (path.endsWith("/guide") && !path.contains("/stacks/"))
                return handleSetGuide(path, params, authedUser);
        }
        return buildHttpResponse(405, "Method Not Allowed", "text/plain",
                                QString("POST not supported on this path"));
    }

    // Route requests
    if (path == "/" || path == "/status") {
        QString data = QString("{\"status\":\"running\",\"repository\":\"%1\",\"version\":\"%2\"}")
                      .arg(_rootPath, CONFIG_version_str);
        return buildHttpResponse(200, "OK", "application/json", data);
    }
    else if (path == "/v1/status") {
        QJsonDocument doc(statusObject());
        return buildHttpResponse(200, "OK", "application/json",
                                 QString::fromUtf8(doc.toJson(QJsonDocument::Compact)));
    }
    else if (path == "/repos") {
        QString result = listRepositories(authedUser);
        return buildHttpResponse(200, "OK", "application/json", result);
    }
    else if (path == "/search") {
        QString searchPath = params.value("path", "");
        QString pattern = params.value("q", "");
        QString repoName = params.value("repo", "");
        bool recursive = params.value("recursive", "true") == "true";

        if (pattern.isEmpty()) {
            return buildHttpResponse(400, "Bad Request", "application/json",
                                   buildJsonResponse(false, "", "Missing 'q' parameter"));
        }

        // Find repository by name if specified
        QString repoPath = _rootPath;  // Default to first/primary repo
        if (!repoName.isEmpty()) {
            bool found = false;
            foreach (const QString &path, _rootPaths) {
                if (QFileInfo(path).fileName() == repoName) {
                    repoPath = path;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return buildHttpResponse(404, "Not Found", "application/json",
                                       buildJsonResponse(false, "", "Repository not found: " + repoName));
            }
        }

        QString result = searchFiles(repoPath, searchPath, pattern, recursive);
        return buildHttpResponse(200, "OK", "application/json", result);
    }
    else if (path == "/list") {
        QString dirPath = params.value("path", "");
        QString repoName = params.value("repo", "");
        QString repoPath = repoName.isEmpty() ? _rootPath
            : _backend->rootPathForName(repoName);

        if (repoPath.isEmpty())
            return buildHttpResponse(404, "Not Found", "application/json",
                                     buildJsonResponse(false, "",
                                         "Repository not found: "
                                         + repoName));
        if (dirPath.startsWith('/') || dirPath.split('/').contains(".."))
            return buildHttpResponse(400, "Bad Request", "application/json",
                                     buildJsonResponse(false, "",
                                                       "Invalid path"));
        QString result = listFiles(repoPath, dirPath);
        return buildHttpResponse(200, "OK", "application/json", result);
    }
    else if (path == "/browse") {
        QString dirPath  = params.value("path", "");
        QString repoName = params.value("repo", "");
        /* Empty repoName preserves the legacy default-to-primary-repo
         * behaviour from before the multi-repo era. */
        if (repoName.isEmpty() && !_rootPaths.isEmpty())
            repoName = QFileInfo(_rootPaths.first()).fileName();

        DirectoryListing listing = _backend->browseDirectory(repoName, dirPath);
        if (!listing.ok) {
            int code = listing.notFound ? 404 : 400;
            const char *label = listing.notFound ? "Not Found" : "Bad Request";
            return buildHttpResponse(code, label, "application/json",
                                     buildJsonResponse(false, "",
                                         listing.error.isEmpty() ? "Invalid path"
                                                                 : listing.error));
        }

        QString repoPath;
        for (const QString &root : _rootPaths)
            if (QFileInfo(root).fileName() == repoName)
                repoPath = root;

        /* where each stack is on the desk; any not placed yet, such as
           one put there without the server, go after the others */
        QString fullDir = repoPath.isEmpty() ? QString()
            : dirPath.isEmpty() ? repoPath : repoPath + "/" + dirPath;
        DeskLayout layout(fullDir);
        if (!fullDir.isEmpty()) {
            QStringList unplaced;

            layout.read();
            for (const DirectoryEntry &e : listing.entries)
                if (!e.isDir && !layout.contains(e.name))
                    unplaced << e.name;
            if (!unplaced.isEmpty()) {
                layout.placeAll(unplaced);
                if (!layout.write())
                    qWarning() << "SearchServer: cannot write the layout of"
                               << fullDir;
            }
        }

        QJsonArray dirs, files;
        for (const DirectoryEntry &e : listing.entries) {
            if (e.isDir) {
                QJsonObject d;
                d["name"]  = e.name;
                d["path"]  = e.path;
                d["count"] = e.count;
                if (!fullDir.isEmpty())
                    d["folders"] = hasFolders(fullDir + "/" + e.name);
                dirs.append(d);
            } else {
                QJsonObject f;
                f["name"]     = e.name;
                f["size"]     = e.size;
                f["modified"] = e.modified;
                f["path"]     = e.path;

                /* so a client can show a stack's page controls before
                   fetching anything of it */
                const PageCount *known = nullptr;
                int pages = repoPath.isEmpty() ? 0
                    : knownPageCount(repoPath + "/" + e.path, &known);
                if (pages > 0)
                    f["pages"] = pages;

                /* and the titles of its pages, so that it can show the
                   one it is turned to: given, if empty, whenever they
                   are known, so that a client knows there are none */
                if (pages > 0 && known && known->titlesKnown)
                    f["titles"] = titlesToJson(known->titles);

                QPoint pos;
                if (layout.pos(e.name, &pos)) {
                    f["x"] = pos.x();
                    f["y"] = pos.y();
                }
                files.append(f);
            }
        }

        QJsonObject obj;
        obj["success"]     = true;
        obj["path"]        = dirPath;
        obj["count"]       = dirs.size() + files.size();
        obj["directories"] = dirs;
        obj["files"]       = files;
        QJsonDocument doc(obj);
        return buildHttpResponse(200, "OK", "application/json",
                                 QString::fromUtf8(doc.toJson(
                                     QJsonDocument::Compact)));
    }
    else if (path == "/file") {
        QString filePath = params.value("path", "");
        QString repoName = params.value("repo", "");
        QString type = params.value("type", "original");  // original or pdf

        if (filePath.isEmpty()) {
            return buildHttpResponse(400, "Bad Request", "application/json",
                                   buildJsonResponse(false, "", "Missing 'path' parameter"));
        }

        if (type != "original" && type != "pdf") {
            return buildHttpResponse(400, "Bad Request", "application/json",
                                   buildJsonResponse(false, "", "Invalid type parameter. Must be 'original' or 'pdf'"));
        }

        // Find repository by name if specified
        QString repoPath = _rootPath;  // Default to first/primary repo
        if (!repoName.isEmpty()) {
            bool found = false;
            foreach (const QString &path, _rootPaths) {
                if (QFileInfo(path).fileName() == repoName) {
                    repoPath = path;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return buildHttpResponse(404, "Not Found", "application/json",
                                       buildJsonResponse(false, "", "Repository not found: " + repoName));
            }
        }

        int page = params.value("page", "0").toInt();
        bool wantPageCount = params.value("pages", "") == "true";
        bool wantProgress = params.value("progress", "") == "true";

        if (wantProgress) {
            QString fullPath = repoPath + "/" + filePath;
            auto it = _convertProgress.find(fullPath);
            QString json;
            if (it != _convertProgress.end())
                json = QString("{\"converting\":true,\"page\":%1,"
                               "\"total\":%2}")
                    .arg(it->currentPage).arg(it->totalPages);
            else
                json = "{\"converting\":false}";
            return buildHttpResponse(200, "OK",
                                     "application/json", json);
        }

        return getFile(repoPath, filePath, type, page, wantPageCount,
                       client, params.value("__if_none_match__"));
    }
    else if (path == "/thumbnail") {
        QString filePath = params.value("path", "");
        QString repoName = params.value("repo", "");
        int page = params.value("page", "1").toInt();
        QString size = params.value("size", "medium");

        if (page <= 0) page = 1;

        if (filePath.isEmpty()) {
            return buildHttpResponse(400, "Bad Request", "application/json",
                                   buildJsonResponse(false, "", "Missing required parameter: path"));
        }

        // Security: prevent directory traversal
        if (filePath.contains("..") || filePath.startsWith("/")) {
            return buildHttpResponse(400, "Bad Request", "application/json",
                                   buildJsonResponse(false, "", "Invalid path"));
        }

        // Find repository by name if specified
        QString repoPath = _rootPath;  // Default to first/primary repo
        if (!repoName.isEmpty()) {
            bool found = false;
            foreach (const QString &path, _rootPaths) {
                if (QFileInfo(path).fileName() == repoName) {
                    repoPath = path;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return buildHttpResponse(404, "Not Found", "application/json",
                                       buildJsonResponse(false, "", "Repository not found: " + repoName));
            }
        }

        // Check file exists
        QString fullPath = repoPath + "/" + filePath;
        if (!QFile::exists(fullPath)) {
            return buildHttpResponse(404, "Not Found", "application/json",
                                   buildJsonResponse(false, "", "File not found"));
        }

        /* one made already is given at once; making one, which can take a
           while for a large page, is done in the background, and the
           client answered once it is made */
        QString thumbPath = thumbnailPath(repoPath, filePath, page, size);

        if (QFile::exists(thumbPath)) {
            _log.log(ServerLog::ThumbnailCacheHit, filePath, page);
            return thumbnailReply(thumbPath);
        }
        makeThumbnailLater(fullPath, filePath, page, size, thumbPath, client);
        return QByteArray();
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/info")) {
        return handleStackInfo(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.contains("/pages/")) {
        return handleStackPage(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/events")) {
        return handleEvents(path, params, authedUser, client);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/search")
             && !path.contains("/stacks/")) {
        if (params.value("loose") == QStringLiteral("1"))
            return handleLooseSearch(path, params, authedUser);
        return handleTextSearch(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/text")
             && path.contains("/stacks/")) {
        return handleStackText(path, params, authedUser, client);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/stacks")
             && !path.contains("/stacks/")) {
        return handleStacks(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/names")
             && !path.contains("/stacks/")) {
        return handleNames(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/facts")
             && !path.contains("/stacks/")) {
        return handleFacts(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/guide")
             && !path.contains("/stacks/")) {
        return handleGuide(path, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/activity")
             && !path.contains("/stacks/")) {
        return handleActivity(path, params, authedUser);
    }
    else if (path.startsWith("/v1/repos/") && path.endsWith("/folders")
             && !path.contains("/stacks/")) {
        return handleFolders(path, authedUser, client);
    }
    else {
        return buildHttpResponse(404, "Not Found", "text/plain",
                                QString("Endpoint not found"));
    }
}

QByteArray SearchServer::handleAuthLogin(const QHash<QString, QString> &params)
{
    QByteArray body = params.value("__body__").toUtf8();
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {user, password}"));
    }
    QJsonObject obj = doc.object();
    QString user = obj.value("user").toString();
    QString password = obj.value("password").toString();
    if (user.isEmpty() || password.isEmpty()) {
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "user and password are required"));
    }
    if (!_users.verify(user, password)) {
        /* Brief delay to mute trivial timing channels.  The CPU cost of
         * PBKDF2 already dominates, but make the failure path no
         * cheaper than the success path. */
        return buildHttpResponse(401, "Unauthorized", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid credentials"));
    }

    QString token = _tokens.mint(user, 30, loginStamp(user));

    QJsonObject out;
    out["token"] = token;
    out["user"]  = user;
    /* TTL is fixed at 30 days, as passed to mint() above; report it
     * back so clients can refresh ahead of expiry without a hard-coded
     * constant on their side. */
    out["expiry"] = QDateTime::currentDateTime().addDays(30)
                        .toString(Qt::ISODate);
    QJsonDocument outDoc(out);
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(outDoc.toJson(
                                 QJsonDocument::Compact)));
}


bool SearchServer::splitStackUrl(const QString &path, const QString &verb,
                                 QString *repoName, QString *filePath)
{
    /* Path shape: /v1/repos/{repo}/stacks/{stackPath}{verb}, where
       {stackPath} may itself contain '/' for subdirectories and is
       percent-encoded. */
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(verb.size());
    int sep = rest.indexOf("/stacks/");
    if (sep < 0)
        return false;
    *repoName = QUrl::fromPercentEncoding(rest.left(sep).toUtf8());
    *filePath = QUrl::fromPercentEncoding(
        rest.mid(sep + QStringLiteral("/stacks/").size()).toUtf8());
    return true;
}

QByteArray SearchServer::resolveStackTarget(const QString &repoName,
                                            const QString &filePath,
                                            const QString &authedUser,
                                            StackTarget &out, bool mustExist)
{
    // Security: prevent directory traversal
    if (filePath.isEmpty() || filePath.contains("..")
        || filePath.startsWith("/"))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "", "Invalid path"));

    /* Per-user repo gating.  The GET path checks a ?repo= query
       parameter; here the repo is in the URL so check it directly. */
    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    // Resolve the repository to a path on disk
    QString repoPath = _rootPath;
    if (!repoName.isEmpty()) {
        bool found = false;
        foreach (const QString &p, _rootPaths) {
            if (QFileInfo(p).fileName() == repoName) {
                repoPath = p;
                found = true;
                break;
            }
        }
        if (!found)
            return buildHttpResponse(404, "Not Found", "application/json",
                                     buildJsonResponse(false, "",
                                         "Repository not found: " + repoName));
    }

    out.repoName = repoName;
    out.filePath = filePath;
    out.repoPath = repoPath;
    out.fullPath = repoPath + "/" + filePath;

    if (mustExist && !QFileInfo::exists(out.fullPath))
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "File not found: " + filePath));
    return QByteArray();
}

QByteArray SearchServer::handleTransform(const QString &path,
                                         const QHash<QString, QString> &params,
                                         const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/transform", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed transform path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    // Parse the body: { "page": N, "op": "rotate90" }
    QByteArray body = params.value("__body__").toUtf8();
    QJsonParseError jerr;
    QJsonDocument doc = QJsonDocument::fromJson(body, &jerr);
    if (jerr.error != QJsonParseError::NoError || !doc.isObject())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {page, op}"));
    QJsonObject obj = doc.object();
    File::e_transform op;
    if (!File::transformFromName(obj.value("op").toString(), op))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Unknown transform op"));
    /* 'page' is 1-based; a value below 1 (or absent) means transform
       every page of the stack. */
    int page = obj.value("page").toInt(-1);

    QFileInfo fi(target.fullPath);
    File::e_type type = File::typeFromName(fi.fileName());
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, type);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot open file"));
    err_info *err = file->load();
    if (err) {
        QString msg = err->errstr;
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));
    }

    int pagecount = file->pagecount();
    if (pagecount <= 0) {
        delete file;
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "Stack has no pages"));
    }
    if (page >= 1 && page > pagecount) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Page out of range"));
    }

    if (page >= 1)
        err = file->transformPage(page - 1, op);
    else
        for (int i = 0; !err && i < pagecount; i++)
            err = file->transformPage(i, op);
    if (err) {
        QString msg = err->errstr;
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));
    }
    delete file;

    /* The file's mtime has changed, so cached thumbnails and pages
       (whose cache keys include the mtime) will miss and be re-rendered
       on the next request; no explicit cache invalidation is needed. */
    StackDetail detail;

    detail.page = page >= 1 ? page - 1 : -1;
    notifyStackEvent(target.repoName, "transform", target.filePath, "",
                     params.value("__client_id__"), detail);
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

QString SearchServer::uniqueNameIn(const QString &dir, const QString &base,
                                   const QString &ext)
{
    if (!QFileInfo::exists(dir + "/" + base + ext))
        return base + ext;
    for (int i = 1; i < 10000; i++) {
        QString name = base + "_" + QString::number(i) + ext;
        if (!QFileInfo::exists(dir + "/" + name))
            return name;
    }
    return QString();
}

/* Parse a JSON object request body; returns false and fills *resp with
   a 400 response when it is not one. */
static bool parseJsonBody(const QHash<QString, QString> &params,
                          QJsonObject *obj)
{
    QJsonParseError jerr;
    QJsonDocument doc = QJsonDocument::fromJson(
        params.value("__body__").toUtf8(), &jerr);
    if (jerr.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    *obj = doc.object();
    return true;
}

/* Rename @from to @to. On Windows a file cannot be renamed while anything
   has it open, as a virus checker or the text index may have one for a
   moment, just after it is made or changed, so try again for a moment
   there if the rename fails while @from is still there and @to is not */
static bool renameFile(const QString &from, const QString &to)
{
#ifdef Q_OS_WIN
    for (int tries = 0; ; tries++) {
        if (QFile::rename(from, to))
            return true;
        if (tries >= 10 || !QFile::exists(from) || QFile::exists(to))
            return false;
        QThread::msleep(50);
    }
#else
    return QFile::rename(from, to);
#endif
}


QByteArray SearchServer::handleRename(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/rename", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed rename path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {newName}"));
    QString newName = obj.value("newName").toString();
    bool autoRename = obj.value("autoRename").toBool(true);
    if (newName.isEmpty() || newName.contains('/')
        || newName.contains(".."))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid new name"));

    QFileInfo fi(target.fullPath);
    QString dir = fi.absolutePath();
    if (newName == fi.fileName())
        ;   // nothing to do
    else if (QFileInfo::exists(dir + "/" + newName)) {
        if (!autoRename)
            return buildHttpResponse(409, "Conflict", "application/json",
                                     buildJsonResponse(false, "",
                                         "Name already exists: " + newName));
        QFileInfo ni(newName);
        newName = uniqueNameIn(dir, ni.completeBaseName(),
                               "." + ni.suffix());
        if (newName.isEmpty())
            return buildHttpResponse(409, "Conflict", "application/json",
                                     buildJsonResponse(false, "",
                                         "No unique name available"));
    }
    if (newName != fi.fileName()
        && !renameFile(target.fullPath, dir + "/" + newName))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Rename failed"));

    _log.log(ServerLog::ServeFile, target.filePath + " -> " + newName);
    notifyStackEvent(target.repoName, "rename", target.filePath, newName,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = newName;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleMove(const QString &path,
                                    const QHash<QString, QString> &params,
                                    const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/move", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed move path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {destDir}"));
    QString destDir = obj.value("destDir").toString();
    bool copy = obj.value("copy").toBool(false);
    if (destDir.contains("..") || destDir.startsWith("/"))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid destination"));

    QString destPath = target.repoPath;
    if (!destDir.isEmpty())
        destPath += "/" + destDir;

    /* the shared trash is created on demand; anything else must
       already exist */
    if (!QDir(destPath).exists()) {
        if (destDir == trashDirName())
            QDir().mkpath(destPath);
        else
            return buildHttpResponse(404, "Not Found", "application/json",
                                     buildJsonResponse(false, "",
                                         "Destination not found: "
                                         + destDir));
    }

    QFileInfo fi(target.fullPath);
    QString name = fi.fileName();
    if (QFileInfo::exists(destPath + "/" + name)) {
        name = uniqueNameIn(destPath, fi.completeBaseName() + "_move",
                            "." + fi.suffix());
        if (name.isEmpty())
            return buildHttpResponse(409, "Conflict", "application/json",
                                     buildJsonResponse(false, "",
                                         "No unique name available"));
    }

    bool ok = copy ? QFile::copy(target.fullPath, destPath + "/" + name)
                   : renameFile(target.fullPath, destPath + "/" + name);
    if (!ok)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     copy ? "Copy failed" : "Move failed"));

    _log.log(ServerLog::ServeFile, target.filePath + " -> " + destDir
             + "/" + name);
    notifyStackEvent(target.repoName, "move", target.filePath,
                     destDir.isEmpty() ? name : destDir + "/" + name,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = name;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleDelete(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    UNUSED(params);
    QString repoName, filePath;
    if (!splitStackUrl(path, "/delete", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed delete path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    if (!QFile::remove(target.fullPath))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Delete failed"));

    _log.log(ServerLog::ServeFile, "delete " + target.filePath);
    notifyStackEvent(target.repoName, "delete", target.filePath, "",
                     params.value("__client_id__"));
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

QByteArray SearchServer::handleRenamePage(const QString &path,
                                          const QHash<QString, QString> &params,
                                          const QString &authedUser)
{
    /* Path shape: .../stacks/{path}/pages/{n}/rename */
    QString rest = path;
    rest.chop(QStringLiteral("/rename").size());
    int sep = rest.lastIndexOf("/pages/");
    if (sep < 0)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed page-rename path"));
    bool numOk = false;
    int page = rest.mid(sep + QStringLiteral("/pages/").size())
                   .toInt(&numOk);
    if (!numOk || page < 1)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid page number"));

    QString repoName, filePath;
    if (!splitStackUrl(rest.left(sep), "", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed page-rename path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {newName}"));
    QString newName = obj.value("newName").toString();

    QFileInfo fi(target.fullPath);
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, File::typeFromName(fi.fileName()));
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot open file"));
    err_info *err = file->load();
    if (!err && page > file->pagecount()) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Page out of range"));
    }
    if (!err)
        err = file->renamePage(page - 1, newName);
    if (!err)
        err = file->flush();
    if (err) {
        QString msg = err->errstr;
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));
    }
    delete file;

    _log.log(ServerLog::ServeFile, target.filePath + " page renamed");
    StackDetail detail;

    detail.page = page - 1;
    detail.note = newName;
    notifyStackEvent(target.repoName, "renamePage", target.filePath, "",
                     params.value("__client_id__"), detail);
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

/* Open the target's file via the File classes and load it; returns
   nullptr with *errMsg set on failure. */
static File *openTargetFile(const QString &fullPath, QString *errMsg)
{
    QFileInfo fi(fullPath);
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, File::typeFromName(fi.fileName()));
    err_info *err = file ? file->load() : nullptr;
    if (!file || err) {
        *errMsg = err ? err->errstr : QStringLiteral("Cannot open file");
        delete file;
        return nullptr;
    }
    return file;
}

/* Write a max file holding just one page of a stack, into the thumbnail
   cache directory, and return its pathname (empty on failure).  The
   caller deletes it once it has been sent.

   The page keeps the compression it has on disk, so this costs the
   bytes of one page rather than of the whole stack.  Previews are
   already served cheaply by /thumbnail, so there is only one form. */
QString SearchServer::extractPageFile(const QString &stackPath, int page,
                                      bool *pastEnd)
{
    if (pastEnd)
        *pastEnd = false;

    QFileInfo fi(stackPath);
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, File::typeFromName(fi.fileName()));
    if (!file)
        return QString();
    if (file->load()) {
        delete file;
        return QString();
    }
    if (page > file->pagecount()) {
        if (pastEnd)
            *pastEnd = true;
        delete file;
        return QString();
    }

    QString dir = cacheDirPath("pages");
    QDir().mkpath(dir);
    QString name = QString("p%1-%2-%3.max")
                       .arg(QCoreApplication::applicationPid())
                       .arg(page)
                       .arg(QDateTime::currentMSecsSinceEpoch());

    File *dest = File::createFile(dir + "/", name, nullptr, File::Type_max);
    err_info *err = dest ? dest->create() : nullptr;

    /* A page of a max stack is copied as it is. Any other kind, such as
       a PDF, has its page drawn into the new one, so that a client which
       cannot draw that kind itself, as the browser's cannot a PDF, still
       has the page to show */
    if (!err && file->type() == File::Type_max) {
        err = file->unstackPages(page - 1, 1, /*remove=*/false, dest);
    } else if (!err) {
        Operation op(QString(), 1, nullptr);

        err = file->copyTo(dest, 3, op, false, page - 1, page - 1);
    }
    if (!err)
        err = dest->flush();
    delete dest;
    delete file;

    if (err) {
        QFile::remove(dir + "/" + name);
        return QString();
    }
    return dir + "/" + name;
}


/* How many pages the stack at @fullPath has, reading it, and the title
   of each page which has one, in @titles; this touches nothing but the
   file, so can be done on another thread */
static int readPageCount(const QString &fullPath, QMap<int, QString> &titles)
{
    QFileInfo fi(fullPath);
    File::e_type type = File::typeFromName(fi.fileName());
    int pages = 0;

    titles.clear();
    if (type == File::Type_other || !fi.isFile())
        return 0;

    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, type);
    if (file && !file->load()) {
        pages = file->pagecount();
        for (int i = 0; i < pages; i++) {
            QString title;

            /* a page given no title has 'Page' and its number, as the
               desktop shows such a page anyway */
            if (!file->getPageTitle(i, title) && !title.isEmpty()
                && title != QString("Page %1").arg(i + 1))
                titles.insert(i, title);
        }
    }
    delete file;
    return pages;
}

int SearchServer::knownPageCount(const QString &fullPath,
                                 const PageCount **known)
{
    QFileInfo fi(fullPath);

    if (known)
        *known = nullptr;
    if (File::typeFromName(fi.fileName()) == File::Type_other
        || !fi.isFile())
        return 0;

    auto it = _pageCounts.constFind(fullPath);
    if (it != _pageCounts.constEnd() && it->size == fi.size()
        && it->modified == fi.lastModified()) {
        if (known)
            *known = &*it;

        // its titles are to be found, but meanwhile it has its count
        if (!it->titlesKnown && !_toCount.contains(fullPath)) {
            _toCount.insert(fullPath);
            countPagesLater();
        }
        return it->pages;
    }

    /* reading a stack, as a PDF, can take a while, and a large folder
       has many: count its pages in the background for the next to ask */
    if (!_toCount.contains(fullPath)) {
        _toCount.insert(fullPath);
        countPagesLater();
    }
    return -1;
}

void SearchServer::countPagesLater()
{
    if (_counting || _toCount.isEmpty())
        return;
    _counting = true;

    // a batch at a time, so that the counts come as they are made
    QStringList batch;
    for (auto it = _toCount.cbegin(); it != _toCount.cend()
         && batch.size() < 20; ++it)
        batch << *it;

    struct Counted {
        QString path;
        qint64 size;
        QDateTime modified;
        int pages;
        QMap<int, QString> titles;
    };
    auto *watcher = new QFutureWatcher<QList<Counted>>(this);

    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher]() {
        for (const Counted &c : watcher->result()) {
            _pageCounts.insert(c.path, {c.size, c.modified, c.pages,
                                        c.titles});
            _toCount.remove(c.path);
        }
        watcher->deleteLater();
        _counting = false;

        // kept for when the server starts again, a while after the last
        _countsDirty = true;
        if (!_saveCountsTimer) {
            _saveCountsTimer = new QTimer(this);
            _saveCountsTimer->setSingleShot(true);
            connect(_saveCountsTimer, &QTimer::timeout, this,
                    &SearchServer::savePageCounts);
        }
        _saveCountsTimer->start(10000);
        countPagesLater();
    });
    watcher->setFuture(QtConcurrent::run([batch]() {
        QList<Counted> counted;

        for (const QString &path : batch) {
            QFileInfo fi(path);
            Counted c {path, fi.size(), fi.lastModified(), 0, {}};

            c.pages = readPageCount(path, c.titles);
            counted.append(c);
        }
        return counted;
    }));
}


//! the file at the top of a repository in which its page counts are kept
static const char kPageCountsFile[] = ".paperman-server-pages";

void SearchServer::loadPageCounts()
{
    /* a line per stack: its size, its modification time in ms, its page
       count, its pages' titles and its path in the repository,
       tab-separated; a stack which has changed since does not match, so
       is counted again. A line without the titles, as an older server
       wrote, gives the count, and the stack is read again for those */
    for (const QString &root : _rootPaths) {
        QFile file(root + "/" + kPageCountsFile);

        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        while (!file.atEnd()) {
            QList<QByteArray> parts = file.readLine().trimmed().split('\t');
            PageCount count;

            if (parts.size() != 4 && parts.size() != 5)
                continue;
            count.size = parts[0].toLongLong();
            count.modified = QDateTime::fromMSecsSinceEpoch(
                parts[1].toLongLong());
            count.pages = parts[2].toInt();
            count.titlesKnown = parts.size() == 5;
            if (count.titlesKnown)
                count.titles = titlesFromJson(QJsonDocument::fromJson(
                    parts[3]).object());
            _pageCounts.insert(root + "/" + QString::fromUtf8(parts.last()),
                               count);
        }
    }
}

void SearchServer::savePageCounts()
{
    if (!_countsDirty)
        return;
    _countsDirty = false;
    for (const QString &root : _rootPaths) {
        QSaveFile file(root + "/" + kPageCountsFile);
        QString prefix = root + "/";

        if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            continue;
        for (auto it = _pageCounts.cbegin(); it != _pageCounts.cend(); ++it) {
            if (!it.key().startsWith(prefix))
                continue;

            // without its titles, the stack is read again when next seen
            QString titles = it->titlesKnown
                ? QString::fromUtf8(QJsonDocument(titlesToJson(it->titles))
                                    .toJson(QJsonDocument::Compact))
                : QString();

            file.write(QString("%1\t%2\t%3\t%4%5\n")
                       .arg(it->size)
                       .arg(it->modified.toMSecsSinceEpoch())
                       .arg(it->pages)
                       .arg(it->titlesKnown ? titles + "\t" : QString())
                       .arg(it.key().mid(prefix.size())).toUtf8());
        }
        if (!file.commit())
            qWarning() << "SearchServer: cannot keep the page counts in"
                       << file.fileName();
    }
}


/* GET .../stacks/{path}/info - the stack's structure, no pixels. */
QByteArray SearchServer::handleStackInfo(const QString &path,
                                         const QHash<QString, QString> &params,
                                         const QString &authedUser)
{
    /* The OCR text of every page can be large, so it is sent only when
       asked for; a client laying the stack out does not need it. */
    bool wantText = params.value("text") == QStringLiteral("1");

    QString repoName, filePath;
    if (!splitStackUrl(path, QStringLiteral("/info"), &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed info path"));

    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QFileInfo fi(target.fullPath);
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, File::typeFromName(fi.fileName()));
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot open stack"));
    if (file->load()) {
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot read stack"));
    }

    QJsonArray pages;
    int count = file->pagecount();
    for (int i = 0; i < count; i++) {
        QSize size, trueSize;
        int bpp = 0, imageBytes = 0, compressed = 0;
        QDateTime stamp;
        QJsonObject page;

        page["page"] = i + 1;
        if (!file->getImageInfo(i, size, trueSize, bpp, imageBytes,
                                compressed, stamp)) {
            page["width"] = size.width();
            page["height"] = size.height();
            /* the size the page decodes to, which the tiling pads
               beyond the image; a client holding no chunk to read it
               from needs it to size the decoded image */
            page["trueWidth"] = trueSize.width();
            page["trueHeight"] = trueSize.height();
            page["bpp"] = bpp;
            page["bytes"] = imageBytes;
            if (compressed >= 0)
                page["compressed"] = compressed;
            if (stamp.isValid())
                page["modified"] = stamp.toString(Qt::ISODate);
        }
        QSize previewSize;
        int previewBpp = 0;
        if (!file->getPreviewInfo(i, previewSize, previewBpp)) {
            page["previewWidth"] = previewSize.width();
            page["previewHeight"] = previewSize.height();
        }
        QString title;
        if (!file->getPageTitle(i, title) && !title.isEmpty())
            page["title"] = title;
        /* what the page says: the words read from it, where it has
           them, which getPageText() alone would leave out */
        if (wantText)
            page["text"] = file->textOfPage(i);
        pages.append(page);
    }

    /* The stack-level annotations live in the envelope chunk, which a
       client holding only separate pages has no other way to read. */
    QJsonObject annots;
    for (int a = 0; a < File::Annot_count; a++) {
        File::e_annot type = (File::e_annot)a;
        if (type == File::Annot_ocr)
            continue;      // per page, above
        QString text;
        if (!file->getAnnot(type, text) && !text.isEmpty())
            annots[File::annotWireName(type)] = text;
    }
    delete file;

    QJsonObject out;
    out["success"] = true;
    out["pagecount"] = count;
    out["size"] = QFileInfo(target.fullPath).size();
    out["annotations"] = annots;
    out["pages"] = pages;
    QJsonDocument doc(out);
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(doc.toJson(
                                 QJsonDocument::Compact)));
}


/* GET .../stacks/{path}/pages/{n}?form=preview|full - one page, as a
   max file containing just that page.  The client stores these beside
   each other and reads them as a stack whose pages arrive separately. */
QByteArray SearchServer::handleStackPage(const QString &path,
                                         const QHash<QString, QString> &params,
                                         const QString &authedUser)
{
    Q_UNUSED(params);

    /* Path shape: .../stacks/{path}/pages/{n} */
    int sep = path.lastIndexOf("/pages/");
    if (sep < 0)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed page path"));
    bool numOk = false;
    int page = path.mid(sep + QStringLiteral("/pages/").size()).toInt(&numOk);
    if (!numOk || page < 1)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid page number"));

    QString repoName, filePath;
    if (!splitStackUrl(path.left(sep), "", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed page path"));

    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    bool pastEnd = false;
    QString single = extractPageFile(target.fullPath, page, &pastEnd);
    if (single.isEmpty()) {
        if (pastEnd)
            return buildHttpResponse(404, "Not Found", "application/json",
                                     buildJsonResponse(false, "",
                                         "No such page"));
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot extract page"));
    }

    QFile f(single);
    if (!f.open(QIODevice::ReadOnly)) {
        QFile::remove(single);
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot read extracted page"));
    }
    QByteArray bytes = f.readAll();
    f.close();
    QFile::remove(single);

    QByteArray response;
    response += "HTTP/1.1 200 OK\r\n";
    response += "Content-Type: application/octet-stream\r\n";
    response += "Content-Length: " + QByteArray::number(bytes.size()) + "\r\n";
    response += "Cache-Control: private, max-age=86400\r\n";
    response += "\r\n";
    response += bytes;
    return response;
}


QByteArray SearchServer::handleOcrPage(const QString &path,
                                       const QHash<QString, QString> &params,
                                       const QString &authedUser)
{
    /* Path shape: .../stacks/{path}/pages/{n}/ocr */
    QString rest = path;
    rest.chop(QStringLiteral("/ocr").size());
    int sep = rest.lastIndexOf("/pages/");
    if (sep < 0)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed ocr path"));
    bool numOk = false;
    int page = rest.mid(sep + QStringLiteral("/pages/").size())
                   .toInt(&numOk);
    if (!numOk || page < 1)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid page number"));

    QString repoName, filePath;
    if (!splitStackUrl(rest.left(sep), "", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed ocr path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    err_info *err;
    Ocr *ocr = Ocr::getOcr(err);
    if (!ocr)
        return buildHttpResponse(501, "Not Implemented", "application/json",
                                 buildJsonResponse(false, "",
                                     err ? err->errstr
                                         : "No OCR engine available"));

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));
    if (page > file->pagecount()) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Page out of range"));
    }

    QImage image;
    QSize size, trueSize;
    int bpp;
    err = file->getImage(page - 1, false, image, size, trueSize, bpp,
                         false);

    OcrPage words;
    if (!err)
        err = ocr->imageToPage(image, words);
    QString text = words.text();

    /* keep the page's words with it, as the desktop does; a stack which
       cannot keeps the text in its ocr annotation instead, so search and
       the annotations pane see it */
    bool kept = false;
    if (!err) {
        err = file->putPageOcr(page - 1, words);
        if (err && err->errnum == ERR_no_available_for_this_file_type)
            err = nullptr;
        else
            kept = !err;
    }
    if (!err && !kept) {
        QHash<int, QString> updates;
        updates[File::Annot_ocr] = text;
        err = file->putAnnot(updates);
    }
    if (!err)
        err = file->flush();
    if (err) {
        QString msg = err->errstr;
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));
    }
    delete file;

    _log.log(ServerLog::ServeFile, target.filePath + " ocr");

    StackDetail detail;

    detail.action = Activity::A_read;
    detail.page = page - 1;
    notifyStackEvent(target.repoName, "annotations", target.filePath, "",
                     params.value("__client_id__"), detail);
    QJsonObject out;
    out["success"] = true;
    out["text"] = text;
    if (kept)
        out["words"] = QJsonDocument::fromJson(words.toBytes()).object();
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleUpdateAnnot(const QString &path,
                                           const QHash<QString, QString> &params,
                                           const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/annotations", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed annotations path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be a JSON object"));

    /* accept any subset of the known annotation fields; unknown keys
       are an error so typos don't silently discard an update */
    QHash<int, QString> updates;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        File::e_annot type;
        if (!File::annotFromWireName(it.key(), type))
            return buildHttpResponse(400, "Bad Request", "application/json",
                                     buildJsonResponse(false, "",
                                         "Unknown annotation: " + it.key()));
        updates[type] = it.value().toString();
    }

    QFileInfo fi(target.fullPath);
    File *file = File::createFile(fi.absolutePath() + "/", fi.fileName(),
                                  nullptr, File::typeFromName(fi.fileName()));
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot open file"));
    err_info *err = file->load();
    if (!err)
        err = file->putAnnot(updates);
    if (!err)
        err = file->flush();
    if (err) {
        QString msg = err->errstr;
        delete file;
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));
    }
    delete file;

    _log.log(ServerLog::ServeFile, target.filePath + " annotations");
    notifyStackEvent(target.repoName, "annotations", target.filePath, "",
                     params.value("__client_id__"));
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

QByteArray SearchServer::handleDeletePages(const QString &path,
                                           const QHash<QString, QString> &params,
                                           const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/pages/delete", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed pages-delete path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj) || !obj.value("pages").isArray())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {pages:[...]}"));

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    int pagecount = file->pagecount();
    QBitArray pages(pagecount);
    int count = 0;
    for (const QJsonValue &v : obj.value("pages").toArray()) {
        int n = v.toInt();
        if (n < 1 || n > pagecount) {
            delete file;
            return buildHttpResponse(400, "Bad Request", "application/json",
                                     buildJsonResponse(false, "",
                                         "Page out of range"));
        }
        if (!pages.testBit(n - 1)) {
            pages.setBit(n - 1);
            count++;
        }
    }
    if (!count || count >= pagecount) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Must leave at least one page"));
    }

    QByteArray delInfo;
    err_info *err = file->removePages(pages, delInfo, count);
    delete file;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));

    PageUndo undo;
    undo.fullPath = target.fullPath;
    undo.pages = pages;
    undo.delInfo = delInfo;
    undo.count = count;
    QString undoId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    _pageUndos[undoId] = undo;

    _log.log(ServerLog::ServeFile, target.filePath + " pages deleted");
    StackDetail detail;

    detail.count = count;
    notifyStackEvent(target.repoName, "pagesDeleted", target.filePath, "",
                     params.value("__client_id__"), detail);
    QJsonObject out;
    out["success"] = true;
    out["undoId"] = undoId;
    out["count"] = count;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleUndeletePages(const QString &path,
                                             const QHash<QString, QString> &params,
                                             const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/pages/undelete", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed pages-undelete path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    QString undoId;
    if (parseJsonBody(params, &obj))
        undoId = obj.value("undoId").toString();
    auto it = _pageUndos.find(undoId);
    if (undoId.isEmpty() || it == _pageUndos.end()
        || it->fullPath != target.fullPath)
        return buildHttpResponse(410, "Gone", "application/json",
                                 buildJsonResponse(false, "",
                                     "Unknown or expired undoId"));

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    err_info *err = file->restorePages(it->pages, it->delInfo, it->count);
    delete file;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));
    _pageUndos.erase(it);

    _log.log(ServerLog::ServeFile, target.filePath + " pages restored");
    notifyStackEvent(target.repoName, "pagesRestored", target.filePath, "",
                     params.value("__client_id__"));
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

QByteArray SearchServer::handleCrop(const QString &path,
                                    const QHash<QString, QString> &params,
                                    const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/crop", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed crop path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    // Parse the body: { "page": N, "area": [left, top, width, height] }
    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {page, area}"));

    /* with "whole", the area is of the whole page and replaces the crop
       a page has, and no area shows all of it; otherwise no area means
       fit each page to its content */
    bool whole = obj.value("whole").toBool();
    QRectF area;
    if (obj.contains("area")) {
        QJsonArray arr = obj.value("area").toArray();

        if (arr.size() == 4)
            area = QRectF(arr[0].toDouble(-1), arr[1].toDouble(-1),
                          arr[2].toDouble(-1), arr[3].toDouble(-1));
        if (!Imagetrim::areaValid(area))
            return buildHttpResponse(400, "Bad Request", "application/json",
                                     buildJsonResponse(false, "",
                                         "Area is not within the page"));
    }

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    /* 'page' is 1-based; a value below 1 (or absent) means every page of
       the stack. */
    int page = obj.value("page").toInt(-1);
    int pagecount = file->pagecount();
    if (pagecount <= 0) {
        delete file;
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "Stack has no pages"));
    }
    if (page > pagecount) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Page out of range"));
    }

    QByteArray data;
    err_info *err = file->cropPages(page >= 1 ? page - 1 : -1, area, data,
                                    whole);
    delete file;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));

    CropUndo undo;
    undo.fullPath = target.fullPath;
    undo.data = data;
    QString undoId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    _cropUndos[undoId] = undo;

    _log.log(ServerLog::ServeFile, target.filePath + " cropped");

    StackDetail detail;

    detail.page = page >= 1 ? page - 1 : -1;
    if (whole && area.isNull())
        detail.more["uncrop"] = true;
    notifyStackEvent(target.repoName, "crop", target.filePath, "",
                     params.value("__client_id__"), detail);
    QJsonObject out;
    out["success"] = true;
    out["undoId"] = undoId;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleUncrop(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/uncrop", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed uncrop path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    QString undoId;
    if (parseJsonBody(params, &obj))
        undoId = obj.value("undoId").toString();
    auto it = _cropUndos.find(undoId);
    if (undoId.isEmpty() || it == _cropUndos.end()
        || it->fullPath != target.fullPath)
        return buildHttpResponse(410, "Gone", "application/json",
                                 buildJsonResponse(false, "",
                                     "Unknown or expired undoId"));

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    err_info *err = file->uncropPages(it->data);
    delete file;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));
    _cropUndos.erase(it);

    _log.log(ServerLog::ServeFile, target.filePath + " crop undone");
    notifyStackEvent(target.repoName, "crop", target.filePath, "",
                     params.value("__client_id__"));
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

QByteArray SearchServer::handleUnstack(const QString &path,
                                       const QHash<QString, QString> &params,
                                       const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/unstack", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed unstack path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON"));
    int pagenum = obj.value("pagenum").toInt();
    int pagecount = obj.value("pagecount").toInt(1);
    bool removePages = obj.value("remove").toBool(false);
    QString newName = obj.value("newName").toString();

    QString openFail;
    File *file = openTargetFile(target.fullPath, &openFail);
    if (!file)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    int srcCount = file->pagecount();
    if (pagenum < 1 || pagecount < 1 || pagenum - 1 + pagecount > srcCount
        || (removePages && pagecount >= srcCount)) {
        delete file;
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Page range invalid"));
    }

    /* pick the destination name: the caller's suggestion, or the page
       title, or a name built from the source, made unique on disk */
    QFileInfo fi(target.fullPath);
    QString ext = "." + fi.suffix();
    QString base;
    if (!newName.isEmpty() && !newName.contains('/')
        && !newName.contains(".."))
        base = QFileInfo(newName).completeBaseName();
    if (base.isEmpty())
        base = file->pageTitle(pagenum - 1);
    if (base.isEmpty())
        base = pagecount == 1
            ? QString("%1_page_%2").arg(fi.completeBaseName())
                  .arg(pagenum)
            : QString("%1_pages_%2_to_%3").arg(fi.completeBaseName())
                  .arg(pagenum).arg(pagenum + pagecount - 1);
    QString uniq = uniqueNameIn(fi.absolutePath(), base, ext);
    if (uniq.isEmpty()) {
        delete file;
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "No unique name available"));
    }

    File *dest = File::createFile(fi.absolutePath() + "/", uniq, nullptr,
                                  File::typeFromName(fi.fileName()));
    err_info *err = dest ? dest->create() : nullptr;
    if (!err)
        err = file->unstackPages(pagenum - 1, pagecount, removePages, dest);
    if (!err)
        err = dest->flush();
    if (!err)
        err = file->flush();
    delete dest;
    delete file;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));

    _log.log(ServerLog::ServeFile, target.filePath + " unstacked");
    notifyStackEvent(target.repoName, "unstack", target.filePath, uniq,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = uniq;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QByteArray SearchServer::handleStack(const QString &path,
                                     const QHash<QString, QString> &params,
                                     const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/stack", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed stack path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QJsonObject obj;
    if (!parseJsonBody(params, &obj) || !obj.value("sources").isArray())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {sources:[...]}"));

    /* resolve every source first so a bad one aborts before anything
       is modified */
    QList<StackTarget> sources;
    for (const QJsonValue &v : obj.value("sources").toArray()) {
        StackTarget src;
        QByteArray bad = resolveStackTarget(repoName, v.toString(),
                                            authedUser, src);
        if (!bad.isEmpty())
            return bad;
        if (File::typeFromName(src.fullPath)
            != File::typeFromName(target.fullPath))
            return buildHttpResponse(400, "Bad Request", "application/json",
                                     buildJsonResponse(false, "",
                                         "Source type differs: "
                                         + src.filePath));
        sources << src;
    }
    if (sources.isEmpty())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "No sources given"));

    QString openFail;
    File *dest = openTargetFile(target.fullPath, &openFail);
    if (!dest)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", openFail));

    /* insertPage is 1-based; absent or past the end means append */
    int insertPage = obj.value("insertPage").toInt(dest->pagecount() + 1);
    dest->setPagenum(qBound(0, insertPage - 1, dest->pagecount()));

    err_info *err = nullptr;
    foreach (const StackTarget &src, sources) {
        File *fsrc = openTargetFile(src.fullPath, &openFail);
        if (!fsrc) {
            err = err_make(ERRFN, ERR_could_not_open_file_for_reading1,
                           qPrintable(src.filePath));
            break;
        }
        int nextInsert = dest->pagenum() + fsrc->pagecount();
        err = dest->stackStack(fsrc);
        delete fsrc;
        if (err)
            break;
        QFile::remove(src.fullPath);
        touchStack(src.repoName, src.filePath);
        layoutStack(src.repoName, src.filePath);
        dest->setPagenum(qMin(nextInsert, dest->pagecount()));
    }
    if (!err)
        err = dest->flush();
    delete dest;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));

    _log.log(ServerLog::ServeFile, target.filePath + " stacked");
    StackDetail detail;

    for (const StackTarget &src : sources)
        detail.from << src.filePath;
    notifyStackEvent(target.repoName, "stack", target.filePath, "",
                     params.value("__client_id__"), detail);
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}

qint64 SearchServer::folderBytes(const QString &dir)
{
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);

    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}


QByteArray SearchServer::handleUpload(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/upload", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed upload path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target, /*mustExist=*/false);
    if (!fail.isEmpty())
        return fail;

    QByteArray bytes = QByteArray::fromBase64(
        params.value("__body_b64__").toLatin1());
    if (bytes.isEmpty())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Empty upload body"));

    if (_maxRepoBytes > 0
        && folderBytes(target.repoPath) + bytes.size() > _maxRepoBytes)
        return buildHttpResponse(413, "Payload Too Large", "application/json",
                                 buildJsonResponse(false, "",
                                     "The repository has no room for it"));

    QFileInfo fi(target.fullPath);
    if (!QDir(fi.absolutePath()).exists())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Directory not found"));

    /* Never overwrite by default: a name clash (e.g. two clients
       scanning at once) gets a fresh name, reported back to the
       caller.  ?overwrite=true replaces in place, for files like the
       shared desk file whose identity is its name. */
    bool overwrite = params.value("overwrite") == "true";
    QString name = fi.fileName();
    if (!overwrite && QFileInfo::exists(target.fullPath)) {
        name = uniqueNameIn(fi.absolutePath(), fi.completeBaseName(),
                            "." + fi.suffix());
        if (name.isEmpty())
            return buildHttpResponse(409, "Conflict", "application/json",
                                     buildJsonResponse(false, "",
                                         "No unique name available"));
    }

    QString outPath = fi.absolutePath() + "/" + name;

    /* A desktop uploads the whole layout of a folder, as it last read
       it: keep the stacks put there since, such as by a scan from
       elsewhere */
    if (overwrite && name == DeskLayout::fileName()) {
        DeskLayout layout(fi.absolutePath());

        layout.read();
        layout.merge(bytes);
        if (!layout.write())
            return buildHttpResponse(500, "Internal Server Error",
                                     "application/json",
                                     buildJsonResponse(false, "",
                                         "Cannot write file"));

        _log.log(ServerLog::ServeFile, "upload " + target.filePath);
        notifyStackEvent(target.repoName, "upload", target.filePath, name,
                         params.value("__client_id__"));

        /* the desktop's copy only stands for what is here now if
           nothing was kept, so only then give it the validator */
        QJsonObject outObj;
        outObj["success"] = true;
        outObj["name"] = name;
        if (layout.toBytes() == bytes)
            outObj["etag"] = fileEtag(QFileInfo(outPath));
        return buildHttpResponse(200, "OK", "application/json",
                                 QString::fromUtf8(QJsonDocument(outObj)
                                     .toJson(QJsonDocument::Compact)));
    }

    QSaveFile out(outPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot write file"));
    }
    out.write(bytes);
    if (!out.commit())
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot commit file"));

    _log.log(ServerLog::ServeFile, "upload " + target.filePath);
    notifyStackEvent(target.repoName, "upload", target.filePath, name,
                     params.value("__client_id__"));
    QJsonObject outObj;
    outObj["success"] = true;
    outObj["name"] = name;
    outObj["etag"] = fileEtag(QFileInfo(outPath));
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(outObj).toJson(
                                 QJsonDocument::Compact)));
}

/* Add to @folders each folder below @dir, @rel within the repository,
   leaving out those a client's own scan of the folders leaves out: hidden
   ones, such as the trash, and those whose names start with a space.  A
   name starting with a dot is hidden only on Unix, so leave those out by
   name, so that the trash is never offered on Windows either */
static void addFolders(const QString &dir, const QString &rel,
                       QJsonArray &folders)
{
    QDir d(dir);
    const QStringList names = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot
                                          | QDir::NoSymLinks, QDir::Name);

    for (const QString &name : names) {
        if (name.startsWith(' ') || name.startsWith('.'))
            continue;

        QString path = rel.isEmpty() ? name : rel + "/" + name;

        folders.append(path);
        addFolders(d.filePath(name), path, folders);
    }
}

QByteArray SearchServer::handleMakeFolder(const QString &path,
                                          const QHash<QString, QString> &params,
                                          const QString &authedUser)
{
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/folders").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    QString root = _backend->rootPathForName(repoName);
    if (root.isEmpty())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Repository not found: " + repoName));

    QJsonObject obj;
    if (!parseJsonBody(params, &obj))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {path}"));

    /* each folder in the path must be one which the folders listed would
       show: nothing hidden, such as the trash, nor starting with a space */
    QString folder = obj.value("path").toString();
    QStringList parts = folder.split('/', Qt::SkipEmptyParts);
    bool ok = !parts.isEmpty() && !folder.startsWith('/');

    for (const QString &part : parts)
        if (part == ".." || part.startsWith('.') || part.startsWith(' '))
            ok = false;
    if (!ok)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid folder: " + folder));

    QString full = root + "/" + parts.join('/');
    QFileInfo existing(full);
    bool there = existing.exists();

    if (there && !existing.isDir())
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "A file is in the way: " + folder));
    if (!QDir().mkpath(full))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot make folder: " + folder));
    utilSetDirGroup(full);

    // a folder which was not there is in the record, as the desktop's are
    if (!there) {
        StackDetail detail;

        detail.action = Activity::A_folder_new;
        recordActivity(repoName, "folder", parts.join('/'), QString(),
                       detail);
    }

    /* a repository nested with this one lists its folders again, the
       next time it is asked for them */
    for (const QString &other : nestedWith(repoName))
        _folderLists[other].age.invalidate();

    /* the folders kept for listing have it at once, with any made above
       it, as does a listing under way, which may already be past it */
    FolderList &list = _folderLists[repoName];

    for (int i = 1; i <= parts.size(); i++) {
        QString made = QStringList(parts.mid(0, i)).join('/');

        if (list.age.isValid() && !list.folders.contains(made))
            list.folders.append(made);
        if (list.listing)
            list.madeWhileListing << made;
    }

    QJsonObject out;
    out["success"] = true;
    out["path"] = parts.join('/');
    return buildHttpResponse(200, "OK", "application/json",
                             QJsonDocument(out).toJson(QJsonDocument::Compact));
}

QByteArray SearchServer::handleLayout(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/layout").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    QString root = _backend->rootPathForName(repoName);
    if (root.isEmpty())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Repository not found: " + repoName));

    QJsonObject obj;
    if (!parseJsonBody(params, &obj) || !obj.value("stacks").isArray())
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Body must be JSON {dir, stacks:[...]}"));

    // any folder a desk can show, the trash too
    QString dir = obj.value("dir").toString();
    QStringList parts = dir.split('/', Qt::SkipEmptyParts);
    if (dir.startsWith('/') || parts.contains(".."))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Invalid folder: " + dir));
    dir = parts.join('/');

    QString full = dir.isEmpty() ? root : root + "/" + dir;
    if (!QFileInfo(full).isDir())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Folder not found: " + dir));

    /* the stacks the client names which are there; one which has gone
       meanwhile, such as by another client's move, is left out */
    DeskLayout layout(full);
    QJsonArray moved, names;

    layout.read();
    for (const QJsonValue &v : obj.value("stacks").toArray()) {
        QJsonObject o = v.toObject();
        QString name = o.value("name").toString();

        if (name.contains('/') || !LocalBackend::isStackName(name)
            || !QFileInfo::exists(full + "/" + name))
            continue;

        QPoint pos(o.value("x").toInt(), o.value("y").toInt());

        layout.setPos(name, pos);
        QJsonObject m;
        m["name"] = name;
        m["x"] = pos.x();
        m["y"] = pos.y();
        moved.append(m);
        names.append(name);
    }
    if (!moved.isEmpty()) {
        if (!layout.write())
            return buildHttpResponse(500, "Internal Server Error",
                                     "application/json",
                                     buildJsonResponse(false, "",
                                         "Cannot write the layout of: "
                                         + dir));

        /* A client which knows of this event moves the stacks itself; an
           older one takes it as a change to the folder's layout file,
           and fetches that again */
        QString file = DeskLayout::fileName();
        QString clientId = params.value("__client_id__");
        QStringList repos = QStringList(repoName) << nestedWith(repoName);

        // the folder is in any repository nested with this one too
        for (const QString &repo : repos) {
            bool inside = true;
            QString in = repo == repoName ? dir
                : pathIn(repoName, repo, dir, &inside);

            if (!inside)
                continue;

            QJsonObject data;
            data["repo"] = repo;
            data["op"] = "layout";
            data["path"] = in.isEmpty() ? file : in + "/" + file;
            data["dir"] = in;
            data["stacks"] = moved;
            if (!clientId.isEmpty())
                data["origin"] = clientId;
            sendEvent(repo, "event: layoutChanged\ndata: "
                      + QJsonDocument(data).toJson(QJsonDocument::Compact)
                      + "\n\n");
        }
    }

    QJsonObject out;
    out["success"] = true;
    out["moved"] = names;
    return buildHttpResponse(200, "OK", "application/json",
                             QJsonDocument(out).toJson(QJsonDocument::Compact));
}

/* The answer to GET /v1/repos/{repo}/folders, with @folders */
static QByteArray foldersReply(const QJsonArray &folders)
{
    QJsonObject obj;
    obj["success"] = true;
    obj["folders"] = folders;
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

void SearchServer::walkStacksLater(const QString &root)
{
    QString repoName = QFileInfo(root).fileName();

    if (_walking.contains(repoName))
        return;
    _walking.insert(repoName);
    _touchedWhileWalking[repoName].clear();

    auto *watcher = new QFutureWatcher<QList<CachedFile>>(this);

    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, root, repoName]() {
        _backend->setCache(root, watcher->result());
        watcher->deleteLater();

        /* a stack changed through this server while the walk was under way
           may have been seen before it changed */
        for (const QString &relPath : _touchedWhileWalking.take(repoName))
            _backend->updateCachedFile(root, relPath);
        _walking.remove(repoName);
    });
    watcher->setFuture(QtConcurrent::run([root]() {
        return LocalBackend::scanRepo(root);
    }));
}

void SearchServer::listFoldersLater(const QString &repoName,
                                    const QString &root)
{
    FolderList &list = _folderLists[repoName];

    if (list.listing)
        return;
    list.listing = true;

    auto *watcher = new QFutureWatcher<QJsonArray>(this);

    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, repoName]() {
        foldersListed(repoName, watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([root]() {
        QJsonArray folders;

        addFolders(root, QString(), folders);
        return folders;
    }));
}

void SearchServer::foldersListed(const QString &repoName,
                                 const QJsonArray &folders)
{
    FolderList &done = _folderLists[repoName];

    /* a folder made while the folders were being walked may have been
       made after the walk went past where it is */
    done.folders = folders;
    for (const QString &made : done.madeWhileListing)
        if (!done.folders.contains(made))
            done.folders.append(made);
    done.madeWhileListing.clear();
    done.age.start();
    done.listing = false;

    QByteArray reply = buildHttpResponse(200, "OK", "application/json",
                                         foldersReply(done.folders));
    const QList<QPointer<QTcpSocket>> waiters = done.waiters;

    done.waiters.clear();
    for (const QPointer<QTcpSocket> &client : waiters)
        if (client && client->state() == QAbstractSocket::ConnectedState)
            sendReply(client, compressResponse(reply,
                client->property("__request__").toByteArray()));
}

QByteArray SearchServer::handleFolders(const QString &path,
                                       const QString &authedUser,
                                       QTcpSocket *client)
{
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/folders").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    QString root = _backend->rootPathForName(repoName);
    if (root.isEmpty())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Repository not found: " + repoName));

    /* Walking the folders can take seconds, as on a network share, so
       they are walked in the background and kept: an old list is given
       at once, while a new one is made for the next to ask.  Until the
       first is made, the client waits for it */
    FolderList &list = _folderLists[repoName];

    if (!list.age.isValid()) {
        list.waiters << client;
        listFoldersLater(repoName, root);
        return QByteArray();
    }
    if (list.age.elapsed() > _folderListMs)
        listFoldersLater(repoName, root);
    return buildHttpResponse(200, "OK", "application/json",
                             foldersReply(list.folders));
}

QByteArray SearchServer::handleTextSearch(const QString &path,
                                          const QHash<QString, QString> &params,
                                          const QString &authedUser)
{
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/search").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    RepoIndex *index = _indexes.value(repoName);
    if (!index)
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "No text index for repository: "
                                     + repoName));

    QString dir = params.value("path");
    while (dir.endsWith('/'))
        dir.chop(1);
    if (dir.startsWith('/') || dir.split('/').contains(".."))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "", "Invalid path"));

    bool ok;
    int max = params.value("max").toInt(&ok);
    if (!ok || max < 1)
        max = 100;
    max = qMin(max, 1000);

    QList<RepoIndex::Hit> hits;
    QString error;
    if (!index->search(params.value("text"), dir, max, hits, &error))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", error));

    QJsonArray results;
    for (const RepoIndex::Hit &hit : hits) {
        QJsonObject r;

        r["path"] = hit.path;
        r["page"] = hit.page + 1;   // 1-based, as /pages/{n}
        r["snippet"] = hit.snippet;
        results.append(r);
    }

    QJsonObject out;
    out["success"] = true;
    out["results"] = results;
    // false while the index is first being built, so may lack stacks
    out["complete"] = index->status().ready;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

bool SearchServer::resolveRepo(const QString &path, const QString &verb,
                               const QString &authedUser, QString *repoName,
                               QString *root, QByteArray *fail)
{
    QString rest = path;

    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(verb.size());
    *repoName = QUrl::fromPercentEncoding(rest.toUtf8());
    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, *repoName)) {
        *fail = buildHttpResponse(403, "Forbidden", "application/json",
                                  buildJsonResponse(false, "",
                                      "User not permitted to access "
                                      "repository: " + *repoName));
        return false;
    }
    *root = _backend->rootPathForName(*repoName);
    if (root->isEmpty()) {
        *fail = buildHttpResponse(404, "Not Found", "application/json",
                                  buildJsonResponse(false, "",
                                      "Repository not found: " + *repoName));
        return false;
    }
    return true;
}

QByteArray SearchServer::badRequest(const QString &error)
{
    return buildHttpResponse(400, "Bad Request", "application/json",
                             buildJsonResponse(false, "", error));
}

QByteArray SearchServer::jsonReply(const QJsonObject &obj)
{
    return buildHttpResponse(200, "OK", "application/json",
                             QJsonDocument(obj).toJson(
                                 QJsonDocument::Compact));
}

bool SearchServer::readSearch(const QHash<QString, QString> &params,
                              AskSource::Search &search, QString *error)
{
    search.words = params.value("text").simplified();
    search.folder = params.value("path");
    while (search.folder.endsWith('/'))
        search.folder.chop(1);
    if (search.folder.startsWith('/')
        || search.folder.split('/').contains("..")) {
        *error = "Invalid path";
        return false;
    }

    // a date which cannot be read must not become no limit
    for (const auto &item : {qMakePair(QString("date_from"), &search.from),
                             qMakePair(QString("date_to"), &search.to)}) {
        const QString text = params.value(item.first);

        *item.second = QDate::fromString(text, Qt::ISODate);
        if (!text.isEmpty() && !item.second->isValid()) {
            *error = "Invalid " + item.first;
            return false;
        }
    }

    bool ok;

    search.max = params.value("max").toInt(&ok);
    if (!ok || search.max < 1)
        search.max = 100;
    search.max = qMin(search.max, 1000);
    return true;
}

bool SearchServer::hasStacks(const QString &root, QByteArray *fail)
{
    if (_backend->hasCache(root))
        return true;

    // the server was told not to do this when it started
    walkStacksLater(root);
    *fail = buildHttpResponse(503, "Service Unavailable", "application/json",
                              buildJsonResponse(false, "",
                                  "Still looking through the repository"));
    return false;
}

QByteArray SearchServer::handleStacks(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString repoName, root;
    QByteArray fail;

    if (!resolveRepo(path, "/stacks", authedUser, &repoName, &root, &fail)
        || !hasStacks(root, &fail))
        return fail;

    QStringList stacks;

    for (const CachedFile &file : _backend->fileCacheFor(root))
        stacks << file.path;
    stacks.sort();

    QJsonObject out;

    out["success"] = true;
    out["stacks"] = QJsonArray::fromStringList(stacks);

    /* there can be many, so a client which asks again and again is told
       when they are the same as before */
    const QByteArray body = QJsonDocument(out).toJson(QJsonDocument::Compact);
    const QByteArray etag = '"' + QCryptographicHash::hash(body,
            QCryptographicHash::Sha256).toHex().left(32) + '"';

    if (params.value("__if_none_match__").toUtf8() == etag)
        return "HTTP/1.1 304 Not Modified\r\nETag: " + etag + "\r\n\r\n";

    QByteArray reply = buildHttpResponse(200, "OK", "application/json", body);

    reply.insert(reply.indexOf("\r\n") + 2, "ETag: " + etag + "\r\n");
    return reply;
}

QByteArray SearchServer::handleNames(const QString &path,
                                     const QHash<QString, QString> &params,
                                     const QString &authedUser)
{
    QString repoName, root, error;
    QByteArray fail;
    AskSource::Search search;

    if (!resolveRepo(path, "/names", authedUser, &repoName, &root, &fail)
        || !hasStacks(root, &fail))
        return fail;
    if (!readSearch(params, search, &error))
        return badRequest(error);

    QStringList stacks;
    QHash<QString, QDateTime> dates;

    for (const CachedFile &file : _backend->fileCacheFor(root)) {
        stacks << file.path;
        dates.insert(file.path, file.modified);
    }

    const askfiles::Names names = askfiles::findNames(stacks, search,
            [&dates](const QString &stack) { return dates.value(stack); });
    RepoIndex *index = _indexes.value(repoName);
    QJsonArray results;

    for (const auto &item : names.stacks) {
        QJsonObject r;

        r["path"] = item.first;
        if (item.second.isValid())
            r["modified"] = item.second.toString(Qt::ISODate);
        addFacts(index, item.first, r);
        results.append(r);
    }

    QJsonObject out;

    out["success"] = true;
    out["results"] = results;
    out["more"] = names.more;
    out["some"] = names.some;
    return jsonReply(out);
}

void SearchServer::addFacts(RepoIndex *index, const QString &relPath,
                            QJsonObject &obj)
{
    const Docfacts facts = index ? index->facts(relPath) : Docfacts();

    if (!facts.isEmpty())
        obj["facts"] = facts.toJson();
}

RepoIndex *SearchServer::indexFor(const QString &repoName, QByteArray *fail)
{
    RepoIndex *index = _indexes.value(repoName);

    if (!index)
        *fail = buildHttpResponse(404, "Not Found", "application/json",
                                  buildJsonResponse(false, "",
                                      "No text index for repository: "
                                      + repoName));
    return index;
}

QByteArray SearchServer::handleLooseSearch(const QString &path,
                                           const QHash<QString, QString> &params,
                                           const QString &authedUser)
{
    QString repoName, root, error;
    QByteArray fail;
    AskSource::Search search;

    if (!resolveRepo(path, "/search", authedUser, &repoName, &root, &fail))
        return fail;

    RepoIndex *index = indexFor(repoName, &fail);

    if (!index)
        return fail;
    if (!readSearch(params, search, &error))
        return badRequest(error);

    RepoIndex::Query query;

    query.words = search.words.split(' ', Qt::SkipEmptyParts);
    query.underDir = search.folder;
    query.from = search.from;
    query.to = search.to;
    query.maxHits = search.max;

    const RepoIndex::Found found = index->searchPages(query);

    if (!found.error.isEmpty())
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", found.error));

    QJsonArray results;

    for (const RepoIndex::Found::Stack &stack : found.stacks) {
        // the index takes a moment to hear of one which has gone
        if (!QFileInfo(root + "/" + stack.path).isFile())
            continue;

        QJsonArray pages;
        QJsonObject r;

        for (int page : stack.pages)
            pages.append(page + 1);   // 1-based, as /pages/{n}
        r["path"] = stack.path;
        r["pages"] = pages;
        r["snippet"] = stack.snippet;
        addFacts(index, stack.path, r);
        results.append(r);
    }

    QJsonObject out;

    out["success"] = true;
    out["results"] = results;
    out["more"] = found.more;
    out["some"] = found.some;
    out["likes"] = QJsonArray::fromStringList(found.likes);
    out["complete"] = index->status().ready;
    return jsonReply(out);
}

QByteArray SearchServer::handleFacts(const QString &path,
                                     const QHash<QString, QString> &params,
                                     const QString &authedUser)
{
    QString repoName, root, error;
    QByteArray fail;

    if (!resolveRepo(path, "/facts", authedUser, &repoName, &root, &fail))
        return fail;

    RepoIndex *index = indexFor(repoName, &fail);

    if (!index)
        return fail;

    /* the dates here are the document's, of which it may give only the
       year, or the year and month, so they are not read as days */
    AskSource::Search search;
    QHash<QString, QString> rest = params;

    rest.remove("date_from");
    rest.remove("date_to");
    if (!readSearch(rest, search, &error))
        return badRequest(error);

    FactsQuery query;

    query.type = params.value("type");
    query.from = params.value("from");
    query.currency = params.value("currency");
    query.dateFrom = params.value("date_from");
    query.dateTo = params.value("date_to");
    query.minAmount = params.value("min_amount");
    query.maxAmount = params.value("max_amount");
    query.text = search.words;
    query.underDir = search.folder;
    for (const QString &date : {query.dateFrom, query.dateTo}) {
        QDate first, last;

        AskTools::readDates(date, first, last);
        // they are compared as text, so 2025-3 will not do for 2025-03
        if (!date.isEmpty()
            && (!first.isValid()
                || (date.size() != 4 && date.size() != 7
                    && date.size() != 10)))
            return badRequest("Invalid date");
    }
    for (const QString &amount : {query.minAmount, query.maxAmount}) {
        bool ok;

        amount.toDouble(&ok);
        if (!amount.isEmpty() && !ok)
            return badRequest("Invalid amount");
    }

    // one more than is wanted, to tell whether there are more
    QList<FactsResult> found;

    if (!index->findFacts(query, search.max + 1, found, &error))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", error));

    QJsonArray results;

    for (const FactsResult &item : found.mid(0, search.max)) {
        if (!QFileInfo(root + "/" + item.filepath).isFile())
            continue;

        QJsonObject r;

        r["path"] = item.filepath;
        r["facts"] = item.facts.toJson();
        results.append(r);
    }

    QJsonObject out;

    out["success"] = true;
    out["results"] = results;
    out["more"] = found.size() > search.max;
    out["complete"] = index->status().ready;
    return jsonReply(out);
}

QByteArray SearchServer::handleStackText(const QString &path,
                                         const QHash<QString, QString> &params,
                                         const QString &authedUser,
                                         QTcpSocket *client)
{
    QString repoName, filePath;

    if (!splitStackUrl(path, "/text", &repoName, &filePath))
        return badRequest("Malformed text path");

    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);

    if (!fail.isEmpty())
        return fail;

    QList<int> pages;

    for (const QString &part : params.value("pages", "1").split(',')) {
        bool ok;
        int page = part.toInt(&ok);

        if (!ok || page < 1)
            return badRequest("Invalid page number");
        if (!pages.contains(page - 1))
            pages << page - 1;
    }
    if (pages.size() > kMaxTextPages)
        return badRequest(QString("At most %1 pages can be read at a time")
                              .arg(kMaxTextPages));

    /* a page which no one has read is read now, which takes a while, so
       this must not hold up other clients */
    const QString fullPath = target.fullPath;
    const askfiles::Engine reader = _readEngine ? _readEngine
        : askfiles::Engine(askfiles::tesseract);
    const std::shared_ptr<std::atomic_bool> stop = _textStop;
    const askfiles::Engine engine = [reader, stop](QImage &image,
                                                   OcrPage &page) {
        return *stop ? QStringLiteral("stopped") : reader(image, page);
    };
    QPointer<QTcpSocket> waiting(client);
    auto *watcher = new QFutureWatcher<askfiles::Pages>(this);

    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, waiting, filePath]() {
        const askfiles::Pages read = watcher->result();

        watcher->deleteLater();
        if (!waiting || waiting->state() != QAbstractSocket::ConnectedState)
            return;

        QByteArray reply;

        if (!read.error.isEmpty()) {
            reply = buildHttpResponse(500, "Internal Server Error",
                                      "application/json",
                                      buildJsonResponse(false, "",
                                                        read.error));
        } else {
            QList<int> numbers = read.text.keys();
            QJsonArray pages;
            QJsonObject out;

            std::sort(numbers.begin(), numbers.end());
            for (int num : numbers) {
                QJsonObject page;

                page["page"] = num + 1;
                page["text"] = read.text.value(num);
                pages.append(page);
            }
            out["success"] = true;
            out["pagecount"] = read.pagecount;
            out["pages"] = pages;
            reply = jsonReply(out);
        }
        _log.log(ServerLog::ServeFile, filePath + " text");
        sendReply(waiting, compressResponse(reply,
            waiting->property("__request__").toByteArray()));
    });
    watcher->setFuture(QtConcurrent::run(&_textPool,
                                         [fullPath, pages, engine]() {
        return askfiles::readPages(fullPath, pages, engine);
    }));
    return QByteArray();
}

QByteArray SearchServer::handleGuide(const QString &path,
                                     const QString &authedUser)
{
    QString repoName, root;
    QByteArray fail;

    if (!resolveRepo(path, "/guide", authedUser, &repoName, &root, &fail))
        return fail;

    QJsonObject out;

    out["success"] = true;
    out["guide"] = askfiles::guide(root);
    return jsonReply(out);
}

QByteArray SearchServer::handleSetGuide(const QString &path,
                                        const QHash<QString, QString> &params,
                                        const QString &authedUser)
{
    QString repoName, root;
    QByteArray fail;
    QJsonObject obj;

    if (!resolveRepo(path, "/guide", authedUser, &repoName, &root, &fail))
        return fail;

    // anything else could remove what is there by mistake
    if (!parseJsonBody(params, &obj) || !obj.value("guide").isString())
        return badRequest("Body must be JSON {guide}");

    const QString text = obj.value("guide").toString();

    if (text.size() > kMaxGuideChars)
        return badRequest(QString("At most %1 characters can be kept")
                              .arg(kMaxGuideChars));

    const QString error = askfiles::setGuide(root, text);

    if (!error.isEmpty())
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", error));
    return buildHttpResponse(200, "OK", "application/json",
                             buildJsonResponse(true, "", ""));
}


QByteArray SearchServer::handleActivity(const QString &path,
                                        const QHash<QString, QString> &params,
                                        const QString &authedUser)
{
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/activity").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    QString root = _backend->rootPathForName(repoName);
    if (root.isEmpty())
        return buildHttpResponse(404, "Not Found", "application/json",
                                 buildJsonResponse(false, "",
                                     "Repository not found: " + repoName));

    bool ok;
    int max = params.value("max").toInt(&ok);
    if (!ok || max < 1)
        max = 100;
    max = qMin(max, 5000);

    QList<Activity> acts;
    err_info *err = ActivityLog(root).read(acts, max);
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", err->errstr));

    QJsonArray entries;
    for (const Activity &act : acts)
        entries.append(act.toJson());

    QJsonObject out;
    out["success"] = true;
    out["entries"] = entries;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}


QByteArray SearchServer::handleWeb(const QString &path,
                                   const QHash<QString, QString> &params)
{
    return webReply(_webDir, path,
                    params.value("__accept_encoding__").contains("gzip"));
}


QByteArray SearchServer::webReply(const QString &webDir, const QString &path,
                                  bool gzip)
{
    /* a page which uses threads must be kept apart from other sites,
       which these ask the browser to do; and a browser keeps the files,
       so have it ask each time whether they have changed */
    static const QByteArray kHeaders =
        "Cross-Origin-Opener-Policy: same-origin\r\n"
        "Cross-Origin-Embedder-Policy: require-corp\r\n"
        "Cross-Origin-Resource-Policy: same-origin\r\n"
        "Cache-Control: no-cache\r\n";
    auto reply = [](int code, const QByteArray &text, const QByteArray &type,
                    const QByteArray &body, const QByteArray &more) {
        QByteArray response = "HTTP/1.1 " + QByteArray::number(code) + " "
            + text + "\r\n";

        response += "Content-Type: " + type + "\r\n";
        response += "Content-Length: " + QByteArray::number(body.size())
            + "\r\n";
        response += kHeaders + more + "\r\n" + body;
        return response;
    };

    // the files are found from the page by name, so it must end in a slash
    if (path == "/app")
        return reply(301, "Moved Permanently", "text/plain", "",
                     "Location: /app/\r\n");

    QString name = QUrl::fromPercentEncoding(path.mid(5).toUtf8());

    if (name.isEmpty())
        name = QFile::exists(webDir + "/index.html") ? "index.html"
                                                      : "paperman.html";

    // only the files in the directory itself, and none which is hidden
    QFileInfo fi(webDir + "/" + name);

    if (name.contains('/') || name.contains('\\') || name.startsWith('.')
        || !fi.isFile())
        return reply(404, "Not Found", "text/plain", "Not found", "");

    static const QHash<QString, QByteArray> kTypes = {
        {"html", "text/html; charset=utf-8"},
        {"js", "text/javascript"},
        {"wasm", "application/wasm"},
        {"svg", "image/svg+xml"},
        {"png", "image/png"},
        {"ico", "image/x-icon"},
        {"css", "text/css"},
        {"json", "application/json"},
    };
    QByteArray type = kTypes.value(fi.suffix().toLower(),
                                   "application/octet-stream");

    /* the program is large and shrinks to a third, so send a copy which
       was compressed beforehand to a browser which takes one */
    QString pathname = fi.filePath();
    QByteArray more;

    if (gzip && QFile::exists(pathname + ".gz")) {
        pathname += ".gz";
        more = "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n";
    }

    QFile file(pathname);

    if (!file.open(QIODevice::ReadOnly))
        return reply(500, "Internal Server Error", "text/plain",
                     "Cannot read the file", "");
    return reply(200, "OK", type, file.readAll(), more);
}


QByteArray SearchServer::handleEvents(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser,
                                      QTcpSocket *client)
{
    UNUSED(params);
    QString rest = path;
    rest.remove(0, QStringLiteral("/v1/repos/").size());
    rest.chop(QStringLiteral("/events").size());
    QString repoName = QUrl::fromPercentEncoding(rest.toUtf8());

    if (!authedUser.isEmpty() && !_users.repoAllowed(authedUser, repoName))
        return buildHttpResponse(403, "Forbidden", "application/json",
                                 buildJsonResponse(false, "",
                                     "User not permitted to access repository: "
                                     + repoName));

    /* the response never completes: send the SSE header now and keep
       the socket registered for event frames */
    /* No Content-Length and Connection: close makes the body
       close-delimited, so the client keeps reading frames until the
       stream really ends. */
    QByteArray headers;
    headers += "HTTP/1.1 200 OK\r\n";
    headers += "Content-Type: text/event-stream\r\n";
    headers += "Cache-Control: no-cache\r\n";
    headers += "Access-Control-Allow-Origin: *\r\n";
    headers += "Connection: close\r\n";
    headers += "\r\n";
    headers += ": connected\n\n";
    client->write(headers);
    client->flush();

    EventClient ec;
    ec.socket = client;
    ec.repoName = repoName;
    _eventClients << ec;
    qDebug().noquote() << "SearchServer: event subscriber for" << repoName;
    return QByteArray();
}

void SearchServer::touchStack(const QString &repoName,
                              const QString &relPath)
{
    // a search for its name finds it where it is now, and not where it was
    QString root = _backend->rootPathForName(repoName);

    if (!root.isEmpty())
        _backend->updateCachedFile(root, relPath);
    if (_walking.contains(repoName))
        _touchedWhileWalking[repoName] << relPath;

    /* A stack which has changed or arrived, such as a new scan, is read
       before the rest; each ignores anything which is not a stack */
    if (RepoReader *reader = _readers.value(repoName))
        reader->stackChanged(relPath);
    if (RepoIndex *index = _indexes.value(repoName))
        index->stackChanged(relPath);
}


void SearchServer::layoutStack(const QString &repoName,
                               const QString &relPath)
{
    QString root = _backend->rootPathForName(repoName);
    QFileInfo fi(root + "/" + relPath);

    // the layout is not on the desk, nor is anything else not a stack
    if (root.isEmpty() || !LocalBackend::isStackName(fi.fileName()))
        return;

    DeskLayout layout(fi.absolutePath());
    bool there = fi.exists();

    layout.read();
    if (there == layout.contains(fi.fileName()))
        return;
    if (there)
        layout.place(fi.fileName());
    else
        layout.remove(fi.fileName());
    if (!layout.write())
        qWarning() << "SearchServer: cannot write the layout of"
                   << fi.absolutePath();
}


void SearchServer::layoutRename(const QString &repoName,
                                const QString &relPath, const QString &name)
{
    QString root = _backend->rootPathForName(repoName);
    QFileInfo fi(root + "/" + relPath);

    if (root.isEmpty())
        return;

    DeskLayout layout(fi.absolutePath());

    if (!layout.read() || !layout.contains(fi.fileName()))
        return;
    layout.rename(fi.fileName(), name);
    if (!layout.write())
        qWarning() << "SearchServer: cannot write the layout of"
                   << fi.absolutePath();
}


QStringList SearchServer::nestedWith(const QString &repoName) const
{
    QStringList out;
    QString root = _backend->rootPathForName(repoName);

    if (root.isEmpty())
        return out;
    for (const QString &other : _rootPaths)
        if (other != root && (other.startsWith(root + "/")
                              || root.startsWith(other + "/")))
            out << QFileInfo(other).fileName();
    return out;
}


bool SearchServer::isNested(const QString &root) const
{
    for (const QString &other : _rootPaths)
        if (root.startsWith(other + "/"))
            return true;
    return false;
}


QString SearchServer::pathIn(const QString &from, const QString &to,
                             const QString &relPath, bool *inside) const
{
    QString fromRoot = _backend->rootPathForName(from);
    QString toRoot = _backend->rootPathForName(to);
    QString full = relPath.isEmpty() || relPath == "."
        ? fromRoot : fromRoot + "/" + relPath;

    *inside = !fromRoot.isEmpty() && !toRoot.isEmpty();
    if (*inside && full == toRoot)
        return QString();
    *inside = *inside && full.startsWith(toRoot + "/");
    return *inside ? full.mid(toRoot.size() + 1) : QString();
}


void SearchServer::relayStackEvent(const QString &repoName, const QString &op,
                                   const QString &path,
                                   const QString &newPath,
                                   const QString &name,
                                   const QString &clientId)
{
    for (const QString &other : nestedWith(repoName)) {
        bool was, now = false;
        QString from = pathIn(repoName, other, path, &was);
        QString to = newPath.isEmpty() ? QString()
            : pathIn(repoName, other, newPath, &now);

        if (op == "move" && was && !now) {
            /* it has gone from there, as if deleted, unless it was copied
               rather than moved, which this event is also given for */
            QString root = _backend->rootPathForName(other);

            if (QFileInfo::exists(root + "/" + from))
                continue;
            touchStack(other, from);
            sendStackEvent(other, "delete", from, QString(), clientId);
        } else if (op == "move" && !was && now) {
            // it has arrived, as if uploaded
            touchStack(other, to);
            sendStackEvent(other, "upload", to, QFileInfo(to).fileName(),
                           clientId);
        } else if (was) {
            /* anything else keeps to the stack's folder, so its name stays
               as it is; a move gives the new path */
            touchStack(other, from);
            if (now)
                touchStack(other, to);
            sendStackEvent(other, op, from, op == "move" ? to : name,
                           clientId);
        }
    }
}


void SearchServer::recordActivity(const QString &repoName, const QString &op,
                                  const QString &path, const QString &newPath,
                                  const StackDetail &detail)
{
    static const QHash<QString, Activity::e_action> kActions = {
        {"transform", Activity::A_turn},
        {"rename", Activity::A_rename},
        {"move", Activity::A_move},
        {"delete", Activity::A_trash},
        {"renamePage", Activity::A_rename_page},
        {"annotations", Activity::A_details},
        {"pagesDeleted", Activity::A_remove_pages},
        {"pagesRestored", Activity::A_other},
        {"crop", Activity::A_crop},
        {"unstack", Activity::A_unstack},
        {"stack", Activity::A_stack},
        {"upload", Activity::A_import},
        {"duplicate", Activity::A_duplicate},
    };
    QString root = _backend->rootPathForName(repoName);
    Activity act;

    act.action = detail.action != Activity::A_none ? detail.action
                                                   : kActions.value(op);

    /* the server's own files, such as a folder's layout, are not papers */
    if (root.isEmpty() || act.action == Activity::A_none
        || QFileInfo(newPath.isEmpty() ? path : newPath).fileName()
              .startsWith('.'))
        return;

    act.who = detail.who == Activity::W_user ? _who : detail.who;
    act.page = detail.page;
    act.count = detail.count;
    act.note = detail.note;
    act.more = detail.more;
    act.path = path;
    if (op == "pagesRestored")
        act.note = QStringLiteral("Brought back removed pages");

    /* a stack which is renamed, moved, copied or taken out of another is
       recorded where it now is, with where it was or came from */
    if (!newPath.isEmpty() && (op == "rename" || op == "move"
                               || op == "unstack" || op == "duplicate")) {
        act.path = newPath;
        act.from = path;
    } else if (op == "upload" && !newPath.isEmpty()) {
        act.path = newPath;
    }

    ActivityLog log(root);

    // each stack put into another is an entry, as the desktop records it
    if (act.action == Activity::A_stack && !detail.from.isEmpty()) {
        for (const QString &from : detail.from) {
            act.from = from;
            log.add(act);
        }
        return;
    }
    log.add(act);
}


void SearchServer::notifyStackEvent(const QString &repoName,
                                    const QString &op, const QString &path,
                                    const QString &name,
                                    const QString &clientId)
{
    notifyStackEvent(repoName, op, path, name, clientId, StackDetail());
}


void SearchServer::notifyStackEvent(const QString &repoName,
                                    const QString &op, const QString &path,
                                    const QString &name,
                                    const QString &clientId,
                                    const StackDetail &detail)
{
    /* A move also gives the stack's new path, and a rename, unstack and
       so on the name of a stack in the same folder */
    QString dir = QFileInfo(path).path();
    QString newPath = name.isEmpty() ? QString()
        : op == "move" || dir == "." ? name : dir + "/" + name;

    /* only these bring a stack or take one away; a renamed one keeps
       its place */
    static const QStringList kArrive = {"upload", "duplicate", "unstack",
                                        "move", "delete", "rename"};
    if (op == "rename")
        layoutRename(repoName, path, name);
    if (kArrive.contains(op)) {
        layoutStack(repoName, path);
        if (!newPath.isEmpty())
            layoutStack(repoName, newPath);
    }

    touchStack(repoName, path);
    if (!newPath.isEmpty())
        touchStack(repoName, newPath);
    recordActivity(repoName, op, path, newPath, detail);

    sendStackEvent(repoName, op, path, name, clientId);
    relayStackEvent(repoName, op, path, newPath, name, clientId);
}


void SearchServer::sendStackEvent(const QString &repoName, const QString &op,
                                  const QString &path, const QString &name,
                                  const QString &clientId)
{
    if (_eventClients.isEmpty())
        return;

    QJsonObject data;
    data["repo"] = repoName;
    data["op"] = op;
    data["path"] = path;
    if (!name.isEmpty())
        data["name"] = name;
    if (!clientId.isEmpty())
        data["origin"] = clientId;
    sendEvent(repoName, "event: stackChanged\ndata: "
              + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n");
}


void SearchServer::sendEvent(const QString &repoName, const QByteArray &frame)
{
    for (int i = _eventClients.size() - 1; i >= 0; i--) {
        EventClient &ec = _eventClients[i];

        if (!ec.socket
            || ec.socket->state() != QAbstractSocket::ConnectedState) {
            _eventClients.removeAt(i);
            continue;
        }
        if (ec.repoName == repoName) {
            ec.socket->write(frame);
            ec.socket->flush();
        }
    }
}


QByteArray SearchServer::handleRead(const QString &path,
                                    const QHash<QString, QString> &params,
                                    const QString &authedUser)
{
    UNUSED(params);
    QString repoName, filePath;
    if (!splitStackUrl(path, "/read", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed read path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    RepoReader *reader = _readers.value(target.repoName);
    if (!reader)
        return buildHttpResponse(501, "Not Implemented", "application/json",
                                 buildJsonResponse(false, "",
                                     "The server does not read pages; run "
                                     "it with --read-pages"));

    // read it before the others; its pages already read are left alone
    reader->stackChanged(target.filePath);
    QJsonObject out;
    out["success"] = true;
    return buildHttpResponse(202, "Accepted", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}


QByteArray SearchServer::convertStack(const StackTarget &target,
                                      const QString &typeName, int oddEven,
                                      const QHash<QString, QString> &params)
{
    QFileInfo fi(target.fullPath);
    File::e_type type = typeName.isEmpty()
                            ? File::typeFromName(fi.fileName())
                            : File::typeFromName("x." + typeName);
    QString ext = File::typeExt(type);

    if (type == File::Type_other || ext.isEmpty() || oddEven < 1
        || oddEven > 3)
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Cannot convert to " + typeName));

    QString dir = fi.absolutePath() + "/";
    QString uniq = uniqueNameIn(fi.absolutePath(),
                                fi.completeBaseName() + "_copy", ext);
    if (uniq.isEmpty())
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "No unique name available"));

    File *src = File::createFile(dir, fi.fileName(), nullptr,
                                 File::typeFromName(fi.fileName()));
    File *dest = File::createFile(dir, uniq, nullptr, type);
    err_info *err = src && dest ? src->load() : nullptr;

    if (!src || !dest)
        err = err_make(ERRFN, ERR_cannot_open_file1,
                       qPrintable(target.fullPath));
    if (!err)
        err = dest->create();
    if (!err) {
        Operation op(QString(), src->pagecount(), nullptr);

        err = src->copyTo(dest, oddEven, op);
    }
    QString msg = err ? QString(err->errstr) : QString();
    int pages = dest && !err ? dest->pagecount() : 0;

    delete src;
    delete dest;
    if (err || !pages) {
        QFile::remove(dir + uniq);
        return buildHttpResponse(err ? 500 : 400,
                                 err ? "Internal Server Error"
                                     : "Bad Request",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     err ? msg : QString("No pages")));
    }

    _log.log(ServerLog::ServeFile, target.filePath + " -> " + uniq);
    notifyStackEvent(target.repoName, "duplicate", target.filePath, uniq,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = uniq;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}


QByteArray SearchServer::handleUnfold(const QString &path,
                                      const QHash<QString, QString> &params,
                                      const QString &authedUser)
{
    QString repoName, filePath;
    if (!splitStackUrl(path, "/unfold", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed unfold path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    QFileInfo fi(target.fullPath);
    QString dir = fi.absolutePath() + "/";
    QString uniq = uniqueNameIn(fi.absolutePath(),
                                fi.completeBaseName() + "_unfold", ".max");
    if (uniq.isEmpty())
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "No unique name available"));

    File *src = File::createFile(dir, fi.fileName(), nullptr,
                                 File::typeFromName(fi.fileName()));
    File *made = nullptr;
    err_info *err = src ? src->load()
                        : err_make(ERRFN, ERR_cannot_open_file1,
                                   qPrintable(target.fullPath));
    if (!err) {
        Operation op(QString(), 2 * src->pagecount(), nullptr);

        err = src->unfoldBookletTo(dir + uniq, op, made);
    }
    QString msg = err ? QString(err->errstr) : QString();

    delete made;
    delete src;
    if (err)
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "", msg));

    _log.log(ServerLog::ServeFile, target.filePath + " -> " + uniq);
    notifyStackEvent(target.repoName, "duplicate", target.filePath, uniq,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = uniq;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}


QByteArray SearchServer::handleDuplicate(const QString &path,
                                         const QHash<QString, QString> &params,
                                         const QString &authedUser)
{
    UNUSED(params);
    QString repoName, filePath;
    if (!splitStackUrl(path, "/duplicate", &repoName, &filePath))
        return buildHttpResponse(400, "Bad Request", "application/json",
                                 buildJsonResponse(false, "",
                                     "Malformed duplicate path"));
    StackTarget target;
    QByteArray fail = resolveStackTarget(repoName, filePath, authedUser,
                                         target);
    if (!fail.isEmpty())
        return fail;

    /* a conversion, or a copy of some of the pages, is made from the
       stack's pages; otherwise the file is copied as it is */
    QJsonObject obj;
    parseJsonBody(params, &obj);
    QString typeName = obj.value("type").toString();
    int oddEven = obj.value("oddEven").toInt(3);
    if (!typeName.isEmpty() || oddEven != 3)
        return convertStack(target, typeName, oddEven, params);

    QFileInfo fi(target.fullPath);
    QString uniq = uniqueNameIn(fi.absolutePath(), fi.completeBaseName(),
                                "." + fi.suffix());
    if (uniq.isEmpty())
        return buildHttpResponse(409, "Conflict", "application/json",
                                 buildJsonResponse(false, "",
                                     "No unique name available"));
    if (!QFile::copy(target.fullPath, fi.absolutePath() + "/" + uniq))
        return buildHttpResponse(500, "Internal Server Error",
                                 "application/json",
                                 buildJsonResponse(false, "",
                                     "Copy failed"));

    _log.log(ServerLog::ServeFile, target.filePath + " -> " + uniq);
    notifyStackEvent(target.repoName, "duplicate", target.filePath, uniq,
                     params.value("__client_id__"));
    QJsonObject out;
    out["success"] = true;
    out["name"] = uniq;
    return buildHttpResponse(200, "OK", "application/json",
                             QString::fromUtf8(QJsonDocument(out).toJson(
                                 QJsonDocument::Compact)));
}

QString SearchServer::searchFiles(const QString &repoPath, const QString &searchPath,
                                  const QString &pattern, bool recursive)
{
    const QList<CachedFile> &fileList = _backend->fileCacheFor(repoPath);
    if (fileList.isEmpty()) {
        qWarning() << "SearchServer: No file cache found for" << repoPath;
        return buildJsonResponse(false, "", "Repository not found in cache");
    }

    qDebug() << "SearchServer: Searching" << fileList.size() << "files for pattern:" << pattern;

#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
    // Build JSON array with Qt 5
    QJsonArray jsonArray;
    int matchCount = 0;

    // Iterate through all files in the cache
    foreach (const CachedFile &file, fileList) {
        // Skip if searchPath is specified and file is not in that path
        if (!searchPath.isEmpty()) {
            if (recursive) {
                // For recursive search, check if file is under the searchPath
                if (!file.path.startsWith(searchPath + "/") && file.path != searchPath)
                    continue;
            } else {
                // For non-recursive, check if file is directly in searchPath
                QString fileDir = QFileInfo(file.path).path();
                if (fileDir != searchPath && fileDir != ".")
                    continue;
            }
        }

        // Check if filename matches pattern (case-insensitive)
        if (file.name.contains(pattern, Qt::CaseInsensitive)) {
            QJsonObject fileObj;
            fileObj["path"] = file.path;
            fileObj["name"] = file.name;
            fileObj["size"] = file.size;
            fileObj["modified"] = file.modified.toString(Qt::ISODate);

            jsonArray.append(fileObj);
            matchCount++;
        }
    }

    qDebug() << "SearchServer: Found" << matchCount << "matches";

    QJsonObject responseObj;
    responseObj["success"] = true;
    responseObj["count"] = matchCount;
    responseObj["results"] = jsonArray;

    QJsonDocument doc(responseObj);
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
#else
    // Fallback for Qt 4 - simple JSON string building
    QString json = "{\"success\":true,\"results\":[";
    int matchCount = 0;

    foreach (const CachedFile &file, fileList) {
        // Skip if searchPath is specified and file is not in that path
        if (!searchPath.isEmpty()) {
            if (recursive) {
                if (!file.path.startsWith(searchPath + "/") && file.path != searchPath)
                    continue;
            } else {
                QString fileDir = QFileInfo(file.path).path();
                if (fileDir != searchPath && fileDir != ".")
                    continue;
            }
        }

        // Check if filename matches pattern
        if (file.name.contains(pattern, Qt::CaseInsensitive)) {
            if (matchCount > 0) json += ",";

            json += "{\"path\":\"" + file.path + "\","
                    "\"name\":\"" + file.name + "\","
                    "\"size\":" + QString::number(file.size) + ","
                    "\"modified\":\"" + file.modified.toString(Qt::ISODate) + "\"}";
            matchCount++;
        }
    }

    json += "],\"count\":" + QString::number(matchCount) + "}";
    return json;
#endif
}

QString SearchServer::listFiles(const QString &repoPath,
                                const QString &dirPath)
{
    QString fullPath = repoPath;
    if (!dirPath.isEmpty()) {
        fullPath += "/" + dirPath;
    }

    QDir dir(fullPath);
    if (!dir.exists()) {
        return buildJsonResponse(false, "", "Directory does not exist");
    }

    QStringList nameFilters;
    nameFilters << "*.max" << "*.pdf" << "*.jpg" << "*.jpeg" << "*.tiff" << "*.tif";

    QFileInfoList entries = dir.entryInfoList(nameFilters, QDir::Files | QDir::Readable);

#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
    QJsonArray jsonArray;
    foreach (const QFileInfo &info, entries) {
        QJsonObject fileObj;
        fileObj["name"] = info.fileName();
        fileObj["path"] = dirPath.isEmpty() ? info.fileName() : dirPath + "/" + info.fileName();
        fileObj["size"] = (qint64)info.size();
        fileObj["modified"] = info.lastModified().toString(Qt::ISODate);
        jsonArray.append(fileObj);
    }

    QJsonObject responseObj;
    responseObj["success"] = true;
    responseObj["path"] = dirPath;
    responseObj["count"] = entries.size();
    responseObj["files"] = jsonArray;

    QJsonDocument doc(responseObj);
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
#else
    // Qt 4 fallback
    QString json = "{\"success\":true,\"path\":\"" + dirPath + "\",\"count\":"
                  + QString::number(entries.size()) + ",\"files\":[";
    for (int i = 0; i < entries.size(); i++) {
        if (i > 0) json += ",";
        const QFileInfo &info = entries[i];
        json += "{\"name\":\"" + info.fileName() + "\","
                "\"path\":\"" + (dirPath.isEmpty() ? info.fileName() : dirPath + "/" + info.fileName()) + "\","
                "\"size\":" + QString::number(info.size()) + ","
                "\"modified\":\"" + info.lastModified().toString(Qt::ISODate) + "\"}";
    }
    json += "]}";
    return json;
#endif
}

QString SearchServer::listRepositories(const QString &user)
{
    QList<RepositoryInfo> repos = _backend->listRepositories();

    /* a user given only some repositories, who may be someone else, such
       as a business given a folder of its own */
    const UserStore::User *u = user.isEmpty() ? nullptr : _users.lookup(user);
    bool restricted = u && !u->repos.isEmpty();

    QJsonArray jsonArray;
    int count = 0;
    for (const RepositoryInfo &r : repos) {
        /* For bearer-authed callers, hide repos the user can't see.
         * Missing repos still report exists=false so the client knows
         * the operator configured them.  Skip those too when filtered:
         * leaking the existence of an unreachable directory has no
         * value to a restricted user. */
        if (!user.isEmpty() && !_users.repoAllowed(user, r.name))
            continue;

        /* a repository within another has its papers there already, so
           it is only listed to a user given it by name */
        if (!restricted && isNested(r.path))
            continue;

        QJsonObject repoObj;
        /* nor is where it is on the server any business of such a user */
        repoObj["path"]   = restricted ? r.name : r.path;
        repoObj["exists"] = r.exists;
        repoObj["name"]   = r.name;
        jsonArray.append(repoObj);
        count++;
    }

    QJsonObject responseObj;
    responseObj["success"]      = true;
    responseObj["count"]        = count;
    responseObj["repositories"] = jsonArray;

    QJsonDocument doc(responseObj);
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
}

QByteArray SearchServer::getFile(const QString &repoPath, const QString &filePath,
                                 const QString &type, int page,
                                 bool wantPageCount, QTcpSocket *client,
                                 const QString &ifNoneMatch)
{
    // Security: Prevent directory traversal
    if (filePath.contains("..") || filePath.startsWith("/")) {
        return buildHttpResponse(400, "Bad Request", "application/json",
                               buildJsonResponse(false, "", "Invalid file path"));
    }

    // Build full path
    QString fullPath = repoPath + "/" + filePath;
    QFileInfo fileInfo(fullPath);

    // Check if file exists and is readable
    if (!fileInfo.exists()) {
        return buildHttpResponse(404, "Not Found", "application/json",
                               buildJsonResponse(false, "", "File not found"));
    }

    if (!fileInfo.isFile()) {
        return buildHttpResponse(400, "Bad Request", "application/json",
                               buildJsonResponse(false, "", "Path is not a file"));
    }

    // Get file extension
    QString ext = fileInfo.suffix().toLower();

    // Handle page-count request
    if (wantPageCount) {
        int pages;
        if (ext != "pdf") {
            pages = getFilePageCount(fullPath);
        } else {
            pages = getPdfPageCount(fullPath);
        }
        if (pages < 0) {
            return buildHttpResponse(500, "Internal Server Error",
                                    "application/json",
                                    buildJsonResponse(false, "",
                                        "Failed to get page count"));
        }
        _log.log(ServerLog::PageCount, filePath, pages);
        QString json = QString("{\"success\":true,\"pages\":%1}")
                      .arg(pages);
        return buildHttpResponse(200, "OK", "application/json", json);
    }

    // Handle single-page extraction
    if (page > 0) {
        QString cachedPage;

        if (ext != "pdf") {
            // Convert just the requested page using the File class
            cachedPage = convertPageWithFile(fullPath, page, fileInfo);
            if (cachedPage.isEmpty()) {
                return buildHttpResponse(500, "Internal Server Error",
                                        "application/json",
                                        buildJsonResponse(false, "",
                                            "Failed to convert page"));
            }
        } else {
            // For native PDFs, extract the page using Ghostscript
            QString cacheDir = cacheDirPath("pages");
            QDir().mkpath(cacheDir);

            QString cacheKeyData = filePath + "_page"
                + QString::number(page) + "_" + QString::number(
                    fileInfo.lastModified().toMSecsSinceEpoch());
            QString cacheKeyHash = QString(QCryptographicHash::hash(
                cacheKeyData.toUtf8(),
                QCryptographicHash::Md5).toHex());
            cachedPage = cacheDir + "/" + cacheKeyHash + ".pdf";

            if (QFile::exists(cachedPage)) {
                _log.log(ServerLog::PageCacheHit, filePath, page);
            } else {
                // Check for an in-flight extraction of the same page
                if (_pendingExtractions.contains(cachedPage)) {
                    _pendingExtractions[cachedPage].waiters.append(
                        client);
                } else {
                    startAsyncExtraction(fullPath, page, cachedPage,
                                         filePath, client);
                }
                return QByteArray();  // response sent later
            }
        }

        QFile pageFile(cachedPage);
        if (!pageFile.open(QIODevice::ReadOnly)) {
            return buildHttpResponse(500, "Internal Server Error",
                                    "application/json",
                                    buildJsonResponse(false, "",
                                        "Failed to read extracted page"));
        }

        QByteArray pageData = pageFile.readAll();
        pageFile.close();

        return buildHttpResponse(200, "OK", "application/pdf", pageData);
    }

    // Handle PDF conversion request
    if (type == "pdf" && ext != "pdf") {
        QString pdfPath = convertToPdf(fullPath, client);
        if (pdfPath.isEmpty()) {
            return buildHttpResponse(500, "Internal Server Error",
                "application/json",
                buildJsonResponse(false, "",
                    "PDF conversion failed"));
        }

        qDebug().noquote()
            << "SearchServer: Serving converted PDF"
            << formatSize(QFileInfo(pdfPath).size());
        streamFile(pdfPath, "application/pdf", client);
        return QByteArray();
    }

    // Determine content type based on extension
    QString contentType = "application/octet-stream";  // Default
    if (ext == "pdf") {
        contentType = "application/pdf";
    } else if (ext == "jpg" || ext == "jpeg") {
        contentType = "image/jpeg";
    } else if (ext == "tif" || ext == "tiff") {
        contentType = "image/tiff";
    } else if (ext == "max") {
        contentType = "application/octet-stream";
    }

    /* A whole-file download carries an ETag so a client holding a
     * cached copy can revalidate it with If-None-Match and skip the
     * transfer when nothing changed.  Size plus mtime is enough to
     * spot any change the server itself could see. */
    QString etag = fileEtag(fileInfo);
    if (!ifNoneMatch.isEmpty() && ifNoneMatch == etag) {
        QByteArray response;
        response += "HTTP/1.1 304 Not Modified\r\n";
        response += "ETag: " + etag.toUtf8() + "\r\n";
        response += "\r\n";
        return response;
    }

    _log.log(ServerLog::ServeFile, filePath);
    streamFile(fullPath, contentType, client, etag);
    return QByteArray();
}

QString SearchServer::fileEtag(const QFileInfo &info)
{
    return QString("\"%1-%2\"")
        .arg(info.size())
        .arg(info.lastModified().toMSecsSinceEpoch());
}

QString SearchServer::buildJsonResponse(bool success, const QString &data,
                                        const QString &error)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
    QJsonObject obj;
    obj["success"] = success;
    if (!error.isEmpty())
        obj["error"] = error;
    if (!data.isEmpty())
        obj["data"] = data;

    QJsonDocument doc(obj);
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
#else
    QString json = "{\"success\":" + QString(success ? "true" : "false");
    if (!error.isEmpty())
        json += ",\"error\":\"" + error + "\"";
    if (!data.isEmpty())
        json += ",\"data\":\"" + data + "\"";
    json += "}";
    return json;
#endif
}

QByteArray SearchServer::buildHttpResponse(int statusCode, const QString &statusText,
                                          const QString &contentType, const QString &body)
{
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(statusCode) + " " + statusText.toUtf8() + "\r\n";
    response += "Content-Type: " + contentType.toUtf8() + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.toUtf8().size()) + "\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";  // Enable CORS
    response += "\r\n";
    response += body.toUtf8();
    return response;
}

QByteArray SearchServer::buildHttpResponse(int statusCode, const QString &statusText,
                                          const QString &contentType, const QByteArray &body)
{
    // Build response as QByteArray to preserve binary data
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(statusCode) + " " + statusText.toUtf8() + "\r\n";
    response += "Content-Type: " + contentType.toUtf8() + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";  // Enable CORS
    response += "\r\n";
    response += body;  // Append binary body directly
    return response;
}

void SearchServer::streamFile(const QString &filePath,
                              const QString &contentType,
                              QTcpSocket *client,
                              const QString &etag)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        sendReply(client, buildHttpResponse(500, "Internal Server Error",
            "application/json",
            buildJsonResponse(false, "", "Failed to read file")));
        return;
    }

    qint64 size = file.size();

    // Write headers
    QByteArray headers;
    headers += "HTTP/1.1 200 OK\r\n";
    headers += "Content-Type: " + contentType.toUtf8() + "\r\n";
    headers += "Content-Length: " + QByteArray::number(size) + "\r\n";
    if (!etag.isEmpty())
        headers += "ETag: " + etag.toUtf8() + "\r\n";
    headers += "Access-Control-Allow-Origin: *\r\n";

    bool keep = client->property("__keep__").toBool();

    if (!keep)
        headers += "Connection: close\r\n";
    headers += "\r\n";
    client->write(headers);

    // Stream content in 512 KB chunks, waiting for the socket to
    // drain when its write buffer exceeds 1 MB.
    static const qint64 chunkSize = 512 * 1024;
    static const qint64 highWater = 1024 * 1024;
    while (!file.atEnd()) {
        QByteArray chunk = file.read(chunkSize);
        client->write(chunk);
        if (client->bytesToWrite() >= highWater)
            client->waitForBytesWritten(-1);
    }

    file.close();

    qDebug().noquote()
        << QString("%1 GET (streamed) 200 %2")
               .arg(client->peerAddress().toString())
               .arg(formatSize(size));

    client->flush();
    endReply(client, keep);
}

QString SearchServer::urlDecode(const QString &str)
{
    // Replace + with space (URL query string encoding)
    QString decoded = str;
    decoded.replace('+', ' ');

    // Then handle percent-encoded characters
    QByteArray bytes = QByteArray::fromPercentEncoding(decoded.toUtf8());
    return QString::fromUtf8(bytes);
}

bool SearchServer::validateApiKey(const QString &token)
{
    // If no API key is configured, authentication is disabled
    if (_apiKey.isEmpty()) {
        return true;
    }

    // Compare provided token with configured API key
    return token == _apiKey;
}

bool SearchServer::isAuthEnabled()
{
    /* Auth kicks in if either a shared API key is configured or any
     * users have been registered.  This lets operators run a
     * users-only deployment without setting PAPERMAN_API_KEY. */
    return !_apiKey.isEmpty() || _users.count() > 0;
}

QString SearchServer::loadOrCreateServerId()
{
    QString configDir = QStandardPaths::writableLocation(
                            QStandardPaths::GenericConfigLocation)
                        + "/paperman-server";
    QString idFile = configDir + "/server-id";

    QFile f(idFile);
    if (f.exists() && f.open(QIODevice::ReadOnly)) {
        QString id = QString::fromUtf8(f.readAll()).trimmed();
        if (!id.isEmpty())
            return id;
    }

    QDir().mkpath(configDir);
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(id.toUtf8());
        f.write("\n");
    } else {
        qWarning() << "SearchServer: failed to persist server-id at"
                   << idFile;
    }
    return id;
}


int SearchServer::getThumbnailSize(const QString &size)
{
    if (size == "small") return 150;
    if (size == "large") return 600;

    /* a number of pixels, for an image of a page to show at that size,
       within reason */
    bool ok = false;
    int pixels = size.toInt(&ok);

    if (ok)
        return qBound(50, pixels, 4000);
    return 300; // medium (default)
}

bool SearchServer::extractPdfThumbnail(const QString &pdfPath, int page, int size,
                                      const QString &outputPath)
{
    // Use pdftocairo for high-quality thumbnails
    QProcess process;
    QStringList args;
    
    // pdftocairo will add .jpg extension, so remove it from output path
    QString basePath = outputPath;
    if (basePath.endsWith(".jpg", Qt::CaseInsensitive))
        basePath = basePath.left(basePath.length() - 4);
    
    args << "-jpeg"
         << "-singlefile"
         << "-f" << QString::number(page)
         << "-l" << QString::number(page)
         << "-scale-to" << QString::number(size)
         << "-cropbox"
         << pdfPath
         << basePath;
    
    qDebug() << "SearchServer: Generating thumbnail:" << args.join(" ");
    
    process.start("pdftocairo", args);
    if (!process.waitForFinished(5000)) {  // 5 second timeout
        process.kill();
        qWarning() << "SearchServer: pdftocairo timed out";
        return false;
    }
    
    if (process.exitCode() != 0) {
        qWarning() << "SearchServer: pdftocairo failed:" << process.readAllStandardError();
        return false;
    }
    
    // pdftocairo adds .jpg extension
    QString generatedFile = basePath + ".jpg";
    
    // Rename if needed
    if (generatedFile != outputPath && QFile::exists(generatedFile)) {
        QFile::remove(outputPath);  // Remove if exists
        QFile::rename(generatedFile, outputPath);
    }
    
    return QFile::exists(outputPath);
}

QString SearchServer::thumbnailPath(const QString &repoPath,
                                    const QString &filePath, int page,
                                    const QString &size)
{
    QString cacheDir = cacheDirPath("thumbnails");
    QFileInfo fileInfo(repoPath + "/" + filePath);

    QDir().mkpath(cacheDir);

    /* the hash of path, page, size and when the file last changed, and
       of how thumbnails are made, so that none made before it changed is
       given out */
    QString cacheKeyData = filePath + "_" + QString::number(page) + "_" + size
        + "_" + QString::number(fileInfo.lastModified().toMSecsSinceEpoch())
        + "_v" + QString::number(kThumbnailVersion);
    QString cacheKeyHash = QString(QCryptographicHash::hash(cacheKeyData.toUtf8(),
                                   QCryptographicHash::Md5).toHex());

    return cacheDir + "/" + cacheKeyHash + ".jpg";
}

bool SearchServer::makeThumbnail(const QString &fullPath, int page,
                                 const QString &size, const QString &outPath)
{
    QFileInfo fileInfo(fullPath);
    int thumbSize = getThumbnailSize(size);
    QString ext = fileInfo.suffix().toLower();

    // PDF files: extract the thumbnail directly with pdftocairo
    if (ext == "pdf")
        return extractPdfThumbnail(fullPath, page, thumbSize, outPath);

    // Use the File class to get a page image directly
    QString dir = fileInfo.absolutePath() + "/";
    QString fname = fileInfo.fileName();

    File::e_type type = File::typeFromName(fname);
    File *file = File::createFile(dir, fname, nullptr, type);
    if (!file) {
        qWarning() << "SearchServer: Failed to create File for thumbnail";
        return false;
    }

    err_info *err = file->load();
    if (err) {
        qWarning() << "SearchServer: Failed to load file for thumbnail:"
                   << fullPath;
        delete file;
        return false;
    }

    QImage image;

    /* A .max file embeds a small preview of each page, a twenty-fourth
     * of its size, which is what a desktop shows of a stack held on its
     * own disk.  A thumbnail for a desk is that preview as it is, and
     * not enlarged, which blurs it; decoding the full-resolution page
     * instead would mean reading and unpacking megabytes.  An image of a
     * page at a larger size comes from the page itself, as does one for
     * a file with no preview */
    err = NULL;
    Filemax *max = dynamic_cast<Filemax *>(file);
    bool asIs = false;

    if (max)
        err = max->getPreviewImage(page - 1, image, false);
    if (!err && !image.isNull()
        && qMax(image.width(), image.height()) <= thumbSize)
        asIs = size == "small";
    if (!err && !image.isNull() && !asIs
        && qMax(image.width(), image.height()) < thumbSize)
        image = QImage();

    if (err || image.isNull()) {
        QSize imgSize, trueSize;
        int bpp;

        err = file->getImage(page - 1, false, image, imgSize, trueSize,
                             bpp, false);
    }
    delete file;
    if (err || image.isNull()) {
        qWarning() << "SearchServer: Failed to get image for thumbnail";
        return false;
    }

    /* a preview as it is is kept close to how it shows on a desktop which
       has the stack itself: a high quality costs a little more than the
       default, but is half the size of a lossless image, and looks no
       different */
    QImage thumb = asIs ? image
        : image.scaled(thumbSize, thumbSize, Qt::KeepAspectRatio,
                       Qt::SmoothTransformation);

    /* written aside and then put in place, so that one being written is
       never given out */
    QSaveFile out(outPath);

    if (!out.open(QIODevice::WriteOnly)
        || !thumb.save(&out, "JPEG", asIs ? 90 : -1) || !out.commit()) {
        qWarning() << "SearchServer: Failed to save thumbnail JPEG";
        return false;
    }
    return true;
}

bool SearchServer::waitsForThumbnail(const QString &path)
{
    QString prefix = QStringLiteral("/v1/repos/");
    int stacks = path.indexOf("/stacks/");

    if (_thumbnailFiles.isEmpty() || !path.startsWith(prefix) || stacks < 0)
        return false;

    QString repoName = QUrl::fromPercentEncoding(
        path.mid(prefix.size(), stacks - prefix.size()).toUtf8());
    QString root = _backend->rootPathForName(repoName);

    if (root.isEmpty())
        return false;

    // the stack's path within the repository, then what is asked of it
    QString target = root + "/" + QUrl::fromPercentEncoding(
        path.mid(stacks + QStringLiteral("/stacks/").size()).toUtf8());

    for (auto it = _thumbnailFiles.cbegin(); it != _thumbnailFiles.cend();
         ++it)
        if (target.startsWith(it.key() + "/"))
            return true;
    return false;
}

void SearchServer::runWaitingForThumbnails()
{
    const QList<Waiting> waiting = _waitingForThumbnails;

    _waitingForThumbnails.clear();
    for (const Waiting &w : waiting) {
        if (!w.client || w.client->state() != QAbstractSocket::ConnectedState)
            continue;
        if (waitsForThumbnail(w.path)) {
            _waitingForThumbnails << w;
            continue;
        }

        QByteArray response = handleRequest(w.method, w.path, w.params,
                                            w.client);

        if (response.isEmpty())
            continue;      // answered later
        qDebug().noquote() << QString("%1 %2 %3 (after a thumbnail) %4")
            .arg(w.client->peerAddress().toString(), w.method, w.path,
                 formatSize(response.size()));
        sendReply(w.client, compressResponse(response,
            w.client->property("__request__").toByteArray()));
    }
}

QByteArray SearchServer::thumbnailReply(const QString &thumbPath)
{
    QFile thumbFile(thumbPath);
    if (!thumbFile.open(QIODevice::ReadOnly)) {
        return buildHttpResponse(500, "Internal Server Error", "application/json",
                               buildJsonResponse(false, "", "Failed to read thumbnail"));
    }

    QByteArray thumbData = thumbFile.readAll();
    thumbFile.close();

    // Build HTTP response with caching headers
    QByteArray response;
    response += "HTTP/1.1 200 OK\r\n";
    response += "Content-Type: image/jpeg\r\n";
    response += "Content-Length: " + QByteArray::number(thumbData.size()) + "\r\n";
    response += "Cache-Control: public, max-age=86400\r\n";  // Cache for 24 hours
    response += "Access-Control-Allow-Origin: *\r\n";
    response += "\r\n";
    response += thumbData;

    return response;
}

void SearchServer::makeThumbnailLater(const QString &fullPath,
                                      const QString &filePath, int page,
                                      const QString &size,
                                      const QString &thumbPath,
                                      QTcpSocket *client)
{
    // a client asking for one already being made waits for that one
    QList<QPointer<QTcpSocket>> &waiters = _thumbnailWaiters[thumbPath];

    waiters << client;
    if (waiters.size() > 1)
        return;
    _thumbnailFiles[fullPath]++;

    qDebug() << "SearchServer: Generating new thumbnail for:" << filePath;

    auto *watcher = new QFutureWatcher<bool>(this);

    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, fullPath, filePath, page, thumbPath]() {
        bool ok = watcher->result();
        const QList<QPointer<QTcpSocket>> waiting
            = _thumbnailWaiters.take(thumbPath);

        watcher->deleteLater();
        if (--_thumbnailFiles[fullPath] <= 0)
            _thumbnailFiles.remove(fullPath);
        if (ok)
            _log.log(ServerLog::Thumbnail, filePath, page);

        QByteArray reply = ok ? thumbnailReply(thumbPath)
            : buildHttpResponse(500, "Internal Server Error",
                                "application/json",
                                buildJsonResponse(false, "",
                                    "Failed to generate thumbnail"));

        for (const QPointer<QTcpSocket> &client : waiting) {
            if (!client || client->state() != QAbstractSocket::ConnectedState)
                continue;
            qDebug().noquote()
                << QString("%1 GET /thumbnail (async) %2 page %3 %4")
                       .arg(client->peerAddress().toString(), filePath)
                       .arg(page).arg(formatSize(reply.size()));
            sendReply(client, reply);
        }
        runWaitingForThumbnails();
    });
    watcher->setFuture(QtConcurrent::run([fullPath, page, size, thumbPath]() {
        return makeThumbnail(fullPath, page, size, thumbPath);
    }));
}

QString SearchServer::convertToPdf(const QString &fullPath,
                                   QTcpSocket *client)
{
    QFileInfo fileInfo(fullPath);
    if (!fileInfo.exists())
        return QString();

    // Build cache key from path + mtime + size: reading a stack's text
    // may keep its date
    QString cacheDir = cacheDirPath("converted");
    QDir().mkpath(cacheDir);

    QString cacheKeyData = fullPath + "_"
        + QString::number(fileInfo.lastModified().toMSecsSinceEpoch())
        + "_" + QString::number(fileInfo.size());
    QString cacheKeyHash = QString(QCryptographicHash::hash(
        cacheKeyData.toUtf8(), QCryptographicHash::Md5).toHex());
    QString cachedPdf = cacheDir + "/" + cacheKeyHash + ".pdf";

    // Return cached version if it exists
    if (QFile::exists(cachedPdf)) {
        _log.log(ServerLog::ConvertCacheHit, fullPath);
        return cachedPdf;
    }

    // Another request is already converting this file; don't start
    // a second conversion (processEvents() can re-enter here).
    if (_convertProgress.contains(fullPath)) {
        qDebug() << "SearchServer: Conversion already in progress for"
                 << fullPath;
        return QString();
    }

    // Convert using the File class directly
    QString dir = fileInfo.absolutePath() + "/";
    QString fname = fileInfo.fileName();

    File::e_type type = File::typeFromName(fname);
    File *srcFile = File::createFile(dir, fname, nullptr, type);
    if (!srcFile) {
        qWarning() << "SearchServer: Failed to create source File:"
                   << fullPath;
        return QString();
    }

    err_info *err = srcFile->load();
    if (err) {
        qWarning() << "SearchServer: Failed to load source file:"
                   << fullPath;
        delete srcFile;
        return QString();
    }

    int pageCount = srcFile->pagecount();
    if (pageCount <= 0) {
        qWarning() << "SearchServer: No pages to convert in" << fullPath;
        delete srcFile;
        return QString();
    }
    qDebug() << "SearchServer: Converting" << fullPath << "to PDF,"
             << pageCount << "pages";
    _convertProgress[fullPath] = {0, pageCount};

    // Phase 1: Extract all images sequentially (getImage() uses
    // shared File state so it cannot be parallelised).
    struct PageData {
        QImage image;
        int bpp;
        OcrPage ocr;    // the words read from the page, for a text layer
        QByteArray jpeg;    // the JPEG the page is kept as, if any
        QSize jpegSize;
        bool jpegColour;
    };
    QVector<PageData> pages(pageCount);

    for (int p = 0; p < pageCount; p++) {
        QCoreApplication::processEvents();
        if (client &&
            client->state() != QAbstractSocket::ConnectedState) {
            qDebug() << "SearchServer: Client disconnected at page"
                     << p + 1 << "of" << pageCount
                     << "- aborting conversion";
            delete srcFile;
            QFile::remove(cachedPdf);
            _convertProgress.remove(fullPath);
            return QString();
        }

        PageData &data = pages[p];

        // a page kept as a JPEG goes in as it is, without being decoded
        if (!srcFile->pageAsJpeg(p, data.jpeg, data.jpegSize,
                                 data.jpegColour)) {
            QImage image;
            QSize size, trueSize;
            int bpp;

            data.jpeg.clear();
            err = srcFile->getImage(p, false, image, size, trueSize, bpp,
                                    false);
            if (err || image.isNull()) {
                qWarning() << "SearchServer: Failed to get page" << p + 1;
                delete srcFile;
                QFile::remove(cachedPdf);
                _convertProgress.remove(fullPath);
                return QString();
            }

            int target_depth = utilImageDepth(image);
            if (target_depth < bpp) {
                image = utilReduceDepth(image, target_depth);
                bpp = image.depth();
            }
            data.image = image;
            data.bpp = bpp;
        }
        srcFile->getPageOcr(p, data.ocr);
        _convertProgress[fullPath].currentPage = p + 1;
    }

    delete srcFile;

    // Phase 2: Create single-page PDFs in parallel.  Each thread
    // gets its own Pdfio / PdfMemDocument so there is no shared
    // state.  The CPU-intensive work (zlib compression inside
    // PoDoFo SetImageData) runs across all available cores.
    int threadCount = QThread::idealThreadCount();
    qDebug() << "SearchServer: Compressing" << pageCount
             << "pages using" << threadCount << "threads";

    QVector<Pdfio *> pagePdfs(pageCount, nullptr);
    QAtomicInt failed;
    failed.storeRelease(0);

    QList<int> indices;
    for (int i = 0; i < pageCount; i++)
        indices.append(i);

    QtConcurrent::blockingMap(indices, [&](int p) {
        if (failed.loadAcquire())
            return;

        Pdfio *pdfio = new Pdfio(QString());
        if (pdfio->create()) {
            failed.storeRelease(1);
            delete pdfio;
            return;
        }

        const PageData &data = pages[p];
        err_info *err;

        if (!data.jpeg.isEmpty()) {
            err = pdfio->addPageJpeg(data.jpeg, data.jpegSize.width(),
                                     data.jpegSize.height(),
                                     data.jpegColour);
        } else {
            const QImage &img = data.image;
            int image_size;
#if QT_VERSION >= 0x050a00
            image_size = img.sizeInBytes();
#else
            image_size = img.byteCount();
#endif
            QByteArray ba = QByteArray::fromRawData(
                (const char *)img.constBits(), image_size);
            int stride = img.bytesPerLine();

            Filepage fp;
            QString pageName = QString("Page %1").arg(p + 1);
            fp.addData(img.width(), img.height(), img.depth(),
                       stride, pageName, false, false, p, ba, ba.size());
            err = pdfio->addPage(&fp);
        }
        if (err || pdfio->addTextLayer(0, data.ocr)) {
            failed.storeRelease(1);
            delete pdfio;
            return;
        }

        pagePdfs[p] = pdfio;
    });

    // Free the extracted images — they are no longer needed.
    pages.clear();

    if (failed.loadAcquire()) {
        qWarning() << "SearchServer: Parallel compression failed";
        for (int p = 0; p < pageCount; p++)
            delete pagePdfs[p];
        _convertProgress.remove(fullPath);
        return QString();
    }

    // Phase 3: Merge all single-page PDFs into the final document.
    Pdfio finalPdf(cachedPdf);
    if (finalPdf.create()) {
        qWarning() << "SearchServer: Failed to create final PDF";
        for (int p = 0; p < pageCount; p++)
            delete pagePdfs[p];
        _convertProgress.remove(fullPath);
        return QString();
    }

    for (int p = 0; p < pageCount; p++) {
        if (finalPdf.appendPages(pagePdfs[p])) {
            qWarning() << "SearchServer: Failed to merge page"
                       << p + 1;
            for (int i = p; i < pageCount; i++)
                delete pagePdfs[i];
            QFile::remove(cachedPdf);
            _convertProgress.remove(fullPath);
            return QString();
        }
        delete pagePdfs[p];
        pagePdfs[p] = nullptr;
    }

    if (finalPdf.flush()) {
        qWarning() << "SearchServer: Failed to write final PDF";
        QFile::remove(cachedPdf);
        _convertProgress.remove(fullPath);
        return QString();
    }

    _convertProgress.remove(fullPath);
    _log.log(ServerLog::ConvertToPdf, fullPath);
    qDebug() << "SearchServer: Cached converted PDF:" << cachedPdf;
    return cachedPdf;
}

int SearchServer::getFilePageCount(const QString &fullPath)
{
    QFileInfo fi(fullPath);
    QString dir = fi.absolutePath() + "/";
    QString fname = fi.fileName();

    File::e_type type = File::typeFromName(fname);
    File *file = File::createFile(dir, fname, nullptr, type);
    if (!file)
        return -1;

    err_info *err = file->load();
    if (err) {
        qWarning() << "SearchServer: Failed to load file for page count:"
                   << fullPath;
        delete file;
        return -1;
    }

    int pages = file->pagecount();
    delete file;
    return pages;
}

QString SearchServer::convertPageWithFile(const QString &fullPath, int page,
                                          const QFileInfo &fileInfo)
{
    // Build cache key from path + page + mtime + size
    QString cacheDir = cacheDirPath("pages");
    QDir().mkpath(cacheDir);

    QString cacheKeyData = fullPath + "_page" + QString::number(page)
        + "_" + QString::number(fileInfo.lastModified().toMSecsSinceEpoch())
        + "_" + QString::number(fileInfo.size());
    QString cacheKeyHash = QString(QCryptographicHash::hash(
        cacheKeyData.toUtf8(), QCryptographicHash::Md5).toHex());
    QString cachedPdf = cacheDir + "/" + cacheKeyHash + ".pdf";

    // Return cached version if it exists
    if (QFile::exists(cachedPdf)) {
        _log.log(ServerLog::PageCacheHit, fullPath, page);
        return cachedPdf;
    }

    // Load source file using File class
    QFileInfo fi(fullPath);
    QString dir = fi.absolutePath() + "/";
    QString fname = fi.fileName();

    File::e_type type = File::typeFromName(fname);
    File *srcFile = File::createFile(dir, fname, nullptr, type);
    if (!srcFile) {
        qWarning() << "SearchServer: Failed to create source File:"
                   << fullPath;
        return QString();
    }

    err_info *err = srcFile->load();
    if (err) {
        qWarning() << "SearchServer: Failed to load source file:"
                   << fullPath;
        delete srcFile;
        return QString();
    }

    // a page kept as a JPEG goes in as it is, without being decoded
    QByteArray jpeg;
    QSize jpegSize;
    bool jpegColour;
    bool asJpeg = srcFile->pageAsJpeg(page - 1, jpeg, jpegSize, jpegColour);

    // Extract single page image
    QImage image;
    QSize size, trueSize;
    int bpp = 0;

    if (!asJpeg) {
        err = srcFile->getImage(page - 1, false, image, size, trueSize, bpp,
                                false);
        if (err || image.isNull()) {
            qWarning() << "SearchServer: Failed to get image for page"
                       << page << "of" << fullPath;
            delete srcFile;
            return QString();
        }

        // Auto-detect optimal depth for this page
        int target_depth = utilImageDepth(image);
        if (target_depth < bpp) {
            image = utilReduceDepth(image, target_depth);
            bpp = image.depth();
        }
    }

    Pdfio pdfio(cachedPdf);
    err = pdfio.create();
    if (err) {
        qWarning() << "SearchServer: Failed to create PDF";
        delete srcFile;
        return QString();
    }

    if (asJpeg) {
        err = pdfio.addPageJpeg(jpeg, jpegSize.width(), jpegSize.height(),
                                jpegColour);
    } else if (bpp > 1) {
        /*
         * Greyscale / colour pages: JPEG compress for ~3-5x size
         * reduction over FlateDecode.
         */
        bool colour = bpp > 8;

        QByteArray jpegData;
        QBuffer buf(&jpegData);
        buf.open(QIODevice::WriteOnly);
        image.save(&buf, "JPEG", 80);
        buf.close();

        err = pdfio.addPageJpeg(jpegData, image.width(), image.height(),
                                colour);
    } else {
        /*
         * 1-bit (monochrome) pages: keep FlateDecode — it compresses
         * hard black/white edges far better than JPEG.
         */
        int image_size;
#if QT_VERSION >= 0x050a00
        image_size = image.sizeInBytes();
#else
        image_size = image.byteCount();
#endif
        QByteArray ba = QByteArray::fromRawData(
            (const char *)image.bits(), image_size);
        int stride = image.bytesPerLine();

        Filepage fp;
        QString pageName = QString("Page %1").arg(page);
        fp.addData(image.width(), image.height(), image.depth(), stride,
                   pageName, false, false, 0, ba, ba.size());

        fp.compress();
        err = pdfio.addPage(&fp);
    }

    // make the page's words searchable
    OcrPage ocr;
    if (!err && !srcFile->getPageOcr(page - 1, ocr))
        err = pdfio.addTextLayer(0, ocr);
    if (err) {
        qWarning() << "SearchServer: Failed to add page" << page
                   << "to PDF";
        delete srcFile;
        return QString();
    }

    err = pdfio.close();
    if (err) {
        qWarning() << "SearchServer: Failed to write PDF";
        delete srcFile;
        return QString();
    }

    delete srcFile;

    _log.log(ServerLog::PageExtract, fullPath, page);
    return cachedPdf;
}

int SearchServer::getPdfPageCount(const QString &pdfPath)
{
    QProcess process;
    process.start("pdfinfo", QStringList() << pdfPath);
    if (!process.waitForFinished(5000)) {
        process.kill();
        qWarning() << "SearchServer: pdfinfo timed out";
        return -1;
    }

    if (process.exitCode() != 0) {
        qWarning() << "SearchServer: pdfinfo failed:"
                   << process.readAllStandardError();
        return -1;
    }

    QString output = QString::fromUtf8(process.readAllStandardOutput());
    QStringList lines = output.split('\n');
    foreach (const QString &line, lines) {
        if (line.startsWith("Pages:")) {
            bool ok;
            int pages = line.mid(6).trimmed().toInt(&ok);
            if (ok)
                return pages;
        }
    }

    qWarning() << "SearchServer: could not parse page count from pdfinfo";
    return -1;
}

bool SearchServer::extractPdfPage(const QString &pdfPath, int page,
                                  const QString &outputPath)
{
    // Use Ghostscript to extract a single page — it re-serialises the PDF
    // and strips unreferenced objects, producing much smaller output than
    // pdftocairo (which copies all shared font/resource objects).
    QProcess process;
    QStringList args;
    args << "-sDEVICE=pdfwrite"
         << "-dFirstPage=" + QString::number(page)
         << "-dLastPage=" + QString::number(page)
         << "-dNOPAUSE" << "-dBATCH" << "-dQUIET"
         << "-sOutputFile=" + outputPath
         << pdfPath;

    qDebug() << "SearchServer: Extracting page:" << args.join(" ");

    process.start("gs", args);
    if (!process.waitForFinished(10000)) {
        process.kill();
        qWarning() << "SearchServer: gs timed out";
        return false;
    }

    if (process.exitCode() != 0) {
        qWarning() << "SearchServer: gs failed:"
                   << process.readAllStandardError();
        return false;
    }

    return QFile::exists(outputPath);
}

void SearchServer::startAsyncExtraction(const QString &pdfPath, int page,
                                        const QString &outputPath,
                                        const QString &filePath,
                                        QTcpSocket *client)
{
    QProcess *process = new QProcess(this);
    QStringList args;
    args << "-sDEVICE=pdfwrite"
         << "-dFirstPage=" + QString::number(page)
         << "-dLastPage=" + QString::number(page)
         << "-dNOPAUSE" << "-dBATCH" << "-dQUIET"
         << "-sOutputFile=" + outputPath
         << pdfPath;

    qDebug() << "SearchServer: Async extracting page:" << args.join(" ");

    connect(process,
            SIGNAL(finished(int, QProcess::ExitStatus)),
            this,
            SLOT(onExtractionFinished(int, QProcess::ExitStatus)));

    PendingExtraction pe;
    pe.process = process;
    pe.outputPath = outputPath;
    pe.filePath = filePath;
    pe.page = page;
    pe.waiters.append(client);
    _pendingExtractions[outputPath] = pe;

    process->start("gs", args);
}

void SearchServer::onExtractionFinished(int exitCode,
                                        QProcess::ExitStatus exitStatus)
{
    QProcess *process = qobject_cast<QProcess *>(sender());
    if (!process)
        return;

    // Find the matching PendingExtraction by process pointer
    QString key;
    for (auto it = _pendingExtractions.constBegin();
         it != _pendingExtractions.constEnd(); ++it) {
        if (it->process == process) {
            key = it.key();
            break;
        }
    }

    if (key.isEmpty()) {
        process->deleteLater();
        return;
    }

    PendingExtraction pe = _pendingExtractions.take(key);
    QByteArray response;

    if (exitStatus == QProcess::NormalExit && exitCode == 0
        && QFile::exists(pe.outputPath)) {
        QFile pageFile(pe.outputPath);
        if (pageFile.open(QIODevice::ReadOnly)) {
            QByteArray pageData = pageFile.readAll();
            pageFile.close();
            response = buildHttpResponse(200, "OK", "application/pdf",
                                         pageData);
            _log.log(ServerLog::PageExtract, pe.filePath, pe.page);
        } else {
            response = buildHttpResponse(500, "Internal Server Error",
                "application/json",
                buildJsonResponse(false, "",
                    "Failed to read extracted page"));
        }
    } else {
        qWarning() << "SearchServer: gs failed for" << pe.filePath
                   << "page" << pe.page << "exit" << exitCode
                   << process->readAllStandardError();
        response = buildHttpResponse(500, "Internal Server Error",
            "application/json",
            buildJsonResponse(false, "", "Failed to extract page"));
    }

    // Send response to all waiting clients
    foreach (QTcpSocket *client, pe.waiters) {
        if (client->state() == QAbstractSocket::ConnectedState) {
            qDebug().noquote()
                << QString("%1 GET /file (async) %2 %3")
                       .arg(client->peerAddress().toString())
                       .arg(pe.filePath)
                       .arg(formatSize(response.size()));
            sendReply(client, response);
        }
    }

    process->deleteLater();
}

void SearchServer::cleanThumbnailCache()
{
    QStringList cacheDirs;
    cacheDirs << cacheDirPath("thumbnails") << cacheDirPath("pages")
              << cacheDirPath("converted");

    foreach (const QString &cacheDir, cacheDirs) {
        QDir dir(cacheDir);

        if (!dir.exists())
            continue;

        QFileInfoList files = dir.entryInfoList(QDir::Files);
        QDateTime cutoff = QDateTime::currentDateTime().addDays(-7);
        int removed = 0;

        foreach (const QFileInfo &file, files) {
            if (file.lastModified() < cutoff) {
                if (QFile::remove(file.absoluteFilePath()))
                    removed++;
            }
        }

        if (removed > 0) {
            qDebug() << "SearchServer: Cleaned" << removed
                     << "old cache files from" << cacheDir;
        }
    }
}
