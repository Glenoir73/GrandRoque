// SPDX-License-Identifier: GPL-3.0-or-later
// WinMain.cpp — Échecs pour Windows 11 : fenêtre Win32, dessin Direct2D + DirectWrite
//
// Réalise la toile (ui::Canvas) et les services (ui::Host) de l'interface commune
// (desktop/ui/AppCore.cpp, partagée avec la version Linux), et transmet à celle-ci les
// messages de la fenêtre.
// Barre de titre personnalisée : la zone client couvre toute la fenêtre ; WM_NCHITTEST indique à
// Windows les zones de déplacement et les boutons système (HTMAXBUTTON active les dispositions
// d'ancrage de Windows 11). DPI par écran (V2).
#ifndef UNICODE
#define UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <d2d1_1.h>
#include <dwrite_1.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "../../desktop/ui/AppCore.h"
#include "../../desktop/ui/Lang.h"
#include "../resource.h"
#include "http_winhttp.h"
#include "../../core/game/langue.h"

#ifdef _MSC_VER
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "winhttp.lib")
#endif

using namespace ui;

namespace {

template <class T>
class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    T*   get() const { return p_; }
    T**  put() { reset(); return &p_; }
    T*   operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
private:
    T* p_ = nullptr;
};

constexpr UINT  WM_APP_POST = WM_APP + 1;   // LPARAM = std::function<void()>* (Host::post)
constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr auto  kColorFont = static_cast<D2D1_DRAW_TEXT_OPTIONS>(4);   // D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT
constexpr float TITLE_H = 40;

D2D1_COLOR_F d2c(ColorF c) { return D2D1_COLOR_F{ c.r, c.g, c.b, c.a }; }
D2D1_RECT_F d2r(const RectF& r) { return D2D1::RectF(r.left, r.top, r.right, r.bottom); }
D2D1_POINT_2F d2p(PointF p) { return D2D1::Point2F(p.x, p.y); }

