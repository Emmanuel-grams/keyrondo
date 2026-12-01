#include "auto/script.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QUuid>

#include "auto/exprlib.h"
#include "auto/table.h"
#include "core/expr.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

QJsonObject Script::toJson() const {
    QJsonObject o{{"id", id}, {"name", name}, {"lang", lang}, {"code", code}};
    if (!note.isEmpty()) o["note"] = note;
    if (background) o["background"] = true;
    if (atStart) o["atStart"] = true;
    return o;
}

Script Script::fromJson(const QJsonObject &o) {
    Script s;
    s.id = o["id"].toString();
    s.name = o["name"].toString();
    s.lang = o["lang"].toString();
    s.code = o["code"].toString();
    s.note = o["note"].toString();
    s.background = o["background"].toBool();
    s.atStart = o["atStart"].toBool();
    return s;
}

namespace Scripts {
static QString system32(const char *exe) { return QDir::toNativeSeparators(qEnvironmentVariable("SystemRoot") + QStringLiteral("/System32/") + QLatin1String(exe)); }

static QString firstOf(const QStringList &l) {
    for (const QString &f : l)
        if (!f.isEmpty() && QFileInfo::exists(f)) return QDir::toNativeSeparators(f);
    return {};
}

static QString ahk(int version) {
    QStringList dirs;
    for (const char *k : {"HKEY_LOCAL_MACHINE\\SOFTWARE\\AutoHotkey", "HKEY_CURRENT_USER\\SOFTWARE\\AutoHotkey", "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\AutoHotkey"}) {
        const QString d = QSettings(QLatin1String(k), QSettings::NativeFormat).value(QStringLiteral("InstallDir")).toString();
        if (!d.isEmpty()) dirs << d;
    }
    dirs << qEnvironmentVariable("ProgramFiles") + QStringLiteral("/AutoHotkey") << qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs/AutoHotkey");
    for (const QString &d : std::as_const(dirs)) {
        if (version == 2) {
            const QString f = firstOf({d + QStringLiteral("/v2/AutoHotkey64.exe"), d + QStringLiteral("/v2/AutoHotkey32.exe"), d + QStringLiteral("/AutoHotkey64.exe")});
            if (!f.isEmpty()) return f;
        } else {
            for (const QFileInfo &v : QDir(d).entryInfoList({QStringLiteral("v1*")}, QDir::Dirs, QDir::Name | QDir::Reversed)) {
                const QString f = firstOf({v.absoluteFilePath() + QStringLiteral("/AutoHotkeyU64.exe"), v.absoluteFilePath() + QStringLiteral("/AutoHotkeyU32.exe")});
                if (!f.isEmpty()) return f;
            }
            const QString f = firstOf({d + QStringLiteral("/AutoHotkeyU64.exe"), d + QStringLiteral("/AutoHotkeyU32.exe")});
            if (!f.isEmpty()) return f;
        }
    }
    return {};
}

static QString python() {
    // the Store's stand-in would open the Store
    for (const QString &d : qEnvironmentVariable("PATH").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        if (d.contains(QLatin1String("WindowsApps"), Qt::CaseInsensitive)) continue;
        const QString f = QDir(d).filePath(QStringLiteral("python.exe"));
        if (QFileInfo::exists(f)) return QDir::toNativeSeparators(f);
    }
    for (const QFileInfo &f : QDir(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs/Python")).entryInfoList({QStringLiteral("Python3*")}, QDir::Dirs, QDir::Name | QDir::Reversed))
        if (QFileInfo::exists(f.absoluteFilePath() + QStringLiteral("/python.exe"))) return QDir::toNativeSeparators(f.absoluteFilePath() + QStringLiteral("/python.exe"));
    const QString py = qEnvironmentVariable("SystemRoot") + QStringLiteral("/py.exe");
    return QFileInfo::exists(py) ? QDir::toNativeSeparators(py) : QString();
}

QVector<Lang> langs() {
    static const QVector<Lang> all = {
        {QStringLiteral("ahk2"), QStringLiteral("AutoHotkey v2"), QStringLiteral("ahk"), ahk(2), QStringLiteral("https://www.autohotkey.com")},
        {QStringLiteral("ahk1"), QStringLiteral("AutoHotkey v1"), QStringLiteral("ahk"), ahk(1), QStringLiteral("https://www.autohotkey.com")},
        {QStringLiteral("powershell"), QStringLiteral("PowerShell"), QStringLiteral("ps1"), system32("WindowsPowerShell\\v1.0\\powershell.exe"), {}},
        {QStringLiteral("pwsh"), QStringLiteral("PowerShell 7"), QStringLiteral("ps1"), QDir::toNativeSeparators(QStandardPaths::findExecutable(QStringLiteral("pwsh"))), QStringLiteral("https://aka.ms/powershell")},
        {QStringLiteral("python"), QStringLiteral("Python"), QStringLiteral("py"), python(), QStringLiteral("https://www.python.org")},
        {QStringLiteral("batch"), QStringLiteral("Batch (cmd)"), QStringLiteral("cmd"), system32("cmd.exe"), {}},
        {QStringLiteral("vbs"), QStringLiteral("VBScript"), QStringLiteral("vbs"), firstOf({system32("cscript.exe")}).isEmpty() || !QFileInfo::exists(system32("vbscript.dll")) ? QString() : system32("cscript.exe"), {}},
        {QStringLiteral("js"), QStringLiteral("JavaScript (Windows)"), QStringLiteral("js"), firstOf({system32("cscript.exe")}), {}},
        {QStringLiteral("node"), QStringLiteral("JavaScript (Node.js)"), QStringLiteral("mjs"), QDir::toNativeSeparators(QStandardPaths::findExecutable(QStringLiteral("node"))), QStringLiteral("https://nodejs.org")},
    };
    return all;
}

Lang lang(const QString &id) {
    for (const Lang &l : langs())
        if (l.id == id) return l;
    return {};
}

QString guess(const QString &code, const QString &file) {
    const QString x = QFileInfo(file).suffix().toLower();
    if (x == QLatin1String("ps1")) return QStringLiteral("powershell");
    if (x == QLatin1String("py") || x == QLatin1String("pyw")) return QStringLiteral("python");
    if (x == QLatin1String("cmd") || x == QLatin1String("bat")) return QStringLiteral("batch");
    if (x == QLatin1String("vbs")) return QStringLiteral("vbs");
    if (x == QLatin1String("mjs")) return QStringLiteral("node");
    if (x == QLatin1String("js")) return code.contains(QLatin1String("WScript")) || code.contains(QLatin1String("ActiveXObject")) ? QStringLiteral("js") : QStringLiteral("node");
    const auto has = [&](const char *re) { return QRegularExpression(QLatin1String(re), QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption).match(code).hasMatch(); };
    if (has("^\\s*#Requires AutoHotkey v1") || has("^\\s*(MsgBox|Send|Sleep|WinActivate|Run|SetTitleMatchMode|IfWinActive|StringReplace|FileAppend|Loop),") || has("%\\w+%\\s*$")) {
        if (x == QLatin1String("ahk") || has("^\\S+::")) return QStringLiteral("ahk1");
    }
    if (x == QLatin1String("ahk") || has("^\\s*#(Requires AutoHotkey|SingleInstance|HotIf|NoEnv)") || has("^[\\^!+#<>*~$]*[\\w]+( & \\w+)?::") || has("^\\s*:[*?cor0-9]*:\\S+::")) return has("^\\s*#Requires AutoHotkey v1") || has("#NoEnv") ? QStringLiteral("ahk1") : QStringLiteral("ahk2");
    if (has("^\\s*(import \\w+|from \\w+ import|def \\w+\\()") || has("^\\s*print\\(")) return QStringLiteral("python");
    if (has("^\\s*@?echo off") || has("^\\s*(set|if|for|goto) .*%")) return QStringLiteral("batch");
    if (has("^\\s*(param\\s*\\(|\\$\\w+\\s*=|Get-\\w+|Write-\\w+)")) return QStringLiteral("powershell");
    if (has("^\\s*(Dim |Set \\w+ = CreateObject|MsgBox ")) return QStringLiteral("vbs");
    if (has("WScript\\.|ActiveXObject")) return QStringLiteral("js");
    return QStringLiteral("ahk2");
}

// ------------------------------------------------------------------------------------------------ values
static QString literal(const QString &lang, const QVariant &v);

// Lists are arrays, records are maps, tables are arrays of maps.
static QString ahkObject(const QString &lang, const QVariant &v) {
    const bool two = lang == QLatin1String("ahk2");
    QStringList l;
    if (v.typeId() == QMetaType::QVariantMap) {
        const QVariantMap m = v.toMap();
        for (auto i = m.begin(); i != m.end(); ++i) l << literal(lang, i.key()) + (two ? QStringLiteral(", ") : QStringLiteral(": ")) + literal(lang, i.value());
        return (two ? QStringLiteral("Map(%1)") : QStringLiteral("{%1}")).arg(l.join(QStringLiteral(", ")));
    }
    if (v.typeId() == qMetaTypeId<Table>()) {
        const Table t = v.value<Table>();
        for (int r = 0; r < t.rows.size(); ++r) l << ahkObject(lang, t.row(r));
    } else if (v.typeId() == QMetaType::QVariantList) {
        for (const QVariant &x : v.toList()) l << literal(lang, x);
    } else return literal(lang, Expr::toStr(v));
    return QLatin1Char('[') + l.join(QStringLiteral(", ")) + QLatin1Char(']');
}

static QString literal(const QString &lang, const QVariant &v) {
    const bool number = v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong;
    const bool plain = number || v.typeId() == QMetaType::Bool || v.typeId() == QMetaType::QString || !v.isValid();
    const QString s = plain ? Expr::toStr(v) : ExprLib::jsonText(v);
    if (lang == QLatin1String("ahk2") || lang == QLatin1String("ahk1")) {
        if (number) return s;
        if (v.typeId() == QMetaType::Bool) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        if (!plain) return ahkObject(lang, v);
        QString q = s;
        q.replace(QLatin1Char('`'), QLatin1String("``")).replace(QLatin1String("\r\n"), QLatin1String("`n")).replace(QLatin1Char('\n'), QLatin1String("`n")).replace(QLatin1Char('\r'), QLatin1String("`r")).replace(QLatin1Char('\t'), QLatin1String("`t"));
        if (lang == QLatin1String("ahk2")) q.replace(QLatin1Char('"'), QLatin1String("`\"")).replace(QLatin1Char(';'), QLatin1String("`;"));
        else q.replace(QLatin1Char('"'), QLatin1String("\"\"")).replace(QLatin1Char(';'), QLatin1String("`;")).replace(QLatin1Char('%'), QLatin1String("`%"));
        return QLatin1Char('"') + q + QLatin1Char('"');
    }
    if (lang == QLatin1String("powershell") || lang == QLatin1String("pwsh")) {
        if (number) return s;
        if (v.typeId() == QMetaType::Bool) return v.toBool() ? QStringLiteral("$true") : QStringLiteral("$false");
        const QString q = QLatin1Char('\'') + QString(s).replace(QLatin1Char('\''), QLatin1String("''")) + QLatin1Char('\'');
        return plain ? q : QStringLiteral("(%1 | ConvertFrom-Json)").arg(q);
    }
    if (lang == QLatin1String("vbs")) {
        if (number) return s;
        QString q = s;
        q.replace(QLatin1Char('"'), QLatin1String("\"\"")).remove(QLatin1Char('\r')).replace(QLatin1Char('\n'), QLatin1String("\" & vbCrLf & \""));
        return QLatin1Char('"') + q + QLatin1Char('"');
    }
    if (lang == QLatin1String("python")) {
        if (v.typeId() == QMetaType::Bool) return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
        if (number) return s;
        const QString j = ExprLib::jsonText(plain ? QVariant(s) : QVariant(s));
        return plain ? j : QStringLiteral("__import__('json').loads(%1)").arg(j);
    }
    return number ? s : plain ? ExprLib::jsonText(v.typeId() == QMetaType::Bool ? v : QVariant(s)) : s;  // JavaScript
}

QString prelude(const QString &lang, const QVariantMap &vars) {
    QString o;
    const bool ahk2 = lang == QLatin1String("ahk2"), ahk1 = lang == QLatin1String("ahk1"), ps = lang == QLatin1String("powershell") || lang == QLatin1String("pwsh"), py = lang == QLatin1String("python"), vbs = lang == QLatin1String("vbs"), batch = lang == QLatin1String("batch"), js = lang == QLatin1String("js"), node = lang == QLatin1String("node");
    if (ahk2)
        o += QStringLiteral("#Requires AutoHotkey v2\n#Warn All, StdOut\nOnError(KeyrondoError)\nKeyrondoError(e, mode) {\n    FileAppend(\"Line \" (e.Line - KeyrondoLines) \": \" e.Message (e.Extra = \"\" ? \"\" : \" (\" e.Extra \")\") \"`n\", \"*\", \"UTF-8\")\n    ExitApp(2)\n}\nOut(x := \"\") {\n    FileAppend(x \"`n\", \"*\", \"UTF-8\")\n}\nGive(name, value) {\n    FileAppend(\"KEYRONDO:\" name \"=\" StrReplace(value, \"`n\", \"\\n\") \"`n\", \"*\", \"UTF-8\")\n}\n");
    if (ahk1) o += QStringLiteral("#NoEnv\nFileEncoding, UTF-8\n");
    if (ps) o += QStringLiteral("$OutputEncoding = [Console]::OutputEncoding = [Text.Encoding]::UTF8\nfunction Out($x) { Write-Output $x }\nfunction Give($name, $value) { Write-Output (\"KEYRONDO:$name=\" + ([string]$value).Replace(\"`r\", '').Replace(\"`n\", '\\n')) }\n");
    if (py) o += QStringLiteral("import sys\ntry:\n    sys.stdout.reconfigure(encoding='utf-8'); sys.stderr.reconfigure(encoding='utf-8')\nexcept Exception:\n    pass\ndef Out(*x):\n    print(*x, flush=True)\ndef Give(name, value):\n    print('KEYRONDO:%s=%s' % (name, str(value).replace('\\n', '\\\\n')), flush=True)\n");
    if (batch) o += QStringLiteral("@echo off\r\nchcp 65001 >nul\r\n");
    if (vbs) o += QStringLiteral("Sub Out(x)\n    WScript.StdOut.WriteLine x\nEnd Sub\nSub Give(name, value)\n    WScript.StdOut.WriteLine \"KEYRONDO:\" & name & \"=\" & Replace(Replace(value, vbCr, \"\"), vbLf, \"\\n\")\nEnd Sub\n");
    if (js) o += QStringLiteral("function Out(x) { WScript.StdOut.WriteLine(x); }\nfunction Give(name, value) { WScript.StdOut.WriteLine('KEYRONDO:' + name + '=' + String(value).replace(/\\r?\\n/g, '\\\\n')); }\n");
    if (node) o += QStringLiteral("const Out = (...x) => console.log(...x);\nconst Give = (name, value) => console.log('KEYRONDO:' + name + '=' + String(value).replace(/\\r?\\n/g, '\\\\n'));\n");
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z_]\\w*$"));
    for (auto i = vars.begin(); i != vars.end(); ++i) {
        if (!ok.match(i.key()).hasMatch()) continue;
        if (batch) {
            QString v = Expr::toStr(i.value());
            v.remove(QLatin1Char('\r')).replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('%'), QLatin1String("%%"));
            o += QStringLiteral("set \"%1=%2\"\r\n").arg(i.key(), v);
        } else {
            const bool rows = i.value().typeId() == qMetaTypeId<Table>() || i.value().typeId() == QMetaType::QVariantList;
            if ((ahk1 || ahk2) && rows) {  // a line of its own for each: one line can't be endless
                o += QStringLiteral("global %1 := []\n").arg(i.key());
                const Table t = i.value().typeId() == qMetaTypeId<Table>() ? i.value().value<Table>() : Table();
                const QVariantList list = i.value().toList();
                for (int r = 0; r < (list.isEmpty() ? int(t.rows.size()) : int(list.size())); ++r) o += QStringLiteral("%1.Push(%2)\n").arg(i.key(), literal(lang, list.isEmpty() ? QVariant(t.row(r)) : list[r]));
                continue;
            }
            const QString l = literal(lang, i.value());
            o += ahk2 || ahk1 ? QStringLiteral("global %1 := %2\n").arg(i.key(), l) : ps ? QStringLiteral("$%1 = %2\n").arg(i.key(), l) : vbs || py ? QStringLiteral("%1 = %2\n").arg(i.key(), l) : js ? QStringLiteral("var %1 = %2;\n").arg(i.key(), l) : QStringLiteral("let %1 = %2;\n").arg(i.key(), l);
        }
    }
    // so that an error says the line as it's seen in the editor
    if (ahk2) o.replace(QLatin1String("KeyrondoLines"), QString::number(o.count(QLatin1Char('\n'))));
    return o;
}

QString hint(const QString &lang) {
    if (lang == QLatin1String("ahk2")) return QStringLiteral("Out(\"text\") writes to the output, Give(\"name\", value) sets a variable of the flow.");
    if (lang == QLatin1String("ahk1")) return QStringLiteral("FileAppend, text`n, * writes to the output, FileAppend, KEYRONDO:name=value`n, * sets a variable of the flow.");
    if (lang == QLatin1String("batch")) return QStringLiteral("echo text writes to the output, echo KEYRONDO:name=value sets a variable of the flow.");
    if (lang == QLatin1String("python")) return QStringLiteral("Out(text) writes to the output, Give(\"name\", value) sets a variable of the flow.");
    if (lang == QLatin1String("vbs") || lang == QLatin1String("js")) return QStringLiteral("Out \"text\" writes to the output, Give \"name\", value sets a variable of the flow.");
    if (lang == QLatin1String("node")) return QStringLiteral("Out(text) writes to the output, Give(\"name\", value) sets a variable of the flow.");
    return QStringLiteral("Out \"text\" writes to the output, Give \"name\" $value sets a variable of the flow.");
}

// ------------------------------------------------------------------------------------------------- running
static QString tempFile(const QString &ext) {
    const QString dir = QDir::tempPath() + QStringLiteral("/Keyrondo");
    QDir().mkpath(dir);
    return QDir::toNativeSeparators(dir + QStringLiteral("/run-") + QUuid::createUuid().toString(QUuid::Id128).left(16) + QLatin1Char('.') + ext);
}

static bool writeScript(const QString &file, const QString &lang, const QString &text) {
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return false;
    QString t = text;
    if (lang == QLatin1String("vbs") || lang == QLatin1String("js")) {  // Windows Script Host reads UTF-16
        t.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1String("\r\n"));
        f.write("\xFF\xFE");
        f.write(reinterpret_cast<const char *>(t.utf16()), t.size() * 2);
        return true;
    }
    if (lang == QLatin1String("batch")) t.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1String("\r\n"));
    else if (lang != QLatin1String("python") && lang != QLatin1String("node")) f.write("\xEF\xBB\xBF");
    f.write(t.toUtf8());
    return true;
}

