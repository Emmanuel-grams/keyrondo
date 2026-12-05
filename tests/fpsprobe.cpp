// egfps: draws with Direct3D 11 in a small window far off the screen, never shown on the task bar or brought to the front,
// at most about 250 pictures a second, and writes how many it got each half second: "fps 248". For the frame rate limit
// test, which caps this program in the graphics driver and looks whether it slows down. Ends after the given seconds.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const double seconds = argc > 1 ? atof(argv[1]) : 5;
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"EGFpsProbe";
    RegisterClassW(&wc);
    const HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"EG fps probe", WS_POPUP, -20000, -20000, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 2;
    ShowWindow(w, SW_SHOWNOACTIVATE);
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 64;
    sd.BufferDesc.Height = 64;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = w;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain *sc = nullptr;
    ID3D11Device *dev = nullptr;
    ID3D11DeviceContext *ctx = nullptr;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx))) return 3;
    ID3D11Texture2D *back = nullptr;
    sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&back));
    ID3D11RenderTargetView *rtv = nullptr;
    dev->CreateRenderTargetView(back, nullptr, &rtv);
    const HANDLE tick = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER f, t0, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    LONGLONG mark = t0.QuadPart;
    int frames = 0;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        const float c[4] = {float(frames % 2), 0.4f, 0.8f, 1};
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, c);
        sc->Present(0, 0);
        ++frames;
        if (tick) {  // about 4 ms: not more than ~250 a second, so that it stays light
            LARGE_INTEGER due;
            due.QuadPart = -40000;
            SetWaitableTimer(tick, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(tick, 100);
        }
        QueryPerformanceCounter(&now);
        if (now.QuadPart - mark >= f.QuadPart / 2) {
            printf("fps %.0f\n", frames * double(f.QuadPart) / double(now.QuadPart - mark));
            fflush(stdout);
            frames = 0;
            mark = now.QuadPart;
        }
        if (double(now.QuadPart - t0.QuadPart) / double(f.QuadPart) >= seconds) break;
    }
    return 0;
}
