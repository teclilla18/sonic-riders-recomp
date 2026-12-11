/* Riders Rebuilt Save Importer: the window, drawn in the website's style (gh-pages assets/css/site.css: navy
 * background, cyan / gold accents, cut-corner panels, slanted buttons, Saira Condensed headings, Atkinson Hyperlegible
 * text, Share Tech Mono details; the fonts are embedded, OFL, see fonts/).
 *
 * One page: 1 your save (pick or drop a file), 2 your game (places found by find_folders, or pick a folder), then
 * "Put the save in". The card work is save_import.c.
 *
 * Test hooks: RidersRebuilt-SaveImporter.exe [save] [game folder]; SI_SHOT=<file.png> draws a few frames hidden, saves
 * the picture and exits; SI_NOFIND=1 skips the automatic search; SI_CLICK=1 presses "Put the save in" first. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "save_import.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

/* ---------------------------------------------------------------- the website's colours (site.css :root) */
ImU32 rgba(int r, int g, int b, float a = 1) { return IM_COL32(r, g, b, (int)(a * 255 + 0.5f)); }
const ImU32 kBg = rgba(4, 10, 23);            /* --bg */
const ImU32 kInk = rgba(233, 244, 255);       /* --ink */
const ImU32 kMuted = rgba(159, 181, 207);     /* --muted */
const ImU32 kDim = rgba(111, 134, 163);       /* --dim */
const ImU32 kCyan = rgba(63, 227, 255);       /* --cyan */
const ImU32 kCyanSoft = rgba(63, 227, 255, .14f);
const ImU32 kGold = rgba(255, 210, 63);       /* --gold */
const ImU32 kOk = rgba(82, 240, 168);         /* --ok */
const ImU32 kPink = rgba(255, 126, 182);      /* --pink */
const ImU32 kPanel = rgba(5, 13, 30, .9f);    /* --panel-solid */
const ImU32 kEdge = rgba(120, 205, 255, .2f); /* --edge */
const ImU32 kBtnText = rgba(2, 16, 28);       /* .btn color */
const ImU32 kMono = rgba(127, 233, 255);      /* .k-file */

/* ---------------------------------------------------------------- D3D11 */
ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
IDXGISwapChain* g_swap;
ID3D11RenderTargetView* g_rtv;
HWND g_hwnd;
float u = 1;  /* logical px -> pixels */

void create_rtv() {
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (bb) {
        g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
        bb->Release();
    }
}
bool create_device(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                               &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr))  /* no usable graphics driver: software drawing */
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                           &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) return false;
    create_rtv();
    return true;
}

/* ---------------------------------------------------------------- text helpers */
std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
std::string narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::string base_name(const std::string& p) {
    size_t k = p.find_last_of("\\/");
    return k == std::string::npos ? p : p.substr(k + 1);
}
std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

/* ---------------------------------------------------------------- embedded files (importer.rc) */
const void* resource(int id, DWORD* size) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!r) return nullptr;
    HGLOBAL g = LoadResource(nullptr, r);
    *size = SizeofResource(nullptr, r);
    return g ? LockResource(g) : nullptr;
}
enum { R_SAIRA_XB = 101, R_SAIRA_B = 102, R_ATK = 103, R_ATK_B = 104, R_MONO = 105, R_LOGO = 110 };

ImFont *f_title, *f_head, *f_label, *f_button, *f_body, *f_body_b, *f_mono;
ImFont* add_font(int id, float px) {
    DWORD n = 0;
    const void* d = resource(id, &n);
    if (!d) return ImGui::GetIO().Fonts->AddFontDefault();
    ImFontConfig c;
    c.FontDataOwnedByAtlas = false;  /* the resource stays mapped */
    c.OversampleH = 2;
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x2013, 0x2026, 0x2190, 0x2193, 0x2713, 0x2717, 0};
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<void*>(d), (int)n, px * u, &c, ranges);
}
void load_fonts() {
    f_title = add_font(R_SAIRA_XB, 60);
    f_head = add_font(R_SAIRA_XB, 30);
    f_label = add_font(R_SAIRA_B, 17);
    f_button = add_font(R_SAIRA_XB, 23);
    f_body = add_font(R_ATK, 17);
    f_body_b = add_font(R_ATK_B, 17);
    f_mono = add_font(R_MONO, 15);
}

