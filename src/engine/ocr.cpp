// Windows' built-in text recognition (Windows.Media.Ocr). MinGW has no headers for it, so the few interfaces
// it takes are declared here, in the order Windows defines them.
#include "engine/screen.h"

#include <windows.h>
#include <asyncinfo.h>
#include <hstring.h>
#include <inspectable.h>

namespace {
template <class T>
struct Ptr {
    T *p = nullptr;
    ~Ptr() {
        if (p) p->Release();
    }
    T *operator->() const { return p; }
    T **operator&() { return &p; }
    explicit operator bool() const { return p; }
};

}  // namespace

// Not in an anonymous namespace: there the compiler concludes that nothing implements them.
namespace OcrAbi {
struct IVectorViewX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 i, IInspectable **out) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32 *n) = 0;
};
struct RectF32 {
    FLOAT x, y, w, h;
};
struct IOcrWordX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_BoundingRect(RectF32 *r) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING *s) = 0;
};
struct IOcrLineX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Words(IVectorViewX **v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING *s) = 0;
};
struct IOcrResultX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Lines(IVectorViewX **v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TextAngle(IInspectable **a) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING *s) = 0;
};
struct IAsyncOcrX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown *h) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown **h) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(IOcrResultX **r) = 0;
};
struct IOcrEngineX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RecognizeAsync(IInspectable *bitmap, IAsyncOcrX **op) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RecognizerLanguage(IInspectable **l) = 0;
};
struct IOcrEngineStaticsX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MaxImageDimension(UINT32 *n) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AvailableRecognizerLanguages(IVectorViewX **v) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsLanguageSupported(IInspectable *l, boolean *ok) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromLanguage(IInspectable *l, IOcrEngineX **e) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromUserProfileLanguages(IOcrEngineX **e) = 0;
};
struct IBufferX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(UINT32 *n) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(UINT32 *n) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(UINT32 n) = 0;
};
struct IBufferFactoryX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(UINT32 capacity, IBufferX **b) = 0;
};
struct ISoftwareBitmapStaticsX : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Copy(IInspectable *src, IInspectable **out) = 0;
    virtual HRESULT STDMETHODCALLTYPE Convert(IInspectable *src, INT32 format, IInspectable **out) = 0;
    virtual HRESULT STDMETHODCALLTYPE ConvertWithAlpha(IInspectable *src, INT32 format, INT32 alpha, IInspectable **out) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCopyFromBuffer(IBufferX *src, INT32 format, INT32 w, INT32 h, IInspectable **out) = 0;
};

struct IBufferBytesX : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(BYTE **p) = 0;
};
}  // namespace OcrAbi
using namespace OcrAbi;

namespace {
const GUID IID_OcrEngineStatics = {0x5BFFA85A, 0x3384, 0x3540, {0x99, 0x40, 0x69, 0x91, 0x20, 0xD4, 0x28, 0xA8}};
const GUID IID_SoftwareBitmapStatics = {0xDF0385DB, 0x672F, 0x4A9D, {0x80, 0x6E, 0xC2, 0x44, 0x2F, 0x34, 0x3E, 0x86}};
const GUID IID_BufferFactory = {0x71AF914D, 0xC10F, 0x484B, {0xBC, 0x50, 0x14, 0xBC, 0x62, 0x3B, 0x3A, 0x27}};
const GUID IID_AsyncInfoX = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID IID_BufferBytes = {0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};

// MinGW's import library for these points nowhere, so they are looked up by name.
struct Rt {
    HRESULT(WINAPI *init)(int) = nullptr;
    void(WINAPI *uninit)() = nullptr;
    HRESULT(WINAPI *getFactory)(HSTRING, REFIID, void **) = nullptr;
    HRESULT(WINAPI *create)(const wchar_t *, UINT32, HSTRING *) = nullptr;
    HRESULT(WINAPI *free)(HSTRING) = nullptr;
    const wchar_t *(WINAPI *raw)(HSTRING, UINT32 *) = nullptr;
    bool ok = false;
    Rt() {
        const HMODULE m = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return;
        auto get = [&](auto &f, const char *n) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void *>(GetProcAddress(m, n)));
            return f != nullptr;
        };
        ok = get(init, "RoInitialize") && get(uninit, "RoUninitialize") && get(getFactory, "RoGetActivationFactory") &&
             get(create, "WindowsCreateString") && get(free, "WindowsDeleteString") && get(raw, "WindowsGetStringRawBuffer");
    }
};
const Rt &rt() {
    static const Rt r;
    return r;
}

HRESULT factory(const wchar_t *cls, const GUID &iid, void **out) {
    HSTRING s = nullptr;
    HRESULT hr = rt().create(cls, UINT32(wcslen(cls)), &s);
    if (SUCCEEDED(hr)) hr = rt().getFactory(s, iid, out);
    rt().free(s);
    return hr;
}

QString take(HSTRING s) {
    UINT32 n = 0;
    const wchar_t *p = rt().raw(s, &n);
    const QString q = QString::fromWCharArray(p, int(n));
    rt().free(s);
    return q;
}

QString hex(const char *what, HRESULT hr) { return QStringLiteral("%1 (0x%2)").arg(QString::fromLatin1(what)).arg(quint32(hr), 8, 16, QLatin1Char('0')); }
}  // namespace

