// RTX Video HDR Kalibrierung - misst die echte Ausgabe des NVIDIA-Treiberfilters.
// Liest die NVIDIA-Einstellungen nur aus und veraendert nichts am System.
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <d3d11_1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dxgi1_6.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "sprache.h"
#pragma comment(lib,"d3d11")
#pragma comment(lib,"d2d1")
#pragma comment(lib,"dwrite")
#pragma comment(lib,"dxgi")
#pragma comment(lib,"windowscodecs")
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
#pragma comment(lib,"ole32")
#pragma comment(lib,"advapi32")
#pragma comment(lib,"shell32")
#pragma comment(lib,"comdlg32")
using Microsoft::WRL::ComPtr;
using std::wstring;

// ---------- Farbmathematik ----------
struct V3 { double r, g, b; };
static double pqToNits(double e) {
    const double m1 = .1593017578125, m2 = 78.84375, c1 = .8359375, c2 = 18.8515625, c3 = 18.6875;
    double p = pow(e, 1 / m2);
    return 10000 * pow(std::max(p - c1, 0.0) / (c2 - c3 * p), 1 / m1);
}
static double lum709(V3 c) { return .2126 * c.r + .7152 * c.g + .0722 * c.b; }
static V3 from2020(V3 c) {
    return { 1.660491 * c.r - .587641 * c.g - .072850 * c.b,
            -.124550 * c.r + 1.132900 * c.g - .008349 * c.b,
            -.018151 * c.r - .100579 * c.g + 1.118730 * c.b };
}
static double chroma(V3 c) { // Abstand von D65 in u'v'
    double X = .4124 * c.r + .3576 * c.g + .1805 * c.b, Y = lum709(c), Z = .0193 * c.r + .1192 * c.g + .9505 * c.b;
    double d = X + 15 * Y + 3 * Z; if (d <= 0) return 0;
    return hypot(4 * X / d - .19784, 9 * Y / d - .46834);
}
// Zielkurve: unterhalb 50 % reines Gamma, darueber weicher Anstieg bis zur Spitze.
static double targetNits(double x, double peak, double mid, double gamma) {
    if (x <= 0) return 0;
    double t = log2(2 * x);
    if (t <= 0) return mid * pow(2, gamma * t);
    return mid * pow(2, 2.2 * t + (log2(peak / mid) - 2.2) * pow(t, 2.8));
}

// ---------- Bilder (SDR, 8 Bit RGB) ----------
const int W = 1280, H = 720;
struct RGB8 { BYTE r, g, b; };
typedef std::vector<RGB8> Image;
static BYTE b8(double v) { return (BYTE)std::clamp(v * 255 + .5, 0.0, 255.0); }

static const V3 kColors[] = { {.76,.58,.50},{.45,.32,.26},{.36,.48,.62},{.34,.42,.26},{.70,.20,.22},{.90,.62,.18},{.25,.55,.35},{.30,.25,.60} };
const int NC = 8, NG = 21;

static Image chartImage() {
    Image im(W * H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        if (y < H / 2) { double v = (x * NG / W) / double(NG - 1); im[y * W + x] = { b8(v), b8(v), b8(v) }; }
        else { V3 c = kColors[x * NC / W]; im[y * W + x] = { b8(c.r), b8(c.g), b8(c.b) }; }
    }
    return im;
}
static double smooth(double a, double b, double x) { x = std::clamp((x - a) / (b - a), 0.0, 1.0); return x * x * (3 - 2 * x); }
static V3 mix(V3 a, V3 b, double t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
static Image sceneImage() { // Abendszene: Sonne, Berge, Wasser; unten Graukeil und Farbfelder
    Image im(W * H);
    const double sx = .68 * W, sy = .36 * H, hor = .58 * H;
    auto ridge = [](double x, double base, double amp, double f) { return base - amp * (.5 + .5 * sin(x * f) * cos(x * f * .43 + 1) + .18 * sin(x * f * 5.1) + .07 * sin(x * f * 13.7)); };
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        auto sky = [&](double X, double Y) {
            double t = Y / hor; V3 c = mix({ .13,.22,.42 }, { .86,.52,.34 }, pow(t, 1.5));
            double d = hypot(X - sx, Y - sy);
            c = mix(c, { 1,.80,.50 }, .75 * exp(-d / 130));
            return mix(c, { 1,1,.96 }, 1 - smooth(30, 46, d));
        };
        V3 c;
        if (y < hor) {
            c = sky(x, y);
            double r1 = ridge(x, hor, 130, .006), r2 = ridge(x + 300, hor + 6, 70, .011);
            c = mix(c, { .36,.27,.36 }, smooth(r1 - 1, r1 + 1, y));
            c = mix(c, { .10,.11,.13 }, smooth(r2 - 1, r2 + 1, y));
        } else {
            double dy = y - hor, w = sin(y * .9 + 6 * sin(x * .013 + y * .05)) * (2 + dy * .08);
            c = sky(x + w * 2, hor - dy * .9);
            c = mix(c, { .05,.09,.14 }, .55);
            double band = exp(-pow((x - sx + w * 6) / (18 + dy * .35), 2));
            c = mix(c, { 1,.90,.66 }, band * (.55 + .45 * sin(y * .8 + x * .05)));
        }
        if (y >= H - 130) {
            int k = y - (H - 130);
            if (k < 50) { double v = x / double(W - 1); c = { v,v,v }; }
            else if (k < 90) { double v = (x * 20 / W) * .01; c = { v,v,v }; }   // 0..19 % Schattenstufen
            else c = kColors[x * NC / W];
        }
        im[y * W + x] = { b8(c.r), b8(c.g), b8(c.b) };
    }
    return im;
}

// ---------- NVIDIA-Einstellungen (nur lesen) ----------
struct Settings {
    bool found = false; int on = 0, peak = 0, mid = 0, contrast = 0, sat = 0;
    bool operator==(const Settings& o) const { return found == o.found && on == o.on && peak == o.peak && mid == o.mid && contrast == o.contrast && sat == o.sat; }
};
static Settings readSettings() {
    Settings s; HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Video", 0, KEY_READ, &root)) return s;
    wchar_t name[256];
    for (DWORD i = 0; !s.found; i++) {
        DWORD n = 256; if (RegEnumKeyExW(root, i, name, &n, 0, 0, 0, 0)) break;
        HKEY k; if (RegOpenKeyExW(root, (wstring(name) + L"\\0000").c_str(), 0, KEY_READ, &k)) continue;
        auto get = [&](const wchar_t* v, int& out) { DWORD d, z = 4; if (RegGetValueW(k, 0, v, RRF_RT_REG_DWORD, 0, &d, &z)) return false; out = (int)d; return true; };
        int c, t;
        if (get(L"_User_Global_VAL_TrueHDR", s.on) && get(L"_User_Global_VAL_TrueHDR_P", s.peak) && get(L"_User_Global_VAL_TrueHDR_M", s.mid)
            && get(L"_User_Global_VAL_TrueHDR_C", c) && get(L"_User_Global_VAL_TrueHDR_S", t)) { s.contrast = c - 100; s.sat = t - 100; s.found = true; }
        RegCloseKey(k);
    }
    RegCloseKey(root); return s;
}