// ===========================================================================
// Toile Direct2D
class D2DCanvas : public Canvas {
public:
    bool init() {
        D2D1_FACTORY_OPTIONS opts{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opts,
                                     reinterpret_cast<void**>(d2d_.put()))))
            return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(dwrite_.put()))))
            return false;
        // Police de Windows 11 si disponible
        Com<IDWriteFontCollection> fonts;
        if (SUCCEEDED(dwrite_->GetSystemFontCollection(fonts.put(), FALSE))) {
            UINT32 idx; BOOL exists = FALSE;
            if (SUCCEEDED(fonts->FindFamilyName(L"Segoe UI Variable Text", &idx, &exists)) && exists)
                uiFamily_ = L"Segoe UI Variable Text";
        }
        return true;
    }

    bool begin(HWND hwnd, float dpi) {
        if (!rt_) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
            if (FAILED(d2d_->CreateHwndRenderTarget(
                    props, D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top)), rt_.put())))
                return false;
            rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0), brush_.put());
        }
        rt_->BeginDraw();
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
        return true;
    }
    void end() {
        if (rt_ && rt_->EndDraw() == HRESULT(D2DERR_RECREATE_TARGET)) discard();
    }
    void resize(UINT w, UINT h) { if (rt_) rt_->Resize(D2D1::SizeU(w, h)); }
    void setDpi(float dpi) { if (rt_) rt_->SetDpi(dpi, dpi); }
    void discard() { radial_.clear(); brush_.reset(); rt_.reset(); }

    // --- Canvas
    FontId font(float size, FontWeight weight, FontFamily family) override {
        const auto key = std::make_tuple(size, int(weight), int(family));
        auto it = fontIds_.find(key);
        if (it != fontIds_.end()) return it->second;
        const wchar_t* fam = family == FontFamily::Symbol ? L"Segoe UI Symbol"
                           : family == FontFamily::Emoji  ? L"Segoe UI Emoji" : uiFamily_.c_str();
        const DWRITE_FONT_WEIGHT w = weight == FontWeight::Bold ? DWRITE_FONT_WEIGHT_BOLD
                                   : weight == FontWeight::SemiBold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        IDWriteTextFormat* f = nullptr;
        dwrite_->CreateTextFormat(fam, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"fr-fr", &f);
        formats_.emplace_back();
        *formats_.back().put() = f;
        const FontId id = FontId(formats_.size());   // 0 = aucune police
        fontIds_[key] = id;
        return id;
    }
    void clear(ColorF c) override { rt_->Clear(d2c(c)); }
    void fillRect(const RectF& r, ColorF c) override { col(c); rt_->FillRectangle(d2r(r), brush_.get()); }
    void strokeRect(const RectF& r, ColorF c, float w) override { col(c); rt_->DrawRectangle(d2r(r), brush_.get(), w); }
    void fillRoundRect(const RectF& r, float radius, ColorF c) override {
        col(c);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(d2r(r), radius, radius), brush_.get());
    }
    void strokeRoundRect(const RectF& r, float radius, ColorF c, float w) override {
        col(c);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(d2r(r), radius, radius), brush_.get(), w);
    }
    void fillEllipse(PointF p, float rx, float ry, ColorF c) override {
        col(c);
        rt_->FillEllipse(D2D1::Ellipse(d2p(p), rx, ry), brush_.get());
    }
    void strokeEllipse(PointF p, float rx, float ry, ColorF c, float w) override {
        col(c);
        rt_->DrawEllipse(D2D1::Ellipse(d2p(p), rx, ry), brush_.get(), w);
    }
    void fillRadialDisc(PointF c, float r, PointF gc, float gr, ColorF c0, ColorF c1, float opacity) override {
        ID2D1RadialGradientBrush* g = radialBrush(c0, c1);
        if (!g) return;
        g->SetCenter(d2p(gc));
        g->SetGradientOriginOffset(D2D1::Point2F(0, 0));
        g->SetRadiusX(gr);
        g->SetRadiusY(gr);
        g->SetOpacity(opacity);
        rt_->FillEllipse(D2D1::Ellipse(d2p(c), r, r), g);
    }
    void line(PointF a, PointF b, ColorF c, float w) override { col(c); rt_->DrawLine(d2p(a), d2p(b), brush_.get(), w); }
    void polyline(const PointF* pts, int n, ColorF c, float w) override {
        if (n < 2) return;
        Com<ID2D1PathGeometry> g;
        Com<ID2D1GeometrySink> sink;
        if (FAILED(d2d_->CreatePathGeometry(g.put())) || FAILED(g->Open(sink.put()))) return;
        sink->BeginFigure(d2p(pts[0]), D2D1_FIGURE_BEGIN_HOLLOW);
        for (int i = 1; i < n; ++i) sink->AddLine(d2p(pts[i]));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        col(c);
        rt_->DrawGeometry(g.get(), brush_.get(), w);
    }
    void text(const std::wstring& s, const RectF& r, FontId f, ColorF c, TextAlign align, ParaAlign palign, bool wrap,
              bool colorFont) override {
        IDWriteTextFormat* fmt = format(f);
        if (!fmt || s.empty()) return;
        fmt->SetTextAlignment(align == TextAlign::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                              : align == TextAlign::Trailing ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        fmt->SetParagraphAlignment(palign == ParaAlign::Near ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                                   : palign == ParaAlign::Far ? DWRITE_PARAGRAPH_ALIGNMENT_FAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        col(c);
        rt_->DrawText(s.c_str(), UINT32(s.size()), fmt, d2r(r), brush_.get(), colorFont ? kColorFont : D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    SizeF measure(const std::wstring& s, FontId f, float maxWidth, bool wrap) override {
        IDWriteTextFormat* fmt = format(f);
        Com<IDWriteTextLayout> layout;
        if (!fmt || FAILED(dwrite_->CreateTextLayout(s.c_str(), UINT32(s.size()), fmt, maxWidth, 10000, layout.put())))
            return SizeF{ 60, 20 };
        layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TEXT_METRICS m{};
        layout->GetMetrics(&m);
        return SizeF{ m.width, m.height };
    }
    void chessPiece(int type, PointF c, float em, ColorF fill, ColorF stroke, float strokeW, ColorF shadow,
                    float opacity) override {
        if (!piecesReady_) createPieceGeometries();
        if (type < 0 || type >= 6 || !pieceGeo_[type]) return;
        const D2D1_RECT_F& b = pieceBox_[type];
        const float k = em / kPieceRef;
        const float gx = (b.left + b.right) * 0.5f, gy = (b.top + b.bottom) * 0.5f;
        D2D1_MATRIX_3X2_F before;
        rt_->GetTransform(&before);
        const D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Translation(-gx, -gy) * D2D1::Matrix3x2F::Scale(k, k) *
                                    D2D1::Matrix3x2F::Translation(c.x, c.y) * before;
        auto withOpacity = [opacity](ColorF x) { x.a *= opacity; return x; };
        // 1. ombre portée, 1 DIP plus bas ; 2. contour, SOUS le remplissage ; 3. remplissage
        if (shadow.a > 0) {
            rt_->SetTransform(D2D1::Matrix3x2F::Translation(0.f, 1.f / k) * m);
            col(withOpacity(shadow));
            rt_->FillGeometry(pieceGeo_[type].get(), brush_.get());
        }
        rt_->SetTransform(m);
        col(withOpacity(stroke));
        rt_->DrawGeometry(pieceGeo_[type].get(), brush_.get(), strokeW / k);
        col(withOpacity(fill));
        rt_->FillGeometry(pieceGeo_[type].get(), brush_.get());
        rt_->SetTransform(before);
    }

    void pushClip(const RectF& r) override {
        rt_->PushAxisAlignedClip(d2r(r), D2D1_ANTIALIAS_MODE_ALIASED);
        clipLayer_.push_back(false);
    }
    void pushRoundClip(const RectF& r, float radius) override {
        Com<ID2D1RoundedRectangleGeometry> clip;
        d2d_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(d2r(r), radius, radius), clip.put());
        rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip.get()), nullptr);
        clipLayer_.push_back(true);
    }
    void popClip() override {
        if (clipLayer_.empty()) return;
        if (clipLayer_.back()) rt_->PopLayer();
        else rt_->PopAxisAlignedClip();
        clipLayer_.pop_back();
    }

private:
    // Les glyphes d'échecs pleins (U+265F…U+265A) ne sont pas dans la police d'interface : on prend
    // la première police installée qui contient le roi, et on trace chaque glyphe une fois pour
    // toutes en géométrie (taille de référence kPieceRef), mise ensuite à l'échelle par transformation.
    static constexpr float kPieceRef = 100.f;
    void createPieceGeometries() {
        piecesReady_ = true;
        static const wchar_t* fonts[] = { L"Segoe UI Symbol", L"Segoe UI Historic", L"Arial Unicode MS", L"DejaVu Sans",
                                          L"Segoe UI Emoji" };
        static const UINT32 cps[6] = { 0x265F, 0x265E, 0x265D, 0x265C, 0x265B, 0x265A };
        Com<IDWriteFontCollection> coll;
        if (FAILED(dwrite_->GetSystemFontCollection(coll.put(), FALSE))) return;
        Com<IDWriteFontFace> face;
        for (const wchar_t* name : fonts) {
            UINT32 idx = 0; BOOL exists = FALSE;
            if (FAILED(coll->FindFamilyName(name, &idx, &exists)) || !exists) continue;
            Com<IDWriteFontFamily> fam;
            Com<IDWriteFont> font;
            Com<IDWriteFontFace> cand;
            if (FAILED(coll->GetFontFamily(idx, fam.put())) ||
                FAILED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, font.put())) ||
                FAILED(font->CreateFontFace(cand.put())))
                continue;
            UINT16 g = 0;
            UINT32 cp = cps[5];
            if (SUCCEEDED(cand->GetGlyphIndices(&cp, 1, &g)) && g != 0) { *face.put() = cand.get(); cand.get()->AddRef(); break; }
        }
        if (!face) return;
        for (int t = 0; t < 6; ++t) {
            UINT16 g = 0;
            UINT32 cp = cps[t];
            if (FAILED(face->GetGlyphIndices(&cp, 1, &g)) || g == 0) continue;
            Com<ID2D1PathGeometry> geo;
            Com<ID2D1GeometrySink> sink;
            if (FAILED(d2d_->CreatePathGeometry(geo.put())) || FAILED(geo->Open(sink.put()))) continue;
            const HRESULT hr = face->GetGlyphRunOutline(kPieceRef, &g, nullptr, nullptr, 1, FALSE, FALSE, sink.get());
            sink->Close();
            D2D1_RECT_F box{};
            if (FAILED(hr) || FAILED(geo->GetBounds(nullptr, &box))) continue;
            pieceBox_[t] = box;
            *pieceGeo_[t].put() = geo.get();
            geo.get()->AddRef();
        }
    }

    void col(ColorF c) { brush_->SetColor(d2c(c)); }
    IDWriteTextFormat* format(FontId f) const { return (f > 0 && size_t(f) <= formats_.size()) ? formats_[size_t(f) - 1].get() : nullptr; }
    ID2D1RadialGradientBrush* radialBrush(ColorF c0, ColorF c1) {
        const auto key = std::make_tuple(c0.r, c0.g, c0.b, c0.a, c1.r, c1.g, c1.b, c1.a);
        auto it = radial_.find(key);
        if (it != radial_.end()) return it->second.brush.get();
        Radial& r = radial_[key];
        D2D1_GRADIENT_STOP st[2] = { { 0.f, d2c(c0) }, { 1.f, d2c(c1) } };
        rt_->CreateGradientStopCollection(st, 2, r.stops.put());
        D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES rp = D2D1::RadialGradientBrushProperties(D2D1::Point2F(), D2D1::Point2F(), 1, 1);
        rt_->CreateRadialGradientBrush(rp, r.stops.get(), r.brush.put());
        return r.brush.get();
    }
    struct Radial { Com<ID2D1GradientStopCollection> stops; Com<ID2D1RadialGradientBrush> brush; };

    Com<ID2D1Factory1>         d2d_;
    Com<IDWriteFactory>        dwrite_;
    Com<ID2D1HwndRenderTarget> rt_;
    Com<ID2D1SolidColorBrush>  brush_;
    std::wstring uiFamily_ = L"Segoe UI";
    std::deque<Com<IDWriteTextFormat>> formats_;   // deque : les éléments ne sont jamais déplacés
    std::map<std::tuple<float, int, int>, FontId> fontIds_;
    std::map<std::tuple<float, float, float, float, float, float, float, float>, Radial> radial_;
    std::vector<bool> clipLayer_;
    bool piecesReady_ = false;
    Com<ID2D1PathGeometry> pieceGeo_[6];
    D2D1_RECT_F pieceBox_[6] = {};
};

