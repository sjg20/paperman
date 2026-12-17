/*
License: GPL-2
*/

#include "keywrap.h"

#include <QStringList>

#include <cstring>

#include <sodium.h>


namespace KeyWrap
{

/* what a wrapped key's text starts with, for each method */
static const char kPasswordMethod[] = "a2id";
static const char kSecretMethod[] = "b2";

/* the BLAKE2b key which turns a token or recovery code into a wrapping
   key, so that the same secret gives a different key anywhere else */
static const char kSecretDomain[] = "paperman wrapping key";

/* Crockford's base32: no I, L, O or U */
static const char kCodeDigits[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static const int kCodeChars = 32;
static const int kCodeGroup = 4;
static const int kCodeBytes = kCodeChars * 5 / 8;

static unsigned long long s_ops = crypto_pwhash_OPSLIMIT_MODERATE;
static size_t s_memory = crypto_pwhash_MEMLIMIT_MODERATE;


bool init()
{
    static int result = sodium_init();

    return result >= 0;
}


QByteArray randomKey()
{
    QByteArray key(kKeyBytes, 0);

    if (!init())
        return QByteArray();
    randombytes_buf(key.data(), key.size());
    return key;
}


void setPasswordCost(unsigned long long ops, size_t memory)
{
    s_ops = ops;
    s_memory = memory;
}


static QString b64(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64());
}


/* Encrypt @p key by @p kek, bound to @p purpose, giving the nonce and
   the ciphertext as fields */
static QString seal(const QByteArray &key, const QByteArray &kek,
                    const QString &purpose)
{
    QByteArray nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, 0);
    QByteArray ad = purpose.toUtf8();
    QByteArray out(key.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES,
                   0);
    unsigned long long len = 0;

    randombytes_buf(nonce.data(), nonce.size());
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char *>(out.data()), &len,
            reinterpret_cast<const unsigned char *>(key.constData()),
            key.size(),
            reinterpret_cast<const unsigned char *>(ad.constData()),
            ad.size(), nullptr,
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(kek.constData())))
        return QString();
    out.resize(len);
    return b64(nonce) + "$" + b64(out);
}


/* Undo seal(), given its two fields */
static QByteArray openSealed(const QString &nonceText,
                             const QString &sealedText,
                             const QByteArray &kek, const QString &purpose)
{
    QByteArray nonce = QByteArray::fromBase64(nonceText.toLatin1());
    QByteArray sealed = QByteArray::fromBase64(sealedText.toLatin1());
    QByteArray ad = purpose.toUtf8();
    QByteArray key(kKeyBytes, 0);
    unsigned long long len = 0;

    if (nonce.size() != crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
        || sealed.size() != kKeyBytes
                                + crypto_aead_xchacha20poly1305_ietf_ABYTES
        || kek.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES)
        return QByteArray();
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char *>(key.data()), &len, nullptr,
            reinterpret_cast<const unsigned char *>(sealed.constData()),
            sealed.size(),
            reinterpret_cast<const unsigned char *>(ad.constData()),
            ad.size(),
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(kek.constData()))
        || len != kKeyBytes)
        return QByteArray();
    return key;
}


/* Stretch a password into a wrapping key, or an empty array if it fails,
   as when there is not enough memory */
static QByteArray stretch(const QByteArray &password, const QByteArray &salt,
                          unsigned long long ops, size_t memory)
{
    QByteArray kek(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, 0);

    if (salt.size() != crypto_pwhash_SALTBYTES
        || ops < crypto_pwhash_OPSLIMIT_MIN
        || ops > crypto_pwhash_OPSLIMIT_MAX
        || memory < crypto_pwhash_MEMLIMIT_MIN
        || memory > crypto_pwhash_MEMLIMIT_MAX)
        return QByteArray();
    if (crypto_pwhash(reinterpret_cast<unsigned char *>(kek.data()),
                      kek.size(), password.constData(), password.size(),
                      reinterpret_cast<const unsigned char *>(
                          salt.constData()),
                      ops, memory, crypto_pwhash_ALG_ARGON2ID13))
        return QByteArray();
    return kek;
}


