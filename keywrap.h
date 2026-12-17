/*
License: GPL-2
*/

#ifndef KEYWRAP_H
#define KEYWRAP_H

#include <QByteArray>
#include <QString>

#include <cstddef>


/**
 * Keeping a key wrapped: encrypted by another key, so that it is stored
 * only in a form which needs a password, a login token or a recovery
 * code to open.
 *
 * The cryptography is libsodium's: Argon2id stretches a password into a
 * key, BLAKE2b turns a token or recovery code (which are random, so need
 * no stretching) into one, and XChaCha20-Poly1305 encrypts the wrapped
 * key, so that a wrong password, or a wrapped key which has been changed,
 * is noticed rather than giving a wrong key.
 *
 * Each wrapped key is bound to what it is for, such as "user alice":
 * the purpose goes into the encryption as associated data, so a key
 * wrapped for one user cannot be passed off as another's.
 *
 * A wrapped key is kept as text: fields separated by '$', starting with
 * the method, so that the method or its costs can change later.
 */
namespace KeyWrap
{
    /** Number of bytes in a key */
    constexpr int kKeyBytes = 32;

    /** Set up libsodium. Called by the other functions, so needed only to
     *  check that it works.  Returns false if it cannot be used */
    bool init();

    /** A new random key */
    QByteArray randomKey();

    /**
     * Wrap a key by a password. This takes a fraction of a second and a
     * few hundred megabytes, on purpose, so that guessing passwords from
     * the wrapped key is slow
     * @param key       the key, kKeyBytes bytes
     * @param password  the password
     * @param purpose   what the key is for, such as "user alice"
     * @return the wrapped key, or an empty string if it failed
     */
    QString wrapWithPassword(const QByteArray &key, const QString &password,
                             const QString &purpose);

    /**
     * Set how much work and memory stretching a password takes, for
     * wrapping keys from now on. Tests make it cheap; a wrapped key
     * records its own costs, so it can still be unwrapped
     * @param ops     passes over the memory (libsodium's opslimit)
     * @param memory  bytes of memory (memlimit)
     */
    void setPasswordCost(unsigned long long ops, size_t memory);

    /**
     * Wrap a key by a secret which is random already, such as a login
     * token or a recovery code, so is not stretched
     * @param key      the key, kKeyBytes bytes
     * @param secret   the secret, at least 16 bytes
     * @param purpose  what the key is for
     * @return the wrapped key, or an empty string if it failed
     */
    QString wrapWithSecret(const QByteArray &key, const QByteArray &secret,
                           const QString &purpose);

    /**
     * Unwrap a key wrapped by wrapWithPassword() or wrapWithSecret()
     * @param wrapped   the wrapped key
     * @param password  the password or secret it was wrapped by: a
     *                  password is taken as UTF-8
     * @param purpose   what it was wrapped for
     * @return the key, or an empty array if the password or purpose is
     *         wrong or the wrapped key is damaged
     */
    QByteArray unwrap(const QString &wrapped, const QByteArray &password,
                      const QString &purpose);

    /**
     * Make a recovery code: 32 letters and digits in eight groups of
     * four, such as "7KQ2-M9XD-...", which holds 160 random bits.
     * Letters which look like digits are left out, and reading one back
     * takes I and L as 1 and O as 0, ignoring case, spaces and dashes
     * @param secret  returns the code's bits, for wrapWithSecret()
     * @return the code
     */
    QString makeRecoveryCode(QByteArray &secret);

    /**
     * Read a recovery code back, as the person typed it
     * @param code    what they typed
     * @param secret  returns the code's bits
     * @return true if it is a code; false if it has the wrong number of
     *         characters or some which are not in a code
     */
    bool readRecoveryCode(const QString &code, QByteArray &secret);
}

#endif // KEYWRAP_H