/* the logo (launcher/logo.png, the maintainer's handmade Riders Rebuilt logo) through WIC */
ID3D11ShaderResourceView* g_logo;
int g_logo_w, g_logo_h;
void load_logo() {
    DWORD n = 0;
    const void* d = resource(R_LOGO, &n);
    if (!d) return;
    IWICImagingFactory* wic = nullptr;
    IWICStream* s = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateStream(&s)) && SUCCEEDED(s->InitializeFromMemory((BYTE*)d, n)) &&
        SUCCEEDED(wic->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnLoad, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(wic->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                 WICBitmapPaletteTypeCustom))) {
        UINT w, h;
        cv->GetSize(&w, &h);
        std::vector<uint8_t> px((size_t)w * h * 4);
        if (SUCCEEDED(cv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sub = {px.data(), w * 4, 0};
            ID3D11Texture2D* t = nullptr;
            if (SUCCEEDED(g_dev->CreateTexture2D(&td, &sub, &t))) {
                g_dev->CreateShaderResourceView(t, nullptr, &g_logo);
                t->Release();
                g_logo_w = (int)w;
                g_logo_h = (int)h;
            }
        }
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (s) s->Release();
    if (wic) wic->Release();
}

/* ---------------------------------------------------------------- drawing like the website */
ImDrawList* dl;
ImVec2 org;  /* the window's top left in pixels */
ImVec2 P(float x, float y) { return ImVec2(org.x + x * u, org.y + y * u); }

/* text; wrap > 0 wraps at that width (logical px); returns the height in logical px */
float text(ImFont* f, float x, float y, ImU32 col, const std::string& t, float wrap = 0) {
    dl->AddText(f, f->LegacySize, P(x, y), col, t.c_str(), nullptr, wrap * u);
    return f->CalcTextSizeA(f->LegacySize, FLT_MAX, wrap * u, t.c_str()).y / u;
}
float text_w(ImFont* f, const std::string& t) { return f->CalcTextSizeA(f->LegacySize, FLT_MAX, 0, t.c_str()).x / u; }
/* the website's spaced small capitals (.eyebrow: letter-spacing) */
float spaced(ImFont* f, float x, float y, ImU32 col, const std::string& t, float gap = 1.6f) {
    float cx = x;
    for (size_t i = 0; i < t.size();) {  /* one UTF-8 character at a time */
        size_t n = 1;
        unsigned char c = (unsigned char)t[i];
        if (c >= 0xF0) n = 4; else if (c >= 0xE0) n = 3; else if (c >= 0xC0) n = 2;
        std::string ch = t.substr(i, n);
        dl->AddText(f, f->LegacySize, P(cx, y), col, ch.c_str());
        cx += text_w(f, ch) + gap;
        i += n;
    }
    return cx - x;
}
/* a check mark drawn with lines (the fonts have no \u2713) */
void check(float x, float y, ImU32 col) {
    ImVec2 pts[3] = {P(x, y + 8), P(x + 5, y + 13), P(x + 14, y + 2)};
    dl->AddPolyline(pts, 3, col, 2.4f * u, 0);
}
/* the headings are slanted (italic display type): the glyphs' vertices leaned to the right */
void slanted(ImFont* f, float x, float y, ImU32 col, const std::string& t, float lean = 0.16f) {
    int v0 = dl->VtxBuffer.Size;
    dl->AddText(f, f->LegacySize, P(x, y), col, t.c_str());
    float base = P(x, y).y + f->LegacySize;
    for (int i = v0; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].pos.x += (base - dl->VtxBuffer[i].pos.y) * lean;
}
/* a long path: the start and the end, "..." between */
std::string fit(ImFont* f, const std::string& t, float w) {
    if (text_w(f, t) <= w) return t;
    std::string head = t.substr(0, std::min<size_t>(t.size(), 3)), tail = t;
    while (tail.size() > 4 && text_w(f, head + "\xE2\x80\xA6" + tail) > w) tail.erase(0, 1);
    return head + "\xE2\x80\xA6" + tail;
}

/* .card: clip-path with the top-right and bottom-left corners cut */
void panel(float x, float y, float w, float h, ImU32 edge = kEdge, float cut = 18) {
    ImVec2 pts[6] = {P(x, y), P(x + w - cut, y), P(x + w, y + cut), P(x + w, y + h), P(x + cut, y + h), P(x, y + h - cut)};
    dl->AddConvexPolyFilled(pts, 6, kPanel);
    dl->AddPolyline(pts, 6, edge, 1.0f * u, ImDrawFlags_Closed);
}

/* .btn: a slanted bar, dark capitals; returns true when clicked */
bool button(const char* id, const std::string& label, float x, float y, float w, float h, ImU32 col, bool enabled = true,
            ImFont* f = nullptr) {
    f = f ? f : f_button;
    ImGui::SetCursorScreenPos(P(x, y));
    bool clicked = ImGui::InvisibleButton(id, ImVec2(w * u, h * u)) && enabled;
    bool hover = enabled && ImGui::IsItemHovered();
    if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float dx = hover ? 2 : 0, s = 12;
    ImU32 c = col;
    if (!enabled) c = (col & 0x00FFFFFF) | (70u << 24);
    else if (hover) {
        ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
        c = ImGui::ColorConvertFloat4ToU32(ImVec4(std::min(1.f, v.x * 1.12f), std::min(1.f, v.y * 1.12f), std::min(1.f, v.z * 1.12f), 1));
    }
    ImVec2 pts[4] = {P(x + s + dx, y), P(x + w + dx, y), P(x + w - s + dx, y + h), P(x + dx, y + h)};
    dl->AddConvexPolyFilled(pts, 4, c);
    std::string t = upper(label);
    float tw = 0;
    for (char ch : t) { char b[2] = {ch, 0}; tw += text_w(f, b) + 1.1f; }
    tw -= 1.1f;
    spaced(f, x + dx + (w - tw) / 2, y + (h - f->LegacySize / u) / 2, enabled ? kBtnText : rgba(2, 16, 28, .6f), t, 1.1f);
    return clicked;
}
/* a quiet button: outline only (the site's secondary links) */
bool ghost(const char* id, const std::string& label, float x, float y, float w, float h) {
    ImGui::SetCursorScreenPos(P(x, y));
    bool clicked = ImGui::InvisibleButton(id, ImVec2(w * u, h * u));
    bool hover = ImGui::IsItemHovered();
    if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float s = 10;
    ImVec2 pts[4] = {P(x + s, y), P(x + w, y), P(x + w - s, y + h), P(x, y + h)};
    if (hover) dl->AddConvexPolyFilled(pts, 4, kCyanSoft);
    dl->AddPolyline(pts, 4, hover ? kCyan : rgba(63, 227, 255, .55f), 1.0f * u, ImDrawFlags_Closed);
    std::string t = upper(label);
    float tw = 0;
    for (char ch : t) { char b[2] = {ch, 0}; tw += text_w(f_label, b) + 1.4f; }
    tw -= 1.4f;
    spaced(f_label, x + (w - tw) / 2, y + (h - f_label->LegacySize / u) / 2, kCyan, t, 1.4f);
    return clicked;
}

/* the page background: navy, a faint grid and a cyan glow (the site's hero) */
void background(float W, float H) {
    dl->AddRectFilled(P(0, 0), P(W, H), kBg);
    for (float x = 0; x < W; x += 48) dl->AddLine(P(x, 0), P(x, H), rgba(63, 227, 255, .035f), 1);
    for (float y = 0; y < H; y += 48) dl->AddLine(P(0, y), P(W, y), rgba(63, 227, 255, .035f), 1);
    for (int i = 10; i > 0; i--) dl->AddCircleFilled(P(W - 60, 40), (40 + i * 26) * u, rgba(15, 182, 232, .012f), 48);
    for (int i = 8; i > 0; i--) dl->AddCircleFilled(P(40, H + 40), (40 + i * 22) * u, rgba(255, 210, 63, .008f), 48);
}

/* ---------------------------------------------------------------- state */
struct Place { std::string folder, card; bool has_card; };
std::vector<Place> g_places;
int g_sel = -1;
std::string g_save_path, g_save_err, g_save_desc;
Saves g_saves;
bool g_save_ok;
enum { PAGE_MAIN, PAGE_DONE, PAGE_FAIL } g_page = PAGE_MAIN;
std::string g_done_card, g_done_backup, g_fail;
std::wstring g_dropped;

bool file_exists(const std::string& p) { return GetFileAttributesW(wide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }

void set_save(const std::string& path) {
    g_save_path = path;
    g_save_ok = load_save(path.c_str(), &g_saves) != 0;
    g_save_err = g_save_ok ? "" : g_msg;
    char t[400];
    if (g_save_ok) save_titles(&g_saves, t, sizeof t);
    g_save_desc = g_save_ok ? t : "";
}
void add_place(const std::string& folder, bool select) {
    for (size_t i = 0; i < g_places.size(); i++)
        if (!_stricmp(g_places[i].folder.c_str(), folder.c_str())) { if (select) g_sel = (int)i; return; }
    char card[1100];
    card_path_of(folder.c_str(), card, sizeof card);
    g_places.push_back({folder, card, file_exists(card)});
    if (select || g_sel < 0) g_sel = (int)g_places.size() - 1;
}
std::string place_kind(const std::string& f) {
    std::string l = f;
    for (char& c : l) c = (char)tolower((unsigned char)c);
    if (l.find("\\switch\\sonicriders-switch2") != std::string::npos) return "Switch 2 SD card";
    if (l.find("\\switch\\sonicriders") != std::string::npos) return "Switch SD card";
    return "PC";
}

std::string pick_save() {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Sonic Riders save (*.gci, *.gcs, *.raw)\0*.gci;*.gcs;*.raw\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 4;
    o.lpstrTitle = L"Pick the Sonic Riders save you downloaded";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&o) ? narrow(file) : "";
}
std::string pick_folder() {
    BROWSEINFOW b = {};
    b.hwndOwner = g_hwnd;
    b.lpszTitle = L"Pick your Riders Rebuilt folder. PC: the folder you installed the game in. "
                  L"Switch: the SD card's switch\\sonicriders folder.";
    b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&b);
    if (!id) return "";
    wchar_t p[MAX_PATH * 4];
    BOOL ok = SHGetPathFromIDListW(id, p);
    CoTaskMemFree(id);
    return ok ? narrow(p) : "";
}

