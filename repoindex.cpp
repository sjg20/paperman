/*
License: GPL-2
*/

#include "repoindex.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMetaObject>
#include <QSet>

#ifdef Q_OS_UNIX
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#else
#include <QLockFile>
#endif

#include "err.h"

/* how long to wait before trying again to bring the index up to date, if
   another program is doing it or it cannot be written to */
static const int retryMs = 60 * 1000;


namespace {

/** Held while an index is brought up to date, so that only one program does
 *  it at a time.  It is let go when the program ends, however it ends */
class SyncLock
{
public:
    explicit SyncLock(const QString &path);
    ~SyncLock();

    //! another program has it
    bool taken() const { return _taken; }

private:
    bool _taken = false;
#ifdef Q_OS_UNIX
    int _fd;
#else
    QLockFile _file;
#endif
};

#ifdef Q_OS_UNIX

/* QLockFile goes by the number of the process which has the lock, and in a
   sandbox, such as a Flatpak, that can be this program's own number. A lock
   left by a crash would then never be let go. One held by the kernel has no
   such trouble */
SyncLock::SyncLock(const QString &path)
{
    _fd = ::open(QFile::encodeName(path).constData(),
                 O_CREAT | O_RDWR | O_CLOEXEC, 0600);

    // if it cannot be locked at all, do without
    if (_fd >= 0 && flock(_fd, LOCK_EX | LOCK_NB))
        _taken = errno == EWOULDBLOCK;
}


SyncLock::~SyncLock()
{
    if (_fd >= 0)
        ::close(_fd);
}

#else

SyncLock::SyncLock(const QString &path)
    : _file(path)
{
    _file.setStaleLockTime(0);
    if (!_file.tryLock(0))
        _taken = _file.error() == QLockFile::LockFailedError;
}


SyncLock::~SyncLock()
{
}

#endif

} // namespace


RepoIndex::RepoIndex(const QString &repoPath, const QString &indexPath,
                     QObject *parent)
    : QObject(parent),
      _repoPath(QDir(repoPath).absolutePath()),
      _indexPath(indexPath)
{
    _rescanTimer.setSingleShot(true);
    connect(&_rescanTimer, &QTimer::timeout, this, &RepoIndex::syncAll);
}


RepoIndex::~RepoIndex()
{
    stop();
}


bool RepoIndex::start(QString *error)
{
    if (_running)
        return true;

    QDir().mkpath(QFileInfo(_indexPath).absolutePath());

    /* open the index here first, so that it is made, or made afresh if
       it is out of date, before the other thread opens it */
    err_info *err = _search.init(_repoPath, _indexPath);
    if (err) {
        if (error)
            *error = err->errstr;
        return false;
    }

    _stop = false;
    _worker = new QObject;
    _worker->moveToThread(&_thread);
    _thread.start(QThread::LowPriority);
    QMetaObject::invokeMethod(_worker, [this]() {
        _writer = new SearchIndex;
        err_info *err = _writer->init(_repoPath, _indexPath);

        if (err) {
            qWarning() << "RepoIndex: cannot open" << _indexPath << ":"
                       << err->errstr;
            delete _writer;
            _writer = nullptr;
        }
    }, Qt::QueuedConnection);
    _running = true;
    syncAll();
    return true;
}


void RepoIndex::stop()
{
    if (!_running)
        return;
    _running = false;
    _stop = true;
    _rescanTimer.stop();

    /* the index is closed on the thread which opened it, once it has
       stopped what it is doing */
    QMetaObject::invokeMethod(_worker, [this]() {
        delete _writer;
        _writer = nullptr;
    }, Qt::BlockingQueuedConnection);
    _thread.quit();
    _thread.wait();
    delete _worker;
    _worker = nullptr;
    _search.close();
}


void RepoIndex::syncAll()
{
    if (!_running || _syncing)
        return;
    _syncing = true;
    _done = 0;
    _total = 0;
    QMetaObject::invokeMethod(_worker, [this]() {
        SyncLock lock(_indexPath + ".lock");
        bool elsewhere = lock.taken();
        bool ok = false;

        if (_writer && !elsewhere) {
            err_info *err = _writer->sync(_repoPath, [this](int done,
                                                            int total) {
                _done = done;
                _total = total;
                return !_stop;
            });
            if (err)
                qWarning() << "RepoIndex: cannot index" << _repoPath << ":"
                           << err->errstr;
            ok = !err;
        }
        bool finished = !_stop;

        _elsewhere = elsewhere;
        _syncing = false;
        if (finished) {
            if (ok)
                _ready = true;
            QMetaObject::invokeMethod(this, [this, ok]() {
                if (_running && _rescanMs > 0)
                    _rescanTimer.start(ok ? _rescanMs
                                          : qMin(_rescanMs, retryMs));
                if (!ok)
                    return;
                _since.start();
                emit synced();
            }, Qt::QueuedConnection);
        }
    }, Qt::QueuedConnection);
}


void RepoIndex::refresh(int ms)
{
    if (!_since.isValid() || _since.elapsed() >= ms)
        syncAll();
}


