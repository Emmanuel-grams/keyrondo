#include "auto/com.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>
#include <cmath>

#include "auto/table.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <oaidl.h>
#include <objbase.h>
#include <oleauto.h>

namespace Com {
Val::Val(const Obj &o) : obj(o.ptr()) {}

Obj::Obj(const Obj &o) : m_p(o.m_p) {
    if (m_p) m_p->AddRef();
}
Obj::~Obj() {
    if (m_p) m_p->Release();
}

// ------------------------------------------------------------------------------------------------ values
static BSTR bstr(const QString &s) { return SysAllocStringLen(reinterpret_cast<const wchar_t *>(s.utf16()), UINT(s.size())); }
static QString str(BSTR b) { return b ? QString::fromWCharArray(b, int(SysStringLen(b))) : QString(); }

static double toDate(const QDateTime &d) { return double(QDate(1899, 12, 30).daysTo(d.date())) + d.time().msecsSinceStartOfDay() / 86400000.0; }
static QDateTime fromDate(double x) {
    const double day = std::floor(x);
    const qint64 ms = qRound64((x - day) * 86400000.0);
    return QDateTime(QDate(1899, 12, 30).addDays(qint64(day)), QTime(0, 0)).addMSecs(ms);
}

static void toVariant(const QVariant &v, VARIANT *out);

static void toArray(const QVariantList &rows, VARIANT *out) {
    long nr = long(rows.size()), nc = 0;
    const bool two = nr && rows[0].typeId() == QMetaType::QVariantList;
    if (!two) {  // one dimension
        SAFEARRAY *sa = SafeArrayCreateVector(VT_VARIANT, 0, ULONG(nr));
        for (long i = 0; i < nr; ++i) {
            VARIANT x;
            VariantInit(&x);
            toVariant(rows[i], &x);
            SafeArrayPutElement(sa, &i, &x);
            VariantClear(&x);
        }
        out->vt = VT_ARRAY | VT_VARIANT;
        out->parray = sa;
        return;
    }
    for (const QVariant &r : rows) nc = qMax(nc, long(r.toList().size()));
    SAFEARRAYBOUND b[2] = {{ULONG(nr), 1}, {ULONG(qMax(1L, nc)), 1}};
    SAFEARRAY *sa = SafeArrayCreate(VT_VARIANT, 2, b);
    for (long r = 0; r < nr; ++r) {
        const QVariantList l = rows[r].toList();
        for (long c = 0; c < nc; ++c) {
            VARIANT x;
            VariantInit(&x);
            if (c < l.size()) toVariant(l[c], &x);
            long at[2] = {r + 1, c + 1};
            SafeArrayPutElement(sa, at, &x);
            VariantClear(&x);
        }
    }
    out->vt = VT_ARRAY | VT_VARIANT;
    out->parray = sa;
}

static void toVariant(const QVariant &v, VARIANT *out) {
    VariantInit(out);
    switch (v.typeId()) {
    case QMetaType::UnknownType: out->vt = VT_EMPTY; break;
    case QMetaType::Bool:
        out->vt = VT_BOOL;
        out->boolVal = v.toBool() ? VARIANT_TRUE : VARIANT_FALSE;
        break;
    case QMetaType::Int: case QMetaType::UInt:
        out->vt = VT_I4;
        out->lVal = v.toInt();
        break;
    case QMetaType::Double: case QMetaType::Float: case QMetaType::LongLong: case QMetaType::ULongLong:
        out->vt = VT_R8;
        out->dblVal = v.toDouble();
        break;
    case QMetaType::QDateTime:
        out->vt = VT_DATE;
        out->date = toDate(v.toDateTime());
        break;
    case QMetaType::QDate:
        out->vt = VT_DATE;
        out->date = toDate(v.toDate().startOfDay());
        break;
    case QMetaType::QVariantList: toArray(v.toList(), out); break;
    default:
        if (v.typeId() == qMetaTypeId<Table>()) {
            QVariantList rows;
            const Table t = v.value<Table>();
            QVariantList head;
            for (const QString &c : t.cols) head << c;
            rows.append(QVariant(head));
            for (const auto &r : t.rows) rows.append(QVariant(r));
            toArray(rows, out);
            break;
        }
        out->vt = VT_BSTR;
        out->bstrVal = bstr(Expr::toStr(v));
    }
}

static QVariant fromVariant(const VARIANT &v, IDispatch **obj = nullptr);

static QVariant fromArray(SAFEARRAY *sa) {
    const UINT dims = SafeArrayGetDim(sa);
    VARTYPE vt = VT_VARIANT;
    SafeArrayGetVartype(sa, &vt);
    const auto element = [&](long *at) {
        if (vt == VT_VARIANT) {
            VARIANT x;
            VariantInit(&x);
            SafeArrayGetElement(sa, at, &x);
            const QVariant q = fromVariant(x);
            VariantClear(&x);
            return q;
        }
        VARIANT x;
        VariantInit(&x);
        x.vt = vt;
        SafeArrayGetElement(sa, at, vt == VT_BSTR ? reinterpret_cast<void *>(&x.bstrVal) : reinterpret_cast<void *>(&x.llVal));
        if (vt == VT_BSTR) x.vt = VT_BSTR;
        const QVariant q = fromVariant(x);
        VariantClear(&x);
        return q;
    };
    long lo = 0, hi = -1;
    SafeArrayGetLBound(sa, 1, &lo);
    SafeArrayGetUBound(sa, 1, &hi);
    QVariantList out;
    if (dims == 1) {
        for (long i = lo; i <= hi; ++i) out.append(element(&i));
        return out;
    }
    long lo2 = 0, hi2 = -1;
    SafeArrayGetLBound(sa, 2, &lo2);
    SafeArrayGetUBound(sa, 2, &hi2);
    for (long r = lo; r <= hi; ++r) {
        QVariantList row;
        for (long c = lo2; c <= hi2; ++c) {
            long at[2] = {r, c};
            row.append(element(at));
        }
        out.append(QVariant(row));
    }
    return out;
}

static QVariant fromVariant(const VARIANT &in, IDispatch **obj) {
    VARIANT v;
    VariantInit(&v);
    if (FAILED(VariantCopyInd(&v, const_cast<VARIANT *>(&in)))) return {};
    struct Clear {
        VARIANT &v;
        ~Clear() { VariantClear(&v); }
    } clear{v};
    if (v.vt & VT_ARRAY) return v.parray ? fromArray(v.parray) : QVariant(QVariantList());
    switch (v.vt) {
    case VT_EMPTY: case VT_NULL: return {};
    case VT_BSTR: return str(v.bstrVal);
    case VT_BOOL: return v.boolVal != VARIANT_FALSE;
    case VT_DATE: return fromDate(v.date);
    case VT_R8: return v.dblVal;
    case VT_R4: return double(v.fltVal);
    case VT_I2: return double(v.iVal);
    case VT_I4: case VT_INT: return double(v.lVal);
    case VT_UI1: return double(v.bVal);
    case VT_UI2: return double(v.uiVal);
    case VT_UI4: case VT_UINT: return double(v.ulVal);
    case VT_I8: return double(v.llVal);
    case VT_UI8: return double(v.ullVal);
    case VT_ERROR: {  // a cell with an error in it
        switch (v.scode & 0xffff) {
        case 2007: return QStringLiteral("#DIV/0!");
        case 2042: return QStringLiteral("#N/A");
        case 2029: return QStringLiteral("#NAME?");
        case 2023: return QStringLiteral("#REF!");
        case 2015: return QStringLiteral("#VALUE!");
        case 2036: return QStringLiteral("#NUM!");
        case 2000: return QStringLiteral("#NULL!");
        default: return {};
        }
    }
    case VT_DISPATCH:
        if (obj) {
            *obj = v.pdispVal;
            if (*obj) (*obj)->AddRef();
        }
        return {};
    case VT_UNKNOWN:
        if (obj && v.punkVal) v.punkVal->QueryInterface(IID_IDispatch, reinterpret_cast<void **>(obj));
        return {};
    default: {
        VARIANT x;
        VariantInit(&x);
        if (SUCCEEDED(VariantChangeType(&x, &v, 0, VT_R8))) return x.dblVal;
        if (SUCCEEDED(VariantChangeType(&x, &v, 0, VT_BSTR))) {
            const QString s = str(x.bstrVal);
            VariantClear(&x);
            return s;
        }
        return {};
    }
    }
}

// ------------------------------------------------------------------------------------------------- calling
static QString message(HRESULT hr) {
    wchar_t *b = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, DWORD(hr), 0, reinterpret_cast<wchar_t *>(&b), 0, nullptr);
    QString s = b ? QString::fromWCharArray(b).simplified() : QString();
    if (b) LocalFree(b);
    if (s.isEmpty()) s = QStringLiteral("error %1").arg(quint32(hr), 8, 16, QLatin1Char('0'));
    return s;
}