// ===========================================================================
// Position et taille de la fenêtre (registre)
bool loadPlacement(WINDOWPLACEMENT& wp) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\QuidamTools\\Echecs", 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    DWORD size = sizeof(wp), type = 0;
    bool ok = RegQueryValueExW(key, L"Placement", nullptr, &type, reinterpret_cast<BYTE*>(&wp), &size) == ERROR_SUCCESS &&
              type == REG_BINARY && size == sizeof(wp) && wp.length == sizeof(wp);
    RegCloseKey(key);
    return ok;
}
void savePlacement(const WINDOWPLACEMENT& wp) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\QuidamTools\\Echecs", 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    RegSetValueExW(key, L"Placement", 0, REG_BINARY, reinterpret_cast<const BYTE*>(&wp), sizeof(wp));
    RegCloseKey(key);
}

// ===========================================================================
// Fenêtre et services
class WinApp : public Host {
public:
    int run(HINSTANCE inst, int show);

    // --- Host
    SizeF clientSize() const override {
        RECT rc;
        GetClientRect(hwnd_, &rc);
        return SizeF{ (rc.right - rc.left) * 96.f / dpi_, (rc.bottom - rc.top) * 96.f / dpi_ };
    }
    void invalidate() override { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }
    void setTimer(int id, int ms) override { SetTimer(hwnd_, UINT_PTR(id), UINT(ms), nullptr); }
    void killTimer(int id) override { KillTimer(hwnd_, UINT_PTR(id)); }
    void post(std::function<void()> f) override {
        auto* p = new std::function<void()>(std::move(f));
        if (!PostMessageW(hwnd_, WM_APP_POST, 0, reinterpret_cast<LPARAM>(p))) delete p;
    }
    unsigned popupMenu(const std::vector<MenuItem>& items, float x, float y) override {
        HMENU m = buildMenu(items);
        UpdateWindow(hwnd_);
        POINT p{ LONG(std::lround(x * dpi_ / 96.f)), LONG(std::lround(y * dpi_ / 96.f)) };
        ClientToScreen(hwnd_, &p);
        const UINT cmd = UINT(TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, hwnd_, nullptr));
        DestroyMenu(m);   // détruit aussi les sous-menus
        return cmd;
    }
    std::wstring clipboardText() override {
        std::wstring s;
        if (!OpenClipboard(hwnd_)) return s;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) {
                s = std::wstring(p, wcsnlen(p, 4096));
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
        return s;
    }
    void setClipboardText(const std::wstring& s) override {
        if (!OpenClipboard(hwnd_)) return;
        EmptyClipboard();
        const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
        if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
            if (void* p = GlobalLock(h)) {
                std::memcpy(p, s.c_str(), bytes);
                GlobalUnlock(h);
                if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
            } else {
                GlobalFree(h);
            }
        }
        CloseClipboard();
    }
    void beep(bool positive) override { MessageBeep(positive ? MB_ICONASTERISK : MB_OK); }
    void playSound(const std::vector<uint8_t>& wav) override {
        // Le tampon appartient à l'application et vit aussi longtemps qu'elle
        PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
    bool systemDarkMode() const override {
        DWORD v = 1, size = sizeof(v);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
            return v == 0;
        return false;
    }
    void themeChanged(bool dark) override {
        BOOL b = dark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &b, sizeof(b));
        // Menus contextuels natifs en sombre (API non documentée d'uxtheme, ignorée si absente)
        static HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (ux) {
            using SetModeFn = int(WINAPI*)(int);
            using FlushFn = void(WINAPI*)();
            auto setMode = reinterpret_cast<SetModeFn>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
            auto flush = reinterpret_cast<FlushFn>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(136))));
            if (setMode) setMode(dark ? 2 : 3);   // ForceDark / ForceLight
            if (flush) flush();
        }
    }
    bool isActive() const override { return active_; }
    bool isMaximized() const override { return IsZoomed(hwnd_) != FALSE; }
    void minimize() override { ShowWindow(hwnd_, SW_MINIMIZE); }
    void toggleMaximize() override { ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE); }
    // Mode mini : petite fenêtre toujours au premier plan, en bas à droite de l'écran la
    // première fois, puis là où on l'a laissée (pour la session).
    void setMiniMode(bool on) override {
        if (on) {
            wpNormal_.length = sizeof(wpNormal_);
            GetWindowPlacement(hwnd_, &wpNormal_);
            if (IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
            RECT r = miniRect_;
            if (r.right <= r.left) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
                const float s = dpi_ / 96.f;
                const int w = int(340 * s), h = int(370 * s), m = int(24 * s);
                r = { mi.rcWork.right - w - m, mi.rcWork.bottom - h - m, mi.rcWork.right - m, mi.rcWork.bottom - m };
            }
            miniOn_ = true;
            SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        } else {
            GetWindowRect(hwnd_, &miniRect_);
            miniOn_ = false;
            SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetWindowPlacement(hwnd_, &wpNormal_);
        }
    }
    void close() override { PostMessageW(hwnd_, WM_CLOSE, 0, 0); }
    std::unique_ptr<online::Transport> makeTransport() override { return std::make_unique<TransportWinHttp>(); }