// ---------- RTX Video HDR ueber den D3D11-Videoprozessor ----------
static const GUID kTrueHDR = { 0xfdd62bb4,0x620b,0x4fd7,{0x9a,0xb3,0x1e,0x59,0xd0,0xd5,0x44,0xb3} };
static ComPtr<IDXGIAdapter1> nvAdapter() {
    ComPtr<IDXGIFactory1> f; if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return nullptr;
    ComPtr<IDXGIAdapter1> a, hit; DXGI_ADAPTER_DESC1 d;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) {
        a->GetDesc1(&d); ComPtr<IDXGIOutput> o;
        if (d.VendorId == 0x10de && (!hit || a->EnumOutputs(0, &o) == S_OK)) { bool had = !!hit; if (!had) hit = a; else { ComPtr<IDXGIOutput> p; if (hit->EnumOutputs(0, &p) != S_OK) hit = a; } }
    }
    return hit;
}
// Ein Videoprozessor pro Messung. Ergebnis: linear Rec.709, in Nits.
struct Rtx {
ComPtr<ID3D11Device> d; ComPtr<ID3D11DeviceContext> c; ComPtr<ID3D11VideoDevice> vd; ComPtr<ID3D11VideoContext1> vc;
ComPtr<ID3D11VideoProcessorEnumerator> en; ComPtr<ID3D11VideoProcessor> vp; ComPtr<ID3D11Texture2D> in, up, out, rb;
ComPtr<ID3D11VideoProcessorInputView> I; ComPtr<ID3D11VideoProcessorOutputView> O; UINT frame = 0; wstring err;
bool fail(const wchar_t* m) { err = m; return false; }
bool init() {
    auto ad = nvAdapter(); if (!ad) return fail(L"Keine NVIDIA-Grafikkarte gefunden.");
    if (FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, 0, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, 0, 0, D3D11_SDK_VERSION, &d, 0, &c))) return fail(L"Direct3D konnte nicht gestartet werden.");
    d.As(&vd); c.As(&vc);
    if (!vd || !vc) return fail(L"Kein Videoprozessor verf\u00fcgbar.");
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd = { D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE,{60,1},W,H,{60,1},W,H,D3D11_VIDEO_USAGE_PLAYBACK_NORMAL };
    if (FAILED(vd->CreateVideoProcessorEnumerator(&cd, &en)) || FAILED(vd->CreateVideoProcessor(en.Get(), 0, &vp))) return fail(L"Kein Videoprozessor verf\u00fcgbar.");
    UINT sup = 0;
    if (FAILED(vc->VideoProcessorGetStreamExtension(vp.Get(), 0, &kTrueHDR, sizeof sup, &sup)) || !(sup & 1)) return fail(L"Der Treiber meldet keine Unterst\u00fctzung f\u00fcr RTX Video HDR.");

    D3D11_TEXTURE2D_DESC td = { W,H,1,1,DXGI_FORMAT_NV12,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_DECODER,0,0 };
    HRESULT hr = d->CreateTexture2D(&td, 0, &in);
    td.BindFlags = 0; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; if (SUCCEEDED(hr)) hr = d->CreateTexture2D(&td, 0, &up);
    td.Format = DXGI_FORMAT_R10G10B10A2_UNORM; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; if (SUCCEEDED(hr)) hr = d->CreateTexture2D(&td, 0, &rb);
    td.Usage = D3D11_USAGE_DEFAULT; td.CPUAccessFlags = 0; td.BindFlags = D3D11_BIND_RENDER_TARGET; if (SUCCEEDED(hr)) hr = d->CreateTexture2D(&td, 0, &out);
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv = { 0,D3D11_VPIV_DIMENSION_TEXTURE2D,{0,0} }; D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov = { D3D11_VPOV_DIMENSION_TEXTURE2D };
    if (SUCCEEDED(hr)) hr = vd->CreateVideoProcessorInputView(in.Get(), en.Get(), &iv, &I);
    if (SUCCEEDED(hr)) hr = vd->CreateVideoProcessorOutputView(out.Get(), en.Get(), &ov, &O);
    if (FAILED(hr)) return fail(L"Videotexturen konnten nicht angelegt werden.");

    RECT rc = { 0,0,W,H };
    vc->VideoProcessorSetStreamAutoProcessingMode(vp.Get(), 0, FALSE);
    vc->VideoProcessorSetStreamFrameFormat(vp.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    vc->VideoProcessorSetOutputTargetRect(vp.Get(), TRUE, &rc); vc->VideoProcessorSetStreamSourceRect(vp.Get(), 0, TRUE, &rc); vc->VideoProcessorSetStreamDestRect(vp.Get(), 0, TRUE, &rc);
    vc->VideoProcessorSetStreamColorSpace1(vp.Get(), 0, DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
    vc->VideoProcessorSetOutputColorSpace1(vp.Get(), DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
    struct { UINT version, method, enable; } x = { 4,3,1 };
    if (FAILED(vc->VideoProcessorSetStreamExtension(vp.Get(), 0, &kTrueHDR, sizeof x, &x))) return fail(L"RTX Video HDR lie\u00df sich nicht aktivieren.");
    return true;
}
bool load(const Image& im) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c->Map(up.Get(), 0, D3D11_MAP_WRITE, 0, &m))) return fail(L"Videotexturen konnten nicht angelegt werden.");
    BYTE* p = (BYTE*)m.pData;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { const RGB8& q = im[y * W + x]; p[y * m.RowPitch + x] = (BYTE)(16.5 + 219 * (.2126 * q.r + .7152 * q.g + .0722 * q.b) / 255); }
    for (int y = 0; y < H; y += 2) for (int x = 0; x < W; x += 2) {
        double r = 0, g = 0, b = 0; for (int k = 0; k < 4; k++) { const RGB8& q = im[(y + k / 2) * W + x + k % 2]; r += q.r / 1020.; g += q.g / 1020.; b += q.b / 1020.; }
        double Y = .2126 * r + .7152 * g + .0722 * b; BYTE* uv = p + (H + y / 2) * m.RowPitch + x;
        uv[0] = (BYTE)(128.5 + 224 * (b - Y) / 1.8556); uv[1] = (BYTE)(128.5 + 224 * (r - Y) / 1.5748);
    }
    c->Unmap(up.Get(), 0); c->CopyResource(in.Get(), up.Get());
    return true;
}
bool blt(D3D11_MAPPED_SUBRESOURCE& m) { // danach muss rb wieder freigegeben werden
    D3D11_VIDEO_PROCESSOR_STREAM s = {}; s.Enable = TRUE; s.pInputSurface = I.Get();
    if (FAILED(vc->VideoProcessorBlt(vp.Get(), O.Get(), frame++, 1, &s))) return fail(L"Der Videoprozessor hat das Testbild abgelehnt.");
    c->CopyResource(rb.Get(), out.Get());
    return SUCCEEDED(c->Map(rb.Get(), 0, D3D11_MAP_READ, 0, &m)) || fail(L"Messwerte konnten nicht gelesen werden.");
}
// Der Treiber vergibt RTX Video HDR nur einmal im ganzen System. Haelt ein anderes Programm den Filter
// (z. B. ein Browservideo), kommt nur SDR-Umrechnung mit Weiss bei rund 200 Nits. RTX HDR beginnt bei
// 400 Nits, der Unterschied ist daher eindeutig. Erwartet das Graustufenbild.
// Wartet hoechstens limit ms (0 = unbegrenzt) und meldet nach 2 s ueber blocked(), dass der Filter fehlt.
bool waitActive(ULONGLONG limit, std::function<void()> blocked, std::function<bool()> cancelled) {
    ULONGLONG t0 = GetTickCount64(); int good = 0; bool told = false;
    for (;;) {
        ULONGLONG t = GetTickCount64() - t0; if (cancelled()) return fail(L"Abgebrochen.");
        if (limit && t > limit) return fail(L"Der RTX-HDR-Filter ist belegt oder ausgeschaltet.");
        D3D11_MAPPED_SUBRESOURCE m; if (!blt(m)) return false;
        UINT v = ((UINT*)((BYTE*)m.pData + H / 4 * m.RowPitch))[W - 20]; c->Unmap(rb.Get(), 0);
        if (pqToNits(((v >> 10) & 1023) / 1023.) > 300) { if (++good >= 10) return true; } else good = 0;
        if (!good && t > 2000 && !told) { told = true; blocked(); }
        Sleep(good ? 2 : told ? 100 : 16);
    }
}
bool run(const Image& im, std::vector<V3>& res) {
    if (!load(im)) return false;
    D3D11_MAPPED_SUBRESOURCE m; for (int k = 0; k < 8; k++) { if (!blt(m)) return false; if (k < 7) c->Unmap(rb.Get(), 0); }
    std::vector<double> lut(1024); for (int i = 0; i < 1024; i++) lut[i] = pqToNits(i / 1023.);
    res.resize(W * H);
    for (int y = 0; y < H; y++) for (int i = 0; i < W; i++) { UINT v = ((UINT*)((BYTE*)m.pData + y * m.RowPitch))[i]; res[y * W + i] = from2020({ lut[v & 1023],lut[(v >> 10) & 1023],lut[(v >> 20) & 1023] }); }
    c->Unmap(rb.Get(), 0); return true;
}
};