namespace Screen {
Ocr ocr(const QImage &src) {
    Ocr out;
    if (!rt().ok) {
        out.error = QStringLiteral("text recognition isn't available");
        return out;
    }
    const HRESULT init = rt().init(1 /* multithreaded */);
    struct Uninit {
        bool on;
        ~Uninit() {
            if (on) rt().uninit();
        }
    } uninit{SUCCEEDED(init)};
    Ptr<IOcrEngineStaticsX> statics;
    HRESULT hr = factory(L"Windows.Media.Ocr.OcrEngine", IID_OcrEngineStatics, reinterpret_cast<void **>(&statics));
    if (FAILED(hr)) {
        out.error = hex("text recognition isn't available", hr);
        return out;
    }
    Ptr<IOcrEngineX> engine;
    hr = statics->TryCreateFromUserProfileLanguages(&engine);
    if (FAILED(hr) || !engine) {
        out.error = QStringLiteral("Windows has no text recognition for your languages (Settings > Time & language > Language)");
        return out;
    }
    // small text is read much better at twice the size
    UINT32 maxDim = 2600;
    statics->get_MaxImageDimension(&maxDim);
    double scale = src.height() < 1200 && src.width() < 1300 ? 2 : 1;
    const int big = qMax(src.width(), src.height());
    if (big * scale > maxDim) scale = double(maxDim) / big;
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    if (scale != 1) img = img.scaled(qMax(1, int(img.width() * scale)), qMax(1, int(img.height() * scale)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    if (img.isNull()) {
        out.error = QStringLiteral("the area is empty");
        return out;
    }
    Ptr<IBufferFactoryX> bf;
    Ptr<IBufferX> buf;
    Ptr<IBufferBytesX> bytes;
    BYTE *p = nullptr;
    const UINT32 size = UINT32(img.width()) * UINT32(img.height()) * 4;
    hr = factory(L"Windows.Storage.Streams.Buffer", IID_BufferFactory, reinterpret_cast<void **>(&bf));
    if (SUCCEEDED(hr)) hr = bf->Create(size, &buf);
    if (SUCCEEDED(hr)) hr = buf->put_Length(size);
    if (SUCCEEDED(hr)) hr = buf->QueryInterface(IID_BufferBytes, reinterpret_cast<void **>(&bytes));
    if (SUCCEEDED(hr)) hr = bytes->Buffer(&p);
    if (FAILED(hr)) {
        out.error = hex("no buffer", hr);
        return out;
    }
    for (int y = 0; y < img.height(); ++y) memcpy(p + qsizetype(y) * img.width() * 4, img.constScanLine(y), size_t(img.width()) * 4);
    Ptr<ISoftwareBitmapStaticsX> sb;
    Ptr<IInspectable> bitmap;
    hr = factory(L"Windows.Graphics.Imaging.SoftwareBitmap", IID_SoftwareBitmapStatics, reinterpret_cast<void **>(&sb));
    if (SUCCEEDED(hr)) hr = sb->CreateCopyFromBuffer(buf.p, 87 /* Bgra8 */, img.width(), img.height(), &bitmap);
    Ptr<IAsyncOcrX> op;
    if (SUCCEEDED(hr)) hr = engine->RecognizeAsync(bitmap.p, &op);
    Ptr<IAsyncInfo> ai;
    if (SUCCEEDED(hr)) hr = op->QueryInterface(IID_AsyncInfoX, reinterpret_cast<void **>(&ai));
    if (FAILED(hr)) {
        out.error = hex("text recognition failed", hr);
        return out;
    }
    AsyncStatus st = AsyncStatus::Started;
    for (int i = 0; i < 3000 && st == AsyncStatus::Started; ++i) {
        ai->get_Status(&st);
        if (st == AsyncStatus::Started) Sleep(3);
    }
    Ptr<IOcrResultX> res;
    if (st != AsyncStatus::Completed || FAILED(hr = op->GetResults(&res)) || !res) {
        out.error = hex("text recognition failed", hr);
        return out;
    }
    Ptr<IVectorViewX> lines;
    UINT32 n = 0;
    if (SUCCEEDED(res->get_Lines(&lines)) && lines) lines->get_Size(&n);
    QStringList text;
    for (UINT32 i = 0; i < n; ++i) {
        Ptr<IInspectable> lo;
        if (FAILED(lines->GetAt(i, &lo)) || !lo) continue;
        auto *line = static_cast<IOcrLineX *>(lo.p);  // the vector hands out IOcrLine itself
        HSTRING s = nullptr;
        if (SUCCEEDED(line->get_Text(&s))) text << take(s);
        Ptr<IVectorViewX> words;
        UINT32 wn = 0;
        if (SUCCEEDED(line->get_Words(&words)) && words) words->get_Size(&wn);
        for (UINT32 k = 0; k < wn; ++k) {
            Ptr<IInspectable> wo;
            if (FAILED(words->GetAt(k, &wo)) || !wo) continue;
            auto *w = static_cast<IOcrWordX *>(wo.p);
            RectF32 r{};
            HSTRING ws = nullptr;
            w->get_BoundingRect(&r);
            if (SUCCEEDED(w->get_Text(&ws)))
                out.words.append({take(ws), QRect(int(r.x / scale), int(r.y / scale), int(r.w / scale + 1), int(r.h / scale + 1))});
        }
    }
    out.text = text.join(QLatin1Char('\n'));
    return out;
}
}  // namespace Screen
