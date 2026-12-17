/*
License: GPL-2
*/

#include "vault.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStorageInfo>


/* gocryptfs's exit code for a wrong password */
static const int kWrongPassword = 12;

/* How long gocryptfs may take: it stretches the key with scrypt, which
   takes a moment on a slow machine */
static const int kTimeoutMs = 60000;


Vault::Vault(const QString &cipherDir, const QString &mountPoint)
    : _cipherDir(QDir(cipherDir).absolutePath()),
      _mountPoint(QDir(mountPoint).absolutePath())
{
}


/* The program which unmounts a FUSE filesystem, or an empty string */
static QString fusermount()
{
    QString path = QStandardPaths::findExecutable("fusermount3");

    if (path.isEmpty())
        path = QStandardPaths::findExecutable("fusermount");
    return path;
}


bool Vault::available(QString *why)
{
    QString missing;

    if (QStandardPaths::findExecutable("gocryptfs").isEmpty())
        missing = "gocryptfs is not installed";
    else if (fusermount().isEmpty())
        missing = "fusermount is not installed (it comes with FUSE)";
    else if (!QFileInfo::exists("/dev/fuse"))
        missing = "there is no /dev/fuse";
    if (why)
        *why = missing;
    return missing.isEmpty();
}


bool Vault::exists() const
{
    return QFileInfo::exists(_cipherDir + "/gocryptfs.conf");
}


bool Vault::runGocryptfs(const QStringList &args, const QByteArray &key,
                         QString &error)
{
    if (key.size() != kKeyBytes) {
        error = "The key is the wrong size";
        return false;
    }

    QProcess proc;

    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("gocryptfs", args);
    if (!proc.waitForStarted(kTimeoutMs)) {
        error = "gocryptfs cannot be run";
        return false;
    }

    /* not being a terminal, gocryptfs reads the password from its input,
       once, up to the end of the line */
    proc.write(key.toHex() + "\n");
    proc.closeWriteChannel();
    if (!proc.waitForFinished(kTimeoutMs)) {
        proc.kill();
        proc.waitForFinished();
        error = "gocryptfs took too long";
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode()) {
        error = proc.exitCode() == kWrongPassword
                    ? QString("The key is wrong")
                    : QString("gocryptfs failed: %1").arg(
                          QString::fromLocal8Bit(proc.readAll()).trimmed());
        return false;
    }

    return true;
}


bool Vault::create(const QByteArray &key, QString &error)
{
    if (exists()) {
        error = "The encrypted folder has been made already";
        return false;
    }
    if (!QDir().mkpath(_cipherDir)) {
        error = "Cannot make " + _cipherDir;
        return false;
    }
    if (!QDir(_cipherDir).isEmpty()) {
        error = _cipherDir + " is not empty";
        return false;
    }

    return runGocryptfs({"-init", "-q", _cipherDir}, key, error);
}


bool Vault::unlock(const QByteArray &key, QString &error)
{
    if (isUnlocked())
        return true;
    if (!exists()) {
        error = "The encrypted folder has not been made";
        return false;
    }
    if (!QDir().mkpath(_mountPoint)) {
        error = "Cannot make " + _mountPoint;
        return false;
    }
    if (!QDir(_mountPoint).isEmpty()) {
        error = _mountPoint + " is not empty";
        return false;
    }

    /* gocryptfs goes into the background once the folder is mounted, so
       it is unlocked when this returns */
    return runGocryptfs({"-q", _cipherDir, _mountPoint}, key, error);
}


bool Vault::lock(QString &error)
{
    if (!isUnlocked())
        return true;

    QString prog = fusermount();
    QProcess proc;

    if (prog.isEmpty()) {
        error = "fusermount is not installed";
        return false;
    }
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(prog, {"-u", _mountPoint});
    if (!proc.waitForFinished(kTimeoutMs) || proc.exitCode()) {
        error = QString("Cannot lock the folder: %1").arg(
                    QString::fromLocal8Bit(proc.readAll()).trimmed());
        return false;
    }

    return !isUnlocked();
}


bool Vault::isUnlocked() const
{
    QStorageInfo info(_mountPoint);

    return info.isValid() && QDir(info.rootPath()).absolutePath()
                                 == _mountPoint;
}
