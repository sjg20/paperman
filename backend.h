/*
License: GPL-2
*/

#ifndef BACKEND_H
#define BACKEND_H

#include <QList>
#include <QPoint>
#include <QMap>
#include <QString>


/**
 * One entry in the repository list.  Mirrors the existing /repos JSON
 * shape: a repository may be configured but missing on disk, in which
 * case @c exists is false and @c name is empty.
 */
struct RepositoryInfo
{
    QString name;
    QString path;
    bool exists = false;
};


/** A single entry in a directory listing: either a file or a
 *  subdirectory.  Mirrors the JSON shape /browse returns. */
struct DirectoryEntry
{
    QString name;
    QString path;        //!< Repo-relative path
    qint64 size = 0;     //!< 0 for directories
    bool isDir = false;
    QString modified;    //!< ISO-8601 (files only)
    int count = 0;       //!< File count for directory entries (recursive)
    /** For a directory, whether it has folders in it: 1 if so, 0 if not,
     *  -1 if the backend does not say */
    int subfolders = -1;
    int pages = 0;       //!< Pages in a stack, if the server says (else 0)
    /** The title of each page of a stack which has one, by page from 0,
     *  as far as the server says: see @c hasTitles */
    QMap<int, QString> titles;
    /** True if the server gave the stack's titles, so that a page not in
     *  @c titles has none */
    bool hasTitles = false;
    bool placed = false; //!< True if the server says where it is on the desk
    QPoint pos;          //!< Where it is on the desk, if @c placed
};


struct DirectoryListing
{
    /** True if the call succeeded.  When false, @c error describes
     *  why and @c notFound distinguishes 404 from 400. */
    bool ok = false;
    bool notFound = false;
    QString error;
    QList<DirectoryEntry> entries;
};


/** Result of a whole-file fetch.  @c contentType is derived from the
 *  filename extension. */
struct FileFetch
{
    bool ok = false;
    bool notFound = false;
    QString error;
    QString contentType;
    QByteArray bytes;
};


/**
 * Abstract data source the server reads from.  The local deployment
 * uses LocalBackend (in-process file access); RemoteBackend forwards
 * calls to another paperman-server over HTTP, letting the GUI client
 * and the server share the same call sites.
 *
 * Only the surface the HTTP layer needs lives here.  Methods are added
 * as their HTTP handlers are migrated through the interface.
 */
class Backend
{
public:
    virtual ~Backend() = default;

    /** List configured repositories.  Order is the same as the
     *  paperman-server command line. */
    virtual QList<RepositoryInfo> listRepositories() = 0;

    /** Browse a directory in a repository.  @c repo is the basename
     *  returned by listRepositories(); @c dir is the path relative to
     *  the repo root (empty means the root).  Directories come first
     *  in the entries list. */
    virtual DirectoryListing browseDirectory(const QString &repo,
                                             const QString &dir) = 0;

    /** As browseDirectory(), for a caller which only wants the folders.
     *  Finding out about each stack takes a request per stack on a
     *  network disk, so a backend should leave them out if it can; this
     *  default does not, so the caller must ignore what is not a
     *  folder. */
    virtual DirectoryListing browseFolders(const QString &repo,
                                           const QString &dir)
    {
        return browseDirectory(repo, dir);
    }

    /** Fetch the raw bytes of a file from a repository.  @c path is
     *  relative to the repo root.  Returned bytes are the original
     *  on-disk file (no PDF page extraction or format conversion —
     *  those still live on the HTTP layer). */
    virtual FileFetch readFile(const QString &repo,
                               const QString &path) = 0;

    /** MIME type for a path, derived from the filename extension.
     *  Shared so LocalBackend and RemoteBackend agree on the type
     *  without having to ask the server. */
    static QString contentTypeForPath(const QString &path);
};

#endif // BACKEND_H