static QStringList argsFor(const QString &lang, const QString &file) {
    if (lang == QLatin1String("ahk2") || lang == QLatin1String("ahk1")) return {QStringLiteral("/ErrorStdOut=UTF-8"), file};
    if (lang == QLatin1String("powershell") || lang == QLatin1String("pwsh")) return {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), file};
    if (lang == QLatin1String("python")) return {QStringLiteral("-X"), QStringLiteral("utf8"), file};
    if (lang == QLatin1String("batch")) return {QStringLiteral("/d"), QStringLiteral("/c"), file};
    if (lang == QLatin1String("vbs")) return {QStringLiteral("//nologo"), QStringLiteral("//U"), file};
    if (lang == QLatin1String("js")) return {QStringLiteral("//nologo"), QStringLiteral("//U"), QStringLiteral("//E:jscript"), file};
    return {file};
}

static QString decode(const QByteArray &b, const QString &lang = {}) {
    if (lang == QLatin1String("vbs") || lang == QLatin1String("js")) return QString::fromUtf16(reinterpret_cast<const char16_t *>(b.constData()), b.size() / 2);
    auto utf = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf(b);
    if (!utf.hasError()) return s;
    const int n = MultiByteToWideChar(CP_OEMCP, 0, b.constData(), int(b.size()), nullptr, 0);
    QString w(n, Qt::Uninitialized);
    MultiByteToWideChar(CP_OEMCP, 0, b.constData(), int(b.size()), reinterpret_cast<wchar_t *>(w.data()), n);
    return w;
}

