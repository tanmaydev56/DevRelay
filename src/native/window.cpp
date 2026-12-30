// The panel, drawn with Direct2D on glass made from what is behind it (glass.cpp).
// It draws only when something changes or moves; otherwise the process sleeps.
#include "glass.h"
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <imm.h>
#include <math.h>
#include <shellapi.h>
#include <map>

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T** put() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};
using F = D2D1_RECT_F;
using P = D2D1_POINT_2F;

enum Id : int {
    ID_NONE, ID_SEARCH, ID_NEW, ID_NAME, ID_FOLDER, ID_EDITOR, ID_TERMINAL, ID_EXPLORER, ID_COMMAND, ID_GIT, ID_SERVERS,
    ID_LAUNCH, ID_REMOVE, ID_MINIMIZE, ID_CLOSE, ID_UNDO, ID_EMPTY_NEW, ID_STATUS, ID_TIP, ID_WELCOME,
    ID_STEP, // and the two after it
    ID_AFTER_STEPS = ID_STEP + 3, ID_GEAR, ID_DONE, ID_SET_STARTUP, ID_SET_KEY, ID_SET_HIDE, ID_SET_MENU, ID_SET_COMMAND, ID_SET_UPDATE, ID_UPDATE,
    ID_ROW = 1000, ID_SERVER = 1000000
};
enum Kind : int { K_HOVER, K_PRESS, K_ON, K_FOCUS, K_Y, K_ALPHA, K_MISC };
enum Timer : UINT_PTR { T_CARET = 1, T_SAVE, T_TOAST, T_LOOK, T_TIP, T_UPDATE };
enum Menu : UINT { M_OPEN = 1, M_SETTINGS, M_EXIT };

// ---- State ----

struct Field { int id; std::wstring text; size_t caret = 0, anchor = 0, limit = 160; float scroll = 0; };
struct Spring { float x = 0, v = 0; };
struct Toast { std::wstring text; bool undo = false, shown = false; };

static HWND window;
static float scale = 1, width = 900, height = 540; // width and height in DIPs
static std::vector<Profile> profiles;
static std::vector<int> order; // uids that match the search, best first
static std::vector<Element> elements;
static std::vector<Server> servers;
static bool servers_known, servers_busy, git_busy, stale = true, dirty = true, moving, visible, motion = true, caret_on = true;
static int selected, hover, pressed, focused = ID_SEARCH, git_revision;
static bool focus_ring, saving, dragging_text;
static GitResult git;
static bool git_known;
static Field search{ID_SEARCH}, title{ID_NAME}, command{ID_COMMAND, L"", 0, 0, 1000};
static Toast toast;
static int tip_for; // The element whose hint is shown.
static Profile removed;
static P mouse, press_at;
static float list_scroll, list_content, list_height;
static std::map<int, Spring> springs;
static float frame_dt = 1 / 60.f;
static std::wstring hotkey_name, startup_target; // The target is a folder, or "name\nfolder".
static bool startup_quiet;
static bool settings_open, recording, swallow_char; // Recording: the next keys become the shortcut.
static bool hide_after = true, updates = true, asked_update, update_known; // asked: the user waits for the answer.
static std::wstring new_version;
static LinkState links[3];
static UINT taskbar_created;
static NOTIFYICONDATAW tray = {sizeof(tray)};
static bool tray_added;

static void touch() { dirty = stale = true; if (window) InvalidateRect(window, nullptr, FALSE); }
static Profile* find_profile(int uid) {
    for (Profile& p : profiles) if (p.uid == uid) return &p;
    return nullptr;
}
static Profile* current() { return find_profile(selected); }
static Field* field(int id) { return id == ID_SEARCH ? &search : id == ID_NAME ? &title : id == ID_COMMAND ? &command : nullptr; }

// Moves the named spring towards the target and returns where it is now. The physics is in motion.blood.
static float spring(int id, int kind, float target, float stiffness = 420, float damping = 36) {
    auto [it, fresh] = springs.try_emplace(id * 8 + kind);
    Spring& s = it->second;
    if (fresh || !motion) { s.x = target; s.v = 0; return s.x; }
    if (s.x == target && s.v == 0) return s.x;
    if (relay_spring(&s.x, &s.v, target, frame_dt, stiffness, damping)) moving = true;
    return s.x;
}
static void spring_from(int id, int kind, float x) { springs[id * 8 + kind] = {motion ? x : 1.f, 0}; }

// ---- Colours ----

struct Rgba { float r, g, b, a; };
static Rgba hex(unsigned c, float a = 1) { return {(c >> 16 & 255) / 255.f, (c >> 8 & 255) / 255.f, (c & 255) / 255.f, a}; }
static Rgba fade(Rgba c, float a) { c.a *= a; return c; }
static Rgba mix(Rgba a, Rgba b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
// `dark` and `solid` come first; the rest are colours, so two palettes can be blended field by field.
struct Palette { bool dark, solid; Rgba base, tile, fill, text, soft, faint, disc, glyph, face, label, mark, green, orange, red, popup; };
static const Palette NIGHT = {true, false, hex(0x1C1F26), hex(0xFFFFFF, .095f), hex(0xFFFFFF, .13f), hex(0xFFFFFF), hex(0xFFFFFF, .78f), hex(0xFFFFFF, .62f),
                              hex(0xFFFFFF), hex(0x0A6CFF), hex(0xFFFFFF), hex(0x0B0D12), hex(0xFFFFFF), hex(0x4BE07A), hex(0xFFB340), hex(0xFF8A83), hex(0x2A2E37)};
static const Palette NOON = {false, false, hex(0xE9EDF2), hex(0xFFFFFF, .42f), hex(0x10131A, .075f), hex(0x0B0D12), hex(0x0B0D12, .74f), hex(0x0B0D12, .64f),
                             hex(0x0A6CFF), hex(0xFFFFFF), hex(0x0A6CFF), hex(0xFFFFFF), hex(0x0062E0), hex(0x1C8A43), hex(0xA85B00), hex(0xC9302A), hex(0xFCFDFE)};
static bool bright;       // Light glass is wanted.
static bool fixed_colors; // High contrast: the palette is the user's own.
static float day;         // Where the blend between dark and light glass is now.
static Palette pal;
static Glass glass;
static Picture picture;   // What is behind the panel.
static bool looking;      // A new picture is on its way.
static int quiet;         // How often in a row the picture stayed the same.
static bool glass_stale = true;
static const float CORNER = 26;

static DWORD setting(const wchar_t* name, DWORD fallback) {
    DWORD v = fallback, n = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", name, RRF_RT_REG_DWORD, nullptr, &v, &n);
    return v;
}
static void load_theme() {
    HIGHCONTRASTW hc = {sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    motion = animate;
    glass_stale = true;
    pal.solid = fixed_colors = hc.dwFlags & HCF_HIGHCONTRASTON;
    if (fixed_colors) {
        auto sys = [](int i) { COLORREF c = GetSysColor(i); return hex(GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c)); };
        Rgba bg = sys(COLOR_WINDOW), fg = sys(COLOR_WINDOWTEXT), hi = sys(COLOR_HIGHLIGHT), on = sys(COLOR_HIGHLIGHTTEXT);
        pal = {bg.r + bg.g + bg.b < 1.5f, true, bg, bg, fade(fg, .2f), fg, fg, fg, hi, on, hi, on, hi, fg, fg, fg, bg};
    }
    if (!setting(L"EnableTransparency", 1)) pal.solid = true;
}
// Light glass over light windows, dark glass over dark ones. In between it stays as it is, so it never flickers.
static void match_surroundings() {
    wchar_t theme[16] = L"";
    GetEnvironmentVariableW(L"DEVRELAY_THEME", theme, ARRAYSIZE(theme));
    bool want = bright;
    if (*theme) want = lower(theme) == L"light";
    else if (pal.solid || picture.px.empty()) want = setting(L"AppsUseLightTheme", 0);
    else {
        float b = brightness_behind(picture, window);
        if (b > .62f) want = true;
        if (b < .45f) want = false;
    }
    if (want == bright) return;
    bright = want;
    glass_stale = dirty = true;
}
static void look_soon(UINT ms) { if (window && visible && !pal.solid) SetTimer(window, T_LOOK, ms, nullptr); }
static void take_picture(Picture&& p) {
    // Look often while things move behind the panel, and rarely while they rest.
    if (difference_behind(picture, p, window) < .004f) quiet++;
    else {
        quiet = 0;
        picture = std::move(p);
        glass_stale = dirty = true;
        match_surroundings();
    }
    look_soon(quiet == 0 ? 90 : quiet < 4 ? 400 : 2000);
}
// Windows tells us when any window moves, opens or closes.
static void CALLBACK desktop_changed(HWINEVENTHOOK, DWORD, HWND w, LONG object, LONG, DWORD, DWORD) {
    if (object != OBJID_WINDOW || !w || !visible || w == window || GetAncestor(w, GA_ROOT) != w) return;
    if (quiet > 1) { quiet = 1; look_soon(40); }
}
static void blend_palette() {
    if (fixed_colors) return;
    bool solid = pal.solid;
    pal = day < .5f ? NIGHT : NOON;
    pal.solid = solid;
    const Rgba *a = &NIGHT.base, *b = &NOON.base;
    Rgba* out = &pal.base;
    for (size_t i = 0; i < (sizeof(Palette) - offsetof(Palette, base)) / sizeof(Rgba); i++) out[i] = mix(a[i], b[i], day);
}

// ---- Drawing ----

static Com<ID2D1Factory1> d2d;
static Com<IDWriteFactory> dwrite;
static Com<ID3D11Device> d3d;
static Com<IDXGISwapChain1> chain;
static Com<ID2D1Device> device;
static Com<ID2D1DeviceContext> dc;
static Com<ID2D1Bitmap1> target;
static Com<IDCompositionDevice> comp;
static Com<IDCompositionTarget> comp_target;
static Com<IDCompositionVisual> visual;
static Com<IDCompositionEffectGroup> group;
static Com<ID2D1SolidColorBrush> brush;
static Com<ID2D1RadialGradientBrush> glow;
static Com<ID2D1LinearGradientBrush> rim;
static std::map<int, IDWriteTextFormat*> formats;
static const wchar_t *text_font = L"Segoe UI", *display_font = L"Segoe UI", *icon_font = L"Segoe MDL2 Assets";
static float layer = 1; // Opacity of the group being drawn.

static bool has_font(const wchar_t* name) {
    Com<IDWriteFontCollection> all;
    UINT32 i;
    BOOL found = FALSE;
    if (SUCCEEDED(dwrite->GetSystemFontCollection(all.put()))) all->FindFamilyName(name, &i, &found);
    return found;
}
static void drop_graphics() {
    glass_free(glass);
    glass_stale = true;
    rim.reset(); glow.reset(); brush.reset(); target.reset(); dc.reset(); device.reset();
    group.reset(); visual.reset(); comp_target.reset(); comp.reset(); chain.reset(); d3d.reset();
}
static bool bind_target() {
    Com<IDXGISurface> surface;
    if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(surface.put())))) return false;
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96 * scale, 96 * scale);
    if (FAILED(dc->CreateBitmapFromDxgiSurface(surface.p, &bp, target.put()))) return false;
    dc->SetTarget(target.p);
    dc->SetDpi(96 * scale, 96 * scale);
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}
static void client_pixels(UINT& w, UINT& h) {
    RECT r;
    GetClientRect(window, &r);
    w = std::max(1L, r.right);
    h = std::max(1L, r.bottom);
}
static bool make_graphics() {
    drop_graphics();
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr)) &&
        FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr))) return false;
    Com<IDXGIDevice> dxgi;
    Com<IDXGIAdapter> adapter;
    Com<IDXGIFactory2> factory;
    if (FAILED(d3d->QueryInterface(IID_PPV_ARGS(dxgi.put()))) || FAILED(dxgi->GetAdapter(adapter.put())) || FAILED(adapter->GetParent(IID_PPV_ARGS(factory.put())))) return false;
    if (FAILED(d2d->CreateDevice(dxgi.p, device.put())) || FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, dc.put()))) return false;
    DXGI_SWAP_CHAIN_DESC1 d = {};
    client_pixels(d.Width, d.Height);
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(factory->CreateSwapChainForComposition(d3d.p, &d, nullptr, chain.put()))) return false;
    if (FAILED(DCompositionCreateDevice(dxgi.p, IID_PPV_ARGS(comp.put()))) || FAILED(comp->CreateTargetForHwnd(window, TRUE, comp_target.put())) ||
        FAILED(comp->CreateVisual(visual.put())) || FAILED(comp->CreateEffectGroup(group.put()))) return false;
    visual->SetEffect(group.p);
    visual->SetContent(chain.p);
    comp_target->SetRoot(visual.p);
    comp->Commit();
    if (!bind_target() || FAILED(dc->CreateSolidColorBrush({0, 0, 0, 1}, brush.put()))) return false;
    D2D1_GRADIENT_STOP s[] = {{0, {1, 1, 1, 1}}, {1, {1, 1, 1, 0}}};
    Com<ID2D1GradientStopCollection> stops;
    if (FAILED(dc->CreateGradientStopCollection(s, 2, stops.put()))) return false;
    if (FAILED(dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({0, 0}, {0, 0}, 100, 100), stops.p, glow.put()))) return false;
    // Light on the edge of glass: strong where it faces the light, weaker on the far side, thin between.
    D2D1_GRADIENT_STOP edge[] = {{0, {1, 1, 1, .85f}}, {.32f, {1, 1, 1, .20f}}, {.62f, {1, 1, 1, .10f}}, {1, {1, 1, 1, .50f}}};
    stops.reset();
    if (FAILED(dc->CreateGradientStopCollection(edge, 4, stops.put()))) return false;
    return SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {1, 1}), stops.p, rim.put()));
}

