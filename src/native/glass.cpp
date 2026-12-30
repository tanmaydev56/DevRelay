#include "glass.h"
#include <d2d1effects.h>
#include <dwmapi.h>
#include <math.h>
#include <shobjidl.h>
#include <wincodec.h>

static const LONG kShrink = 4; // The picture is blurred anyway, so a quarter of the size is enough.
static HWND shadow;

static std::wstring wallpaper_path(const RECT& screen) {
    std::wstring path;
    IDesktopWallpaper* desk = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&desk)))) {
        UINT n = 0;
        desk->GetMonitorDevicePathCount(&n);
        for (UINT i = 0; i < n && path.empty(); i++) {
            LPWSTR id = nullptr, file = nullptr;
            RECT r = {};
            if (SUCCEEDED(desk->GetMonitorDevicePathAt(i, &id)) && SUCCEEDED(desk->GetMonitorRECT(id, &r)) && r.left == screen.left && r.top == screen.top &&
                SUCCEEDED(desk->GetWallpaper(id, &file)) && file) path = file;
            CoTaskMemFree(id);
            CoTaskMemFree(file);
        }
        desk->Release();
    }
    wchar_t buffer[MAX_PATH] = L"";
    if (path.empty() && SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, buffer, 0)) path = buffer;
    return path;
}
// Scaled to cover the screen, like the "Fill" setting.
static bool read_picture(const std::wstring& path, Picture& p) {
    if (path.empty()) return false;
    IWICImagingFactory* wic = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* convert = nullptr;
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
              SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h;
    if (ok) {
        double k = std::max((double)p.w / w, (double)p.h / h);
        UINT sw = std::max(p.w, (UINT)ceil(w * k)), sh = std::max(p.h, (UINT)ceil(h * k));
        WICRect crop = {(INT)(sw - p.w) / 2, (INT)(sh - p.h) / 2, (INT)p.w, (INT)p.h};
        ok = SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(frame, sw, sh, WICBitmapInterpolationModeFant)) &&
             SUCCEEDED(wic->CreateFormatConverter(&convert)) &&
             SUCCEEDED(convert->Initialize(scaler, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(convert->CopyPixels(&crop, p.w * 4, p.w * p.h * 4, (BYTE*)p.px.data()));
    }
    for (IUnknown* u : {(IUnknown*)convert, (IUnknown*)scaler, (IUnknown*)frame, (IUnknown*)decoder, (IUnknown*)wic}) if (u) u->Release();
    return ok;
}
// For a plain colour desktop: that colour, with some light in it, so the glass still has depth.
static void paint_picture(Picture& p) {
    COLORREF c = GetSysColor(COLOR_DESKTOP);
    float rgb[3] = {GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f};
    if (rgb[0] + rgb[1] + rgb[2] < .2f) rgb[0] = .16f, rgb[1] = .30f, rgb[2] = .55f;
    for (UINT y = 0; y < p.h; y++)
        for (UINT x = 0; x < p.w; x++) {
            float u = (float)x / p.w, v = (float)y / p.h;
            float light = .75f + .5f * expf(-6 * ((u - .25f) * (u - .25f) + (v - .2f) * (v - .2f))) - .35f * v * u;
            uint32_t out = 0;
            for (int i = 0; i < 3; i++) out = out << 8 | (uint32_t)(std::clamp(rgb[i] * light, 0.f, 1.f) * 255);
            p.px[y * p.w + x] = out;
        }
}
// ---- Looking behind the panel ----

static bool copy_screen(const RECT& s, Picture& p) {
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), (LONG)p.w, -(LONG)p.h, 1, 32, BI_RGB};
    void* px = nullptr;
    HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
    bool ok = false;
    if (bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        SetStretchBltMode(mem, COLORONCOLOR);
        ok = StretchBlt(mem, 0, 0, p.w, p.h, screen, s.left, s.top, s.right - s.left, s.bottom - s.top, SRCCOPY);
        GdiFlush();
        if (ok) memcpy(p.px.data(), px, p.px.size() * 4);
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}
Picture look_now(HWND panel) {
    Picture p;
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST), &mi);
    p.screen = mi.rcMonitor;
    p.w = std::max(1L, (p.screen.right - p.screen.left) / kShrink);
    p.h = std::max(1L, (p.screen.bottom - p.screen.top) / kShrink);
    p.px.assign((size_t)p.w * p.h, 0);
    // Leave the panel out of the picture, only for this moment, so that the user's own screenshots still show it.
    bool seen = IsWindowVisible(panel), clear = true;
    if (seen) {
        clear = SetWindowDisplayAffinity(panel, 0x11 /* WDA_EXCLUDEFROMCAPTURE */);
        if (shadow) SetWindowDisplayAffinity(shadow, 0x11);
        DwmFlush();
        DwmFlush();
    }
    bool ok = clear && copy_screen(p.screen, p);
    if (seen) {
        SetWindowDisplayAffinity(panel, WDA_NONE);
        if (shadow) SetWindowDisplayAffinity(shadow, WDA_NONE);
    }
    if (!ok && !read_picture(wallpaper_path(p.screen), p)) paint_picture(p);
    for (uint32_t& c : p.px) c |= 0xFF000000u;
    return p;
}
static DWORD WINAPI look_worker(void* arg) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Picture* p = new Picture(look_now((HWND)arg));
    if (!PostMessageW((HWND)arg, WM_RELAY_LOOK, 0, (LPARAM)p)) delete p;
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}
void look_start(HWND panel) {
    HANDLE h = CreateThread(nullptr, 0, look_worker, panel, 0, nullptr);
    if (h) CloseHandle(h);
    else PostMessageW(panel, WM_RELAY_LOOK, 0, 0);
}
template <class Each> static void behind(const Picture& p, HWND panel, Each each) {
    RECT r;
    GetWindowRect(panel, &r);
    LONG x0 = std::clamp((r.left - p.screen.left) / kShrink, 0L, (LONG)p.w), x1 = std::clamp((r.right - p.screen.left) / kShrink, 0L, (LONG)p.w);
    LONG y0 = std::clamp((r.top - p.screen.top) / kShrink, 0L, (LONG)p.h), y1 = std::clamp((r.bottom - p.screen.top) / kShrink, 0L, (LONG)p.h);
    for (LONG y = y0; y < y1; y++) for (LONG x = x0; x < x1; x++) each((size_t)y * p.w + x);
}
static float luminance(uint32_t c) { return ((c >> 16 & 255) * .2126f + (c >> 8 & 255) * .7152f + (c & 255) * .0722f) / 255; }
float brightness_behind(const Picture& p, HWND panel) {
    double sum = 0;
    size_t n = 0;
    behind(p, panel, [&](size_t i) { sum += luminance(p.px[i]); n++; });
    return n ? (float)(sum / n) : .5f;
}
float difference_behind(const Picture& a, const Picture& b, HWND panel) {
    if (a.w != b.w || a.h != b.h || !EqualRect(&a.screen, &b.screen)) return 1;
    double sum = 0;
    size_t n = 0;
    behind(a, panel, [&](size_t i) {
        uint32_t x = a.px[i], y = b.px[i];
        sum += abs((int)(x >> 16 & 255) - (int)(y >> 16 & 255)) + abs((int)(x >> 8 & 255) - (int)(y >> 8 & 255)) + abs((int)(x & 255) - (int)(y & 255));
        n++;
    });
    return n ? (float)(sum / n / 765) : 0;
}