struct Measure { bool ok = false; wstring err; double grey[NG] = {}; double peak = 0, mid = 0, gamma = 0, sat = 0; };
static Measure evaluate(const std::vector<V3>& v) {
    Measure r; r.ok = true;
    auto avg = [&](int cx, int cy) { V3 s = { 0,0,0 }; for (int y = -8; y < 8; y++) for (int x = -8; x < 8; x++) { V3 q = v[(cy + y) * W + cx + x]; s.r += q.r / 256; s.g += q.g / 256; s.b += q.b / 256; } return s; };
    for (int i = 0; i < NG; i++) r.grey[i] = lum709(avg((2 * i + 1) * W / (2 * NG), H / 4));
    r.peak = r.grey[NG - 1]; r.mid = r.grey[NG / 2];
    double g = 0; for (int i : {2, 3, 4, 5, 6}) g += log(r.grey[i] / r.mid) / log(i * 2. / (NG - 1)) / 5; r.gamma = g; // 10..30 % gegen 50 %
    double a = 0, b = 0; for (int i = 0; i < NC; i++) { V3 c = kColors[i]; a += chroma(avg((2 * i + 1) * W / (2 * NC), H * 3 / 4)); b += chroma({ pow(c.r,2.2),pow(c.g,2.2),pow(c.b,2.2) }); }
    r.sat = 100 * a / b; return r;
}

// ---------- Programmzustand ----------
struct Job { Settings set; Measure meas; std::vector<V3> rtx; };
static Job measureJob(const Image& img, ULONGLONG limit, std::function<void()> blocked, std::function<bool()> cancelled) {
    Job j; Image chart = chartImage(); std::vector<V3> v;
    for (int tries = 0; tries < 3; tries++) {
        Rtx x; j.set = readSettings();
        // Graubild nach dem Vorschaubild erneut messen: so ist sicher, dass der Filter durchgehend aktiv war.
        if (!(x.init() && x.load(chart) && x.waitActive(limit, blocked, cancelled) && x.run(img, j.rtx) && x.run(chart, v))) { j.meas.err = x.err; return j; }
        j.meas = evaluate(v); if (j.meas.peak > 300 && readSettings() == j.set) return j;
    }
    j.meas = Measure(); j.meas.err = L"Messung instabil. Bitte andere Videos schlie\u00dfen und neu messen."; return j;
}
struct Sample { Settings s; double gamma, sat; };
struct App {
    HWND hwnd = 0; float scale = 1, w = 1280, h = 800;
    ComPtr<ID3D11Device> d3d; ComPtr<ID3D11DeviceContext> ctx; ComPtr<IDXGISwapChain3> sc; ComPtr<ID2D1DeviceContext> dc; ComPtr<IDWriteFactory> dw; ComPtr<ID2D1SolidColorBrush> br;
    ComPtr<ID2D1Bitmap1> target, bmpRef, bmpRtx;
    int page = 0; double tPeak = 600, tMid = 60, tGamma = 2.2; bool setPeak = false, setMid = false; double split = .5;
    Image img; std::vector<V3> rtx; Settings set; Measure meas; std::vector<Sample> hist; bool refDirty = true, full = false, busy = false, blocked = false; WINDOWPLACEMENT wp = { sizeof(WINDOWPLACEMENT) };
    bool hdr = false; double dispMax = 0; wstring dispName;
    float mx = -1, my = -1; bool down = false, click = false; int active = 0, focus = 0; wstring ini;
} A;

static wstring fmt(const wchar_t* f, ...) { wchar_t b[1024]; va_list a; va_start(a, f); vswprintf(b, 1024, tr(f), a); va_end(a); if (!gEnglish) for (wchar_t* p = b; *p; p++) if (*p == L'.' && p > b && iswdigit(p[-1]) && iswdigit(p[1])) *p = L','; return b; }