void RepoIndex::stackChanged(const QString &relPath)
{
    QString suffix = QFileInfo(relPath).suffix().toLower();

    if (!_running || (suffix != "max" && suffix != "pdf"))
        return;

    // the index leaves out the trash and anything else hidden
    for (const QString &part : relPath.split('/'))
        if (part.isEmpty() || part.startsWith('.'))
            return;

    QString path = _repoPath + "/" + relPath;

    QMetaObject::invokeMethod(_worker, [this, path]() {
        if (_writer && !_stop) {
            err_info *err = _writer->syncStack(path);

            if (err)
                qWarning() << "RepoIndex: cannot index" << path << ":"
                           << err->errstr;
        }
    }, Qt::QueuedConnection);
}


bool RepoIndex::search(const QString &text, const QString &underDir,
                       int maxHits, QList<Hit> &hits, QString *error)
{
    hits.clear();

    QString query = SearchIndex::matchQuery(text);
    if (query.isEmpty())
        return true;

    QString dir = underDir.isEmpty() ? _repoPath
                                     : _repoPath + "/" + underDir;
    QList<SearchResult> results;

    /* each page found is a result, so ask for plenty to have enough
       stacks */
    err_info *err = _search.search(query, results, qMax(1000, maxHits * 10),
                                   dir);
    if (err) {
        if (error)
            *error = err->errstr;
        return false;
    }

    // each stack once, at its best page
    QSet<QString> seen;
    int prefix = _repoPath.size() + 1;

    for (const SearchResult &res : results) {
        if (hits.size() >= maxHits)
            break;
        if (seen.contains(res.filepath))
            continue;
        seen.insert(res.filepath);

        Hit hit;
        hit.path = res.filepath.mid(prefix);
        hit.page = res.pagenum;
        hit.snippet = res.snippet;
        hits << hit;
    }
    return true;
}


bool RepoIndex::addFound(const QString &match, const Query &query,
                         Found &found)
{
    QString dir = query.underDir.isEmpty() ? _repoPath
                                           : _repoPath + "/" + query.underDir;
    QList<SearchResult> results;
    qint64 from = query.from.isValid()
        ? QDateTime(query.from, QTime(0, 0)).toMSecsSinceEpoch() : 0;
    qint64 to = query.to.isValid()
        ? QDateTime(query.to.addDays(1), QTime(0, 0)).toMSecsSinceEpoch() : 0;

    // each page is a result, so ask for enough to have several of each stack
    err_info *err = _search.search(match, results,
                                   query.maxHits * query.maxPages, dir, from,
                                   to);
    if (err) {
        found.error = err->errstr;
        return false;
    }

    QHash<QString, int> rows;
    int prefix = _repoPath.size() + 1;

    for (const SearchResult &res : results) {
        QString path = res.filepath.mid(prefix);
        auto it = rows.constFind(path);

        if (it != rows.constEnd()) {
            QList<int> &pages = found.stacks[*it].pages;

            if (pages.size() < query.maxPages)
                pages << res.pagenum;
        } else if (found.stacks.size() >= query.maxHits) {
            found.more = true;
        } else {
            rows.insert(path, found.stacks.size());
            found.stacks << Found::Stack {path, {res.pagenum}, res.snippet};
        }
    }
    return !found.stacks.isEmpty();
}


RepoIndex::Found RepoIndex::searchPages(const Query &query)
{
    Found found;
    QStringList words;

    for (const QString &word : query.words)
        if (!word.trimmed().isEmpty())
            words << word.trimmed();
    if (words.isEmpty()
        || addFound(SearchIndex::matchQuery(words.join(' ')), query, found)
        || !found.error.isEmpty())
        return found;

    // each word, or if no page has it, any of those it may be read as
    QStringList parts;

    for (const QString &word : words) {
        QStringList like = _search.likeWords(word);

        found.likes << like;
        parts << "(" + SearchIndex::anyQuery(like.isEmpty()
                                             ? QStringList(word) : like) + ")";
    }
    if (!found.likes.isEmpty()
        && addFound(parts.join(" AND "), query, found))
        return found;
    if (words.size() > 1 || !found.likes.isEmpty())
        found.some = addFound(SearchIndex::anyQuery(words + found.likes),
                              query, found);
    return found;
}


bool RepoIndex::findFacts(const FactsQuery &query, int maxHits,
                          QList<FactsResult> &results, QString *error)
{
    FactsQuery find = query;

    find.underDir = query.underDir.isEmpty()
        ? _repoPath : _repoPath + "/" + query.underDir;

    err_info *err = _search.findFacts(find, results, maxHits);
    if (err) {
        if (error)
            *error = err->errstr;
        return false;
    }
    for (FactsResult &result : results)
        result.filepath = result.filepath.mid(_repoPath.size() + 1);
    return true;
}


Docfacts RepoIndex::facts(const QString &relPath)
{
    Docfacts facts;

    if (_search.getFacts(_repoPath + "/" + relPath, facts))
        return Docfacts();
    return facts;
}


RepoIndex::Status RepoIndex::status() const
{
    Status st;

    st.syncing = _syncing;
    st.ready = _ready;
    st.done = _done;
    st.total = _total;
    st.elsewhere = _elsewhere;
    return st;
}