static VARIANT invoke(IDispatch *p, const char *name, WORD how, const Args &a, const Val *value) {
    if (!p) throw Error{QStringLiteral("there's nothing to ask for “%1”").arg(QLatin1String(name)), 0};
    const std::wstring w = QString::fromLatin1(name).toStdWString();
    LPOLESTR n = const_cast<LPOLESTR>(w.c_str());
    DISPID id = 0;
    QElapsedTimer t;
    t.start();
    HRESULT hr;
    // a program that's busy (a cell is being edited, a dialog is open) says so: it's asked again for a while
    const auto busy = [](HRESULT h) { return h == RPC_E_CALL_REJECTED || h == RPC_E_SERVERCALL_RETRYLATER || h == HRESULT(0x800AC472); };
    do {
        hr = p->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id);
        if (busy(hr)) QThread::msleep(100);
    } while (busy(hr) && t.elapsed() < 30000);
    if (FAILED(hr)) throw Error{QStringLiteral("“%1”: %2").arg(QLatin1String(name), message(hr)), hr};
    QVector<VARIANT> v(a.size() + (value ? 1 : 0));
    for (VARIANT &x : v) VariantInit(&x);
    const auto fill = [](const Val &x, VARIANT *out) {
        if (x.missing) {
            out->vt = VT_ERROR;
            out->scode = DISP_E_PARAMNOTFOUND;
        } else if (x.obj) {
            out->vt = VT_DISPATCH;
            out->pdispVal = x.obj;
            x.obj->AddRef();
        } else toVariant(x.v, out);
    };
    // the last argument comes first
    const int extra = value ? 1 : 0;
    if (value) fill(*value, &v[0]);
    for (int i = 0; i < a.size(); ++i) fill(a[i], &v[extra + int(a.size()) - 1 - i]);
    DISPPARAMS dp{v.data(), nullptr, UINT(v.size()), 0};
    DISPID put = DISPID_PROPERTYPUT;
    if (value) {
        dp.rgdispidNamedArgs = &put;
        dp.cNamedArgs = 1;
    }
    VARIANT res;
    VariantInit(&res);
    EXCEPINFO ex{};
    UINT bad = 0;
    do {
        VariantClear(&res);
        ex = EXCEPINFO{};
        hr = p->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, how, &dp, value ? nullptr : &res, &ex, &bad);
        if (hr == DISP_E_EXCEPTION && ex.pfnDeferredFillIn) ex.pfnDeferredFillIn(&ex);
        if (!busy(hr) && !(hr == DISP_E_EXCEPTION && busy(ex.scode))) break;
        QThread::msleep(100);
    } while (t.elapsed() < 30000);
    for (VARIANT &x : v) VariantClear(&x);
    if (FAILED(hr)) {
        QString s = hr == DISP_E_EXCEPTION ? str(ex.bstrDescription).simplified() : QString();
        const long code = hr == DISP_E_EXCEPTION && ex.scode ? ex.scode : hr;
        if (s.isEmpty()) s = hr == DISP_E_EXCEPTION && ex.scode ? message(ex.scode) : message(hr);
        SysFreeString(ex.bstrDescription);
        SysFreeString(ex.bstrSource);
        SysFreeString(ex.bstrHelpFile);
        VariantClear(&res);
        throw Error{s, code};
    }
    return res;
}