void do_import() {
    if (!g_save_ok || g_sel < 0) return;
    char backup[1200];
    const Place& pl = g_places[(size_t)g_sel];
    if (import_into(&g_saves, pl.card.c_str(), backup, sizeof backup)) {
        g_done_card = pl.card;
        g_done_backup = backup;
        g_page = PAGE_DONE;
        g_places[(size_t)g_sel].has_card = true;
    } else {
        g_fail = g_msg;
        g_page = PAGE_FAIL;
    }
}

/* ---------------------------------------------------------------- the page */
const float W = 720, H = 680;

void header() {
    float lh = 44;
    if (g_logo) {
        float lw = lh * g_logo_w / std::max(1, g_logo_h);
        dl->AddImage((ImTextureID)(intptr_t)g_logo, P(32, 22), P(32 + lw, 22 + lh));
        float x = 32 + lw + 14;
        dl->AddLine(P(x, 28), P(x, 60), kEdge, 1);
        spaced(f_label, x + 14, 27, kMuted, "SONIC RIDERS,");
        spaced(f_label, x + 14, 45, kMuted, "RECOMPILED");
    } else {
        slanted(f_head, 32, 24, kInk, "RIDERS REBUILT");
    }
    dl->AddLine(P(0, 86), P(W, 86), kEdge, 1);
}

