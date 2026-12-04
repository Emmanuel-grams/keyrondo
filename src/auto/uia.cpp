#include "auto/uia.h"

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QThread>
#include <functional>
#include <vector>

#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <uiautomation.h>

namespace Uia {
namespace {
struct Com {
    HRESULT hr;
    Com() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
template <class T>
struct Ptr {
    T *p = nullptr;
    Ptr() = default;
    Ptr(const Ptr &) = delete;
    Ptr(Ptr &&o) noexcept : p(o.p) { o.p = nullptr; }
    Ptr &operator=(Ptr &&o) noexcept {
        std::swap(p, o.p);
        return *this;
    }
    ~Ptr() {
        if (p) p->Release();
    }
    T **operator&() { return &p; }
    T *operator->() const { return p; }
    explicit operator bool() const { return p; }
};
using El = Ptr<IUIAutomationElement>;

const struct {
    const char *name;
    CONTROLTYPEID id;
} TYPES[] = {{"Button", UIA_ButtonControlTypeId}, {"CheckBox", UIA_CheckBoxControlTypeId}, {"ComboBox", UIA_ComboBoxControlTypeId}, {"Edit", UIA_EditControlTypeId}, {"Link", UIA_HyperlinkControlTypeId}, {"Image", UIA_ImageControlTypeId}, {"List", UIA_ListControlTypeId}, {"ListItem", UIA_ListItemControlTypeId},
             {"Menu", UIA_MenuControlTypeId}, {"MenuItem", UIA_MenuItemControlTypeId}, {"RadioButton", UIA_RadioButtonControlTypeId}, {"Slider", UIA_SliderControlTypeId}, {"Tab", UIA_TabItemControlTypeId}, {"Text", UIA_TextControlTypeId}, {"Tree", UIA_TreeControlTypeId}, {"TreeItem", UIA_TreeItemControlTypeId},
             {"Document", UIA_DocumentControlTypeId}, {"Pane", UIA_PaneControlTypeId}, {"Group", UIA_GroupControlTypeId}, {"Window", UIA_WindowControlTypeId}, {"Table", UIA_TableControlTypeId}, {"DataGrid", UIA_DataGridControlTypeId}, {"DataItem", UIA_DataItemControlTypeId}, {"HeaderItem", UIA_HeaderItemControlTypeId}, {"ToolBar", UIA_ToolBarControlTypeId}, {"StatusBar", UIA_StatusBarControlTypeId}, {"Spinner", UIA_SpinnerControlTypeId}, {"SplitButton", UIA_SplitButtonControlTypeId}, {"Custom", UIA_CustomControlTypeId}};

QString typeName(CONTROLTYPEID id) {
    for (const auto &t : TYPES)
        if (t.id == id) return QString::fromLatin1(t.name);
    return QStringLiteral("Custom");
}

QString take(BSTR b) {
    const QString s = b ? QString::fromWCharArray(b, int(SysStringLen(b))) : QString();
    if (b) SysFreeString(b);
    return s;
}

struct Ui {
    Com com;
    Ptr<IUIAutomation> a;
    Ui() {
        if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_IUIAutomation, reinterpret_cast<void **>(&a))) || !a) throw Error{QStringLiteral("Windows' UI Automation isn't there")};
    }
};

QString nameOf(IUIAutomationElement *e) {
    BSTR b = nullptr;
    e->get_CurrentName(&b);
    return take(b);
}
QString idOf(IUIAutomationElement *e) {
    BSTR b = nullptr;
    e->get_CurrentAutomationId(&b);
    return take(b);
}

template <class T>
Ptr<T> pattern(IUIAutomationElement *e, PATTERNID id, REFIID iid) {
    Ptr<T> p;
    Ptr<IUnknown> u;
    if (SUCCEEDED(e->GetCurrentPattern(id, &u)) && u) u->QueryInterface(iid, reinterpret_cast<void **>(&p));
    return p;
}