QVariant Obj::get(const char *name, const Args &a) const {
    VARIANT r = invoke(m_p, name, DISPATCH_PROPERTYGET | DISPATCH_METHOD, a, nullptr);
    const QVariant q = fromVariant(r);
    VariantClear(&r);
    return q;
}

Obj Obj::obj(const char *name, const Args &a) const {
    VARIANT r = invoke(m_p, name, DISPATCH_PROPERTYGET | DISPATCH_METHOD, a, nullptr);
    IDispatch *d = nullptr;
    fromVariant(r, &d);
    VariantClear(&r);
    return Obj(d);
}

void Obj::put(const char *name, const Val &v, const Args &index) const {
    VARIANT r = invoke(m_p, name, DISPATCH_PROPERTYPUT, index, &v);
    VariantClear(&r);
}

QVariant Obj::call(const char *name, const Args &a) const {
    VARIANT r = invoke(m_p, name, DISPATCH_METHOD, a, nullptr);
    const QVariant q = fromVariant(r);
    VariantClear(&r);
    return q;
}

bool Obj::has(const char *name) const {
    if (!m_p) return false;
    const std::wstring w = QString::fromLatin1(name).toStdWString();
    LPOLESTR n = const_cast<LPOLESTR>(w.c_str());
    DISPID id = 0;
    return SUCCEEDED(m_p->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id));
}