void page_main() {
    float y = 110;
    spaced(f_label, 32, y, kCyan, "FREE \xC2\xB7 ONE CLICK \xC2\xB7 SAVE IMPORTER");
    slanted(f_title, 30, y + 14, kInk, "BRING YOUR SAVE");
    y += 90;
    y += text(f_body, 32, y, kMuted,
              "Put a Sonic Riders save you downloaded (for example a 100% save) into Riders Rebuilt. "
              "Close the game first.", W - 64);
    y += 18;

    /* 1 · your save */
    float ph = 128;
    panel(24, y, W - 48, ph);
    spaced(f_label, 46, y + 16, kCyan, "1 \xC2\xB7 YOUR SAVE");
    if (g_save_path.empty()) {
        text(f_body, 46, y + 42, kInk, "Pick the save file (.gci), or drop it on this window.", W - 300);
        if (button("pick", "Pick save file", W - 250, y + 64, 200, 46, kCyan)) {
            std::string p = pick_save();
            if (!p.empty()) set_save(p);
        }
    } else {
        text(f_mono, 46, y + 42, kMono, fit(f_mono, base_name(g_save_path), W - 320));
        if (g_save_ok) {
            float ly = y + 64;
            std::string d = g_save_desc;
            size_t a = 0, b;
            while ((b = d.find('\n', a)) != std::string::npos) {
                std::string line = d.substr(a + 2, b - a - 2);  /* "- " */
                check(46, ly + 3, kOk);
                text(f_body, 66, ly, kInk, line);
                ly += 24;
                a = b + 1;
            }
        } else {
            text(f_body, 46, y + 64, kPink, g_save_err, W - 330);
        }
        if (ghost("change", "Pick another", W - 230, y + 70, 180, 38)) {
            std::string p = pick_save();
            if (!p.empty()) set_save(p);
        }
    }
    y += ph + 16;

    /* 2 · your game */
    size_t rows = std::min<size_t>(g_places.size(), 3);
    ph = 58 + (rows ? rows * 52.f : 46.f) + 56;
    panel(24, y, W - 48, ph);
    spaced(f_label, 46, y + 16, kCyan, "2 \xC2\xB7 YOUR GAME");
    float ry = y + 44;
    if (g_places.empty())
        ry += text(f_body, 46, ry + 4, kInk, "I couldn't find Riders Rebuilt by myself. Pick the game's folder "
                                            "(on a Switch: the SD card's switch\\sonicriders folder).", W - 100) + 14;
    size_t first = g_places.size() > 3 && g_sel >= 3 ? (size_t)g_sel - 2 : 0;
    for (size_t i = first; i < first + rows; i++) {
        const Place& pl = g_places[i];
        bool sel = (int)i == g_sel;
        ImGui::SetCursorScreenPos(P(40, ry));
        ImGui::PushID((int)i);
        if (ImGui::InvisibleButton("place", ImVec2((W - 80) * u, 46 * u))) g_sel = (int)i;
        bool hover = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (sel || hover) dl->AddRectFilled(P(40, ry), P(W - 40, ry + 46), sel ? kCyanSoft : rgba(63, 227, 255, .06f));
        if (sel) dl->AddRectFilled(P(40, ry), P(43, ry + 46), kCyan);
        dl->AddCircle(P(62, ry + 23), 8 * u, sel ? kCyan : kDim, 24, 1.5f * u);
        if (sel) dl->AddCircleFilled(P(62, ry + 23), 4 * u, kCyan, 16);
        std::string kind = place_kind(pl.folder);
        text(f_body_b, 82, ry + 4, kInk, kind);
        std::string note = pl.has_card ? "has a memory card" : "new memory card";
        text(f_label, 82 + text_w(f_body_b, kind) + 10, ry + 7, pl.has_card ? kOk : kGold, upper(note));
        text(f_mono, 82, ry + 25, kMuted, fit(f_mono, pl.folder, W - 140));
        ry += 52;
    }
    if (ghost("folder", "Pick another folder", 46, y + ph - 50, 230, 36)) {
        std::string f = pick_folder();
        if (!f.empty()) add_place(f, true);
    }
    if (g_places.size() > 3) text(f_mono, 300, y + ph - 42, kDim, std::to_string(g_places.size()) + " places found");
    y += ph + 20;

    bool ready = g_save_ok && g_sel >= 0;
    if (button("go", "Put the save in", 24, y, 300, 54, kGold, ready)) do_import();
    text(f_body, 344, y + 6, kDim, ready ? (g_places[(size_t)g_sel].has_card ? "Your old memory card is kept as a backup." : "A new memory card will be made.") : !g_save_ok ? "First pick your save." : "Then pick where your game is.", W - 370);
}

