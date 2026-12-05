// egsign: Keyrondo's release key (README: Releasing).
//   egsign new <key file> [name]      makes a key; asks for its passphrase twice
//   egsign sign <key file> <file>     writes <file>.sig; asks for the passphrase
//   egsign check <file> [key file]    <file>.sig against the keys built into Keyrondo, or against that key
//   egsign public <key file>          the line for Keyrondo's list of keys (src/core/signing.cpp)
// The passphrase is read from the console without being shown; from a pipe (the tests) the first line counts.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <cstdio>

#include "core/signing.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {
int fail(const QString &s) {
    std::fputs(qPrintable(s + QLatin1Char('\n')), stderr);
    return 1;
}
void say(const QString &s) {
    std::fputs(qPrintable(s + QLatin1Char('\n')), stdout);
    std::fflush(stdout);
}

QString passphrase(const char *prompt) {
    std::fputs(prompt, stderr);
    std::fflush(stderr);
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    QString s;
    if (GetConsoleMode(in, &mode)) {
        SetConsoleMode(in, (mode & ~DWORD(ENABLE_ECHO_INPUT)) | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
        wchar_t buf[1024];
        DWORD n = 0;
        const BOOL ok = ReadConsoleW(in, buf, 1023, &n, nullptr);
        SetConsoleMode(in, mode);
        std::fputs("\n", stderr);
        if (ok) s = QString::fromWCharArray(buf, int(n));
        SecureZeroMemory(buf, sizeof buf);
    } else {  // a pipe
        QByteArray line;
        char c;
        DWORD n = 0;
        while (ReadFile(in, &c, 1, &n, nullptr) && n == 1 && c != '\n') line += c;
        s = QString::fromUtf8(line);
        Signing::wipe(line);
    }
    while (s.endsWith(QLatin1Char('\n')) || s.endsWith(QLatin1Char('\r'))) s.chop(1);
    return s;
}

bool readJson(const QString &path, QJsonObject *o) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    *o = QJsonDocument::fromJson(f.read(1 << 20)).object();
    return true;
}

bool readAll(const QString &path, QByteArray *b, qint64 most = 64ll << 20) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > most) return false;
    *b = f.readAll();
    return true;
}

bool write(const QString &path, const QByteArray &b) {
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(b) == b.size() && f.commit();
}

int makeKey(const QString &path, const QString &name) {
    if (QFileInfo::exists(path)) return fail(QStringLiteral("There's a file at %1 already; it isn't replaced.").arg(QDir::toNativeSeparators(path)));
    Signing::Key k;
    k.name = name;
    QByteArray secret;
    if (!Signing::generate(&k, &secret)) return fail(QStringLiteral("Windows couldn't make a key."));
    say(QStringLiteral("A new release key, \"%1\". Its passphrase locks it: without the passphrase the key can't sign, and nobody can find it again.").arg(name));
    QString p = passphrase("Passphrase (at least 12 characters; it isn't shown): ");
    if (p.size() < 12) {
        Signing::wipe(secret);
        return fail(QStringLiteral("That's shorter than 12 characters: nothing was made."));
    }
    if (passphrase("The same once more: ") != p) {
        Signing::wipe(secret);
        return fail(QStringLiteral("The two weren't the same: nothing was made."));
    }
    say(QStringLiteral("Sealing it (a second or two)..."));
    const QJsonObject o = Signing::keyFile(k, secret, p);
    Signing::wipe(secret);
    if (o.isEmpty()) return fail(QStringLiteral("The key couldn't be sealed: nothing was made."));
    // it has to open again with that passphrase before it's kept
    Signing::Key back;
    QByteArray again;
    QString err;
    if (!Signing::openKeyFile(o, &back, &again, p, &err) || back.publicKey != k.publicKey) return fail(QStringLiteral("The sealed key didn't open again (%1): nothing was made.").arg(err));
    Signing::wipe(again);
    p.fill(QLatin1Char(' '));
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!write(path, QJsonDocument(o).toJson())) return fail(QStringLiteral("Can't write %1.").arg(QDir::toNativeSeparators(path)));
    say(QStringLiteral("Made %1\nName: %2   id: %3").arg(QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()), k.name, k.id()));
    say(QStringLiteral("Keep the passphrase in your password manager, and a copy of this file somewhere else (a USB stick, your cloud storage)."));
    return 0;
}