static ID2D1Brush* ink(Rgba c) {
    brush->SetColor({c.r, c.g, c.b, c.a * layer});
    return brush.p;
}
static F box(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
static F box(const Element& e) { return box(e.x, e.y, e.w, e.h); }
static F grow(F r, float n) { return {r.left - n, r.top - n, r.right + n, r.bottom + n}; }
static void fill(F r, float radius, Rgba c) { dc->FillRoundedRectangle({r, radius, radius}, ink(c)); }
static void line(F r, float radius, Rgba c, float w = 1) { dc->DrawRoundedRectangle({grow(r, -w / 2), radius, radius}, ink(c), w); }
static void dot(float x, float y, float r, Rgba c) { dc->FillEllipse({{x, y}, r, r}, ink(c)); }

enum Align { LEFT, CENTER, RIGHT };
static IDWriteTextFormat* format(float size, int weight, bool icon) {
    int key = (int)(size * 4) * 10000 + weight * 2 + icon;
    IDWriteTextFormat*& f = formats[key];
    if (f) return f;
    dwrite->CreateTextFormat(icon ? icon_font : size >= 18 ? display_font : text_font, nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f);
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER};
    Com<IDWriteInlineObject> dots;
    dwrite->CreateEllipsisTrimmingSign(f, dots.put());
    f->SetTrimming(&trim, dots.p);
    return f;
}
static void write(const std::wstring& s, F r, float size, int weight, Rgba c, Align a = LEFT) {
    IDWriteTextFormat* f = format(size, weight, false);
    f->SetTextAlignment(a == LEFT ? DWRITE_TEXT_ALIGNMENT_LEADING : a == CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
    dc->DrawText(s.data(), (UINT32)s.size(), f, r, ink(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
static void icon(wchar_t glyph, float cx, float cy, float size, Rgba c) {
    IDWriteTextFormat* f = format(size, 400, true);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    dc->DrawText(&glyph, 1, f, box(cx - size, cy - size, size * 2, size * 2), ink(c));
}
static void measure(const std::wstring& s, float size, int weight, IDWriteTextLayout** out) {
    IDWriteTextFormat* f = format(size, weight, false);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    dwrite->CreateTextLayout(s.data(), (UINT32)s.size(), f, 100000, 100, out);
}
static float text_width(const std::wstring& s, float size, int weight) {
    Com<IDWriteTextLayout> l;
    DWRITE_TEXT_METRICS m = {};
    measure(s, size, weight, l.put());
    if (l) l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}
// The end of a path says the most, so shorten the front: ~\code\app, then ...\code\app.
static std::wstring short_path(std::wstring p, float room, float size) {
    static const std::wstring user = [] { wchar_t b[MAX_PATH] = L""; GetEnvironmentVariableW(L"USERPROFILE", b, MAX_PATH); return lower(b); }();
    if (!user.empty() && lower(p).rfind(user, 0) == 0 && (p.size() == user.size() || p[user.size()] == L'\\')) p = L"~" + p.substr(user.size());
    while (text_width(p, size, 400) > room) {
        size_t cut = p.find(L'\\', p[0] == L'\u2026' ? 2 : 0);
        if (cut == std::wstring::npos) break;
        p = L"\u2026" + p.substr(cut);
    }
    return p;
}
// Places the wallpaper picture so that it lines up with the real desktop behind the window.
// A lens below 1 also gathers what lies around the shape, as thick glass does.
static void aim(ID2D1BitmapBrush1* b, F r, float lens) {
    static POINT origin;
    origin = {0, 0};
    ClientToScreen(window, &origin);
    float k = glass.zoom / scale, dx = (glass.left - origin.x) / scale, dy = (glass.top - origin.y) / scale;
    b->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(dx, dy) *
                    D2D1::Matrix3x2F::Scale(lens, lens, {(r.left + r.right) / 2, (r.top + r.bottom) / 2}));
    b->SetOpacity(layer);
}
static P light = {-.7f, -.7f}; // Towards the light. It leans a little with the pointer.
static void rim_light(F r, float radius, float strength, float w = 1.1f) {
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, hx = (r.right - r.left) / 2, hy = (r.bottom - r.top) / 2;
    float reach = fabsf(light.x) * hx + fabsf(light.y) * hy;
    rim->SetStartPoint({cx + light.x * reach, cy + light.y * reach});
    rim->SetEndPoint({cx - light.x * reach, cy - light.y * reach});
    rim->SetOpacity(strength * layer);
    float in = w / 2;
    dc->DrawRoundedRectangle({grow(r, -in), radius - in, radius - in}, rim.p, w);
}
// One piece of glass. `lit` brightens it from 0 to 1. Large panes are thick: calmer, so text on them reads well.
static void pane(F r, float radius, float lit = 0, bool thick = false) {
    radius = std::min(radius, std::min(r.right - r.left, r.bottom - r.top) / 2);
    if (pal.solid) {
        fill(r, radius, pal.popup);
        fill(r, radius, fade(pal.fill, lit));
        line(r, radius, fade(pal.text, .25f));
        return;
    }
    // The shadow stays outside the shape, so the glass keeps its own brightness.
    for (int i = 0; i < 6; i++) {
        float out = .8f + i * 1.6f, t = 1 - i / 6.f;
        dc->DrawRoundedRectangle({grow({r.left, r.top + i * .7f, r.right, r.bottom + i * .7f}, out), radius + out, radius + out}, ink({0, 0, 0, (pal.dark ? .13f : .055f) * t * t}), 1.7f);
    }
    if (glass.tile) {
        aim(glass.tile, r, .9f);
        dc->FillRoundedRectangle({r, radius, radius}, glass.tile);
        if (thick) {
            aim(glass.base, r, .9f);
            glass.base->SetOpacity(layer * (.52f - .2f * day));
            dc->FillRoundedRectangle({r, radius, radius}, glass.base);
        }
        // The curved edge bends light: it shows the surroundings, squeezed, and fades inwards.
        aim(glass.tile, r, .72f);
        for (int i = 0; i < 6; i++) {
            float in = .75f + i * 1.5f, t = 1 - i / 6.f, q = std::max(1.f, radius - in);
            glass.tile->SetOpacity(layer * .6f * t * t);
            dc->DrawRoundedRectangle({grow(r, -in), q, q}, glass.tile, 1.5f);
        }
    }
    fill(r, radius, fade(pal.tile, thick ? .6f : .35f));
    if (lit > .005f) fill(r, radius, {1, 1, 1, lit * (.13f + .27f * day)});
    // A thick edge gathers light: brightest at the rim, gone a few points in.
    for (int i = 0; i < 5; i++) {
        float in = 1 + i * 1.6f, t = 1 - i / 5.f, q = std::max(1.f, radius - in);
        dc->DrawRoundedRectangle({grow(r, -in), q, q}, ink({1, 1, 1, (.085f + .20f * day) * t * t}), 1.7f);
    }
    rim_light(r, radius, .72f + .28f * day);
}
// A touch lights the glass up from where it lands.
static void touch_glow(F r, float radius, float amount) {
    if (amount < .01f || pal.solid) return;
    glow->SetCenter(press_at);
    glow->SetRadiusX(150);
    glow->SetRadiusY(150);
    glow->SetOpacity(std::min(1.f, amount) * .38f * layer);
    dc->FillRoundedRectangle({r, radius, radius}, glow.p);
}
struct Feel { float hover, press; F r; };
static Feel feel(const Element& e) {
    Feel f;
    f.hover = spring(e.id, K_HOVER, hover == e.id && e.enabled, 300, 32);
    f.press = spring(e.id, K_PRESS, pressed == e.id && hover == e.id && e.enabled, 480, 22);
    f.r = grow(box(e), 2.2f * f.press); // Glass swells under the finger.
    return f;
}
static void ring(const Element& e, float radius) {
    float f = spring(e.id, K_FOCUS, focus_ring && focused == e.id, 700, 44);
    if (f > .01f) line(grow(box(e), 3.5f), radius + 3.5f, fade(pal.mark, f), 2);
}

// ---- Layout: one list of controls serves drawing, the pointer, the keyboard and screen readers ----

static const float INSET = 10, SIDE = 258, ROW = 40, ROW_GAP = 2, LIST_TOP = 76;
static float list_bottom() { return height - INSET - 58; }

static Element make(int id, Role role, float x, float y, float w, float h, std::wstring name, std::wstring value = L"") {
    Element e;
    e.id = id; e.role = role; e.x = x; e.y = y; e.w = w; e.h = h;
    e.name = std::move(name);
    e.value = std::move(value);
    return e;
}
static std::wstring git_text() {
    Profile* p = current();
    if (!p || !p->exists) return L"Folder not found";
    if (!git_known) return L"Checking\u2026";
    if (git.branch.empty()) return L"Not a git repository";
    std::wstring s = git.changed == 0 ? L"No changes" : std::to_wstring(git.changed) + (git.changed == 1 ? L" change" : L" changes");
    if (git.ahead) s += L"  \u2191" + std::to_wstring(git.ahead);
    if (git.behind) s += L"  \u2193" + std::to_wstring(git.behind);
    return s;
}
// What a new user reads first: what this is, why it helps and what to do.
static const wchar_t *WELCOME = L"Start work in one click", *PROMISE = L"DevRelay opens a project\u2019s editor, terminal and start command together.";
static const wchar_t* STEPS[3][2] = {{L"1. Add a project", L"Choose the folder your code is in."},
                                     {L"2. Pick what opens", L"Editor, terminal, files, a start command."},
                                     {L"3. Press Launch", L"Everything opens in the right folder."}};
static void layout() {
    stale = false;
    elements.clear();
    auto add = [&](Element e) -> Element& { elements.push_back(std::move(e)); return elements.back(); };
    add(make(ID_SEARCH, Role::Edit, INSET + 10, INSET + 10, SIDE - INSET - 20, 38, L"Search projects", search.text));
    list_height = list_bottom() - LIST_TOP;
    list_content = order.size() * (ROW + ROW_GAP);
    list_scroll = std::clamp(list_scroll, 0.f, std::max(0.f, list_content - list_height));
    for (size_t i = 0; i < order.size(); i++) {
        Profile* p = find_profile(order[i]);
        float y = LIST_TOP + i * (ROW + ROW_GAP) - list_scroll;
        Element& e = add(make(ID_ROW + p->uid, Role::Row, INSET + 8, y, SIDE - INSET - 16, ROW, p->name, p->root));
        e.on = p->uid == selected;
        e.offscreen = y + ROW <= LIST_TOP || y >= list_bottom();
        e.focusable = false; // The arrow keys move the selection from anywhere.
    }
    add(make(ID_NEW, Role::Button, INSET + 8, height - INSET - 50, SIDE - INSET - 16, ROW, L"Add project"));

    float x = SIDE + 28, w = width - x - 26;
    if (settings_open) {
        add(make(ID_DONE, Role::Button, x + w - 100, 70, 100, 46, L"Done"));
        float top = 134, rh = std::min(68.f, (height - 26 - top) / 6);
        bool blocked = links[0] == LinkState::Blocked;
        struct Row { int id; Role role; const wchar_t *name, *about; bool on; } rows[] = {
            {ID_SET_STARTUP, Role::Toggle, L"Start with Windows", blocked ? L"Windows has turned this off. Click to open Startup apps." : L"Ready after every restart, without opening this window.", links[0] == LinkState::On},
            {ID_SET_KEY, Role::Button, L"Shortcut", recording ? L"Press the new keys together. Esc cancels." : L"Shows or hides DevRelay from anywhere.", false},
            {ID_SET_HIDE, Role::Toggle, L"Hide after launch", L"This window steps aside when your project opens.", hide_after},
            {ID_SET_MENU, Role::Toggle, L"\u201cOpen in DevRelay\u201d on folders", L"Right-click a folder, then Show more options.", links[1] == LinkState::On},
            {ID_SET_COMMAND, Role::Toggle, L"devrelay command", L"In a terminal, type devrelay and a project\u2019s name.", links[2] == LinkState::On},
            {ID_SET_UPDATE, Role::Toggle, L"Check for updates", L"Asks GitHub once a day. Nothing is downloaded by itself.", updates}};
        for (int i = 0; i < 6; i++) add(make(rows[i].id, rows[i].role, x, top + i * rh, w, rh, rows[i].name, rows[i].about)).on = rows[i].on;
    } else if (Profile* p = current()) {
        float actions = 124 + 10 + 46;
        add(make(ID_NAME, Role::Edit, x - 8, 60, w - actions - 8, 44, L"Project name", title.text));
        float room = w - actions - 20 - (p->stack.empty() ? 0 : text_width(p->stack, 13, 600) + 14);
        add(make(ID_FOLDER, Role::Button, x - 8, 104, std::max(80.f, std::min(room, text_width(short_path(p->root, room - 18, 13), 13, 400) + 18)), 26, L"Change folder", p->root));
        add(make(ID_REMOVE, Role::Button, x + w - actions, 70, 46, 46, L"Remove project"));
        add(make(ID_LAUNCH, Role::Button, x + w - 124, 70, 124, 46, L"Launch " + p->name)).enabled = p->exists;
        float tw = (w - 24) / 3;
        const std::wstring names[] = {editor_name(), L"Terminal", L"File Explorer"};
        for (int i = 0; i < 3; i++) {
            Element& e = add(make(ID_EDITOR + i, Role::Toggle, x + i * (tw + 12), 152, tw, 72, names[i]));
            e.on = p->mask >> i & 1;
        }
        add(make(ID_COMMAND, Role::Edit, x, 236, w, 52, L"Start command", command.text)).enabled = p->mask & OPEN_TERMINAL;
        float cy = 300, ch = height - cy - 26, cw = (w - 12) / 2;
        add(make(ID_GIT, Role::Button, x, cy, cw, ch, L"Refresh git status", (git.branch.empty() || !git_known ? L"" : git.branch + L", ") + git_text()));
        add(make(ID_SERVERS, Role::Button, x + cw * 2 + 12 - 46, cy + 8, 36, 36, L"Refresh local servers"));
        size_t fit = (size_t)std::max(0.f, (ch - 58) / 36);
        for (size_t i = 0; i < servers.size() && i < fit; i++) {
            const Server& s = servers[i];
            Element& e = add(make(ID_SERVER + (int)s.port, s.web ? Role::Button : Role::Text, x + cw + 12 + 10, cy + 48 + i * 36, cw - 20, 34,
                                  (s.web ? L"Open localhost:" : L"localhost:") + std::to_wstring(s.port), s.process));
            e.focusable = s.web;
        }
    } else {
        float top = height / 2 - 156;
        add(make(ID_WELCOME, Role::Text, x, top, w, 72, WELCOME, PROMISE)).focusable = false;
        float sw = (w - 24) / 3;
        for (int i = 0; i < 3; i++) add(make(ID_STEP + i, Role::Text, x + i * (sw + 12), top + 98, sw, 116, STEPS[i][0], STEPS[i][1])).focusable = false;
        add(make(ID_EMPTY_NEW, Role::Button, x + w / 2 - 95, top + 240, 190, 46, L"Choose a folder"));
    }
    if (!new_version.empty()) add(make(ID_UPDATE, Role::Button, x, 18, text_width(L"Update to " + new_version, 13, 600) + 50, 30, L"Update to " + new_version));
    add(make(ID_GEAR, Role::Button, width - 26 - 102, 18, 30, 30, L"Settings"));
    add(make(ID_MINIMIZE, Role::Button, width - 26 - 66, 18, 30, 30, L"Minimize")).focusable = false;
    add(make(ID_CLOSE, Role::Button, width - 26 - 30, 18, 30, 30, L"Hide to tray")).focusable = false;
    if (toast.shown) {
        float tw = std::min(text_width(toast.text, 13, 500) + 52 + (toast.undo ? 70 : 0), width - SIDE - 40), tx = SIDE + (width - SIDE - tw) / 2;
        Element& t = add(make(ID_STATUS, Role::Text, tx, height - 74, tw, 46, toast.text));
        t.focusable = false;
        if (toast.undo) add(make(ID_UNDO, Role::Button, tx + tw - 74, height - 67, 67, 32, L"Undo"));
    }
}
const std::vector<Element>& ui_elements() { if (stale) layout(); return elements; }
const Element* ui_find(int id) {
    for (const Element& e : ui_elements()) if (e.id == id) return &e;
    return nullptr;
}
int ui_focused() { return focused; }
RECT ui_screen_rect(const Element& e) {
    float top = e.y, bottom = e.y + e.h;
    if (e.role == Role::Row) { top = std::clamp(top, LIST_TOP, list_bottom()); bottom = std::clamp(bottom, LIST_TOP, list_bottom()); }
    POINT o = {0, 0};
    ClientToScreen(window, &o);
    return {o.x + (LONG)(e.x * scale), o.y + (LONG)(top * scale), o.x + (LONG)((e.x + e.w) * scale), o.y + (LONG)(bottom * scale)};
}
RECT ui_screen_window() { RECT r; GetWindowRect(window, &r); return r; }
static int hit(P p) {
    const std::vector<Element>& all = ui_elements();
    for (size_t i = all.size(); i--;) {
        const Element& e = all[i];
        if (p.x < e.x || p.y < e.y || p.x >= e.x + e.w || p.y >= e.y + e.h) continue;
        if (e.role == Role::Row && (p.y < LIST_TOP || p.y >= list_bottom())) continue;
        return e.id;
    }
    return 0;
}
int ui_hit_screen(double x, double y) {
    POINT p = {(LONG)x, (LONG)y};
    ScreenToClient(window, &p);
    return hit({p.x / scale, p.y / scale});
}

// ---- Painting ----

static float field_size(const Field& f) { return f.id == ID_NAME ? 30.f : 14.f; }
static int field_weight(const Field& f) { return f.id == ID_NAME ? 650 : 400; }
static F field_area(const Field& f, const Element& e) {
    float left = f.id == ID_SEARCH ? 38.f : f.id == ID_COMMAND ? 62.f : 8.f;
    return {e.x + left, e.y, e.x + e.w - (f.id == ID_NAME ? 8 : f.id == ID_COMMAND && !f.text.empty() ? 136 : 18), e.y + e.h};
}
static void paint_field(Field& f, const Element& e, const wchar_t* hint) {
    bool active = focused == f.id && GetFocus() == window;
    float a = spring(e.id, K_FOCUS, active, 700, 46), h = spring(e.id, K_HOVER, hover == e.id && e.enabled, 300, 32);
    if (f.id == ID_COMMAND) pane(box(e), 26, h * .4f + a * .6f);
    else if (f.id == ID_SEARCH) fill(box(e), 19, mix(pal.fill, fade(pal.fill, 1.5f), std::max(h, a)));
    else fill(box(e), 12, fade(pal.fill, std::max(a, h * .7f))); // The title is plain text until you point at it.
    float size = field_size(f);
    F area = field_area(f, e);
    float keep = layer;
    if (!e.enabled) layer *= .5f;
    Com<IDWriteTextLayout> l;
    measure(f.text, size, field_weight(f), l.put());
    if (l) {
        l->SetMaxHeight(e.h);
        float cx = 0, cy = 0, room = area.right - area.left;
        DWRITE_HIT_TEST_METRICS m;
        l->HitTestTextPosition((UINT32)f.caret, FALSE, &cx, &cy, &m);
        DWRITE_TEXT_METRICS t;
        l->GetMetrics(&t);
        if (active) f.scroll = std::clamp(f.scroll, std::max(0.f, cx - room + 2), std::max(0.f, cx));
        else f.scroll = 0;
        f.scroll = std::min(f.scroll, std::max(0.f, t.widthIncludingTrailingWhitespace - room + 2));
        dc->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (active && f.caret != f.anchor) {
            float ax, ay;
            l->HitTestTextPosition((UINT32)f.anchor, FALSE, &ax, &ay, &m);
            float x0 = area.left - f.scroll + std::min(ax, cx), x1 = area.left - f.scroll + std::max(ax, cx);
            fill({x0, e.y + e.h / 2 - size * .75f, x1, e.y + e.h / 2 + size * .75f}, 3, fade(pal.mark, .28f));
        }
        if (f.text.empty()) write(hint, area, size, 400, pal.faint);
        else dc->DrawTextLayout({area.left - f.scroll, area.top}, l.p, ink(pal.text));
        if (active && caret_on) {
            float x = area.left - f.scroll + spring(e.id, K_MISC, cx, 1600, 80);
            fill({x - .75f, e.y + e.h / 2 - size * .68f, x + .75f, e.y + e.h / 2 + size * .68f}, .75f, pal.mark);
        }
        dc->PopAxisAlignedClip();
    }
    layer = keep;
}
static const wchar_t FOLDER_ICON = 0xE8B7;
static void paint_sidebar() {
    F side = {INSET, INSET, SIDE, height - INSET};
    pane(side, CORNER - INSET + 3, 0, true);
    const Element& s = *ui_find(ID_SEARCH);
    paint_field(search, s, L"Search");
    icon(0xE721, s.x + 20, s.y + s.h / 2, 14, pal.soft);

    dc->PushAxisAlignedClip(box(0, LIST_TOP, SIDE, list_height), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float scroll = spring(ID_SEARCH, K_Y, list_scroll, 500, 44), left = INSET + 8, w = SIDE - INSET - 16;
    int at = -1;
    for (size_t i = 0; i < order.size(); i++) if (order[i] == selected) at = (int)i;
    // One highlight glides between the rows.
    float on = spring(ID_NEW, K_ALPHA, at >= 0), y = LIST_TOP - scroll + spring(ID_NEW, K_Y, at < 0 ? springs[ID_NEW * 8 + K_Y].x : at * (ROW + ROW_GAP), 480, 34);
    fill(box(left, y, w, ROW), 13, fade(pal.fill, 1.25f * on));
    for (const Profile& p : profiles) {
        auto it = std::find(order.begin(), order.end(), p.uid);
        bool in = it != order.end(), sel = p.uid == selected;
        int id = ID_ROW + p.uid;
        float a = spring(id, K_ALPHA, in, 500, 44);
        float ry = spring(id, K_Y, in ? (it - order.begin()) * (ROW + ROW_GAP) : springs[id * 8 + K_Y].x, 480, 38) + LIST_TOP - scroll;
        if (a < .01f || ry > list_bottom() || ry + ROW < LIST_TOP) continue;
        layer = std::clamp(a, 0.f, 1.f);
        float h = spring(id, K_HOVER, hover == id, 300, 32);
        if (!sel) fill(box(left, ry, w, ROW), 13, fade(pal.fill, .55f * h));
        icon(p.exists ? FOLDER_ICON : 0xE7BA, left + 21, ry + ROW / 2, 16, p.exists ? sel ? pal.text : pal.soft : pal.orange);
        float tag = p.stack.empty() ? 0 : text_width(p.stack, 12, 400) + 12;
        write(p.name, box(left + 42, ry, w - 52 - tag, ROW), 14, sel ? 600 : 500, pal.text);
        if (tag) write(p.stack, box(left + w - tag - 2, ry, tag - 8, ROW), 12, 400, pal.faint, RIGHT);
    }
    layer = 1;
    dc->PopAxisAlignedClip();
    if (order.empty() && !profiles.empty()) write(L"No results", box(left, LIST_TOP + 16, w, 24), 13, 400, pal.soft, CENTER);
    if (list_content > list_height) {
        float len = std::max(24.f, list_height * list_height / list_content);
        fill(box(SIDE - 6, LIST_TOP + (list_height - len) * scroll / (list_content - list_height), 3, len), 1.5f, fade(pal.text, .28f));
    }
    const Element& n = *ui_find(ID_NEW);
    Feel f = feel(n);
    fill(f.r, 13, fade(pal.fill, .55f * f.hover + .5f * f.press));
    icon(0xE710, n.x + 21, n.y + n.h / 2, 14, pal.soft);
    write(n.name, box(n.x + 42, n.y, n.w - 50, n.h), 14, 500, pal.text);
    ring(n, 13);
}
static void paint_round(const Element& e, wchar_t glyph, float size, Rgba over) {
    Feel f = feel(e);
    pane(f.r, 99, f.hover);
    touch_glow(f.r, e.h / 2, f.press);
    icon(glyph, e.x + e.w / 2, e.y + e.h / 2, size, mix(pal.text, over, f.hover));
    ring(e, e.h / 2);
}
static void paint_toggle(const Element& e, wchar_t glyph) {
    Feel f = feel(e);
    float on = spring(e.id, K_ON, e.on, 420, 24), t = std::clamp(on, 0.f, 1.f), r = e.h / 2;
    pane(f.r, 99, f.hover * .6f);
    touch_glow(f.r, r, f.press);
    // On is a white disc that springs out from the middle; off is just frosted.
    float cx = e.x + r, cy = e.y + r;
    dot(cx, cy, 23, fade(pal.fill, 1.1f));
    if (on > .01f) dot(cx, cy, 23 * std::max(0.f, .55f + .45f * on), fade(pal.disc, t));
    icon(glyph, cx, cy, 19, mix(pal.text, pal.glyph, t));
    float left = e.x + e.h + 1, w = e.w - e.h - 14;
    write(e.name, box(left, cy - 18, w, 19), 14, 600, pal.text);
    write(e.on ? L"Opens on launch" : L"Won\u2019t open", box(left, cy + 1, w, 17), 12, 400, pal.soft);
    ring(e, r);
}
static void paint_git(const Element& e) {
    Feel f = feel(e);
    pane(f.r, 26, f.hover * .4f, true);
    touch_glow(f.r, 26, f.press);
    float x = e.x + 22, end = e.y + e.h;
    write(L"Git", box(x, e.y + 16, 100, 20), 14, 600, pal.text);
    icon(0xE72C, e.x + e.w - 28, e.y + 26, 14, fade(pal.text, f.hover));
    float a = std::clamp(spring(e.id, K_ALPHA, git_known, 260, 30), 0.f, 1.f), keep = layer;
    layer *= .35f + .65f * a;
    if (git_known && !git.branch.empty()) {
        write(git.branch, box(x, end - 72, e.w - 44, 30), 22, 600, pal.text);
        dot(x + 4, end - 28, 4, git.changed ? pal.orange : pal.green);
        write(git_text(), box(x + 16, end - 38, e.w - 60, 20), 13, 400, pal.soft);
    } else {
        write(git_text(), box(x, end - 38, e.w - 44, 20), 13, 400, pal.soft);
    }
    layer = keep;
    ring(e, 26);
}
static void paint_servers(const Element& refresh, F r) {
    pane(r, 26, 0, true);
    write(L"Local servers", box(r.left + 22, r.top + 16, 160, 20), 14, 600, pal.text);
    Feel f = feel(refresh);
    fill(f.r, 18, fade(pal.fill, f.hover));
    bool near_by = mouse.x > r.left && mouse.x < r.right && mouse.y > r.top && mouse.y < r.bottom && hover;
    icon(0xE72C, refresh.x + 18, refresh.y + 18, 14, fade(pal.text, spring(refresh.id, K_MISC, near_by || focused == refresh.id, 300, 32)));
    ring(refresh, 18);
    size_t shown = 0;
    for (const Element& e : elements) {
        if (e.id < ID_SERVER) continue;
        shown++;
        bool web = e.role == Role::Button;
        float h = spring(e.id, K_HOVER, web && hover == e.id, 300, 32), cy = e.y + e.h / 2;
        fill(box(e), 12, fade(pal.fill, h));
        dot(e.x + 16, cy, 4, web ? pal.green : fade(pal.text, .45f));
        write(std::to_wstring(e.id - ID_SERVER), box(e.x + 30, e.y, 56, e.h), 14, 600, pal.text);
        write(e.value, box(e.x + 88, e.y, e.w - 120, e.h), 13, 400, pal.soft);
        if (web) icon(0xE8A7, e.x + e.w - 20, cy, 13, fade(pal.text, h));
        ring(e, 12);
    }
    float end = r.bottom - 38;
    if (servers.empty()) write(servers_known ? L"Servers you start will show up here." : L"Checking\u2026", box(r.left + 22, end, r.right - r.left - 44, 20), 13, 400, pal.soft);
    else if (shown < servers.size()) write(std::to_wstring(servers.size() - shown) + L" more", box(r.right - 130, r.top + 16, 78, 20), 12, 400, pal.faint, RIGHT);
}
// The one solid control in the window, so the eye goes there first.
static void paint_primary(const Element& e, const std::wstring& s, wchar_t glyph) {
    Feel f = feel(e);
    float keep = layer;
    if (!e.enabled) layer *= .45f;
    for (int i = 5; i > 0; i--) fill(grow({f.r.left, f.r.top + 4, f.r.right, f.r.bottom + 4}, i * 2.2f - 3), e.h / 2 + i * 2.2f - 3, {0, 0, 0, .035f});
    F r = f.r;
    float round = (r.bottom - r.top) / 2;
    fill(r, round, fade(pal.face, .90f + .10f * f.hover));
    float wave = spring(e.id, K_MISC, 1, 40, 13);
    if (wave < .98f && !pal.solid) { // A ring of light runs out from the touch.
        glow->SetCenter(press_at);
        glow->SetRadiusX(20 + wave * 260);
        glow->SetRadiusY(20 + wave * 260);
        glow->SetOpacity((1 - wave) * layer);
        fill(r, round, fade(pal.glyph, (1 - wave) * .30f));
        dc->FillRoundedRectangle({r, round, round}, glow.p);
    }
    float tw = text_width(s, 15, 600), lead = glyph ? 22.f : 0.f, left = e.x + (e.w - tw - lead) / 2;
    if (glyph) icon(glyph, left + 6, e.y + e.h / 2, 13, pal.label);
    write(s, box(left + lead, e.y, tw + 4, e.h), 15, 600, pal.label);
    layer = keep;
    ring(e, e.h / 2);
}
static void paint_detail(Profile& p) {
    // On a new selection the words change with a short slide; the glass itself stays put.
    float swap = std::clamp(spring(ID_NAME, K_Y, 1, 300, 30), 0.f, 1.f);
    layer = swap;
    dc->SetTransform(D2D1::Matrix3x2F::Translation((1 - swap) * 14, 0));
    paint_field(title, *ui_find(ID_NAME), L"Project name");
    const Element& d = *ui_find(ID_FOLDER);
    float h = spring(d.id, K_HOVER, hover == d.id, 300, 32);
    fill(box(d), 9, fade(pal.fill, h));
    write(short_path(p.root, d.w - 14, 13), box(d.x + 8, d.y, d.w - 10, d.h), 13, 400, p.exists ? mix(pal.soft, pal.text, h) : pal.orange);
    if (!p.stack.empty()) write(p.stack, box(d.x + d.w + 6, d.y, 120, d.h), 13, 600, pal.soft);
    ring(d, 9);
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    layer = 1;
    paint_round(*ui_find(ID_REMOVE), 0xE74D, 16, pal.red);
    paint_primary(*ui_find(ID_LAUNCH), L"Launch", 0xF5B0);
    static const wchar_t glyphs[] = {0xE943, 0xE756, 0xE8B7};
    for (int i = 0; i < 3; i++) paint_toggle(*ui_find(ID_EDITOR + i), glyphs[i]);
    const Element& c = *ui_find(ID_COMMAND);
    paint_field(command, c, p.mask & OPEN_TERMINAL ? L"Start command, like npm run dev (optional)" : L"Turn on Terminal to add a start command");
    dot(c.x + 30, c.y + 26, 15, fade(pal.fill, 1.1f));
    icon(0xE76C, c.x + 31, c.y + 26, 11, fade(pal.text, c.enabled ? 1 : .5f));
    if (!command.text.empty()) write(c.enabled ? L"Runs on launch" : L"Terminal is off", box(c.x + c.w - 130, c.y, 112, c.h), 12, 400, pal.soft, RIGHT);
    const Element& g = *ui_find(ID_GIT);
    paint_git(g);
    paint_servers(*ui_find(ID_SERVERS), box(g.x + g.w + 12, g.y, g.w, g.h));
}
static void paragraph(const std::wstring& text, F r, float size, Rgba c) {
    Com<IDWriteTextLayout> l;
    measure(text, size, 400, l.put());
    if (!l) return;
    l->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    l->SetMaxWidth(r.right - r.left);
    l->SetMaxHeight(r.bottom - r.top);
    dc->DrawTextLayout({r.left, r.top}, l.p, ink(c));
}
static void paint_settings() {
    const Element &first = *ui_find(ID_SET_STARTUP), &last = *ui_find(ID_SET_UPDATE);
    write(L"Settings", box(first.x, 62, 200, 60), 30, 650, pal.text);
    write(L"Version " DEVRELAY_VERSION, box(first.x + text_width(L"Settings", 30, 650) + 14, 68, 160, 60), 12, 400, pal.soft);
    paint_primary(*ui_find(ID_DONE), L"Done", 0);
    pane({first.x, first.y, first.x + first.w, last.y + last.h}, 26, 0, true);
    static const wchar_t glyphs[] = {0xE7E8, 0xE765, 0xE73F, 0xE8B7, 0xE756, 0xE895};
    for (int i = 0; i < 6; i++) {
        const Element& e = *ui_find(ID_SET_STARTUP + i);
        Feel f = feel(e);
        float cy = e.y + e.h / 2, right = e.x + e.w - 22;
        fill(grow(box(e), -5), 21, fade(pal.fill, .55f * f.hover + .5f * f.press));
        if (i) fill(box(e.x + 60, e.y, e.w - 82, 1), 0, fade(pal.fill, .9f));
        icon(glyphs[i], e.x + 34, cy, 18, pal.text);
        write(e.name, box(e.x + 62, cy - 20, e.w - 240, 20), 14, 600, pal.text);
        write(e.value, box(e.x + 62, cy + 1, e.w - (e.id == ID_SET_KEY ? 240 : 140), 18), 12, 400, pal.soft);
        if (e.id == ID_SET_KEY) {
            std::wstring keys = recording ? L"Press keys\u2026" : hotkey_name.empty() ? L"Not set" : hotkey_name;
            float tw = text_width(keys, 13, 600) + 28;
            F r = box(right - tw, cy - 16, tw, 32);
            fill(r, 16, fade(pal.fill, 1.2f));
            if (recording) line(r, 16, pal.mark, 1.5f);
            write(keys, r, 13, 600, pal.text, CENTER);
        } else {
            float on = spring(e.id, K_ON, e.on, 420, 28), t = std::clamp(on, 0.f, 1.f);
            F r = box(right - 46, cy - 14, 46, 28);
            fill(r, 14, mix(fade(pal.fill, 1.5f), pal.green, t));
            if (pal.solid) line(r, 14, pal.text);
            dot(r.left + 14 + 18 * on, cy, 11, pal.solid && !e.on ? pal.text : Rgba{1, 1, 1, 1});
        }
        ring(e, 24);
    }
}
static void paint_empty() {
    const Element& t = *ui_find(ID_WELCOME);
    write(t.name, box(t.x, t.y, t.w, 40), 30, 650, pal.text, CENTER);
    write(t.value, box(t.x, t.y + 46, t.w, 24), 14, 400, pal.soft, CENTER);
    static const wchar_t glyphs[] = {0xE8B7, 0xE943, 0xF5B0};
    for (int i = 0; i < 3; i++) {
        const Element& e = *ui_find(ID_STEP + i);
        pane(box(e), 22, 0, true);
        icon(glyphs[i], e.x + 27, e.y + 27, 17, pal.text);
        write(e.name, box(e.x + 18, e.y + 44, e.w - 28, 20), 14, 600, pal.text);
        paragraph(e.value, box(e.x + 18, e.y + 67, e.w - 32, 40), 12, pal.soft);
    }
    const Element& b = *ui_find(ID_EMPTY_NEW);
    paint_primary(b, L"Choose a folder", 0);
    write(L"or drop a folder anywhere in this window", box(t.x, b.y + 56, t.w, 20), 12, 400, pal.soft, CENTER);
}
// Buttons without words, and actions that are not obvious, explain themselves when you rest on them.
static std::wstring tip_text(int id) {
    if (id >= ID_SERVER) return L"Open in your browser";
    switch (id) {
    case ID_REMOVE: return L"Remove from this list. Your files stay.";
    case ID_FOLDER: return L"Choose another folder";
    case ID_LAUNCH: return L"Open everything that is turned on (Ctrl+Enter)";
    case ID_GIT: case ID_SERVERS: return L"Check again";
    case ID_MINIMIZE: return L"Minimize";
    case ID_UPDATE: return L"Open the download page on GitHub";
    case ID_GEAR: return L"Settings (Ctrl+comma)";
    case ID_CLOSE: return L"Hide. DevRelay stays ready near the clock.";
    case ID_NEW: return L"Choose a project folder (Ctrl+N)";
    }
    return L"";
}
static void paint_tip() {
    static std::wstring text;
    static F r;
    const Element* e = tip_for && (tip_for == hover || (focus_ring && tip_for == focused)) ? ui_find(tip_for) : nullptr;
    if (e && !tip_text(e->id).empty()) {
        text = tip_text(e->id);
        float w = text_width(text, 12, 500) + 24, x = std::clamp(e->x + e->w / 2 - w / 2, 12.f, std::max(12.f, width - w - 12));
        float y = e->y + e->h + 8;
        if (y + 28 > height - 10) y = e->y - 36;
        r = box(x, y, w, 28);
    } else e = nullptr;
    float t = std::clamp(spring(ID_TIP, K_ALPHA, e != nullptr, 500, 44), 0.f, 1.f);
    if (t < .01f) return;
    layer = t;
    for (int i = 4; i > 0; i--) fill(grow({r.left, r.top + 3, r.right, r.bottom + 3}, i * 2.f), 14 + i * 2.f, {0, 0, 0, .035f});
    fill(r, 14, pal.popup);
    if (pal.solid) line(r, 14, pal.text);
    write(text, r, 12, 500, pal.text, CENTER);
    layer = 1;
}
static void paint_toast() {
    float t = spring(ID_STATUS, K_ALPHA, toast.shown, 360, 25);
    static Element last, undo;
    static bool with_undo;
    if (const Element* e = ui_find(ID_STATUS)) {
        last = *e;
        with_undo = toast.undo;
        if (const Element* u = ui_find(ID_UNDO)) undo = *u;
    }
    if (t < .01f) return;
    layer = std::clamp(t, 0.f, 1.f);
    float grown = .86f + .14f * t;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(grown, grown, {last.x + last.w / 2, last.y + last.h}) * D2D1::Matrix3x2F::Translation(0, (1 - t) * 22));
    F r = box(last);
    for (int i = 6; i > 0; i--) fill(grow({r.left, r.top + 5, r.right, r.bottom + 5}, i * 2.4f), last.h / 2 + i * 2.4f, {0, 0, 0, .04f});
    fill(r, last.h / 2, pal.popup);
    if (!pal.solid) rim_light(r, last.h / 2, .5f);
    else line(r, last.h / 2, pal.text);
    write(last.name, box(last.x + 22, last.y, last.w - 40 - (with_undo ? 62 : 0), last.h), 13, 500, pal.text);
    if (with_undo) {
        Feel f = feel(undo);
        fill(f.r, 16, fade(pal.fill, 1 + .8f * f.hover));
        write(L"Undo", box(undo), 13, 600, pal.text, CENTER);
        ring(undo, 16);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    layer = 1;
}
static void paint_caption() {
    for (int id : {ID_GEAR, ID_MINIMIZE, ID_CLOSE}) {
        const Element& e = *ui_find(id);
        Feel f = feel(e);
        fill(f.r, 15, fade(pal.fill, .7f + f.hover));
        icon(id == ID_CLOSE ? 0xE8BB : id == ID_GEAR ? 0xE713 : 0xE921, e.x + 15, e.y + 15, id == ID_GEAR ? 13.f : 9.f, mix(pal.soft, pal.text, f.hover));
        ring(e, 15);
    }
    if (const Element* e = ui_find(ID_UPDATE)) {
        Feel f = feel(*e);
        fill(f.r, 15, fade(pal.disc, .9f + .1f * f.hover));
        icon(0xE896, e->x + 18, e->y + 15, 12, pal.glyph);
        write(e->name, box(e->x + 33, e->y, e->w - 36, e->h), 13, 600, pal.glyph);
        ring(*e, 15);
    } else if (!hotkey_name.empty()) write(L"Press " + hotkey_name + L" to show or hide", box(SIDE + 28, 18, 320, 30), 12, 400, pal.faint);
}
static bool closing;
static void finish_hiding() {
    closing = visible = moving = false;
    shadow_hide();
    ShowWindow(window, SW_HIDE);
}
static void frame() {
    if (!dc && !make_graphics()) { dirty = false; return; }
    static LARGE_INTEGER rate, last;
    LARGE_INTEGER now;
    if (!rate.QuadPart) QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&now);
    float dt = (float)(now.QuadPart - last.QuadPart) / rate.QuadPart;
    last = now;
    frame_dt = moving ? std::min(dt, .04f) : 1 / 120.f; // The first frame after a rest starts gently.
    moving = dirty = false;
    if (stale) layout();
    day = std::clamp(spring(ID_MINIMIZE, K_ALPHA, bright, 90, 20), 0.f, 1.f);
    blend_palette();
    if (glass_stale) {
        glass_stale = false;
        if (!pal.solid && !picture.px.empty()) glass_make(dc.p, picture, window, bright, glass);
    }
    if (glass.steps) { glass_fade(dc.p, glass); moving = true; }
    dc->SetTarget(target.p);
    dc->SetDpi(96 * scale, 96 * scale);
    // Opening and closing: the whole panel scales and fades in the compositor.
    float open = spring(ID_CLOSE, K_ALPHA, !closing, closing ? 900.f : 330.f, closing ? 60.f : 25.f), solid = std::clamp(open, 0.f, 1.f), size = .93f + .07f * open;
    group->SetOpacity(solid);
    visual->SetTransform(D2D1::Matrix3x2F::Scale(size, size, {width * scale / 2, height * scale / 2}));
    comp->Commit();
    shadow_place(window, scale, CORNER, solid);
    float lx = spring(ID_CLOSE, K_MISC, hover || mouse.x > 0 ? (mouse.x / width - .5f) * .7f : 0, 60, 16);
    light = {-.62f + lx, -.78f};
    dc->BeginDraw();
    dc->Clear({0, 0, 0, 0});
    layer = 1;
    F all = {0, 0, width, height};
    if (pal.solid || !glass.base) {
        fill(all, CORNER, pal.base);
        line(all, CORNER, fade(pal.text, .3f));
    } else {
        aim(glass.base, all, 1);
        dc->FillRoundedRectangle({all, CORNER, CORNER}, glass.base);
        rim_light(all, CORNER, .60f + .35f * day, 1.2f);
    }
    paint_sidebar();
    if (settings_open) paint_settings();
    else if (Profile* p = current()) paint_detail(*p);
    else paint_empty();
    layer = 1;
    paint_caption();
    paint_toast();
    paint_tip();
    HRESULT hr = dc->EndDraw();
    if (SUCCEEDED(hr)) hr = chain->Present(1, 0);
    if (hr == D2DERR_RECREATE_TARGET || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { drop_graphics(); dirty = true; }
    if (closing && open < .01f) finish_hiding();
}

// ---- Behaviour ----

static void say(const std::wstring& s, bool undo = false) {
    toast = {s, undo, true};
    if (!undo) removed = {};
    spring_from(ID_STATUS, K_ALPHA, 0);
    SetTimer(window, T_TOAST, undo ? 12000 : 4500, nullptr);
    access_announce(window, s);
    touch();
}
// ---- Shortcut ----

struct Shortcut { UINT mods, key; };
static Shortcut shortcut;
static std::wstring shortcut_text(Shortcut k) {
    std::wstring s;
    if (k.mods & MOD_WIN) s += L"Win+";
    if (k.mods & MOD_CONTROL) s += L"Ctrl+";
    if (k.mods & MOD_ALT) s += L"Alt+";
    if (k.mods & MOD_SHIFT) s += L"Shift+";
    if (k.key == VK_SPACE) return s + L"Space";
    if ((k.key >= '0' && k.key <= '9') || (k.key >= 'A' && k.key <= 'Z')) return s + (wchar_t)k.key;
    wchar_t name[40] = L"";
    UINT scan = MapVirtualKeyW(k.key, MAPVK_VK_TO_VSC_EX);
    GetKeyNameTextW((scan & 0xFF) << 16 | (scan & 0xFF00 ? 1 << 24 : 0), name, ARRAYSIZE(name));
    return s + (*name ? name : (L"Key " + std::to_wstring(k.key)).c_str());
}
static bool use_shortcut(Shortcut k) {
    UnregisterHotKey(window, 1);
    if (!RegisterHotKey(window, 1, k.mods | MOD_NOREPEAT, k.key)) return false;
    shortcut = k;
    hotkey_name = shortcut_text(k);
    return true;
}
static void tray_tip() {
    std::wstring tip = L"DevRelay" + (hotkey_name.empty() ? L"" : L" (" + hotkey_name + L")");
    wcsncpy_s(tray.szTip, tip.c_str(), _TRUNCATE);
}
// The user's own shortcut, or the first of these that no other app has taken.
static void take_hotkey() {
    Shortcut own = {(UINT)option_read(L"shortcut-modifiers", 0), (UINT)option_read(L"shortcut-key", 0)};
    if (own.key && use_shortcut(own)) return;
    for (Shortcut k : {Shortcut{MOD_CONTROL | MOD_ALT, VK_SPACE}, Shortcut{MOD_CONTROL | MOD_ALT, 'R'}, Shortcut{MOD_CONTROL | MOD_SHIFT, VK_SPACE}})
        if (use_shortcut(k)) return;
}
static void stop_recording() {
    if (!recording) return;
    recording = false;
    if (shortcut.key) use_shortcut(shortcut);
    else take_hotkey();
    touch();
}
static void record_key(UINT key) {
    if (key == VK_ESCAPE) { stop_recording(); return; }
    for (UINT k : {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN, VK_CAPITAL, VK_NUMLOCK, VK_PROCESSKEY}) if (key == k) return;
    auto down = [](int k) { return GetKeyState(k) < 0; };
    Shortcut k = {(down(VK_CONTROL) ? MOD_CONTROL : 0u) | (down(VK_MENU) ? MOD_ALT : 0u) | (down(VK_SHIFT) ? MOD_SHIFT : 0u) | (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0u), key};
    swallow_char = true;
    // Ctrl+C and the like would stop working in every other app.
    bool safe = k.mods & (MOD_ALT | MOD_WIN) || (k.mods & MOD_CONTROL && k.mods & MOD_SHIFT);
    if (!safe || (key == VK_F4 && k.mods & MOD_ALT) || key == VK_TAB) { say(L"Include Alt, Win or Ctrl+Shift, such as Ctrl+Alt+D."); return; }
    Shortcut old = shortcut;
    if (!use_shortcut(k)) { shortcut = old; say(L"Another app already uses " + shortcut_text(k) + L". Try different keys."); return; }
    recording = false;
    tray_tip();
    if (tray_added) Shell_NotifyIconW(NIM_MODIFY, &tray);
    bool saved = option_write(L"shortcut-modifiers", (int)k.mods) && option_write(L"shortcut-key", (int)k.key);
    say(saved ? L"The shortcut is now " + hotkey_name + L"." : L"Could not save the shortcut.");
}
static void read_links() { for (int i = 0; i < 3; i++) links[i] = link_state((Link)i); }
static void open_settings(bool open) {
    if (open == settings_open) return;
    stop_recording();
    if (open) read_links();
    settings_open = open;
    if (open || !ui_find(focused)) ui_set_focus(open ? ID_SET_STARTUP : ID_SEARCH);
    touch();
    access_layout_changed(window);
}

static void refilter() {
    struct Ranked { int uid, score; };
    std::vector<Ranked> hits;
    std::wstring q = lower(search.text);
    q.erase(0, std::min(q.find_first_not_of(L' '), q.size()));
    while (!q.empty() && q.back() == L' ') q.pop_back();
    for (const Profile& p : profiles) {
        int score = search_score(p, q);
        if (score >= 0) hits.push_back({p.uid, score});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Ranked& a, const Ranked& b) { return a.score > b.score; });
    order.clear();
    for (const Ranked& h : hits) order.push_back(h.uid);
    touch();
}
static void refresh_git() {
    Profile* p = current();
    git_known = false;
    git_revision++;
    touch();
    if (!p || !p->exists) { git_known = true; git = {}; return; }
    if (git_busy) return; // The running query starts the next one when it ends.
    git_busy = true;
    git_start(window, *p, git_revision);
}
static void refresh_servers() {
    if (servers_busy) return;
    servers_busy = true;
    servers_start(window);
}
static std::wstring trimmed(std::wstring s) {
    s.erase(0, std::min(s.find_first_not_of(L' '), s.size()));
    while (!s.empty() && s.back() == L' ') s.pop_back();
    return s;
}
// Edits save themselves. An empty name is never saved; leaving the field brings the old one back.
static void flush(bool leaving = false) {
    KillTimer(window, T_SAVE);
    Profile* p = current();
    if (p && saving) {
        Profile next = *p;
        if (!trimmed(title.text).empty()) next.name = trimmed(title.text);
        next.command = command.text;
        if (store_save(next)) { *p = next; touch(); }
        else say(L"Could not save. Check access to the profile folder.");
        saving = false;
    }
    if (p && leaving && trimmed(title.text).empty()) { title.text = p->name; title.caret = title.anchor = title.text.size(); touch(); }
}
static void reveal(int uid) {
    for (size_t i = 0; i < order.size(); i++) {
        if (order[i] != uid) continue;
        float top = i * (ROW + ROW_GAP);
        list_scroll = std::clamp(list_scroll, std::max(0.f, top + ROW - (list_bottom() - LIST_TOP)), top);
    }
}
static void select(int uid) {
    flush(true);
    open_settings(false);
    if (uid == selected && current()) return;
    selected = uid;
    Profile* p = current();
    title.text = p ? p->name : L"";
    command.text = p ? p->command : L"";
    for (Field* f : {&title, &command}) f->caret = f->anchor = f->text.size(), f->scroll = 0;
    if (p) inspect_folder(*p);
    spring_from(ID_NAME, K_Y, 0);
    git = {};
    reveal(uid);
    refresh_git();
    access_layout_changed(window);
}
static void move_selection(int by) {
    if (order.empty()) return;
    int at = by > 0 ? -1 : (int)order.size();
    for (size_t i = 0; i < order.size(); i++) if (order[i] == selected) at = (int)i;
    select(order[std::clamp(at + by, 0, (int)order.size() - 1)]);
}
void ui_set_focus(int id) {
    if (id == focused) return;
    if (focused == ID_NAME || focused == ID_COMMAND) flush(true);
    focused = id;
    caret_on = true;
    if (Field* f = field(id)) f->anchor = 0, f->caret = f->text.size();
    access_focus_changed(window, id);
    touch();
}
static void changed(Field& f) {
    caret_on = true;
    SetTimer(window, T_CARET, GetCaretBlinkTime() == INFINITE ? 1u << 30 : GetCaretBlinkTime(), nullptr);
    if (f.id == ID_SEARCH) {
        list_scroll = 0;
        refilter();
        if (!order.empty() && (!search.text.empty() || !current())) select(order[0]);
    } else {
        saving = true;
        SetTimer(window, T_SAVE, 500, nullptr);
    }
    touch();
}
static void replace_selection(Field& f, std::wstring s) {
    std::replace_if(s.begin(), s.end(), [](wchar_t c) { return c < 32; }, L' ');
    size_t a = std::min(f.caret, f.anchor), b = std::max(f.caret, f.anchor), room = f.limit - (f.text.size() - (b - a));
    if (s.size() > room) s.resize(room && IS_HIGH_SURROGATE(s[room - 1]) ? room - 1 : room);
    f.text.replace(a, b - a, s);
    f.caret = f.anchor = a + s.size();
    changed(f);
}
bool ui_set_text(int id, const std::wstring& s) {
    Field* f = field(id);
    const Element* e = ui_find(id);
    if (!f || !e || !e->enabled || s.size() > f->limit) return false;
    f->anchor = 0;
    f->caret = f->text.size();
    replace_selection(*f, s);
    return true;
}
static void add_folder(const std::wstring& raw) {
    std::wstring path = tidy_folder(raw);
    if (!local_folder(path)) { say(L"Choose a folder on a local drive."); return; }
    search.text.clear();
    search.caret = search.anchor = 0;
    for (Profile& p : profiles) {
        if (lower(p.root) != lower(path)) continue;
        int uid = p.uid;
        refilter();
        select(uid);
        say(p.name + L" is already here.");
        return;
    }
    Profile p;
    p.root = path;
    size_t cut = path.rfind(L'\\');
    p.name = cut + 1 < path.size() ? path.substr(cut + 1) : path;
    if (!store_save(p)) { say(L"Could not save. Check access to the profile folder."); return; }
    profiles.insert(profiles.begin(), p);
    spring_from(ID_ROW + p.uid, K_ALPHA, 0);
    springs[(ID_ROW + p.uid) * 8 + K_Y] = {};
    refilter();
    select(p.uid);
    say(L"Added " + p.name + L". Press Launch to open it.");
}
static void remove_current() {
    Profile* p = current();
    if (!p) return;
    flush(true);
    if (!store_remove(*p)) { say(L"Could not remove the project."); return; }
    Profile gone = *p;
    size_t at = std::find(order.begin(), order.end(), selected) - order.begin();
    profiles.erase(profiles.begin() + (p - profiles.data()));
    refilter();
    selected = 0;
    select(order.empty() ? 0 : order[std::min(at, order.size() - 1)]);
    say(L"Removed " + gone.name + L". Its files are untouched.", true);
    removed = gone;
}
static void hide();
static void show();
static void launch() {
    flush(true);
    Profile* p = current();
    if (!p) return;
    inspect_folder(*p);
    if (!p->exists) { if (!visible) show(); say(L"Folder not found. Choose it again."); return; }
    spring_from(ID_LAUNCH, K_MISC, 0);
    AllowSetForegroundWindow(ASFW_ANY);
    LaunchResult r = launch_profile(*p, window);
    store_touch(*p);
    std::wstring s = r.opened ? L"Opened " + p->name + L"." : L"Nothing could be opened.";
    if (r.failed && p->mask & OPEN_EDITOR) s += L" No code editor was found.";
    if (r.opened && !r.failed && (hide_after || !visible)) {
        access_announce(window, s);
        hide();
        return;
    }
    if (!visible) show();
    say(s);
}
static void hide() {
    if (!visible || closing) return;
    stop_recording();
    flush(true);
    hover = pressed = 0;
    if (tray_added && store_first(L"hide-hint-shown")) {
        // Closing only hides the panel. Say so once, or it looks as if it is gone.
        tray.uFlags |= NIF_INFO;
        wcsncpy_s(tray.szInfoTitle, L"DevRelay is still running", _TRUNCATE);
        std::wstring s = (hotkey_name.empty() ? L"Click" : L"Press " + hotkey_name + L" or click") + std::wstring(L" this icon to bring it back. To quit, right-click the icon and choose Exit.");
        wcsncpy_s(tray.szInfo, s.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &tray);
        tray.uFlags &= ~NIF_INFO;
    }
    if (!motion || IsIconic(window)) { finish_hiding(); return; }
    closing = dirty = true;
}
static void show() {
    if (closing) { closing = false; dirty = true; }
    if (!visible) {
        // Recently used projects move up only while the panel is closed.
        std::stable_sort(profiles.begin(), profiles.end(), [](const Profile& a, const Profile& b) {
            auto when = [](const Profile& p) {
                WIN32_FILE_ATTRIBUTE_DATA d = {};
                GetFileAttributesExW(p.file.c_str(), GetFileExInfoStandard, &d);
                return (ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
            };
            return when(a) > when(b);
        });
        for (Profile& p : profiles) inspect_folder(p);
        search.text.clear();
        search.caret = search.anchor = 0;
        list_scroll = 0;
        refilter();
        if (!current()) select(order.empty() ? 0 : order[0]);
        ui_set_focus(ID_SEARCH);
        focus_ring = false;
        spring_from(ID_CLOSE, K_ALPHA, 0);
        visible = true;
        glass_free(glass); // Start from the new picture, without a fade from the old one.
        glass_stale = true;
        if (!pal.solid) picture = look_now(window);
        quiet = 0;
        match_surroundings();
        spring_from(ID_MINIMIZE, K_ALPHA, bright);
        frame(); // Have the first picture ready before the window appears.
    }
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window);
    refresh_git();
    refresh_servers();
    look_soon(300);
}
// What the devrelay command, the folder menu or a second DevRelay.exe asked for.
static void check_update(bool asked) {
    static ULONGLONG last;
    if (!asked && (!updates || (update_known && GetTickCount64() - last < 24ull * 3600 * 1000))) return;
    last = GetTickCount64();
    asked_update = asked;
    update_start(window);
}
static void open_target(const std::wstring& target) {
    size_t cut = target.find(L'\n');
    if (target.empty() || cut == std::wstring::npos) {
        show();
        open_settings(false);
        if (!target.empty()) add_folder(target);
        return;
    }
    std::wstring name = trimmed(target.substr(0, cut)), folder = target.substr(cut + 1), q = lower(name);
    int found = 0, count = 0;
    for (const Profile& p : profiles) {
        if (lower(p.name) == q) { found = p.uid; count = 1; break; }
        if (search_score(p, q) > 400) { found = p.uid; count++; } // The words appear in the name.
    }
    if (count == 1) { select(found); launch(); return; }
    show();
    if (!count && local_folder(folder)) { add_folder(folder); return; }
    ui_set_text(ID_SEARCH, name);
    say(count ? L"Several projects match. Choose one and press Enter." : L"No project is called \u201c" + name + L"\u201d.");
}
static void toggle_link(int id, Link k) {
    int i = (int)k;
    read_links();
    if (links[i] == LinkState::Blocked) { ShellExecuteW(window, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL); touch(); return; }
    bool on = links[i] != LinkState::On, ok = link_set(k, on);
    read_links();
    access_toggled(window, id, links[i] == LinkState::On);
    touch();
    if (!ok) say(L"Windows did not allow this change.");
    else if (on && k == Link::Command) say(L"Open a terminal and type: devrelay");
}
static void activate(int id) {
    const Element* e = ui_find(id);
    if (!e) return;
    if (!e->enabled) { MessageBeep(MB_OK); return; }
    Profile* p = current();
    if (id >= ID_SERVER) {
        if (e->role != Role::Button) return;
        std::wstring url = L"http://localhost:" + std::to_wstring(id - ID_SERVER);
        ShellExecuteW(window, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (id >= ID_ROW) { select(id - ID_ROW); return; }
    switch (id) {
    case ID_NEW: case ID_EMPTY_NEW: {
        std::wstring path = pick_folder(window);
        if (!path.empty()) add_folder(path);
        break;
    }
    case ID_FOLDER: {
        std::wstring path = tidy_folder(pick_folder(window));
        p = current();
        if (path.empty() || !p) break;
        if (!local_folder(path)) { say(L"Choose a folder on a local drive."); break; }
        flush(true);
        Profile next = *p;
        next.root = path;
        if (!store_save(next)) { say(L"Could not save. Check access to the profile folder."); break; }
        inspect_folder(next);
        *p = next;
        refilter();
        refresh_git();
        break;
    }
    case ID_EDITOR: case ID_TERMINAL: case ID_EXPLORER: {
        flush();
        Profile next = *p;
        next.mask ^= 1u << (id - ID_EDITOR);
        if (!next.mask) { say(L"Keep at least one app turned on."); break; }
        if (!store_save(next)) { say(L"Could not save. Check access to the profile folder."); break; }
        *p = next;
        access_toggled(window, id, p->mask >> (id - ID_EDITOR) & 1);
        touch();
        break;
    }
    case ID_GEAR: open_settings(!settings_open); break;
    case ID_DONE: open_settings(false); break;
    case ID_SET_STARTUP: toggle_link(id, Link::Startup); break;
    case ID_SET_MENU: toggle_link(id, Link::FolderMenu); break;
    case ID_SET_COMMAND: toggle_link(id, Link::Command); break;
    case ID_SET_HIDE:
        if (!option_write(L"hide-after-launch", !hide_after)) { say(L"Could not save. Check access to the profile folder."); break; }
        hide_after = !hide_after;
        access_toggled(window, id, hide_after);
        touch();
        break;
    case ID_UPDATE: ShellExecuteW(window, L"open", DEVRELAY_RELEASES, nullptr, nullptr, SW_SHOWNORMAL); break;
    case ID_SET_UPDATE:
        if (!option_write(L"check-updates", !updates)) { say(L"Could not save. Check access to the profile folder."); break; }
        updates = !updates;
        if (updates) check_update(true);
        else new_version.clear();
        access_toggled(window, id, updates);
        touch();
        break;
    case ID_SET_KEY:
        if (recording) { stop_recording(); break; }
        recording = true;
        UnregisterHotKey(window, 1); // So the present keys can be pressed too.
        ui_set_focus(id);
        touch();
        break;
    case ID_GIT: refresh_git(); break;
    case ID_SERVERS: refresh_servers(); break;
    case ID_LAUNCH: launch(); break;
    case ID_REMOVE: remove_current(); break;
    case ID_UNDO:
        if (removed.file.empty()) break;
        if (!store_save(removed)) { say(L"Could not bring the project back."); break; }
        profiles.insert(profiles.begin(), removed);
        refilter();
        select(removed.uid);
        say(L"Brought back " + current()->name + L".");
        break;
    case ID_MINIMIZE: flush(true); shadow_hide(); ShowWindow(window, SW_MINIMIZE); break;
    case ID_CLOSE: hide(); break;
    default: if (e->role == Role::Edit) ui_set_focus(id);
    }
}
static void focus_next(int by) {
    std::vector<int> stops;
    for (const Element& e : ui_elements()) if (e.focusable && e.enabled) stops.push_back(e.id);
    if (stops.empty()) return;
    int n = (int)stops.size(), at = (int)(std::find(stops.begin(), stops.end(), focused) - stops.begin());
    if (at == n) at = by > 0 ? -1 : 0;
    focus_ring = true;
    ui_set_focus(stops[(at + by + n) % n]);
}

// ---- Text editing ----

static size_t step_text(const std::wstring& s, size_t at, int by, bool word) {
    auto one = [&](size_t i) -> size_t {
        if (by < 0) return i == 0 ? 0 : i - (i > 1 && IS_LOW_SURROGATE(s[i - 1]) && IS_HIGH_SURROGATE(s[i - 2]) ? 2 : 1);
        return i >= s.size() ? s.size() : i + (i + 1 < s.size() && IS_HIGH_SURROGATE(s[i]) && IS_LOW_SURROGATE(s[i + 1]) ? 2 : 1);
    };
    if (!word) return one(at);
    auto blank = [&](size_t i) { return by < 0 ? s[i - 1] == L' ' : s[i] == L' '; };
    auto end = [&](size_t i) { return by < 0 ? i == 0 : i >= s.size(); };
    if (by < 0) { while (!end(at) && blank(at)) at = one(at); while (!end(at) && !blank(at)) at = one(at); }
    else { while (!end(at) && !blank(at)) at = one(at); while (!end(at) && blank(at)) at = one(at); }
    return at;
}
static size_t text_at(const Field& f, float x) {
    const Element* e = ui_find(f.id);
    Com<IDWriteTextLayout> l;
    measure(f.text, field_size(f), field_weight(f), l.put());
    if (!e || !l) return 0;
    BOOL trailing, inside;
    DWRITE_HIT_TEST_METRICS m;
    l->HitTestPoint(x - field_area(f, *e).left + f.scroll, 5, &trailing, &inside, &m);
    return std::min<size_t>(m.textPosition + (trailing ? m.length : 0), f.text.size());
}
static void copy_selection(const Field& f) {
    size_t a = std::min(f.caret, f.anchor), n = std::max(f.caret, f.anchor) - a;
    if (!n || !OpenClipboard(window)) return;
    EmptyClipboard();
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (n + 1) * sizeof(wchar_t))) {
        wchar_t* p = (wchar_t*)GlobalLock(g);
        memcpy(p, f.text.data() + a, n * sizeof(wchar_t));
        p[n] = 0;
        GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
}
static std::wstring clipboard() {
    std::wstring s;
    if (!OpenClipboard(window)) return s;
    if (HANDLE g = GetClipboardData(CF_UNICODETEXT)) {
        size_t cap = GlobalSize(g) / sizeof(wchar_t);
        if (const wchar_t* p = (const wchar_t*)GlobalLock(g)) { s.assign(p, wcsnlen(p, std::min<size_t>(cap, 4096))); GlobalUnlock(g); }
    }
    CloseClipboard();
    return s;
}
static bool edit_key(Field& f, WPARAM key, bool ctrl, bool shift) {
    auto go = [&](size_t to) { f.caret = to; if (!shift) f.anchor = to; caret_on = true; touch(); return true; };
    bool range = f.caret != f.anchor;
    switch (key) {
    case VK_LEFT: return go(range && !shift ? std::min(f.caret, f.anchor) : step_text(f.text, f.caret, -1, ctrl));
    case VK_RIGHT: return go(range && !shift ? std::max(f.caret, f.anchor) : step_text(f.text, f.caret, 1, ctrl));
    case VK_HOME: return go(0);
    case VK_END: return go(f.text.size());
    case VK_BACK: case VK_DELETE:
        if (!range) f.anchor = step_text(f.text, f.caret, key == VK_BACK ? -1 : 1, ctrl);
        if (f.caret != f.anchor) replace_selection(f, L"");
        return true;
    }
    if (!ctrl) return false;
    switch (key) {
    case 'A': f.anchor = 0; f.caret = f.text.size(); touch(); return true;
    case 'C': copy_selection(f); return true;
    case 'X': copy_selection(f); if (range) replace_selection(f, L""); return true;
    case 'V': replace_selection(f, clipboard()); return true;
    }
    return false;
}
static void key_down(WPARAM key) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (alt) return;
    if (ctrl && key == VK_OEM_COMMA) { open_settings(!settings_open); return; }
    Field* f = field(focused);
    if (f && edit_key(*f, key, ctrl, shift)) return;
    const Element* e = ui_find(focused);
    switch (key) {
    case VK_TAB:
        focus_next(shift ? -1 : 1);
        tip_for = 0;
        SetTimer(window, T_TIP, 550, nullptr);
        return;
    case VK_UP: move_selection(-1); return;
    case VK_DOWN: move_selection(1); return;
    case VK_ESCAPE:
        if (settings_open) { open_settings(false); return; }
        if (focused == ID_NAME || focused == ID_COMMAND) ui_set_focus(ID_SEARCH);
        else if (!search.text.empty()) ui_set_text(ID_SEARCH, L"");
        else hide();
        return;
    case VK_RETURN:
        if (ctrl || focused == ID_SEARCH || !e) { if (current() && !order.empty()) launch(); }
        else if (f) ui_set_focus(ID_SEARCH);
        else activate(focused);
        return;
    case VK_SPACE: if (!f && e) activate(focused); return;
    }
    if (!ctrl) return;
    if (key == 'N') activate(ID_NEW);
    if (key == 'F') { ui_set_focus(ID_SEARCH); search.anchor = 0; search.caret = search.text.size(); }
}

// ---- Window ----

static void set_size() {
    UINT w, h;
    client_pixels(w, h);
    width = w / scale;
    height = h / scale;
    touch();
    if (!chain) return;
    dc->SetTarget(nullptr);
    target.reset();
    if (FAILED(chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0)) || !bind_target()) drop_graphics();
    if (visible) frame();
}
static void add_tray() {
    tray.cbSize = sizeof(tray);
    tray.hWnd = window;
    tray.uID = 1;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = WM_RELAY_TRAY;
    if (!tray.hIcon) tray.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!tray.hIcon) tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    tray_tip();
    tray_added = Shell_NotifyIconW(NIM_ADD, &tray);
}
static void tray_menu() {
    POINT p;
    GetCursorPos(&p);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, M_OPEN, L"Open DevRelay");
    AppendMenuW(menu, MF_STRING, M_SETTINGS, L"Settings");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, M_EXIT, L"Exit");
    SetMenuDefaultItem(menu, M_OPEN, FALSE);
    SetForegroundWindow(window);
    UINT pick = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.x, p.y, 0, window, nullptr);
    DestroyMenu(menu);
    if (pick == M_OPEN) show();
    if (pick == M_SETTINGS) { show(); open_settings(true); }
    if (pick == M_EXIT) { flush(true); DestroyWindow(window); }
}
static P point(LPARAM l) { return {GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale}; }

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == taskbar_created && m) { tray_added = false; add_tray(); return 0; } // Explorer or another shell restarted.
    switch (m) {
    case WM_NCCREATE: window = h; break;
    case WM_NCCALCSIZE: if (w) return 0; break; // The client area covers the whole window.
    case WM_NCACTIVATE: return DefWindowProcW(h, m, TRUE, -1); // Keep the glass when another window has the focus.
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        RECT r;
        GetWindowRect(h, &r);
        int e = (int)(6 * scale);
        bool left = p.x < r.left + e, right = p.x >= r.right - e, top = p.y < r.top + e / 2, bottom = p.y >= r.bottom - e;
        if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        ScreenToClient(h, &p);
        return p.y < 56 * scale && !hit({p.x / scale, p.y / scale}) ? HTCAPTION : HTCLIENT;
    }
    case WM_GETMINMAXINFO: ((MINMAXINFO*)l)->ptMinTrackSize = {(LONG)(820 * scale), (LONG)(500 * scale)}; return 0;
    case WM_SIZE: if (w != SIZE_MINIMIZED) set_size(); return 0;
    case WM_MOVE: // The desktop stays where it is, so the picture in the glass moves.
        if (visible && !IsIconic(h)) {
            static HMONITOR last;
            HMONITOR now = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
            if (now != last || quiet) { quiet = 0; look_soon(40); }
            last = now;
            frame();
        }
        return 0;
    case WM_EXITSIZEMOVE: glass_stale = true; match_surroundings(); touch(); look_soon(40); return 0;
    case WM_DISPLAYCHANGE: look_soon(200); touch(); break;
    case WM_DPICHANGED: {
        scale = LOWORD(w) / 96.f;
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        set_size();
        return 0;
    }
    case WM_PAINT: ValidateRect(h, nullptr); dirty = true; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: case WM_THEMECHANGED: {
        bool solid = pal.solid;
        load_theme();
        if (solid != pal.solid) drop_graphics(); // Glass was switched on or off.
        match_surroundings();
        look_soon(100);
        touch();
        break;
    }
    case WM_GETOBJECT: if ((DWORD)l == (DWORD)-25 /* UiaRootObjectId */) return access_get_object(h, w, l); break;
    case WM_SETFOCUS:
        SetTimer(h, T_CARET, GetCaretBlinkTime() == INFINITE ? 1u << 30 : GetCaretBlinkTime(), nullptr);
        access_focus_changed(h, focused);
        touch();
        return 0;
    case WM_KILLFOCUS: stop_recording(); KillTimer(h, T_CARET); flush(true); touch(); return 0;
    case WM_ACTIVATE: if (LOWORD(w) && visible) { if (settings_open) read_links(); look_soon(60); refresh_servers(); refresh_git(); } break;
    case WM_TIMER:
        if (w == T_CARET) { caret_on = !caret_on; if (field(focused)) dirty = true; }
        if (w == T_LOOK) {
            KillTimer(h, T_LOOK);
            if (visible && !closing && !IsIconic(h) && !pal.solid && !looking) { looking = true; look_start(h); }
        }
        if (w == T_UPDATE) { SetTimer(h, T_UPDATE, 3600 * 1000, nullptr); check_update(false); }
        if (w == T_SAVE) flush();
        if (w == T_TIP) { KillTimer(h, T_TIP); tip_for = hover ? hover : focused; dirty = true; }
        if (w == T_TOAST) { KillTimer(h, T_TOAST); toast.shown = false; removed = {}; if (focused == ID_UNDO) ui_set_focus(ID_SEARCH); touch(); }
        return 0;
    case WM_MOUSEMOVE: {
        mouse = point(l);
        TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        Field* f = field(pressed);
        if (dragging_text && f) { f->caret = text_at(*f, mouse.x); caret_on = true; }
        int over = hit(mouse);
        dirty = true;
        if (over != hover) { tip_for = 0; SetTimer(h, T_TIP, 550, nullptr); }
        hover = over;
        return 0;
    }
    case WM_MOUSELEAVE: hover = 0; dirty = true; return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            const Element* e = ui_find(hover);
            SetCursor(LoadCursorW(nullptr, e && e->role == Role::Edit && e->enabled ? IDC_IBEAM : e && e->id >= ID_SERVER && e->role == Role::Button ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        mouse = press_at = point(l);
        tip_for = 0;
        KillTimer(h, T_TIP);
        pressed = hover = hit(mouse);
        focus_ring = false;
        if (recording && pressed != ID_SET_KEY) stop_recording();
        SetCapture(h);
        const Element* e = ui_find(pressed);
        Field* f = field(pressed);
        if (f && e->enabled) {
            ui_set_focus(pressed);
            f->caret = text_at(*f, mouse.x);
            if (GetKeyState(VK_SHIFT) >= 0) f->anchor = f->caret;
            dragging_text = m == WM_LBUTTONDOWN;
            if (m == WM_LBUTTONDBLCLK) { f->anchor = step_text(f->text, f->caret, -1, true); f->caret = step_text(f->text, f->anchor, 1, true); }
        } else if (e && e->role == Role::Row) {
            select(pressed - ID_ROW); // Rows answer on press, which feels faster.
            if (m == WM_LBUTTONDBLCLK) launch();
        } else if (!f && field(focused) && focused != ID_SEARCH) {
            ui_set_focus(ID_SEARCH);
        }
        touch();
        return 0;
    }
    case WM_LBUTTONUP: {
        int id = pressed;
        const Element* e = ui_find(id);
        bool click = id && e && hit(point(l)) == id && e->role != Role::Row && e->role != Role::Edit;
        pressed = 0;
        dragging_text = false;
        ReleaseCapture();
        touch();
        if (click) activate(id);
        return 0;
    }
    case WM_CAPTURECHANGED: pressed = 0; dragging_text = false; dirty = true; return 0;
    case WM_MOUSEWHEEL: {
        list_scroll -= GET_WHEEL_DELTA_WPARAM(w) / 120.f * (ROW + ROW_GAP) * 1.5f;
        touch();
        return 0;
    }
    case WM_KEYDOWN: if (recording) record_key((UINT)w); else key_down(w); return 0;
    case WM_KEYUP: case WM_SYSKEYUP: swallow_char = false; if (m == WM_KEYUP || recording) return 0; break;
    case WM_SYSCHAR: return 0; // No menu bar, so no beep either.
    case WM_SYSKEYDOWN: if (recording) { record_key((UINT)w); return 0; } if (w == VK_F4) { hide(); return 0; } break;
    case WM_CHAR:
        if (recording || swallow_char) return 0;
        if (w >= 32 && w != 127) {
            Field* f = field(focused);
            if (!f) {
                if (w == L' ') return 0; // Space presses the focused button.
                ui_set_focus(ID_SEARCH);
                f = &search;
            }
            const Element* e = ui_find(f->id);
            if (e && e->enabled) replace_selection(*f, std::wstring(1, (wchar_t)w));
        }
        return 0;
    case WM_IME_STARTCOMPOSITION:
        if (const Element* e = ui_find(focused)) {
            if (HIMC c = ImmGetContext(h)) {
                COMPOSITIONFORM cf = {CFS_POINT, {(LONG)((e->x + 38) * scale), (LONG)((e->y + 8) * scale)}};
                ImmSetCompositionWindow(c, &cf);
                ImmReleaseContext(h, c);
            }
        }
        break;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)w;
        wchar_t path[2048];
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n && i < 20; i++) if (DragQueryFileW(drop, i, path, ARRAYSIZE(path))) add_folder(path);
        DragFinish(drop);
        return 0;
    }
    case WM_COPYDATA: { // A second DevRelay.exe passes on what it was started with.
        const COPYDATASTRUCT* c = (const COPYDATASTRUCT*)l;
        if (!c || c->dwData != 1 || c->cbData > 16384 || c->cbData % sizeof(wchar_t)) return FALSE;
        std::wstring target((const wchar_t*)c->lpData, c->cbData / sizeof(wchar_t));
        ReplyMessage(TRUE); // The other process need not wait for the apps to open.
        open_target(target);
        return TRUE;
    }
    case WM_RELAY_LOOK: {
        Picture* p = (Picture*)l;
        looking = false;
        if (p && visible && !closing) take_picture(std::move(*p));
        delete p;
        return 0;
    }
    case WM_RELAY_UPDATE: {
        std::wstring* version = (std::wstring*)l;
        update_known = w != 0; // Without an answer it tries again in an hour.
        if (w && updates) new_version = *version;
        if (asked_update && updates && visible) say(!w ? L"Could not reach GitHub." : new_version.empty() ? L"You have the latest version." : L"Version " + new_version + L" is available.");
        asked_update = false;
        delete version;
        touch();
        return 0;
    }
    case WM_RELAY_ACTIVATE: activate((int)w); return 0;
    case WM_RELAY_GIT: {
        GitResult* r = (GitResult*)l;
        git_busy = false;
        if (r->revision == git_revision) { git = *r; git_known = true; }
        else if (Profile* p = current(); p && p->exists) { git_busy = true; git_start(h, *p, git_revision); }
        delete r;
        touch();
        return 0;
    }
    case WM_RELAY_SERVERS: {
        auto* s = (std::vector<Server>*)l;
        servers = std::move(*s);
        delete s;
        servers_known = true;
        servers_busy = false;
        touch();
        return 0;
    }
    case WM_HOTKEY: if (visible && !closing && GetForegroundWindow() == h) hide(); else show(); return 0;
    case WM_RELAY_TRAY:
        if (l == WM_LBUTTONUP) show();
        if (l == WM_RBUTTONUP) tray_menu();
        return 0;
    case WM_CLOSE: hide(); return 0;
    case WM_QUERYENDSESSION: flush(true); return TRUE;
    case WM_DESTROY:
        if (tray_added) Shell_NotifyIconW(NIM_DELETE, &tray);
        access_close(h);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