static void saveIni() {
    auto put = [](const wchar_t* k, double v) { WritePrivateProfileStringW(L"Ziel", k, std::to_wstring((int)lround(v)).c_str(), A.ini.c_str()); };
    if (A.setPeak) put(L"Spitze", A.tPeak); if (A.setMid) put(L"Mittelgrau", A.tMid); put(L"Gamma100", A.tGamma * 100); put(L"Sprache", gEnglish ? 2 : 1);
}
static void loadIni() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(0, p, MAX_PATH); A.ini = p; A.ini = A.ini.substr(0, A.ini.find_last_of(L'\\')) + L"\\Kalibrierung.ini";
    auto get = [](const wchar_t* k) { return (int)GetPrivateProfileIntW(L"Ziel", k, 0, A.ini.c_str()); };
    if (A.set.found) { A.tPeak = A.set.peak; A.tMid = A.set.mid; }
    if (int v = get(L"Spitze")) { A.tPeak = v; A.setPeak = true; } if (int v = get(L"Mittelgrau")) { A.tMid = v; A.setMid = true; } if (int v = get(L"Gamma100")) A.tGamma = v / 100.;
    int lang = get(L"Sprache"); gEnglish = lang ? lang == 2 : PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_GERMAN;
    A.tPeak = std::clamp(A.tPeak, 400., 1500.); A.tMid = std::clamp(A.tMid, 10., 100.); A.tGamma = std::clamp(A.tGamma, 1.8, 2.6);
}
static void checkDisplay() {
    A.hdr = false; A.dispMax = 0; ComPtr<IDXGIFactory1> f; CreateDXGIFactory1(IID_PPV_ARGS(&f)); if (!f) return;
    HMONITOR mon = MonitorFromWindow(A.hwnd, MONITOR_DEFAULTTOPRIMARY);
    ComPtr<IDXGIAdapter1> a; for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) { ComPtr<IDXGIOutput> o; for (UINT j = 0; a->EnumOutputs(j, &o) == S_OK; j++) { ComPtr<IDXGIOutput6> o6; DXGI_OUTPUT_DESC1 d; if (SUCCEEDED(o.As(&o6)) && SUCCEEDED(o6->GetDesc1(&d)) && d.Monitor == mon) { A.hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020; A.dispMax = d.MaxLuminance; } } }
}
static void upload(ComPtr<ID2D1Bitmap1>& b, std::function<V3(int)> px) {
    std::vector<float> f(W * H * 4); for (int i = 0; i < W * H; i++) { V3 c = px(i); f[i * 4] = (float)(c.r / 80); f[i * 4 + 1] = (float)(c.g / 80); f[i * 4 + 2] = (float)(c.b / 80); f[i * 4 + 3] = 1; }
    if (!b) { D2D1_BITMAP_PROPERTIES1 p = { {DXGI_FORMAT_R32G32B32A32_FLOAT,D2D1_ALPHA_MODE_IGNORE},96,96,D2D1_BITMAP_OPTIONS_NONE,nullptr }; if (FAILED(A.dc->CreateBitmap({ W,H }, 0, 0, &p, &b))) return; }
    b->CopyFromMemory(0, f.data(), W * 16);
}
static void buildRef() {
    static double lin[256]; if (!lin[255]) for (int i = 0; i < 256; i++) lin[i] = pow(i / 255., 2.2);
    std::vector<double> lut(4097); for (int i = 0; i <= 4096; i++) { double Y = i / 4096.; Y *= Y; lut[i] = Y > 0 ? targetNits(pow(Y, 1 / 2.2), A.tPeak, A.tMid, A.tGamma) / Y : 0; } // Index ~ sqrt(Y)
    upload(A.bmpRef, [&](int i) { V3 c = { lin[A.img[i].r],lin[A.img[i].g],lin[A.img[i].b] }; double k = lut[(int)(sqrt(std::min(lum709(c), 1.0)) * 4096 + .5)]; return V3{ c.r * k,c.g * k,c.b * k }; });
    A.refDirty = false;
}
const UINT WM_MEASURED = WM_APP + 1, WM_BLOCKED = WM_APP + 2;
static std::atomic<int> gGen{ 0 };
static void applyJob(Job& j) {
    A.set = j.set; A.meas = j.meas; if (!A.meas.ok) { A.bmpRtx.Reset(); return; }
    A.rtx.swap(j.rtx); upload(A.bmpRtx, [&](int i) { return A.rtx[i]; });
    if (A.set.found) {
        for (size_t i = A.hist.size(); i--;) if (A.hist[i].s == A.set) A.hist.erase(A.hist.begin() + i);
        A.hist.push_back({ A.set,A.meas.gamma,A.meas.sat });
    }
}
static void remeasure() { // eine noch laufende Messung wird durch die neue Nummer abgebrochen
    int g = ++gGen; A.busy = true; A.blocked = false;
    std::thread([img = A.img, h = A.hwnd, g] {
        static std::atomic<bool> one{ false }; while (one.exchange(true)) Sleep(5); // nie zwei Messungen gleichzeitig
        Job* j = new Job(measureJob(img, 0, [=] { PostMessageW(h, WM_BLOCKED, g, 0); }, [=] { return gGen != g; })); one = false;
        if (!PostMessageW(h, WM_MEASURED, g, (LPARAM)j)) delete j;
    }).detach();
}
// Aus zwei Messungen mit sonst gleichen Reglern den passenden Reglerwert schaetzen
static bool suggest(bool contrast, double goal, int& out) {
    const Sample* best = 0; const Sample& n = A.hist.back(); int cur = contrast ? n.s.contrast : n.s.sat;
    for (size_t i = A.hist.size() - 1; i-- > 0 && !best;) {
        Settings q = A.hist[i].s; if (contrast) q.contrast = cur; else q.sat = cur;
        if (q == n.s && fabs((contrast ? A.hist[i].gamma - n.gamma : A.hist[i].sat - n.sat)) > (contrast ? .01 : .5)) best = &A.hist[i];
    }
    if (!best) return false;
    double v0 = contrast ? best->gamma : best->sat, v1 = contrast ? n.gamma : n.sat; int c0 = contrast ? best->s.contrast : best->s.sat;
    out = (int)std::clamp(round(cur + (goal - v1) * (cur - c0) / (v1 - v0)), -100., 100.); return true;
}
static void loadImage(const wchar_t* path) {
    ComPtr<IWICImagingFactory> w; CoCreateInstance(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&w)); if (!w) return;
    ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> f; UINT iw = 0, ih = 0;
    if (FAILED(w->CreateDecoderFromFilename(path, 0, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &f)) || FAILED(f->GetSize(&iw, &ih)) || !iw || !ih) { MessageBoxW(A.hwnd, tr(L"Das Bild konnte nicht gelesen werden."), L"RTX Video HDR", MB_ICONWARNING); return; }
    double k = std::max(W / double(iw), H / double(ih)); UINT sw = std::max<UINT>(W, (UINT)lround(iw * k)), sh = std::max<UINT>(H, (UINT)lround(ih * k));
    ComPtr<IWICBitmapScaler> s; w->CreateBitmapScaler(&s); ComPtr<IWICFormatConverter> c; w->CreateFormatConverter(&c); Image n(W * H); WICRect r = { (INT)(sw - W) / 2,(INT)(sh - H) / 2,W,H };
    if (SUCCEEDED(c->Initialize(f.Get(), GUID_WICPixelFormat24bppRGB, WICBitmapDitherTypeNone, 0, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(s->Initialize(c.Get(), sw, sh, WICBitmapInterpolationModeFant)) && SUCCEEDED(s->CopyPixels(&r, W * 3, W * H * 3, (BYTE*)n.data()))) { A.img.swap(n); A.refDirty = true; remeasure(); }
    else MessageBoxW(A.hwnd, tr(L"Das Bildformat wird nicht unterst\u00fctzt."), L"RTX Video HDR", MB_ICONWARNING);
}
static void openImage() {
    wchar_t p[MAX_PATH] = L""; OPENFILENAMEW o = { sizeof o }; o.hwndOwner = A.hwnd; o.lpstrFile = p; o.nMaxFile = MAX_PATH; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR; o.lpstrFilter = L"Bilder\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff;*.webp\0";
    if (GetOpenFileNameW(&o)) loadImage(p);
}
static void openNvidia() {
    wchar_t p[MAX_PATH]; ExpandEnvironmentStringsW(L"%ProgramFiles%\\NVIDIA Corporation\\NVIDIA App\\CEF\\NVIDIA App.exe", p, MAX_PATH);
    if ((INT_PTR)ShellExecuteW(A.hwnd, L"open", p, 0, 0, SW_SHOWNORMAL) <= 32) MessageBoxW(A.hwnd, tr(L"Bitte die NVIDIA App \u00fcber das Startmen\u00fc \u00f6ffnen."), L"RTX Video HDR", MB_ICONINFORMATION);
}

// ---------- Zeichnen (Farben in Nits) ----------
struct Col { float r, g, b; };
const Col TXT = { 170,172,168 }, DIM = { 72,75,72 }, GRN = { 62,125,2 }, PANEL = { 3.2f,3.4f,3.3f }, LINE = { 11,12,11 }, BG = { .9f,.95f,.92f }, AMB = { 190,105,12 };
static ID2D1Brush* br(Col c, float a = 1) { A.br->SetColor(D2D1::ColorF(c.r / 80, c.g / 80, c.b / 80, a)); return A.br.Get(); }
static D2D1_RECT_F R(float x, float y, float w, float h) { return { x,y,x + w,y + h }; }
static void box(D2D1_RECT_F r, Col c, float rad = 0) { if (rad > 0) A.dc->FillRoundedRectangle({ r,rad,rad }, br(c)); else A.dc->FillRectangle(r, br(c)); }
static float text(const wstring& key0, float x, float y, float w, float size, Col c, bool bold = false, int align = 0) {
    static std::vector<std::pair<int, ComPtr<IDWriteTextFormat>>> cache; int key = (int)(size * 10) * 10 + bold * 5 + align; ComPtr<IDWriteTextFormat> f;
    for (auto& k : cache) if (k.first == key) f = k.second;
    if (!f) { A.dw->CreateTextFormat(L"Segoe UI", 0, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"de-de", &f); f->SetTextAlignment((DWRITE_TEXT_ALIGNMENT)(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING)); cache.push_back({ key,f }); }
    const wstring s = tr(key0.c_str()); ComPtr<IDWriteTextLayout> l; A.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f.Get(), std::max(w, 1.f), 2000, &l); if (!l) return 0;
    A.dc->DrawTextLayout({ x,y }, l.Get(), br(c)); DWRITE_TEXT_METRICS m; l->GetMetrics(&m); return m.height;
}
static bool over(D2D1_RECT_F r) { return A.mx >= r.left && A.mx < r.right && A.my >= r.top && A.my < r.bottom; }
static bool button(const wstring& s, float x, float y, float w, bool primary = false, bool on = false) {
    auto r = R(x, y, w, 36); bool h = over(r);
    box(r, primary ? (h ? Col{ 76,150,6 } : GRN) : on ? Col{ 14,26,4 } : h ? Col{ 14,15,14 } : Col{ 7,7.5f,7 }, 6);
    if (on) A.dc->DrawRoundedRectangle({ r,6,6 }, br(GRN), 1.5f);
    text(s, x, y + 8, w, 14, primary ? Col{ 1,1.5f,0 } : TXT, true, 1); return h && A.click;
}
static bool slider(int id, float x, float y, float w, double lo, double hi, double step, double& v) {
    auto hit = R(x - 12, y - 14, w + 24, 28); if (A.click && over(hit)) A.active = id; bool ch = false; A.focus = id;
    if (A.active == id && A.down) { double n = std::clamp(round((lo + (A.mx - x) / w * (hi - lo)) / step) * step, lo, hi); if (n != v) { v = n; ch = true; } }
    float k = x + w * (float)((v - lo) / (hi - lo)); box(R(x, y - 2, w, 4), LINE, 2); box(R(x, y - 2, k - x, 4), GRN, 2);
    A.dc->FillEllipse({ {k,y},9,9 }, br(A.active == id && A.down ? TXT : Col{ 100,190,8 })); return ch;
}
static void image(ID2D1Bitmap1* b, D2D1_RECT_F r, float from = 0, float to = 1) {
    if (!b) return; float w = r.right - r.left; D2D1_RECT_F d = { r.left + w * from,r.top,r.left + w * to,r.bottom }, s = { W * from,0,W * to,(float)H };
    A.dc->DrawBitmap(b, &d, 1, D2D1_INTERPOLATION_MODE_LINEAR, &s);
}
static D2D1_RECT_F fit(float x, float y, float w, float h) { float k = std::min(w / W, h / H); return R(x + (w - W * k) / 2, y, W * k, H * k); }