// ---- Making glass of it ----

// Blur, then more colour, then a brightness that keeps text readable over anything.
static void material(ID2D1DeviceContext* dc, ID2D1Bitmap* source, ID2D1Bitmap1* out, float mean, float blur, float saturation, bool light, float level, float top) {
    ID2D1Effect *edge = nullptr, *soft = nullptr, *tone = nullptr;
    if (SUCCEEDED(dc->CreateEffect(CLSID_D2D1Border, &edge)) && SUCCEEDED(dc->CreateEffect(CLSID_D2D1GaussianBlur, &soft)) && SUCCEEDED(dc->CreateEffect(CLSID_D2D1ColorMatrix, &tone))) {
        edge->SetInput(0, source);
        edge->SetValue(D2D1_BORDER_PROP_EDGE_MODE_X, D2D1_BORDER_EDGE_MODE_MIRROR);
        edge->SetValue(D2D1_BORDER_PROP_EDGE_MODE_Y, D2D1_BORDER_EDGE_MODE_MIRROR);
        soft->SetInputEffect(0, edge);
        soft->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, blur);
        // Dark glass scales towards black, light glass towards white, both to a known average.
        float gain = light ? std::clamp((1 - level) / std::max(1 - mean, .02f), .08f, 1.f) : std::clamp(level / std::max(mean, .02f), .2f, 2.2f);
        float shift = light ? 1 - gain : 0, l[3] = {.2126f, .7152f, .0722f};
        const float even = .74f; // Pulls very bright and very dark spots a little towards the average.
        D2D1_MATRIX_5X4_F m = {};
        for (int in = 0; in < 3; in++)
            for (int ch = 0; ch < 3; ch++) m.m[in][ch] = top * gain * even * (l[in] * (1 - saturation) + (in == ch ? saturation : 0));
        for (int ch = 0; ch < 3; ch++) m.m[4][ch] = top * (shift + gain * (1 - even) * mean) + (light ? 0 : .02f);
        m.m[4][3] = 1; // Opaque, whatever the source held.
        tone->SetInputEffect(0, soft);
        tone->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
        tone->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE);
        dc->SetTarget(out);
        dc->SetDpi(96, 96);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->BeginDraw();
        dc->Clear({0, 0, 0, 1});
        dc->DrawImage(tone);
        dc->EndDraw();
        dc->SetTarget(nullptr);
    }
    for (IUnknown* u : {(IUnknown*)edge, (IUnknown*)soft, (IUnknown*)tone}) if (u) u->Release();
}
bool glass_make(ID2D1DeviceContext* dc, const Picture& p, HWND panel, bool light, Glass& g) {
    bool fresh = g.w != p.w || g.h != p.h || g.left != p.screen.left || g.top != p.screen.top || !g.base;
    if (fresh) {
        glass_free(g);
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        for (ID2D1Bitmap1** b : {&g.shown[0], &g.shown[1], &g.next[0], &g.next[1]}) if (FAILED(dc->CreateBitmap({p.w, p.h}, nullptr, 0, &bp, b))) return false;
        auto brush = D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_MIRROR, D2D1_EXTEND_MODE_MIRROR, D2D1_INTERPOLATION_MODE_LINEAR);
        if (FAILED(dc->CreateBitmapBrush(g.shown[0], brush, &g.base)) || FAILED(dc->CreateBitmapBrush(g.shown[1], brush, &g.tile))) return false;
        g.w = p.w;
        g.h = p.h;
        g.left = (float)p.screen.left;
        g.top = (float)p.screen.top;
        g.zoom = (float)(p.screen.right - p.screen.left) / p.w;
    }
    ID2D1Bitmap* source = nullptr;
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (FAILED(static_cast<ID2D1RenderTarget*>(dc)->CreateBitmap({p.w, p.h}, p.px.data(), p.w * 4, &bp, &source))) return false;
    float mean = brightness_behind(p, panel);
    material(dc, source, g.next[0], mean, 18, 1.9f, light, light ? .82f : .24f, light ? .93f : 1);
    material(dc, source, g.next[1], mean, 9, 2.0f, light, light ? .93f : .37f, 1);
    source->Release();
    g.steps = 16;
    if (fresh) { g.steps = 1; glass_fade(dc, g); }
    return true;
}
void glass_fade(ID2D1DeviceContext* dc, Glass& g) {
    if (g.steps <= 0) return;
    for (int i = 0; i < 2; i++) {
        dc->SetTarget(g.shown[i]);
        dc->SetDpi(96, 96);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->BeginDraw();
        dc->DrawBitmap(g.next[i], nullptr, 1.f / g.steps, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        dc->EndDraw();
    }
    dc->SetTarget(nullptr);
    g.steps--;
}
void glass_free(Glass& g) {
    for (IUnknown* u : {(IUnknown*)g.base, (IUnknown*)g.tile, (IUnknown*)g.shown[0], (IUnknown*)g.shown[1], (IUnknown*)g.next[0], (IUnknown*)g.next[1]}) if (u) u->Release();
    g = {};
}

// ---- Shadow ----

static SIZE shadow_size;

void shadow_place(HWND owner, float scale, float radius, float opacity) {
    static const wchar_t* cls = L"DevRelayShadow";
    if (!shadow) {
        WNDCLASSW c = {};
        c.lpfnWndProc = DefWindowProcW;
        c.hInstance = GetModuleHandleW(nullptr);
        c.lpszClassName = cls;
        RegisterClassW(&c);
        shadow = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, c.hInstance, nullptr);
        if (!shadow) return;
    }
    RECT r;
    GetWindowRect(owner, &r);
    const int pad = (int)(48 * scale), drop = (int)(16 * scale);
    SIZE size = {r.right - r.left + pad * 2, r.bottom - r.top + pad * 2};
    POINT at = {r.left - pad, r.top - pad + drop}, zero = {0, 0};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, (BYTE)(std::clamp(opacity, 0.f, 1.f) * 255), AC_SRC_ALPHA};
    if (size.cx != shadow_size.cx || size.cy != shadow_size.cy) {
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB};
        uint32_t* px = nullptr;
        HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
        if (bmp) {
            float rad = radius * scale, hw = size.cx / 2.f - pad, hh = size.cy / 2.f - pad;
            auto distance = [&](float x, float y, float dy) { // To the edge of the panel; negative inside it.
                float qx = fabsf(x - size.cx / 2.f) - hw + rad, qy = fabsf(y - size.cy / 2.f + dy) - hh + rad;
                return std::min(std::max(qx, qy), 0.f) + hypotf(std::max(qx, 0.f), std::max(qy, 0.f)) - rad;
            };
            for (LONG y = 0; y < size.cy; y++)
                for (LONG x = 0; x < size.cx; x++) {
                    float a = 0;
                    if (distance(x + .5f, y + .5f, (float)drop) > -1.5f) { // Nothing under the panel, so its corners stay clear.
                        float t = std::clamp((distance(x + .5f, y + .5f, 0) + pad * .5f) / (pad * 1.45f), 0.f, 1.f);
                        a = .42f * (1 - t) * (1 - t) * (1 - t);
                    }
                    px[y * size.cx + x] = (uint32_t)(a * 255) << 24;
                }
            HGDIOBJ old = SelectObject(mem, bmp);
            if (UpdateLayeredWindow(shadow, screen, &at, &size, mem, &zero, 0, &blend, ULW_ALPHA)) shadow_size = size;
            SelectObject(mem, old);
            DeleteObject(bmp);
        }
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
    } else {
        UpdateLayeredWindow(shadow, nullptr, &at, nullptr, nullptr, nullptr, 0, &blend, ULW_ALPHA);
    }
    SetWindowPos(shadow, owner, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
}
void shadow_hide() { if (shadow) ShowWindow(shadow, SW_HIDE); }
