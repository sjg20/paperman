/*
License: GPL-2
*/

#ifndef REPOINDEX_H
#define REPOINDEX_H

#include <atomic>

#include <QDate>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>

#include "searchindex.h"


/**
 * Keeps an index of the text on the pages of every stack in a repository,
 * for the server to search.
 *
 * The index is kept on this computer's own disk, not in the repository,
 * which may be on a network filesystem.  It is brought up to date on a
 * thread of its own: the whole repository when started and every so
 * often after that, and a stack at a time as stacks change.  Searches
 * are made on the thread which owns this object, on a connection of
 * their own, and see what the other thread has done so far, so the index
 * can be searched while it is first being built, which for a large
 * repository takes some hours.
 *
 * Several programs may have the same index open.  Only one at a time looks
 * through the repository, as another would do the same work over again.
 */
class RepoIndex : public QObject
{
    Q_OBJECT

public:
    /** a stack which has the words searched for */
    struct Hit
    {
        QString path;       //!< repo-relative path of the stack
        int page = 0;       //!< the page which matches best
        QString snippet;    //!< the words around the match on that page
    };

    struct Status
    {
        bool syncing = false;   //!< looking through the repository
        bool ready = false;     //!< has looked through it all at least once
        int done = 0;           //!< stacks looked at in this look through
        int total = 0;          //!< stacks to look at
        bool elsewhere = false; //!< another program is doing it instead
    };

    /**
     * @param repoPath   the repository's top directory
     * @param indexPath  the index database, on this computer's own disk
     */
    RepoIndex(const QString &repoPath, const QString &indexPath,
              QObject *parent = nullptr);
    ~RepoIndex() override;

    /** How long to wait after looking through the repository before
     *  looking again; 0 never looks again on its own */
    void setRescanInterval(int ms) { _rescanMs = ms; }

    /** Open the index and start bringing it up to date */
    bool start(QString *error = nullptr);

    /** Look through the repository again, unless this has done so in the
     *  last \p ms milliseconds or is doing so now.  This is for a program
     *  which would rather do it when the index is used than every so
     *  often */
    void refresh(int ms);

    /** Stop: what is being done is abandoned, though what is done is
     *  kept */
    void stop();

    /** A stack (repo-relative path) has changed, arrived or gone */
    void stackChanged(const QString &relPath);

    /**
     * Search for stacks with text on a page, best first
     *
     * @param text      words, as typed by the user (see
     *                  SearchIndex::matchQuery())
     * @param underDir  repo-relative directory to search in, or empty for
     *                  the whole repository
     * @param maxHits   most stacks to return
     * @param hits      returns the stacks found
     * @param error     returns an error message
     * @return true if ok
     */
    bool search(const QString &text, const QString &underDir, int maxHits,
                QList<Hit> &hits, QString *error = nullptr);

    /** What to look for with searchPages() */
    struct Query
    {
        QStringList words;      //!< the words to look for
        QString underDir;       //!< as for search()
        QDate from, to;         //!< the first and last date a file may have,
                                //!< each invalid for no limit
        int maxHits = 30;       //!< most stacks to return
        int maxPages = 8;       //!< most pages to return for each
    };

    /** What searchPages() finds */
    struct Found
    {
        /** a stack, with the pages which match, best first, and the words
            around the match on the best */
        struct Stack
        {
            QString path;
            QList<int> pages;
            QString snippet;
        };

        QList<Stack> stacks;    //!< best first
        bool more = false;      //!< there are more than were asked for
        bool some = false;      //!< no page has all the words, so these
                                //!< have some of them
        QStringList likes;      //!< words looked for in place of ones which
                                //!< are on no page, as they may be misread
        QString error;          //!< why nothing could be looked for
    };

    /**
     * Search for pages, making the best of words which do not all match
     *
     * A page must have all the words. If none has, a word which is on no
     * page at all is taken to be misread, and ones like it are looked for.
     * Failing that, pages with some of the words are found.
     *
     * This does more than search(), which gives what was typed and no more.
     */
    Found searchPages(const Query &query);

    /**
     * Find stacks by the facts kept about their documents
     *
     * @param query    which stacks to find, with a repo-relative directory
     *                 to search in, or none for the whole repository
     * @param maxHits  most stacks to return
     * @param results  returns the stacks found, by their repo-relative
     *                 paths, the latest documents first
     * @param error    returns an error message
     * @return true if ok
     */
    bool findFacts(const FactsQuery &query, int maxHits,
                   QList<FactsResult> &results, QString *error = nullptr);

    /** Get the facts kept about a stack's document, given its repo-relative
     *  path; empty if it has none, or cannot be looked up */
    Docfacts facts(const QString &relPath);

    Status status() const;

    /** Whether this or any other program has ever got to the end of
     *  looking through the repository, so that only what has changed since
     *  can be missing from the index */
    bool isComplete() { return _search.isComplete(); }

signals:
    /** a look through the whole repository has finished */
    void synced();

private:
    void syncAll();

    /** make a search and add what it finds, returning true if it found
        any */
    bool addFound(const QString &match, const Query &query, Found &found);

    QString _repoPath;
    QString _indexPath;
    SearchIndex _search;            //!< for searching, on this thread
    QThread _thread;
    QObject *_worker = nullptr;     //!< lives on _thread, for its work
    SearchIndex *_writer = nullptr; //!< used only on _thread
    std::atomic<bool> _stop{false};
    std::atomic<bool> _syncing{false};
    std::atomic<bool> _ready{false};
    std::atomic<bool> _elsewhere{false};
    std::atomic<int> _done{0};
    std::atomic<int> _total{0};
    bool _running = false;
    int _rescanMs = 15 * 60 * 1000;
    QTimer _rescanTimer;
    QElapsedTimer _since;           //!< since a look through last finished
};

#endif // REPOINDEX_H