static void curve(D2D1_RECT_F r) {
    box(r, PANEL, 8); float x0 = r.left + 48, x1 = r.right - 16, y0 = r.top + 36, y1 = r.bottom - 28;
    auto X = [&](double v) { return x0 + (float)v * (x1 - x0); }; auto Y = [&](double n) { return y1 - (float)std::clamp(log10(std::max(n, .5) / .5) / log10(3000.), 0., 1.) * (y1 - y0); };
    text(L"Helligkeitskurve (Nits, logarithmisch)", r.left + 14, r.top + 9, x1 - r.left, 13, TXT, true);
    for (double n : {1., 10., 100., 1000.}) { A.dc->DrawLine({ x0,Y(n) }, { x1,Y(n) }, br(LINE), 1); text(fmt(L"%.0f", n), r.left, Y(n) - 8, 40, 11, DIM, false, 2); }
    for (int p : {0, 25, 50, 75, 100}) text(fmt(L"%d %%", p), X(p / 100.) - 25, y1 + 6, 50, 11, DIM, false, 1);
    D2D1_POINT_2F a, b; for (int i = 1; i <= 50; i++) { a = { X((i - 1) / 50.),Y(targetNits((i - 1) / 50.,A.tPeak,A.tMid,A.tGamma)) }; b = { X(i / 50.),Y(targetNits(i / 50.,A.tPeak,A.tMid,A.tGamma)) }; A.dc->DrawLine(a, b, br(DIM), 2); }
    if (A.meas.ok && !A.busy) for (int i = 0; i < NG; i++) { b = { X(i / double(NG - 1)),Y(A.meas.grey[i]) }; if (i) A.dc->DrawLine(a, b, br(GRN), 2); A.dc->FillEllipse({ b,3,3 }, br({ 100,190,8 })); a = b; }
}

