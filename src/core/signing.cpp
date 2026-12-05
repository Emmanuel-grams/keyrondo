#include "core/signing.h"

#include <QCryptographicHash>
#include <QJsonDocument>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// after windows.h
#include <bcrypt.h>

namespace {
constexpr ULONG P256 = 32;
constexpr int TAG = 16;

// The public halves of the release keys, from "egsign public". When one is lost or stolen, the next version is signed
// with the other one and has a new key in its place; the private halves never come near this repository.
constexpr const char *BUILT_IN[][2] = {
    {"main", "YI+fdPgWw0zuTEt3/FoX0neV902mRgAJfxq0W/UF91cAX2phIITp7nhiMgnVHEzP3mHfSaAyPRuUejU+wA9Txg=="},   // 69ab0f38f06c24c7
    {"spare", "uVRKwtk4ColWiR+NUX9S68lNqnj+FTmyxafz+3QjrgVUqcPHtJdd6MzzbvgzuUKvKAfjhXAZMdqspZZo0kF4Zw=="},  // 0384c1e85e987a3c
};

QList<Signing::Key> g_testing;

struct Alg {
    BCRYPT_ALG_HANDLE h = nullptr;
    explicit Alg(const wchar_t *id, ULONG flags = 0) {
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&h, id, nullptr, flags))) h = nullptr;
    }
    ~Alg() {
        if (h) BCryptCloseAlgorithmProvider(h, 0);
    }
};
struct KeyH {
    BCRYPT_KEY_HANDLE h = nullptr;
    ~KeyH() {
        if (h) BCryptDestroyKey(h);
    }
};

PUCHAR u(const QByteArray &b) { return reinterpret_cast<PUCHAR>(const_cast<char *>(b.constData())); }

QByteArray sha256(const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }

QString b64(const QByteArray &b) { return QString::fromLatin1(b.toBase64()); }
QByteArray unb64(const QJsonValue &v) { return QByteArray::fromBase64(v.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors); }

bool fail(QString *err, const QString &s) {
    if (err) *err = s;
    return false;
}

bool import(KeyH &k, BCRYPT_ALG_HANDLE alg, const Signing::Key &pub, const QByteArray &secret) {
    if (pub.publicKey.size() != int(2 * P256) || (!secret.isEmpty() && secret.size() != int(P256))) return false;
    const BCRYPT_ECCKEY_BLOB head{ULONG(secret.isEmpty() ? BCRYPT_ECDSA_PUBLIC_P256_MAGIC : BCRYPT_ECDSA_PRIVATE_P256_MAGIC), P256};
    QByteArray b(reinterpret_cast<const char *>(&head), sizeof head);
    b += pub.publicKey;
    b += secret;
    const bool ok = BCRYPT_SUCCESS(BCryptImportKeyPair(alg, nullptr, secret.isEmpty() ? BCRYPT_ECCPUBLIC_BLOB : BCRYPT_ECCPRIVATE_BLOB, &k.h, u(b), ULONG(b.size()), 0));
    Signing::wipe(b);
    return ok;
}

QByteArray random(int n) {
    QByteArray b(n, '\0');
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, u(b), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ? b : QByteArray();
}

QByteArray derive(const QString &passphrase, const QByteArray &salt, int iterations) {
    Alg hmac(BCRYPT_SHA256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    QByteArray p = passphrase.toUtf8(), out(32, '\0');
    const bool ok = hmac.h && BCRYPT_SUCCESS(BCryptDeriveKeyPBKDF2(hmac.h, u(p), ULONG(p.size()), u(salt), ULONG(salt.size()), ULONGLONG(iterations), u(out), ULONG(out.size()), 0));
    Signing::wipe(p);
    if (!ok) Signing::wipe(out);
    return ok ? out : QByteArray();
}

// AES-256-GCM; what it belongs to (the public half) is checked along with it
bool gcm(bool seal, const QByteArray &key, const QByteArray &nonce, const QByteArray &aad, const QByteArray &in, QByteArray *out, QByteArray *tag) {
    Alg aes(BCRYPT_AES_ALGORITHM);
    if (!aes.h || !BCRYPT_SUCCESS(BCryptSetProperty(aes.h, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0))) return false;
    KeyH k;
    if (!BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(aes.h, &k.h, nullptr, 0, u(key), ULONG(key.size()), 0))) return false;
    if (seal) *tag = QByteArray(TAG, '\0');
    if (tag->size() != TAG) return false;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = u(nonce);
    info.cbNonce = ULONG(nonce.size());
    info.pbAuthData = u(aad);
    info.cbAuthData = ULONG(aad.size());
    info.pbTag = reinterpret_cast<PUCHAR>(tag->data());
    info.cbTag = TAG;
    *out = QByteArray(in.size(), '\0');
    ULONG n = 0;
    const NTSTATUS s = seal ? BCryptEncrypt(k.h, u(in), ULONG(in.size()), &info, nullptr, 0, reinterpret_cast<PUCHAR>(out->data()), ULONG(out->size()), &n, 0)
                            : BCryptDecrypt(k.h, u(in), ULONG(in.size()), &info, nullptr, 0, reinterpret_cast<PUCHAR>(out->data()), ULONG(out->size()), &n, 0);
    if (BCRYPT_SUCCESS(s) && n == ULONG(in.size())) return true;
    Signing::wipe(*out);
    out->clear();
    return false;
}
}  // namespace

