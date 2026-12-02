// Looks at a monitor from outside, as screen recorders do: when a new picture came, and whether a window's part of it changed.
#pragma once
#include <QImage>
#include <QRect>

#include "engine/screen.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

template <class T>
struct ComHeld {
    T *p = nullptr;
    ComHeld() = default;
    ComHeld(const ComHeld &) = delete;
    ComHeld &operator=(const ComHeld &) = delete;
    ~ComHeld() { reset(); }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T *operator->() const { return p; }
    explicit operator bool() const { return p; }
    template <class U>
    HRESULT as(ComHeld<U> &u) const { return p->QueryInterface(__uuidof(U), reinterpret_cast<void **>(&u.p)); }
};

// Windows' own copy of what a monitor shows, as screen recorders use it: it tells when a new picture came.
class FrameTap {
public:
    ~FrameTap() {
        if (m_dup && m_held) m_dup->ReleaseFrame();
    }
    bool open(HWND w) {
        const HMODULE dxgi = LoadLibraryW(L"dxgi.dll"), d3d = LoadLibraryW(L"d3d11.dll");
        if (!dxgi || !d3d) return false;
        const auto factory = reinterpret_cast<HRESULT(WINAPI *)(REFIID, void **)>(reinterpret_cast<void *>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
        const auto device = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(reinterpret_cast<void *>(GetProcAddress(d3d, "D3D11CreateDevice")));
        if (!factory || !device) return false;
        const HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        ComHeld<IDXGIFactory1> f;
        if (FAILED(factory(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&f.p)))) return false;
        for (UINT a = 0;; ++a) {
            ComHeld<IDXGIAdapter1> ad;
            if (f->EnumAdapters1(a, &ad.p) != S_OK) return false;
            for (UINT o = 0;; ++o) {
                ComHeld<IDXGIOutput> out;
                if (ad->EnumOutputs(o, &out.p) != S_OK) break;
                DXGI_OUTPUT_DESC d{};
                if (FAILED(out->GetDesc(&d)) || d.Monitor != mon) continue;
                ComHeld<IDXGIOutput1> out1;
                if (FAILED(out.as(out1))) return false;
                if (FAILED(device(ad.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &m_dev.p, nullptr, &m_ctx.p))) return false;
                if (FAILED(out1->DuplicateOutput(m_dev.p, &m_dup.p))) return false;
                m_area = QRect(d.DesktopCoordinates.left, d.DesktopCoordinates.top, d.DesktopCoordinates.right - d.DesktopCoordinates.left, d.DesktopCoordinates.bottom - d.DesktopCoordinates.top);
                m_turned = d.Rotation != DXGI_MODE_ROTATION_IDENTITY && d.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED;
                return true;
            }
        }
    }
    // 1: something new inside of the rect; 0: nothing; -1: it doesn't work any more
    int next(int ms, const QRect &r, qint64 *when, int *count) {
        if (!m_dup) return -1;
        if (m_held) {
            m_dup->ReleaseFrame();
            m_held = false;
        }
        m_res.reset();
        DXGI_OUTDUPL_FRAME_INFO i{};
        const HRESULT hr = m_dup->AcquireNextFrame(UINT(ms), &i, &m_res.p);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return 0;
        if (FAILED(hr)) return -1;
        m_held = true;
        if (!i.LastPresentTime.QuadPart) return 0;  // only the pointer moved
        m_new = true;
        *when = i.LastPresentTime.QuadPart;
        *count = int(i.AccumulatedFrames);
        const QRect win = r.translated(-m_area.topLeft());
        if (!i.TotalMetadataBufferSize || win.contains(QRect(QPoint(0, 0), m_area.size()))) return 1;
        QByteArray buf(int(i.TotalMetadataBufferSize), Qt::Uninitialized);
        UINT n = 0;
        if (FAILED(m_dup->GetFrameDirtyRects(UINT(buf.size()), reinterpret_cast<RECT *>(buf.data()), &n))) return 1;
        const auto *rc = reinterpret_cast<const RECT *>(buf.constData());
        for (UINT k = 0; k < n / sizeof(RECT); ++k)
            if (win.intersects(QRect(rc[k].left, rc[k].top, rc[k].right - rc[k].left, rc[k].bottom - rc[k].top))) return 1;
        return 0;
    }
    // Whether what the window shows is another picture than the last time: other programs' windows change the screen as
    // well, and Windows reports it in pieces that are larger than what really changed. Some rows of pixels are enough.
    bool changed(const QRect &r) {
        const QRect in = r.translated(-m_area.topLeft()) & QRect(QPoint(0, 0), m_area.size());
        ComHeld<ID3D11Texture2D> t;
        if (in.isEmpty() || !m_res || FAILED(m_res.as(t))) return true;
        D3D11_TEXTURE2D_DESC d{};
        t->GetDesc(&d);
        if (!m_rows) {
            d.Width = UINT(in.width());
            d.Height = Rows;
            d.Usage = D3D11_USAGE_STAGING;
            d.BindFlags = 0;
            d.MiscFlags = 0;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(m_dev->CreateTexture2D(&d, nullptr, &m_rows.p))) return true;
        }
        for (UINT i = 0; i < Rows; ++i) {
            const UINT y = UINT(in.y() + (2 * int(i) + 1) * in.height() / (2 * int(Rows)));
            const D3D11_BOX b{UINT(in.x()), y, 0, UINT(in.x() + in.width()), y + 1, 1};
            m_ctx->CopySubresourceRegion(m_rows.p, 0, 0, i, 0, t.p, 0, &b);
        }
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(m_ctx->Map(m_rows.p, 0, D3D11_MAP_READ, 0, &m))) return true;
        QByteArray now;
        now.reserve(in.width() * 4 * int(Rows));
        for (UINT i = 0; i < Rows; ++i) now.append(static_cast<const char *>(m.pData) + i * m.RowPitch, in.width() * 4);
        m_ctx->Unmap(m_rows.p, 0);
        const bool other = now != m_was;
        m_was = now;
        return other;
    }
    // A few pixels of the last picture, copied by themselves: for looking at a crosshair many times a second.
    QImage box(const QRect &r) {
        const QRect in = r.translated(-m_area.topLeft()) & QRect(QPoint(0, 0), m_area.size());
        ComHeld<ID3D11Texture2D> t;
        if (in.isEmpty() || m_turned || !m_res || FAILED(m_res.as(t))) return {};
        D3D11_TEXTURE2D_DESC d{};
        t->GetDesc(&d);
        if (d.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return {};
        if (!m_box || m_boxSize != in.size()) {
            m_box.reset();
            d.Width = UINT(in.width());
            d.Height = UINT(in.height());
            d.MipLevels = 1;
            d.ArraySize = 1;
            d.Usage = D3D11_USAGE_STAGING;
            d.BindFlags = 0;
            d.MiscFlags = 0;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(m_dev->CreateTexture2D(&d, nullptr, &m_box.p))) return {};
            m_boxSize = in.size();
        }
        const D3D11_BOX b{UINT(in.x()), UINT(in.y()), 0, UINT(in.x() + in.width()), UINT(in.y() + in.height()), 1};
        m_ctx->CopySubresourceRegion(m_box.p, 0, 0, 0, 0, t.p, 0, &b);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(m_ctx->Map(m_box.p, 0, D3D11_MAP_READ, 0, &m))) return {};
        const QImage img = QImage(static_cast<const uchar *>(m.pData), in.width(), in.height(), int(m.RowPitch), QImage::Format_RGB32).copy();
        m_ctx->Unmap(m_box.p, 0);
        return img;
    }
    // what the monitor showed last; desktop coordinates
    QImage image(const QRect &r) {
        if (m_turned || !m_dup) return {};
        qint64 w;
        int c;
        for (int i = 0; i < 4; ++i)
            if (next(i || !m_copy ? 60 : 0, m_area, &w, &c) < 0) return {};
            else if (m_new && m_res) {
                ComHeld<ID3D11Texture2D> t;
                if (FAILED(m_res.as(t))) return {};
                D3D11_TEXTURE2D_DESC d{};
                t->GetDesc(&d);
                if (!m_copy) {
                    if (d.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return {};
                    d.Usage = D3D11_USAGE_STAGING;
                    d.BindFlags = 0;
                    d.MiscFlags = 0;
                    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    if (FAILED(m_dev->CreateTexture2D(&d, nullptr, &m_copy.p))) return {};
                }
                m_ctx->CopyResource(m_copy.p, t.p);
                m_new = false;
                break;
            } else if (m_copy) break;
        if (!m_copy) return {};
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(m_ctx->Map(m_copy.p, 0, D3D11_MAP_READ, 0, &m))) return {};
        const QImage all(static_cast<const uchar *>(m.pData), m_area.width(), m_area.height(), int(m.RowPitch), QImage::Format_RGB32);
        const QImage part = all.copy(r.translated(-m_area.topLeft()));
        m_ctx->Unmap(m_copy.p, 0);
        return part;
    }

private:
    ComHeld<ID3D11Device> m_dev;
    ComHeld<ID3D11DeviceContext> m_ctx;
    ComHeld<IDXGIOutputDuplication> m_dup;
    ComHeld<ID3D11Texture2D> m_copy, m_rows, m_box;
    QSize m_boxSize;
    static constexpr UINT Rows = 48;
    QByteArray m_was;
    ComHeld<IDXGIResource> m_res;
    QRect m_area;
    bool m_held = false, m_turned = false, m_new = false;
};

inline QRect clientRect(HWND w) {
    RECT r{};
    POINT p{};
    if (!GetClientRect(w, &r) || !ClientToScreen(w, &p)) return {};
    return QRect(p.x, p.y, r.right, r.bottom) & Screen::desktop();
}