Info infoOf(IUIAutomationElement *e, bool values = true) {
    Info i;
    i.name = nameOf(e);
    i.id = idOf(e);
    BSTR b = nullptr;
    e->get_CurrentClassName(&b);
    i.cls = take(b);
    CONTROLTYPEID t = 0;
    e->get_CurrentControlType(&t);
    i.type = typeName(t);
    BOOL x = TRUE;
    e->get_CurrentIsEnabled(&x);
    i.enabled = x;
    x = FALSE;
    e->get_CurrentIsOffscreen(&x);
    i.off = x;
    RECT r{};
    e->get_CurrentBoundingRectangle(&r);
    i.rect = QRect(QPoint(r.left, r.top), QSize(r.right - r.left, r.bottom - r.top));
    if (!values) return i;
    if (auto v = pattern<IUIAutomationValuePattern>(e, UIA_ValuePatternId, IID_IUIAutomationValuePattern)) {
        b = nullptr;
        v->get_CurrentValue(&b);
        i.value = take(b);
    } else if (auto d = pattern<IUIAutomationTextPattern>(e, UIA_TextPatternId, IID_IUIAutomationTextPattern)) {
        Ptr<IUIAutomationTextRange> rg;
        b = nullptr;
        if (SUCCEEDED(d->get_DocumentRange(&rg)) && rg && SUCCEEDED(rg->GetText(1000000, &b))) i.value = take(b);
    }
    if (auto t2 = pattern<IUIAutomationTogglePattern>(e, UIA_TogglePatternId, IID_IUIAutomationTogglePattern)) {
        ToggleState s = ToggleState_Off;
        t2->get_CurrentToggleState(&s);
        i.checked = s == ToggleState_On;
    }
    if (auto s = pattern<IUIAutomationSelectionItemPattern>(e, UIA_SelectionItemPatternId, IID_IUIAutomationSelectionItemPattern)) {
        BOOL on = FALSE;
        s->get_CurrentIsSelected(&on);
        i.selected = on;
    }
    return i;
}

El find(Ui &u, const Find &f) {
    El top;
    if (!IsWindow(reinterpret_cast<HWND>(f.window)) || FAILED(u.a->ElementFromHandle(reinterpret_cast<HWND>(f.window), &top)) || !top) throw Error{QStringLiteral("the window doesn't answer")};
    El root;
    root = std::move(top);
    const auto search = [&](IUIAutomationElement *from, const QString &name, const QString &type, const QString &id, int n) {
        Ptr<IUIAutomationCondition> cond;
        CONTROLTYPEID ct = 0;
        for (const auto &t : TYPES)
            if (type.compare(QLatin1String(t.name), Qt::CaseInsensitive) == 0) ct = t.id;
        // the id says the most, so Windows looks for that
        VARIANT v;
        VariantInit(&v);
        if (!id.isEmpty()) {
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocString(reinterpret_cast<const wchar_t *>(id.utf16()));
            u.a->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, &cond);
            VariantClear(&v);
        } else if (ct) {
            v.vt = VT_I4;
            v.lVal = ct;
            u.a->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond);
        } else u.a->CreateTrueCondition(&cond);
        El out, part;
        if (!cond) return out;
        Ptr<IUIAutomationElementArray> all;
        if (FAILED(from->FindAll(TreeScope_Descendants, cond.p, &all)) || !all) return out;
        int count = 0, exact = 0, some = 0;
        all->get_Length(&count);
        for (int i = 0; i < count; ++i) {
            El e;
            if (FAILED(all->GetElement(i, &e)) || !e) continue;
            if (ct && !id.isEmpty()) {
                CONTROLTYPEID t = 0;
                e->get_CurrentControlType(&t);
                if (t != ct) continue;
            }
            const QString en = name.isEmpty() ? QString() : nameOf(e.p);
            if (name.isEmpty() || en.compare(name, Qt::CaseInsensitive) == 0) {
                if (++exact == n) {
                    out = std::move(e);
                    return out;
                }
            } else if (en.contains(name, Qt::CaseInsensitive) && ++some == n) part = std::move(e);
        }
        return part;
    };
    if (!f.in.isEmpty()) {
        El in = search(root.p, f.in, {}, {}, 1);
        if (!in) throw Error{QStringLiteral("there's no “%1” in the window").arg(f.in)};
        root = std::move(in);
    }
    return search(root.p, f.name, f.type, f.id, qMax(1, f.n));
}

El need(Ui &u, const Find &f) {
    El e = find(u, f);
    if (!e) throw Error{QStringLiteral("there's no %1 in the window").arg(f.text())};
    return e;
}