namespace Signing {

void wipe(QByteArray &b) {
    if (!b.isEmpty()) SecureZeroMemory(b.data(), size_t(b.size()));
}

QString Key::id() const { return QString::fromLatin1(sha256(publicKey).toHex().left(16)); }

QList<Key> trusted() {
    if (!g_testing.isEmpty()) return g_testing;
    QList<Key> k;
    for (const auto &x : BUILT_IN)
        if (x[0]) k.append({QString::fromLatin1(x[0]), QByteArray::fromBase64(x[1])});
    return k;
}

void trustForTesting(const QList<Key> &keys) { g_testing = keys; }

bool valid(const Key &k) {
    Alg ec(BCRYPT_ECDSA_P256_ALGORITHM);
    KeyH h;
    return ec.h && import(h, ec.h, k, {});
}

bool generate(Key *pub, QByteArray *secret) {
    Alg ec(BCRYPT_ECDSA_P256_ALGORITHM);
    KeyH k;
    if (!ec.h || !BCRYPT_SUCCESS(BCryptGenerateKeyPair(ec.h, &k.h, 256, 0)) || !BCRYPT_SUCCESS(BCryptFinalizeKeyPair(k.h, 0))) return false;
    const int head = sizeof(BCRYPT_ECCKEY_BLOB);
    QByteArray b(head + 3 * int(P256), '\0');
    ULONG n = 0;
    const bool ok = BCRYPT_SUCCESS(BCryptExportKey(k.h, nullptr, BCRYPT_ECCPRIVATE_BLOB, reinterpret_cast<PUCHAR>(b.data()), ULONG(b.size()), &n, 0)) && n == ULONG(b.size());
    if (ok) {
        pub->publicKey = b.mid(head, 2 * int(P256));
        *secret = b.mid(head + 2 * int(P256));
    }
    wipe(b);
    return ok;
}

QByteArray sign(const Key &pub, const QByteArray &secret, const QByteArray &data) {
    Alg ec(BCRYPT_ECDSA_P256_ALGORITHM);
    KeyH k;
    if (!ec.h || secret.size() != int(P256) || !import(k, ec.h, pub, secret)) return {};
    const QByteArray h = sha256(data);
    QByteArray sig(2 * int(P256), '\0');
    ULONG n = 0;
    if (!BCRYPT_SUCCESS(BCryptSignHash(k.h, nullptr, u(h), ULONG(h.size()), reinterpret_cast<PUCHAR>(sig.data()), ULONG(sig.size()), &n, 0)) || n != ULONG(sig.size())) return {};
    return verify(pub, data, sig) ? sig : QByteArray();  // only when the private half belongs to the public one
}

bool verify(const Key &pub, const QByteArray &data, const QByteArray &signature) {
    if (signature.size() != int(2 * P256)) return false;
    Alg ec(BCRYPT_ECDSA_P256_ALGORITHM);
    KeyH k;
    if (!ec.h || !import(k, ec.h, pub, {})) return false;
    const QByteArray h = sha256(data);
    return BCryptVerifySignature(k.h, nullptr, u(h), ULONG(h.size()), u(signature), ULONG(signature.size()), 0) == 0;
}

QByteArray signatureFile(const Key &key, const QByteArray &signature) {
    return QJsonDocument(QJsonObject{{QStringLiteral("key"), key.id()}, {QStringLiteral("name"), key.name}, {QStringLiteral("signature"), b64(signature)}}).toJson();
}

bool isSignature(const QByteArray &file) {
    const QJsonObject o = QJsonDocument::fromJson(file).object();
    return o.value(QStringLiteral("key")).isString() && o.value(QStringLiteral("signature")).isString();
}

bool check(const QByteArray &data, const QByteArray &sigFile, const QList<Key> &keys, QString *who, QString *err) {
    const QJsonObject o = QJsonDocument::fromJson(sigFile).object();
    const QString id = o.value(QStringLiteral("key")).toString();
    const QByteArray sig = unb64(o.value(QStringLiteral("signature")));
    if (id.isEmpty() || sig.size() != int(2 * P256)) return fail(err, QStringLiteral("Its signature can't be read."));
    for (const Key &k : keys)
        if (k.id() == id) {
            if (!verify(k, data, sig)) return fail(err, QStringLiteral("Its signature doesn't match: it was changed after it was signed."));
            if (who) *who = k.name;
            return true;
        }
    return fail(err, QStringLiteral("It's signed with a key this Keyrondo doesn't know."));
}

QJsonObject keyFile(const Key &pub, const QByteArray &secret, const QString &passphrase, int iterations) {
    const QByteArray salt = random(16), nonce = random(12);
    QByteArray key = derive(passphrase, salt, iterations), sealed, tag;
    const bool ok = salt.size() == 16 && nonce.size() == 12 && key.size() == 32 && gcm(true, key, nonce, pub.publicKey, secret, &sealed, &tag);
    wipe(key);
    if (!ok) return {};
    return {{QStringLiteral("format"), QStringLiteral("Keyrondo release key")},
            {QStringLiteral("version"), 1},
            {QStringLiteral("name"), pub.name},
            {QStringLiteral("id"), pub.id()},
            {QStringLiteral("public"), b64(pub.publicKey)},
            {QStringLiteral("kdf"), QStringLiteral("PBKDF2-SHA256")},
            {QStringLiteral("iterations"), iterations},
            {QStringLiteral("salt"), b64(salt)},
            {QStringLiteral("cipher"), QStringLiteral("AES-256-GCM")},
            {QStringLiteral("nonce"), b64(nonce)},
            {QStringLiteral("secret"), b64(sealed + tag)}};
}

bool openKeyFile(const QJsonObject &o, Key *pub, QByteArray *secret, const QString &passphrase, QString *err) {
    if (o.value(QStringLiteral("format")).toString() != QLatin1String("Keyrondo release key") || o.value(QStringLiteral("version")).toInt() != 1 ||
        o.value(QStringLiteral("kdf")).toString() != QLatin1String("PBKDF2-SHA256") || o.value(QStringLiteral("cipher")).toString() != QLatin1String("AES-256-GCM"))
        return fail(err, QStringLiteral("This isn't a Keyrondo release key."));
    pub->name = o.value(QStringLiteral("name")).toString();
    pub->publicKey = unb64(o.value(QStringLiteral("public")));
    if (pub->publicKey.size() != int(2 * P256) || o.value(QStringLiteral("id")).toString() != pub->id() || !valid(*pub)) return fail(err, QStringLiteral("This release key is damaged."));
    if (!secret) return true;
    const int iterations = o.value(QStringLiteral("iterations")).toInt();
    const QByteArray salt = unb64(o.value(QStringLiteral("salt"))), nonce = unb64(o.value(QStringLiteral("nonce"))), sealed = unb64(o.value(QStringLiteral("secret")));
    if (iterations < 1 || iterations > 50000000 || salt.size() != 16 || nonce.size() != 12 || sealed.size() != int(P256) + TAG) return fail(err, QStringLiteral("This release key is damaged."));
    QByteArray key = derive(passphrase, salt, iterations), tag = sealed.right(TAG), out;
    const bool ok = key.size() == 32 && gcm(false, key, nonce, pub->publicKey, sealed.left(int(P256)), &out, &tag);
    wipe(key);
    if (!ok) return fail(err, QStringLiteral("That isn't this key's passphrase."));
    if (sign(*pub, out, QByteArrayLiteral("the private half belongs to the public one")).isEmpty()) {
        wipe(out);
        return fail(err, QStringLiteral("This release key is damaged."));
    }
    *secret = out;
    return true;
}

}  // namespace Signing