private:
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT hitTestNC(LPARAM lp);
    HMENU buildMenu(const std::vector<MenuItem>& items) {
        HMENU m = CreatePopupMenu();
        for (const MenuItem& it : items) {
            if (!it.sub.empty()) {
                AppendMenuW(m, MF_POPUP, UINT_PTR(buildMenu(it.sub)), it.label.c_str());
            } else if (it.id == 0 && it.label.empty()) {
                AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            } else {
                AppendMenuW(m, MF_STRING | (it.enabled ? 0 : MF_GRAYED) | (it.checked && !it.radio ? MF_CHECKED : 0), it.id,
                            it.label.c_str());
                if (it.radio && it.checked) CheckMenuRadioItem(m, it.id, it.id, it.id, MF_BYCOMMAND);
            }
        }
        return m;
    }
    void toDip(LPARAM l, float& x, float& y) const { x = GET_X_LPARAM(l) * 96.f / dpi_; y = GET_Y_LPARAM(l) * 96.f / dpi_; }

    HWND  hwnd_ = nullptr;
    float dpi_ = 96.f;
    bool  miniOn_ = false;
    WINDOWPLACEMENT wpNormal_{};
    RECT  miniRect_{};
    bool  active_ = true;
    bool  mouseTracked_ = false;
    CaptionHit pressed_ = CaptionHit::Client;   // bouton système enfoncé
    D2DCanvas canvas_;
    std::unique_ptr<AppCore> app_;
};