std::vector<El> children(Ui &u, IUIAutomationElement *e, CONTROLTYPEID type = 0, TreeScope scope = TreeScope_Children) {
    std::vector<El> out;
    Ptr<IUIAutomationCondition> cond;
    if (type) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = type;
        u.a->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond);
    } else u.a->get_ControlViewCondition(&cond);
    Ptr<IUIAutomationElementArray> all;
    if (!cond || FAILED(e->FindAll(scope, cond.p, &all)) || !all) return out;
    int n = 0;
    all->get_Length(&n);
    for (int i = 0; i < n; ++i) {
        El c;
        if (SUCCEEDED(all->GetElement(i, &c)) && c) out.push_back(std::move(c));
    }
    return out;
}

bool invoke(IUIAutomationElement *e) {
    if (auto p = pattern<IUIAutomationInvokePattern>(e, UIA_InvokePatternId, IID_IUIAutomationInvokePattern); p && SUCCEEDED(p->Invoke())) return true;
    if (auto p = pattern<IUIAutomationTogglePattern>(e, UIA_TogglePatternId, IID_IUIAutomationTogglePattern); p && SUCCEEDED(p->Toggle())) return true;
    if (auto p = pattern<IUIAutomationSelectionItemPattern>(e, UIA_SelectionItemPatternId, IID_IUIAutomationSelectionItemPattern); p && SUCCEEDED(p->Select())) return true;
    if (auto p = pattern<IUIAutomationExpandCollapsePattern>(e, UIA_ExpandCollapsePatternId, IID_IUIAutomationExpandCollapsePattern)) {
        ExpandCollapseState s = ExpandCollapseState_LeafNode;
        p->get_CurrentExpandCollapseState(&s);
        if (SUCCEEDED(s == ExpandCollapseState_Expanded ? p->Collapse() : p->Expand())) return true;
    }
    if (auto p = pattern<IUIAutomationLegacyIAccessiblePattern>(e, UIA_LegacyIAccessiblePatternId, IID_IUIAutomationLegacyIAccessiblePattern)) {
        BSTR b = nullptr;
        p->get_CurrentDefaultAction(&b);
        if (!take(b).isEmpty() && SUCCEEDED(p->DoDefaultAction())) return true;
    }
    return false;
}

void expandEl(IUIAutomationElement *e, bool open) {
    if (auto p = pattern<IUIAutomationExpandCollapsePattern>(e, UIA_ExpandCollapsePatternId, IID_IUIAutomationExpandCollapsePattern)) {
        if (open) p->Expand();
        else p->Collapse();
    }
}
}  // namespace

QString Find::text() const {
    QStringList l;
    if (!type.isEmpty()) l << type;
    if (!name.isEmpty()) l << QStringLiteral("“%1”").arg(name);
    if (!id.isEmpty()) l << QStringLiteral("(%1)").arg(id);
    return l.isEmpty() ? QStringLiteral("such element") : l.join(QLatin1Char(' '));
}

bool exists(const Find &f, Info *out) {
    Ui u;
    El e;
    try {
        e = find(u, f);
    } catch (const Error &) {
        return false;
    }
    if (!e) return false;
    if (out) *out = infoOf(e.p);
    return true;
}

Info info(const Find &f) {
    Ui u;
    return infoOf(need(u, f).p);
}

QString press(const Find &f, QPoint *at) {
    Ui u;
    const El e = need(u, f);
    const Info i = infoOf(e.p, false);
    if (!i.enabled) throw Error{QStringLiteral("%1 is greyed out").arg(f.text())};
    if (at) *at = i.rect.center();
    return invoke(e.p) ? QString() : QStringLiteral("mouse");
}

void setText(const Find &f, const QString &s) {
    Ui u;
    const El e = need(u, f);
    if (auto v = pattern<IUIAutomationValuePattern>(e.p, UIA_ValuePatternId, IID_IUIAutomationValuePattern)) {
        BSTR b = SysAllocStringLen(reinterpret_cast<const wchar_t *>(s.utf16()), UINT(s.size()));
        const HRESULT hr = v->SetValue(b);
        SysFreeString(b);
        if (SUCCEEDED(hr)) return;
    }
    // boxes of the old kind take it as a message
    UIA_HWND h = nullptr;
    if (SUCCEEDED(e->get_CurrentNativeWindowHandle(&h)) && h && SendMessageW(static_cast<HWND>(h), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(s.utf16()))) return;
    throw Error{QStringLiteral("%1 can't be filled in").arg(f.text())};
}