static void pageStart(float x, float y, float w, float h) {
    text(L"RTX Video HDR kalibrieren", x, y, w, 28, TXT, true);
    y += 46; y += text(L"Das Programm schickt Testbilder durch den HDR-Filter deines NVIDIA-Treibers und misst, was herauskommt. So ermittelst du passende Werte f\u00fcr die vier Regler der NVIDIA App. Es liest deine Einstellungen nur aus und \u00e4ndert sie nicht.", x, y, std::min(w, 760.f), 15, TXT) + 20;
    auto row = [&](const wchar_t* k, const wstring& v, bool ok) { box(R(x, y, std::min(w, 760.f), 42), PANEL, 6); text(k, x + 16, y + 11, 220, 14, DIM); text(v, x + 220, y + 11, std::min(w, 760.f) - 230, 14, ok ? TXT : AMB, true); y += 48; };
    row(L"HDR in Windows", A.hdr ? L"Aktiv" : L"Aus \u2013 bitte in den Anzeigeeinstellungen einschalten", A.hdr);
    row(L"RTX Video HDR", !A.set.found ? L"Einstellungen nicht gefunden" : A.set.on ? L"Ein" : L"Aus \u2013 bitte in der NVIDIA App einschalten", A.set.found && A.set.on);
    if (A.set.found) row(L"Aktuelle Regler", fmt(L"%d Nits  \u00b7  %d Nits  \u00b7  Kontrast %+d  \u00b7  S\u00e4ttigung %+d", A.set.peak, A.set.mid, A.set.contrast, A.set.sat), true);
    row(L"Gemessene Ausgabe", A.blocked ? L"Filter belegt \u2013 bitte laufende Videos schlie\u00dfen" : A.busy ? L"Messung l\u00e4uft \u2026" : A.meas.ok ? fmt(L"Spitze %.0f Nits  \u00b7  Mittelgrau %.1f Nits", A.meas.peak, A.meas.mid) : A.meas.err, A.blocked ? false : A.meas.ok || A.busy);
    if (A.dispMax > 0) row(L"Monitor meldet", fmt(L"max. %.0f Nits (oft ungenau, Schritt 1 pr\u00fcft das)", A.dispMax), true);
    y += 8; text(L"Vorher: Nachtmodus und automatische Helligkeit ausschalten, den Raum wie beim Filmschauen abdunkeln und am Fernseher HGIG oder \u201eDynamisches Tone-Mapping aus\u201c w\u00e4hlen, falls vorhanden.", x, y, std::min(w, 760.f), 14, DIM);
    if (!A.hdr && button(L"Anzeigeeinstellungen", x, y + 54, 200)) ShellExecuteW(0, L"open", L"ms-settings:display", 0, 0, SW_SHOWNORMAL);
}
static void pagePeak(float x, float y, float w, float h) {
    text(L"Max. Helligkeit", x, y, w, 28, TXT, true);
    text(L"Ziehe den Regler nach rechts, bis die Raute im hellen Feld gerade verschwindet. Geh dann so weit zur\u00fcck, dass du sie eben noch erkennst.", x, y + 44, std::min(w, 800.f), 15, TXT);
    float s = std::min(h - 250, std::min(w * .5f, 420.f)), cx = x + w / 2, cy = y + 104 + s / 2; box(R(cx - s / 2, cy - s / 2, s, s), { 10000,10000,10000 });
    float q = s * .26f; A.dc->SetTransform(D2D1::Matrix3x2F::Rotation(45, { cx,cy }) * D2D1::Matrix3x2F::Scale(A.scale, A.scale)); float n = (float)A.tPeak; box(R(cx - q / 2, cy - q / 2, q, q), { n,n,n }); A.dc->SetTransform(D2D1::Matrix3x2F::Scale(A.scale, A.scale));
    float sy = y + h - 90; if (slider(1, x, sy, w - 130, 400, 1500, 10, A.tPeak)) { A.setPeak = true; A.refDirty = true; }
    text(fmt(L"%.0f Nits", A.tPeak), x + w - 110, sy - 15, 110, 20, TXT, true, 2);
    text(L"Pfeiltasten \u2190 \u2192 \u00e4ndern den Wert um 10 Nits. Ist die Raute bei 400 schon unsichtbar, bleib bei 400. Ist sie bei 1500 noch sichtbar, nimm 1500.", x, sy + 24, w, 13, DIM);
}
static void pageMid(float x, float y, float w, float h) {
    text(L"Mittlere Graustufen", x, y, w, 28, TXT, true);
    text(L"Stelle die Grundhelligkeit so ein, dass das Bild angenehm wirkt: Landschaft gut erkennbar, aber die Sonne soll sich klar abheben.", x, y + 44, std::min(w, 800.f), 15, TXT);
    if (A.refDirty) buildRef(); image(A.bmpRef.Get(), fit(x, y + 96, w, h - 214));
    float sy = y + h - 90; if (slider(2, x, sy, w - 130, 10, 100, 1, A.tMid)) { A.setMid = true; A.refDirty = true; }
    text(fmt(L"%.0f Nits", A.tMid), x + w - 110, sy - 15, 110, 20, TXT, true, 2);
    text(fmt(L"Angen\u00e4herte Vorschau. Entspricht normalem SDR-Wei\u00df von etwa %.0f Nits. Richtwert: dunkler Raum 44, heller Raum 65 bis 80.", A.tMid / pow(.5, 2.2)), x, sy + 24, w, 13, DIM);
}
static void pageFine(float x, float y, float w, float h) {
    text(L"Abgleich mit der NVIDIA App", x, y, w, 28, TXT, true);
    if (button(L"NVIDIA App \u00f6ffnen", x + w - 180, y + 2, 180, true)) openNvidia();
    if (A.blocked) text(L"Der RTX-HDR-Filter ist gerade belegt, der Treiber vergibt ihn nur einmal. Schlie\u00dfe Tabs und Programme mit laufenden Videos. Sobald er frei ist, wird automatisch gemessen.", x, y + 40, w, 14, AMB);
    else text(L"Trage die Zielwerte unter System \u2192 Video \u2192 HDR ein und best\u00e4tige mit OK. Das Programm misst danach automatisch neu.", x, y + 44, w, 15, TXT);
    float ty = y + 84; const float c1 = x + 16, c2 = x + w * .24f, c3 = x + w * .36f, c4 = x + w * .56f; box(R(x, ty, w, 176), PANEL, 8);
    text(L"Regler", c1, ty + 10, 200, 12, DIM); text(L"Jetzt", c2, ty + 10, 100, 12, DIM); text(L"Gemessen", c3, ty + 10, 200, 12, DIM); text(L"N\u00e4chster Schritt", c4, ty + 10, 300, 12, DIM);
    bool pmok = false;
    auto row = [&](int i, const wchar_t* k, const wstring& now, const wstring& me, const wstring& todo, bool ok) { float yy = ty + 32 + i * 35; A.dc->DrawLine({ x + 16,yy }, { x + w - 16,yy }, br(LINE), 1); text(k, c1, yy + 8, w * .22f, 14, TXT); text(now, c2, yy + 8, 110, 14, TXT, true); text(me, c3, yy + 8, w * .2f, 14, TXT); text(wstring(ok ? L"\u2713  " : L"") + tr(todo.c_str()), c4, yy + 8, w * .43f, 14, ok ? Col{ 100,190,8 } : AMB, true); };
    if (A.set.found && (A.meas.ok || A.busy)) {
        const bool have = A.meas.ok && !A.busy; const wstring none = L"\u2026";
        bool p = A.set.peak == (int)lround(A.tPeak), m = A.set.mid == (int)lround(A.tMid); pmok = p && m;
        row(0, L"Max. Helligkeit", fmt(L"%d Nits", A.set.peak), have ? fmt(L"%.0f Nits", A.meas.peak) : none, p ? (have && A.meas.peak < A.set.peak * .93 ? L"passt (Treiber begrenzt die Ausgabe)" : L"passt") : fmt(L"auf %.0f Nits stellen", A.tPeak), p);
        row(1, L"Mittlere Graustufen", fmt(L"%d Nits", A.set.mid), have ? fmt(L"%.1f Nits", A.meas.mid) : none, m ? L"passt" : fmt(L"auf %.0f Nits stellen", A.tMid), m);
        int v; auto todo = [&](bool con, double is, double goal, double tol, bool& ok) -> wstring { if (!have) { ok = false; return L"wartet auf die Messung"; } ok = pmok && fabs(is - goal) <= tol; if (!pmok) return L"zuerst die oberen Werte setzen"; if (!con && fabs(A.meas.gamma - A.tGamma) > .05) return L"zuerst den Kontrast abschlie\u00dfen"; if (ok) return L"passt"; if (suggest(con, goal, v)) return fmt(L"auf %+d stellen (berechnet)", v); return is < goal ? L"um 10 erh\u00f6hen, dann neu messen" : L"um 10 senken, dann neu messen"; };
        bool ok; auto sg = [](int q) { return q ? fmt(L"%+d", q) : wstring(L"0"); }; wstring t = todo(true, A.meas.gamma, A.tGamma, .05, ok); row(2, L"Kontrast", sg(A.set.contrast), have ? fmt(L"Schatten-Gamma %.2f", A.meas.gamma) : none, t, ok);
        t = todo(false, A.meas.sat, 100, 3, ok); row(3, L"S\u00e4ttigung", sg(A.set.sat), have ? fmt(L"%.0f %% vom Original", A.meas.sat) : none, t, ok);
    } else text(A.meas.ok ? L"NVIDIA-Einstellungen nicht gefunden. Schalte RTX Video HDR in der NVIDIA App ein." : A.meas.err, c1, ty + 50, w - 32, 14, AMB);
    float by = ty + 188; text(L"Schatten:", x, by + 8, 70, 14, DIM); const wchar_t* nm[] = { L"Heller (2,0)",L"Neutral (2,2)",L"Kino (2,4)" };
    for (int i = 0; i < 3; i++) { double g = 2 + i * .2; if (button(nm[i], x + 76 + i * 128.f, by, 120, false, fabs(A.tGamma - g) < .05)) { A.tGamma = g; A.refDirty = true; saveIni(); } }
    if (button(L"Neu messen", x + w - 110, by, 110)) remeasure(); if (button(L"Eigenes Bild", x + w - 228, by, 110)) openImage();
    if (A.refDirty) buildRef();
    float iy = by + 50, ih = h - (iy - y) - 8, cw = std::min(w * .34f, 420.f); auto r = fit(x, iy, w - cw - 16, ih); float shift = r.left - x; r.left -= shift; r.right -= shift;
    if (A.click && over(r)) A.active = 9; if (A.active == 9 && A.down) A.split = std::clamp((A.mx - r.left) / (r.right - r.left), 0.f, 1.f); float sp = (float)A.split;
    image(A.bmpRef.Get(), r, 0, sp); image(A.bmpRtx.Get(), r, sp, 1); float lx = r.left + (r.right - r.left) * sp; box(R(lx - 1, r.top, 2, r.bottom - r.top), TXT);
    auto tag = [&](const wchar_t* s, float X, float ww) { box(R(X, r.top + 8, ww, 24), { .5f,.5f,.5f }, 4); text(s, X, r.top + 12, ww, 12, TXT, true, 1); }; if (sp > .15f) tag(L"Ziel", r.left + 8, 48); if (sp < .8f) tag(L"RTX HDR", r.right - 84, 76);
    curve(R(r.right + 16, iy, x + w - r.right - 16, r.bottom - r.top));
}
static void draw() {
    auto dc = A.dc.Get(); dc->BeginDraw(); dc->SetTransform(D2D1::Matrix3x2F::Scale(A.scale, A.scale)); dc->Clear(D2D1::ColorF(BG.r / 80, BG.g / 80, BG.b / 80)); A.focus = 0;
    const wchar_t* steps[] = { L"Start",L"1  Max. Helligkeit",L"2  Mittlere Graustufen",L"3  Abgleich" }; int go = A.page; box(R(0, 0, 220, A.h), { 1.8f,1.9f,1.85f });
    text(L"RTX Video HDR", 24, 28, 180, 16, TXT, true); text(L"Kalibrierung", 24, 50, 180, 13, DIM);
    for (int i = 0; i < 4; i++) { auto r = R(12, 96 + i * 44.f, 196, 38); if (i == A.page || over(r)) box(r, i == A.page ? Col{ 9,13,5 } : Col{ 5,5,5 }, 6); if (i == A.page) box(R(12, 104 + i * 44.f, 3, 22), GRN); text(steps[i], 28, 105 + i * 44.f, 180, 14, i == A.page ? TXT : DIM, i == A.page); if (over(r) && A.click) go = i; }
    for (int i = 0; i < 2; i++) if (button(i ? L"English" : L"Deutsch", 20 + i * 92.f, A.h - 112, 86, false, gEnglish == !!i)) { gEnglish = !!i; saveIni(); if (A.hwnd) { SetWindowTextW(A.hwnd, tr(L"RTX Video HDR Kalibrierung")); InvalidateRect(A.hwnd, 0, 0); } }
    text(L"F11  Vollbild\nEsc  Vollbild beenden", 24, A.h - 60, 190, 12, DIM);
    float x = 252, y = 28, w = A.w - x - 32, h = A.h - y - 76;
    if (A.page == 0) pageStart(x, y, w, h); else if (A.page == 1) pagePeak(x, y, w, h); else if (A.page == 2) pageMid(x, y, w, h); else pageFine(x, y, w, h);
    if (A.page > 0 && button(L"Zur\u00fcck", x, A.h - 56, 110)) go = A.page - 1;
    if (A.page < 3 && button(A.page == 0 ? L"Kalibrierung starten" : L"\u00dcbernehmen und weiter", x + w - 210, A.h - 56, 210, true)) { if (A.page == 1) A.setPeak = true; if (A.page == 2) A.setMid = true; saveIni(); go = A.page + 1; }
    dc->EndDraw(); A.click = false; if (go != A.page) { A.page = go; A.active = 0; if (A.hwnd) InvalidateRect(A.hwnd, 0, 0); }
}

