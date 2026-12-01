#include "auto/cdp.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QThread>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>

#include "auto/exprlib.h"

namespace Cdp {
// What's done in the page. Elements: a CSS selector, or text=, label=, placeholder=, name=, xpath=. Found in shadow trees and in
// frames of the same site as well.
static const char *SCRIPT = R"JS((() => {
  if (window.__keyrondo) return window.__keyrondo;
  const norm = s => (s || '').replace(/\s+/g, ' ').trim().toLowerCase();
  const roots = () => {
    const out = [document];
    for (let i = 0; i < out.length && i < 400; i++) {
      let all = [];
      try { all = out[i].querySelectorAll('*'); } catch (e) { continue; }
      for (const e of all) {
        if (e.shadowRoot) out.push(e.shadowRoot);
        if (e.tagName === 'IFRAME' || e.tagName === 'FRAME') { try { if (e.contentDocument) out.push(e.contentDocument); } catch (x) {} }
      }
    }
    return out;
  };
  const visible = e => { const r = e.getBoundingClientRect(); if (!r.width && !r.height) return false; const s = getComputedStyle(e); return s.visibility !== 'hidden' && s.display !== 'none'; };
  const byText = (root, t, exact) => {
    const want = norm(t), good = [];
    const tags = 'a,button,input[type=button],input[type=submit],input[type=reset],[role=button],[role=link],[role=tab],[role=menuitem],[role=option],summary,label,option,li,td,th,h1,h2,h3,h4,h5,h6,p,span,div,b,strong,em,legend,dt,dd';
    for (const e of root.querySelectorAll(tags)) {
      const own = norm(e.tagName === 'INPUT' ? e.value : e.innerText !== undefined ? e.innerText : e.textContent), aria = norm(e.getAttribute('aria-label') || e.title);
      if (own === want || aria === want) good.push([0, own.length, e]);
      else if (!exact && want && (own.includes(want) || aria.includes(want))) good.push([1, own.length, e]);
    }
    // the closest match, the innermost element, what can be clicked first
    const click = e => /^(A|BUTTON|INPUT|SUMMARY|LABEL|OPTION)$/.test(e.tagName) || e.getAttribute('role') || e.onclick ? 0 : 1;
    good.sort((a, b) => a[0] - b[0] || (visible(b[2]) - visible(a[2])) || a[1] - b[1] || click(a[2]) - click(b[2]) || (a[2].contains(b[2]) ? 1 : b[2].contains(a[2]) ? -1 : 0));
    return good.map(x => x[2]);
  };
  const fieldOf = (root, t, kinds) => {
    const want = norm(t), strip = s => norm(s).replace(/[:*\s]+$/, ''), w = strip(t), out = [[], []];
    const fields = [...root.querySelectorAll(kinds || 'input:not([type=hidden]),select,textarea,[contenteditable=""],[contenteditable=true],[role=textbox],[role=combobox]')];
    for (const f of fields) {
      const names = [f.getAttribute('aria-label'), f.placeholder, f.name, f.id, f.title];
      if (f.labels) for (const l of f.labels) names.push(l.innerText);
      const by = f.getAttribute('aria-labelledby');
      if (by) for (const id of by.split(/\s+/)) { const l = root.getElementById ? root.getElementById(id) : null; if (l) names.push(l.innerText); }
      const row = f.closest('tr,li,.form-group,.field,div');
      if (row && row.querySelectorAll('input:not([type=hidden]),select,textarea').length === 1) { const c = row.querySelector('label,th,td,span,legend'); if (c && !c.contains(f)) names.push(c.innerText); }
      const ns = names.filter(Boolean).map(strip);
      if (ns.includes(w)) out[0].push(f);
      else if (want.length > 2 && ns.some(n => n.includes(w))) out[1].push(f);
    }
    return out[0].concat(out[1]);
  };
  const all = sel => {
    const out = [];
    for (const root of roots()) {
      const m = /^(text|label|placeholder|name|xpath|exact)=([\s\S]*)$/.exec(sel);
      try {
        if (!m) out.push(...root.querySelectorAll(sel));
        else if (m[1] === 'text') out.push(...byText(root, m[2], false));
        else if (m[1] === 'exact') out.push(...byText(root, m[2], true));
        else if (m[1] === 'label') out.push(...fieldOf(root, m[2]));
        else if (m[1] === 'placeholder') out.push(...[...root.querySelectorAll('[placeholder]')].filter(e => norm(e.placeholder).includes(norm(m[2]))));
        else if (m[1] === 'name') out.push(...[...root.querySelectorAll('[name]')].filter(e => e.name === m[2] || e.getAttribute('name') === m[2]));
        else { const d = root.ownerDocument || root, r = d.evaluate(m[2], root, null, 7, null); for (let i = 0; i < r.snapshotLength; i++) out.push(r.snapshotItem(i)); }
      } catch (e) { if (root === document) throw new Error('"' + sel + '" isn\'t a selector: ' + e.message); }
    }
    return out;
  };
  const one = sel => { const l = all(sel); return l.find(visible) || l[0] || null; };
  const set = (f, v) => {
    f.focus && f.focus();
    if (f.isContentEditable) { f.textContent = v; f.dispatchEvent(new InputEvent('input', {bubbles: true, data: v})); return; }
    const p = f.tagName === 'TEXTAREA' ? HTMLTextAreaElement : f.tagName === 'SELECT' ? HTMLSelectElement : HTMLInputElement;
    const d = Object.getOwnPropertyDescriptor(p.prototype, 'value');
    d && d.set ? d.set.call(f, v) : f.value = v;
    f.dispatchEvent(new Event('input', {bubbles: true}));
    f.dispatchEvent(new Event('change', {bubbles: true}));
  };
  const choose = (f, v) => {
    if (f.tagName !== 'SELECT') throw new Error('it isn\'t a drop-down list');
    const want = norm(v), o = [...f.options].find(x => norm(x.text) === want || x.value === v) || [...f.options].find(x => norm(x.text).includes(want));
    if (!o) throw new Error('"' + v + '" isn\'t in the list (there is: ' + [...f.options].slice(0, 12).map(x => x.text.trim()).join(', ') + ')');
    set(f, o.value); o.selected = true;
  };
  const check = (f, on) => { if (f.checked !== undefined ? f.checked !== on : (f.getAttribute('aria-checked') === 'true') !== on) f.click(); };
  const rows = t => [...t.rows].map(r => [...r.cells].flatMap(c => Array(Math.min(c.colSpan || 1, 50)).fill(c.innerText.replace(/\s+/g, ' ').trim())));
  const value = (e, what) => {
    if (!e) return '';
    if (!what || what === 'text') return e.value !== undefined && /^(INPUT|TEXTAREA|SELECT)$/.test(e.tagName) ? (e.tagName === 'SELECT' ? (e.selectedOptions[0] || {}).text || '' : e.type === 'checkbox' || e.type === 'radio' ? String(e.checked) : e.value) : (e.innerText !== undefined ? e.innerText : e.textContent).trim();
    if (what === 'html') return e.outerHTML;
    if (what === 'href' || what === 'src') return e[what] || e.getAttribute(what) || '';
    return e.getAttribute(what) !== null ? e.getAttribute(what) : e[what] === undefined ? '' : String(e[what]);
  };
  const path = e => {
    if (e.id && /^[A-Za-z][\w-]*$/.test(e.id) && document.querySelectorAll('#' + e.id).length === 1) return '#' + e.id;
    for (const a of ['name', 'data-testid', 'aria-label', 'placeholder']) { const v = e.getAttribute && e.getAttribute(a); if (v && v.length < 60) { const s = e.tagName.toLowerCase() + '[' + a + '="' + v.replace(/"/g, '\\"') + '"]'; try { if (document.querySelectorAll(s).length === 1) return s; } catch (x) {} } }
    const t = (e.innerText || '').replace(/\s+/g, ' ').trim();
    if (/^(A|BUTTON|LABEL|SUMMARY)$/.test(e.tagName) && t && t.length < 40) { const l = byText(document, t, true); if (l[0] === e) return 'text=' + t; }
    const parts = [];
    for (let x = e; x && x.nodeType === 1 && x !== document.documentElement; x = x.parentElement) {
      if (x.id && /^[A-Za-z][\w-]*$/.test(x.id)) { parts.unshift('#' + x.id); break; }
      const same = x.parentElement ? [...x.parentElement.children].filter(c => c.tagName === x.tagName) : [];
      parts.unshift(x.tagName.toLowerCase() + (same.length > 1 ? ':nth-of-type(' + (same.indexOf(x) + 1) + ')' : ''));
    }
    return parts.join(' > ');
  };
  const K = {
    one, all, path,
    there: sel => { const e = one(sel); return !!e && visible(e); },
    count: sel => all(sel).length,
    act: (sel, what, a) => {
      const e = one(sel);
      if (!e) return {none: 1};
      const at = () => { e.scrollIntoView({block: 'center', inline: 'center', behavior: 'instant'}); let r = e.getBoundingClientRect(), x = r.left + r.width / 2, y = r.top + r.height / 2; for (let d = e.ownerDocument; d !== document && d.defaultView && d.defaultView.frameElement; d = d.defaultView.frameElement.ownerDocument) { const f = d.defaultView.frameElement.getBoundingClientRect(); x += f.left; y += f.top; } return {x, y, w: r.width, h: r.height, l: r.left + scrollX, t: r.top + scrollY}; };
      if (what === 'point') { if (e.disabled) return {busy: 1}; return at(); }
      if (what === 'box') return at();
      if (what === 'focus') { e.scrollIntoView({block: 'center'}); e.focus(); if (a[0] && e.select) e.select(); return {ok: 1}; }
      if (what === 'press') { if (e.disabled) return {busy: 1}; e.click(); return {ok: 1}; }
      if (what === 'set') { if (e.disabled || e.readOnly) return {busy: 1}; if (e.tagName === 'SELECT') choose(e, a[0]); else if (e.type === 'checkbox' || e.type === 'radio') check(e, /^(true|1|yes|on|x)$/i.test(a[0])); else set(e, a[0]); return {ok: 1}; }
      if (what === 'choose') { choose(e, a[0]); return {ok: 1}; }
      if (what === 'check') { check(e, a[0]); return {ok: 1}; }
      if (what === 'value') return {v: value(e, a[0])};
      if (what === 'values') return {v: all(sel).map(x => value(x, a[0]))};
      if (what === 'table') { const t = e.tagName === 'TABLE' ? e : e.querySelector('table') || e.closest('table'); if (!t) throw new Error('it isn\'t a table'); return {v: rows(t)}; }
      if (what === 'scroll') { e.scrollIntoView({block: 'center', behavior: 'instant'}); return {ok: 1}; }
      if (what === 'list') { const out = []; for (const it of all(sel)) out.push(a[0].map(c => { const [s, attr] = c.split('@'); const x = s.trim() === '.' || !s.trim() ? it : it.querySelector(s.trim()); return value(x, (attr || '').trim()); })); return {v: out}; }
      return {ok: 1};
    },
    form: (sel, rec) => {
      const scope = sel ? one(sel) : null, done = [], missing = [];
      for (const [k, v] of Object.entries(rec)) {
        let f = null;
        for (const root of scope ? [scope] : roots()) { try { f = /^[#.\[]/.test(k) ? root.querySelector(k) : fieldOf(root, k).find(visible) || null; } catch (e) {} if (f) break; }
        if (!f) { missing.push(k); continue; }
        if (f.type === 'radio') { const r = [...document.querySelectorAll('input[type=radio]')].filter(x => x.name === f.name); const w = norm(v); const hit = r.find(x => norm(x.value) === w || [...(x.labels || [])].some(l => norm(l.innerText) === w)); if (hit) hit.click(); else { missing.push(k); continue; } }
        else if (f.tagName === 'SELECT') choose(f, v);
        else if (f.type === 'checkbox') check(f, /^(true|1|yes|on|x|y|ja|si|oui)$/i.test(v));
        else set(f, v);
        done.push(k);
      }
      return {done, missing};
    },
    tables: () => [...document.querySelectorAll('table')].filter(visible).map(rows),
    pick: () => new Promise(ok => {
      const box = document.createElement('div');
      box.style.cssText = 'position:fixed;pointer-events:none;z-index:2147483647;border:2px solid #ff7a3d;background:rgba(255,122,61,.18);border-radius:3px';
      document.documentElement.appendChild(box);
      const move = ev => { const e = ev.target, r = e.getBoundingClientRect(); box.style.left = r.left - 2 + 'px'; box.style.top = r.top - 2 + 'px'; box.style.width = r.width + 'px'; box.style.height = r.height + 'px'; };
      const stop = ev => { ev.preventDefault(); ev.stopImmediatePropagation(); };
      const end = v => { box.remove(); removeEventListener('mousemove', move, true); for (const n of ['mousedown', 'mouseup', 'pointerdown', 'pointerup']) removeEventListener(n, stop, true); removeEventListener('click', click, true); removeEventListener('keydown', key, true); ok(v); };
      const click = ev => { stop(ev); const e = ev.composedPath ? ev.composedPath()[0] : ev.target; end({sel: path(e), tag: e.tagName.toLowerCase(), text: (e.innerText || e.value || '').slice(0, 80)}); };
      const key = ev => { if (ev.key === 'Escape') { stop(ev); end(null); } };
      addEventListener('mousemove', move, true);
      for (const n of ['mousedown', 'mouseup', 'pointerdown', 'pointerup']) addEventListener(n, stop, true);
      addEventListener('click', click, true);
      addEventListener('keydown', key, true);
    }),
  };
  Object.defineProperty(window, '__keyrondo', {value: K, configurable: true});
  return K;
})())JS";

// =================================================================================================== Page
Page::Page(const QString &wsUrl, Tick tick, bool ofPage) : m_tick(std::move(tick)) {
    const QUrl u(wsUrl);
    m_s.connectToHost(u.host(), quint16(u.port()));
    if (!m_s.waitForConnected(5000)) throw Error{QStringLiteral("the browser doesn't answer: %1").arg(m_s.errorString())};
    QByteArray key(16, 0);
    for (char &c : key) c = char(QRandomGenerator::global()->generate());
    m_s.write("GET " + u.path().toUtf8() + " HTTP/1.1\r\nHost: " + u.host().toUtf8() + ':' + QByteArray::number(u.port()) + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key.toBase64() + "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    QElapsedTimer t;
    t.start();
    while (!m_in.contains("\r\n\r\n")) {
        if (t.elapsed() > 8000 || (!m_s.waitForReadyRead(200) && m_s.state() != QAbstractSocket::ConnectedState)) throw Error{QStringLiteral("the browser doesn't answer")};
        m_in += m_s.readAll();
    }
    if (!m_in.startsWith("HTTP/1.1 101")) throw Error{QStringLiteral("the browser refused: %1").arg(QString::fromLatin1(m_in.left(60)))};
    m_in.remove(0, m_in.indexOf("\r\n\r\n") + 4);
    if (!ofPage) return;
    call(QStringLiteral("Page.enable"));
    call(QStringLiteral("Runtime.enable"));
}

void Page::send(const QByteArray &text) {
    QByteArray f;
    f += char(0x81);
    const qint64 n = text.size();
    if (n < 126) f += char(0x80 | n);
    else if (n < 65536) f += char(0x80 | 126), f += char(n >> 8), f += char(n);
    else {
        f += char(0x80 | 127);
        for (int k = 7; k >= 0; --k) f += char(n >> (8 * k));
    }
    char mask[4];
    for (char &c : mask) c = char(QRandomGenerator::global()->generate());
    f.append(mask, 4);
    const qsizetype at = f.size();
    f += text;
    for (qsizetype i = 0; i < text.size(); ++i) f[at + i] = char(f[at + i] ^ mask[i & 3]);
    m_s.write(f);
    while (m_s.bytesToWrite() > 0 && m_s.waitForBytesWritten(5000)) {
    }
}

bool Page::receive(QByteArray *text, int ms) {
    QElapsedTimer t;
    t.start();
    for (;;) {
        // a whole frame?
        if (m_in.size() >= 2) {
            const int op = m_in[0] & 15, fin = m_in[0] & 0x80;
            quint64 n = uchar(m_in[1]) & 127;
            qsizetype h = 2;
            bool have = true;
            if (n == 126) {
                have = m_in.size() >= 4;
                if (have) n = quint64(uchar(m_in[2])) << 8 | uchar(m_in[3]), h = 4;
            } else if (n == 127) {
                have = m_in.size() >= 10;
                if (have) {
                    n = 0;
                    for (int k = 2; k < 10; ++k) n = n << 8 | uchar(m_in[k]);
                    h = 10;
                }
            }
            if (have && n > (1ull << 30)) throw Error{QStringLiteral("the browser sent too much")};
            if (have && quint64(m_in.size() - h) >= n) {
                const QByteArray body = m_in.mid(h, qsizetype(n));
                m_in.remove(0, h + qsizetype(n));
                if (op == 8) throw Error{QStringLiteral("the page was closed")};
                if (op == 9 || op == 10) continue;  // ping, pong
                m_part += body;
                if (!fin) continue;
                *text = m_part;
                m_part.clear();
                return true;
            }
        }
        if (m_s.state() != QAbstractSocket::ConnectedState) throw Error{QStringLiteral("the browser was closed")};
        if (t.elapsed() >= ms) return false;
        if (m_tick) m_tick();
        if (m_s.waitForReadyRead(int(qBound<qint64>(qint64(1), qint64(ms - t.elapsed()), qint64(50))))) m_in += m_s.readAll();
    }
}

void Page::event(const QJsonObject &o) {
    const QString m = o["method"].toString();
    if (m == QLatin1String("Page.loadEventFired")) ++loads;
    if (m == QLatin1String("Page.javascriptDialogOpening")) {  // it would hold up everything
        const int id = m_next++;
        send(QJsonDocument(QJsonObject{{"id", id}, {"method", "Page.handleJavaScriptDialog"}, {"params", QJsonObject{{"accept", true}}}}).toJson(QJsonDocument::Compact));
    }
    m_events << m;
    if (m_events.size() > 400) m_events.remove(0, 200);
}

void Page::pump(int ms) {
    QByteArray b;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms && receive(&b, int(qMax<qint64>(1, ms - t.elapsed())))) event(QJsonDocument::fromJson(b).object());
}

bool Page::waitEvent(const QString &name, int ms) {
    m_events.clear();
    QElapsedTimer t;
    t.start();
    QByteArray b;
    while (t.elapsed() < ms) {
        if (receive(&b, int(qMax<qint64>(1, ms - t.elapsed())))) event(QJsonDocument::fromJson(b).object());
        if (m_events.contains(name)) return true;
    }
    return false;
}

QJsonObject Page::call(const QString &method, const QJsonObject &params, int timeoutMs) {
    const int my = m_next++;
    send(QJsonDocument(QJsonObject{{"id", my}, {"method", method}, {"params", params}}).toJson(QJsonDocument::Compact));
    QElapsedTimer t;
    t.start();
    QByteArray b;
    for (;;) {
        const qint64 left = timeoutMs - t.elapsed();
        if (left <= 0 || !receive(&b, int(left))) throw Error{QStringLiteral("the page took too long")};
        const QJsonObject o = QJsonDocument::fromJson(b).object();
        if (o["id"].toInt() != my) {
            if (o.contains("method")) event(o);
            continue;
        }
        if (o.contains("error")) throw Error{o["error"].toObject()["message"].toString()};
        return o["result"].toObject();
    }
}

QJsonValue Page::js(const QString &e, int timeoutMs, bool await) {
    for (int tries = 0;; ++tries) {
        QJsonObject r;
        try {
            r = call(QStringLiteral("Runtime.evaluate"), {{"expression", e}, {"returnByValue", true}, {"awaitPromise", await}, {"userGesture", true}}, timeoutMs);
        } catch (const Error &x) {
            // the page is just being replaced by the next one
            if (tries < 20 && (x.text.contains(QLatin1String("context")) || x.text.contains(QLatin1String("navigated")))) {
                pump(150);
                continue;
            }
            throw;
        }
        if (r.contains("exceptionDetails")) {
            const QJsonObject d = r["exceptionDetails"].toObject();
            QString t = d["exception"].toObject()["description"].toString();
            if (t.isEmpty()) t = d["exception"].toObject()["value"].toVariant().toString();
            if (t.isEmpty()) t = d["text"].toString();
            t = t.section(QLatin1Char('\n'), 0, 0);
            if (t.startsWith(QLatin1String("Error: "))) t = t.mid(7);
            throw Error{t};
        }
        return r["result"].toObject()["value"];
    }
}

static QString quote(const QJsonValue &v) {
    const QString s = QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact));
    return s.mid(1, s.size() - 2);
}

QJsonValue Page::on(const QString &element, const QString &what, const QJsonArray &args, double timeoutS) {
    QElapsedTimer t;
    t.start();
    const QString e = QStringLiteral("(%1).act(%2, %3, %4)").arg(QString::fromLatin1(SCRIPT), quote(element), quote(what), quote(args));
    for (;;) {
        const QJsonObject r = js(e).toObject();
        if (!r.contains("none") && !r.contains("busy")) return r;
        if (t.elapsed() > qint64(timeoutS * 1000)) throw Error{r.contains("busy") ? QStringLiteral("“%1” can't be used: it's greyed out").arg(element) : QStringLiteral("“%1” isn't on the page").arg(element)};
        pump(120);
    }
}

QString script() { return QString::fromLatin1(SCRIPT); }

// ================================================================================================ Browser
// Which profiles are in use by flows, and whether their browser is to stay when the last one ends.
namespace {
struct Use {
    int flows = 0;
    bool stays = false;
};
QMutex useLock;
QHash<QString, Use> &uses() {
    static QHash<QString, Use> u;
    return u;
}
}  // namespace

QString Browser::find(const QString &kind) {
    const QStringList exes = kind == QLatin1String("chrome") ? QStringList{QStringLiteral("chrome.exe")} : kind == QLatin1String("edge") ? QStringList{QStringLiteral("msedge.exe")} : QStringList{QStringLiteral("msedge.exe"), QStringLiteral("chrome.exe"), QStringLiteral("brave.exe")};
    for (const QString &exe : exes)
        for (const char *hive : {"HKEY_LOCAL_MACHINE", "HKEY_CURRENT_USER"}) {
            const QString f = QSettings(QLatin1String(hive) + QStringLiteral("\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe, QSettings::NativeFormat).value(QStringLiteral(".")).toString().remove(QLatin1Char('"'));
            if (!f.isEmpty() && QFileInfo::exists(f)) return QDir::toNativeSeparators(f);
        }
    for (const char *f : {"C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Google/Chrome/Application/chrome.exe"})
        if ((kind.isEmpty() || QString::fromLatin1(f).contains(kind == QLatin1String("chrome") ? QLatin1String("chrome") : QLatin1String("edge"))) && QFileInfo::exists(QLatin1String(f))) return QDir::toNativeSeparators(QLatin1String(f));
    return {};
}

QByteArray Browser::http(const QString &method, const QString &path) {
    QTcpSocket s;
    s.connectToHost(QStringLiteral("127.0.0.1"), m_port);
    if (!s.waitForConnected(2000)) return {};
    s.write(method.toLatin1() + ' ' + path.toUtf8() + " HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(m_port) + "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
    QByteArray b;
    QElapsedTimer t;
    t.start();
    qsizetype need = -1;
    while (t.elapsed() < 8000) {
        if (s.waitForReadyRead(200)) b += s.readAll();
        const qsizetype h = b.indexOf("\r\n\r\n");
        if (h >= 0 && need < 0) {
            const qsizetype c = b.toLower().indexOf("content-length:");
            if (c >= 0 && c < h) need = h + 4 + b.mid(c + 15, b.indexOf("\r\n", c) - c - 15).trimmed().toLongLong();
        }
        if (need >= 0 && b.size() >= need) break;
        if (s.state() != QAbstractSocket::ConnectedState) {
            b += s.readAll();
            break;
        }
    }
    const qsizetype h = b.indexOf("\r\n\r\n");
    return h < 0 ? QByteArray() : b.mid(h + 4);
}

std::shared_ptr<Browser> Browser::open(Run &run, const QString &kind, const QString &profile, bool hidden, const QString &dataDir) {
    const QString exe = find(kind);
    if (exe.isEmpty()) throw Error{kind == QLatin1String("chrome") ? QStringLiteral("Chrome isn't installed") : QStringLiteral("no browser was found: Edge or Chrome is needed")};
    auto b = std::make_shared<Browser>();
    b->m_tick = [&run] { run.check(); };
    const QString dir = QDir::toNativeSeparators(dataDir + QStringLiteral("/browser/") + ExprLib::safeName(profile.isEmpty() ? QStringLiteral("default") : profile) + (hidden ? QStringLiteral("-hidden") : QString()));
    QDir().mkpath(dir);
    const QString portFile = dir + QStringLiteral("\\DevToolsActivePort");
    const auto port = [&] {
        QFile f(portFile);
        return f.open(QIODevice::ReadOnly) ? quint16(f.readLine().trimmed().toUInt()) : quint16(0);
    };
    b->m_dir = dir;
    int others = 0;
    {
        QMutexLocker l(&useLock);
        others = uses()[dir].flows++;
    }
    // one that an earlier run left open, or that another flow works with at the moment
    if ((b->m_port = port()) && b->http(QStringLiteral("GET"), QStringLiteral("/json/version")).contains("webSocketDebuggerUrl") && (others || !b->tabs().isEmpty())) {
        QMutexLocker l(&useLock);
        if (!others) uses()[dir].stays = true;
    } else {
        QFile::remove(portFile);
        QStringList args{QStringLiteral("--remote-debugging-port=0"), QStringLiteral("--user-data-dir=") + dir, QStringLiteral("--no-first-run"), QStringLiteral("--no-default-browser-check"), QStringLiteral("--disable-features=Translate,msEdgeSidebarV2,EdgeCollections"), QStringLiteral("--disable-sync")};
        if (hidden) args << QStringLiteral("--headless=new") << QStringLiteral("--window-size=1400,1000");
        else args << QStringLiteral("--start-maximized");
        args << QStringLiteral("about:blank");
        if (!QProcess::startDetached(exe, args, QString(), &b->m_pid)) throw Error{QStringLiteral("%1 can't be started").arg(QFileInfo(exe).fileName())};
        QElapsedTimer t;
        t.start();
        for (;;) {
            run.check();
            run.sleep(80, false);
            if ((b->m_port = port()) && b->http(QStringLiteral("GET"), QStringLiteral("/json/version")).contains("webSocketDebuggerUrl")) break;
            if (t.elapsed() > 25000) throw Error{QStringLiteral("the browser didn't start")};
        }
    }
    b->version = QJsonDocument::fromJson(b->http(QStringLiteral("GET"), QStringLiteral("/json/version"))).object()["Browser"].toString();
    const QJsonArray ts = b->tabs();
    if (ts.isEmpty() || others) b->newTab(QStringLiteral("about:blank"));
    else b->use(ts[0].toObject()["id"].toString());
    return b;
}

QJsonArray Browser::tabs() {
    QJsonArray out;
    for (const auto &x : QJsonDocument::fromJson(http(QStringLiteral("GET"), QStringLiteral("/json/list"))).array())
        if (x.toObject()["type"].toString() == QLatin1String("page") && !x.toObject()["url"].toString().startsWith(QLatin1String("devtools:"))) out.append(x);
    return out;
}

void Browser::use(const QString &id) {
    for (const auto &x : tabs()) {
        const QJsonObject o = x.toObject();
        if (o["id"].toString() != id) continue;
        m_page = std::make_unique<Page>(o["webSocketDebuggerUrl"].toString(), m_tick);
        m_page->id = id;
        try {
            m_page->call(QStringLiteral("Page.bringToFront"));
        } catch (const Error &) {
        }
        return;
    }
    throw Error{QStringLiteral("that tab isn't open any more")};
}

void Browser::newTab(const QString &url) {
    const QByteArray b = http(QStringLiteral("PUT"), QStringLiteral("/json/new?") + QString::fromLatin1(QUrl::toPercentEncoding(url, ":/?&=#%")));
    const QString id = QJsonDocument::fromJson(b).object()["id"].toString();
    if (id.isEmpty()) throw Error{QStringLiteral("the browser opens no tab")};
    use(id);
}

void Browser::closeTab() {
    if (!m_page) return;
    const QString id = m_page->id;
    m_page.reset();
    http(QStringLiteral("GET"), QStringLiteral("/json/close/") + id);
    const QJsonArray l = tabs();
    for (const auto &x : l)
        if (x.toObject()["id"].toString() != id) return use(x.toObject()["id"].toString());
}

Page &Browser::page() {
    if (!m_page || m_closed) throw Error{QStringLiteral("no page is open")};
    return *m_page;
}

void Browser::close() {
    if (m_closed) return;
    m_closed = true;
    {
        QMutexLocker l(&useLock);
        Use &u = uses()[m_dir];
        u.stays |= leave;
        if (--u.flows > 0) {  // another flow works with it: only this one's tab goes
            l.unlock();
            m_tick = nullptr;
            if (m_page) http(QStringLiteral("GET"), QStringLiteral("/json/close/") + m_page->id);
            m_page.reset();
            return;
        }
        const bool stays = u.stays && !force;
        uses().remove(m_dir);
        if (stays) {
            m_page.reset();
            return;
        }
    }
    try {
        m_tick = nullptr;
        if (m_page) {
            auto p = std::make_unique<Page>(QJsonDocument::fromJson(http(QStringLiteral("GET"), QStringLiteral("/json/version"))).object()["webSocketDebuggerUrl"].toString(), nullptr, false);
            p->call(QStringLiteral("Browser.close"), {}, 5000);
        }
    } catch (const Error &) {
    }
    m_page.reset();
    QElapsedTimer t;  // gone for good, so that the profile can be used again at once
    t.start();
    while (t.elapsed() < 6000) {
        QTcpSocket s;
        s.connectToHost(QStringLiteral("127.0.0.1"), m_port);
        if (!s.waitForConnected(300)) break;
        s.abort();
        QThread::msleep(60);
    }
    QFile::remove(m_dir + QStringLiteral("\\DevToolsActivePort"));
}

Browser::~Browser() {
    m_tick = nullptr;
    close();
}
}  // namespace Cdp