/* Turn a random secret into a wrapping key */
static QByteArray derive(const QByteArray &secret)
{
    QByteArray kek(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, 0);

    crypto_generichash(reinterpret_cast<unsigned char *>(kek.data()),
                       kek.size(),
                       reinterpret_cast<const unsigned char *>(
                           secret.constData()),
                       secret.size(),
                       reinterpret_cast<const unsigned char *>(kSecretDomain),
                       sizeof(kSecretDomain) - 1);
    return kek;
}


QString wrapWithPassword(const QByteArray &key, const QString &password,
                         const QString &purpose)
{
    QByteArray salt(crypto_pwhash_SALTBYTES, 0);

    if (!init() || key.size() != kKeyBytes || password.isEmpty())
        return QString();
    randombytes_buf(salt.data(), salt.size());

    QByteArray kek = stretch(password.toUtf8(), salt, s_ops, s_memory);

    if (kek.isEmpty())
        return QString();

    QString sealed = seal(key, kek, purpose);

    sodium_memzero(kek.data(), kek.size());
    if (sealed.isEmpty())
        return QString();
    return QString("%1$%2$%3$%4$%5").arg(kPasswordMethod).arg(s_ops)
        .arg(s_memory).arg(b64(salt), sealed);
}


QString wrapWithSecret(const QByteArray &key, const QByteArray &secret,
                       const QString &purpose)
{
    if (!init() || key.size() != kKeyBytes || secret.size() < 16)
        return QString();

    QByteArray kek = derive(secret);
    QString sealed = seal(key, kek, purpose);

    sodium_memzero(kek.data(), kek.size());
    if (sealed.isEmpty())
        return QString();
    return QString(kSecretMethod) + "$" + sealed;
}


QByteArray unwrap(const QString &wrapped, const QByteArray &password,
                  const QString &purpose)
{
    QStringList fields = wrapped.split('$');
    QByteArray kek, key;

    if (!init() || password.isEmpty())
        return QByteArray();
    if (fields.size() == 6 && fields[0] == kPasswordMethod) {
        bool opsOk = false, memOk = false;
        unsigned long long ops = fields[1].toULongLong(&opsOk);
        unsigned long long memory = fields[2].toULongLong(&memOk);

        if (!opsOk || !memOk)
            return QByteArray();
        kek = stretch(password,
                      QByteArray::fromBase64(fields[3].toLatin1()), ops,
                      memory);
        if (!kek.isEmpty())
            key = openSealed(fields[4], fields[5], kek, purpose);
    } else if (fields.size() == 3 && fields[0] == kSecretMethod) {
        kek = derive(password);
        key = openSealed(fields[1], fields[2], kek, purpose);
    }
    if (!kek.isEmpty())
        sodium_memzero(kek.data(), kek.size());
    return key;
}


QString makeRecoveryCode(QByteArray &secret)
{
    QString code;
    quint32 bits = 0;
    int have = 0;

    secret.resize(kCodeBytes);
    if (!init())
        return QString();
    randombytes_buf(secret.data(), secret.size());
    for (char byte : secret) {
        bits = (bits << 8) | quint8(byte);
        have += 8;
        while (have >= 5) {
            have -= 5;
            if (code.size() % (kCodeGroup + 1) == kCodeGroup)
                code += '-';
            code += kCodeDigits[(bits >> have) & 31];
        }
    }

    return code;
}


bool readRecoveryCode(const QString &code, QByteArray &secret)
{
    quint32 bits = 0;
    int have = 0, chars = 0;

    secret.clear();
    for (QChar ch : code.toUpper()) {
        if (ch == '-' || ch.isSpace())
            continue;
        if (ch == 'I' || ch == 'L')
            ch = '1';
        else if (ch == 'O')
            ch = '0';

        const char *pos = ch.unicode() < 128
            ? strchr(kCodeDigits, char(ch.unicode())) : nullptr;

        if (!pos || !*pos)
            return false;
        bits = (bits << 5) | quint32(pos - kCodeDigits);
        have += 5;
        if (have >= 8) {
            have -= 8;
            secret += char((bits >> have) & 0xff);
        }
        chars++;
    }

    if (chars != kCodeChars) {
        secret.clear();
        return false;
    }
    return true;
}

}  // namespace KeyWrap