// ---------- Fenster ----------
static bool initGraphics() {
    auto ad = nvAdapter(); D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(ad.Get(), ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &A.d3d, &fl, &A.ctx); if (FAILED(hr)) return false;
    ComPtr<ID2D1Factory1> f; ComPtr<IDXGIDevice> dx; ComPtr<ID2D1Device> dd; D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&f)); A.d3d.As(&dx);
    if (!f || FAILED(f->CreateDevice(dx.Get(), &dd)) || FAILED(dd->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &A.dc))) return false;
    A.dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE); A.dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &A.br); return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)A.dw.GetAddressOf()));
}
static void bindTarget(IDXGISurface* s) { D2D1_BITMAP_PROPERTIES1 p = { {DXGI_FORMAT_R16G16B16A16_FLOAT,D2D1_ALPHA_MODE_IGNORE},96,96,D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,nullptr }; A.dc->CreateBitmapFromDxgiSurface(s, &p, &A.target); A.dc->SetTarget(A.target.Get()); }
static void resize() {
    RECT r; GetClientRect(A.hwnd, &r); if (!r.right || !r.bottom || !A.dc) return; A.dc->SetTarget(0); A.target.Reset();
    if (!A.sc) {
        ComPtr<IDXGIDevice> dx; A.d3d.As(&dx); ComPtr<IDXGIAdapter> a; dx->GetAdapter(&a); ComPtr<IDXGIFactory2> f; a->GetParent(IID_PPV_ARGS(&f));
        DXGI_SWAP_CHAIN_DESC1 d = {}; d.Width = r.right; d.Height = r.bottom; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 2; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Scaling = DXGI_SCALING_NONE;
        ComPtr<IDXGISwapChain1> s; if (FAILED(f->CreateSwapChainForHwnd(A.d3d.Get(), A.hwnd, &d, 0, 0, &s))) return; s.As(&A.sc); f->MakeWindowAssociation(A.hwnd, DXGI_MWA_NO_ALT_ENTER); A.sc->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
    } else A.sc->ResizeBuffers(0, r.right, r.bottom, DXGI_FORMAT_UNKNOWN, 0);
    ComPtr<IDXGISurface> s; A.sc->GetBuffer(0, IID_PPV_ARGS(&s)); bindTarget(s.Get());
    // Mindestens 1060x720 logische Pixel, sonst verkleinern
    float dpi = GetDpiForWindow(A.hwnd) / 96.f; A.scale = std::min(dpi, std::min(r.right / 1060.f, r.bottom / 720.f)); A.w = r.right / A.scale; A.h = r.bottom / A.scale;
}
static void toggleFull() {
    A.full = !A.full; DWORD st = GetWindowLongW(A.hwnd, GWL_STYLE);
    if (A.full) { GetWindowPlacement(A.hwnd, &A.wp); MONITORINFO m = { sizeof m }; GetMonitorInfoW(MonitorFromWindow(A.hwnd, MONITOR_DEFAULTTONEAREST), &m); SetWindowLongW(A.hwnd, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW); SetWindowPos(A.hwnd, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED); }
    else { SetWindowLongW(A.hwnd, GWL_STYLE, st | WS_OVERLAPPEDWINDOW); SetWindowPlacement(A.hwnd, &A.wp); SetWindowPos(A.hwnd, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED); }
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto mouse = [&] { A.mx = GET_X_LPARAM(lp) / A.scale; A.my = GET_Y_LPARAM(lp) / A.scale; InvalidateRect(h, 0, 0); };
    switch (m) {
    case WM_SIZE: if (A.hwnd && wp != SIZE_MINIMIZED) { resize(); InvalidateRect(h, 0, 0); } return 0;
    case WM_DPICHANGED: { RECT* r = (RECT*)lp; SetWindowPos(h, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER); return 0; }
    case WM_MOUSEMOVE: mouse(); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); A.down = A.click = true; mouse(); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); A.down = false; A.active = 0; mouse(); saveIni(); return 0;
    case WM_KEYDOWN: {
        int d = wp == VK_RIGHT ? 1 : wp == VK_LEFT ? -1 : 0;
        if (wp == VK_F11 || (wp == VK_ESCAPE && A.full)) toggleFull();
        else if (d && A.focus == 1) { A.tPeak = std::clamp(A.tPeak + d * 10, 400., 1500.); A.setPeak = A.refDirty = true; saveIni(); }
        else if (d && A.focus == 2) { A.tMid = std::clamp(A.tMid + d, 10., 100.); A.setMid = A.refDirty = true; saveIni(); }
        InvalidateRect(h, 0, 0); return 0; }
    case WM_BLOCKED: if ((int)wp == gGen) { A.blocked = true; InvalidateRect(h, 0, 0); } return 0;
    case WM_MEASURED: { Job* j = (Job*)lp; if ((int)wp == gGen) { A.busy = A.blocked = false; applyJob(*j); InvalidateRect(h, 0, 0); } delete j; return 0; }
    case WM_TIMER: { bool o = A.hdr; checkDisplay(); if (Settings n = readSettings(); !(n == A.set)) { A.set = n; remeasure(); InvalidateRect(h, 0, 0); } else if (o != A.hdr) InvalidateRect(h, 0, 0); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(h, 0); if (A.sc && A.target) { draw(); if (A.sc) { HRESULT hr = A.sc->Present(1, 0); if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { MessageBoxW(h, tr(L"Der Grafiktreiber wurde neu gestartet. Bitte das Programm neu \u00f6ffnen."), L"RTX Video HDR", MB_ICONWARNING); DestroyWindow(h); } } } return 0;
    case WM_DESTROY: saveIni(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void out(const wstring& s) { char b[2048]; WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, b, sizeof b, 0, 0); puts(b); }
// Testmodus: Seite ohne Fenster rendern und als PNG speichern (HDR auf SDR begrenzt)
static int shot(const wchar_t* path, int page, int w, int h, float k) {
    A.page = page; A.w = w / k; A.h = h / k; A.scale = k; D3D11_TEXTURE2D_DESC t = { (UINT)w,(UINT)h,1,1,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0 }; ComPtr<ID3D11Texture2D> a, b; A.d3d->CreateTexture2D(&t, 0, &a); t.BindFlags = 0; t.Usage = D3D11_USAGE_STAGING; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ; A.d3d->CreateTexture2D(&t, 0, &b);
    ComPtr<IDXGISurface> s; a.As(&s); bindTarget(s.Get()); draw(); A.ctx->CopyResource(b.Get(), a.Get()); D3D11_MAPPED_SUBRESOURCE m; if (FAILED(A.ctx->Map(b.Get(), 0, D3D11_MAP_READ, 0, &m))) return 1;
    auto hf = [](unsigned short v) { int e = (v >> 10) & 31, f = v & 1023; double d = e ? ldexp(1 + f / 1024., e - 15) : ldexp(f / 1024., -14); return v >> 15 ? -d : d; }; std::vector<BYTE> o(w * h * 3); double mx = 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 3; c++) { double n = 80 * hf(((unsigned short*)((BYTE*)m.pData + y * m.RowPitch))[x * 4 + c]); mx = std::max(mx, n); o[(y * w + x) * 3 + 2 - c] = b8(pow(std::clamp(n / 203, 0., 1.), 1 / 2.2)); }
    out(fmt(L"Seite %d: hellster Pixel %.0f Nits", page, mx)); ComPtr<IWICImagingFactory> wf; CoCreateInstance(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wf)); ComPtr<IWICStream> st; wf->CreateStream(&st); st->InitializeFromFilename(path, GENERIC_WRITE); ComPtr<IWICBitmapEncoder> e; wf->CreateEncoder(GUID_ContainerFormatPng, 0, &e); e->Initialize(st.Get(), WICBitmapEncoderNoCache); ComPtr<IWICBitmapFrameEncode> fr; e->CreateNewFrame(&fr, 0); fr->Initialize(0); fr->SetSize(w, h); WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR; fr->SetPixelFormat(&pf); fr->WritePixels(h, w * 3, (UINT)o.size(), o.data()); fr->Commit(); return FAILED(e->Commit());
}
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); CoInitializeEx(0, COINIT_APARTMENTTHREADED); int ac; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &ac);
    if (ac > 1 && AttachConsole(ATTACH_PARENT_PROCESS)) { FILE* f; if (!GetFileType(GetStdHandle(STD_OUTPUT_HANDLE))) freopen_s(&f, "CONOUT$", "w", stdout); }
    if (!initGraphics()) { MessageBoxW(0, tr(L"Direct3D konnte nicht gestartet werden."), L"RTX Video HDR", MB_ICONERROR); return 1; }
    A.img = sceneImage(); A.set = readSettings(); loadIni(); for (int i = 1; i + 1 < ac; i++) if (!wcscmp(av[i], L"--lang")) gEnglish = !wcscmp(av[i + 1], L"en");
    checkDisplay(); if (ac > 1) { Job j = measureJob(A.img, 8000, [] {}, [] { return false; }); applyJob(j); }
    if (ac > 1 && (!wcscmp(av[1], L"--messen") || !wcscmp(av[1], L"--measure"))) {
        if (!A.meas.ok) { out(wstring(tr(L"Fehler")) + L": " + tr(A.meas.err.c_str())); return 1; }
        out(fmt(L"Regler: %d / %d / %+d / %+d", A.set.peak, A.set.mid, A.set.contrast, A.set.sat));
        out(fmt(L"Spitze %.1f  Mittelgrau %.1f  Schatten-Gamma %.3f  S\u00e4ttigung %.1f %%", A.meas.peak, A.meas.mid, A.meas.gamma, A.meas.sat));
        for (int i = 0; i < NG; i++) out(fmt(L"%3d %%  %7.2f  ", i * 5, A.meas.grey[i]) + tr(L"Ziel") + fmt(L" %7.2f", targetNits(i / 20., A.tPeak, A.tMid, A.tGamma)));
        return 0;
    }
    if (ac > 3 && (!wcscmp(av[1], L"--bild") || !wcscmp(av[1], L"--image"))) return shot(av[2], _wtoi(av[3]), ac > 4 ? _wtoi(av[4]) : 1280, ac > 5 ? _wtoi(av[5]) : 800, 1);
    WNDCLASSW wc = {}; wc.lpfnWndProc = proc; wc.hInstance = hi; wc.hCursor = LoadCursor(0, IDC_ARROW); wc.lpszClassName = L"RtxHdrKalibrierung"; RegisterClassW(&wc);
    HWND h = CreateWindowW(wc.lpszClassName, tr(L"RTX Video HDR Kalibrierung"), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 860, 0, 0, hi, 0); float k = GetDpiForWindow(h) / 96.f; MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    int mw = mi.rcWork.right - mi.rcWork.left, mh = mi.rcWork.bottom - mi.rcWork.top, ww = std::min((int)(1340 * k), mw), wh = std::min((int)(900 * k), mh); SetWindowPos(h, 0, mi.rcWork.left + (mw - ww) / 2, mi.rcWork.top + (mh - wh) / 2, ww, wh, SWP_NOZORDER);
    A.hwnd = h; resize(); if (!A.sc) { MessageBoxW(0, tr(L"Das HDR-Fenster konnte nicht angelegt werden."), L"RTX Video HDR", MB_ICONERROR); return 1; }
    checkDisplay(); remeasure(); ShowWindow(h, show); SetTimer(h, 1, 700, 0); MSG m; while (GetMessageW(&m, 0, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); } return 0;
}