void page_done() {
    float y = 110;
    spaced(f_label, 32, y, kOk, "SAVE IMPORTER");
    slanted(f_title, 30, y + 14, kGold, "DONE!");
    y += 96;
    /* the panel's height follows its lines */
    int lines = 0;
    for (char c : g_save_desc) lines += c == '\n';
    float ph = 44 + lines * 26 + 8 + 34 + (g_done_backup.empty() ? 0 : 70) + 44;
    panel(24, y, W - 48, ph, rgba(255, 210, 63, .25f));
    spaced(f_label, 46, y + 18, kCyan, "PUT INTO YOUR GAME");
    float ly = y + 44;
    std::string d = g_save_desc;
    size_t a = 0, b;
    while ((b = d.find('\n', a)) != std::string::npos) {
        check(46, ly + 3, kOk);
        text(f_body, 66, ly, kInk, d.substr(a + 2, b - a - 2));
        ly += 26;
        a = b + 1;
    }
    ly += 8;
    text(f_mono, 46, ly, kMono, fit(f_mono, g_done_card, W - 100));
    ly += 34;
    if (!g_done_backup.empty()) {
        spaced(f_label, 46, ly, kCyan, "YOUR OLD MEMORY CARD");
        ly += 20;
        ly += text(f_body, 46, ly, kMuted, "Kept here, in case you want it back (rename it to card_a.raw):", W - 100) + 4;
        text(f_mono, 46, ly, kMono, fit(f_mono, base_name(g_done_backup), W - 100));
    }
    text(f_body_b, 46, y + ph - 34, kInk, "Start the game and play as usual.", W - 100);
    y += ph + 24;
    if (button("open", "Open the saves folder", 24, y, 300, 54, kCyan)) {
        std::wstring sel = L"/select,\"" + wide(g_done_card) + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", sel.c_str(), nullptr, SW_SHOWNORMAL);
    }
    if (ghost("more", "Import another", 348, y + 8, 180, 38)) { g_page = PAGE_MAIN; }
    if (ghost("close", "Close", 548, y + 8, 120, 38)) PostQuitMessage(0);
}

