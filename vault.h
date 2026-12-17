/*
License: GPL-2
*/

#ifndef VAULT_H
#define VAULT_H

#include <QByteArray>
#include <QString>
#include <QStringList>


/**
 * A folder kept encrypted on disk, which is seen in plain form at a
 * mount point while it is unlocked.
 *
 * The encryption is done by gocryptfs, a FUSE filesystem which runs as
 * the server's own user and needs no root.  The folder's key is 32
 * random bytes, which this class gives gocryptfs as 64 hex digits on its
 * standard input, so it never appears on a command line or in a file.
 * gocryptfs keeps its own master key in gocryptfs.conf in the encrypted
 * folder, wrapped by that key; without the key the folder is just
 * encrypted files with encrypted names.
 *
 * Linux only, since it needs FUSE.
 */
class Vault
{
public:
    /** Number of bytes in a key */
    static constexpr int kKeyBytes = 32;

    /**
     * @param cipherDir   where the encrypted files are kept
     * @param mountPoint  where they are seen in plain form when unlocked:
     *                    an empty folder, made if it is not there
     */
    Vault(const QString &cipherDir, const QString &mountPoint);

    /**
     * Whether gocryptfs and fusermount can be run here
     * @param why  returns what is missing, if anything
     */
    static bool available(QString *why = nullptr);

    QString cipherDir() const { return _cipherDir; }
    QString mountPoint() const { return _mountPoint; }

    /** Whether the encrypted folder has been made */
    bool exists() const;

    /**
     * Make the encrypted folder, empty, with the given key
     * @param key    kKeyBytes bytes
     * @param error  returns what went wrong
     * @return true if made
     */
    bool create(const QByteArray &key, QString &error);

    /**
     * Unlock the folder, so its files are seen at the mount point. Does
     * nothing if it is unlocked already
     * @param key    the key it was made with
     * @param error  returns what went wrong, such as a wrong key
     * @return true if unlocked
     */
    bool unlock(const QByteArray &key, QString &error);

    /**
     * Lock the folder again. Every file in it must have been closed, or
     * this fails, leaving it unlocked
     * @param error  returns what went wrong
     * @return true if locked, or if it was not unlocked
     */
    bool lock(QString &error);

    /** Whether the folder is unlocked: something is mounted at the mount
     *  point */
    bool isUnlocked() const;

private:
    /** Run gocryptfs with @p args, giving it @p key on its input */
    bool runGocryptfs(const QStringList &args, const QByteArray &key,
                      QString &error);

    QString _cipherDir;
    QString _mountPoint;
};

#endif // VAULT_H