void check(const Find &f, bool on) {
    Ui u;
    const El e = need(u, f);
    if (auto t = pattern<IUIAutomationTogglePattern>(e.p, UIA_TogglePatternId, IID_IUIAutomationTogglePattern)) {
        for (int k = 0; k < 3; ++k) {  // some have a third state
            ToggleState s = ToggleState_Off;
            t->get_CurrentToggleState(&s);
            if ((s == ToggleState_On) == on) return;
            if (FAILED(t->Toggle())) break;
        }
    }
    if (auto s = pattern<IUIAutomationSelectionItemPattern>(e.p, UIA_SelectionItemPatternId, IID_IUIAutomationSelectionItemPattern); s && on && SUCCEEDED(s->Select())) return;
    throw Error{QStringLiteral("%1 can't be ticked").arg(f.text())};
}

void choose(const Find &f, const QString &item) {
    Ui u;
    const El e = need(u, f);
    CONTROLTYPEID t = 0;
    e->get_CurrentControlType(&t);
    const bool combo = t == UIA_ComboBoxControlTypeId;
    const auto pick = [&](const std::vector<El> &l) {
        for (const bool exact : {true, false})
            for (const El &c : l) {
                const QString n = nameOf(c.p);
                if (exact ? n.compare(item, Qt::CaseInsensitive) != 0 : !n.contains(item, Qt::CaseInsensitive)) continue;
                if (auto s = pattern<IUIAutomationSelectionItemPattern>(c.p, UIA_SelectionItemPatternId, IID_IUIAutomationSelectionItemPattern); s && SUCCEEDED(s->Select())) return true;
                if (invoke(c.p)) return true;
            }
        return false;
    };
    if (combo) expandEl(e.p, true);
    bool ok = false;
    for (int tries = 0; tries < 10 && !ok; ++tries) {
        for (const CONTROLTYPEID ct : {UIA_ListItemControlTypeId, UIA_TabItemControlTypeId, UIA_TreeItemControlTypeId, UIA_MenuItemControlTypeId, UIA_RadioButtonControlTypeId, UIA_DataItemControlTypeId})
            if (!ok) ok = pick(children(u, e.p, ct, TreeScope_Descendants));
        if (!ok) QThread::msleep(80);
    }
    if (combo) expandEl(e.p, false);
    if (!ok && combo)  // one that can be typed into
        if (auto v = pattern<IUIAutomationValuePattern>(e.p, UIA_ValuePatternId, IID_IUIAutomationValuePattern)) {
            BSTR b = SysAllocStringLen(reinterpret_cast<const wchar_t *>(item.utf16()), UINT(item.size()));
            ok = SUCCEEDED(v->SetValue(b));
            SysFreeString(b);
        }
    if (!ok) throw Error{QStringLiteral("“%1” isn't in %2").arg(item, f.text())};
}

void expand(const Find &f, bool open) {
    Ui u;
    expandEl(need(u, f).p, open);
}

void focus(const Find &f) {
    Ui u;
    if (FAILED(need(u, f)->SetFocus())) throw Error{QStringLiteral("%1 doesn't take the focus").arg(f.text())};
}

void scrollTo(const Find &f) {
    Ui u;
    const El e = need(u, f);
    if (auto s = pattern<IUIAutomationScrollItemPattern>(e.p, UIA_ScrollItemPatternId, IID_IUIAutomationScrollItemPattern)) s->ScrollIntoView();
}

void menu(quintptr window, const QStringList &path) {
    Ui u;
    for (int k = 0; k < path.size(); ++k) {
        bool ok = false;
        QElapsedTimer t;
        t.start();
        while (!ok && t.elapsed() < 4000) {
            // the menu that opened may be a window of its own
            QVector<quintptr> where{window};
            if (k) {
                DWORD pid = 0;
                GetWindowThreadProcessId(reinterpret_cast<HWND>(window), &pid);
                struct Ctx {
                    DWORD pid;
                    QVector<quintptr> *l;
                } ctx{pid, &where};
                EnumWindows([](HWND h, LPARAM lp) -> BOOL {
                    auto *c = reinterpret_cast<Ctx *>(lp);
                    DWORD p = 0;
                    GetWindowThreadProcessId(h, &p);
                    if (p == c->pid && IsWindowVisible(h) && !c->l->contains(reinterpret_cast<quintptr>(h))) c->l->prepend(reinterpret_cast<quintptr>(h));
                    return TRUE;
                }, reinterpret_cast<LPARAM>(&ctx));
            }
            for (const quintptr w : std::as_const(where)) {
                El e;
                try {
                    e = find(u, {w, path[k].trimmed(), QStringLiteral("MenuItem"), {}, {}, 1});
                } catch (const Error &) {
                }
                if (!e) continue;
                const bool last = k + 1 == path.size();
                if (!last) {
                    if (auto p = pattern<IUIAutomationExpandCollapsePattern>(e.p, UIA_ExpandCollapsePatternId, IID_IUIAutomationExpandCollapsePattern); p && SUCCEEDED(p->Expand())) ok = true;
                }
                if (!ok) ok = invoke(e.p);
                break;
            }
            if (!ok) QThread::msleep(80);
        }
        if (!ok) throw Error{QStringLiteral("there's no menu item “%1”").arg(path[k].trimmed())};
        QThread::msleep(60);
    }
}