LRESULT CALLBACK WinApp::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WinApp* self = reinterpret_cast<WinApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<WinApp*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    return self ? self->handle(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT WinApp::hitTestNC(LPARAM lp) {
    LRESULT def = DefWindowProcW(hwnd_, WM_NCHITTEST, 0, lp);
    if (def != HTCLIENT) return def;
    POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    ScreenToClient(hwnd_, &p);
    const UINT dpi = UINT(dpi_);
    const int frame = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    RECT rc;
    GetClientRect(hwnd_, &rc);
    if (!IsZoomed(hwnd_) && p.y < frame) {
        if (p.x < frame * 2) return HTTOPLEFT;
        if (p.x > rc.right - frame * 2) return HTTOPRIGHT;
        return HTTOP;
    }
    switch (app_->captionHit(p.x * 96.f / dpi_, p.y * 96.f / dpi_)) {
    case CaptionHit::Close: return HTCLOSE;
    case CaptionHit::Maximize: return HTMAXBUTTON;
    case CaptionHit::Minimize: return HTMINBUTTON;
    case CaptionHit::Caption: return HTCAPTION;
    default: return HTCLIENT;
    }
}

LRESULT WinApp::handle(UINT msg, WPARAM wp, LPARAM lp) {
    auto nc = [](WPARAM w) {
        return w == HTMINBUTTON ? CaptionHit::Minimize : w == HTMAXBUTTON ? CaptionHit::Maximize
             : w == HTCLOSE ? CaptionHit::Close : CaptionHit::Client;
    };
    switch (msg) {
    case WM_CREATE:
        dpi_ = float(GetDpiForWindow(hwnd_));
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        return 0;

    case WM_NCCALCSIZE:
        if (wp) {
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
            const LONG top = p->rgrc[0].top;
            LRESULT r = DefWindowProcW(hwnd_, msg, wp, lp);
            if (r != 0) return r;
            p->rgrc[0].top = top;   // la zone client remonte jusqu'en haut de la fenêtre
            if (IsZoomed(hwnd_)) {
                const UINT dpi = GetDpiForWindow(hwnd_);
                p->rgrc[0].top += GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            }
            return 0;
        }
        break;

    case WM_NCHITTEST:
        if (!app_) break;
        return hitTestNC(lp);

    case WM_NCMOUSEMOVE: {
        if (app_) app_->setCaptionHover(nc(wp));
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
        tme.hwndTrack = hwnd_;
        TrackMouseEvent(&tme);
        break;
    }
    case WM_NCMOUSELEAVE:
        if (app_) { app_->setCaptionPressed(CaptionHit::Client); app_->setCaptionHover(CaptionHit::Client); }
        break;
    case WM_NCLBUTTONDBLCLK:
        // Double-clic sur la barre du mode mini : retour à la fenêtre normale (et non
        // « agrandir en plein écran », qui n'a pas de sens pour une incrustation).
        if (miniOn_ && wp == HTCAPTION && app_) { app_->toggleMini(); return 0; }
        break;
    case WM_NCLBUTTONDOWN:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            pressed_ = nc(wp);
            app_->setCaptionPressed(pressed_);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            const CaptionHit h = nc(wp);
            const bool fire = h == pressed_;
            pressed_ = CaptionHit::Client;
            app_->setCaptionPressed(CaptionHit::Client);
            app_->setCaptionHover(CaptionHit::Client);
            if (fire) {
                if (h == CaptionHit::Minimize) minimize();
                else if (h == CaptionHit::Maximize) toggleMaximize();
                else close();
            }
            return 0;
        }
        break;

    case WM_ACTIVATE:
        active_ = LOWORD(wp) != WA_INACTIVE;
        invalidate();
        break;

    case WM_NCACTIVATE:
        // Empêche Windows de redessiner l'ancienne barre de titre par-dessus la nôtre
        active_ = wp != FALSE;
        invalidate();
        return DefWindowProcW(hwnd_, msg, wp, -1);

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        if (app_ && canvas_.begin(hwnd_, dpi_)) {
            app_->render();
            canvas_.end();
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        canvas_.resize(LOWORD(lp), HIWORD(lp));
        invalidate();
        return 0;

    case WM_DPICHANGED: {
        dpi_ = float(HIWORD(wp));
        canvas_.setDpi(dpi_);
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        float s = (hwnd_ ? GetDpiForWindow(hwnd_) : 96) / 96.f;
        mmi->ptMinTrackSize.x = LONG((miniOn_ ? 220 : 780) * s);
        mmi->ptMinTrackSize.y = LONG((miniOn_ ? 250 : 620) * s);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (app_ && lp && std::wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) app_->systemThemeChanged();
        break;

    case WM_MOUSEMOVE: {
        if (!mouseTracked_) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            TrackMouseEvent(&tme);
            mouseTracked_ = true;
        }
        float x, y;
        toDip(lp, x, y);
        if (app_) { app_->setCaptionHover(CaptionHit::Client); app_->mouseMove(x, y); }
        return 0;
    }
    case WM_MOUSELEAVE:
        mouseTracked_ = false;
        if (app_) app_->mouseLeave();
        return 0;

    case WM_MOUSEWHEEL:
        if (app_) app_->wheel(GET_WHEEL_DELTA_WPARAM(wp) / 120.f);
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && app_) {
            SetCursor(LoadCursor(nullptr, app_->handCursor() ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_LBUTTONDOWN: {
        float x, y;
        toDip(lp, x, y);
        if (app_) app_->mouseDown(x, y);
        return 0;
    }
    case WM_KEYDOWN:
        if (app_) app_->key(int(wp), (GetKeyState(VK_CONTROL) & 0x8000) != 0, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        return 0;

    case WM_CHAR:
        if (app_) app_->character(wchar_t(wp));
        return 0;

    case WM_SYSCOMMAND:
        if (miniOn_ && (wp & 0xFFF0) == SC_MAXIMIZE && app_) { app_->toggleMini(); return 0; }
        // Alt seul ou Alt+lettre : ouvre nos menus (Alt+Espace garde le menu système)
        if ((wp & 0xFFF0) == SC_KEYMENU && app_) {
            // Lettres selon la langue (Partie/Game/Spiel…) : décidé par le cœur commun
            if (lp == 0) { app_->altMenu(0); return 0; }
            if (app_->altKey(wchar_t(lp))) return 0;
        }
        break;

    case WM_TIMER:
        if (app_) app_->timer(int(wp));
        return 0;

    case WM_APP_POST: {
        std::unique_ptr<std::function<void()>> f(reinterpret_cast<std::function<void()>*>(lp));
        if (app_ && f) (*f)();
        return 0;
    }

    case WM_CLOSE: {
        WINDOWPLACEMENT wpl{};
        wpl.length = sizeof(wpl);
        // Fermée en mode mini : c'est la position de la fenêtre NORMALE qu'on retient.
        if (miniOn_) savePlacement(wpNormal_);
        else if (GetWindowPlacement(hwnd_, &wpl)) savePlacement(wpl);
        break;
    }
    case WM_DESTROY:
        if (app_) app_->shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

int WinApp::run(HINSTANCE inst, int show) {
    if (!canvas_.init()) {
        MessageBoxW(nullptr, ui::tr(L"Impossible d'initialiser Direct2D."), L"Échecs", MB_ICONERROR);
        return 1;
    }
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_ECHECS));
    wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(IDI_ECHECS));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"EchecsWindow";
    RegisterClassExW(&wc);

    // Taille initiale : 1280 × 800 DIP, réduite si l'écran est plus petit
    const float s = GetDpiForSystem() / 96.f;
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = std::min<int>(int(1280 * s), work.right - work.left);
    int h = std::min<int>(int(800 * s), work.bottom - work.top);
    int x = work.left + (work.right - work.left - w) / 2;
    int y = work.top + (work.bottom - work.top - h) / 2;

    hwnd_ = CreateWindowExW(0, wc.lpszClassName, L"Échecs", WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, inst, this);
    if (!hwnd_) return 1;
    app_ = std::make_unique<AppCore>(*this, canvas_);
    app_->start();

    WINDOWPLACEMENT wpl{};
    if (loadPlacement(wpl)) {
        if (wpl.showCmd == SW_SHOWMINIMIZED) wpl.showCmd = SW_SHOWNORMAL;
        if (show != SW_SHOWNORMAL && show != SW_SHOWDEFAULT) wpl.showCmd = UINT(show);
        SetWindowPlacement(hwnd_, &wpl);
    } else {
        ShowWindow(hwnd_, show);
    }
    UpdateWindow(hwnd_);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    app_.reset();
    return int(msg.wParam);
}

}  // namespace


namespace ui {
// Langue du système : liste ORDONNÉE des langues préférées de l'utilisateur
// (GetUserPreferredUILanguages, dans core/game/langue.cpp), pas seulement celle de Windows
Language detectSystemLanguagePlatform() {
    switch (::langueDuSysteme()) {
        case Langue::FR: return Language::French;
        case Langue::ES: return Language::Spanish;
        case Langue::DE: return Language::German;
        case Langue::IT: return Language::Italian;
        default:         return Language::English;
    }
}
}  // namespace ui

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int code;
    {
        auto app = std::make_unique<WinApp>();
        code = app->run(inst, show);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    return code;
}