Result run(const QString &id, const QString &code, const QVariantMap &vars, const QStringList &args, const QString &dir, double timeoutS, const std::function<bool()> &tick, const std::function<void(const QString &)> &onOut) {
    Result r;
    const Lang l = lang(id);
    if (l.program.isEmpty()) {
        r.error = l.name.isEmpty() ? QStringLiteral("“%1” is an unknown language").arg(id) : QStringLiteral("%1 isn't installed on this PC%2").arg(l.name, l.get.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(l.get));
        return r;
    }
    const QString file = tempFile(l.ext);
    if (!writeScript(file, id, prelude(id, vars) + code)) {
        r.error = QStringLiteral("the script can't be written to %1").arg(file);
        return r;
    }
    struct Gone {
        QString f;
        ~Gone() { QFile::remove(f); }
    } gone{file};
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    if (!dir.isEmpty()) p.setWorkingDirectory(dir);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start(l.program, argsFor(id, file) + args);
    if (!p.waitForStarted(15000)) {
        r.error = QStringLiteral("%1 can't be started: %2").arg(l.name, p.errorString());
        return r;
    }
    p.closeWriteChannel();
    QElapsedTimer t;
    t.start();
    QByteArray all;
    const auto take = [&] {
        const QByteArray b = p.readAll();
        all += b;
        if (onOut && !b.isEmpty()) onOut(decode(b, id));
    };
    while (!p.waitForFinished(40)) {
        take();
        if (p.state() == QProcess::NotRunning) break;
        const bool late = timeoutS > 0 && t.elapsed() > qint64(timeoutS * 1000);
        if (late || (tick && !tick())) {
            p.kill();
            p.waitForFinished(3000);
            r.error = late ? QStringLiteral("the script took longer than %1 s").arg(timeoutS) : QStringLiteral("stopped");
            break;
        }
    }
    take();
    r.code = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    QStringList out;
    for (QString line : decode(all, id).remove(QChar(0xFEFF)).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("KEYRONDO:"))) {
            const QString kv = line.mid(9);
            const int e = int(kv.indexOf(QLatin1Char('=')));
            if (e > 0) {
                r.vars.insert(kv.left(e).trimmed(), kv.mid(e + 1).replace(QLatin1String("\\n"), QLatin1String("\n")));
                continue;
            }
        }
        out << line.replace(file, QStringLiteral("script"));
    }
    r.out = out.join(QLatin1Char('\n'));
    while (r.out.endsWith(QLatin1Char('\n'))) r.out.chop(1);
    return r;
}
}  // namespace Scripts