QStringList items(const Find &f) {
    Ui u;
    const El e = need(u, f);
    CONTROLTYPEID t = 0;
    e->get_CurrentControlType(&t);
    QStringList l;
    const bool combo = t == UIA_ComboBoxControlTypeId;
    // boxes of the old kind say it themselves, without being opened
    UIA_HWND hw = nullptr;
    if (SUCCEEDED(e->get_CurrentNativeWindowHandle(&hw)) && hw) {
        const HWND h = static_cast<HWND>(hw);
        wchar_t cls[128] = {};
        GetClassNameW(h, cls, 127);
        const QString c = QString::fromWCharArray(cls).toLower();
        const bool box = c.contains(QLatin1String("combobox")) && !c.contains(QLatin1String("ex32"));
        if (box || c.contains(QLatin1String("listbox"))) {
            DWORD_PTR n = 0;
            if (SendMessageTimeoutW(h, box ? 0x146 : 0x18B, 0, 0, SMTO_ABORTIFHUNG, 1000, &n) && int(n) > 0 && n < 100000)
                for (DWORD_PTR i = 0; i < n; ++i) {
                    DWORD_PTR len = 0;
                    if (!SendMessageTimeoutW(h, box ? 0x149 : 0x18A, i, 0, SMTO_ABORTIFHUNG, 1000, &len) || int(len) < 0 || len > 65536) continue;
                    QString s(qsizetype(len) + 1, QChar(0));
                    DWORD_PTR got = 0;
                    if (SendMessageTimeoutW(h, box ? 0x148 : 0x189, i, reinterpret_cast<LPARAM>(s.data()), SMTO_ABORTIFHUNG, 1000, &got) && int(got) >= 0) l << s.left(qsizetype(got));
                }
            if (!l.isEmpty()) return l;
        }
    }
    if (combo) expandEl(e.p, true);
    for (int tries = 0; tries < (combo ? 10 : 1) && l.isEmpty(); ++tries) {
        if (tries) QThread::msleep(80);
        for (const CONTROLTYPEID ct : {UIA_ListItemControlTypeId, UIA_TabItemControlTypeId, UIA_TreeItemControlTypeId, UIA_MenuItemControlTypeId, UIA_DataItemControlTypeId, UIA_ButtonControlTypeId}) {
            if (combo && ct != UIA_ListItemControlTypeId) break;
            for (const El &c : children(u, e.p, ct, TreeScope_Descendants)) l << nameOf(c.p);
            if (!l.isEmpty()) break;
        }
    }
    if (t == UIA_ComboBoxControlTypeId) expandEl(e.p, false);
    return l;
}