void page_fail() {
    float y = 110;
    spaced(f_label, 32, y, kPink, "SAVE IMPORTER");
    slanted(f_title, 30, y + 14, kInk, "NOTHING CHANGED");
    y += 96;
    panel(24, y, W - 48, 200, rgba(255, 126, 182, .35f));
    spaced(f_label, 46, y + 18, kPink, "WHAT HAPPENED");
    text(f_body, 46, y + 46, kInk, g_fail, W - 100);
    y += 224;
    if (button("back", "Back", 24, y, 200, 54, kCyan)) g_page = PAGE_MAIN;
}

void frame() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("importer", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    dl = ImGui::GetWindowDrawList();
    org = vp->Pos;
    background(vp->Size.x / u, vp->Size.y / u);
    header();
    if (g_page == PAGE_MAIN) page_main();
    else if (g_page == PAGE_DONE) page_done();
    else page_fail();
    ImGui::End();
}

/* ---------------------------------------------------------------- the back buffer as a PNG (SI_SHOT) */
void save_backbuffer(const std::wstring& file) {
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (!bb) return;
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &st))) {
        g_ctx->CopyResource(st, bb);
        D3D11_MAPPED_SUBRESOURCE m;
        IWICImagingFactory* wic = nullptr;
        if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)) &&
            SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
            IWICStream* s = nullptr;
            IWICBitmapEncoder* enc = nullptr;
            IWICBitmapFrameEncode* fr = nullptr;
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
            std::vector<uint8_t> px((size_t)m.RowPitch * d.Height);
            memcpy(px.data(), m.pData, px.size());
            for (UINT y = 0; y < d.Height; y++)
                for (UINT x = 0; x < d.Width; x++) {
                    uint8_t* p = &px[(size_t)y * m.RowPitch + x * 4];
                    std::swap(p[0], p[2]);
                    p[3] = 255;
                }
            if (SUCCEEDED(wic->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                SUCCEEDED(enc->Initialize(s, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) &&
                SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(d.Width, d.Height)) &&
                SUCCEEDED(fr->SetPixelFormat(&fmt))) {
                fr->WritePixels(d.Height, m.RowPitch, (UINT)px.size(), px.data());
                fr->Commit();
                enc->Commit();
            }
            if (fr) fr->Release();
            if (enc) enc->Release();
            if (s) s->Release();
            wic->Release();
            g_ctx->Unmap(st, 0);
        }
        st->Release();
    }
    bb->Release();
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return 1;
    switch (m) {
    case WM_SIZE:
        if (g_dev && w != SIZE_MINIMIZED) {
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            g_swap->ResizeBuffers(0, LOWORD(l), HIWORD(l), DXGI_FORMAT_UNKNOWN, 0);
            create_rtv();
        }
        return 0;
    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        wchar_t f[MAX_PATH * 4];
        if (DragQueryFileW(d, 0, f, MAX_PATH * 4)) g_dropped = f;
        DragFinish(d);
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const char* shot = getenv("SI_SHOT");
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    WNDCLASSEXW wc = {sizeof wc};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, L"APPICON");
    wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"RidersRebuiltSaveImporter";
    RegisterClassExW(&wc);
    u = GetDpiForSystem() / 96.0f;
    if (shot) u = 1;
    DWORD style = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    RECT r = {0, 0, (LONG)(W * u), (LONG)(H * u)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, (UINT)(u * 96));
    g_hwnd = CreateWindowW(wc.lpszClassName, L"Riders Rebuilt Save Importer", style, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    COLORREF cap = RGB(4, 10, 23);
    DwmSetWindowAttribute(g_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof cap);
    if (!create_device(g_hwnd)) {
        MessageBoxW(nullptr, L"This PC could not open the window (Direct3D 11).", L"Riders Rebuilt Save Importer", MB_ICONERROR);
        return 1;
    }
    ShowWindow(g_hwnd, shot ? SW_HIDE : show);
    UpdateWindow(g_hwnd);
    DragAcceptFiles(g_hwnd, TRUE);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    load_fonts();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    load_logo();

    if (argc > 1) set_save(narrow(argv[1]));
    if (argc > 2) add_place(narrow(argv[2]), true);
    if (!getenv("SI_NOFIND")) {
        static char found[SI_MAX_FOUND][1024];
        int n = find_folders(found);
        for (int i = 0; i < n; i++) add_place(found[i], false);
    }
    if (getenv("SI_CLICK")) do_import();

    int frames = 0;
    bool done = false;
    while (!done) {
        MSG msg;
        bool idle = !shot;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
            idle = false;
        }
        if (done) break;
        if (!g_dropped.empty()) {
            set_save(narrow(g_dropped));
            g_dropped.clear();
            g_page = PAGE_MAIN;
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        frame();
        ImGui::Render();
        const float clear[4] = {4 / 255.f, 10 / 255.f, 23 / 255.f, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (shot && ++frames == 3) {
            save_backbuffer(wide(shot));
            break;
        }
        g_swap->Present(1, 0);
        if (idle && frames++ > 4) {
            /* nothing happening: wait for input instead of drawing (a few frames after each event for hover) */
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
            frames = 0;
        }
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