QVector<Obj> Obj::all() const {
    QVector<Obj> out;
    const int n = int(num("Count"));
    for (int i = 1; i <= n; ++i) out.append(obj("Item", {i}));
    return out;
}

Obj Obj::create(const char *progId) {
    CLSID id;
    if (FAILED(CLSIDFromProgID(QString::fromLatin1(progId).toStdWString().c_str(), &id))) throw Error{QStringLiteral("%1 isn't installed on this PC").arg(QString::fromLatin1(progId).section(QLatin1Char('.'), 0, 0)), 0};
    IDispatch *p = nullptr;
    const HRESULT hr = CoCreateInstance(id, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void **>(&p));
    if (FAILED(hr)) throw Error{QStringLiteral("%1 can't be started: %2").arg(QString::fromLatin1(progId).section(QLatin1Char('.'), 0, 0), message(hr)), hr};
    return Obj(p);
}

Obj Obj::running(const char *progId) {
    CLSID id;
    if (FAILED(CLSIDFromProgID(QString::fromLatin1(progId).toStdWString().c_str(), &id))) return {};
    IUnknown *u = nullptr;
    if (FAILED(GetActiveObject(id, nullptr, &u)) || !u) return {};
    IDispatch *p = nullptr;
    u->QueryInterface(IID_IDispatch, reinterpret_cast<void **>(&p));
    u->Release();
    return Obj(p);
}

bool installed(const char *progId) {
    CLSID id;
    return SUCCEEDED(CLSIDFromProgID(QString::fromLatin1(progId).toStdWString().c_str(), &id));
}

// ------------------------------------------------------------------------------------------------ the thread
namespace {
struct Apartment : Resource {
    HRESULT hr;
    Apartment() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~Apartment() override {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
}  // namespace

void ensure(Run &run) {
    if (!run.resource<Apartment>(QStringLiteral("com"))) run.keep(QStringLiteral("com"), std::make_shared<Apartment>());
}

void guard(const std::function<void()> &f) {
    try {
        f();
    } catch (const Error &e) {
        throw RunError{e.text};
    }
}
}  // namespace Com