// Prepares effects and fonts, so the shortcut is quick the first time too. Uses an empty picture, not the screen.
static void warm_up() {
    if (motion) {
        spring_from(ID_CLOSE, K_ALPHA, 0); // Nothing shows.
        frame();
        shadow_hide();
    }
    if (pal.solid || !dc) return;
    Picture blank;
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
    blank.screen = mi.rcMonitor;
    blank.w = std::max(1L, (blank.screen.right - blank.screen.left) / 4);
    blank.h = std::max(1L, (blank.screen.bottom - blank.screen.top) / 4);
    blank.px.assign((size_t)blank.w * blank.h, 0xFF808080u);
    glass_make(dc.p, blank, window, bright, glass);
    glass_free(glass);
}
extern "C" int32_t relay_win_run(void) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // A separate profile folder gets a separate instance, so tests never meet the real one.
    wchar_t home[1024] = L"";
    GetEnvironmentVariableW(L"DEVRELAY_HOME", home, ARRAYSIZE(home));
    unsigned tag = 0;
    for (wchar_t* c = home; *c; c++) tag = tag * 31 + *c;
    std::wstring cls = L"DevRelayPanel" + (tag ? std::to_wstring(tag) : std::wstring());
    HANDLE mutex = CreateMutexW(nullptr, FALSE, (L"Local\\" + cls).c_str());
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (startup_quiet) return 0;
        HWND old = nullptr;
        for (int i = 0; i < 40 && !(old = FindWindowW(cls.c_str(), nullptr)); i++) Sleep(50);
        if (!old) return 1;
        DWORD pid;
        GetWindowThreadProcessId(old, &pid);
        AllowSetForegroundWindow(pid);
        COPYDATASTRUCT c = {1, (DWORD)(startup_target.size() * sizeof(wchar_t)), startup_target.data()};
        DWORD_PTR answer;
        return SendMessageTimeoutW(old, WM_COPYDATA, 0, (LPARAM)&c, SMTO_ABORTIFHUNG, 5000, &answer) ? 0 : 1;
    }
    auto stop = [](const wchar_t* s) { MessageBoxW(nullptr, s, L"DevRelay", MB_OK | MB_ICONERROR); return 1; };
    HRESULT co = OleInitialize(nullptr);
    if (!store_open()) return stop(L"DevRelay cannot open its profile folder.");
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)dwrite.put()))) return stop(L"DevRelay needs Direct2D and DirectWrite.");
    if (has_font(L"Segoe UI Variable Text")) text_font = L"Segoe UI Variable Text";
    if (has_font(L"Segoe UI Variable Display")) display_font = L"Segoe UI Variable Display";
    if (has_font(L"Segoe Fluent Icons")) icon_font = L"Segoe Fluent Icons";
    WNDCLASSEXW c = {sizeof(c)};
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = cls.c_str();
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1));
    if (!RegisterClassExW(&c)) return 1;
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    POINT at;
    GetCursorPos(&at);
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
    RECT a = mi.rcWork;
    if (!CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW, cls.c_str(), L"DevRelay", WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX,
                         a.left, a.top, 100, 100, nullptr, nullptr, c.hInstance, nullptr)) return 1;
    scale = GetDpiForWindow(window) / 96.f;
    int w = std::min<int>((int)(900 * scale), a.right - a.left), h = std::min<int>((int)(540 * scale), a.bottom - a.top);
    SetWindowPos(window, nullptr, a.left + (a.right - a.left - w) / 2, a.top + (a.bottom - a.top - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // The panel draws its own corners, edge and shadow.
    DWORD policy = DWMNCRP_DISABLED, corner = 1 /* do not round */, none = 0xFFFFFFFE;
    DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &none, sizeof(none));
    load_theme();
    if (!make_graphics()) return stop(L"DevRelay could not start its graphics.");
    HWINEVENTHOOK hooks[] = {SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, desktop_changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS),
                             SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE, nullptr, desktop_changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS)};
    DragAcceptFiles(window, TRUE);
    take_hotkey();
    add_tray();
    profiles = store_load();
    if (!home[0]) links_refresh();
    hide_after = option_read(L"hide-after-launch", 1) != 0;
    updates = option_read(L"check-updates", 1) != 0;
    SetTimer(window, T_UPDATE, 5000, nullptr); // Soon after each start, then once a day.
    refilter();
    if (!startup_quiet) open_target(startup_target);
    else warm_up();
    MSG msg;
    for (bool run = true; run;) {
        while (run && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { run = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!run) break;
        if (visible && !IsIconic(window) && (dirty || moving)) frame(); // Present waits for the display.
        else WaitMessage();
    }
    for (HWINEVENTHOOK k : hooks) if (k) UnhookWinEvent(k);
    drop_graphics();
    for (auto& f : formats) f.second->Release();
    if (SUCCEEDED(co)) OleUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
extern "C" int32_t relay_win_open(const uint8_t* folder, size_t n) {
    std::wstring raw = wide((const char*)folder, (int)n), path = tidy_folder(raw);
    bool is_path = raw == L"." || raw == L".." || raw.find_first_of(L"\\/:") != std::wstring::npos;
    startup_target = is_path ? path : raw + L"\n" + path;
    return relay_win_run();
}
extern "C" int32_t relay_win_background(void) {
    startup_quiet = true;
    return relay_win_run();
}
