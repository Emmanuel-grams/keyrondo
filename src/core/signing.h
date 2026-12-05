// Signatures on Keyrondo's own updates: ECDSA P-256 over SHA-256, done by Windows itself (CNG). The private half of the
// release key stays with whoever makes the releases, sealed with a passphrase; the public halves are built in here, so
// that a stolen GitHub login isn't enough to put a program on everyone's PC. README: Releasing.
#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace Signing {

struct Key {
    QString name;          // "main", "spare"
    QByteArray publicKey;  // its point: X and Y, 32 bytes each
    QString id() const;    // the first 16 hex digits of the public key's SHA-256
};

// The keys Keyrondo's updates have to be signed with: the main one and a spare one, kept apart, for when one is lost
QList<Key> trusted();
void trustForTesting(const QList<Key> &keys);  // empty: the built-in ones again
bool valid(const Key &k);                       // a point Windows takes

// What's beside latest.json in latest.json.sig: {"key": id, "signature": r and s in Base64}
QByteArray signatureFile(const Key &key, const QByteArray &signature);
bool isSignature(const QByteArray &file);  // false for anything else (a web page where it would be)
// Whether data was signed with one of keys; who: that key's name
bool check(const QByteArray &data, const QByteArray &sigFile, const QList<Key> &keys, QString *who, QString *err);

// ---- for egsign and the tests
bool generate(Key *pub, QByteArray *secret);                                         // secret: the private scalar, 32 bytes
QByteArray sign(const Key &pub, const QByteArray &secret, const QByteArray &data);  // r and s, 64 bytes; empty: failed
bool verify(const Key &pub, const QByteArray &data, const QByteArray &signature);
// A key file: the public half in the open, the private one sealed with a passphrase (PBKDF2-SHA256, AES-256-GCM)
QJsonObject keyFile(const Key &pub, const QByteArray &secret, const QString &passphrase, int iterations = 600000);
// secret null: only the public half, without a passphrase
bool openKeyFile(const QJsonObject &o, Key *pub, QByteArray *secret, const QString &passphrase, QString *err);
void wipe(QByteArray &b);

}  // namespace Signing