// ============================================================================================== ScriptHost
ScriptHost::~ScriptHost() { stopAll(); }

bool ScriptHost::start(const Script &s, QString *err) {
    stop(s.id);
    const Scripts::Lang l = Scripts::lang(s.lang);
    if (l.program.isEmpty()) {
        if (err) *err = QStringLiteral("%1 isn't installed on this PC").arg(l.name.isEmpty() ? s.lang : l.name);
        return false;
    }
    const QString file = Scripts::tempFile(l.ext);
    // hotkeys and directives have to stay as they are: nothing is put in front of one that stays on
    if (!Scripts::writeScript(file, s.lang, s.code)) {
        if (err) *err = QStringLiteral("the script can't be written");
        return false;
    }
    auto p = std::make_shared<QProcess>();
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    const QString id = s.id;
    connect(p.get(), &QProcess::finished, this, [this, id, file, lang = s.lang, raw = p.get()](int code) {
        const QString out = Scripts::decode(raw->readAll(), lang);
        QFile::remove(file);
        bool mine = false;
        {
            QMutexLocker lk(&m_lock);
            const auto it = m_on.find(id);
            mine = it != m_on.end() && it->p.get() == raw;
        }
        if (mine) {
            QMetaObject::invokeMethod(this, [this, id, raw] {  // not while it's calling
                QMutexLocker lk(&m_lock);
                const auto it = m_on.find(id);
                if (it != m_on.end() && it->p.get() == raw) m_on.erase(it);
                lk.unlock();
                emit changed();
            }, Qt::QueuedConnection);
            emit ended(id, code, out);
        }
    });
    p->start(l.program, Scripts::argsFor(s.lang, file));
    if (!p->waitForStarted(10000)) {
        if (err) *err = QStringLiteral("%1 can't be started: %2").arg(l.name, p->errorString());
        QFile::remove(file);
        return false;
    }
    {
        QMutexLocker lk(&m_lock);
        m_on.insert(id, {p, file});
    }
    emit changed();
    return true;
}

void ScriptHost::stop(const QString &id) {
    One o;
    {
        QMutexLocker lk(&m_lock);
        o = m_on.take(id);
    }
    if (!o.p) return;
    o.p->disconnect(this);
    o.p->kill();
    o.p->waitForFinished(3000);
    QFile::remove(o.file);
    emit changed();
}

void ScriptHost::stopAll() {
    for (const QString &id : all()) stop(id);
}

bool ScriptHost::running(const QString &id) const {
    QMutexLocker lk(&m_lock);
    const auto i = m_on.constFind(id);
    return i != m_on.constEnd() && i->p->state() != QProcess::NotRunning;
}

QStringList ScriptHost::all() const {
    QMutexLocker lk(&m_lock);
    return m_on.keys();
}