int signFile(const QString &keyPath, const QString &path) {
    QJsonObject o;
    if (!readJson(keyPath, &o)) return fail(QStringLiteral("There's no release key at %1.").arg(QDir::toNativeSeparators(keyPath)));
    Signing::Key k;
    QString err;
    if (!Signing::openKeyFile(o, &k, nullptr, {}, &err)) return fail(err);
    QByteArray data;
    if (!readAll(path, &data)) return fail(QStringLiteral("%1 can't be read.").arg(QDir::toNativeSeparators(path)));
    say(QStringLiteral("Signing %1 with the release key \"%2\" (%3).").arg(QDir::toNativeSeparators(path), k.name, k.id()));
    DWORD mode = 0;
    const bool console = GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode);
    QByteArray secret;
    for (int tries = console ? 3 : 1; tries > 0; --tries) {
        QString p = passphrase("Its passphrase: ");
        const bool ok = Signing::openKeyFile(o, &k, &secret, p, &err);
        p.fill(QLatin1Char(' '));
        if (ok) break;
        std::fputs(qPrintable(err + QLatin1Char('\n')), stderr);
    }
    if (secret.isEmpty()) return fail(QStringLiteral("Nothing was signed."));
    const QByteArray sig = Signing::sign(k, secret, data);
    Signing::wipe(secret);
    if (sig.isEmpty()) return fail(QStringLiteral("Windows couldn't sign it."));
    if (!write(path + QStringLiteral(".sig"), Signing::signatureFile(k, sig))) return fail(QStringLiteral("Can't write %1.sig.").arg(QDir::toNativeSeparators(path)));
    say(QStringLiteral("Signed: %1.sig").arg(QDir::toNativeSeparators(path)));
    return 0;
}

int checkFile(const QString &path, const QString &keyPath) {
    QList<Signing::Key> keys = Signing::trusted();
    if (!keyPath.isEmpty()) {
        QJsonObject o;
        Signing::Key k;
        QString err;
        if (!readJson(keyPath, &o)) return fail(QStringLiteral("There's no release key at %1.").arg(QDir::toNativeSeparators(keyPath)));
        if (!Signing::openKeyFile(o, &k, nullptr, {}, &err)) return fail(err);
        keys = {k};
    }
    if (keys.isEmpty()) return fail(QStringLiteral("This Keyrondo has no release keys built in."));
    QByteArray data, sig;
    if (!readAll(path, &data)) return fail(QStringLiteral("%1 can't be read.").arg(QDir::toNativeSeparators(path)));
    if (!readAll(path + QStringLiteral(".sig"), &sig, 1 << 16)) return fail(QStringLiteral("%1.sig isn't there.").arg(QDir::toNativeSeparators(path)));
    QString who, err;
    if (!Signing::check(data, sig, keys, &who, &err)) return fail(err);
    say(QStringLiteral("Good: signed with the release key \"%1\"%2.").arg(who, keyPath.isEmpty() ? QStringLiteral(", one this Keyrondo knows") : QString()));
    return 0;
}

int publicLine(const QString &keyPath) {
    QJsonObject o;
    Signing::Key k;
    QString err;
    if (!readJson(keyPath, &o)) return fail(QStringLiteral("There's no release key at %1.").arg(QDir::toNativeSeparators(keyPath)));
    if (!Signing::openKeyFile(o, &k, nullptr, {}, &err)) return fail(err);
    say(QStringLiteral("    {\"%1\", \"%2\"},  // %3").arg(k.name, QString::fromLatin1(k.publicKey.toBase64()), k.id()));
    return 0;
}
}  // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList a = app.arguments().mid(1);
    const QString cmd = a.value(0);
    if (cmd == QLatin1String("new") && (a.size() == 2 || a.size() == 3)) return makeKey(a[1], a.value(2, QStringLiteral("main")));
    if (cmd == QLatin1String("sign") && a.size() == 3) return signFile(a[1], a[2]);
    if (cmd == QLatin1String("check") && (a.size() == 2 || a.size() == 3)) return checkFile(a[1], a.value(2));
    if (cmd == QLatin1String("public") && a.size() == 2) return publicLine(a[1]);
    return fail(QStringLiteral("egsign new <key file> [name] | sign <key file> <file> | check <file> [key file] | public <key file>"));
}