Table table(const Find &f, bool header) {
    Ui u;
    const El e = need(u, f);
    Table t;
    if (auto g = pattern<IUIAutomationGridPattern>(e.p, UIA_GridPatternId, IID_IUIAutomationGridPattern)) {
        int nr = 0, nc = 0;
        g->get_CurrentRowCount(&nr);
        g->get_CurrentColumnCount(&nc);
        if (auto tp = pattern<IUIAutomationTablePattern>(e.p, UIA_TablePatternId, IID_IUIAutomationTablePattern)) {
            Ptr<IUIAutomationElementArray> hs;
            int n = 0;
            if (SUCCEEDED(tp->GetCurrentColumnHeaders(&hs)) && hs) hs->get_Length(&n);
            for (int i = 0; i < n && i < nc; ++i) {
                El h;
                if (SUCCEEDED(hs->GetElement(i, &h)) && h) t.cols << nameOf(h.p);
            }
        }
        const bool named = t.cols.size() == nc && nc > 0;
        if (!named) t.cols.clear();
        QVariantList rows;
        for (int r = 0; r < qMin(nr, 20000); ++r) {
            QVariantList x;
            for (int c = 0; c < nc; ++c) {
                El cell;
                QString s;
                if (SUCCEEDED(g->GetItem(r, c, &cell)) && cell) {
                    const Info i = infoOf(cell.p);
                    s = i.value.isEmpty() ? i.name : i.value;
                }
                x.append(s);
            }
            rows.append(QVariant(x));
        }
        if (!named) return Table::from(QVariant(rows), header);
        for (const QVariant &r : std::as_const(rows)) t.rows.append(r.toList());
        return t;
    }
    // rows with parts
    for (const CONTROLTYPEID ct : {UIA_HeaderItemControlTypeId})
        for (const El &h : children(u, e.p, ct, TreeScope_Descendants)) t.cols << nameOf(h.p);
    QVector<QVariantList> rows;
    for (const CONTROLTYPEID ct : {UIA_DataItemControlTypeId, UIA_ListItemControlTypeId, UIA_TreeItemControlTypeId}) {
        for (const El &row : children(u, e.p, ct, TreeScope_Descendants)) {
            QVariantList x;
            for (const El &c : children(u, row.p)) {
                const Info i = infoOf(c.p);
                const QString s = i.value.isEmpty() ? i.name : i.value;
                if (!s.isEmpty() || i.type == QLatin1String("Edit")) x.append(s);
            }
            if (x.isEmpty()) x.append(nameOf(row.p));
            rows.append(x);
        }
        if (!rows.isEmpty()) break;
    }
    if (rows.isEmpty()) throw Error{QStringLiteral("%1 has no rows that can be read").arg(f.text())};
    int most = int(t.cols.size());
    for (const auto &x : std::as_const(rows)) most = qMax(most, int(x.size()));
    while (t.cols.size() < most) t.cols << QStringLiteral("Column %1").arg(t.cols.size() + 1);
    t.rows = rows;
    t.fit();
    return t;
}

QVector<Node> tree(quintptr window, int most) {
    Ui u;
    QVector<Node> out;
    El top;
    if (FAILED(u.a->ElementFromHandle(reinterpret_cast<HWND>(window), &top)) || !top) return out;
    Ptr<IUIAutomationTreeWalker> w;
    u.a->get_ControlViewWalker(&w);
    if (!w) return out;
    QElapsedTimer t;
    t.start();
    const std::function<void(IUIAutomationElement *, int)> walk = [&](IUIAutomationElement *e, int depth) {
        if (out.size() >= most || t.elapsed() > 8000 || depth > 60) return;
        out.append({infoOf(e, false), depth});
        El c;
        w->GetFirstChildElement(e, &c);
        while (c && out.size() < most) {
            walk(c.p, depth + 1);
            El n;
            w->GetNextSiblingElement(c.p, &n);
            c = std::move(n);
        }
    };
    walk(top.p, 0);
    return out;
}

bool at(QPoint p, Info *out, quintptr *window) {
    try {
        Ui u;
        El e;
        if (FAILED(u.a->ElementFromPoint(POINT{p.x(), p.y()}, &e)) || !e) return false;
        *out = infoOf(e.p);
        if (window) *window = Win::at(p);
        return true;
    } catch (const Error &) {
        return false;
    }
}

Named nameFor(const Info &i, quintptr window) {
    Named p;
    p.win = Win::specFor(Win::info(Win::Hwnd(window)));
    p.type = i.type == QLatin1String("Custom") ? QString() : i.type;
    // IDs made of numbers or made up when the program starts aren't the same next time
    static const QRegularExpression numbers(QStringLiteral("^\\d+$|^[0-9a-f-]{20,}$|:\\d+|_\\d{4,}"), QRegularExpression::CaseInsensitiveOption);
    const bool stable = !i.id.isEmpty() && !numbers.match(i.id).hasMatch();
    const bool box = i.type == QLatin1String("Edit") || i.type == QLatin1String("Document") || i.type == QLatin1String("ComboBox");
    if (stable && (box || i.name.trimmed().isEmpty() || i.name.size() > 60)) p.id = i.id;
    else if (!i.name.trimmed().isEmpty()) p.name = i.name.left(120);
    else p.id = i.id;
    return p;
}

const QStringList &types() {
    static const QStringList l = [] {
        QStringList x;
        for (const auto &t : TYPES) x << QString::fromLatin1(t.name);
        return x;
    }();
    return l;
}
}  // namespace Uia
